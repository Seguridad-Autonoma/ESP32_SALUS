#pragma once
#include <stdint.h>

// ANGLE is a 12-bit value. Never mask a corrupt upper nibble.
template<class Bus>
uint16_t readAngleWord(Bus& bus, uint8_t address, uint8_t reg) {
  bus.beginTransmission(address);
  if (bus.write(reg) != 1) {
    bus.endTransmission(true);
    return 0xffff;
  }
  if (bus.endTransmission(false) != 0 || bus.requestFrom(int(address), 2) != 2)
    return 0xffff;
  const int high = bus.read(), low = bus.read();
  if (high < 0 || low < 0) return 0xffff;
  return uint16_t((high << 8) | low);
}

struct AngleGuard {
  enum Result { Good, Fault, Settling };
  uint16_t previous = 0xffff;
  uint8_t remaining = 0;

  Result sample(uint16_t raw) {
    if (raw > 4095) {
      remaining = 3;
      return Fault;
    }
    if (previous != 0xffff) {
      const int delta = raw > previous ? raw - previous : previous - raw;
      // Reject a full high-byte step (22.5 degrees) between PID samples.
      // Never follow a suspect step by adopting it as the new reference.
      if (delta >= 240 && delta <= 4096 - 240) {
        remaining = 3;
        return Fault;
      }
    }
    previous = raw;
    return remaining && --remaining ? Settling : Good;
  }
};
