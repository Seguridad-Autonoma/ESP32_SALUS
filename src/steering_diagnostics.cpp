#include "steering_diagnostics.h"
#ifdef SALUS_UART_OTA
#include "ota_window.h"
#include "ota_guard.h"
#endif

#include <Arduino.h>
#include <Preferences.h>
#include <atomic>
#include <cmath>
#include <cstring>

#include "pid.h"
#include "steering_observer.h"
#ifdef ARDUINO_ARCH_ESP32
#include <esp_system.h>
#endif

namespace {
constexpr uint8_t kVersion = 0x10;
constexpr uint8_t kCapacity = 128;
constexpr uint8_t kHalf = 64;
constexpr uint32_t kReplyPeriodMs = 250;
constexpr uint32_t kPatrolReplyPeriodMs = 100;

enum Operation : uint8_t {
  Status, Arm, Trigger, ReadSample, Disarm, ReadProfile, Trial, Revert, Save, Renew, CaptureProfile, Revision, Timing, ObserveStatus, ObserveSet, ObserveStop
};
enum Result : uint8_t { Ok, Invalid, Busy, Unavailable };
enum Capture : uint8_t { Off, Armed, Capturing, Frozen };
struct Frame {
  uint8_t operation;
  uint8_t id[2];
  uint8_t payload[8];
  uint8_t crc;
};
struct Sample {
  uint16_t cycle;
  uint16_t target;
  uint16_t measured;
  int8_t pwm;
  uint8_t flags;
};
struct Profile { float kp, ki, kd; };
static_assert(sizeof(Frame) == 12 && sizeof(Sample) == 8);
portMUX_TYPE lock = portMUX_INITIALIZER_UNLOCKED;
SteeringObserver observer{};
SteeringLoss lastLoss{};
std::atomic<bool> observing{false};
Frame response{};
Frame previousRequest{};
bool knownRequest = false;
std::atomic<bool> responsePending{false};
uint32_t lastReply = 0;
Sample ring[kCapacity]{};
uint32_t sampleStartUs[kCapacity]{};
int16_t requestedCentiPct[kCapacity]{};
Capture capture = Off;
std::atomic<bool> captureWork{false};
std::atomic<bool> profileWork{false};
std::atomic<bool> persistenceWork{false};
uint8_t head = 0;
uint8_t count = 0;
uint8_t remaining = 0;
uint8_t triggerIndex = 0;
uint8_t triggerMask = 0;
int lastCommand = 0;
std::atomic<uint32_t> cycle{0};
bool manualTrigger = false;
Profile active{}, baseline{}, captured{}, candidate{};
Profile absolute{}, stored{};
bool absoluteReady = false;
bool candidateReady = false;
bool loadSavedPending = false;
bool saving = false;
bool initialized = false;
bool trial = false;
bool changePending = false;
bool revertPending = false;
bool savePending = false;
uint8_t coefficient = 0;
int8_t percent = 0;
int8_t integralPercent = 0;
constexpr uint8_t kPairTrial = 2;
constexpr uint8_t kAbsolute = 3, kCommit = 4, kFactory = 5;
uint32_t deadline = 0;
uint32_t renewal = 0;
uint8_t profileResult = Unavailable;
std::atomic<bool> timingEnabled{false};
uint16_t timingSamples = 0;
uint16_t missedDeadlines = 0;
uint16_t timingMaxUs = 0;
uint16_t timingHistogram[64]{};

uint8_t crc8(const uint8_t* data, size_t len) {
  uint8_t crc = 0;
  for (size_t i = 0; i < len; ++i) {
    crc ^= data[i];
    for (unsigned bit = 0; bit < 8; ++bit)
      crc = (crc & 0x80) ? (crc << 1) ^ 0x31 : crc << 1;
  }
  return crc;
}
void put16(uint8_t* p, uint16_t v) {
  p[0] = v & 0xff;
  p[1] = v >> 8;
}
uint16_t scaled(float v) {
  return static_cast<uint16_t>(constrain(lroundf(v * 100.0f), 0L, 65535L));
}
Profile get(PidController& pid) { return {pid.kp(), pid.ki(), pid.kd()}; }
void encodeProfile(uint8_t* payload, const Profile& p) {
  put16(payload + 1, scaled(p.kp));
  put16(payload + 3, scaled(p.ki));
  put16(payload + 5, scaled(p.kd));
}
}  // namespace

