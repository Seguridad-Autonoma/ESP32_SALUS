#include "ota_guard.h"
#include "ota_decision.h"
#include <Arduino.h>
#include <esp_ota_ops.h>
#include <esp_timer.h>
#include "hall_speed.h"
#include "pi_comms.h"
#include "quad_functions.h"

#if !CONFIG_BOOTLOADER_APP_ROLLBACK_ENABLE || !CONFIG_APP_ROLLBACK_ENABLE
#error "SALUS OTA requires rollback support"
#endif

// Override the weak Arduino hook before initArduino can mark this image valid.
extern "C" bool verifyRollbackLater() { return true; }

namespace otaGuard {
std::atomic<Mode> mode{Mode::Trial};
namespace {
std::atomic<const char*> state{"normal"};
bool writable = false;  // Initialized once, before any worker starts.

void hold(const char* reason) {
  state.store(reason);
  mode.store(Mode::Recovery);
}
std::atomic<uint32_t> beats[static_cast<unsigned>(Signal::Count)]{};
std::atomic<uint32_t> faults{0};
std::atomic<bool> armed{false};
uint32_t seenFaults = 0;
Trial trial;
esp_timer_handle_t deadline = nullptr;

struct Platform {
  bool confirm() {
    return esp_ota_mark_app_valid_cancel_rollback() == ESP_OK;
  }
  void rollback() {
    esp_ota_mark_app_invalid_rollback_and_reboot();
  }
};

void timeout(void*) {
  // Independent of loopTask. A reset while pending triggers the bootloader.
  if (armed.exchange(false)) esp_restart();
}
}

const char* status() { return state.load(); }

bool acceptsUpload() {
  return writable && mode.load() != Mode::Trial;
}

void begin() {
  const auto* running = esp_ota_get_running_partition();
  const auto* next = esp_ota_get_next_update_partition(nullptr);
  const auto* data = esp_partition_find_first(ESP_PARTITION_TYPE_DATA,
                                              ESP_PARTITION_SUBTYPE_DATA_OTA, nullptr);
  // The Arduino updater can select the running slot on a single-slot layout.
  writable = running && next && data && data->size >= 0x2000 &&
             (uint64_t(next->address) + next->size <= running->address ||
              uint64_t(running->address) + running->size <= next->address);
  if (!running) return hold("hold: unknown running slot");
  esp_ota_img_states_t image{};
  const esp_err_t err = esp_ota_get_state_partition(running, &image);
  if (err == ESP_ERR_NOT_FOUND) return hold("hold: missing OTA record");
  if (err == ESP_ERR_NOT_SUPPORTED) return hold("hold: unsupported OTA state");
  if (err != ESP_OK) return hold("hold: OTA state read failed");
  if (image == ESP_OTA_IMG_VALID) {
#if SALUS_UART_OTA == 1
    return hold("hold: rehearsal requires pending image");
#else
    mode.store(Mode::Normal);
    return;
#endif
  }
  if (image == ESP_OTA_IMG_NEW) return hold("hold: NEW not transitioned");
  if (image == ESP_OTA_IMG_UNDEFINED) return hold("hold: UNDEFINED");
  if (image != ESP_OTA_IMG_PENDING_VERIFY) return hold("hold: unexpected OTA state");
  if (!writable) return hold("hold: no separate OTA slot or metadata");
  if (!esp_ota_check_rollback_is_possible()) return hold("hold: no verified fallback");
  esp_timer_create_args_t args{};
  args.callback = timeout;
  args.name = "ota_trial";
  state.store("hold: timer unavailable");
  if (esp_timer_create(&args, &deadline) != ESP_OK ||
      esp_timer_start_once(deadline, 75000000ULL) != ESP_OK) {
    Platform{}.rollback();
    return hold("hold: timer and rollback failed");
  }
  trial.start = millis();
  state.store("pending");
  armed.store(true);
}

void pulse(Signal signal, bool good) {
  const uint32_t now = millis();
  const auto previous = beats[static_cast<unsigned>(signal)].exchange(good ? now : 0);
  if (!good || (previous && now - previous > 250)) faults.fetch_add(1);
}

void poll() {
  if (!armed.load()) return;
  const uint32_t now = millis();
  PiCommsRxSnapshot cmd{};
  HallSpeedSnapshot hall{};
  QuadDriveRuntimeSnapshot drive{};
  bool ok = piCommsGetRxSnapshot(cmd) && cmd.driverReady && cmd.hasFrame &&
      xTaskGetTickCount() - cmd.lastFrameTick <= pdMS_TO_TICKS(120) &&
      cmd.estop && !cmd.driveEnabled && cmd.speedCmdCentiMps == 0 &&
      hallSpeedGetSnapshot(hall) && hall.driverReady && hall.hallMask > 0 &&
      hall.hallMask < 7 && fabsf(hall.speedMps) < 0.025f &&
      quadDriveGetRuntimeSnapshot(drive) && drive.valid && drive.piFresh &&
      drive.piEstopActive && drive.appliedBrakePercent == 100;
  for (auto& beat : beats) {
    const auto stamp = beat.load();
    if (!stamp || static_cast<uint32_t>(millis() - stamp) > 250) ok = false;
  }
  const auto errors = faults.load();
  const Decision action = trial.sample(now, ok && errors == seenFaults);
  seenFaults = errors;
  if (action == Decision::Wait) return;
  Platform api;
  const auto result = finish(action, api);
  armed.store(false);
  esp_timer_stop(deadline);
  esp_timer_delete(deadline);
  if (result == Decision::Normal) {
    state.store("validated");
    mode.store(Mode::Normal);
  } else {
    hold("hold: rollback failed");
  }
}
}
