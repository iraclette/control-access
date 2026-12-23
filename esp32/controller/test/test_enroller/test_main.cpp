// The desk enroller without hardware: reader frames, buttons, every step, and the screens.
#include <unity.h>

#include "flow.h"
#include "fonts.h"
#include "rdm6300.h"
#include "screens.h"

using namespace enroller;

void setUp() {}
void tearDown() {}

static const std::string HASH(64, 'a');

static bool feed(Rdm6300& r, const std::string& s, uint32_t& code) {
  bool ok = false;
  for (char c : s) ok = r.feed((uint8_t)c, code) || ok;
  return ok;
}

static Reply ok(const std::string& result = "", const std::string& flat = "045", int cards = 0) {
  Reply r;
  r.status = 200;
  r.result = result;
  r.flat = flat;
  r.cards = cards;
  return r;
}

static Reply fail(int status, const std::string& detail = "", uint32_t retry = 0) {
  Reply r;
  r.status = status;
  r.detail = detail;
  r.retryAfterS = retry;
  return r;
}

static void type(Flow& f, const std::string& keys, uint32_t now = 0) {
  for (char k : keys) f.key(k, now);
}

static Request sent(Flow& f) {
  Request r;
  f.takeRequest(r);
  return r;
}

#define ON(s) TEST_ASSERT_TRUE(f.view().screen == Screen::s)

static void toTap(Flow& f, uint32_t now = 0) {
  f.online(true, now);
  type(f, "4821#", now);
  TEST_ASSERT_TRUE(sent(f).kind == Request::Unlock);
  f.reply(ok(), now);
  type(f, "45#", now);
  TEST_ASSERT_TRUE(sent(f).kind == Request::FindFlat);
  f.reply(ok("", "045", 2), now);
  ON(Tap);
}

void test_reader_frame_gives_the_wiegand_code() {
  Rdm6300 r;
  uint32_t code = 0;
  // 01 00 12 34 56, checksum 01^00^12^34^56 = 71; the code is 0x123456.
  TEST_ASSERT_TRUE(feed(r, "\x02" "010012345671" "\x03", code));
  TEST_ASSERT_EQUAL_UINT32(0x123456, code);
}

void test_reader_ignores_bad_frames_and_recovers() {
  Rdm6300 r;
  uint32_t code = 0;
  TEST_ASSERT_FALSE(feed(r, "\x02" "010012345672" "\x03", code));   // checksum
  TEST_ASSERT_FALSE(feed(r, "\x02" "0100123456" "\x03", code));     // short
  TEST_ASSERT_FALSE(feed(r, "\x02" "0100123456711" "\x03", code));  // long
  TEST_ASSERT_FALSE(feed(r, "\x02" "0100XX345671" "\x03", code));   // not hex
  TEST_ASSERT_FALSE(feed(r, "345671" "\x03", code));                // joined halfway
  TEST_ASSERT_TRUE(feed(r, "\x02" "0100" "\x02" "010012345671" "\x03", code));
}

void test_a_card_left_on_the_reader_counts_once() {
  CardOnce c;
  TEST_ASSERT_TRUE(c.isNew(7, 0));
  for (uint32_t t = 100; t < 20000; t += 100) TEST_ASSERT_FALSE(c.isNew(7, t));
  TEST_ASSERT_TRUE(c.isNew(8, 20000));
  TEST_ASSERT_TRUE(c.isNew(8, 21300));
}

void test_buttons_do_not_bounce_or_repeat() {
  KeyDebounce d;
  std::string got;
  const char raw[] = {'5', 0, '5', '5', '5', '5', '5', '5', 0, '5', 0, 0, 0, 0, 0, '5', '5', '5', '5', '5'};
  for (size_t i = 0; i < sizeof raw; i++)
    if (char k = d.feed(raw[i], (uint32_t)i * 10)) got += k;
  TEST_ASSERT_EQUAL_STRING("55", got.c_str());
}

void test_add_a_card_then_another() {
  Flow f;
  ON(Connecting);
  toTap(f);
  f.card(HASH, 10);
  ON(Sending);
  Request r = sent(f);
  TEST_ASSERT_TRUE(r.kind == Request::AddCard);
  TEST_ASSERT_EQUAL_STRING("card", r.path().c_str());
  TEST_ASSERT_EQUAL_STRING(("{\"pin\":\"4821\",\"flat\":\"045\",\"hash\":\"" + HASH + "\",\"move\":false}").c_str(), r.body().c_str());
  f.reply(ok("added", "045", 3), 20);
  ON(Added);
  TEST_ASSERT_TRUE(f.takeSound() == Sound::Good);
  f.card(std::string(64, 'b'), 100);  // straight away, no waiting for the message
  ON(Sending);
  f.reply(ok("added", "045", 4), 200);
  f.tick(200 + Flow::MESSAGE_MS);
  ON(Tap);
  TEST_ASSERT_EQUAL(4, f.view().cards);
}

