#pragma once

// Keypad entry (digits, * to clear, # to submit) with a brute-force lockout: after
// `maxFailures` wrong codes in a row the keypad ignores input for `lockoutMs`, doubling
// on each further lockout up to `maxLockoutMs`. A correct code, or `resetAfterMs`
// without a wrong one, forgives everything.

#include <cstdint>
#include <string>

namespace ac {

struct KeypadConfig {
  uint32_t entryTimeoutMs = 8000;  // a half-typed code is dropped after this
  size_t minLength = 4;
  size_t maxLength = 12;
  uint8_t maxFailures = 5;
  uint32_t lockoutMs = 30000;
  uint32_t maxLockoutMs = 15UL * 60 * 1000;
  uint32_t resetAfterMs = 10UL * 60 * 1000;
};

enum class KeyResult {
  None,       // digit stored, cleared, or ignored
  Submitted,  // `code` holds a complete entry to check
  TooShort,   // # pressed on fewer than minLength digits (not counted as a failure)
  LockedOut,  // input ignored, see lockoutRemaining()
};

class Keypad {
 public:
  explicit Keypad(KeypadConfig config = KeypadConfig()) : config_(config) {}

  // Wiegand key codes: 0-9 digits, 27 = '*' and 13 = '#' (the Wiegand library maps
  // the raw 10/11 to ESC/ENTER; the raw values are accepted too).
  KeyResult key(uint32_t code, uint32_t now, std::string& entry);
  void tick(uint32_t now);
  // Call after checking a Submitted entry.
  void result(bool granted, uint32_t now);

  bool lockedOut(uint32_t now) const;
  uint32_t lockoutRemaining(uint32_t now) const;
  uint8_t failures() const { return failures_; }
  bool typing() const { return !buffer_.empty() || overflow_; }

 private:
  void clear();

  KeypadConfig config_;
  std::string buffer_;
  bool overflow_ = false;
  uint32_t lastKeyMs_ = 0;
  uint8_t failures_ = 0;
  uint8_t lockouts_ = 0;
  uint32_t lastFailureMs_ = 0;
  bool locked_ = false;
  uint32_t lockStartMs_ = 0;
  uint32_t lockDurationMs_ = 0;
};

}  // namespace ac
