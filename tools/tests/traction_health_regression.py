"""Run firmware safety and wire logic without a device, serial port, or NVS."""
from pathlib import Path
import subprocess
import tempfile

from uart_tx_no_battery_regression import ROOT, definition

main = (ROOT / "src/main.cpp").read_text()
rx = (ROOT / "src/pi_comms.cpp").read_text()
drive = (ROOT / "src/quad_functions.cpp").read_text()
constants = main[main.index("constexpr float SPEED_PID_KP"):main.index("constexpr uint8_t THROTTLE_PWM_PIN")]
config = main[main.index("        SPEED_PID_MAX_MPS,"):main.index("        SPEED_PID_BRAKE_DEADBAND_PERCENT,")]
config += "SPEED_PID_BRAKE_DEADBAND_PERCENT"
source = r"""
#include <cassert>
#include <cstdio>
#include <cstring>
#include "speed_pid.h"
#include "sensor_history.h"
#include "traction_guard.h"
""" + constants + "SpeedPidConfig config{" + config + "};\n"
source += rx[rx.index("constexpr uint8_t kHeaderRx"):rx.index("constexpr uint32_t kPiRxWakeTimeoutFactor")]
source += definition(rx, "uint8_t crc8_maxim(")
source += definition(rx, "struct FrameParser {") + ";\n"
source += r"""
enum class SpeedControlSource { kNone, kPiSpeedPid };
enum class DriveThrottleInhibitReason { kNone };
bool quadBrakeApplyControl(int) { return false; }
bool inhibited(bool owner, bool commandFromPwmOverride, bool directionValid,
               bool directionSwitching, int appliedBrakePercent, float speedTargetRawMps,
               TractionGuard traction, bool toleratedMask = false) {
    int commandValue = 10;
    bool throttleInhibit = false;
    auto inhibitReason = DriveThrottleInhibitReason::kNone;
    auto speedControlSource = owner ? SpeedControlSource::kPiSpeedPid : SpeedControlSource::kNone;
""" + drive[drive.index("    const bool authorizedThrottle"):drive.index("    QuadDriveRuntimeSnapshot driveRuntime")] + r"""
    return throttleInhibit;
}
int main() {
    TractionGuard guard;
    assert(inhibited(false, false, true, false, 0, 1, guard));
    assert(inhibited(true, false, true, false, 0, 0, guard));
    assert(!inhibited(true, false, true, false, 0, 1, guard));
    assert(inhibited(true, false, true, true, 0, 1, guard));
    assert(!inhibited(false, true, true, false, 0, 0, guard));
    assert(inhibited(false, true, false, false, 0, 0, guard));
    assert(inhibited(false, true, true, false, 1, 0, guard));
    guard.observe(10, true, false, true, false, false);
    assert(!guard.blocked);
    guard.observe(20, true, false, true, true, true);
    assert(guard.tolerateMask(true, true, 100000));
    assert(!guard.tolerateMask(true, true, 100001));
    assert(!guard.tolerateMask(false, true, 10));
    assert(!guard.tolerateMask(true, false, 10));
    assert(!inhibited(true, false, false, false, 0, 1, guard, true));
    assert(inhibited(true, false, false, true, 0, 1, guard, true));
    assert(inhibited(true, false, false, false, 1, 1, guard, true));
    guard.lastCommand = 25;
    int cmd = 50;
    guard.limitOnNoise(true, false, cmd);
    assert(cmd == 25);
    cmd = 12;
    guard.limitOnNoise(true, false, cmd);
    assert(cmd == 12);
    guard.lastCommand = 12;
    cmd = 50;
    guard.limitOnNoise(false, false, cmd);
    assert(cmd == 12);
    cmd = 50;
    guard.limitOnNoise(false, true, cmd);
    assert(cmd == 50);
    guard.observe(530, true, false, true, false, false);
    assert(guard.blocked && inhibited(false, true, true, false, 0, 1, guard));
    guard.observe(540, false, true, true, false, false);
    guard.observe(570, true, false, true, true, true);
    assert(guard.blocked);
    guard.observe(0xffffff00, false, true, true, false, false);
    guard.observe(743, false, true, true, false, false);
    assert(guard.blocked);
    guard.observe(744, false, true, true, false, false);
    assert(!guard.blocked);
    guard.assisted = true;
    guard.observe(800, true, false, true, true, false);
    assert(guard.blocked);

    assert(speedPidInit({SPEED_PID_KP, SPEED_PID_KI, SPEED_PID_KD}, config));
    for (int profile=0; profile<2; ++profile) {
        if (profile) {
            assert(speedPidSetRampRateMps2(2.8f));
            assert(speedPidSetThrottleSlewUpPctPerSec(50));
            assert(speedPidSetThrottleBaseAtZeroMpsPercent(30));
            assert(speedPidSetThrottleBaseActivationMinMps(.03f));
        }
        SpeedPidControlOutput out{};
        for (int i=0;i<70;++i) assert(speedPidCompute(1.2f,0,true,false,.03f,out));
        assert(out.throttlePercent > 15);
        assert(speedPidCompute(0,0,true,false,.03f,out));
        assert(out.throttlePercent == 0 && out.throttleCmdFilteredPercent == 0);
    }

    // Inject feedback, not a plant model. Inspect the firmware response to a
    // constant tracking error using the calibration read on 2026-12-21.
    const float targets[] = {.525f, 1.2f, 1.6f, 1.7f};
    const float offsets[] = {-.26f, 0, .6f};
    for (float target: targets) for (float offset: offsets) {
        speedPidReset();
        SpeedPidControlOutput sample{};
        for (int tick=1; tick<=667; ++tick) {
            assert(speedPidCompute(target, target+offset, true, false, .03f, sample));
            assert(sample.throttlePercent >= 0 && sample.throttlePercent <= 100);
            assert(!sample.failsafeActive);
            if (tick==167 || tick==333 || tick==667) {
                fprintf(stderr,"%.3f,%.3f,%.2f,%.3f,%.3f,%.3f,%.3f,%.3f,%.3f\n",
                        target,target+offset,tick*.03f,sample.targetRampedMps,
                        sample.pTerm,sample.iTerm,sample.throttleBasePercent,
                        sample.throttlePercent,sample.brakePercent);
            }
        }
        if (offset > 0) assert(sample.throttlePercent == 0);
        if (offset < 0) assert(sample.pTerm > 0 && sample.iTerm > 0);
        assert(speedPidCompute(0,0,true,false,.03f,sample));
        assert(sample.throttlePercent == 0);
    }

    uint8_t frame[7]{};
    bool malformed=false;
    for (int steer=-100; steer<=100; ++steer) for(int speed=10;speed<=400;++speed) {
        uint8_t cmd[7]={0xaa,0x22,uint8_t(steer),uint8_t(speed),uint8_t(speed>>8),0,0};
        cmd[6]=crc8_maxim(cmd,6);
        FrameParser parser;
        for(int i=0;i<7;++i) assert(parser.feed(cmd[i],frame,malformed)==(i==6));
        assert(!memcmp(cmd,frame,7));
    }
    uint8_t stop[7]={0xaa,0x21,0,0,0,100,0};
    stop[6]=crc8_maxim(stop,6);
    for(int split=1;split<7;++split) {
        FrameParser parser;
        for(int i=0;i<split;++i) parser.feed(stop[i],frame,malformed);
        bool found=false;
        for(auto b:stop) if(parser.feed(b,frame,malformed)) {
            if(crc8_maxim(frame,6)!=frame[6]) parser.recover();
            else found=!memcmp(stop,frame,7);
        }
        assert(found);
    }

    SensorHistory history(123);
    uint8_t wire[SensorHistory::WireSize]{};
    assert(!history.due(499) && history.due(500));
    history.observe(250,3,0,0,0);
    history.encode(500,wire,crc8_maxim);
    for(auto b:wire) printf("%02x",b);
    puts("");
    for(unsigned i=1; i<=10000; ++i) history.observe(500+i,3,0,0,0);
    assert(history.sequence==1);
    for(unsigned i=1;i<=100;++i) history.observe(11000+i,i%2,1,0,0);
    assert(history.count==32 && history.sequence==101);
    bool seen[32]{};
    for(int i=1;i<=33;++i) {
        history.encode(12000+500*i,wire,crc8_maxim);
        int seq=(wire[17]&15)*16+(wire[18]&15);
        assert(seq>=70 && seq<=101);
        seen[seq-70]=true;
    }
    for(bool present:seen) assert(present);
    history.observe(30000,0,1,5,4);
    assert(history.mask==6);
    history.observe(31000,0,1,5,4);
    assert(history.mask==0);
}
"""
with tempfile.TemporaryDirectory() as tmp:
    work = Path(tmp)
    (work / "Arduino.h").write_text("#include <cstddef>\n#include <cstdint>\n")
    (work / "freertos").mkdir()
    (work / "freertos/FreeRTOS.h").write_text("""
#define portMUX_TYPE int
#define portMUX_INITIALIZER_UNLOCKED 0
#define portENTER_CRITICAL(x) ((void)(x))
#define portEXIT_CRITICAL(x) ((void)(x))
""")
    (work / "Preferences.h").write_text("""
struct Preferences {
    bool begin(const char*,bool){return false;}
    void end(){}
#define PREF(X,T) T get##X(const char*,T v){return v;} size_t put##X(const char*,T){return 0;}
    PREF(UInt,uint32_t)
    PREF(Float,float)
    PREF(UShort,uint16_t)
    PREF(Bool,bool)
};
""")
    (work / "test.cpp").write_text(source)
    subprocess.run(["g++", "-std=c++17", "-I", str(work), "-I", str(ROOT / "include"),
                    str(work / "test.cpp"), str(ROOT / "src/speed_pid.cpp"),
                    "-o", str(work / "test")], check=True)
    subprocess.run([str(work / "test")], check=True)