void test_moving_needs_a_yes() {
  Flow f;
  toTap(f);
  f.card(HASH, 0);
  sent(f);
  f.reply(ok("other_flat", "012", 2), 0);
  ON(AskMove);
  TEST_ASSERT_EQUAL_STRING("012", f.view().cardFlat.c_str());
  f.card(std::string(64, 'b'), 0);  // another card can't answer the question
  type(f, "123");
  ON(AskMove);
  Request r;
  TEST_ASSERT_FALSE(f.takeRequest(r));
  f.key('*', 0);
  ON(Tap);
  f.card(HASH, 0);
  sent(f);
  f.reply(ok("other_flat", "012", 2), 0);
  f.key('#', 0);
  r = sent(f);
  TEST_ASSERT_TRUE(r.move);
  TEST_ASSERT_EQUAL_STRING(HASH.c_str(), r.hash.c_str());
  TEST_ASSERT_EQUAL_STRING("045", r.flat.c_str());
  f.reply(ok("moved", "045", 3), 0);
  ON(Moved);
}

void test_cards_do_nothing_before_a_flat_is_chosen() {
  Flow f;
  Request r;
  f.online(true, 0);
  f.card(HASH, 0);
  ON(Pin);
  type(f, "4821#");
  sent(f);
  f.reply(ok(), 0);
  f.card(HASH, 0);
  ON(Flat);
  TEST_ASSERT_FALSE(f.takeRequest(r));
}

void test_erasing_going_back_and_locking() {
  Flow f;
  toTap(f);
  f.key('*', 0);
  ON(Flat);
  TEST_ASSERT_EQUAL_STRING("", f.view().typed.c_str());
  type(f, "123456");
  TEST_ASSERT_EQUAL_STRING("1234", f.view().typed.c_str());
  type(f, "****");
  ON(Flat);
  f.key('*', 0);  // back from an empty number locks the box
  ON(Pin);
  type(f, "#");
  ON(Pin);
  type(f, "12");
  TEST_ASSERT_EQUAL_STRING("**", f.view().typed.c_str());  // digits never shown
}

void test_wrong_pin_and_wrong_flat() {
  Flow f;
  f.online(true, 0);
  type(f, "1111#");
  sent(f);
  f.reply(fail(403, "wrong PIN"), 0);
  ON(WrongPin);
  type(f, "4821#");  // typing on skips the message
  TEST_ASSERT_EQUAL_STRING("4821", sent(f).pin.c_str());
  f.reply(ok(), 0);
  type(f, "999#");
  sent(f);
  f.reply(fail(404), 0);
  ON(NoSuchFlat);
  f.key('*', 0);  // only skips the message, doesn't also lock
  ON(Flat);
  TEST_ASSERT_EQUAL_STRING("", f.view().typed.c_str());
}

void test_lockout_counts_down() {
  Flow f;
  f.online(true, 0);
  type(f, "1111#");
  sent(f);
  f.reply(fail(429, "locked", 900), 0);
  ON(LockedOut);
  TEST_ASSERT_EQUAL_UINT32(15, f.view().minutes);
  type(f, "4821#", 1000);
  Request r;
  TEST_ASSERT_FALSE(f.takeRequest(r));
  f.tick(14 * 60000 + 1);
  TEST_ASSERT_EQUAL_UINT32(1, f.view().minutes);
  f.online(false, 14 * 60000 + 2);
  ON(LockedOut);
  f.online(true, 14 * 60000 + 3);
  f.tick(15 * 60000);
  ON(Pin);
}

void test_locks_itself_when_left_alone() {
  Flow f;
  toTap(f, 1000);
  f.tick(1000 + Flow::AUTO_LOCK_MS - 1);
  ON(Tap);
  f.tick(1000 + Flow::AUTO_LOCK_MS);
  ON(Pin);
  type(f, "#", 1000 + Flow::AUTO_LOCK_MS);
  ON(Pin);  // the PIN is forgotten
}

void test_lost_connection_returns_to_the_same_step() {
  Flow f;
  toTap(f);
  f.online(false, 10);
  ON(Connecting);
  f.online(true, 20);
  ON(Tap);
  TEST_ASSERT_EQUAL_STRING("045", f.view().flat.c_str());
  f.card(HASH, 30);
  sent(f);
  f.reply(fail(-1), 40);
  ON(NoConnection);
  f.tick(40 + Flow::MESSAGE_MS);
  ON(Tap);
  f.online(false, 5000);  // and it still locks itself while offline
  f.tick(5000 + Flow::AUTO_LOCK_MS);
  f.online(true, 6000 + Flow::AUTO_LOCK_MS);
  ON(Pin);
}

