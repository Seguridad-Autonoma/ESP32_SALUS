"""Run the actual IRQ classifier with a fake GPIO sample, and emit a wire vector."""
from pathlib import Path
import subprocess
import tempfile

from uart_tx_no_battery_regression import ROOT, definition

src = (ROOT / 'src/hall_speed.cpp').read_text()
code = r"""
#include "traction_trace.h"
#include <cassert>
#include <cstdio>
#define IRAM_ATTR
#define portENTER_CRITICAL_ISR(x)
#define portEXIT_CRITICAL_ISR(x)
struct {bool directionInverted;} g_config{};
uint8_t pins;
uint32_t micros() {static uint32_t us; return us+=100;}
uint8_t readHallMaskFromPins() {return pins;}
""" + src[src.index('HallDetail g_detail'):src.index('portMUX_TYPE g_mux')]
for signature in ('int8_t IRAM_ATTR hallMaskToSequenceIndex(',
                  'int8_t IRAM_ATTR directionSignFromTransition(',
                  'void IRAM_ATTR onHallSensorChange('):
    code += definition(src, signature)
code += definition((ROOT / 'src/pi_comms.cpp').read_text(), 'uint8_t crc8_maxim(')
code += r"""
struct Hall {
    uint32_t transitionsInvalidState=3, transitionsInvalidJump=2, transitionsOk=17;
    uint32_t transitionPeriodUs=5310, transitionAgeUs=5;
    bool hasTransition=true;
    uint8_t hallMask=4;
    HallDetail detail{};
};
struct Drive {
    float speedTargetSignedMps=-1.2;
    bool directionSwitching=false;
    uint8_t appliedBrakePercent=0;
    DriveDetail detail{};
};
int main(){
    g_hallMask=1;
    for (uint8_t v: {5,4,4,0,7,1,6}) {
        pins=v;
        onHallSensorChange();
    }
    assert(g_detail.zero==1 && g_detail.seven==1 && g_detail.repeated==1);
    assert(g_transitionsInvalidState==3 && g_transitionsInvalidJump==2);
    assert(g_transitionsOk==1 && g_transitionPeriodUs==100 && g_detail.edge==14);
    Hall h;
    h.detail=g_detail;
    Drive d;
    d.detail={980,1.1f,.39f,.35f,7,-2,0,35,131,36,0};
    TractionTrace trace;
    uint8_t wire[TractionTrace::WireSize];
    assert(trace.due(1000,h,d));
    trace.encode(wire,123,1000,4700,h,d,0x19,-2010,crc8_maxim);
    assert(!trace.due(1124,h,d) && trace.due(1125,h,d));
    d.speedTargetSignedMps=0;
    h.hasTransition=false;
    assert(!trace.due(2999,h,d) && trace.due(3000,h,d));
    ++h.transitionsInvalidState;
    assert(trace.due(1125,h,d));
    for(unsigned char b : wire) printf("%02x",b);
    puts("");
}
"""
with tempfile.TemporaryDirectory() as tmp:
    test = Path(tmp) / 'trace'
    subprocess.run(['g++', '-std=c++17', '-Wall', '-Werror', '-fsanitize=undefined',
                    '-include', 'initializer_list', '-I', str(ROOT / 'include'),
                    '-x', 'c++', '-', '-o', str(test)], input=code, text=True, check=True)
    subprocess.run([str(test)], check=True)
