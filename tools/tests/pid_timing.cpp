#include "pid_timing.h"
#include <cassert>

int main() {
  PidTiming t;
  assert(!t.missed(90000, 1000, 30000)); // startup
  for (int i = 0; i < 692; ++i) assert(!t.missed(30783, 2430, 30000));
  assert(!t.missed(59999, 30000, 30000));
  assert(t.missed(60000, 1000, 30000));
  assert(t.missed(71895, 1000, 30000));
  assert(t.missed(31000, 30001, 30000));
  assert(!t.missed(61000, 1100, 30000));
  assert(!t.missed(5000, 900, 30000)); // early RC wakeup
  const uint32_t before = UINT32_MAX - 10000;
  assert(!t.missed(uint32_t(20999) - before, 900, 30000));
}
