#include "screens.h"

#include <cmath>

#include "fonts.h"

namespace enroller {

static const Color NAVY{11, 34, 48}, PANEL{24, 56, 75}, WHITE{255, 255, 255}, SOFT{158, 186, 201},
    ACCENT{74, 178, 222}, GREEN{22, 130, 78}, AMBER{178, 104, 8}, RED{184, 40, 44};

static const char *T_CONNECTING = "უკავშირდება ინტერნეტს", *T_PIN = "შეიყვანეთ PIN", *T_LOCKED = "ბევრი შეცდომა",
                  *T_FLAT = "ბინის ნომერი", *T_TAP = "მიადეთ ბარათი", *T_SENDING = "მოიცადეთ",
                  *T_ADDED = "ბარათი დაემატა", *T_MOVED = "ბარათი გადავიდა", *T_HERE = "ბარათი უკვე ამ ბინისაა",
                  *T_WRONG = "არასწორი PIN", *T_NOFLAT = "ბინა ვერ მოიძებნა", *T_BLOCKED = "ბარათი დაბლოკილია",
                  *T_OTHER = "ბარათი სხვა შენობისაა", *T_NONET = "ვერ გაიგზავნა", *T_AGAIN = "სცადეთ თავიდან",
                  *T_UNREG = "უცნობი მოწყობილობა",
                  *T_BACK = "უკან", *T_ERASE = "წაშლა", *T_NEXT = "შემდეგ", *T_YES = "დიახ", *T_NO = "არა", *T_CHARGE = "დატენეთ";

static std::string flatName(const std::string& n) { return "ბინა " + n; }
static std::string cardsText(int n) { return "ბარათები: " + std::to_string(n); }
static std::string askText(const View& v) { return "ეს ბარათი ბინა " + v.cardFlat + "-ისაა"; }
static std::string moveText(const View& v) { return "გადავიტანოთ ბინა " + v.flat + "-ში?"; }
static std::string waitText(uint32_t minutes) { return "სცადეთ " + std::to_string(minutes) + " წუთში"; }

// The two keys that do something, along the bottom like the keypad's own bottom row.
static void hints(Canvas& c, const char* star, const char* hash, Color cap, Color text) {
  if (star) {
    c.roundRect(12, 202, 28, 28, 8, cap);
    c.text(FONT_TITLE, "*", 26, 227, text);
    c.text(FONT_SMALL, star, 47, 222, text, Align::Left);
  }
  if (hash) {
    c.roundRect(200, 202, 28, 28, 8, cap);
    c.text(FONT_SMALL, "#", 214, 222, text);
    c.text(FONT_SMALL, hash, 193, 222, text, Align::Right);
  }
}

static void spinner(Canvas& c, float cx, float cy, uint32_t ms) {
  for (int i = 0; i < 8; i++) {
    int age = (int)((ms / 100 + 8 - i) % 8);
    float a = i * 0.7853982f;
    c.disc(cx + 26 * std::cos(a), cy + 26 * std::sin(a), 4.5f, ACCENT, (uint8_t)(255 - age * 28));
  }
}

// Top right corner; red, with a word on the PIN screen, when it needs charging.
static void batteryIcon(Canvas& c, int percent, bool word) {
  if (percent == Battery::UNKNOWN) return;
  bool low = percent <= Battery::LOW_PERCENT;
  Color col = low ? Color{255, 96, 90} : SOFT;
  c.roundRect(204, 8, 24, 13, 3, col);
  c.rect(228, 12, 2, 5, col);
  c.rect(206, 10, 20, 9, NAVY);
  int w = percent * 18 / 100;
  c.rect(207, 11, w < 2 ? 2 : w, 7, col);
  if (low && word) c.text(FONT_SMALL, T_CHARGE, 197, 21, col, Align::Right);
}

enum class Mark { Check, Cross };

static void result(Canvas& c, Color back, Mark mark, const char* title, const std::string& sub) {
  c.clear(back);
  c.disc(120, 74, 42, WHITE);
  if (mark == Mark::Check) {
    c.line(101, 75, 115, 89, 8, back);
    c.line(115, 89, 141, 61, 8, back);
  } else {
    c.line(105, 59, 135, 89, 8, back);
    c.line(135, 59, 105, 89, 8, back);
  }
  c.paragraph(FONT_TITLE, title, 156, 220, 30, WHITE);
  if (!sub.empty()) c.text(FONT_SMALL, sub, 120, 212, WHITE);
}

bool animated(Screen s) { return s == Screen::Connecting || s == Screen::Sending || s == Screen::Tap; }

void draw(Canvas& c, const View& v, uint32_t ms, const std::string& deviceId, int battery) {
  switch (v.screen) {
    case Screen::Added: return result(c, GREEN, Mark::Check, T_ADDED, flatName(v.flat));
    case Screen::Moved: return result(c, GREEN, Mark::Check, T_MOVED, flatName(v.flat));
    case Screen::AlreadyHere: return result(c, GREEN, Mark::Check, T_HERE, flatName(v.flat));
    case Screen::WrongPin: return result(c, RED, Mark::Cross, T_WRONG, "");
    case Screen::NoSuchFlat: return result(c, RED, Mark::Cross, T_NOFLAT, "");
    case Screen::Blocked: return result(c, RED, Mark::Cross, T_BLOCKED, "");
    case Screen::OtherBuilding: return result(c, RED, Mark::Cross, T_OTHER, "");
    case Screen::NoConnection: return result(c, RED, Mark::Cross, T_NONET, T_AGAIN);
    case Screen::LockedOut: return result(c, RED, Mark::Cross, T_LOCKED, waitText(v.minutes));
    case Screen::NotRegistered: return result(c, RED, Mark::Cross, T_UNREG, deviceId);
    default: break;
  }

  c.clear(v.screen == Screen::AskMove ? AMBER : NAVY);
  if (v.screen != Screen::AskMove) batteryIcon(c, battery, v.screen == Screen::Pin);
  switch (v.screen) {
    case Screen::Connecting:
    case Screen::Sending:
      spinner(c, 120, 92, ms);
      c.paragraph(FONT_TITLE, v.screen == Screen::Sending ? T_SENDING : T_CONNECTING, 168, 220, 30, WHITE);
      break;
    case Screen::Pin: {
      c.text(FONT_TITLE, T_PIN, 120, 60, WHITE);
      c.roundRect(16, 88, 208, 68, 16, PANEL);
      int n = (int)v.typed.size(), gap = n > 7 ? 15 : 24;
      for (int i = 0; i < n; i++) c.disc(120 + (i - (n - 1) / 2.f) * gap, 122, n > 7 ? 5 : 8, WHITE);
      if (!n) c.rect(118, 106, 3, 32, ACCENT);
      hints(c, n ? T_ERASE : nullptr, n ? T_NEXT : nullptr, PANEL, SOFT);
      break;
    }
    case Screen::Flat:
      c.text(FONT_TITLE, T_FLAT, 120, 42, WHITE);
      c.roundRect(16, 66, 208, 112, 18, PANEL);
      if (v.typed.empty()) c.rect(118, 92, 4, 60, ACCENT);
      else c.text(FONT_BIG, v.typed, 120, 151, WHITE);
      hints(c, v.typed.empty() ? T_BACK : T_ERASE, v.typed.empty() ? nullptr : T_NEXT, PANEL, SOFT);
      break;
    case Screen::Tap: {
      c.text(FONT_TITLE, flatName(v.flat), 120, 38, WHITE);
      c.text(FONT_SMALL, cardsText(v.cards), 120, 62, SOFT);
      for (int i = 0; i < 2; i++) {
        float k = (float)((ms + i * 700) % 1400) / 1400;
        c.ring(120, 116, 24 + 20 * k, 3, ACCENT, (uint8_t)(200 * (1 - k)));
      }
      c.roundRect(98, 102, 44, 29, 6, WHITE);
      c.rect(98, 109, 44, 5, ACCENT);
      c.text(FONT_TITLE, T_TAP, 120, 187, WHITE);
      hints(c, T_BACK, nullptr, PANEL, SOFT);
      break;
    }
    case Screen::AskMove:
      c.paragraph(FONT_TITLE, askText(v), 56, 224, 32, WHITE);
      c.paragraph(FONT_TITLE, moveText(v), 142, 224, 32, WHITE);
      hints(c, T_NO, T_YES, {128, 72, 0}, WHITE);
      break;
    default: break;
  }
}

std::vector<TextUse> allTexts() {
  View v;
  v.flat = v.cardFlat = "0000";
  std::vector<TextUse> all;
  for (const char* s : {T_PIN, T_FLAT, T_TAP}) all.push_back({&FONT_TITLE, s, 230});
  all.push_back({&FONT_TITLE, flatName("0000"), 230});
  // Paragraphs break between words, so each word has to fit.
  for (std::string s : {std::string(T_CONNECTING), std::string(T_SENDING), std::string(T_ADDED), std::string(T_MOVED),
                        std::string(T_HERE), std::string(T_WRONG), std::string(T_NOFLAT), std::string(T_BLOCKED),
                        std::string(T_OTHER), std::string(T_NONET), std::string(T_LOCKED), std::string(T_UNREG),
                        askText(v), moveText(v)})
    for (size_t i = 0; i < s.size();) {
      size_t e = std::min(s.find(' ', i), s.size());
      all.push_back({&FONT_TITLE, s.substr(i, e - i), 220});
      i = e + 1;
    }
  for (std::string s : {std::string(T_AGAIN), cardsText(88), waitText(15), std::string("0123456789ABCDEF")})
    all.push_back({&FONT_SMALL, s, 230});
  // The two hints share the 146 pixels between their keys.
  for (std::string s : {std::string(T_ERASE) + "  " + T_NEXT, std::string(T_NO) + "  " + T_YES, std::string(T_BACK)})
    all.push_back({&FONT_SMALL, s, 146});
  all.push_back({&FONT_SMALL, T_CHARGE, 180});
  all.push_back({&FONT_BIG, "0000", 200});
  return all;
}

}  // namespace enroller
