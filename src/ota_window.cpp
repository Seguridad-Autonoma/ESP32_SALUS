#ifdef SALUS_UART_OTA
#include "ota_window.h"
#include "ota_guard.h"
#include "ota_telnet.h"
#include "pi_comms.h"
#include "quad_functions.h"
#include "hall_speed.h"
#include <ArduinoOTA.h>
#include <WiFi.h>
#include <esp_system.h>

bool startMaintenanceAp();

namespace otaWindow {
namespace {
std::atomic<State> state{Off};
Challenge challenge;
std::atomic<uint8_t> resetReason{0};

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
  bool online = false;
  uint32_t opened = 0;
  for (;;) {
    const Mode mode = otaGuard::mode.load();
    // Trial is a temporary rehearsal. Never change its mode, even after
    // closing the AP. The independent supervisor owns the rollback deadline.
    const bool rehearsal = mode == Mode::Trial;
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
        if ((!rehearsal && !otaGuard::acceptsUpload()) || !stopped()) {
          state = Off;
          break;
        }
        if (!rehearsal) otaGuard::mode.store(Mode::Maintenance);
        online = startMaintenanceAp();
        opened = millis();
        state = online ? Ready : Closing;
        break;
      case Ready:
        if (!stopped() || expired(millis(), opened) || !uint32_t(WiFi.softAPIP())) {
          state = Closing;
          break;
        }
        // ArduinoOTA receives the image synchronously on this task. No other
        // thread can shut the AP down while handle() is transferring.
        if (!rehearsal) otaGuard::service(ArduinoOTA);
        break;
      case Trial:
      case Fault:
      case Closing:
        online = false;
        state = shutdownAp() ? Held : Fault;
        if (state == Fault) vTaskDelay(pdMS_TO_TICKS(500));
        break;
      case Held:
        // A stale or released stop never authorizes returning to normal.
        if (stopped()) {
          if (!rehearsal) otaGuard::mode.store(Mode::Normal);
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
