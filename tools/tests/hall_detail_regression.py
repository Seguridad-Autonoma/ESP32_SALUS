"""Run the actual IRQ classifier with a fake GPIO sample, and emit a wire vector."""
from pathlib import Path
import subprocess
import tempfile

from uart_tx_no_battery_regression import ROOT, definition

src = (ROOT / 'src/hall_speed.cpp').read_text()
code = r"""
// Reproduce the Arduino.h macro present in the PlatformIO build.
#include <stdint.h>
uint16_t makeWord(uint8_t hi, uint8_t lo) { return (hi << 8) | lo; }
#define word(...) makeWord(__VA_ARGS__)
#include "traction_trace.h"
#include <cassert>
#include <cstdio>
#define IRAM_ATTR
#define portENTER_CRITICAL_ISR(x)
#define portEXIT_CRITICAL_ISR(x)
struct {bool directionInverted, activeLow; uint8_t pinA=26,pinB=27,pinC=14;} g_config{};
int reads=0;
struct {struct {operator uint32_t() const {++reads;return value;} uint32_t value;} in;} GPIO;
void setPins(uint8_t v) {
    GPIO.in.value=((v&1u)<<26)|((v&2u)<<26)|((v&4u)<<12);
}
uint8_t pins;
uint32_t micros() {static uint32_t us; return us+=100;}

""" + src[src.index('HallDetail g_detail'):src.index('portMUX_TYPE g_mux')]
for signature in ('uint8_t IRAM_ATTR readHallMaskFromPins(',
                  'int8_t IRAM_ATTR hallMaskToSequenceIndex(',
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
    for (int low=0;low<=1;++low) {
        g_config.activeLow=low;
        for (int mask=0;mask<8;++mask) {
            setPins(mask); reads=0;
            assert(readHallMaskFromPins()==(low ? 7-mask : mask));
            assert(reads==1);
        }
    }
    g_config.activeLow=false;
    g_hallMask=1;
    for (uint8_t v: {5,4,4,0,7,1,6}) {
        setPins(v);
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
    auto read16 = [&](int offset) {
        auto byteAt = [&](int i) {
            return ((wire[1+2*i] & 15) << 4) | (wire[2+2*i] & 15);
        };
        return byteAt(offset) | (byteAt(offset+1) << 8);
    };
    assert(read16(0)==123 && read16(4)==1000 && read16(8)==1);
    assert(read16(10)==17 && read16(12)==1 && read16(14)==1);
    assert(read16(16)==1 && read16(18)==2 && read16(23)==5310);
    assert(int16_t(read16(25))==-1200 && read16(27)==1100);
    assert(read16(29)==39 && read16(31)==35);
    trace.encode(wire,0x1234abcd,0x56789abc,4700,h,d,0x19,-2010,crc8_maxim);
    assert(read16(0)==0xabcd && read16(2)==0x1234);
    assert(read16(4)==0x9abc && read16(6)==0x5678 && read16(8)==2);
}
"""
with tempfile.TemporaryDirectory() as tmp:
    test = Path(tmp) / 'trace'
    subprocess.run(['g++', '-std=c++17', '-Wall', '-Werror', '-fsanitize=undefined',
                    '-include', 'initializer_list', '-I', str(ROOT / 'include'),
                    '-x', 'c++', '-', '-o', str(test)], input=code, text=True, check=True)
    subprocess.run([str(test)], check=True)
