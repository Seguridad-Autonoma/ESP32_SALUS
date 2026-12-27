#include "uart_estop_latch.h"
#include "uart_snapshot_age.h"
#include <cassert>

struct Frame {
  uint32_t lastFrameTick = 0;
  bool hasFrame = true, estop = false, driveEnabled = false;
  uint16_t speedCmdCentiMps = 0;
  bool speedReverseRequest = false;
  uint8_t brake = 0;
};

int main() {
  UartEstopLatch latch;
  Frame cmd;
  auto sample = [&](uint32_t now, bool driver = true) {
    uint32_t age;
    const bool fresh = readFreshUart(cmd, age, 120u, [&](Frame&) { return driver; },
                                     [&] { return now; });
    latch.update(fresh, cmd, 120u);
  };
  cmd.hasFrame = false;
  sample(0);
  assert(latch.waiting() && !latch.stopped());
  cmd.hasFrame = true;
  sample(0, false);
  assert(latch.waiting());
  cmd.driveEnabled = true;
  sample(0);
  assert(latch.waiting());
  cmd.driveEnabled = false;
  cmd.speedCmdCentiMps = 50;
  sample(0);
  assert(latch.waiting());
  cmd.speedCmdCentiMps = 0;
  cmd.speedReverseRequest = true;
  sample(0);
  assert(latch.waiting());
  cmd.speedReverseRequest = false;
  cmd.brake = 20;
  sample(0);
  assert(latch.waiting());
  cmd.brake = 0;
  sample(0);
  assert(!latch.waiting() && !latch.stopped());
  cmd.lastFrameTick = 20;
  cmd.driveEnabled = true;
  sample(140);
  assert(!latch.waiting());
  sample(141);
  assert(latch.waiting());
  cmd.lastFrameTick = 160;
  sample(160);
  assert(latch.waiting());
  cmd.estop = true;
  sample(160);
  cmd.estop = false;
  for (uint32_t t = 161; t < 10000; ++t) {
    sample(t);
    assert(latch.stopped());
  }
  cmd.lastFrameTick = 10000;
  sample(10000);
  assert(latch.stopped());
  cmd.driveEnabled = false;
  sample(10000);
  assert(!latch.stopped() && !latch.waiting());

  // Missed gap between samples and natural 32-bit tick rollover.
  cmd.lastFrameTick = UINT32_MAX - 19;
  sample(cmd.lastFrameTick);
  cmd.driveEnabled = true;
  cmd.lastFrameTick = 100;
  sample(100);
  assert(!latch.waiting());
  cmd.lastFrameTick = 221;
  sample(221);
  assert(latch.waiting());
}