void steeringDiagnosticRequest(const uint8_t (&wire)[kSteeringWireSize], uint32_t nowMs) {
  Frame req{};
  auto* raw = reinterpret_cast<uint8_t*>(&req);
  for (size_t i = 0; i < sizeof(req); ++i) {
    uint8_t hi = wire[1 + i * 2], lo = wire[2 + i * 2];
    if ((hi & 0xf0) != 0x60 || (lo & 0xf0) != 0x60) return;
    raw[i] = ((hi & 15) << 4) | (lo & 15);
  }
  if (crc8(raw, sizeof(req) - 1) != req.crc) return;
#ifdef SALUS_UART_OTA
  const bool radio = req.operation >= otaWindow::Status && req.operation <= otaWindow::Close;
  if (!radio && (req.operation & 0xf0) != kVersion) return;
  if (!radio && otaGuard::active() && req.operation != (kVersion | Revision)) return;
  const uint32_t nonce = req.operation == otaWindow::Status ? esp_random() : 0;
#else
  if ((req.operation & 0xf0) != kVersion) return;
#endif

  portENTER_CRITICAL(&lock);
  if (knownRequest && std::memcmp(previousRequest.id, req.id, sizeof(req.id)) == 0) {
    if (std::memcmp(&previousRequest, &req, sizeof(req)) == 0) responsePending = true;
    portEXIT_CRITICAL(&lock);
    return;
  }
  if (responsePending) {
    portEXIT_CRITICAL(&lock);
    return;
  }
  previousRequest = req;
  knownRequest = true;
  response = {};
  response.operation = req.operation;
  std::memcpy(response.id, req.id, sizeof(req.id));
  auto& out = response.payload;
  out[0] = Ok;
#ifdef SALUS_UART_OTA
  if (radio) {
    otaWindow::handle(req.operation, req.payload, nowMs, nonce, out);
    responsePending = true;
    portEXIT_CRITICAL(&lock);
    return;
  }
#endif
  switch (req.operation & 15) {
    case Status:
      out[1] = capture;
      out[2] = count;
      out[3] = triggerIndex;
      put16(out + 4, cycle.load(std::memory_order_relaxed));
      out[6] = profileResult;
      out[7] = trial;
      break;
    case Arm:
      if (capture == Capturing || req.payload[0] > 3) out[0] = Busy;
      else {
        capture = Armed;
        captureWork.store(true, std::memory_order_relaxed);
        head = count = triggerIndex = 0;
        triggerMask = req.payload[0];
        manualTrigger = false;
        lastCommand = 0;
      }
      break;
    case Trigger:
      if (capture != Armed) out[0] = Unavailable;
      else manualTrigger = true;
      break;
    case ReadSample: {
      const uint8_t index = req.payload[0] & 127;
      const bool detail = req.payload[0] >= 128;
      if (detail && (req.payload[1] != 'D' || req.payload[2] != 'T')) {
        out[7] = 0x80;
        break;
      }
      if (capture != Frozen || index >= count) {
        out[7] = 0x80;
        break;
      }
      const auto at = (head + kCapacity - count + index) % kCapacity;
      const auto& s = ring[at];
      if (detail) {
        put16(out, s.cycle);
        put16(out + 2, sampleStartUs[at]);
        put16(out + 4, sampleStartUs[at] >> 16);
        put16(out + 6, static_cast<uint16_t>(requestedCentiPct[at]));
        break;
      }
      put16(out, s.cycle);
      put16(out + 2, s.target);
      put16(out + 4, s.measured);
      out[6] = static_cast<uint8_t>(s.pwm);
      out[7] = s.flags;
      break;
    }
    case Disarm:
      capture = Off;
      captureWork.store(false, std::memory_order_relaxed);
      count = 0;
      break;
    case ReadProfile:
      if (!initialized) out[0] = Unavailable;
      else {
        const bool nv = req.payload[0] == 'N' && req.payload[1] == 'V';
        encodeProfile(out, nv ? stored : active);
        out[7] = nv ? 'N' : trial;
      }
      break;
    case Trial: {
      if (req.payload[0] >= kAbsolute) {
        const auto op = req.payload[0];
        const auto kp = req.payload[1] | (req.payload[2] << 8);
        const auto ki = req.payload[3] | (req.payload[4] << 8);
        const auto seconds = req.payload[5];
        if (observer.mode || !initialized || trial || changePending || savePending ||
            saving || loadSavedPending) out[0] = Busy;
        else if (op > kFactory || req.payload[6] != 'P' || req.payload[7] != 'A' ||
                 kp < 540 || kp > 1000 || ki > 1000 || active.kd != 0 ||
                 (op == kAbsolute ? (!seconds || seconds > 60) : seconds != 0) ||
                 (op == kFactory && (kp != 600 || ki != 600))) out[0] = Invalid;
        else if (op == kAbsolute) {
          absolute = {kp / 100.f, ki / 100.f, 0};
          coefficient = kAbsolute;
          candidateReady = absoluteReady = false;
          deadline = nowMs + 1000u * seconds;
          renewal = nowMs;
          changePending = true;
          profileWork.store(true, std::memory_order_relaxed);
          profileResult = Busy;
        } else if (op == kCommit && (!absoluteReady || kp != scaled(absolute.kp) ||
                                      ki != scaled(absolute.ki))) out[0] = Unavailable;
        else {
          candidate = op == kFactory ? Profile{6, 6, 0} : absolute;
          candidateReady = false;
          savePending = true;
          persistenceWork.store(true, std::memory_order_relaxed);
          profileResult = Busy;
        }
        break;
      }
      const auto delta = static_cast<int8_t>(req.payload[1]);
      const auto integralDelta = static_cast<int8_t>(req.payload[3]);
      const bool pair = req.payload[0] == kPairTrial;
      // PI tag prevents a truncated, zero-padded request from enabling a trial.
      const bool validPair = req.payload[4] == 'P' && req.payload[5] == 'I' &&
                             !req.payload[6] && !req.payload[7] &&
                             integralDelta >= -10 && integralDelta <= 10 &&
                             integralDelta != 0;
      if (observer.mode || !initialized || trial || changePending || savePending || saving || loadSavedPending) out[0] = Busy;
      else if (req.payload[0] > kPairTrial || (pair && !validPair) ||
               delta == 0 || delta < -10 || delta > 10 ||
               req.payload[2] == 0 || req.payload[2] > 60) out[0] = Invalid;
      else {
        absoluteReady = false;
        coefficient = req.payload[0];
        percent = delta;
        integralPercent = pair ? integralDelta : 0;
        if (pair) candidateReady = false;  // temporary only, no stale Save
        deadline = nowMs + 1000u * req.payload[2];
        renewal = nowMs;
        changePending = true;
        profileWork.store(true, std::memory_order_relaxed);
        profileResult = Busy;
      }
      break;
    }
    case Revert:
      changePending = false;
      revertPending = trial;
      break;
    case Renew:
      if (!trial) out[0] = Unavailable;
      else renewal = nowMs;
      break;
    case Save:
      if (observer.mode || trial || changePending || !candidateReady || savePending || saving) out[0] = Unavailable;
      else {
        savePending = true;
        persistenceWork.store(true, std::memory_order_relaxed);
        profileResult = Busy;
      }
      break;
    case CaptureProfile:
      if (capture != Frozen) out[0] = Unavailable;
      else encodeProfile(out, captured);
      break;
    case Revision:
      for (unsigned i = 0; i < sizeof(out); ++i)
        out[i] = "0123456789abcdef"[(SALUS_STEERING_REVISION >> (28u - i * 4u)) & 15u];
      break;
    case Timing:
      if (req.payload[0] == 0) {
        timingSamples = missedDeadlines = timingMaxUs = 0;
        std::memset(timingHistogram, 0, sizeof(timingHistogram));
        timingEnabled.store(true, std::memory_order_relaxed);
      } else {
        timingEnabled.store(false, std::memory_order_relaxed);
        put16(out + 1, timingSamples);
        put16(out + 3, missedDeadlines);
        put16(out + 5, timingMaxUs);
        const uint32_t rank = (99u * timingSamples + 99u) / 100u;
        uint32_t cumulative = 0;
        for (uint8_t i = 0; i < 64; ++i) {
          cumulative += timingHistogram[i];
          if (cumulative >= rank) {
            out[7] = i;
            break;
          }
        }
      }
      break;
    case ObserveStatus:
    case ObserveSet:
    case ObserveStop: {
      observer.expire(nowMs);
      const auto op = req.operation & 15;
      const auto* p = req.payload;
      if (op == ObserveStop) observer.stop(SteeringObserver::Stopped);
      if (op == ObserveSet) {
        const uint32_t key = p[0] | (uint32_t(p[1]) << 8) |
                             (uint32_t(p[2]) << 16) | (uint32_t(p[3]) << 24);
        if (!initialized || trial || changePending || saving || savePending || loadSavedPending)
          out[0] = Busy;
        else if (!observer.configure(key, p[4] | (p[5] << 8), p[6], nowMs, p[7]))
          out[0] = Invalid;
      }
      observing.store(observer.mode != 0, std::memory_order_relaxed);
      out[1] = observer.mode;
      out[2] = observer.reason;
      if (op == ObserveStatus && p[0] == 1) {
        put16(out + 3, observer.samples);
        put16(out + 5, observer.proposals);
        out[7] = static_cast<uint8_t>(observer.proposed);
      } else {
        put16(out + 3, observer.token);
        put16(out + 5, observer.token >> 16);
        out[7] = 4;  // distinct patrol lease with sequence rollover
      }
      break;
    }
    default: out[0] = Invalid;
  }
  responsePending = true;
  portEXIT_CRITICAL(&lock);
}

