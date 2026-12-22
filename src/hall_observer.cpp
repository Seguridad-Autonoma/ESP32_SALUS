#include "hall_observer.h"

namespace {
constexpr uint32_t capacity = 128;
HallObservation samples[capacity];
uint32_t cursor = 0, used = 0;
portMUX_TYPE observerLock = portMUX_INITIALIZER_UNLOCKED;
}

void hallObserverRecord(const HallObservation& sample) {
  portENTER_CRITICAL(&observerLock);
  samples[cursor++ % capacity] = sample;
  if (used < capacity) ++used;
  portEXIT_CRITICAL(&observerLock);
}

uint32_t hallObserverNext() {
  portENTER_CRITICAL(&observerLock);
  const uint32_t result = cursor;
  portEXIT_CRITICAL(&observerLock);
  return result;
}

bool hallObserverRead(uint32_t sequence, HallObservation& sample) {
  portENTER_CRITICAL(&observerLock);
  const uint32_t age = cursor - sequence;
  const bool found = age && age <= used;
  if (found) sample = samples[sequence % capacity];
  portEXIT_CRITICAL(&observerLock);
  return found;
}
