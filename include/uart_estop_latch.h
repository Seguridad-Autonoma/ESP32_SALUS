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
    // Never turn a full service brake into an RC handover on UART loss.
    // After a gap only a validated neutral can leave Waiting. This is
    // independent of the remote E-stop and must not acknowledge an E-stop.
    if (frame.estop) {
      state_ = Stopped;
      fullBrake_ = false;
    } else if (!frame.driveEnabled && frame.speedCmdCentiMps == 0 &&
               !frame.speedReverseRequest && frame.brake == 0) {
      state_ = Ready;
      fullBrake_ = false;
    } else if (state_ != Stopped && !frame.driveEnabled && frame.brake == 100) {
      fullBrake_ = true;
    } else if (state_ == Ready) {
      fullBrake_ = false;
    }
  }

  bool fullBrake() const { return fullBrake_; }
  bool stopped() const { return state_ == Stopped; }
  bool waiting() const { return state_ == Waiting; }

 private:
  enum State : uint8_t { Waiting, Ready, Stopped };
  bool fullBrake_ = false;
  State state_ = Waiting;
  uint32_t lastTick_ = 0;
};
