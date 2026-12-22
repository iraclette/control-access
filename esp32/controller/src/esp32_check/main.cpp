// Compile-only check (`pio run -e core-esp32`): builds lib/access_core with the ESP32
// toolchain so CI catches anything that works on a PC but not on the chip. Stub
// hardware, never flashed. The real v2 firmware replaces this once the bench boards
// arrive.
#include <Arduino.h>

#include "controller.h"

namespace {

struct EspClock : ac::Clock {
  uint32_t millis() override { return ::millis(); }
  int64_t unixTime() override { return time(nullptr) > 1700000000 ? time(nullptr) : 0; }
};
struct NoFs : ac::FileSystem {
  bool read(const std::string&, std::string&) override { return false; }
  bool write(const std::string&, const std::string&) override { return false; }
  bool rename(const std::string&, const std::string&) override { return false; }
  bool remove(const std::string&) override { return false; }
};
struct NoHttp : ac::Http {
  ac::HttpResponse get(const std::string&, const ac::Headers&) override { return {}; }
};
struct NoRelay : ac::Relay {
  void set(bool) override {}
};
struct SerialLog : ac::Log {
  void line(const std::string& m) override { Serial.println(m.c_str()); }
};

EspClock clock_;
NoFs fs_;
NoHttp http_;
NoRelay relay_;
SerialLog log_;
ac::Controller* controller = nullptr;

}  // namespace

void setup() {
  Serial.begin(115200);
  controller = new ac::Controller(ac::ControllerConfig(), clock_, fs_, http_, relay_, nullptr, log_);
  controller->begin();
}

void loop() { controller->tick(); }
