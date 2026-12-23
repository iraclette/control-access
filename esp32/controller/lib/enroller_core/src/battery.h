#pragma once
#include <cstdint>

namespace enroller {

// Charge of a LiPo cell from its voltage, steadied: WiFi bursts pull the voltage down for a
// moment, and the number shouldn't jump about.
class Battery {
 public:
  static constexpr int UNKNOWN = -1, LOW_PERCENT = 15;
  void sample(uint32_t millivolts);
  int percent() const { return percent_; }  // UNKNOWN until measured, or with no battery wired

 private:
  float mv_ = 0;
  int percent_ = UNKNOWN;
};

}  // namespace enroller
