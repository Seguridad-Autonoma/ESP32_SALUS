#pragma once
#include <stddef.h>
#include <stdint.h>

// Optional, lower priority than control, maintenance, health and traction.
// Only the UART TX task owns this state. No bus access and no dynamic allocation.
struct SteeringTrace {
  static constexpr size_t Body = 37;
  static constexpr size_t WireSize = 1 + 2 * (Body + 1);
  uint32_t lastMs = 0;
  uint16_t sequence = 0;

  // Eleven 10 ms TX slots avoid sampling only one phase of a 20 ms read loop.
  bool due(uint32_t nowMs) const { return uint32_t(nowMs - lastMs) >= 110; }

  template <class Snapshot>
  void encode(uint8_t* out, uint32_t nowMs, int64_t nowUs, uint32_t boot, uint32_t tx,
              const Snapshot& sample, int16_t angle, uint8_t (*crc)(const uint8_t*, size_t)) {
    lastMs = nowMs;
    const int64_t age = nowUs - sample.angleReadEndUs;
    uint8_t raw[Body + 1]{};
    auto put = [&](size_t pos, uint64_t value, size_t bytes) {
      for (size_t i = 0; i < bytes; ++i) raw[pos + i] = uint8_t(value >> (8 * i));
    };
    raw[0] = 1;
    put(1, boot, 4);
    put(5, ++sequence, 2);
    put(7, tx, 4);
    put(11, sample.angleReadEndUs, 8);
    put(19, age >= 0 && age < UINT32_MAX ? uint32_t(age) : UINT32_MAX, 4);
    put(23, sample.angleReadTimeUs, 4);
    put(27, sample.angleAttempts, 4);
    put(31, sample.angleFaults, 4);
    put(35, uint16_t(angle), 2);  // Exact centered value/sentinel from this 0x55.
    raw[Body] = crc(raw, Body);
    out[0] = 0xF5;
    for (size_t i = 0; i <= Body; ++i) {
      out[1 + 2 * i] = 0x60 | (raw[i] >> 4);
      out[2 + 2 * i] = 0x60 | (raw[i] & 15);
    }
  }
};
