#pragma once
#include <stdint.h>

// Owned exclusively by the drive task. A missing source is not an explicit
// neutral. A single pulse or a short zero must not grant another attempt.
struct TractionGuard {
  bool moving = false;
  bool assisted = false;
  int lastCommand = 0;
  bool awaitingEdge = false;

  // A bad electrical pattern does not erase the last accepted period.
  // Only bridge an established run, never a launch, handover or relay change.
  bool tolerateMask(bool running, bool recent, uint32_t ageUs) const {
    return moving && running && recent && ageUs <= 100000U && !blocked && !assisted;
  }

  void limitOnNoise(bool tolerated, bool newGoodEdge, int& command) {
    if (tolerated) awaitingEdge = true;
    else if (newGoodEdge) awaitingEdge = false;
    if (awaitingEdge && command > lastCommand) command = lastCommand;
  }
  enum Reason : uint8_t { Clear, InvalidHall, LostInMotion, StallTimeout, InterruptedAssist };
  Reason blocked = Clear;
  void block(Reason why) { if (!blocked) blocked = why; }
  bool neutralPending = false;
  uint32_t neutralSince = 0;

  void observe(uint32_t now, bool requested, bool neutral, bool valid,
               bool fresh, bool rotating) {
    if (requested && !valid) block(InvalidHall);
    if (requested && moving && !fresh) block(LostInMotion);
    if (fresh && rotating) moving = true;
    // A brief neutral or isolated edge must not reset the stall budget.
    if (assisted && (!requested || fresh)) {
      assisted = false;
      if (!rotating) block(InterruptedAssist);
    }
    if (!requested && !fresh) moving = false;
    if (!neutral || !valid || fresh) {
      neutralPending = false;
    } else if (!neutralPending) {
      neutralPending = true;
      neutralSince = now;
    } else if (uint32_t(now - neutralSince) >= 1000) {
      blocked = Clear;
    }
  }
};
