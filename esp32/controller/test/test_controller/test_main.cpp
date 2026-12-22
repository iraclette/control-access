// The whole controller with fake hardware: boot, offline cache, sync timing,
// revocation, failures, firmware updates and the event log.
#include <unity.h>

#include <memory>

#include "../support/fakes.h"
#include "controller.h"

using namespace ac;

static const char* SALT = "test-pin-salt";
static const char* TAG_SALT = "tag-salt";

struct Rig {
  FakeClock clock;
  FakeFs fs;
  FakeHttp http;
  FakeRelay relay;
  FakeUpdater updater;
  FakeLog log;
  ControllerConfig config;
  std::unique_ptr<Controller> c;

  Rig() {
    config.baseUrl = "https://backend.test";
    config.deviceId = "DEV1";
    config.deviceSecret = "s3cret";
    config.firmwareVersion = "2.0.0";
    config.pinSalt = SALT;
    config.tagSalt = TAG_SALT;
  }
  // A fresh boot on the same flash (what a power cut does).
  void boot(bool online = true) {
    c.reset(new Controller(config, clock, fs, http, relay, &updater, log));
    c->setNetworkUp(online);
    c->begin();
  }
  void pin(const std::string& digits) {
    for (char d : digits) c->onWiegand(4, (uint32_t)(d - '0'));
    c->onWiegand(4, 13);
  }
  void wait(uint32_t ms) {
    // Ticks in steps like the real loop() would, so timers see intermediate times.
    while (ms > 0) {
      uint32_t step = ms > 500 ? 500 : ms;
      clock.advance(step);
      ms -= step;
      c->tick();
    }
  }
};

static std::string hexPin(const std::string& pin) { return toHex(hashPin(SALT, pin)); }

static std::string syncBody(long version, const std::vector<std::string>& pins, const std::string& ota = "null",
                            uint32_t unlockMs = 5000) {
  std::string entries;
  for (auto& p : pins) {
    if (!entries.empty()) entries += ",";
    entries += "{\"pin_hash\":\"" + hexPin(p) + "\",\"access_enabled\":true}";
  }
  std::string tag = toHex(hashTag(TAG_SALT, 3735928559u));
  return "{\"version\":" + std::to_string(version) + ",\"full\":true,\"entries\":[" + entries +
         "],\"tags\":[{\"hash\":\"" + tag + "\",\"access_enabled\":true}],\"ota\":" + ota +
         ",\"device\":{\"unlock_ms\":" + std::to_string(unlockMs) + "}}";
}

static void serve(Rig& r, long version, const std::vector<std::string>& pins, const std::string& ota = "null") {
  r.http.answers["/sync"] = {200, syncBody(version, pins, ota)};
  r.http.answers["/version"] = {200, "{\"version\":" + std::to_string(version) + "}"};
}

void setUp() {}
void tearDown() {}

void test_first_boot_syncs_and_opens_for_a_valid_pin() {
  Rig r;
  serve(r, 7, {"123456"});
  r.boot();
  TEST_ASSERT_TRUE(r.log.has("cache missing"));
  r.c->tick();
  TEST_ASSERT_EQUAL(1, r.http.count("/sync"));
  TEST_ASSERT_TRUE(r.log.has("sync ok version=7 pins=1 tags=1"));
  // Same headers as v1, so the existing backend accepts it.
  TEST_ASSERT_TRUE(r.http.calls[0].url == "https://backend.test/device/DEV1/sync");
  TEST_ASSERT_TRUE(r.http.calls[0].headers[0] == std::make_pair(std::string("X-Device-Secret"), std::string("s3cret")));
  TEST_ASSERT_TRUE(r.http.calls[0].headers[1] == std::make_pair(std::string("X-Firmware-Version"), std::string("2.0.0")));

  r.pin("123456");
  TEST_ASSERT_TRUE(r.relay.energized);
  r.wait(4999);
  TEST_ASSERT_TRUE(r.relay.energized);
  r.wait(1);
  TEST_ASSERT_FALSE(r.relay.energized);

  r.pin("654321");
  TEST_ASSERT_FALSE(r.relay.energized);
  TEST_ASSERT_TRUE(r.log.has("denied pin"));
}

void test_tag_opens() {
  Rig r;
  serve(r, 7, {});
  r.boot();
  r.c->tick();
  r.c->onWiegand(26, 3735928559u);
  TEST_ASSERT_TRUE(r.relay.energized);
  r.wait(5000);
  r.c->onWiegand(26, 12345);
  TEST_ASSERT_FALSE(r.relay.energized);
}

