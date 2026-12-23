#pragma once
#include <vector>

#include "battery.h"
#include "canvas.h"
#include "flow.h"

namespace enroller {

// Draws `view` as it looks `ms` after it appeared.
void draw(Canvas& c, const View& view, uint32_t ms, const std::string& deviceId, int battery = Battery::UNKNOWN);
bool animated(Screen s);  // needs redrawing while nothing changes

// Every text at its longest, so a test can check that all letters exist and lines fit.
struct TextUse { const Font* font; std::string text; int maxWidth; };
std::vector<TextUse> allTexts();

}  // namespace enroller
