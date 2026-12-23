#include "flow.h"

#include <ArduinoJson.h>

namespace enroller {

std::string Request::path() const {
  return kind == Unlock ? "unlock" : kind == FindFlat ? "flat" : "card";
}

std::string Request::body() const {
  JsonDocument doc;
  doc["pin"] = pin;
  if (kind != Unlock) doc["flat"] = flat;
  if (kind == AddCard) {
    doc["hash"] = hash;
    doc["move"] = move;
  }
  std::string out;
  serializeJson(doc, out);
  return out;
}

Reply Reply::parse(int status, const std::string& body, uint32_t retryAfterS) {
  Reply r;
  r.status = status;
  r.retryAfterS = retryAfterS;
  JsonDocument doc;
  if (status > 0 && !deserializeJson(doc, body)) {
    r.detail = doc["detail"] | "";
    r.result = doc["result"] | "";
    r.flat = doc["flat"] | "";
    r.cards = doc["cards"] | 0;
  }
  return r;
}

static bool isMessage(Screen s) {
  switch (s) {
    case Screen::Added: case Screen::Moved: case Screen::AlreadyHere: case Screen::WrongPin:
    case Screen::NoSuchFlat: case Screen::Blocked: case Screen::OtherBuilding: case Screen::NoConnection:
      return true;
    default:
      return false;
  }
}

void Flow::show(Screen s) {
  view_.screen = s;
  view_.typed = s == Screen::Pin ? std::string(pin_.size(), '*') : s == Screen::Flat ? typed_ : "";
}

void Flow::message(Screen s, Screen next, Sound sound, uint32_t now) {
  next_ = next;
  sound_ = sound;
  messageAt_ = now;
  show(s);
}

void Flow::lock() {
  pin_.clear();
  typed_.clear();
  hash_.clear();
  view_.flat.clear();
  view_.cardFlat.clear();
  view_.cards = 0;
  show(Screen::Pin);
}

void Flow::send(Request::Kind kind, bool move) {
  request_ = Request();
  request_.kind = kind;
  request_.pin = pin_;
  request_.flat = kind == Request::FindFlat ? typed_ : view_.flat;
  if (kind == Request::AddCard) request_.hash = hash_;
  request_.move = move;
  sent_ = kind;
  waiting_ = true;
  show(Screen::Sending);
}

bool Flow::takeRequest(Request& out) {
  if (request_.kind == Request::None) return false;
  out = request_;
  request_ = Request();
  return true;
}

Sound Flow::takeSound() {
  Sound s = sound_;
  sound_ = Sound::None;
  return s;
}

void Flow::online(bool up, uint32_t now) {
  if (up == online_) return;
  online_ = up;
  if (waiting_) return;  // the request will fail by itself and say so
  if (up) {
    if (view_.screen == Screen::Connecting) {
      lastInput_ = now;
      show(next_);
    }
  } else if (view_.screen != Screen::LockedOut) {
    // Come back to where the operator was, except from a question about a card.
    if (!isMessage(view_.screen)) next_ = view_.screen == Screen::AskMove ? Screen::Tap : view_.screen;
    show(Screen::Connecting);
  }
}

void Flow::key(char k, uint32_t now) {
  lastInput_ = now;
  if (isMessage(view_.screen) || view_.screen == Screen::NotRegistered) {
    show(view_.screen == Screen::NotRegistered ? Screen::Pin : next_);
    if (k == '*' || k == '#') return;  // only meant to skip the message; a digit also counts
  }
  std::string* text = view_.screen == Screen::Pin ? &pin_ : view_.screen == Screen::Flat ? &typed_ : nullptr;
  bool digit = k >= '0' && k <= '9';

  if (text) {
    size_t limit = view_.screen == Screen::Pin ? MAX_PIN : MAX_FLAT;
    if (digit && text->size() < limit) text->push_back(k);
    else if (k == '*' && !text->empty()) text->pop_back();
    else if (k == '*' && view_.screen == Screen::Flat) return sound_ = Sound::Key, lock();
    else if (k == '#' && !text->empty()) {
      sound_ = Sound::Key;
      return send(view_.screen == Screen::Pin ? Request::Unlock : Request::FindFlat);
    } else return;
    sound_ = Sound::Key;
    show(view_.screen);
  } else if (view_.screen == Screen::Tap && k == '*') {
    sound_ = Sound::Key;
    typed_.clear();
    show(Screen::Flat);
  } else if (view_.screen == Screen::AskMove && k == '#') {
    sound_ = Sound::Key;
    send(Request::AddCard, true);
  } else if (view_.screen == Screen::AskMove && k == '*') {
    sound_ = Sound::Key;
    show(Screen::Tap);
  }
}

void Flow::card(const std::string& hash, uint32_t now) {
  // The next card may come while the last one's result is still shown.
  if (isMessage(view_.screen) && next_ == Screen::Tap) show(next_);
  if (view_.screen != Screen::Tap) return;
  lastInput_ = now;
  hash_ = hash;
  sound_ = Sound::Card;
  send(Request::AddCard);
}

void Flow::tick(uint32_t now) {
  if (waiting_) return;
  if (view_.screen == Screen::LockedOut) {
    uint32_t gone = now - lockedAt_;
    if (gone >= lockedForMs_) {
      lastInput_ = now;
      next_ = Screen::Pin;
      show(online_ ? Screen::Pin : Screen::Connecting);
    } else {
      view_.minutes = (lockedForMs_ - gone + 59999) / 60000;
    }
    return;
  }
  if (isMessage(view_.screen) && now - messageAt_ >= MESSAGE_MS) show(online_ ? next_ : Screen::Connecting);
  if (now - lastInput_ >= AUTO_LOCK_MS && !pin_.empty()) {
    lastInput_ = now;
    lock();
    next_ = Screen::Pin;
    if (!online_) show(Screen::Connecting);
  }
}

void Flow::reply(const Reply& r, uint32_t now) {
  if (!waiting_) return;
  waiting_ = false;
  lastInput_ = now;

  if (r.status == 429) {
    lock();
    lockedAt_ = now;
    lockedForMs_ = (r.retryAfterS ? r.retryAfterS : 60) * 1000;
    view_.minutes = (lockedForMs_ + 59999) / 60000;
    sound_ = Sound::Bad;
    return show(Screen::LockedOut);
  }
  if (r.status == 403 && r.detail == "wrong PIN") {
    lock();
    return message(Screen::WrongPin, Screen::Pin, Sound::Bad, now);
  }
  if (r.status == 401 || r.status == 403) {
    lock();
    sound_ = Sound::Bad;
    return show(Screen::NotRegistered);
  }
  if (r.status == 404) {
    typed_.clear();
    return message(Screen::NoSuchFlat, Screen::Flat, Sound::Bad, now);
  }
  if (r.status != 200) {
    Screen back = sent_ == Request::Unlock ? Screen::Pin : sent_ == Request::FindFlat ? Screen::Flat : Screen::Tap;
    return message(Screen::NoConnection, back, Sound::Bad, now);
  }

  if (sent_ == Request::Unlock) {
    typed_.clear();
    sound_ = Sound::Good;
    show(Screen::Flat);
  } else if (sent_ == Request::FindFlat) {
    view_.flat = r.flat;
    view_.cards = r.cards;
    show(Screen::Tap);
  } else {
    cardAnswer(r, now);
  }
}

void Flow::cardAnswer(const Reply& r, uint32_t now) {
  view_.cards = r.cards;
  if (r.result == "added") message(Screen::Added, Screen::Tap, Sound::Good, now);
  else if (r.result == "moved") message(Screen::Moved, Screen::Tap, Sound::Good, now);
  else if (r.result == "already_here") message(Screen::AlreadyHere, Screen::Tap, Sound::Good, now);
  else if (r.result == "blocked") message(Screen::Blocked, Screen::Tap, Sound::Bad, now);
  else if (r.result == "other_building") message(Screen::OtherBuilding, Screen::Tap, Sound::Bad, now);
  else if (r.result == "other_flat") {
    view_.cardFlat = r.flat;
    sound_ = Sound::Ask;
    show(Screen::AskMove);
  } else message(Screen::NoConnection, Screen::Tap, Sound::Bad, now);
}

}  // namespace enroller