void test_reboot_while_offline_keeps_keys() {
  // v1 kept keys only in RAM: power cut + internet down = nobody gets in.
  Rig r;
  serve(r, 7, {"123456"});
  r.boot();
  r.c->tick();
  r.http.answers.clear();  // internet gone
  r.boot(false);          // power cut
  TEST_ASSERT_TRUE(r.log.has("cache loaded version=7 pins=1 tags=1"));
  r.pin("123456");
  TEST_ASSERT_TRUE(r.relay.energized);
  r.wait(5000);
  r.c->onWiegand(26, 3735928559u);
  TEST_ASSERT_TRUE(r.relay.energized);
}

void test_corrupt_cache_fails_closed() {
  Rig r;
  serve(r, 7, {"123456"});
  r.boot();
  r.c->tick();
  r.fs.files["/creds.bin"][30] ^= 1;
  r.boot(false);
  TEST_ASSERT_TRUE(r.log.has("cache corrupt"));
  r.pin("123456");
  TEST_ASSERT_FALSE(r.relay.energized);
}

void test_unchanged_sync_does_not_rewrite_flash() {
  Rig r;
  serve(r, 7, {"123456"});
  r.boot();
  r.c->tick();
  int writes = r.fs.writes;
  TEST_ASSERT_TRUE(r.c->syncNow());
  TEST_ASSERT_TRUE(r.c->syncNow());
  TEST_ASSERT_EQUAL(writes, r.fs.writes);
}

void test_revocation_within_a_minute() {
  Rig r;
  serve(r, 7, {"123456", "111111"});
  r.boot();
  r.c->tick();
  // Staff disable flat 123456: the backend's counter moves to 8.
  serve(r, 8, {"111111"});
  r.wait(59000);
  TEST_ASSERT_EQUAL(0, r.http.count("/version"));
  r.wait(1000);
  TEST_ASSERT_EQUAL(1, r.http.count("/version"));
  TEST_ASSERT_EQUAL(2, r.http.count("/sync"));
  r.pin("123456");
  TEST_ASSERT_FALSE(r.relay.energized);
  r.pin("111111");
  TEST_ASSERT_TRUE(r.relay.energized);
}

void test_quiet_minutes_only_cost_a_version_check() {
  Rig r;
  serve(r, 7, {"123456"});
  r.boot();
  r.c->tick();
  r.wait(10UL * 60 * 1000);
  TEST_ASSERT_EQUAL(1, r.http.count("/sync"));
  TEST_ASSERT_EQUAL(10, r.http.count("/version"));
}

void test_full_sync_every_six_hours() {
  Rig r;
  serve(r, 7, {"123456"});
  r.boot();
  r.c->tick();
  r.wait(6UL * 60 * 60 * 1000 + 60000);
  TEST_ASSERT_EQUAL(2, r.http.count("/sync"));
}

void test_backend_down_keeps_keys_and_backs_off() {
  Rig r;
  serve(r, 7, {"123456"});
  r.boot();
  r.c->tick();
  r.http.answers.clear();
  r.http.calls.clear();
  // Next attempts at +60 s, then +5, +10, +20, +40, +80, +160, +300, +300... seconds.
  r.wait(60000 + 5000 + 10000 + 20000 + 40000 + 80000 + 160000 + 300000 + 300000);
  TEST_ASSERT_EQUAL(9, r.http.calls.size());
  r.pin("123456");
  TEST_ASSERT_TRUE(r.relay.energized);
  TEST_ASSERT_TRUE(r.log.has("version check failed http=0"));
}

void test_rejected_secret_or_bad_response_keeps_keys() {
  Rig r;
  serve(r, 7, {"123456"});
  r.boot();
  r.c->tick();
  r.http.answers["/sync"] = {401, "{\"detail\":\"bad device secret\"}"};
  TEST_ASSERT_FALSE(r.c->syncNow());
  r.http.answers["/sync"] = {200, "{\"version\": 8, \"entries\": [{\"pin_hash\": \"zz\"}]"};
  TEST_ASSERT_FALSE(r.c->syncNow());
  TEST_ASSERT_TRUE(r.log.has("sync failed http=401"));
  TEST_ASSERT_TRUE(r.log.has("sync rejected"));
  TEST_ASSERT_EQUAL_INT64(7, r.c->credentials().version);
  r.pin("123456");
  TEST_ASSERT_TRUE(r.relay.energized);
}

void test_no_network_call_while_door_open_or_typing() {
  Rig r;
  serve(r, 7, {"123456"});
  r.boot();
  r.c->tick();
  r.wait(55000);
  r.pin("123456");  // door open until +60 s
  r.wait(5000 - 1);
  TEST_ASSERT_EQUAL(0, r.http.count("/version"));
  r.c->onWiegand(4, 1);  // someone starts typing
  r.wait(2000);
  TEST_ASSERT_EQUAL(0, r.http.count("/version"));
  r.c->onWiegand(4, 27);  // cleared
  r.wait(500);
  TEST_ASSERT_EQUAL(1, r.http.count("/version"));
}

