#include "unlock.h"

namespace ac {

void Unlock::open(uint32_t now, uint32_t durationMs) {
  if (open_) {
    uint32_t left = durationMs_ - (uint32_t)(now - startMs_);
    if ((uint32_t)(now - startMs_) < durationMs_ && left >= durationMs) return;
  }
  startMs_ = now;
  durationMs_ = durationMs;
  if (!open_) relay_.set(true);
  open_ = true;
}

void Unlock::tick(uint32_t now) {
  if (open_ && elapsed(now, startMs_, durationMs_)) {
    relay_.set(false);
    open_ = false;
  }
}

}  // namespace ac
