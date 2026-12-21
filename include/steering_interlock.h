#pragma once
#include "angle_guard.h"

// Single instance shared by the steering and drive tasks under a short lock.
// No UART command, RC input or restored sample clears a trip.
struct SteeringInterlock {
  enum State : uint8_t { Starting, Ready, Holding, SensorTrip, StaleTrip };
  static constexpr uint32_t maxGapMs = 120;
  static constexpr uint32_t faultWindowMs = 1000;
  State state = Starting;
  uint32_t last = 0, faultAt = 0, previousFaultAt = 0;
  uint8_t good = 0, faultCount = 0;
  bool seen = false, qualified = false;

  static bool tripped(State s) { return s == SensorTrip || s == StaleTrip; }
  static bool fullBrake(State s) { return s == Starting || tripped(s); }

  State check(uint32_t now) {
    if (!tripped(state) && seen && uint32_t(now - last) >= maxGapMs)
      state = StaleTrip;
    if (!tripped(state) && faultCount && state != Ready && uint32_t(now - faultAt) >= maxGapMs)
      state = SensorTrip;
    return state;
  }

  void sample(AngleGuard::Result result, uint32_t now) {
    // Detect a missed deadline even if drive didn't run during the gap.
    if (tripped(check(now))) return;
    seen = true;
    last = now;
    // Keep only the two most recent rejections in a sliding 1 s window.
    // Expire on every sample so millis() rollover cannot revive an old fault.
    if (faultCount && uint32_t(now - faultAt) >= faultWindowMs) faultCount = 0;
    if (faultCount == 2 && uint32_t(now - previousFaultAt) >= faultWindowMs) faultCount = 1;
    if (result == AngleGuard::Fault) {
      if (faultCount == 2 || (faultCount && state != Ready)) {
        state = SensorTrip;
        return;
      }
      previousFaultAt = faultAt;
      ++faultCount;
      faultAt = now;
      good = 0;
    } else if (good < 3) {
      ++good;
    }
    if (good == 3 && result == AngleGuard::Good) {
      qualified = true;
      state = Ready;
    } else {
      state = qualified ? Holding : Starting;
    }
  }
};

void reportSteeringSample(AngleGuard::Result result);
SteeringInterlock::State steeringHealth();
// Passive copy for telemetry. Only control tasks evaluate deadlines.
SteeringInterlock::State steeringHealthSnapshot();
