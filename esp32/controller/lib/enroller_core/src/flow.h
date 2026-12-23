#pragma once
// What the desk enroller does, without any hardware: keys, cards and server answers go in;
// a View to draw, a sound and a Request to send come out. The server decides everything
// (PIN, lockout, which cards may move); see backend/app/api/routes/enroll.py.
#include <cstdint>
#include <string>

namespace enroller {

enum class Screen {
  Connecting, Pin, LockedOut, Flat, Tap, Sending, AskMove,
  Added, Moved, AlreadyHere,                                  // good news
  WrongPin, NoSuchFlat, Blocked, OtherBuilding, NoConnection,  // bad news
  NotRegistered,
};

struct View {
  Screen screen = Screen::Connecting;
  std::string typed;     // flat number being typed, or one '*' per PIN digit
  std::string flat;      // the chosen flat, as the server writes it
  std::string cardFlat;  // AskMove: where the card is now
  int cards = 0;
  uint32_t minutes = 0;  // LockedOut
  bool operator==(const View& o) const {
    return screen == o.screen && typed == o.typed && flat == o.flat && cardFlat == o.cardFlat &&
           cards == o.cards && minutes == o.minutes;
  }
};

enum class Sound { None, Key, Card, Good, Ask, Bad };

struct Request {
  enum Kind { None, Unlock, FindFlat, AddCard } kind = None;
  std::string pin, flat, hash;
  bool move = false;
  std::string path() const;  // after /device/{id}/enroll/
  std::string body() const;
};

struct Reply {
  int status = 0;  // HTTP status, 0 or less = no answer
  std::string detail, result, flat;
  int cards = 0;
  uint32_t retryAfterS = 0;
  static Reply parse(int status, const std::string& body, uint32_t retryAfterS);
};

class Flow {
 public:
  static constexpr uint32_t AUTO_LOCK_MS = 3UL * 60 * 1000;
  static constexpr uint32_t MESSAGE_MS = 2500;
  static constexpr size_t MAX_PIN = 12, MAX_FLAT = 4;

  void online(bool up, uint32_t now);
  void key(char k, uint32_t now);  // '0'-'9', '*' = back, '#' = OK
  void card(const std::string& hash, uint32_t now);
  void tick(uint32_t now);
  void wake(uint32_t now) { lastInput_ = now; }

  bool takeRequest(Request& out);  // send it, then call reply()
  void reply(const Reply& r, uint32_t now);
  Sound takeSound();

  const View& view() const { return view_; }
  uint32_t idleMs(uint32_t now) const { return now - lastInput_; }

 private:
  void show(Screen s);
  void message(Screen s, Screen next, Sound sound, uint32_t now);
  void lock();
  void send(Request::Kind kind, bool move = false);
  void cardAnswer(const Reply& r, uint32_t now);

  View view_;
  Screen next_ = Screen::Pin;  // where a message, or a lost connection, returns to
  std::string pin_, typed_, hash_;
  bool online_ = false, waiting_ = false;
  Request request_;
  Request::Kind sent_ = Request::None;
  Sound sound_ = Sound::None;
  uint32_t lastInput_ = 0, messageAt_ = 0, lockedAt_ = 0, lockedForMs_ = 0;
};

}  // namespace enroller
