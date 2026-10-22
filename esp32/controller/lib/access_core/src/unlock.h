#pragma once

// Holds the relay open for a while without blocking (v1 used delay(), which froze the
// keypad, sync and LED for the whole unlock time). Opening again while open extends
// the time instead of cutting it short.

#include <cstdint>

#include "hal.h"

namespace ac {

class Unlock {
 public:
  explicit Unlock(Relay& relay) : relay_(relay) {}

  void begin() { relay_.set(false); }
  void open(uint32_t now, uint32_t durationMs);
  void tick(uint32_t now);
  bool isOpen() const { return open_; }

 private:
  Relay& relay_;
  bool open_ = false;
  uint32_t startMs_ = 0;
  uint32_t durationMs_ = 0;
};

}  // namespace ac
