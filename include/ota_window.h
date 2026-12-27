#pragma once
#include <stdint.h>
#include <string.h>

// 0x20..22 share only the framing and CRC with the F1/F2 diagnostics.
// The single UART reader owns Challenge. It never calls WiFi or waits for the AP.
namespace otaWindow {
constexpr uint8_t Status = 0x20, Open = 0x21, Close = 0x22;
constexpr uint32_t TimeoutMs = 600000, ChallengeMs = 3000;
enum State : uint8_t { Off, Starting, Ready, Closing, Held, Fault, Trial, Recovery };
enum Action : uint8_t { None, Start, Stop };

struct Challenge {
  uint32_t token = 0, issued = 0;
  Action request(uint8_t op, const uint8_t* data, uint32_t now, uint32_t random,
                 State state, uint8_t* reply) {
    reply[1] = state;
    uint32_t value = 0, reserved = 0;
    memcpy(&value, data, 4);
    memcpy(&reserved, data + 4, 4);
    if (op == Status && !value && !reserved) {
      token = random | 1u;
      issued = now;
      memcpy(reply + 4, &token, 4);
      return None;
    }
    if (reserved || !token || token != value || uint32_t(now - issued) >= ChallengeMs) {
      reply[0] = 1;
      return None;
    }
    token = 0;
    if (op == Open && state == Off) return Start;
    if (op == Close && state == Ready) return Stop;
    reply[0] = 2;
    return None;
  }
};

template<class Command, class Hall, class Drive, class Rc>
bool parked(const Command& cmd, const Hall& hall, const Drive& drive, const Rc& rc,
            bool recent) {
  return recent && cmd.driverReady && cmd.hasFrame && cmd.estop && !cmd.driveEnabled &&
         !cmd.speedCmdCentiMps && cmd.brake == 100 && hall.driverReady &&
         hall.hallMask > 0 && (hall.hallMask < 7) && hall.speedMps > -0.025f &&
         hall.speedMps < 0.025f && drive.valid && drive.piFresh && drive.piEstopActive &&
         drive.appliedBrakePercent == 100 && !drive.directionSwitching &&
         !rc.rcDriveArmed && !rc.rcSourceLatched;
}

inline bool expired(uint32_t now, uint32_t opened) {
  return uint32_t(now - opened) >= TimeoutMs;
}
void handle(uint8_t op, const uint8_t* data, uint32_t now, uint32_t random, uint8_t* reply);
}
