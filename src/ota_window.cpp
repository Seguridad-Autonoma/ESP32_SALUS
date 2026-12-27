#ifdef SALUS_UART_OTA
#include "ota_window.h"
#include "ota_guard.h"
#include "ota_telnet.h"
#include "pi_comms.h"
#include "quad_functions.h"
#include "hall_speed.h"
#include <ArduinoOTA.h>
#include <WiFi.h>
#if SALUS_UART_OTA == 2
#include <Update.h>
#endif
#include <esp_system.h>

bool startMaintenanceAp();

namespace otaWindow {
namespace {
std::atomic<State> state{Off};
Challenge challenge;
std::atomic<uint8_t> resetReason{0};

#if SALUS_UART_OTA == 2
// Only the OTA task touches this flag. A zero-length authenticated request
// fails at Update.begin before partition selection. A real upload while
// pending must restart into the fallback before any TCP read or flash write.
bool authenticated = false;
void onOtaError(ota_error_t error) {
  authenticated = error == OTA_BEGIN_ERROR && ArduinoOTA.getCommand() == U_FLASH &&
                  Update.getError() == UPDATE_ERROR_SIZE;
}
void onOtaStart() {
  if (!otaGuard::acceptsUpload()) esp_restart();
}
#endif

bool stopped() {
  PiCommsRxSnapshot cmd{};
  HallSpeedSnapshot hall{};
  QuadDriveRuntimeSnapshot drive{};
  QuadDriveRcDebugSnapshot rc{};
  return piCommsGetRxSnapshot(cmd) && hallSpeedGetSnapshot(hall) &&
         quadDriveGetRuntimeSnapshot(drive) && quadDriveGetRcDebugSnapshot(rc) &&
         parked(cmd, hall, drive, rc, xTaskGetTickCount() - cmd.lastFrameTick <= pdMS_TO_TICKS(120));
}

bool shutdownAp() {
  ArduinoOTA.end();
  return WiFi.mode(WIFI_OFF) && WiFi.getMode() == WIFI_OFF;
}
}

void handle(uint8_t op, const uint8_t* data, uint32_t now, uint32_t random, uint8_t* reply) {
  State current = state.load();
  reply[2] = resetReason;
  reply[3] = otaGuard::mode.load() == otaGuard::Mode::Trial ? 1 : 0;
  const Action action = challenge.request(op, data, now, random, current, reply);
  if (action == None) return;
  const State requested = action == Start ? Starting : Closing;
  if (state.compare_exchange_strong(current, requested)) reply[1] = requested;
  else reply[0] = 2;
}
}

void taskOtaTelnet(void*) {
  using namespace otaWindow;
  using otaGuard::Mode;
  resetReason = uint8_t(esp_reset_reason());
  // Select RAM storage before the first WiFi.mode(), including rescue.
  WiFi.persistent(false);
#if SALUS_UART_OTA == 2
  ArduinoOTA.onStart(onOtaStart);
  ArduinoOTA.onError(onOtaError);
#endif
  bool online = false;
  uint32_t opened = 0;
  for (;;) {
    const Mode mode = otaGuard::mode.load();
    // Only the independent supervisor can leave the pending state.
    const bool pending = mode == Mode::Trial;
    if (mode == Mode::Recovery) {
      state = Recovery;
      if (!online || !uint32_t(WiFi.softAPIP())) online = startMaintenanceAp();
      if (online) otaGuard::service(ArduinoOTA);
      vTaskDelay(pdMS_TO_TICKS(online ? 20 : 500));
      continue;
    }
    switch (state.load()) {
      case Off:
        vTaskDelay(pdMS_TO_TICKS(150));
        continue;
      case Starting:
        if ((!pending && !otaGuard::acceptsUpload()) || !stopped()) {
          state = Off;
          break;
        }
        if (!pending) otaGuard::mode.store(Mode::Maintenance);
#if SALUS_UART_OTA == 2
        authenticated = false;
#endif
        online = startMaintenanceAp();
        opened = millis();
        state = online ? Ready : Closing;
        break;
      case Ready:
        if (!stopped() || expired(millis(), opened) || !uint32_t(WiFi.softAPIP())) {
#if SALUS_UART_OTA == 2
          authenticated = false;  // Automatic closure cannot validate an image.
#endif
          state = Closing;
          break;
        }
        // ArduinoOTA receives the image synchronously on this task. No other
        // thread can shut the AP down while handle() is transferring.
#if SALUS_UART_OTA == 2
        if (pending) {
          ArduinoOTA.handle();  // onOtaStart vetoes all payloads.
          break;
        }
#endif
        otaGuard::service(ArduinoOTA);
        break;
      case Trial:
#if SALUS_UART_OTA == 2
        // Closed by UART after authenticated OTA. Keep the AP locked during
        // the supervisor's five seconds of continuous health checks.
        if (pending) otaGuard::pulse(otaGuard::Signal::Network, stopped() && WiFi.getMode() == WIFI_OFF);
        else state = Off;
        break;
#endif
      case Fault:
      case Closing:
        online = false;
        state = shutdownAp() ? Held : Fault;
#if SALUS_UART_OTA == 2
        if (pending && state == Held && authenticated && stopped()) state = Trial;
        authenticated = false;
#endif
        if (state == Fault) vTaskDelay(pdMS_TO_TICKS(500));
        break;
      case Held:
        // A stale or released stop never authorizes returning to normal.
        if (stopped()) {
          if (!pending) otaGuard::mode.store(Mode::Normal);
          state = Off;
        }
        break;
      case Recovery:
        break;
    }
    vTaskDelay(pdMS_TO_TICKS(20));
  }
}
#endif
