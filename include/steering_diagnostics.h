#pragma once

#include <stddef.h>
#include <stdint.h>

class PidController;
struct PidRuntimeSnapshot;

constexpr uint8_t kSteeringRequestHeader = 0xF1;
constexpr uint8_t kSteeringResponseHeader = 0xF2;
constexpr size_t kSteeringWireSize = 25;

// Returns false when no valid response has been queued.
void steeringDiagnosticRequest(const uint8_t (&wire)[kSteeringWireSize], uint32_t nowMs);
bool steeringDiagnosticReplyPending();
bool steeringDiagnosticResponse(uint8_t (&wire)[kSteeringWireSize], uint32_t nowMs);

bool steeringDiagnosticProfilePending();
bool steeringDiagnosticPersistencePending();
void steeringDiagnosticTick(PidController& pid, bool eligible, bool parked, float error, uint32_t nowMs);
void steeringDiagnosticSample(const PidRuntimeSnapshot& snapshot, int8_t appliedPwm, uint32_t startUs);
void steeringDiagnosticLoad(PidController& pid);
void steeringDiagnosticPersist(bool parked);

void steeringDiagnosticTiming(uint32_t executionUs, bool deadlineMissed);

// Returns a signed override only for a valid active lease. Zero preserves the PI.
bool steeringObserverPending();
struct SteeringLoss {
  uint32_t timeMs, ageTicks;
  uint16_t flags;
  uint8_t mode;
  uint16_t raw;
};
SteeringLoss steeringLastLoss();
int8_t steeringObserve(bool eligible, float angle, float error, int8_t pwm, uint32_t nowMs,
                       uint16_t flags = 0, uint32_t ageTicks = 0, uint16_t raw = 0xffff);
