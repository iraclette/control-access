#include "canvas.h"

#include <algorithm>
#include <cmath>
#include <vector>

namespace enroller {

static uint16_t pack(Color c) { return (uint16_t)((c.r & 0xF8) << 8 | (c.g & 0xFC) << 3 | c.b >> 3); }

void Canvas::blend(int x, int y, Color c, uint32_t a) {
  if (a == 0 || x < 0 || x >= W || y < top_ || y >= top_ + rows_) return;
  uint16_t& p = px_[(y - top_) * W + x];
  if (a >= 255) {
    p = pack(c);
    return;
  }
  uint32_t r = (p >> 11) * 255 / 31, g = (p >> 5 & 63) * 255 / 63, b = (p & 31) * 255 / 31;
  p = pack({(uint8_t)((r * (255 - a) + c.r * a) / 255), (uint8_t)((g * (255 - a) + c.g * a) / 255),
            (uint8_t)((b * (255 - a) + c.b * a) / 255)});
}

void Canvas::clear(Color c) { std::fill(px_, px_ + W * rows_, pack(c)); }

void Canvas::rect(int x, int y, int w, int h, Color c) {
  int x0 = std::max(x, 0), x1 = std::min(x + w, W), y0 = std::max(y, top_), y1 = std::min(y + h, top_ + rows_);
  for (int j = y0; j < y1 && x0 < x1; j++) std::fill(px_ + (j - top_) * W + x0, px_ + (j - top_) * W + x1, pack(c));
}

static uint32_t cover(float inside) {  // distance inside the edge, in pixels -> alpha
  return inside >= 0.5f ? 255 : inside <= -0.5f ? 0 : (uint32_t)((inside + 0.5f) * 255);
}

void Canvas::roundRect(int x, int y, int w, int h, int r, Color c) {
  rect(x + r, y, w - 2 * r, h, c);
  rect(x, y + r, r, h - 2 * r, c);
  rect(x + w - r, y + r, r, h - 2 * r, c);
  for (int j = 0; j < r; j++)
    for (int i = 0; i < r; i++) {
      float dx = r - i - 0.5f, dy = r - j - 0.5f;
      uint32_t a = cover(r - std::sqrt(dx * dx + dy * dy));
      blend(x + i, y + j, c, a);
      blend(x + w - 1 - i, y + j, c, a);
      blend(x + i, y + h - 1 - j, c, a);
      blend(x + w - 1 - i, y + h - 1 - j, c, a);
    }
}

void Canvas::disc(float cx, float cy, float r, Color c, uint8_t alpha) {
  for (int y = std::max(top_, (int)(cy - r - 1)); y < std::min(top_ + rows_, (int)(cy + r + 2)); y++)
    for (int x = (int)(cx - r - 1); x < (int)(cx + r + 2); x++) {
      float dx = x + 0.5f - cx, dy = y + 0.5f - cy;
      blend(x, y, c, cover(r - std::sqrt(dx * dx + dy * dy)) * alpha / 255);
    }
}

void Canvas::ring(float cx, float cy, float r, float t, Color c, uint8_t alpha) {
  float out = r + t / 2, in = r - t / 2;
  for (int y = std::max(top_, (int)(cy - out - 1)); y < std::min(top_ + rows_, (int)(cy + out + 2)); y++)
    for (int x = (int)(cx - out - 1); x < (int)(cx + out + 2); x++) {
      float dx = x + 0.5f - cx, dy = y + 0.5f - cy, d2 = dx * dx + dy * dy;
      if (d2 > (out + 1) * (out + 1) || (in > 1 && d2 < (in - 1) * (in - 1))) continue;
      blend(x, y, c, cover(t / 2 - std::fabs(std::sqrt(d2) - r)) * alpha / 255);
    }
}

void Canvas::line(float x0, float y0, float x1, float y1, float t, Color c) {
  float vx = x1 - x0, vy = y1 - y0, len2 = vx * vx + vy * vy, m = t / 2 + 1;
  for (int y = std::max(top_, (int)(std::min(y0, y1) - m)); y < std::min(top_ + rows_, (int)(std::max(y0, y1) + m + 1)); y++)
    for (int x = (int)(std::min(x0, x1) - m); x < (int)(std::max(x0, x1) + m + 1); x++) {
      float px = x + 0.5f - x0, py = y + 0.5f - y0;
      float k = len2 > 0 ? std::min(1.f, std::max(0.f, (px * vx + py * vy) / len2)) : 0;
      float dx = px - k * vx, dy = py - k * vy;
      blend(x, y, c, cover(t / 2 - std::sqrt(dx * dx + dy * dy)));
    }
}

static uint32_t nextChar(const std::string& s, size_t& i) {  // UTF-8, up to 3 bytes
  uint8_t b = (uint8_t)s[i++];
  if (b < 0x80) return b;
  int more = b >= 0xE0 ? 2 : 1;
  uint32_t c = b & (more == 2 ? 0x0F : 0x1F);
  while (more-- && i < s.size()) c = c << 6 | ((uint8_t)s[i++] & 0x3F);
  return c;
}

static const Glyph* find(const Font& f, uint32_t code) {
  const Glyph* end = f.glyphs + f.count;
  const Glyph* g = std::lower_bound(f.glyphs, end, code, [](const Glyph& a, uint32_t c) { return a.code < c; });
  return g != end && g->code == code ? g : nullptr;
}

int Canvas::width(const Font& f, const std::string& s) {
  int w = 0;
  for (size_t i = 0; i < s.size();)
    if (const Glyph* g = find(f, nextChar(s, i))) w += g->advance;
  return w;
}

bool Canvas::has(const Font& f, const std::string& s) {
  for (size_t i = 0; i < s.size();)
    if (!find(f, nextChar(s, i))) return false;
  return true;
}

void Canvas::text(const Font& f, const std::string& s, int x, int baseline, Color c, Align a) {
  if (baseline + f.size / 2 < top_ || baseline - 2 * f.size > top_ + rows_) return;
  if (a != Align::Left) x -= a == Align::Center ? width(f, s) / 2 : width(f, s);
  for (size_t i = 0; i < s.size();) {
    const Glyph* g = find(f, nextChar(s, i));
    if (!g) continue;
    for (int j = 0; j < g->h; j++) {
      int y = baseline + g->y + j;
      if (y < top_ || y >= top_ + rows_) continue;
      for (int k = 0; k < g->w; k++) {
        uint32_t n = (uint32_t)j * g->w + k;
        uint8_t two = f.alpha[g->offset + n / 2];
        blend(x + g->x + k, y, c, (n & 1 ? two & 15 : two >> 4) * 17);
      }
    }
    x += g->advance;
  }
}

int Canvas::paragraph(const Font& f, const std::string& s, int middle, int maxWidth, int lineHeight, Color c) {
  std::vector<std::string> lines(1);
  for (size_t i = 0; i < s.size();) {
    size_t e = s.find(' ', i);
    if (e == std::string::npos) e = s.size();
    std::string word = s.substr(i, e - i), &last = lines.back();
    if (last.empty()) last = word;
    else if (width(f, last + " " + word) <= maxWidth) last += " " + word;
    else lines.push_back(word);
    i = e + 1;
  }
  int y = middle - ((int)lines.size() - 1) * lineHeight / 2 + f.size * 3 / 10;
  for (auto& l : lines) text(f, l, W / 2, y, c), y += lineHeight;
  return (int)lines.size();
}

}  // namespace enroller
