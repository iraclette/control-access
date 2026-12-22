// Saving to flash: the key cache must survive a power cut at any instant, and a
// damaged file must be recognised as damaged, never half-read.
#include <unity.h>

#include "../support/fakes.h"
#include "atomic_file.h"
#include "credentials.h"
#include "event_log.h"

using namespace ac;

void setUp() {}
void tearDown() {}

static CredentialSet sampleSet(int64_t version, int nPins) {
  CredentialSet s;
  s.version = version;
  s.unlockMs = 5000;
  for (int i = 0; i < nPins; i++) s.pins.push_back(sha256("pin" + std::to_string(i)));
  s.tags.push_back(sha256("tag"));
  s.normalize();
  return s;
}

void test_roundtrip() {
  FakeFs fs;
  CredentialCache cache(fs, "/creds.bin");
  CredentialSet saved = sampleSet(7, 153), loaded;
  TEST_ASSERT_TRUE(cache.save(saved));
  TEST_ASSERT_TRUE(cache.load(loaded) == LoadResult::Loaded);
  TEST_ASSERT_EQUAL_INT64(7, loaded.version);
  TEST_ASSERT_EQUAL_UINT32(5000, loaded.unlockMs);
  TEST_ASSERT_TRUE(loaded.sameKeys(saved));
  TEST_ASSERT_TRUE(loaded.hasPin(sha256("pin42")));
  TEST_ASSERT_FALSE(loaded.hasPin(sha256("pin999")));
  TEST_ASSERT_EQUAL(0, fs.files.count("/creds.bin.tmp"));
}

void test_missing() {
  FakeFs fs;
  CredentialSet out;
  TEST_ASSERT_TRUE(CredentialCache(fs, "/creds.bin").load(out) == LoadResult::Missing);
}

void test_every_flipped_byte_is_detected() {
  FakeFs fs;
  CredentialCache cache(fs, "/creds.bin");
  cache.save(sampleSet(3, 4));
  const std::string good = fs.files["/creds.bin"];
  for (size_t i = 0; i < good.size(); i++) {
    fs.files["/creds.bin"] = good;
    fs.files["/creds.bin"][i] ^= 0x10;
    CredentialSet out;
    TEST_ASSERT_TRUE_MESSAGE(cache.load(out) == LoadResult::Corrupt, ("byte " + std::to_string(i)).c_str());
  }
}

void test_truncated_file_is_corrupt() {
  FakeFs fs;
  CredentialCache cache(fs, "/creds.bin");
  cache.save(sampleSet(3, 4));
  const std::string good = fs.files["/creds.bin"];
  for (size_t len = 0; len < good.size(); len++) {
    fs.files["/creds.bin"] = good.substr(0, len);
    CredentialSet out;
    TEST_ASSERT_TRUE(cache.load(out) == LoadResult::Corrupt);
  }
}

// The important one: cut the power at every step of a save (and after every byte of
// the write). Loading afterwards must give either the old keys or the new ones.
void test_power_cut_at_any_point_keeps_old_or_new() {
  const CredentialSet oldSet = sampleSet(1, 10), newSet = sampleSet(2, 11);
  FakeFs probe;
  CredentialCache(probe, "/creds.bin").save(newSet);
  const size_t fileSize = probe.files["/creds.bin"].size();

  for (bool renameFails : {false, true}) {
    for (int ops = 0; ops < 4; ops++) {
      for (size_t bytes = 0; bytes <= fileSize; bytes += (ops == 0 ? 1 : fileSize)) {
        FakeFs fs;
        fs.renameOverExistingFails = renameFails;
        CredentialCache cache(fs, "/creds.bin");
        TEST_ASSERT_TRUE(cache.save(oldSet));
        fs.opsBeforeCut = ops;
        fs.bytesOnCut = bytes;
        bool finished = false;
        try {
          finished = cache.save(newSet);
        } catch (PowerCut&) {
        }
        fs.opsBeforeCut = -1;
        CredentialSet out;
        TEST_ASSERT_TRUE(cache.load(out) == LoadResult::Loaded);
        TEST_ASSERT_TRUE(out.version == 1 || out.version == 2);
        TEST_ASSERT_TRUE(out.sameKeys(out.version == 1 ? oldSet : newSet));
        if (finished) TEST_ASSERT_EQUAL_INT64(2, out.version);
      }
    }
  }
}

void test_rename_fallback_when_filesystem_refuses_overwrite() {
  FakeFs fs;
  fs.renameOverExistingFails = true;
  CredentialCache cache(fs, "/creds.bin");
  TEST_ASSERT_TRUE(cache.save(sampleSet(1, 2)));
  TEST_ASSERT_TRUE(cache.save(sampleSet(2, 3)));
  CredentialSet out;
  TEST_ASSERT_TRUE(cache.load(out) == LoadResult::Loaded);
  TEST_ASSERT_EQUAL_INT64(2, out.version);
}

void test_decode_rejects_inconsistent_counts() {
  std::string data = encodeCredentials(sampleSet(1, 2));
  CredentialSet out;
  TEST_ASSERT_TRUE(decodeCredentials(data, out));
  TEST_ASSERT_FALSE(decodeCredentials(data + "x", out));
  TEST_ASSERT_FALSE(decodeCredentials(data.substr(0, data.size() - 1), out));
  data[20] = 99;  // tag count, now larger than the data
  TEST_ASSERT_FALSE(decodeCredentials(data, out));
}

void test_event_log_roundtrip() {
  EventLog log(10);
  Event e;
  e.kind = EventKind::Granted;
  e.credential = Credential::Pin;
  e.unixTime = 1760000123;
  e.uptimeMs = 4242;
  e.keyPrefix[0] = 0xAB;
  e.detail = -7;
  log.add(e);
  log.add(Event());
  EventLog copy(10);
  TEST_ASSERT_TRUE(copy.decode(log.encode()));
  TEST_ASSERT_EQUAL(2, copy.size());
  Event got = copy.oldest(1)[0];
  TEST_ASSERT_EQUAL_UINT32(1, got.seq);
  TEST_ASSERT_TRUE(got.kind == EventKind::Granted && got.credential == Credential::Pin);
  TEST_ASSERT_EQUAL_INT64(1760000123, got.unixTime);
  TEST_ASSERT_EQUAL_UINT32(4242, got.uptimeMs);
  TEST_ASSERT_EQUAL_HEX8(0xAB, got.keyPrefix[0]);
  TEST_ASSERT_EQUAL_INT32(-7, got.detail);
  // Sequence numbers continue after a reboot.
  TEST_ASSERT_EQUAL_UINT32(3, copy.add(Event()).seq);
  TEST_ASSERT_FALSE(copy.decode(log.encode().substr(1)));
}

int main() {
  UNITY_BEGIN();
  RUN_TEST(test_roundtrip);
  RUN_TEST(test_missing);
  RUN_TEST(test_every_flipped_byte_is_detected);
  RUN_TEST(test_truncated_file_is_corrupt);
  RUN_TEST(test_power_cut_at_any_point_keeps_old_or_new);
  RUN_TEST(test_rename_fallback_when_filesystem_refuses_overwrite);
  RUN_TEST(test_decode_rejects_inconsistent_counts);
  RUN_TEST(test_event_log_roundtrip);
  return UNITY_END();
}
