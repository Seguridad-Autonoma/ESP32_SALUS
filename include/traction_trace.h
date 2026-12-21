#pragma once
#include <stdint.h>
#include <stddef.h>
#include <math.h>

// Plain data copied with the existing Hall/drive snapshots. No wire struct casts.
struct HallDetail {
  uint32_t repeated = 0, zero = 0, seven = 0, lastUs = 0;
  uint8_t edge = 0, epoch = 0;
};
struct DriveDetail {
  uint32_t ms = 0;
  float ramp = 0, raw = 0, filtered = 0, p = 0, i = 0, d = 0, base = 0;
  uint8_t duty = 0, flags = 0, mode = 0;
};

struct TractionTrace {
  static constexpr size_t Body = 48, WireSize = 1 + 2 * (Body + 1);
  uint32_t last = 0, bad = 0, jumps = 0;
  uint16_t seq = 0;
  bool sent = false;

  template<class H, class D>
  bool due(uint32_t now, const H& h, const D& drive) const {
    const bool active = drive.speedTargetSignedMps != 0 || drive.directionSwitching ||
        (h.hasTransition && h.transitionAgeUs <= 500000) ||
        bad != h.transitionsInvalidState || jumps != h.transitionsInvalidJump;
    return !sent || uint32_t(now - last) >= (active ? 125U : 2000U);
  }

  static int quant(float v, int limit) {
    if (!isfinite(v)) return -limit - 1;
    return v > limit ? limit : (v < -limit ? -limit : int(lroundf(v)));
  }

  template<class H, class D>
  void encode(uint8_t* out, uint32_t boot, uint32_t now, uint32_t us, const H& h,
              const D& drive, uint8_t status, int16_t angle,
              uint8_t (*crc)(const uint8_t*, size_t)) {
    last = now;
    sent = true;
    bad = h.transitionsInvalidState;
    jumps = h.transitionsInvalidJump;
    const auto& x = drive.detail;
    const auto& e = h.detail;
    uint8_t raw[Body + 1]{};
    // Arduino.h defines word(...) as makeWord(...), which would discard these writes.
    auto putU16LE = [&](int n, uint16_t val) {
      raw[n] = uint8_t(val);
      raw[n+1] = uint8_t(val >> 8);
    };
    putU16LE(0, boot); putU16LE(2, boot >> 16);
    putU16LE(4, now); putU16LE(6, now >> 16);
    putU16LE(8, ++seq); putU16LE(10, h.transitionsOk);
    putU16LE(12, e.repeated); putU16LE(14, e.zero); putU16LE(16, e.seven); putU16LE(18, jumps);
    raw[20] = e.edge;
    const uint32_t age = uint32_t(us - e.lastUs) / 1000U;
    putU16LE(21, age < 65535 ? age : 65535);
    putU16LE(23, h.transitionPeriodUs < 65535 ? h.transitionPeriodUs : 65535);
    putU16LE(25, quant(drive.speedTargetSignedMps * 1000, 32767));
    putU16LE(27, quant(x.ramp * 1000, 32767));
    putU16LE(29, quant(x.raw * 100, 32767));
    putU16LE(31, quant(x.filtered * 100, 32767));
    // Two signed 12-bit values in three bytes, resolution 0.1 percentage point.
    auto pair = [&](int offset, float a, float b) {
      uint16_t lo = uint16_t(quant(a * 10, 2047)) & 4095;
      uint16_t hi = uint16_t(quant(b * 10, 2047)) & 4095;
      raw[offset] = uint8_t(lo);
      raw[offset + 1] = uint8_t((lo >> 8) | (hi << 4));
      raw[offset + 2] = uint8_t(hi >> 4);
    };
    pair(33, x.p, x.i);
    pair(36, x.d, x.base);
    raw[39] = x.duty;
    raw[40] = drive.appliedBrakePercent;
    raw[41] = angle == INT16_MIN ? 128 : quant(angle / 100.0f, 127);
    raw[42] = x.flags;
    raw[43] = status;
    raw[44] = x.mode;
    raw[45] = e.epoch;
    raw[46] = uint32_t(now - x.ms) < 255 ? uint8_t(now - x.ms) : 255;
    raw[47] = h.hallMask;
    raw[Body] = crc(raw, Body);
    out[0] = 0xf4;
    for (size_t k=0; k<=Body; ++k) {
      out[1+2*k] = 0x60 | (raw[k] >> 4);
      out[2+2*k] = 0x60 | (raw[k] & 15);
    }
  }
};