void test_waits_for_the_clock_and_retries_ntp() {
  // TLS needs the date. v1 asked NTP once at boot; if WiFi was down then, HTTPS never
  // worked again until a reboot.
  Rig r;
  serve(r, 7, {"123456"});
  r.clock.unix = 0;
  r.boot();
  r.c->tick();
  TEST_ASSERT_EQUAL(1, r.clock.timeSyncRequests);
  TEST_ASSERT_EQUAL(0, r.http.calls.size());
  r.wait(30000);
  TEST_ASSERT_EQUAL(2, r.clock.timeSyncRequests);
  r.wait(60000);
  TEST_ASSERT_EQUAL(3, r.clock.timeSyncRequests);
  r.clock.unix = 1760000000;  // NTP answered
  r.c->tick();
  TEST_ASSERT_EQUAL(1, r.http.count("/sync"));
  r.wait(60UL * 60 * 1000);
  TEST_ASSERT_EQUAL(3, r.clock.timeSyncRequests);
}

void test_offline_does_nothing_on_the_network() {
  Rig r;
  r.boot(false);
  r.wait(60000);
  TEST_ASSERT_EQUAL(0, r.http.calls.size());
  TEST_ASSERT_EQUAL(0, r.clock.timeSyncRequests);
}

void test_keypad_lockout_logged() {
  Rig r;
  serve(r, 7, {"123456"});
  r.boot();
  r.c->tick();
  for (int i = 0; i < 5; i++) r.pin("000000");
  TEST_ASSERT_TRUE(r.log.has("keypad locked 30s"));
  r.pin("123456");
  TEST_ASSERT_FALSE(r.relay.energized);
  r.wait(30000);
  r.pin("123456");
  TEST_ASSERT_TRUE(r.relay.energized);
}

void test_unlock_time_from_backend() {
  Rig r;
  r.http.answers["/sync"] = {200, syncBody(7, {"123456"}, "null", 20000)};
  r.boot();
  r.c->tick();
  r.pin("123456");
  r.wait(19500);
  TEST_ASSERT_TRUE(r.relay.energized);
  r.wait(500);
  TEST_ASSERT_FALSE(r.relay.energized);
}

void test_ota_offer_is_installed_from_absolute_url() {
  Rig r;
  std::string sha(64, 'd');
  serve(r, 7, {"123456"}, "{\"version\":\"2.0.1\",\"url\":\"/device/firmware/door-v2-2.0.1.bin\",\"sha256\":\"" + sha + "\"}");
  r.boot();
  r.c->tick();
  TEST_ASSERT_EQUAL(1, r.updater.urls.size());
  TEST_ASSERT_EQUAL_STRING("https://backend.test/device/firmware/door-v2-2.0.1.bin", r.updater.urls[0].c_str());
  TEST_ASSERT_EQUAL_STRING(sha.c_str(), r.updater.lastSha.c_str());
}

void test_failed_ota_waits_an_hour() {
  Rig r;
  std::string ota = "{\"version\":\"2.0.1\",\"url\":\"https://backend.test/f.bin\",\"sha256\":\"" + std::string(64, 'd') + "\"}";
  serve(r, 7, {"123456"}, ota);
  r.boot();
  r.c->tick();
  TEST_ASSERT_EQUAL(1, r.updater.urls.size());
  TEST_ASSERT_TRUE(r.log.has("ota failed 2.0.1"));
  for (int i = 0; i < 5; i++) r.c->syncNow();
  TEST_ASSERT_EQUAL(1, r.updater.urls.size());
  r.wait(60UL * 60 * 1000);
  r.c->syncNow();
  TEST_ASSERT_EQUAL(2, r.updater.urls.size());
  // Keys kept working the whole time.
  r.pin("123456");
  TEST_ASSERT_TRUE(r.relay.energized);
}

void test_ota_ignored_when_current_or_unverifiable() {
  Rig r;
  serve(r, 7, {}, "{\"version\":\"2.0.0\",\"url\":\"/f.bin\",\"sha256\":\"" + std::string(64, 'd') + "\"}");
  r.boot();
  r.c->tick();
  serve(r, 7, {}, "{\"version\":\"2.0.1\",\"url\":\"/f.bin\",\"sha256\":\"not-a-hash\"}");
  r.c->syncNow();
  serve(r, 7, {}, "{\"version\":\"2.0.1\",\"url\":\"\",\"sha256\":\"" + std::string(64, 'd') + "\"}");
  r.c->syncNow();
  TEST_ASSERT_EQUAL(0, r.updater.urls.size());
  TEST_ASSERT_TRUE(r.log.has("ota refused"));
}

