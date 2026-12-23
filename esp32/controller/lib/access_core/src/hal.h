#pragma once

// Everything the controller logic needs from the outside world. The ESP32 build
// (src/v2_main.cpp) implements these with millis()/LittleFS/HTTPClient/GPIO, the PC
// build (src/host/) with the system clock, a folder, libcurl and stdout, and the unit
// tests with fakes that can jump in time or cut the power halfway through a write.

#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace ac {

class Clock {
 public:
  virtual ~Clock() = default;
  // Milliseconds since boot. Wraps every ~49.7 days: always compare with
  // `(uint32_t)(now - start) >= duration`, never `now >= start + duration`.
  virtual uint32_t millis() = 0;
  // Seconds since 1970, or 0 while the time isn't known (no NTP answer yet).
  virtual int64_t unixTime() = 0;
  // Ask for an NTP sync. Called again (with backoff) until unixTime() is valid.
  virtual void startTimeSync() {}
};

class FileSystem {
 public:
  virtual ~FileSystem() = default;
  virtual bool read(const std::string& path, std::string& out) = 0;
  // A power cut can leave a partly written file: callers never write in place
  // (see atomic_file.h).
  virtual bool write(const std::string& path, const std::string& data) = 0;
  // Replaces `to` if it exists.
  virtual bool rename(const std::string& from, const std::string& to) = 0;
  virtual bool remove(const std::string& path) = 0;
};

using Headers = std::vector<std::pair<std::string, std::string>>;

struct HttpResponse {
  int status = 0;  // 0 = no answer (network down, timeout, TLS failure)
  std::string body;
};

class Http {
 public:
  virtual ~Http() = default;
  virtual HttpResponse get(const std::string& url, const Headers& headers) = 0;
};

// Energized = unlocked. Polarity (active-low boards) is the implementation's business.
class Relay {
 public:
  virtual ~Relay() = default;
  virtual void set(bool energized) = 0;
};

// Downloads a firmware image, checks its sha256 while streaming, and installs it.
// Returns false if anything failed (nothing was installed); on success the device
// build restarts and never returns.
class Updater {
 public:
  virtual ~Updater() = default;
  virtual bool install(const std::string& url, const std::string& sha256Hex, const Headers& headers) = 0;
};

class Log {
 public:
  virtual ~Log() = default;
  virtual void line(const std::string& message) = 0;
};

inline bool elapsed(uint32_t now, uint32_t since, uint32_t duration) {
  return (uint32_t)(now - since) >= duration;
}

}  // namespace ac
