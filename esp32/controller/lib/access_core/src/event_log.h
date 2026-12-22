#pragma once

// Fixed-size log of what happened at the door, kept until the backend confirms it
// received it. When full, the oldest entries are overwritten (and counted), so a long
// outage can never run the device out of memory. Saved to flash periodically by the
// controller; entries since the last save are lost on a power cut.
//
// Not uploaded yet: the backend endpoint (POST /v2/device/{id}/events) is the next step.

#include <cstdint>
#include <string>
#include <vector>

#include "hal.h"

namespace ac {

enum class EventKind : uint8_t {
  Boot = 1,
  Granted = 2,
  Denied = 3,
  LockedOut = 4,    // keypad lockout started (detail = seconds)
  SyncOk = 5,       // detail = backend version
  SyncFailed = 6,   // detail = HTTP status, 0 = no answer, -1 = bad response
  CacheLoaded = 7,  // detail = cached version
  CacheMissing = 8,
  CacheCorrupt = 9,
  OtaStarted = 10,
  OtaFailed = 11,
  BootLoop = 12,    // detail = boot attempts without a good sync
};

enum class Credential : uint8_t { None = 0, Pin = 1, Tag = 2 };

struct Event {
  uint32_t seq = 0;
  int64_t unixTime = 0;  // 0 if the clock wasn't set yet; uptimeMs still orders it
  uint32_t uptimeMs = 0;
  EventKind kind = EventKind::Boot;
  Credential credential = Credential::None;
  uint8_t keyPrefix[4] = {0, 0, 0, 0};  // first bytes of the key hash, for granted keys only
  int32_t detail = 0;
};

const char* eventName(EventKind kind);

class EventLog {
 public:
  explicit EventLog(size_t capacity) : capacity_(capacity) {}

  const Event& add(Event e);
  size_t size() const { return events_.size(); }
  uint32_t dropped() const { return dropped_; }
  std::vector<Event> oldest(size_t max) const;
  // The backend stored everything up to and including `seq`.
  void acknowledge(uint32_t seq);

  std::string encode() const;
  bool decode(const std::string& data);

 private:
  size_t capacity_;
  std::vector<Event> events_;  // oldest first
  uint32_t nextSeq_ = 1;
  uint32_t dropped_ = 0;
};

}  // namespace ac
