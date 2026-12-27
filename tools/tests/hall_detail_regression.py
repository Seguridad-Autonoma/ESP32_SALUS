"""Run the actual IRQ classifier with a fake GPIO sample, and emit a wire vector."""
from pathlib import Path
import subprocess
import tempfile

from uart_tx_no_battery_regression import ROOT, definition


code = r"""
// Reproduce the Arduino.h macro present in the PlatformIO build.
#include <stdint.h>
uint16_t makeWord(uint8_t hi, uint8_t lo) { return (hi << 8) | lo; }
#define word(...) makeWord(__VA_ARGS__)
#include "traction_trace.h"
#include <cassert>
#include <cstdio>
#include "hall_observer.cpp"
int reads = 0;
struct {struct {operator uint32_t() const {++reads;return value;} uint32_t value;} in;} GPIO;
void setPins(uint8_t v) {
    GPIO.in.value=((v&1u)<<26)|((v&2u)<<26)|((v&4u)<<12);
}
uint32_t clockUs = 0;
uint32_t micros() {return clockUs;}
#include "hall_speed.cpp"
"""
comms = (ROOT / 'src/pi_comms.cpp').read_text()
code += definition(comms, 'uint8_t crc8_maxim(')
code += '\nconstexpr uint16_t kSpeedTelemetryNotAvailable = 0xffff;\n'
code += definition(comms, 'uint16_t encodeSpeedTelemetryFromHall(')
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
    g_config.pinA=26; g_config.pinB=27; g_config.pinC=14;
    for (int low=0;low<=1;++low) {
        g_config.activeLow=low;
        for (int mask=0;mask<8;++mask) {
            setPins(mask); reads=0;
            assert(readHallMaskFromPins()==(low ? 7-mask : mask));
            assert(reads==1);
        }
    }
    setPins(1);
    assert(hallSpeedInit({26,27,14,false,false,8,10.f,.45f,500000}));
    HallWindow w;
    HallSpeedSnapshot h0{};
    auto tick = [&](int mask, uint32_t dt){
        clockUs += dt;
        setPins(mask);
        onHallSensorChange();
        assert(hallSpeedGetSnapshot(h0, &w));
    };
    uint8_t n;
    clockUs = UINT32_MAX - 9000;
    tick(5, 1000);
    assert(!w.span(n) && !n);
    for(int mask: {4,6,2,3,1,5}) tick(mask,4000);
    assert(w.span(n)==24000 && n==6);
    tick(4,3000);
    assert(w.span(n)==23000 && n==6);
    assert(fabsf(h0.speedMps - PI*.45/240/.003)<1e-5);
    HallObservation pair{};
    pair.measure(w, fabsf(h0.speedMps), h0.transitionPeriodUs);
    assert(pair.intervals==6 && fabsf(pair.candidate-PI*.45/240*6/.023)<1e-5);
    tick(6,30000);
    assert(w.span(n)==37000 && n==3);
    tick(2,45000);
    assert(w.span(n)==45000 && n==1);
    pair.measure(w, fabsf(h0.speedMps), h0.transitionPeriodUs);
    assert(fabsf(pair.candidate-h0.speedMps)<1e-6);
    tick(6,1000);
    assert(!w.span(n) && h0.direction==HallDirection::kReverse);
    tick(4,3000);
    assert(w.span(n)==3000 && n==1);
    tick(4,100);
    assert(!w.span(n) && h0.transitionPeriodUs==3000);
    tick(5,2000);
    tick(1,2000);
    tick(6,2000);
    assert(!w.span(n));
    tick(0,2000);
    assert(!w.span(n));
    tick(7,2000);
    assert(!w.span(n));
    tick(1,100);
    tick(5,2000);
    tick(4,2000);
    assert(w.span(n)==2000);
    clockUs+=500001;
    assert(hallSpeedGetSnapshot(h0,&w) && !w.span(n) && h0.speedMps==0);
    tick(6,2000);
    assert(!w.span(n));
    hallSpeedResetStats();
    assert(hallSpeedGetSnapshot(h0,&w) && !w.span(n));
    // First edge is an anchor, including at micros() == 0.
    g_hallMask=1;
    clockUs=UINT32_MAX;
    tick(5,1);
    assert(!h0.hasTransition);
    tick(4,4000);
    assert(h0.transitionPeriodUs==4000 && encodeSpeedTelemetryFromHall(h0,true)==147);
    const auto accepted=h0.lastTransitionUs;
    tick(6,12);
    tick(4,12);
    assert(h0.transitionsInvalidJump==2 && h0.transitionsOk==1);
    assert(h0.lastTransitionUs==accepted && h0.transitionAgeUs==24);
    assert(h0.direction==HallDirection::kForward && !w.span(n));
    assert(encodeSpeedTelemetryFromHall(h0,true)==147);
    tick(6,3976);
    assert(h0.transitionsOk==1 && h0.transitionAgeUs==4000 && !w.span(n));
    tick(2,1413);
    assert(h0.transitionsOk==2 && h0.transitionPeriodUs==1413);
    assert(w.span(n)==1413 && n==1 && encodeSpeedTelemetryFromHall(h0,true)==417);
    // Never combine a rejected 499 us with the next 500 us to publish 999 us.
    tick(3,499);
    tick(1,500);
    assert(h0.transitionPeriodUs==1413 && h0.transitionAgeUs==999);
    tick(5,500);
    assert(h0.transitionPeriodUs==500 && h0.transitionsOk==3);
    tick(1,3000);
    assert(h0.direction==HallDirection::kReverse && encodeSpeedTelemetryFromHall(h0,true)==196);
    for(int i=0;i<50000;++i) tick(i%2 ? 1 : 5,12);
    assert(h0.transitionAgeUs==600000 && h0.transitionsOk==4 && !w.span(n));
    assert(!h0.speedMps && h0.transitionsInvalidJump==50003);
    tick(3,3000);
    assert(!h0.speedMps && h0.transitionAgeUs==603000);
    tick(2,3000);
    assert(h0.transitionPeriodUs==3000 && h0.direction==HallDirection::kReverse);
    // A measurement at zero after rollover must also expire.
    hallSpeedResetStats();
    clockUs=UINT32_MAX-500;
    tick(3,1);
    tick(1,500);
    assert(h0.lastTransitionUs==0 && h0.hasTransition && h0.transitionPeriodUs==500);
    clockUs+=500001;
    assert(hallSpeedGetSnapshot(h0,&w) && !h0.speedMps);
    hallSpeedResetStats();
    HallShadow filter;
    HallObservation r{};
    r.intervals=6; r.candidate=1.f;
    filter.update(r,1,.035f,4.f);
    assert(r.ema35==1.f);
    r.candidate=1.4f;
    filter.update(r,1,.035f,4.f);
    assert(fabsf(r.ema35-1.2f)<1e-6);
    r.candidate=3.f;
    filter.update(r,1,.035f,4.f);
    assert(fabsf(r.ema35-1.55f)<1e-6);
    filter.update(r,2,.035f,4.f);
    assert(r.ema35==3.f);
    r.intervals=0;
    filter.update(r,2,.035f,4.f);
    assert(isnan(r.ema35));
    for(unsigned j=0;j<130;++j){r.ms=j; hallObserverRecord(r);}
    assert(hallObserverNext()==130 && !hallObserverRead(1,r));
    assert(hallObserverRead(2,r) && r.ms==2);
    assert(hallObserverRead(129,r) && r.ms==129 && !hallObserverRead(130,r));
    g_config.activeLow=false;
    g_hallMask=1;
    for (uint8_t v: {5,4,4,0,7,1,6}) {
        clockUs+=500; setPins(v);
        onHallSensorChange();
    }
    assert(g_detail.zero==1 && g_detail.seven==1 && g_detail.repeated==1);
    assert(g_transitionsInvalidState==3 && g_transitionsInvalidJump==2);
    assert(g_transitionsOk==1 && g_transitionPeriodUs==500 && g_detail.edge==14);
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
    (Path(tmp)/'soc').mkdir()
    (Path(tmp)/'soc/gpio_struct.h').touch()
    (Path(tmp)/'Arduino.h').write_text('''#pragma once
#include <stdint.h>
#define IRAM_ATTR
#define PI 3.141592653589793
#define INPUT 0
#define CHANGE 0
#define pinMode(...)
#define attachInterrupt(...)
#define portMUX_TYPE int
#define portMUX_INITIALIZER_UNLOCKED 0
#define portENTER_CRITICAL(x) (void)(x)
#define portEXIT_CRITICAL(x) (void)(x)
#define portENTER_CRITICAL_ISR portENTER_CRITICAL
#define portEXIT_CRITICAL_ISR portEXIT_CRITICAL
''')
    test = Path(tmp) / 'trace'
    subprocess.run(['g++', '-std=c++17', '-Wall', '-Werror', '-fsanitize=undefined',
                    '-include', 'initializer_list', '-I', tmp, '-I', str(ROOT/'src'), '-I', str(ROOT / 'include'),
                    '-x', 'c++', '-', '-o', str(test)], input=code, text=True, check=True)
    subprocess.run([str(test)], check=True)
