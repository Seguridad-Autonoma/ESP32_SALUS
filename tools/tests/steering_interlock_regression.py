"""Exercise real final drive arbitration with simulated AS5600, clock and PWM."""
from pathlib import Path
import subprocess
import tempfile
from uart_tx_no_battery_regression import definition

root = Path(__file__).resolve().parents[2]
source = (root / 'src/quad_functions.cpp').read_text()
start = source.index('    const auto finalSteering =')
end = source.index('    const DriveThrottleInhibitReason inhibitReason =', start)
stubs = r'''
#include <cassert>
#include "steering_interlock.h"
using S = SteeringInterlock;
S health;
AngleGuard guard;
uint32_t now;
S::State steeringHealth() { return health.check(now); }
namespace otaGuard { bool active() { return false; } }
int g_lastDuty;
void quadThrottleStop() { g_lastDuty = 0; }
int quadThrottleUpdate(int command) { return command; }
void speedPidReset() {}
void feed(uint16_t raw, unsigned elapsed=30) {
  now += elapsed;
  health.sample(guard.sample(raw), now);
}
void reset(uint32_t t) {
  health = {}; guard = {}; now = t;
  assert(steeringHealth() == S::Starting);
  feed(2048); feed(2048); assert(steeringHealth() == S::Starting);
  feed(2048); assert(steeringHealth() == S::Ready);
}
'''
drive = r'''
void checkOutputs(S::State steering, int mask, bool cut, int brake) {
    bool throttleInhibit = false;
    int commandValue = (mask & 1) ? -99 : 99;
    bool rcSafetyLockActive = false, stoppingReverse = false, uartFailsafe = mask & 8;
    bool piBlocksRc = mask & 2, piEstopActive = false;
    uint8_t piBrakePercent=0, rcBrakePercent=0, overspeedBrakePercent=0;
    bool brakeOverrideEnabled = mask & 4;
    uint8_t brakeOverridePercent = 0;
''' + source[start:end] + r'''
    assert(steeringTrip == S::tripped(steeringHealth()));
    assert(appliedBrakePercent == brake);
    assert(throttleInhibit == cut);
    assert(applyThrottleActuation(throttleInhibit, commandValue) == (cut ? 0 : commandValue));
}
int main() {
  for (unsigned wrap : {0u, 0xffffff00u}) {
    for (int mask=0; mask<8; ++mask) {
      health = {};
      checkOutputs(S::Starting,mask,true,100);
      reset(wrap);
      checkOutputs(S::Ready,mask | 8,true,100);
      checkOutputs(S::Ready,mask,false,0);
      feed(0x1800);
      checkOutputs(S::Ready,mask,true,0);
      feed(2048); feed(2048);
      checkOutputs(S::Holding,mask,true,0);
      feed(2048);
      checkOutputs(S::Ready,mask,false,0);
      feed(0xffff);
      checkOutputs(S::Ready,mask,true,0);
      feed(2048); feed(2048); feed(2048);
      checkOutputs(S::Ready,mask,false,0);
      feed(0xffff);
      assert(steeringHealth() == S::SensorTrip);
      for (int j=0; j<200; ++j) {
        feed(2048);
        checkOutputs(steeringHealth(),mask,true,100);
      }
      for (unsigned raw : {0xffffu,0x1800u,0x700u}) {
        reset(wrap);
        for (int recovered=0; recovered<3; ++recovered) {
          reset(wrap);
          feed(raw);
          for (int n=0; n<recovered; ++n) feed(2048);
          feed(raw);
          checkOutputs(S::Ready,mask,true,100);
        }
        // Recovered faults at 0 and 500 ms. The left boundary is open.
        for (unsigned gap : {499u,500u,501u}) {
          reset(wrap);
          feed(raw);
          for (int i=0; i<16; ++i) feed(2048);
          feed(raw,20);
          checkOutputs(S::Ready,mask,true,0);
          for (int i=0; i<16; ++i) feed(2048);
          feed(raw,gap-480);
          checkOutputs(S::Ready,mask,true,gap<500 ? 100 : 0);
          if (gap>=500) {
            feed(2048); feed(2048); feed(2048);
            checkOutputs(S::Ready,mask,false,0);
            feed(raw);
            checkOutputs(S::Ready,mask,true,100);
          }
        }
      }
      reset(wrap);
      now += 119; assert(steeringHealth() == S::Ready);
      ++now;
      assert(applyThrottleActuation(false, 100) == 0);
      assert(steeringHealth() == S::StaleTrip);
      checkOutputs(S::Ready,mask,true,100);
      reset(wrap); feed(2048,120);
      assert(steeringHealth() == S::StaleTrip);
      reset(wrap); feed(0xffff); feed(2048,40); feed(2048,40); feed(2048,39);
      checkOutputs(S::Ready,mask,false,0);
      feed(0xffff); feed(2048,40); feed(2048,40); feed(2048,40);
      checkOutputs(S::Ready,mask,true,100);
      reset(wrap); feed(0xffff); feed(2048,40); feed(2048,40); feed(2048,40);
      checkOutputs(S::Ready,mask,true,100);
      reset(wrap); feed(0xffff);
      for (int i=0;i<34;++i) feed(2048);
      feed(0xffff); assert(steeringHealth()==S::Holding);
      checkOutputs(S::Holding,mask,true,0);
      assert(resolveAppliedBrakePercent(false,true,true,0,0,0,false,0)==100);
      assert(resolveAppliedBrakePercent(false,true,false,60,0,0,false,0)==60);
    }
  }
}
'''
with tempfile.TemporaryDirectory() as tmp:
    exe = Path(tmp) / 'run'
    code = '#include <initializer_list>\n' + stubs
    for signature in ('uint8_t resolveAppliedBrakePercent(', 'int applyThrottleActuation('):
        code += definition(source, signature) + '\n'
    subprocess.run(['g++','-std=c++11','-Wall','-Wextra','-Werror','-fsanitize=undefined',
                    '-fno-sanitize-recover','-I',str(root/'include'),'-x','c++','-','-o',str(exe)],
                   input=code+drive,text=True,check=True)
    subprocess.run([str(exe)],check=True)
print('Steering interlock and drive output simulation PASS')