bool steeringDiagnosticReplyPending() { return responsePending.load(std::memory_order_relaxed); }

bool steeringDiagnosticResponse(uint8_t (&wire)[kSteeringWireSize], uint32_t nowMs) {
  Frame reply;
  portENTER_CRITICAL(&lock);
  // Only accepted patrol updates get the fast ACK. No change to the
  // observer deadline, telemetry cadence or the one-slot response queue.
  const bool patrol = (response.operation & 15) == ObserveSet &&
                      response.payload[0] == Ok && response.payload[1] == SteeringObserver::Patrol;
  const bool ready = responsePending &&
                     nowMs - lastReply >= (patrol ? kPatrolReplyPeriodMs : kReplyPeriodMs);
  if (ready) {
    lastReply = nowMs;
    reply = response;
    responsePending = false;
  }
  portEXIT_CRITICAL(&lock);
  if (!ready) return false;
  auto* raw = reinterpret_cast<uint8_t*>(&reply);
  reply.crc = crc8(raw, sizeof(reply) - 1);
  wire[0] = kSteeringResponseHeader;
  for (size_t i = 0; i < sizeof(reply); ++i) {
    wire[1 + i * 2] = 0x60 | (raw[i] >> 4);
    wire[2 + i * 2] = 0x60 | (raw[i] & 15);
  }
  return true;
}

