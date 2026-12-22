#ifndef HALL_SPEED_H
#define HALL_SPEED_H

#include <Arduino.h>
#include "traction_trace.h"

struct HallSpeedConfig {
  uint8_t pinA;
  uint8_t pinB;
  uint8_t pinC;
  bool activeLow;
  bool directionInverted;
  uint8_t motorPoles;
  float gearReduction;
  float wheelDiameterM;
  uint32_t rpmTimeoutUs;
};

enum class HallDirection : int8_t {
  kUnknown = 0,
  kForward = 1,
  kReverse = -1,
};

struct HallSpeedSnapshot {
  bool driverReady;
  uint8_t hallMask;
  HallDirection direction;
  bool hasTransition;
  uint32_t transitionPeriodUs;
  uint32_t lastTransitionUs;
  uint32_t transitionAgeUs;
  float motorRpm;
  float speedKmh;
  float speedMps;
  uint32_t transitionsOk;
  uint32_t transitionsInvalidState;
  uint32_t transitionsInvalidJump;
  uint32_t isrCount;
  HallDetail detail{};
};

bool hallSpeedInit(const HallSpeedConfig& config);
struct HallWindow;
bool hallSpeedGetSnapshot(HallSpeedSnapshot& snapshot, HallWindow* window = nullptr);
void hallSpeedGetConfig(HallSpeedConfig& config);
void hallSpeedResetStats();

#endif  // HALL_SPEED_H
