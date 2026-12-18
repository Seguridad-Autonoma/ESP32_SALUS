#pragma once

// RX on the other core can publish between task wakeup and the snapshot.
// Read the clock AFTER copying, never subtract from an earlier wakeup tick.
template<class Snapshot, class Tick, class Read, class Clock>
bool readFreshUart(Snapshot& frame, Tick& age, Tick limit, Read read, Clock clock) {
  const bool ready = read(frame);
  const Tick now = clock();
  age = frame.hasFrame ? Tick(now - frame.lastFrameTick) : Tick(0);
  return ready && frame.hasFrame && age <= limit;
}
