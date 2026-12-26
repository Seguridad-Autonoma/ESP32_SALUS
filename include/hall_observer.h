#pragma once
#include <Arduino.h>
#include <math.h>

// Only the IRQ owns push(). Copy under the Hall lock before doing any math.
struct HallWindow {
  uint32_t stamps[7]{};
  uint32_t generation = 0;
  uint8_t next = 0, size = 0;

  void IRAM_ATTR clear() {
    next = size = 0;
    ++generation;
  }

  void IRAM_ATTR push(uint32_t now) {
    stamps[next] = now;
    if (++next == 7) next = 0;
    if (size < 7) ++size;
  }

  uint32_t span(uint8_t& intervals) const {
    intervals = 0;
    if (size < 2) return 0;
    const int last = next ? next - 1 : 6;
    for (int n = size - 1; n > 0; --n) {
      const uint32_t us = stamps[last] - stamps[(last + 7 - n) % 7];
      if (us && (us <= 40000 || n == 1)) {
        intervals = n;
        return us;
      }
    }
    return 0;
  }
};

struct HallObservation {
  uint32_t ms, spanUs;
  float target, raw, filtered, candidate, ema35;
  uint8_t intervals, mode;
  int8_t direction;

  void measure(const HallWindow& window, float lastMagnitude, uint32_t periodUs) {
    spanUs = window.span(intervals);
    // Reuse the live wheel geometry. The last period cancels out.
    candidate = spanUs ? lastMagnitude * periodUs * intervals / spanUs : NAN;
  }
};

struct HallShadow {
  uint32_t generation = 0;
  float ema = 0;
  bool primed = false;

  void update(HallObservation& s, uint32_t epoch, float dt, float limit) {
    if (!s.intervals) {
      primed = false;
      s.candidate = s.ema35 = NAN;
      return;
    }
    const float x = fminf(limit, s.candidate);
    if (!primed || generation != epoch) {
      ema = x;
    } else {
      const float step = 20.f * dt;
      const float alpha = fminf(1.f, fmaxf(.02f, dt / (dt + .035f)));
      ema += alpha * fminf(step, fmaxf(-step, x - ema));
      ema = fminf(ema, limit);
    }
    generation = epoch;
    primed = true;
    s.ema35 = ema;
  }
};

void hallObserverRecord(const HallObservation& sample);
uint32_t hallObserverNext();
bool hallObserverRead(uint32_t sequence, HallObservation& sample);
