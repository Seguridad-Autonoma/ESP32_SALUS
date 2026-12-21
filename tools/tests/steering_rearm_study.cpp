// Host-only feasibility study. No interface to actuators or release commands.
// Compile with g++ -std=c++11 -Iinclude tools/tests/steering_rearm_study.cpp
#include <cassert>
#include <cstdio>
#include <initializer_list>
#include "steering_interlock.h"

struct Observation {
  AngleGuard angle;
  SteeringInterlock lock;
  uint32_t now = 0, first = 0;
  bool tracking = false;
  unsigned samples = 0;

  // Continue watching the same filter after the actual interlock has latched.
  bool feed(uint16_t raw, uint32_t dt = 30, bool parkedEvidence = true) {
    now += dt;
    const auto result = angle.sample(raw);
    lock.sample(result, now);
    if (dt >= SteeringInterlock::maxGapMs) tracking = false;
    if (!SteeringInterlock::tripped(lock.state) || !parkedEvidence ||
        result != AngleGuard::Good) {
      tracking = false;
      return false;
    }
    if (!tracking) {
      first = now;
      samples = 0;
      tracking = true;
    }
    ++samples;
    return samples >= 60 && uint32_t(now - first) >= 2000;
  }
};

int main() {
  for (uint32_t start : {0u, 0xfffffc00u}) {
    for (bool stale : {false, true}) {
      Observation h;
      h.now = start;
      for (int i=0; i<3; ++i) h.feed(2048);
      assert(h.lock.state == SteeringInterlock::Ready);
      if (stale) h.feed(2048,120);
      else { h.feed(0xffff); h.feed(0xffff); }
      assert(h.lock.state == (stale ? SteeringInterlock::StaleTrip :
                                     SteeringInterlock::SensorTrip));
      for (int i=0; i<120; ++i) assert(!h.feed(2048,30,false));
      auto changed = h;
      for (int i=0; i<120; ++i) assert(!changed.feed(2400)); // old reference
      auto slow = h;
      for (int i=0; i<55; ++i) assert(!slow.feed(2048,50)); // insufficient samples
      for (int i=0; i<67; ++i) assert(!h.feed(2048));
      assert(h.feed(2048)); // also passes for a plausible frozen sensor
      auto gap = h;
      assert(!gap.feed(2048,120));
      assert(!gap.feed(2048));
      auto fault = h;
      assert(!fault.feed(0xffff));
      assert(!fault.feed(2048));
      assert(!h.feed(2048,30,false));
      assert(!h.feed(2048));
      assert(SteeringInterlock::fullBrake(h.lock.state));
    }
  }
  puts("PASS: host observation only. Constant angle passes; sensor liveness remains unproven.");
}
