#include "uart_estop_latch.h"
#include <initializer_list>
#include <cassert>

struct Frame {
  uint32_t lastFrameTick;
  bool estop, driveEnabled;
  uint16_t speedCmdCentiMps;
  bool speedReverseRequest;
  uint8_t brake;
};

int main() {
  for (bool missing : {false, true}) {
    UartEstopLatch latch;
    auto send = [&](Frame f) { latch.update(true, f, 120); };
    send({0, false, false, 0, false, 100});
    assert(latch.fullBrake() && latch.waiting() && !latch.stopped());
    send({1, false, true, 160, false, 0});
    assert(latch.fullBrake() && latch.waiting());
    send({2, false, false, 0, false, 0});
    send({20, false, false, 0, false, 100});
    assert(latch.fullBrake() && !latch.stopped() && !latch.waiting());
    if (missing) latch.update(false, Frame{}, 120);
    send({141, false, true, 160, false, 0});
    assert(latch.fullBrake() && latch.waiting() && !latch.stopped());
    send({161, false, false, 0, false, 0});
    assert(!latch.waiting() && !latch.fullBrake());
    send({181, false, false, 0, false, 100});
    send({301, false, true, 160, false, 0});
    assert(!latch.stopped() && !latch.waiting() && !latch.fullBrake());
    send({321, true, false, 0, false, 100});
    send({341, false, false, 0, false, 100});
    send({361, false, true, 160, false, 0});
    assert(latch.stopped());
  }
}
