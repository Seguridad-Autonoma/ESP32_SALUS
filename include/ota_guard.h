#pragma once
#include <atomic>
#include <stdint.h>

namespace otaGuard {
enum class Signal : uint8_t { Drive, Steering, Telemetry, Network, Count };
enum class Mode : uint8_t { Normal, Trial, Recovery, Maintenance };
extern std::atomic<Mode> mode;
inline bool active() { return mode.load() != Mode::Normal; }
inline bool recovering() { return mode.load() == Mode::Recovery; }
bool acceptsUpload();
template <typename Server>
void service(Server& server) {
  if (acceptsUpload()) server.handle();
}
void begin();
void pulse(Signal signal, bool good);
void poll();
const char* status();
}
