#pragma once
#include <atomic>
#include <stdint.h>

namespace otaGuard {
enum class Signal : uint8_t { Drive, Steering, Telemetry, Network, Count };
extern std::atomic<bool> inhibited;
inline bool active() { return inhibited.load(std::memory_order_acquire); }
void begin();
void pulse(Signal signal, bool good);
void poll();
const char* status();
}
