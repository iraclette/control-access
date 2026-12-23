#pragma once
// RM6300/RDM6300 frame: STX, 10 hex digits (5-byte ID), 2 hex digits (XOR of the bytes), ETX.
// The code we use is the ID's last 3 bytes as a number: what the Wiegand readers at the
// doors report for the same card (see enroller_main.cpp, where that was checked).
#include <cstdint>

namespace enroller {

class Rdm6300 {
 public:
  // Feed every received byte; true when `code` holds a complete, valid card.
  bool feed(uint8_t b, uint32_t& code);

 private:
  uint8_t digits_[12];
  uint8_t n_ = 0;
  bool inFrame_ = false;
};

// The reader repeats a card for as long as it lies there: report it once, and again only
// after it has been away for a while.
class CardOnce {
 public:
  bool isNew(uint32_t code, uint32_t now);

 private:
  static constexpr uint32_t AWAY_MS = 1200;
  bool any_ = false;
  uint32_t last_ = 0, lastMs_ = 0;
};

// Raw scan of the buttons (0 = none) in, one press out, without contact bounce.
class KeyDebounce {
 public:
  char feed(char raw, uint32_t now);

 private:
  static constexpr uint32_t STABLE_MS = 25;
  char candidate_ = 0, held_ = 0;
  uint32_t since_ = 0;
};

}  // namespace enroller
