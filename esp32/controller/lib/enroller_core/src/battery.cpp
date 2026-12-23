#include "battery.h"

namespace enroller {

// A typical LiPo under a light load. Close enough for an icon.
static int fromVoltage(float mv) {
  static const struct { int mv, percent; } CURVE[] = {
      {3300, 0}, {3500, 5}, {3600, 12}, {3700, 30}, {3800, 52}, {3900, 68}, {4000, 82}, {4150, 100}};
  if (mv <= CURVE[0].mv) return 0;
  for (int i = 1; i < 8; i++)
    if (mv < CURVE[i].mv) {
      float k = (mv - CURVE[i - 1].mv) / (CURVE[i].mv - CURVE[i - 1].mv);
      return (int)(CURVE[i - 1].percent + k * (CURVE[i].percent - CURVE[i - 1].percent));
    }
  return 100;
}

void Battery::sample(uint32_t mv) {
  if (mv < 2500) {  // the cell's protection cuts off above this: nothing is connected
    mv_ = 0;
    percent_ = UNKNOWN;
    return;
  }
  mv_ = mv_ == 0 ? mv : mv_ + (mv - mv_) * 0.03f;
  int p = fromVoltage(mv_);
  // Ignore a wobble of one or two percent, so the screen isn't redrawn for nothing.
  if (percent_ == UNKNOWN || p >= percent_ + 3 || p <= percent_ - 3 || p == 0 || p == 100) percent_ = p;
}

}  // namespace enroller
