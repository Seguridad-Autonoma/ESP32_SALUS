#pragma once
#include <stdint.h>

// Profiles 1-3 are passive. Profile 4 is a trial, 5 is a renewable patrol. RAM only.
struct SteeringObserver {
  enum Reason : uint8_t { Boot, Listening, Stopped, Timeout, Ineligible, NormalStop };
  uint32_t token = 0, started = 0, renewed = 0;
  uint16_t sequence = 0, samples = 0, proposals = 0;
  static constexpr uint8_t Active = 4;
  static constexpr uint8_t Patrol = 5;
  bool actuating() const { return mode == Active || mode == Patrol; }
  // Suspend pulses without dropping the lease, refreshing its absolute
  // deadline or changing the token. Resume requires a valid renewal.
  static constexpr uint8_t Pause = 255;
  // Sequence 1 only. Opt in without authorizing a pulse on the first frame.
  static constexpr uint8_t ArmSensorRecovery = 254;
  static constexpr uint8_t ArmContinuous = 253;
  bool continuous = false;
  bool recoverSensor = false;
  uint32_t faultAt = 0;
  uint8_t adjustment = 0;
  uint8_t mode = 0, stable = 0, cooldown = 0;
  Reason reason = Boot;
  int16_t lastAngle = 0;
  int8_t extension = 0, proposed = 0;

  bool faultSeen = false, sensorHold = false, sensorReady = false;

  void sensorFault(uint32_t now) {
    expire(now);
    if (!mode) return;
    if (mode != Patrol || sensorHold ||
        (faultSeen && (!recoverSensor || now - faultAt < 60000u))) {
      stop(Ineligible);
      return;
    }
    faultAt = now;
    faultSeen = sensorHold = true;
    sensorReady = false;
    lastAngle = INT16_MAX;  // discard pre-fault rest history
    extension = proposed = 0;
    stable = cooldown = 0;
  }

  void stop(Reason why) {
    continuous = false;
    recoverSensor = sensorHold = sensorReady = faultSeen = false;
    if (++token == 0) ++token;
    mode = stable = cooldown = adjustment = 0;
    extension = proposed = 0;
    reason = why;
  }
  void expire(uint32_t now) {
    if (mode && (now - renewed >= (actuating() ? 400u : 2000u) ||
                 (mode != Patrol && now - started >= 60000u)))
      stop(Timeout);
  }
  bool configure(uint32_t key, uint16_t seq, uint8_t profile, uint32_t now, uint8_t code = 0) {
    expire(now);
    if (!key || key != token || profile < 1 || profile > Patrol) return false;
    const bool drive = profile == Active || profile == Patrol;
    const bool arm = !mode && profile == Patrol && seq == 1 &&
                     (code == ArmSensorRecovery || code == ArmContinuous);
    const bool pause = drive && code == Pause;
    if (pause && mode != profile) return false;
    if (!pause && !arm && (drive ? (code < 128 || code > 219) : code != 0)) return false;
    if (mode && mode != profile && (actuating() || drive)) return false;
    if (mode) {
      if (seq <= sequence || (mode == Patrol && seq != sequence + 1u)) return false;
    } else {
      if (seq != 1) return false;
      continuous = arm && code == ArmContinuous;
      recoverSensor = arm;
      started = now;
      samples = proposals = 0;
      reason = Listening;
    }
    if (profile != mode) extension = 0;
    if (pause || arm) {
      extension = proposed = 0;
      stable = cooldown = 0;
    }
    adjustment = (pause || arm) ? Pause : (drive ? code - 128 : 0);
    mode = profile;
    sequence = seq;
    if (profile == Patrol && seq == UINT16_MAX) {
      // Rotate the token before reusing sequence 1. Never accept token zero.
      if (++token == 0) ++token;
      sequence = 0;
    }
    if (sensorHold && sensorReady && !pause &&
        (!recoverSensor || now - faultAt >= 1000u)) sensorHold = false;
    renewed = now;
    return true;
  }
  void observe(int16_t angle, int16_t error, int8_t pwm, uint32_t now) {
    expire(now);
    if (sensorHold) {
      sensorReady = true;  // PID guard has validated three consecutive samples.
      return;
    }
    if (!mode || adjustment == Pause) return;
    const int delta = angle - lastAngle;
    // Proxy for rest on a quantized AS5600. Validate against bench traces.
    if (!samples || delta < -9 || delta > 9) stable = 0;
    else if (stable < 3) ++stable;
    lastAngle = angle;
    if (samples != UINT16_MAX) ++samples;
    proposed = 0;
    if (cooldown) --cooldown;
    const bool active = actuating();
    const int threshold = active ? (adjustment > 41 ? 100 + adjustment - 41 : 100)
                                 : (mode == 3 ? 150 : 100);
    const int amplitude = mode == 3 || (active && adjustment >= 66) ? 40 : 41;
    const int magnitude = error < 0 ? -int(error) : error;
    if ((!active || pwm * error >= 0) && stable == 3 && pwm > -40 && pwm < 40 && magnitude > 60) {
      if (extension && extension * error > 0) {
        if (extension * error > pwm * error) proposed = extension;
      }
      else if (!cooldown && magnitude >= threshold) {
        proposed = (error > 0 ? 1 : -1) * amplitude;
        cooldown = 5;
      }
    }
    extension = mode == 2 && cooldown == 5 ? proposed : 0;
    if (active && cooldown == 5 && adjustment < 41 && proposed)
      extension = (error > 0 ? 1 : -1) * (41 - adjustment);
    if (proposed && proposals != UINT16_MAX) ++proposals;
  }
};
