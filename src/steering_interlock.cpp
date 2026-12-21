#include "steering_interlock.h"
#include <Arduino.h>

namespace {
portMUX_TYPE healthLock = portMUX_INITIALIZER_UNLOCKED;
SteeringInterlock health;
}

void reportSteeringSample(AngleGuard::Result result) {
  portENTER_CRITICAL(&healthLock);
  health.sample(result, millis());
  portEXIT_CRITICAL(&healthLock);
}

SteeringInterlock::State steeringHealth() {
  portENTER_CRITICAL(&healthLock);
  const auto state = health.check(millis());
  portEXIT_CRITICAL(&healthLock);
  return state;
}

SteeringInterlock::State steeringHealthSnapshot() {
  portENTER_CRITICAL(&healthLock);
  const auto state = health.state;
  portEXIT_CRITICAL(&healthLock);
  return state;
}
