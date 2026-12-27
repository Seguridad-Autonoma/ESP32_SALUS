// Exercise the real OTA worker one delay at a time, with inert peripherals.
#include <cassert>
#include <cmath>
#include "ota_guard.h"
#include "ota_window.h"
#define pdMS_TO_TICKS(val) (val)
static uint32_t now = 100;
uint32_t millis() { return now; }
uint32_t xTaskGetTickCount() { return now; }
int esp_reset_reason() { return 7; }
struct PiCommsRxSnapshot {
  bool driverReady=true,hasFrame=true,estop=true,driveEnabled=false;
  int brake=100,speedCmdCentiMps=0;
  uint32_t lastFrameTick=100;
} cmd;
struct HallSpeedSnapshot { bool driverReady=true; int hallMask=1; float speedMps=0; } hall;
struct QuadDriveRuntimeSnapshot {
  bool valid=true,piFresh=true,piEstopActive=true,directionSwitching=false;
  int appliedBrakePercent=100;
} drive;
struct QuadDriveRcDebugSnapshot { bool rcDriveArmed=false,rcSourceLatched=false; } rc;
bool piCommsGetRxSnapshot(PiCommsRxSnapshot& s) { s=cmd;return true; }
bool hallSpeedGetSnapshot(HallSpeedSnapshot& s) { s=hall;return true; }
bool quadDriveGetRuntimeSnapshot(QuadDriveRuntimeSnapshot& s) { s=drive;return true; }
bool quadDriveGetRcDebugSnapshot(QuadDriveRcDebugSnapshot& s) { s=rc;return true; }
namespace otaGuard {
std::atomic<Mode> mode{Mode::Normal};
unsigned pulses=0;
bool acceptsUpload() { return mode!=Mode::Trial; }
void pulse(Signal s, bool good) { assert(s==Signal::Network && good); ++pulses; }
}
constexpr int WIFI_OFF=0;
struct {
  bool on=false, stuck=false, persist=true;
  void persistent(bool enabled) { assert(!on);persist=enabled; }
  int softAPIP() { return on; }
  bool mode(int m) { assert(m==0); on=stuck; return !on; }
  int getMode(){return on;}
} WiFi;
enum ota_error_t { OTA_BEGIN_ERROR, OTA_AUTH_ERROR };
constexpr int U_FLASH=0, UPDATE_ERROR_SIZE=5;
static struct { int getError() { return UPDATE_ERROR_SIZE; } } Update [[maybe_unused]];
struct Reset {};
void esp_restart() { throw Reset{}; }
struct {
  void (*start)()=nullptr;
  void (*error)(ota_error_t)=nullptr;
  void onStart(void (*fn)()) { start=fn; }
  void onError(void (*fn)(ota_error_t)) { error=fn; }
  int getCommand() { return U_FLASH; }
  int calls=0;
  void handle() { assert(otaGuard::active() && WiFi.on); ++calls; }
  void end() {}
} ArduinoOTA;
int starts=0;
bool failStart=false;
bool startMaintenanceAp(){assert(otaGuard::active() && !WiFi.persist);++starts;WiFi.on=true;return !failStart;}
void vTaskDelay(unsigned);

