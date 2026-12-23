#include "event_log.h"

#include <cstring>

#include "atomic_file.h"

namespace ac {

namespace {

const char FORMAT[4] = {'E', 'V', 'T', '1'};
const size_t ENCODED_SIZE = 4 + 8 + 4 + 1 + 1 + 4 + 4;

}  // namespace

const char* eventName(EventKind kind) {
  switch (kind) {
    case EventKind::Boot: return "boot";
    case EventKind::Granted: return "granted";
    case EventKind::Denied: return "denied";
    case EventKind::LockedOut: return "locked_out";
    case EventKind::SyncOk: return "sync_ok";
    case EventKind::SyncFailed: return "sync_failed";
    case EventKind::CacheLoaded: return "cache_loaded";
    case EventKind::CacheMissing: return "cache_missing";
    case EventKind::CacheCorrupt: return "cache_corrupt";
    case EventKind::OtaStarted: return "ota_started";
    case EventKind::OtaFailed: return "ota_failed";
    case EventKind::BootLoop: return "boot_loop";
  }
  return "unknown";
}

const Event& EventLog::add(Event e) {
  e.seq = nextSeq_++;
  if (capacity_ > 0 && events_.size() >= capacity_) {
    events_.erase(events_.begin());
    dropped_++;
  }
  events_.push_back(e);
  return events_.back();
}

std::vector<Event> EventLog::oldest(size_t max) const {
  size_t n = max < events_.size() ? max : events_.size();
  return std::vector<Event>(events_.begin(), events_.begin() + n);
}

void EventLog::acknowledge(uint32_t seq) {
  size_t n = 0;
  while (n < events_.size() && (int32_t)(events_[n].seq - seq) <= 0) n++;
  events_.erase(events_.begin(), events_.begin() + n);
}

std::string EventLog::encode() const {
  std::string out(FORMAT, 4);
  putU32(out, nextSeq_);
  putU32(out, dropped_);
  putU32(out, (uint32_t)events_.size());
  for (const Event& e : events_) {
    putU32(out, e.seq);
    putU64(out, (uint64_t)e.unixTime);
    putU32(out, e.uptimeMs);
    out += (char)e.kind;
    out += (char)e.credential;
    out.append((const char*)e.keyPrefix, 4);
    putU32(out, (uint32_t)e.detail);
  }
  return out;
}

bool EventLog::decode(const std::string& data) {
  Reader r(data);
  char format[4];
  uint32_t nextSeq = 0, dropped = 0, count = 0;
  if (!r.bytes(format, 4) || memcmp(format, FORMAT, 4) != 0) return false;
  if (!r.u32(nextSeq) || !r.u32(dropped) || !r.u32(count)) return false;
  if (r.remaining() != (size_t)count * ENCODED_SIZE) return false;
  std::vector<Event> events(count);
  for (Event& e : events) {
    uint64_t unixTime = 0;
    uint32_t detail = 0;
    uint8_t kind = 0, credential = 0;
    r.u32(e.seq);
    r.u64(unixTime);
    r.u32(e.uptimeMs);
    r.bytes(&kind, 1);
    r.bytes(&credential, 1);
    r.bytes(e.keyPrefix, 4);
    r.u32(detail);
    e.unixTime = (int64_t)unixTime;
    e.kind = (EventKind)kind;
    e.credential = (Credential)credential;
    e.detail = (int32_t)detail;
  }
  // Keep the newest entries if the capacity shrank in a firmware update.
  if (capacity_ > 0 && events.size() > capacity_) {
    dropped += (uint32_t)(events.size() - capacity_);
    events.erase(events.begin(), events.end() - capacity_);
  }
  events_.swap(events);
  nextSeq_ = nextSeq;
  dropped_ = dropped;
  return true;
}

}  // namespace ac