void test_boot_loop_after_update_is_reported() {
  Rig r;
  serve(r, 7, {});
  r.config.firmwareVersion = "2.0.0";
  r.boot();
  r.c->tick();  // 2.0.0 marked good
  r.config.firmwareVersion = "2.0.1";
  r.http.answers.clear();
  for (int i = 0; i < 4; i++) r.boot();  // 2.0.1 never manages a sync
  TEST_ASSERT_EQUAL_UINT32(4, r.c->bootAttempts());
  TEST_ASSERT_TRUE(r.log.has("boot loop suspected: fw=2.0.1 last good=2.0.0"));
}

void test_offline_reboots_without_update_are_not_a_boot_loop() {
  Rig r;
  serve(r, 7, {});
  r.boot();
  r.c->tick();
  r.http.answers.clear();
  for (int i = 0; i < 6; i++) r.boot(false);
  TEST_ASSERT_FALSE(r.log.has("boot loop"));
}

void test_events_are_recorded_saved_and_reloaded() {
  Rig r;
  serve(r, 7, {"123456"});
  r.boot();
  r.c->tick();
  r.pin("123456");
  r.pin("999999");
  r.wait(60000);  // periodic save
  r.boot(false);
  std::vector<Event> ev = r.c->events().oldest(100);
  std::vector<EventKind> kinds;
  for (auto& e : ev) kinds.push_back(e.kind);
  // boot, cache_missing, sync_ok, granted, denied, boot, cache_loaded
  TEST_ASSERT_TRUE(kinds.size() >= 7);
  TEST_ASSERT_TRUE(kinds[0] == EventKind::Boot);
  TEST_ASSERT_TRUE(kinds[1] == EventKind::CacheMissing);
  TEST_ASSERT_TRUE(kinds[2] == EventKind::SyncOk);
  TEST_ASSERT_TRUE(kinds[3] == EventKind::Granted);
  TEST_ASSERT_TRUE(kinds[4] == EventKind::Denied);
  Hash h = hashPin(SALT, "123456");
  TEST_ASSERT_EQUAL_HEX8(h[0], ev[3].keyPrefix[0]);
  TEST_ASSERT_EQUAL_HEX8(0, ev[4].keyPrefix[0] | ev[4].keyPrefix[1] | ev[4].keyPrefix[2] | ev[4].keyPrefix[3]);
  TEST_ASSERT_EQUAL_INT64(1760000000, ev[3].unixTime);
  TEST_ASSERT_TRUE(kinds[kinds.size() - 1] == EventKind::CacheLoaded);
}

void test_pins_never_logged() {
  Rig r;
  serve(r, 7, {"123456"});
  r.boot();
  r.c->tick();
  r.pin("123456");
  r.pin("987654");
  for (auto& l : r.log.lines) {
    TEST_ASSERT_TRUE_MESSAGE(l.find("123456") == std::string::npos && l.find("987654") == std::string::npos, l.c_str());
    TEST_ASSERT_TRUE_MESSAGE(l.find(hexPin("123456")) == std::string::npos, l.c_str());
  }
}

int main() {
  UNITY_BEGIN();
  RUN_TEST(test_first_boot_syncs_and_opens_for_a_valid_pin);
  RUN_TEST(test_tag_opens);
  RUN_TEST(test_reboot_while_offline_keeps_keys);
  RUN_TEST(test_corrupt_cache_fails_closed);
  RUN_TEST(test_unchanged_sync_does_not_rewrite_flash);
  RUN_TEST(test_revocation_within_a_minute);
  RUN_TEST(test_quiet_minutes_only_cost_a_version_check);
  RUN_TEST(test_full_sync_every_six_hours);
  RUN_TEST(test_backend_down_keeps_keys_and_backs_off);
  RUN_TEST(test_rejected_secret_or_bad_response_keeps_keys);
  RUN_TEST(test_no_network_call_while_door_open_or_typing);
  RUN_TEST(test_waits_for_the_clock_and_retries_ntp);
  RUN_TEST(test_offline_does_nothing_on_the_network);
  RUN_TEST(test_keypad_lockout_logged);
  RUN_TEST(test_unlock_time_from_backend);
  RUN_TEST(test_ota_offer_is_installed_from_absolute_url);
  RUN_TEST(test_failed_ota_waits_an_hour);
  RUN_TEST(test_ota_ignored_when_current_or_unverifiable);
  RUN_TEST(test_boot_loop_after_update_is_reported);
  RUN_TEST(test_offline_reboots_without_update_are_not_a_boot_loop);
  RUN_TEST(test_events_are_recorded_saved_and_reloaded);
  RUN_TEST(test_pins_never_logged);
  return UNITY_END();
}