#include "../../src/ota_window.cpp"
using namespace otaWindow;
using otaGuard::Mode;
uint8_t nonce[8]{};
void command(uint8_t op, State expected, int result=0) {
  uint8_t reply[8]{}, empty[8]{};
  handle(op,op==Status ? empty : nonce,now,0x76543211,reply);
  assert(reply[0]==result && reply[1]==expected && reply[2]==7);
  assert(reply[3]==(otaGuard::mode==Mode::Trial));
  if(op==Status) memcpy(nonce,reply+4,4);
}
void openWindow() {
  command(Status,Off);
  command(Open,Starting);
  command(Open,Starting,1);
}
struct Done {};
void vTaskDelay(unsigned) {
  static int step=0;
  switch (step++) {
    case 0:
      assert(!starts && !WiFi.on);
      now=UINT32_MAX-100;
      command(Status,Off);
      now+=ChallengeMs;
      command(Open,Off,1);
      cmd.lastFrameTick=now;
      openWindow();hall.speedMps=1;break;
    case 1:
      assert(!starts && state==Off);
      hall.speedMps=0;openWindow();break;
    case 2:
      assert(starts==1 && WiFi.on && otaGuard::active());
      command(Status,Ready);command(Open,Ready,2);break;
    case 3:
      assert(ArduinoOTA.calls==1);
      command(Status,Ready);command(Close,Closing);break;
    case 4:
      assert(!WiFi.on && state==Held);
      cmd.estop=false;break;
    case 5:
      assert(otaGuard::active() && state==Held);
      cmd.estop=true;break;
    case 6:
      assert(!otaGuard::active());openWindow();break;
    case 7:
      assert(state==Ready);now+=TimeoutMs;cmd.lastFrameTick=now;break;
    case 8:
      assert(state==Closing);WiFi.stuck=true;break;
    case 9:
      assert(state==Fault && otaGuard::active());WiFi.stuck=false;break;
    case 10: assert(state==Fault);break;
    case 11: assert(state==Held);break;
    case 12: assert(state==Off);openWindow();break;
    case 13: assert(state==Ready);now+=121;break;
    case 14: assert(state==Closing);break;
    case 15: assert(state==Held);cmd.lastFrameTick=now;break;
    case 16: assert(state==Off);otaGuard::mode=Mode::Trial;break;
    case 17: assert(state==Off && !WiFi.on);openWindow();break;
    case 18: assert(state==Ready && WiFi.on && otaGuard::mode==Mode::Trial);break;
    case 19:
#if SALUS_UART_OTA == 2
      assert(ArduinoOTA.calls==2);
      try { ArduinoOTA.start(); assert(false); } catch (Reset&) {}
      ArduinoOTA.error(OTA_AUTH_ERROR);
      assert(!authenticated);
#else
      assert(ArduinoOTA.calls==1);
#endif
      assert(!otaGuard::acceptsUpload());
      command(Status,Ready);command(Close,Closing);break;
    case 20: assert(state==Held && !WiFi.on && otaGuard::mode==Mode::Trial);break;
    case 21: assert(state==Off && otaGuard::mode==Mode::Trial);openWindow();break;
    case 22: assert(state==Ready && WiFi.on && otaGuard::mode==Mode::Trial);now+=121;break;
    case 23: assert(state==Closing && ArduinoOTA.calls==SALUS_UART_OTA);break;
    case 24: assert(state==Held && !WiFi.on);cmd.lastFrameTick=now;break;
    case 25:
      assert(state==Off && otaGuard::mode==Mode::Trial);
      // Emulate a new session on a previously valid image.
      otaGuard::mode=Mode::Normal;break;
    case 26: assert(state==Off);openWindow();failStart=true;break;
    case 27: assert(state==Closing && otaGuard::active());break;
    case 28: assert(state==Held && !WiFi.on);break;
    case 29: assert(state==Off);failStart=false;otaGuard::mode=Mode::Recovery;break;
    case 30:
      assert(state==Recovery && WiFi.on && ArduinoOTA.calls==1+SALUS_UART_OTA);
#if SALUS_UART_OTA == 2
      state=Off; WiFi.on=false; otaGuard::mode=Mode::Trial;openWindow();break;
    case 31:
      assert(state==Ready && !authenticated); ArduinoOTA.error(OTA_BEGIN_ERROR);
      command(Status,Ready);command(Close,Closing);break;
    case 32:
      assert(state==Trial && !WiFi.on && !otaGuard::pulses);
      command(Status,Trial);command(Open,Trial,2);break;
    case 33:
      assert(otaGuard::pulses==1 && !otaGuard::acceptsUpload());
      otaGuard::mode=Mode::Normal; break;
    case 34:
      assert(state==Off);openWindow();break;
    case 35:
      assert(state==Ready && otaGuard::mode==Mode::Maintenance);
      ArduinoOTA.start(); // permitted only after validation
#endif
      throw Done{};
    default: assert(false);
  }
}
int main() {
  assert(expired(TimeoutMs-5,UINT32_MAX-4));
  assert(!expired(TimeoutMs-6,UINT32_MAX-4));
  assert(parked(cmd,hall,drive,rc,true));
  assert(!parked(cmd,hall,drive,rc,false));
#define BLOCK(field, val) { auto old=field; field=val; assert(!parked(cmd,hall,drive,rc,true)); field=old; }
  BLOCK(cmd.estop,false); BLOCK(cmd.driveEnabled,true); BLOCK(cmd.brake,99);
  BLOCK(cmd.speedCmdCentiMps,1); BLOCK(hall.hallMask,7); BLOCK(hall.speedMps,NAN);
  BLOCK(hall.speedMps,-.025f); BLOCK(drive.piFresh,false); BLOCK(drive.directionSwitching,true);
  BLOCK(drive.appliedBrakePercent,99); BLOCK(rc.rcDriveArmed,true); BLOCK(rc.rcSourceLatched,true);
  try { taskOtaTelnet(nullptr); } catch(Done&) { return 0; }
  return 1;
}
