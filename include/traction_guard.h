#pragma once
#include <stdint.h>

// A short electrical glitch may not raise the command. No persistent
// Hall lockout: the normal PID feedback timeout owns loss of feedback.
struct TractionGuard {
  int lastCommand = 0;
  bool awaitingEdge = false;

  bool tolerateMask(bool running, bool recent, uint32_t ageUs) const {
    return lastCommand > 0 && running && recent && ageUs <= 100000U;
  }

  void limitOnNoise(bool tolerated, bool newGoodEdge, int& command) {
    if (tolerated) awaitingEdge = true;
    else if (newGoodEdge) awaitingEdge = false;
    if (awaitingEdge && command > lastCommand) command = lastCommand;
  }
};
