#include <cstdio>
#include "pid_stub.h"
#include "steering_diagnostics.h"

// Little-endian host, synthetic clock and UART frames over stdin/stdout only.
int main([[maybe_unused]] int argc, char**) {
  PidController pid;
  steeringDiagnosticLoad(pid);
  uint8_t frame[25];
  uint32_t now;
  while (fread(&now, sizeof(now), 1, stdin)) {
    if (!fread(frame, sizeof(frame), 1, stdin)) return 1;
    if (argc == 3) {
      static uint32_t tick = 0;
      PidRuntimeSnapshot sample{};
      sample.sensorValid = sample.steeringFromPi = true;
      sample.outputPercent = -17.25f;
      while (tick + 30 <= now) {
        tick += 30;
        if (steeringDiagnosticProfilePending())
          steeringDiagnosticTick(pid, true, false, 0, tick);
        steeringDiagnosticSample(sample, -17, tick * 1000);
      }
    }
    steeringDiagnosticRequest(frame, now);
    if (!steeringDiagnosticResponse(frame, now)) return 2;
    if (argc == 3 && steeringDiagnosticPersistencePending()) {
      steeringDiagnosticPersist(true);
      steeringDiagnosticTick(pid, false, true, 0, now + 1);
    } else if (steeringDiagnosticProfilePending()) {
      steeringDiagnosticTick(pid, true, false, 1, now + 1);
    }
    if (!fwrite(frame, sizeof(frame), 1, stdout) || fflush(stdout)) return 3;
    for (unsigned i = 0; i < (argc > 1 ? 6u : 8u); ++i)
      steeringObserve(true, 234, 2, 11, now + 30 * (i + 1));
  }
}
