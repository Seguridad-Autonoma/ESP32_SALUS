#pragma once
#include <stddef.h>
#include <stdint.h>

// One writer/reader, taskPiCommsTx. No heap, ISR, flash or locks.
struct SensorHistory {
  enum : uint8_t {
    HallUnavailable = 1, HallInvalid = 2, HallJump = 4, TractionBlocked = 8,
    AngleUnavailable = 16, AngleHolding = 32, AngleStale = 64, LimitsConflict = 128
  };
  struct Event {
    uint32_t seq, ms;
    uint8_t before, after, context;
  };
  static constexpr unsigned Capacity = 32;
  static constexpr unsigned WireSize = 43;
  Event events[Capacity]{};
  uint32_t boot, sequence = 0, lastSent = 0, lastJump = 0, lastInvalid = 0;
  uint32_t jumpAt = 0, invalidAt = 0;
  uint8_t mask = 0, count = 0, next = 0, cursor = 0;
  bool urgent = false, replay = false, jumping = false, invalid = false;
  explicit SensorHistory(uint32_t id) : boot(id) {}

  void observe(uint32_t now, uint8_t faults, uint8_t context, uint32_t jumps, uint32_t bad) {
    // Coalesce bursts of invalid edges. A counter reset isn't a new edge.
    if (jumps > lastJump) { jumping = true; jumpAt = now; }
    if (bad > lastInvalid) { invalid = true; invalidAt = now; }
    lastJump = jumps;
    lastInvalid = bad;
    if (uint32_t(now - jumpAt) >= 1000) jumping = false;
    if (uint32_t(now - invalidAt) >= 1000) invalid = false;
    if (jumping) faults |= HallJump;
    if (invalid) faults |= HallInvalid;
    if (faults == mask) return;
    if (++sequence == 0) ++sequence;
    events[next] = {sequence, now, mask, faults, context};
    next = (next + 1) % Capacity;
    if (count < Capacity) ++count;
    mask = faults;
    urgent = true;
  }

  bool due(uint32_t now) const { return uint32_t(now - lastSent) >= 500; }

  // Newest first, then cycle backwards. Under chatter every other slot
  // remains reserved for history. Every slot also reports current health.
  void encode(uint32_t now, uint8_t* wire, uint8_t (*crc)(const uint8_t*, size_t)) {
    lastSent = now;
    Event event{};
    if (count) {
      if (urgent && !replay) {
        event = events[(next + Capacity - 1) % Capacity];
        urgent = false;
        replay = true;
      } else {
        if (cursor >= count) cursor = 0;
        event = events[(next + Capacity - 1 - cursor) % Capacity];
        cursor = (cursor + 1) % count;
        replay = false;
      }
    }
    uint8_t raw[21]{};
    const uint32_t words[] = {boot, now, event.seq, event.ms};
    for (unsigned i = 0; i < 16; ++i)
      raw[i] = uint8_t(words[i / 4] >> (8 * (i % 4)));
    raw[16] = mask;
    raw[17] = event.before;
    raw[18] = event.after;
    raw[19] = event.context;
    raw[20] = crc(raw, 20);
    wire[0] = 0xF3;
    for (unsigned i = 0; i < sizeof(raw); ++i) {
      wire[1 + i * 2] = 0x60 | (raw[i] >> 4);
      wire[2 + i * 2] = 0x60 | (raw[i] & 15);
    }
  }
};
