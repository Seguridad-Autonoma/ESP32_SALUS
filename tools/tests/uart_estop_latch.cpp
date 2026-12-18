#include "uart_estop_latch.h"
#include <cassert>

int main() {
  UartEstopLatch stop;
  assert(!stop.update(false, true));
  assert(stop.update(true, true));
  for (int i = 0; i < 10000; ++i) assert(stop.update(false, false));
  assert(stop.update(true, true));
  assert(!stop.update(true, false));
  assert(stop.update(true, true));
  UartEstopLatch reboot;
  assert(!reboot.update(false, false));
}