bool steeringDiagnosticProfilePending() { return profileWork.load(std::memory_order_relaxed); }
bool steeringDiagnosticPersistencePending() { return persistenceWork.load(std::memory_order_relaxed); }

void steeringDiagnosticTick(PidController& pid, bool eligible, bool parked, float error, uint32_t nowMs) {
  portENTER_CRITICAL(&lock);
  initialized = true;
  if (loadSavedPending && parked) {
    pid.setTuningsContinuous(candidate.kp, candidate.ki, candidate.kd, error);
    loadSavedPending = false;
    profileResult = Ok;
  }
  const bool expired = static_cast<int32_t>(nowMs - deadline) >= 0 ||
                       nowMs - renewal >= 2000;
  if (trial && (!eligible || revertPending || expired)) {
    if (coefficient == kAbsolute)
      absoluteReady = eligible && nowMs - renewal < 2000 &&
                      static_cast<int32_t>(nowMs - deadline) >= 0;
    pid.setTuningsContinuous(baseline.kp, baseline.ki, baseline.kd, error);
    trial = false;
    revertPending = false;
    savePending = false;
    profileResult = Ok;
  }
  if (changePending) {
    changePending = false;
    if (eligible && !expired && (coefficient != kAbsolute || pid.kd() == 0)) {
      baseline = get(pid);
      Profile next = baseline;
      if (coefficient == kAbsolute) {
        next = absolute;
      } else {
        float& gain = coefficient == 1 ? next.ki : next.kp;
        gain *= 1.0f + percent / 100.0f;
        if (coefficient == kPairTrial) {
          next.ki *= 1.0f + integralPercent / 100.0f;
        } else {
          candidate = next;
          candidateReady = true;
        }
      }
      if (!std::isfinite(next.kp) || !std::isfinite(next.ki) || next.kp > 10 ||
          next.ki > 10 || next.ki < 0 || scaled(next.kp) < 540) {
        candidateReady = absoluteReady = false;
        profileResult = Invalid;
        active = baseline;
        profileWork.store(false, std::memory_order_relaxed);
        portEXIT_CRITICAL(&lock);
        return;
      }
      pid.setTuningsContinuous(next.kp, next.ki, next.kd, error);
      trial = true;
      profileResult = Ok;
    } else {
      profileResult = Unavailable;
    }
  }
  active = get(pid);
  profileWork.store(trial || changePending || loadSavedPending, std::memory_order_relaxed);
  portEXIT_CRITICAL(&lock);
}

