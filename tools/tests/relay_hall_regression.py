from pathlib import Path
import subprocess as sp,tempfile
src=(Path(__file__).resolve().parents[2]/'src/quad_functions.cpp').read_text()
fn=src[src.index('bool updateDirectionState(TickType_t nowTick'):src.index('void getDirectionState(',src.index('bool updateDirectionState(TickType_t nowTick'))]
code=r'''
#include <cstdint>
#include <cassert>
#define LOW 0
#define portENTER_CRITICAL(x)
#define portEXIT_CRITICAL(x)
#define pdMS_TO_TICKS(x) x
using TickType_t=uint32_t;
struct HallSpeedSnapshot{bool driverReady=true;int hallMask=6;uint32_t isrCount=0;struct{uint32_t repeated=0;}detail;};
enum class QuadDriveDirection{kForward,kReverse};
enum class ReverseSwitchPhase{kIdle,kPreDelay,kPostDelay};
bool g_reverseInitialized=true,g_reverseRelayEnergized=false;
auto g_reverseSwitchPhase=ReverseSwitchPhase::kIdle;
auto g_reverseCurrentDirection=QuadDriveDirection::kForward,g_reverseRequestedDirection=QuadDriveDirection::kReverse;
struct{unsigned preSwitchDelay=100,postSwitchDelay=100,relayPin=1;}g_reverseConfig;
unsigned g_reversePhaseStartTick=0,writes=0;
bool directionToRelayEnergized(QuadDriveDirection d){return d==QuadDriveDirection::kReverse;}
int relayLevelFromEnergized(bool on){return on;}
void digitalWrite(int,int){writes++;}
'''+fn+r'''
int main(){
HallSpeedSnapshot h;
for(int i=0;i<=1000;i+=10){h.isrCount+=7;h.detail.repeated+=7;updateDirectionState(i,h);assert(writes==(i==1000));}
updateDirectionState(1200,h);
g_reverseRequestedDirection=QuadDriveDirection::kForward;
assert(updateDirectionState(1300,h));
h.isrCount++;
updateDirectionState(2250,h);
updateDirectionState(3249,h);assert(writes==1);
h.hallMask=7;updateDirectionState(3250,h);assert(writes==1);
h.hallMask=6;h.isrCount++;updateDirectionState(3260,h);
updateDirectionState(4259,h);assert(writes==1);
updateDirectionState(4260,h);assert(writes==2);
}
'''
with tempfile.TemporaryDirectory() as d:
 sp.run(['g++','-std=c++14','-x','c++','-','-o',d+'/relay'],input=code,text=True,check=True)
 sp.run([d+'/relay'],check=True)
 print('PASS relay')
