#pragma once

#include <stdint.h>

// Drive samples only validated control frames. A watchdog hold must never
// masquerade as a remote E-stop (including for OTA acceptance).
class UartEstopLatch {
 public:
  template<class Frame>
  void update(bool fresh, const Frame& frame, uint32_t timeoutTicks) {
    // A gap may straddle two Drive cycles even if both snapshots are fresh.
    if (state_ == Ready && (!fresh || uint32_t(frame.lastFrameTick - lastTick_) > timeoutTicks)) {
      state_ = Waiting;
    }
    if (!fresh) return;
    lastTick_ = frame.lastFrameTick;
    if (frame.estop) {
      state_ = Stopped;
    } else if (!frame.driveEnabled && frame.speedCmdCentiMps == 0 &&
               !frame.speedReverseRequest && frame.brake == 0) {
      state_ = Ready;
    }
  }

  bool stopped() const { return state_ == Stopped; }
  bool waiting() const { return state_ == Waiting; }

 private:
  enum State : uint8_t { Waiting, Ready, Stopped };
  State state_ = Waiting;
  uint32_t lastTick_ = 0;
};
