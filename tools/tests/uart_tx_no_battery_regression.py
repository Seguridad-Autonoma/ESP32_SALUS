#!/usr/bin/env python3
"""Run the production TX loop with inert host I/O, without flashing hardware.

Tests the actual packet writer for 200 scheduler cycles, including invalid Hall
and steering sentinels, ESTOP flags, CRC and the absence of battery-side writes.
Peripheral I/O and sensor inputs are mocked; this is not an RC/failsafe HIL test.
"""
from pathlib import Path
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[2]


def definition(source, signature):
    start = source.index(signature)
    opening = source.index('{', start)
    depth = 0
    for index in range(opening, len(source)):
        if source[index] == '{':
            depth += 1
        elif source[index] == '}':
            depth -= 1
            if depth == 0:
                return source[start:index + 1]
    raise ValueError(f'Unclosed definition: {signature}')


def main():
    source = (ROOT / 'src/pi_comms.cpp').read_text()
    stubs = r'''
#include <cassert>
#include <cmath>
#include <cstdlib>
#include <fstream>
using std::isfinite;
namespace otaGuard {
enum class Signal { Telemetry };
enum class Mode { Trial, Maintenance, Recovery };
struct ModeState {
    Mode current = Mode::Trial;
    Mode load() const { return current; }
} mode;
bool updating = false;
unsigned pulses = 0;
bool active() { return updating; }
void pulse(Signal, bool ok) { assert(ok && updating); ++pulses; }
}
#include <cstdint>
#include <cstddef>
#include <vector>
#include <array>
#include <cstring>
using TickType_t = uint32_t;
constexpr int portTICK_PERIOD_MS = 1;
constexpr TickType_t pdMS_TO_TICKS(int value) { return value; }
struct PiCommsConfig { TickType_t txTaskPeriod; int uartNum; };
#include "sensor_history.h"
#include "traction_trace.h"
#include "steering_trace.h"
struct QuadDriveRuntimeSnapshot {
    bool valid = true, directionSwitching = false;
    float speedTargetSignedMps = -1.2;
    uint8_t appliedBrakePercent = 0;
    DriveDetail detail{};
};
unsigned traces = 0;
struct HallSpeedSnapshot {
    uint8_t hallMask = 1;
    bool hasTransition = false;
    uint32_t transitionsOk = 0, transitionPeriodUs = 0, transitionAgeUs = 0;
    HallDetail detail{};
    uint32_t transitionsInvalidJump = 0, transitionsInvalidState = 0;
};
enum class SteeringInterlock { Ready, Holding, StaleTrip, SensorTrip };
SteeringInterlock interlock = SteeringInterlock::Ready;
SteeringInterlock steeringHealthSnapshot() { return interlock; }
uint32_t esp_random() { return 123; }
constexpr uint16_t kSpeedTelemetryNotAvailable = 65535;
constexpr int16_t kSteerTelemetryNotAvailable = INT16_MIN;
unsigned healthFrames = 0;
enum class SystemDiagTaskId { kPiUartTx };
constexpr uint8_t kHeaderTx = 0x55;
constexpr size_t kTxFrameSize = 8;
bool g_initialized = true;
uint32_t ticks = 0;
bool diagnostics = false;
unsigned diagnosticFrames = 0;
constexpr size_t kSteeringWireSize = 25;
constexpr int ESP_OK = 0;
uint32_t millis() { return ticks; }
bool steeringDiagnosticReplyPending() { return diagnostics; }
int uart_wait_tx_done(int, int) { return ticks % 500 == 0 ? 1 : ESP_OK; }
bool steeringDiagnosticResponse(uint8_t (&frame)[kSteeringWireSize], uint32_t now) {
    if (now % 250 != 0) return false;
    frame[0] = 0xF2;
    for (size_t i = 1; i < kSteeringWireSize; ++i) frame[i] = 0x60;
    return true;
}
std::vector<std::array<uint8_t, 8>> frames;
TickType_t xTaskGetTickCount() { return ticks; }
int64_t esp_timer_get_time() { return 0x100000000LL + ticks * 1000; }
uint32_t micros() { return ticks * 1000; }
void broadcastIf(bool, const char*) {}
void vTaskDelete(void*) {}
bool hallSpeedGetSnapshot(HallSpeedSnapshot&) { return frames.size() % 2 == 0; }
uint8_t encodeStatusFlags(uint8_t&, uint8_t& brake, uint8_t&, QuadDriveRuntimeSnapshot&) {
    brake = frames.size() % 2 == 0 ? 20 : 100;
    return frames.size() % 2 == 0 ? 0x21 : 0x07;
}
uint16_t encodeSpeedTelemetryFromHall(const HallSpeedSnapshot&, bool ok) {
    return ok ? 123 : 0xFFFF;
}
struct PidRuntimeSnapshot {
    bool valid = true, sensorValid = false, limitLeftActive = false, limitRightActive = false;
    float measuredDeg = 88.77f;
    int64_t angleReadEndUs = 0;
    uint32_t angleReadTimeUs = 222, angleAttempts = 0, angleFaults = 0;
};
struct SteeringCalibrationData { bool initialized = true; float adjustedCenterDeg = 90; };
SteeringCalibrationData steeringCalibrationSnapshot() { return {}; }
float wrapAngleDegrees(float deg) { return deg; }
bool pidGetRuntimeSnapshot(PidRuntimeSnapshot& sample) {
    sample.sensorValid = frames.size() % 2 == 0;
    sample.angleReadEndUs = esp_timer_get_time() - (ticks % 30) * 1000 - 123;
    sample.angleAttempts = ticks / 30 + 1;
    sample.angleFaults = ticks / 300;
    return true;
}
std::vector<uint8_t> wire;
unsigned steeringFrames = 0, lastSteeringMs = 0;
uint8_t crc8_maxim(const uint8_t*, size_t);
void recordHallTelemetryCapture(const HallSpeedSnapshot&, bool, uint32_t, uint32_t, uint16_t) {}
void logHallTelemetryTrace(const HallSpeedSnapshot&, bool, uint32_t, uint32_t, uint16_t) {}
void logTxFrame(const PiCommsConfig&, uint8_t, uint16_t, int16_t, uint8_t, TickType_t) {}
void systemDiagReportLoop(SystemDiagTaskId, uint32_t, uint32_t, bool, bool) {}
int uart_write_bytes(int, const char* data, size_t size) {
    wire.insert(wire.end(), data, data + size);
    if (size == 8 + SteeringTrace::WireSize) {
        assert(SALUS_AS5600_TRACE && !diagnostics && !otaGuard::active() && ticks % 500);
        assert(ticks - lastSteeringMs >= 110);
        lastSteeringMs = ticks;
        assert(static_cast<uint8_t>(data[8]) == 0xF5 && size == 85);
        for (size_t i = 9; i < size; ++i) assert((data[i] & 0xf0) == 0x60);
        uint8_t bytes[38];
        for (size_t i = 0; i < sizeof(bytes); ++i)
            bytes[i] = ((data[9+2*i] & 15) << 4) | (data[10+2*i] & 15);
        assert(bytes[0] == 1 && bytes[1] == 123 && bytes[5] == ++steeringFrames);
        assert(bytes[7] == frames.size() + 1 && bytes[23] == 222);
        assert(bytes[35] == uint8_t(data[4]) && bytes[36] == uint8_t(data[5]));
        assert(bytes[37] == crc8_maxim(bytes, 37));
    } else if (size == 8 + TractionTrace::WireSize) {
        assert(!diagnostics && ticks % 500 && static_cast<uint8_t>(data[8]) == 0xF4);
        assert(size <= 107);
        ++traces;
    } else if (size == 8 + SensorHistory::WireSize) {
        assert(!diagnostics && ticks % 500 && static_cast<uint8_t>(data[8]) == 0xF3);
        for (size_t i = 9; i < size; ++i) assert((data[i] & 0xf0) == 0x60);
        if (otaGuard::active()) {
            assert(SALUS_AS5600_TRACE && otaGuard::mode.load() == otaGuard::Mode::Trial);
            const auto mask = ((data[41] & 15) << 4) | (data[42] & 15);
            if (interlock == SteeringInterlock::StaleTrip) assert(mask & SensorHistory::AngleStale);
            else {
                assert(interlock == SteeringInterlock::SensorTrip);
                assert(mask & SensorHistory::AngleHolding);
            }
        }
        ++healthFrames;
    } else assert(size == 8 || (diagnostics && size == 33));
    if (size == 33) {
        assert(static_cast<uint8_t>(data[8]) == 0xF2);
        ++diagnosticFrames;
    }
    std::array<uint8_t, 8> frame{};
    for (size_t i = 0; i < 8; ++i) frame[i] = static_cast<uint8_t>(data[i]);
    frames.push_back(frame);
    return size;
}
struct Done {};
void vTaskDelayUntil(TickType_t* wake, TickType_t period) {
    assert(period == 10);
    *wake += period;
    ticks = *wake;
    if (ticks == 2000) throw Done{};
}
'''
    check = r'''
int main() {
    PiCommsConfig cfg{10, 0};
    try { taskPiCommsTx(&cfg); } catch (const Done&) {}
    assert(frames.size() == 200);
    for (size_t i = 0; i < frames.size(); ++i) {
        const auto& f = frames[i];
        assert(f[0] == 0x55);
        if (i % 2 == 0) {
            assert(f[1] == 0x21 && f[2] == 123 && f[3] == 0);
            assert(f[4] == 0x85 && f[5] == 0xFF && f[6] == 20);
        } else {
            assert(f[1] == 0x87 && f[2] == 0xFF && f[3] == 0xFF);
            assert(f[4] == 0 && f[5] == 0x80 && f[6] == 100);
        }
        // Independent polynomial division, preserving the existing non-reflected 0x31 wire CRC.
        uint64_t remainder = 0;
        for (size_t byte = 0; byte < 7; ++byte)
            remainder = (remainder << 8) | f[byte];
        remainder <<= 8;
        for (int bit = 63; bit >= 8; --bit)
            if (remainder & (uint64_t{1} << bit))
                remainder ^= uint64_t{0x131} << (bit - 8);
        assert(f[7] == remainder);
    }
    assert(healthFrames == 3 && traces >= 12 && traces <= 16);
    assert(SALUS_AS5600_TRACE ? steeringFrames >= 15 : steeringFrames == 0);
    if (const char* file = std::getenv("SALUS_TX_CAPTURE")) {
        std::ofstream out(std::string(file) + (SALUS_AS5600_TRACE ? ".on" : ".off"), std::ios::binary);
        out.write(reinterpret_cast<const char*>(wire.data()), wire.size());
        assert(out.good());
    }
    const auto baseline = frames;
    frames.clear();
    ticks = 0;
    diagnostics = true;
    try { taskPiCommsTx(&cfg); } catch (const Done&) {}
    assert(frames == baseline);
    assert(diagnosticFrames == 4 && healthFrames == 3);
    frames.clear();
    ticks = 0;
    diagnostics = false;
    otaGuard::updating = true;
    try { taskPiCommsTx(&cfg); } catch (const Done&) {}
    assert(frames == baseline && otaGuard::pulses == 200);
    for (auto mode : {otaGuard::Mode::Trial, otaGuard::Mode::Recovery, otaGuard::Mode::Maintenance}) {
        for (auto state : {SteeringInterlock::Holding, SteeringInterlock::StaleTrip,
                           SteeringInterlock::SensorTrip}) {
            frames.clear();
            wire.clear();
            healthFrames = ticks = otaGuard::pulses = 0;
            interlock = state;
            otaGuard::mode.current = mode;
            try { taskPiCommsTx(&cfg); } catch (const Done&) {}
            const bool report = SALUS_AS5600_TRACE && mode == otaGuard::Mode::Trial &&
                                state != SteeringInterlock::Holding;
            assert(frames.size() == 200 && (report ? healthFrames >= 3 : healthFrames == 0));
            assert(otaGuard::pulses == 200 - healthFrames);
            assert(wire.size() == 1600 + healthFrames * SensorHistory::WireSize);
            for (size_t i = 0; i < frames.size(); ++i) {
                const auto& f = frames[i];
                assert(f[1] == (baseline[i][1] | 0x80));
                for (auto pos : {0,2,3,4,5,6}) assert(f[pos] == baseline[i][pos]);
                assert(f[7] == crc8_maxim(f.data(), 7));
            }
            if (report && std::getenv("SALUS_TX_CAPTURE")) {
                std::string file = std::getenv("SALUS_TX_CAPTURE");
                file += state == SteeringInterlock::SensorTrip ? ".fault" : ".stale";
                std::ofstream out(file, std::ios::binary);
                out.write(reinterpret_cast<const char*>(wire.data()), wire.size());
                assert(out.good());
            }
        }
    }
}
'''
    with tempfile.TemporaryDirectory(prefix='esp32-uart-regression-') as directory:
        path = Path(directory)
        (path / 'check.cpp').write_text(stubs + '\n' + definition(source, 'uint8_t crc8_maxim(')
                                      + '\n' + definition(source, 'int16_t encodeSteerTelemetryCentered(')
                                      + '\n' + definition(source, 'void taskPiCommsTx(')
                                      + '\n' + check)
        for enabled in (0, 1):
            subprocess.run(['g++', '-std=c++17', '-Wall', '-Wextra', '-Werror',
                            f'-DSALUS_AS5600_TRACE={enabled}', '-I', str(ROOT / 'include'),
                            str(path / 'check.cpp'), '-o', str(path / 'check')], check=True)
            subprocess.run([str(path / 'check')], check=True)
    print('PASS: 200 TX cycles per mode with AS5600 trace off/on, maintenance, busy TX and OTA')


if __name__ == '__main__':
    main()