void steeringDiagnosticSample(const PidRuntimeSnapshot& s, int8_t appliedPwm, uint32_t startUs) {
  const uint16_t sampleCycle = cycle.fetch_add(1, std::memory_order_relaxed) + 1;
  if (!captureWork.load(std::memory_order_relaxed)) return;
  const auto requested = std::isfinite(s.outputPercent)
      ? static_cast<int16_t>(lroundf(constrain(s.outputPercent, -100.f, 100.f) * 100.f))
      : INT16_MIN;
  const Sample sample{
      sampleCycle, scaled(s.targetDeg), s.sensorValid ? scaled(s.measuredDeg) : uint16_t(0xffff),
      appliedPwm, static_cast<uint8_t>((s.sensorValid ? 1 : 0) | (s.steeringFromPi ? 2 : 0) |
                                      (s.limitLeftActive ? 4 : 0) | (s.limitRightActive ? 8 : 0))};
  portENTER_CRITICAL(&lock);
  if (capture == Armed || capture == Capturing) {
    const bool neutral = lastCommand != 0 && s.steeringCommand == 0;
    const bool reversal = lastCommand * s.steeringCommand < 0;
    if (capture == Armed && (manualTrigger || ((triggerMask & 1) && neutral) ||
                             ((triggerMask & 2) && reversal))) {
      triggerIndex = count;
      captured = active;
      capture = Capturing;
      remaining = kHalf;
    }
    lastCommand = s.steeringCommand;
    sampleStartUs[head] = startUs;
    requestedCentiPct[head] = requested;
    ring[head] = sample;
    head = (head + 1) % kCapacity;
    if (capture == Capturing) {
      ++count;
      if (--remaining == 0) {
        capture = Frozen;
        captureWork.store(false, std::memory_order_relaxed);
      }
    } else if (count < kHalf) {
      ++count;
    }
  }
  portEXIT_CRITICAL(&lock);
}

void steeringDiagnosticLoad(PidController& pid) {
#ifdef ARDUINO_ARCH_ESP32
  observer.token = esp_random() | 1u;
#else
  observer.token = 1;
#endif
  Preferences prefs;
  Profile profile;
  if (prefs.begin("steer_pid", true)) {
    if (prefs.getBytesLength("profile_v1") == sizeof(profile) &&
        prefs.getBytes("profile_v1", &profile, sizeof(profile)) == sizeof(profile) &&
        std::isfinite(profile.kp) && std::isfinite(profile.ki) && profile.kp >= 0 &&
        profile.ki >= 0 && profile.kp <= 100 && profile.ki <= 100 && profile.kd == pid.kd()) {
      pid.setTunings(profile.kp, profile.ki, profile.kd);
    }
    prefs.end();
  }
  stored = active = get(pid);
  initialized = true;
}

