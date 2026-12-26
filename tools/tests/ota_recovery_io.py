"""Exercise actual Wi-Fi supervision, OTA dispatch and throttle gate with inert I/O."""
import subprocess
import tempfile
from pathlib import Path
from uart_tx_no_battery_regression import definition, ROOT

wifi = (ROOT / 'src/ota_telnet.cpp').read_text()
drive = (ROOT / 'src/quad_functions.cpp').read_text()
stubs = r'''
#include <cassert>
#include <cstring>
#include "ota_guard.h"
#include "steering_interlock.h"
SteeringInterlock::State steering = SteeringInterlock::Ready;
SteeringInterlock::State steeringHealth() { return steering; }
namespace otaGuard {
std::atomic<Mode> mode{Mode::Recovery};
bool acceptsUpload() { return mode.load()!=Mode::Trial; }
void pulse(Signal, bool) {}
}
using TickType_t=unsigned;
const int WIFI_AP_STA=1, WIFI_STA=2, WL_CONNECTED=3;
const char *OTA_HOSTNAME="test", *WIFI_AP_PASS="dummy-key", *WIFI_AP_SSID="test";
const char *OTA_PASSWORD="dummy";
bool g_rescueApActive=false;
unsigned g_rescueApActivationCount=0, g_wifiFailureSinceTick=0, g_wifiHealthySinceTick=0;
const unsigned kWifiStaRecoveryDelay=100, kWifiStaFailoverDelay=100;
struct Network {
  bool available=false, fail=true;
  bool softAPIP() { return available; }
  bool localIP() { return true; }
  int status() { return WL_CONNECTED; }
  void mode(int) {}
  void setHostname(const char*) {}
  bool softAP(const char*, const char* =nullptr) { return available=!fail; }
  void softAPdisconnect(bool) { available=false; }
} WiFi;
struct Server { unsigned count=0; void handle(){ ++count; } } ArduinoOTA;
bool isStaHealthy(){ return true; }
bool isValidIp(bool ip){ return ip; }
void refreshNetworkState(){}
void reconnectStaIfDue(unsigned){ assert(false); }
int g_lastDuty=0;
void quadThrottleStop(){ g_lastDuty=0; }
int quadThrottleUpdate(int val){ return g_lastDuty=val; }
'''
checks = r'''
int main() {
  superviseWifi(1);
  assert(!g_rescueApActive);
  WiFi.fail=false;
  for(unsigned i=1;i<=1200;i++) {
    if(i==500) WiFi.available=false;
    superviseWifi(i*100);
    assert(g_rescueApActive && WiFi.available);
    serviceOta();
    assert(ArduinoOTA.count==i);
    assert(applyThrottleActuation(false, 100)==0);
    assert(resolveAppliedBrakePercent(otaGuard::active(),false,false,0,0,0,true,0)==100);
  }
  assert(g_rescueApActivationCount==2);
  OTA_PASSWORD="";
  serviceOta();
  assert(ArduinoOTA.count==1200);
  OTA_PASSWORD="dummy";
  otaGuard::mode.store(otaGuard::Mode::Trial);
  serviceOta();
  assert(ArduinoOTA.count==1200 && applyThrottleActuation(false,100)==0);
  otaGuard::mode.store(otaGuard::Mode::Normal);
  superviseWifi(130000);
  superviseWifi(130200);
  serviceOta();
  assert(!g_rescueApActive && ArduinoOTA.count==1201);
  assert(applyThrottleActuation(false,10)==10 && applyThrottleActuation(true,10)==0);
  steering=SteeringInterlock::StaleTrip;
  assert(applyThrottleActuation(false,10)==0);
}
'''
parts = [definition(wifi, 'void '+name+'(') for name in
         ('startRescueAp', 'stopRescueAp', 'superviseWifi', 'serviceOta')]
parts.extend([definition(drive, 'int applyThrottleActuation('),
              definition(drive, 'uint8_t resolveAppliedBrakePercent(')])
with tempfile.TemporaryDirectory() as tmp:
    target = Path(tmp) / 'test'
    subprocess.run(['g++', '-Wall', '-Wextra', '-Werror', '-std=c++17', '-I',
                    str(ROOT / 'include'), '-x', 'c++', '-', '-o', str(target)],
                   input='\n'.join([stubs, *parts, checks]), text=True, check=True)
    subprocess.run([target], check=True)
print('PASS: AP retry, recovery, authenticated OTA dispatch gate, brake and throttle')
