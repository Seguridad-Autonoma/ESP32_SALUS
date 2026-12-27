#pragma once
#include <stdint.h>
#if defined(SALUS_UART_OTA) && SALUS_UART_OTA != 1 && SALUS_UART_OTA != 2
#error "Unknown UART OTA profile"
#endif

namespace otaGuard {
enum class Decision { Wait, Commit, Revert, Hold, Normal };
struct Trial {
  uint32_t start = 0, since = 0, last = 0;
  bool tracking = false;
  Decision sample(uint32_t now, bool ok) {
    if (now - start >= 60000) return Decision::Revert;
#if SALUS_UART_OTA == 1
    // Bench rehearsal only. Local health (including AP IP) cannot prove that
    // the Jetson can reach the updater. Never accept this trial permanently.
    (void)ok;
    return Decision::Wait;
#else
    if (now - last > 250 || !ok) tracking = false;
    last = now;
    if (!ok) return Decision::Wait;
    if (!tracking) {
      since = now;
      tracking = true;
    }
    return now - since >= 5000 ? Decision::Commit : Decision::Wait;
#endif
  }
};

// Only an IDF pending trial with a verified fallback may change otadata.
template <class Platform>
Decision finish(Decision action, Platform& api) {
  if (action == Decision::Commit) {
    if (api.confirm()) return Decision::Normal;
    action = Decision::Revert;
  }
  if (action == Decision::Revert) {
    api.rollback();  // Never returns on success.
    return Decision::Hold;
  }
  return action;
}
}