void test_unknown_box_and_odd_answers() {
  Flow f;
  f.online(true, 0);
  type(f, "4821#");
  sent(f);
  f.reply(fail(401, "unknown device"), 0);
  ON(NotRegistered);
  f.key('#', 0);
  ON(Pin);
  toTap(f);
  f.card(HASH, 0);
  sent(f);
  f.reply(ok("something new"), 0);
  ON(NoConnection);
}

void test_reading_the_servers_json() {
  Reply r = Reply::parse(200, "{\"result\":\"other_flat\",\"flat\":\"012\",\"cards\":2}", 0);
  TEST_ASSERT_EQUAL_STRING("other_flat", r.result.c_str());
  TEST_ASSERT_EQUAL_STRING("012", r.flat.c_str());
  TEST_ASSERT_EQUAL(2, r.cards);
  r = Reply::parse(200, "{\"result\":\"other_building\",\"flat\":null,\"cards\":0}", 0);
  TEST_ASSERT_EQUAL_STRING("", r.flat.c_str());
  TEST_ASSERT_EQUAL_STRING("wrong PIN", Reply::parse(403, "{\"detail\":\"wrong PIN\"}", 0).detail.c_str());
  TEST_ASSERT_EQUAL(502, Reply::parse(502, "<html>", 0).status);
}

void test_every_text_can_be_drawn_and_fits() {
  for (auto& t : allTexts()) {
    TEST_ASSERT_TRUE_MESSAGE(Canvas::has(*t.font, t.text), t.text.c_str());
    TEST_ASSERT_TRUE_MESSAGE(Canvas::width(*t.font, t.text) <= t.maxWidth, t.text.c_str());
  }
}

void test_strips_draw_the_same_picture_as_one_piece() {
  static uint16_t whole[240 * 240], strip[240 * 24];
  for (int s = 0; s <= (int)Screen::NotRegistered; s++) {
    View v;
    v.screen = (Screen)s;
    v.typed = "12";
    v.flat = v.cardFlat = "045";
    Canvas all(whole, 0, 240);
    draw(all, v, 700, "A1B2C3D4E5F6", 10);
    for (int y = 0; y < 240; y += 24) {
      Canvas part(strip, y, 24);
      draw(part, v, 700, "A1B2C3D4E5F6", 10);
      TEST_ASSERT_EQUAL_MEMORY(whole + y * 240, strip, sizeof strip);
    }
  }
}

void test_battery_level_is_steady_and_optional() {
  Battery b;
  TEST_ASSERT_EQUAL(Battery::UNKNOWN, b.percent());
  b.sample(120);  // nothing wired to the pin
  TEST_ASSERT_EQUAL(Battery::UNKNOWN, b.percent());
  b.sample(4200);
  TEST_ASSERT_EQUAL(100, b.percent());
  Battery c;
  c.sample(3800);
  TEST_ASSERT_EQUAL(52, c.percent());
  c.sample(3650);  // one WiFi burst
  TEST_ASSERT_EQUAL(52, c.percent());
  for (int i = 0; i < 100; i++) c.sample(3600);
  TEST_ASSERT_TRUE(c.percent() <= Battery::LOW_PERCENT);
  for (int i = 0; i < 100; i++) c.sample(3200);
  TEST_ASSERT_EQUAL(0, c.percent());
}

int main() {
  UNITY_BEGIN();
  RUN_TEST(test_reader_frame_gives_the_wiegand_code);
  RUN_TEST(test_reader_ignores_bad_frames_and_recovers);
  RUN_TEST(test_a_card_left_on_the_reader_counts_once);
  RUN_TEST(test_buttons_do_not_bounce_or_repeat);
  RUN_TEST(test_add_a_card_then_another);
  RUN_TEST(test_moving_needs_a_yes);
  RUN_TEST(test_cards_do_nothing_before_a_flat_is_chosen);
  RUN_TEST(test_erasing_going_back_and_locking);
  RUN_TEST(test_wrong_pin_and_wrong_flat);
  RUN_TEST(test_lockout_counts_down);
  RUN_TEST(test_locks_itself_when_left_alone);
  RUN_TEST(test_lost_connection_returns_to_the_same_step);
  RUN_TEST(test_unknown_box_and_odd_answers);
  RUN_TEST(test_reading_the_servers_json);
  RUN_TEST(test_every_text_can_be_drawn_and_fits);
  RUN_TEST(test_strips_draw_the_same_picture_as_one_piece);
  RUN_TEST(test_battery_level_is_steady_and_optional);
  return UNITY_END();
}
