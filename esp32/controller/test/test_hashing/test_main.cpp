// SHA-256 and the PIN/tag hashing. The expected values come from Python's hashlib, the
// same function the backend uses (app/core/security.py), so a mismatch here would mean
// no PIN ever works on a device.
#include <unity.h>

#include "credentials.h"
#include "sha256.h"

using namespace ac;

void setUp() {}
void tearDown() {}

void test_known_vectors() {
  TEST_ASSERT_EQUAL_STRING("e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855", toHex(sha256("")).c_str());
  TEST_ASSERT_EQUAL_STRING("ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad", toHex(sha256("abc")).c_str());
  TEST_ASSERT_EQUAL_STRING("248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1",
                           toHex(sha256("abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq")).c_str());
}

void test_streaming_matches_one_shot() {
  std::string million(1000000, 'a');
  Sha256 s;
  for (size_t i = 0; i < million.size(); i += 1000 + (i % 7)) {
    size_t n = million.size() - i < 1000 + (i % 7) ? million.size() - i : 1000 + (i % 7);
    s.update(million.data() + i, n);
  }
  TEST_ASSERT_EQUAL_STRING("cdc76e5c9914fb9281a1c7e284d73e67f1809a48a497200e046d39ccc7112cd0", toHex(s.finish()).c_str());
}

void test_pin_hash_matches_backend() {
  // hashlib.sha256(b"test-pin-salt123456").hexdigest()
  TEST_ASSERT_EQUAL_STRING("97c8ca1ce49643c77a3337d889615301e46ff2d555b38976d359b8f92229d43b",
                           toHex(hashPin("test-pin-salt", "123456")).c_str());
}

void test_tag_hash_uses_decimal_code_like_v1() {
  // v1: sha256Hex(TAG_SALT + String(code)) with the code as an unsigned decimal.
  TEST_ASSERT_EQUAL_STRING("21a46868fc798cdc899583699b4f8fbb336c5c5b1dcfffcf99a91a5b286185b9",
                           toHex(hashTag("tag-salt", 0xDEADBEEF)).c_str());
}

void test_parse_hex() {
  Hash h;
  TEST_ASSERT_TRUE(parseHex("E3B0C44298FC1C149AFBF4C8996FB92427AE41E4649B934CA495991B7852B855", h));
  TEST_ASSERT_EQUAL_STRING("e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855", toHex(h).c_str());
  TEST_ASSERT_FALSE(parseHex("e3b0", h));
  TEST_ASSERT_FALSE(parseHex(std::string(63, 'a') + "g", h));
  TEST_ASSERT_FALSE(parseHex(std::string(65, 'a'), h));
}

int main() {
  UNITY_BEGIN();
  RUN_TEST(test_known_vectors);
  RUN_TEST(test_streaming_matches_one_shot);
  RUN_TEST(test_pin_hash_matches_backend);
  RUN_TEST(test_tag_hash_uses_decimal_code_like_v1);
  RUN_TEST(test_parse_hex);
  return UNITY_END();
}
