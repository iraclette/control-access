#include "keypad.h"

#include "hal.h"

namespace ac {

void Keypad::clear() {
  buffer_.clear();
  overflow_ = false;
}

KeyResult Keypad::key(uint32_t code, uint32_t now, std::string& entry) {
  tick(now);
  if (lockedOut(now)) {
    clear();
    return KeyResult::LockedOut;
  }
  lastKeyMs_ = now;

  if (code <= 9) {
    if (buffer_.size() < config_.maxLength) {
      buffer_ += (char)('0' + code);
    } else {
      overflow_ = true;  // too long to be a real code: # will count it as a wrong one
    }
    return KeyResult::None;
  }
  if (code == 10 || code == 27) {
    clear();
    return KeyResult::None;
  }
  if (code == 11 || code == 13) {
    if (!overflow_ && buffer_.size() < config_.minLength) {
      clear();
      return KeyResult::TooShort;
    }
    entry = overflow_ ? std::string() : buffer_;
    clear();
    return KeyResult::Submitted;
  }
  return KeyResult::None;
}

void Keypad::tick(uint32_t now) {
  if (typing() && elapsed(now, lastKeyMs_, config_.entryTimeoutMs)) clear();
  if (locked_ && elapsed(now, lockStartMs_, lockDurationMs_)) {
    locked_ = false;
    // The quiet period that forgives starts when the lockout ends, or a long lockout
    // would reset the doubling by itself.
    lastFailureMs_ = lockStartMs_ + lockDurationMs_;
  }
  if ((failures_ || lockouts_) && !locked_ && elapsed(now, lastFailureMs_, config_.resetAfterMs)) {
    failures_ = 0;
    lockouts_ = 0;
  }
}

void Keypad::result(bool granted, uint32_t now) {
  if (granted) {
    failures_ = 0;
    lockouts_ = 0;
    return;
  }
  lastFailureMs_ = now;
  if (++failures_ < config_.maxFailures) return;

  uint32_t duration = config_.lockoutMs;
  for (uint8_t i = 0; i < lockouts_ && duration < config_.maxLockoutMs; i++) duration *= 2;
  if (duration > config_.maxLockoutMs) duration = config_.maxLockoutMs;
  if (lockouts_ < 255) lockouts_++;
  failures_ = 0;
  locked_ = true;
  lockStartMs_ = now;
  lockDurationMs_ = duration;
}

bool Keypad::lockedOut(uint32_t now) const { return locked_ && !elapsed(now, lockStartMs_, lockDurationMs_); }

uint32_t Keypad::lockoutRemaining(uint32_t now) const {
  return lockedOut(now) ? lockDurationMs_ - (uint32_t)(now - lockStartMs_) : 0;
}

}  // namespace ac
