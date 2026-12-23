#pragma once
// Smooth drawing into a strip of the 240x240 screen. The C3 hasn't the memory for a whole
// frame next to WiFi and TLS, so a screen is drawn several times, one strip at a time, and
// everything outside the strip is clipped.
#include <cstdint>
#include <string>

namespace enroller {

struct Color { uint8_t r, g, b; };
struct Glyph { uint16_t code; uint32_t offset; uint8_t w, h; int8_t x, y; uint8_t advance; };
struct Font { const Glyph* glyphs; uint16_t count; const uint8_t* alpha; uint8_t size; };  // alpha: 4 bits a pixel

enum class Align { Left, Center, Right };

class Canvas {
 public:
  static constexpr int W = 240, H = 240;
  Canvas(uint16_t* strip, int top, int rows) : px_(strip), top_(top), rows_(rows) {}

  void clear(Color c);
  void rect(int x, int y, int w, int h, Color c);
  void roundRect(int x, int y, int w, int h, int radius, Color c);
  void disc(float cx, float cy, float r, Color c, uint8_t alpha = 255);
  void ring(float cx, float cy, float r, float thickness, Color c, uint8_t alpha = 255);
  void line(float x0, float y0, float x1, float y1, float thickness, Color c);  // round ends
  void text(const Font& f, const std::string& utf8, int x, int baseline, Color c, Align a = Align::Center);
  // Centred, broken between words; `middle` is the middle of the block. Returns the lines used.
  int paragraph(const Font& f, const std::string& utf8, int middle, int maxWidth, int lineHeight, Color c);

  static int width(const Font& f, const std::string& utf8);
  static bool has(const Font& f, const std::string& utf8);

 private:
  void blend(int x, int y, Color c, uint32_t alpha);
  uint16_t* px_;
  int top_, rows_;
};

}  // namespace enroller