void steeringDiagnosticPersist(bool parked) {
  portENTER_CRITICAL(&lock);
  const bool requested = savePending;
  const Profile profile = candidate;
  savePending = false;
  persistenceWork.store(false, std::memory_order_relaxed);
  saving = requested && parked;
  if (requested && !parked) profileResult = Unavailable;
  portEXIT_CRITICAL(&lock);
  if (!requested || !parked) return;
  Preferences prefs;
  bool saved = false;
  if (prefs.begin("steer_pid", false)) {
    Profile check{};
    saved = prefs.putBytes("profile_v1", &profile, sizeof(profile)) == sizeof(profile) &&
            prefs.getBytes("profile_v1", &check, sizeof(check)) == sizeof(check) &&
            std::memcmp(&check, &profile, sizeof(check)) == 0;
    prefs.end();
  }
  portENTER_CRITICAL(&lock);
  saving = false;
  if (saved) {
    stored = profile;
    candidateReady = absoluteReady = false;
    loadSavedPending = true;
    profileWork.store(true, std::memory_order_relaxed);
  } else {
    profileResult = Unavailable;
  }
  portEXIT_CRITICAL(&lock);
}


void steeringDiagnosticTiming(uint32_t executionUs, bool deadlineMissed) {
  if (!timingEnabled.load(std::memory_order_relaxed)) return;
  portENTER_CRITICAL(&lock);
  if (timingEnabled.load(std::memory_order_relaxed) && timingSamples < 65535) {
    ++timingSamples;
    missedDeadlines += deadlineMissed;
    timingMaxUs = max(timingMaxUs, static_cast<uint16_t>(min(executionUs, uint32_t(65535))));
    ++timingHistogram[min(executionUs / 100, uint32_t(63))];
  }
  portEXIT_CRITICAL(&lock);
}

bool steeringObserverPending() { return observing.load(std::memory_order_relaxed); }

SteeringLoss steeringLastLoss() {
  portENTER_CRITICAL(&lock);
  const SteeringLoss copy = lastLoss;
  portEXIT_CRITICAL(&lock);
  return copy;
}

int8_t steeringObserve(bool eligible, float angle, float error, int8_t pwm, uint32_t nowMs,
                       uint16_t flags, uint32_t ageTicks, uint16_t raw) {
  eligible = eligible && angle >= 0 && angle < 360 && error >= -180 && error <= 180;
  const int16_t centered = eligible ? lroundf((angle - 180) * 100) : 0;
  const int16_t diff = eligible ? lroundf(error * 100) : 0;
  int8_t result = 0;
  portENTER_CRITICAL(&lock);
  if (observer.mode) {
    if (eligible) observer.observe(centered, diff, pwm, nowMs);
    else if (flags == 4096 && observer.sensorHold) {
      observer.expire(nowMs);  // settling never renews the lease
    } else {
      lastLoss = {nowMs, ageTicks, uint16_t(flags ? flags : 512), observer.mode, raw};
      if (flags == 2048 && (raw != 0xffff || observer.recoverSensor)) observer.sensorFault(nowMs);
      else if (observer.continuous && !observer.sensorHold && flags == 16 &&
               angle >= 0 && angle < 360 && error >= -180 && error <= 180) {
        // Zero speed alone: terminate now, never renew an expired token.
        observer.expire(nowMs);
        if (observer.mode) observer.stop(SteeringObserver::NormalStop);
      } else observer.stop(SteeringObserver::Ineligible);
    }
    if (observer.actuating()) result = observer.proposed;
    observing.store(observer.mode != 0, std::memory_order_relaxed);
  }
  portEXIT_CRITICAL(&lock);
  return result;
}
