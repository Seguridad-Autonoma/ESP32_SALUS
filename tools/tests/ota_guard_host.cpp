// Compile the production supervisor against inert ESP-IDF/FreeRTOS substitutes.
#include <cassert>
#include <cmath>
#include <cstdint>
#include <string>
#define CONFIG_BOOTLOADER_APP_ROLLBACK_ENABLE 1
#define CONFIG_APP_ROLLBACK_ENABLE 1
#define pdMS_TO_TICKS(n) (n)
using esp_err_t = int;
enum { ESP_OK, ESP_ERR_NOT_FOUND, ESP_ERR_NOT_SUPPORTED, ERR };
enum esp_ota_img_states_t { ESP_OTA_IMG_NEW, ESP_OTA_IMG_PENDING_VERIFY, ESP_OTA_IMG_VALID,
                            ESP_OTA_IMG_UNDEFINED };
struct PiCommsRxSnapshot {
  bool driverReady=true, hasFrame=true;
  uint32_t lastFrameTick=0;
  bool estop=true, driveEnabled=false;
  int speedCmdCentiMps=0;
} rx;
struct HallSpeedSnapshot { bool driverReady=true; int hallMask=3; float speedMps=0; } hallInput;
struct QuadDriveRuntimeSnapshot {
  bool valid=true, piFresh=true, piEstopActive=true;
  int appliedBrakePercent=100;
} output;
using esp_timer_handle_t = int*;
struct esp_timer_create_args_t { void (*callback)(void*); const char* name; };
void (*callback)(void*);
struct Partition { unsigned address, size; };
Partition running{0x10000,0x140000}, other{0x150000,0x140000}, meta{0xe000,8192};
const Partition* nextSlot=&other;
const Partition* metadata=&meta;
enum { ESP_PARTITION_TYPE_DATA, ESP_PARTITION_SUBTYPE_DATA_OTA };
const Partition* esp_ota_get_next_update_partition(const Partition*) { return nextSlot; }
const Partition* esp_partition_find_first(int, int, const char*) { return metadata; }
int error, confirms, rollbacks;
bool fallback=true, failed=false, refused=false, timerFail=false;
auto imageState=ESP_OTA_IMG_PENDING_VERIFY;
uint32_t clockMs=100;
uint32_t millis() { return clockMs; }
uint32_t xTaskGetTickCount() { return clockMs; }
bool piCommsGetRxSnapshot(PiCommsRxSnapshot& v) { v=rx; return true; }
bool hallSpeedGetSnapshot(HallSpeedSnapshot& v) { v=hallInput; return true; }
bool quadDriveGetRuntimeSnapshot(QuadDriveRuntimeSnapshot& v) { v=output; return true; }
const Partition* esp_ota_get_running_partition() { return &running; }
int esp_ota_get_state_partition(const Partition*,esp_ota_img_states_t* s) { *s=imageState; return error; }
bool esp_ota_check_rollback_is_possible() { return fallback; }
int esp_ota_mark_app_valid_cancel_rollback() { ++confirms; return failed ? ERR : ESP_OK; }
enum Reset { REVERT, RESTART };
int esp_ota_mark_app_invalid_rollback_and_reboot() {
  ++rollbacks;
  if (refused) return ERR;
  throw REVERT;
}
void esp_restart() { throw RESTART; }
int esp_timer_create(esp_timer_create_args_t* a,int**) { callback=a->callback; return ESP_OK; }
int esp_timer_start_once(int*,uint64_t us) { assert(us==75000000); return timerFail ? ERR : ESP_OK; }
void esp_timer_stop(int*) {}
void esp_timer_delete(int*) {}
#include "../../src/ota_guard.cpp"
int main(int argc, char** argv) {
  assert(argc==2 && verifyRollbackLater());
  std::string s=argv[1];
  if(s=="valid") imageState=ESP_OTA_IMG_VALID;
  if(s=="new") imageState=ESP_OTA_IMG_NEW;
  if(s=="serial") error=ESP_ERR_NOT_FOUND;
  if(s=="undefined") imageState=ESP_OTA_IMG_UNDEFINED;
  if(s=="not-supported") error=ESP_ERR_NOT_SUPPORTED;
  if(s=="read-error") error=ERR;
  if(s=="no-backup") fallback=false;
  if(s=="no-slot") nextSlot=nullptr;
  if(s=="same-slot") nextSlot=&running;
  if(s=="overlap") other.address-=1;
  if(s=="no-data") metadata=nullptr;
  if(s=="short-data") meta.size=4096;
  if(s=="timer-refused") timerFail=refused=true;
  if(s=="timer-fail") timerFail=true;
  if(s=="wrap") clockMs=UINT32_MAX-2550;
  if(s=="confirm-fail") failed=true;
  if(s=="rollback-fail") refused=true;
  const auto start=clockMs;
  try {
    otaGuard::begin();
    struct MockServer {
      unsigned calls=0;
      void handle() { ++calls; }
    } server;
    otaGuard::service(server);
    if(s=="valid") {
      assert(server.calls==1);
#if SALUS_UART_OTA == 1
      assert(otaGuard::recovering());
#else
      assert(!otaGuard::active());
#endif
      assert(!callback && !confirms && !rollbacks); return 0;
    }
    assert(otaGuard::active());
    const bool blocked=s=="same-slot" || s=="no-slot" || s=="overlap" ||
                       s=="no-data" || s=="short-data";
    if(blocked || s=="new" || s=="no-backup" || s=="read-error" || s=="undefined" ||
       s=="serial" || s=="not-supported" || s=="timer-refused") {
      assert(otaGuard::recovering() && server.calls==unsigned(!blocked));
      rx.driveEnabled=true;
      rx.estop=false;
      rx.speedCmdCentiMps=100;
      for (unsigned t=0; t<=120000; t+=50) {
        clockMs=start+t;
        otaGuard::poll();
        otaGuard::service(server);
        assert(otaGuard::active() && otaGuard::recovering() && !confirms);
        assert(rollbacks==int(s=="timer-refused"));
        assert(server.calls==(blocked ? 0u : 2u+t/50));
      }
      assert(std::string(otaGuard::status()).find("hold:")==0);
      return 0;
    }
    assert(server.calls==0 && !otaGuard::recovering());
    if(s=="hang") { clockMs+=75000; callback(nullptr); assert(false); }
    for(unsigned t=0;t<=60000;t+=50) {
      clockMs=start+t;
      if(s=="gap" && t>=2000 && t<3000) continue;
      rx.lastFrameTick=clockMs-(s=="stale" ? 121 : 0);
      rx.estop=s!="released" && !(s=="transient" && t==4000);
      rx.driveEnabled=s=="armed";
      rx.speedCmdCentiMps=s=="command" ? 1 : 0;
      hallInput.hallMask=s=="hall" ? 7 : 3;
      hallInput.speedMps=s=="moving" ? 0.025f : 0;
      output.appliedBrakePercent=s=="brake" ? 99 : 100;
      for(int i=0;i<4;i++) {
        if(s=="lost"+std::to_string(i) && t>=1000) continue;
        otaGuard::pulse(static_cast<otaGuard::Signal>(i),s!="bad"+std::to_string(i) && !refused);
      }
      otaGuard::poll();
      otaGuard::service(server);
#if SALUS_UART_OTA == 1
      assert(!confirms && otaGuard::active());
      if (!otaGuard::recovering()) assert(server.calls==0);
#endif
      if(!otaGuard::active()) {
        assert(server.calls==1);
        assert(confirms==1 && rollbacks==0);
        if(s=="gap") assert(t==8050);
        else if(s=="transient") assert(t==9050);
        else assert((s=="ok" || s=="wrap") && t==5000);
        callback(nullptr);
        return 0;
      }
    }
    assert(server.calls==1 && otaGuard::recovering());
    assert(refused && rollbacks==1 && !confirms && otaGuard::active());
  } catch(Reset reason) {
    assert(otaGuard::active());
    if(reason==RESTART) assert(s=="hang" && !confirms && !rollbacks);
    else {
#if SALUS_UART_OTA == 1
      assert(rollbacks==1 && !confirms && !refused);
      assert(clockMs-start==(timerFail ? 0u : 60000u));
#else
      assert(rollbacks==1 && confirms==int(failed));
      assert(clockMs-start==(timerFail ? 0u : failed ? 5000u : 60000u));
      assert(s!="ok" && s!="wrap" && s!="gap" && s!="transient" && !refused);
#endif
    }
  }
}
