// Parsing /device/{id}/sync exactly as the backend sends it (see
// backend/tests/test_device_contract.py). Anything malformed must be rejected as a
// whole, so a bad response can't silently replace the cached keys.
#include <unity.h>

#include "credentials.h"

using namespace ac;

void setUp() {}
void tearDown() {}

static const std::string A(64, 'a'), B(64, 'b'), C(64, 'c');

static std::string body(const std::string& entries, const std::string& tags, const std::string& ota = "null",
                        const std::string& device = "{\"unlock_ms\": 5000}") {
  return "{\"version\": 7, \"full\": true, \"entries\": " + entries + ", \"tags\": " + tags + ", \"ota\": " + ota +
         ", \"device\": " + device + "}";
}

void test_parses_backend_response() {
  SyncResult r;
  std::string error;
  std::string entries = "[{\"pin_hash\": \"" + A + "\", \"access_enabled\": true}, {\"pin_hash\": \"" + B +
                        "\", \"access_enabled\": false}]";
  std::string tags = "[{\"hash\": \"" + C + "\", \"access_enabled\": true}]";
  TEST_ASSERT_TRUE_MESSAGE(parseSync(body(entries, tags), r, error), error.c_str());
  TEST_ASSERT_EQUAL_INT64(7, r.credentials.version);
  TEST_ASSERT_EQUAL_UINT32(5000, r.credentials.unlockMs);
  Hash a, b, c;
  parseHex(A, a);
  parseHex(B, b);
  parseHex(C, c);
  TEST_ASSERT_TRUE(r.credentials.hasPin(a));
  TEST_ASSERT_FALSE(r.credentials.hasPin(b));  // disabled flat: not kept at all
  TEST_ASSERT_TRUE(r.credentials.hasTag(c));
  TEST_ASSERT_FALSE(r.hasOta);
}

void test_empty_lists_are_valid() {
  // An elevator with PINs switched off gets "entries": [] and must accept it.
  SyncResult r;
  std::string error;
  TEST_ASSERT_TRUE(parseSync(body("[]", "[]"), r, error));
  TEST_ASSERT_EQUAL(0, r.credentials.pins.size());
}

void test_ota_offer() {
  SyncResult r;
  std::string error;
  std::string ota = "{\"version\": \"2.0.1\", \"url\": \"https://x/device/firmware/door-2.0.1.bin\", \"sha256\": \"" + A + "\"}";
  TEST_ASSERT_TRUE(parseSync(body("[]", "[]", ota), r, error));
  TEST_ASSERT_TRUE(r.hasOta);
  TEST_ASSERT_EQUAL_STRING("2.0.1", r.ota.version.c_str());
  TEST_ASSERT_EQUAL_STRING(A.c_str(), r.ota.sha256.c_str());
}

void test_missing_unlock_ms_is_zero() {
  SyncResult r;
  std::string error;
  TEST_ASSERT_TRUE(parseSync(body("[]", "[]", "null", "{}"), r, error));
  TEST_ASSERT_EQUAL_UINT32(0, r.credentials.unlockMs);
}

void test_rejects_malformed() {
  SyncResult r;
  std::string error;
  const std::string ok = "[{\"pin_hash\": \"" + A + "\", \"access_enabled\": true}]";
  const char* bad[] = {
      "",
      "not json",
      "[]",
      "{\"entries\": [], \"tags\": []}",                     // no version
      "{\"version\": \"7\", \"entries\": [], \"tags\": []}",  // version as a string
      "{\"version\": 7, \"tags\": []}",                      // no entries
      "{\"version\": 7, \"entries\": []}",                   // no tags
      "{\"version\": 7, \"entries\": {}, \"tags\": []}",
  };
  for (const char* b : bad) TEST_ASSERT_FALSE_MESSAGE(parseSync(b, r, error), b);

  TEST_ASSERT_FALSE(parseSync(body("[{\"pin_hash\": \"abc\", \"access_enabled\": true}]", "[]"), r, error));
  TEST_ASSERT_FALSE(parseSync(body("[{\"pin_hash\": null, \"access_enabled\": true}]", "[]"), r, error));
  TEST_ASSERT_FALSE(parseSync(body("[{\"pin_hash\": \"" + A + "\"}]", "[]"), r, error));
  TEST_ASSERT_FALSE(parseSync(body("[{\"pin_hash\": \"" + A + "\", \"access_enabled\": 1}]", "[]"), r, error));
  TEST_ASSERT_FALSE(parseSync(body(ok, "[{\"hash\": \"" + B + "\"}]"), r, error));
  TEST_ASSERT_FALSE(parseSync(body(ok, "[]", "{\"version\": \"2.0.1\"}"), r, error));
  TEST_ASSERT_FALSE(parseSync(body(ok, "[]", "\"yes\""), r, error));
  // Cut off halfway through, like a dropped connection.
  std::string full = body(ok, "[]");
  TEST_ASSERT_FALSE(parseSync(full.substr(0, full.size() / 2), r, error));
}

void test_rejected_parse_leaves_output_untouched() {
  SyncResult r;
  std::string error;
  r.credentials.version = 3;
  r.credentials.pins.push_back(Hash{});
  TEST_ASSERT_FALSE(parseSync(body("[{\"pin_hash\": \"" + A + "\", \"access_enabled\": true}]", "nope"), r, error));
  TEST_ASSERT_EQUAL_INT64(3, r.credentials.version);
  TEST_ASSERT_EQUAL(1, r.credentials.pins.size());
}

void test_version_endpoint() {
  int64_t v = 0;
  TEST_ASSERT_TRUE(parseVersion("{\"version\": 12}", v));
  TEST_ASSERT_EQUAL_INT64(12, v);
  TEST_ASSERT_FALSE(parseVersion("{}", v));
  TEST_ASSERT_FALSE(parseVersion("{\"detail\": \"bad device secret\"}", v));
}

int main() {
  UNITY_BEGIN();
  RUN_TEST(test_parses_backend_response);
  RUN_TEST(test_empty_lists_are_valid);
  RUN_TEST(test_ota_offer);
  RUN_TEST(test_missing_unlock_ms_is_zero);
  RUN_TEST(test_rejects_malformed);
  RUN_TEST(test_rejected_parse_leaves_output_untouched);
  RUN_TEST(test_version_endpoint);
  return UNITY_END();
}
