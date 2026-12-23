#include "rdm6300.h"

namespace enroller {

static int hexValue(uint8_t c) {
  if (c >= '0' && c <= '9') return c - '0';
  if (c >= 'A' && c <= 'F') return c - 'A' + 10;
  if (c >= 'a' && c <= 'f') return c - 'a' + 10;
  return -1;
}

bool Rdm6300::feed(uint8_t b, uint32_t& code) {
  if (b == 0x02) {
    inFrame_ = true;
    n_ = 0;
    return false;
  }
  if (!inFrame_) return false;
  if (b != 0x03) {
    int v = hexValue(b);
    if (v < 0 || n_ == 12) inFrame_ = false;
    else digits_[n_++] = (uint8_t)v;
    return false;
  }
  inFrame_ = false;
  if (n_ != 12) return false;
  uint8_t bytes[6], x = 0;
  for (int i = 0; i < 6; i++) bytes[i] = (uint8_t)(digits_[2 * i] << 4 | digits_[2 * i + 1]);
  for (int i = 0; i < 5; i++) x ^= bytes[i];
  if (x != bytes[5]) return false;
  code = (uint32_t)bytes[2] << 16 | (uint32_t)bytes[3] << 8 | bytes[4];
  return true;
}

bool CardOnce::isNew(uint32_t code, uint32_t now) {
  bool repeat = any_ && code == last_ && now - lastMs_ < AWAY_MS;
  any_ = true;
  last_ = code;
  lastMs_ = now;
  return !repeat;
}

char KeyDebounce::feed(char raw, uint32_t now) {
  if (raw != candidate_) {
    candidate_ = raw;
    since_ = now;
    return 0;
  }
  if (candidate_ == held_ || now - since_ < STABLE_MS) return 0;
  held_ = candidate_;
  return held_;
}

}  // namespace enroller
