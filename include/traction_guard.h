#pragma once
#include <stdint.h>

// Owned exclusively by the drive task. A missing source is not an explicit
// neutral. A single pulse or a short zero must not grant another attempt.
struct TractionGuard {
  bool moving = false;
  bool assisted = false;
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
