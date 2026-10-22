// Keypad entry, the brute-force lockout and the non-blocking relay.
#include <unity.h>

#include "../support/fakes.h"
#include "keypad.h"
#include "unlock.h"

using namespace ac;

void setUp() {}
void tearDown() {}

static const uint32_t STAR = 27, HASH = 13;

static KeyResult type(Keypad& k, const std::string& digits, uint32_t now, std::string& entry) {
  for (char c : digits) k.key((uint32_t)(c - '0'), now, entry);
  return k.key(HASH, now, entry);
}

void test_digits_then_hash_submits() {
  Keypad k;
  std::string entry;
  TEST_ASSERT_TRUE(type(k, "123456", 0, entry) == KeyResult::Submitted);
  TEST_ASSERT_EQUAL_STRING("123456", entry.c_str());
  // Raw 4-bit codes for # work too.
  for (char c : std::string("4321")) k.key((uint32_t)(c - '0'), 0, entry);
  TEST_ASSERT_TRUE(k.key(11, 0, entry) == KeyResult::Submitted);
  TEST_ASSERT_EQUAL_STRING("4321", entry.c_str());
}

void test_star_clears() {
  Keypad k;
  std::string entry;
  k.key(9, 0, entry);
  k.key(9, 0, entry);
  k.key(STAR, 0, entry);
  TEST_ASSERT_TRUE(type(k, "1234", 0, entry) == KeyResult::Submitted);
  TEST_ASSERT_EQUAL_STRING("1234", entry.c_str());
}

void test_half_typed_code_times_out() {
  Keypad k;
  std::string entry;
  k.key(1, 0, entry);
  k.key(2, 0, entry);
  TEST_ASSERT_TRUE(k.typing());
  k.tick(8000);
  TEST_ASSERT_FALSE(k.typing());
  TEST_ASSERT_TRUE(type(k, "3456", 8000, entry) == KeyResult::Submitted);
  TEST_ASSERT_EQUAL_STRING("3456", entry.c_str());
}

void test_too_short_is_not_a_failure() {
  Keypad k;
  std::string entry;
  for (int i = 0; i < 10; i++) TEST_ASSERT_TRUE(type(k, "12", 0, entry) == KeyResult::TooShort);
  TEST_ASSERT_FALSE(k.lockedOut(0));
}

void test_overlong_code_submits_as_wrong() {
  Keypad k;
  std::string entry = "x";
  TEST_ASSERT_TRUE(type(k, "1234567890123", 0, entry) == KeyResult::Submitted);
  TEST_ASSERT_EQUAL_STRING("", entry.c_str());
}

void test_lockout_after_five_wrong_codes() {
  Keypad k;
  std::string entry;
  for (int i = 0; i < 4; i++) {
    type(k, "000000", 0, entry);
    k.result(false, 0);
  }
  TEST_ASSERT_FALSE(k.lockedOut(0));
  type(k, "000000", 0, entry);
  k.result(false, 0);
  TEST_ASSERT_TRUE(k.lockedOut(0));
  TEST_ASSERT_EQUAL_UINT32(30000, k.lockoutRemaining(0));
  // Even the right code is ignored while locked.
  TEST_ASSERT_TRUE(type(k, "123456", 29999, entry) == KeyResult::LockedOut);
  TEST_ASSERT_TRUE(type(k, "123456", 30000, entry) == KeyResult::Submitted);
}

void test_lockout_doubles_and_caps() {
  Keypad k;
  std::string entry;
  uint32_t now = 0;
  uint32_t expected[] = {30000, 60000, 120000, 240000, 480000, 900000, 900000};
  for (uint32_t want : expected) {
    for (int i = 0; i < 5; i++) {
      type(k, "000000", now, entry);
      k.result(false, now);
    }
    TEST_ASSERT_EQUAL_UINT32(want, k.lockoutRemaining(now));
    now += want;
  }
}

void test_correct_code_forgives() {
  Keypad k;
  std::string entry;
  for (int i = 0; i < 4; i++) k.result(false, 0);
  k.result(true, 0);
  for (int i = 0; i < 4; i++) k.result(false, 0);
  TEST_ASSERT_FALSE(k.lockedOut(0));
}

void test_quiet_period_forgives() {
  Keypad k;
  for (int i = 0; i < 4; i++) k.result(false, 0);
  k.tick(10UL * 60 * 1000);
  TEST_ASSERT_EQUAL(0, k.failures());
  k.result(false, 10UL * 60 * 1000);
  TEST_ASSERT_FALSE(k.lockedOut(10UL * 60 * 1000));
}

void test_lockout_across_millis_wraparound() {
  // millis() wraps after ~49.7 days of uptime; a lockout started just before must
  // still last 30 s, not end instantly or last 49 days.
  Keypad k;
  std::string entry;
  uint32_t now = 0xFFFFFFFFu - 10000;
  for (int i = 0; i < 5; i++) k.result(false, now);
  TEST_ASSERT_TRUE(k.lockedOut(now + 20000));  // wrapped past zero
  TEST_ASSERT_FALSE(k.lockedOut(now + 30000));
}

void test_unlock_holds_then_releases() {
  FakeRelay relay;
  Unlock u(relay);
  u.begin();
  TEST_ASSERT_FALSE(relay.energized);
  u.open(1000, 5000);
  TEST_ASSERT_TRUE(relay.energized);
  u.tick(5999);
  TEST_ASSERT_TRUE(relay.energized);
  u.tick(6000);
  TEST_ASSERT_FALSE(relay.energized);
  TEST_ASSERT_FALSE(u.isOpen());
}

void test_unlock_extends_but_never_shortens() {
  FakeRelay relay;
  Unlock u(relay);
  u.open(0, 5000);
  u.open(4000, 5000);  // extends to 9000
  u.open(8000, 100);   // shorter than the 1 s left: ignored
  u.tick(8999);
  TEST_ASSERT_TRUE(relay.energized);
  u.tick(9000);
  TEST_ASSERT_FALSE(relay.energized);
  // Switched on and off exactly once: no relay chatter.
  TEST_ASSERT_EQUAL(2, relay.history.size());
}

void test_unlock_across_wraparound() {
  FakeRelay relay;
  Unlock u(relay);
  uint32_t start = 0xFFFFFFFFu - 1000;
  u.open(start, 5000);
  u.tick(start + 4000);
  TEST_ASSERT_TRUE(relay.energized);
  u.tick(start + 5000);
  TEST_ASSERT_FALSE(relay.energized);
}

int main() {
  UNITY_BEGIN();
  RUN_TEST(test_digits_then_hash_submits);
  RUN_TEST(test_star_clears);
  RUN_TEST(test_half_typed_code_times_out);
  RUN_TEST(test_too_short_is_not_a_failure);
  RUN_TEST(test_overlong_code_submits_as_wrong);
  RUN_TEST(test_lockout_after_five_wrong_codes);
  RUN_TEST(test_lockout_doubles_and_caps);
  RUN_TEST(test_correct_code_forgives);
  RUN_TEST(test_quiet_period_forgives);
  RUN_TEST(test_lockout_across_millis_wraparound);
  RUN_TEST(test_unlock_holds_then_releases);
  RUN_TEST(test_unlock_extends_but_never_shortens);
  RUN_TEST(test_unlock_across_wraparound);
  return UNITY_END();
}
