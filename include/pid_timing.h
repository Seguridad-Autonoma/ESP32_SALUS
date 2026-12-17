#pragma once
#include <stdint.h>

// RC notifications can wake the loop early. Without RC the timed wait is normal.
// The interval already includes the previous execution. Charge a long execution
// once, not again at the next wakeup.
struct PidTiming {
  uint32_t previousExecutionUs = 0;
  bool started = false;

  bool missed(uint32_t intervalUs, uint32_t executionUs, uint32_t periodUs) {
    const bool skipped = started && previousExecutionUs <= periodUs &&
                         intervalUs / 2 >= periodUs;
    started = true;
    previousExecutionUs = executionUs;
    return skipped || executionUs > periodUs;
  }
};
