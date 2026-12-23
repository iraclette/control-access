#include "controller.h"

#include <cstring>

#include "atomic_file.h"

namespace ac {

namespace {

const uint32_t MIN_UNLOCK_MS = 100;
const uint32_t MAX_UNLOCK_MS = 120UL * 1000;

std::string counts(const CredentialSet& c) {
  return "version=" + std::to_string(c.version) + " pins=" + std::to_string(c.pins.size()) +
         " tags=" + std::to_string(c.tags.size());
}

uint32_t doubled(uint32_t value, uint32_t min, uint32_t max) {
  if (value < min) return min;
  return value >= max / 2 ? max : value * 2;
}

}  // namespace

Controller::Controller(const ControllerConfig& config, Clock& clock, FileSystem& fs, Http& http, Relay& relay,
                       Updater* updater, Log& log)
    : config_(config),
      clock_(clock),
      fs_(fs),
      http_(http),
      updater_(updater),
      log_(log),
      cache_(fs, config.credentialsPath),
      events_(config.eventCapacity),
      keypad_(config.keypad),
      unlock_(relay) {}

void Controller::begin() {
  unlock_.begin();
  uint32_t now = clock_.millis();
  lastNetMs_ = now;
  netWaitMs_ = 0;  // first sync as soon as the network (and clock) allow
  lastEventSaveMs_ = now;

  std::string saved;
  if (loadFile(fs_, config_.eventsPath, saved) == LoadResult::Loaded && !events_.decode(saved)) {
    log_.line("event log unreadable, starting a new one");
  }

  loadBootState();
  log_.line("boot fw=" + config_.firmwareVersion + " attempts=" + std::to_string(bootAttempts_));
  record(EventKind::Boot, Credential::None, nullptr, (int32_t)bootAttempts_);
  if (bootAttempts_ > config_.bootLoopThreshold && !lastGoodVersion_.empty() &&
      lastGoodVersion_ != config_.firmwareVersion) {
    // Rebooted repeatedly without one good sync since an update: make it visible so
    // someone re-activates the last good release (same recovery as v1).
    log_.line("boot loop suspected: fw=" + config_.firmwareVersion + " last good=" + lastGoodVersion_);
    record(EventKind::BootLoop, Credential::None, nullptr, (int32_t)bootAttempts_);
  }

  // Keys first, before any network: this is what keeps doors working offline.
  switch (cache_.load(credentials_)) {
    case LoadResult::Loaded:
      log_.line("cache loaded " + counts(credentials_));
      record(EventKind::CacheLoaded, Credential::None, nullptr, (int32_t)credentials_.version);
      break;
    case LoadResult::Missing:
      log_.line("cache missing");
      record(EventKind::CacheMissing);
      break;
    case LoadResult::Corrupt:
      // Fail closed: no keys until the next successful sync.
      credentials_ = CredentialSet();
      log_.line("cache corrupt, no keys until the next sync");
      record(EventKind::CacheCorrupt);
      break;
  }
  saveEvents();
}

void Controller::tick() {
  uint32_t now = clock_.millis();
  unlock_.tick(now);
  keypad_.tick(now);

  if (networkUp_ && clock_.unixTime() <= 0 && (!timeRequested_ || elapsed(now, lastTimeRequestMs_, timeWaitMs_))) {
    clock_.startTimeSync();
    log_.line("time sync requested");
    timeWaitMs_ = timeRequested_ ? doubled(timeWaitMs_, config_.timeRetryMinMs, config_.timeRetryMaxMs)
                                 : config_.timeRetryMinMs;
    timeRequested_ = true;
    lastTimeRequestMs_ = now;
  }

  networkTick(now);

  if (eventsDirty_ && elapsed(now, lastEventSaveMs_, config_.eventSaveMs)) saveEvents();
}

void Controller::networkTick(uint32_t now) {
  if (!networkUp_ || !elapsed(now, lastNetMs_, netWaitMs_)) return;
  if (config_.requireTimeForNetwork && clock_.unixTime() <= 0) return;
  // HTTP calls block for up to the timeout: never while the door is open or someone
  // is typing, so the relay closes on time and keys aren't dropped.
  if (unlock_.isOpen() || keypad_.typing()) return;

  bool ok;
  if (!syncedThisBoot_ || elapsed(now, lastFullSyncMs_, config_.fullSyncMs)) {
    ok = syncNow();
  } else {
    ok = checkVersion();
  }
  lastNetMs_ = clock_.millis();
  if (ok) {
    retryMs_ = 0;
    netWaitMs_ = config_.versionCheckMs;
  } else {
    retryMs_ = doubled(retryMs_, config_.retryMinMs, config_.retryMaxMs);
    netWaitMs_ = retryMs_;
  }
}

bool Controller::syncNow() {
  HttpResponse res = http_.get(url("/device/" + config_.deviceId + "/sync"), headers());
  if (res.status != 200) {
    log_.line("sync failed http=" + std::to_string(res.status));
    record(EventKind::SyncFailed, Credential::None, nullptr, res.status);
    return false;
  }
  SyncResult result;
  std::string error;
  if (!parseSync(res.body, result, error)) {
    log_.line("sync rejected: " + error);
    record(EventKind::SyncFailed, Credential::None, nullptr, -1);
    return false;
  }

  bool changed = !result.credentials.sameKeys(credentials_) || result.credentials.version != credentials_.version;
  credentials_ = std::move(result.credentials);
  // Only write when something changed: fewer flash writes, fewer chances for a
  // power cut to land mid-write.
  if (changed && !cache_.save(credentials_)) log_.line("cache save failed");
  syncedThisBoot_ = true;
  lastFullSyncMs_ = clock_.millis();
  log_.line("sync ok " + counts(credentials_));
  record(EventKind::SyncOk, Credential::None, nullptr, (int32_t)credentials_.version);
  markGoodBoot();

  if (result.hasOta) maybeUpdate(result.ota);
  return true;
}

bool Controller::checkVersion() {
  HttpResponse res = http_.get(url("/device/" + config_.deviceId + "/version"), headers());
  int64_t version = 0;
  if (res.status != 200 || !parseVersion(res.body, version)) {
    log_.line("version check failed http=" + std::to_string(res.status));
    return false;
  }
  if (version == credentials_.version) return true;
  log_.line("version changed " + std::to_string(credentials_.version) + " -> " + std::to_string(version));
  return syncNow();
}

void Controller::maybeUpdate(const OtaOffer& offer) {
  if (!updater_ || offer.version.empty() || offer.version == config_.firmwareVersion) return;
  Hash sha;
  if (offer.url.empty() || !parseHex(offer.sha256, sha)) {
    log_.line("ota refused: missing url or sha256");
    return;
  }
  uint32_t now = clock_.millis();
  if (offer.version == failedOtaVersion_ && !elapsed(now, failedOtaMs_, config_.otaRetryMs)) return;

  log_.line("ota offered " + offer.version);
  record(EventKind::OtaStarted);
  saveEvents();  // the device restarts if the update succeeds
  std::string target = offer.url[0] == '/' ? config_.baseUrl + offer.url : offer.url;
  if (updater_->install(target, offer.sha256, headers())) return;

  log_.line("ota failed " + offer.version);
  record(EventKind::OtaFailed);
  failedOtaVersion_ = offer.version;
  failedOtaMs_ = clock_.millis();
}

void Controller::onWiegand(uint8_t bits, uint32_t code) {
  if (bits == 4 || bits == 8) {
    handleKey(code);
  } else if (bits == 26 || bits == 32) {
    Hash key = hashTag(config_.tagSalt, code);
    decide(Credential::Tag, key, credentials_.hasTag(key));
  } else {
    log_.line("ignored wiegand frame bits=" + std::to_string(bits));
  }
}

void Controller::handleKey(uint32_t code) {
  uint32_t now = clock_.millis();
  std::string entry;
  switch (keypad_.key(code, now, entry)) {
    case KeyResult::None:
      return;
    case KeyResult::TooShort:
      log_.line("code too short");
      return;
    case KeyResult::LockedOut:
      log_.line("keypad locked " + std::to_string((keypad_.lockoutRemaining(now) + 999) / 1000) + "s");
      return;
    case KeyResult::Submitted:
      break;
  }
  Hash key = hashPin(config_.pinSalt, entry);
  bool known = !entry.empty() && credentials_.hasPin(key);
  decide(Credential::Pin, key, known);
  keypad_.result(known, now);
  if (keypad_.lockedOut(now)) {
    uint32_t seconds = (keypad_.lockoutRemaining(now) + 999) / 1000;
    log_.line("keypad locked " + std::to_string(seconds) + "s");
    record(EventKind::LockedOut, Credential::None, nullptr, (int32_t)seconds);
  }
}

void Controller::decide(Credential credential, const Hash& key, bool known) {
  const char* what = credential == Credential::Pin ? "pin" : "tag";
  if (!known) {
    log_.line(std::string("denied ") + what);
    record(EventKind::Denied, credential);
    return;
  }
  uint32_t ms = credentials_.unlockMs ? credentials_.unlockMs : config_.defaultUnlockMs;
  if (ms < MIN_UNLOCK_MS) ms = MIN_UNLOCK_MS;
  if (ms > MAX_UNLOCK_MS) ms = MAX_UNLOCK_MS;
  log_.line(std::string("granted ") + what + " unlock=" + std::to_string(ms) + "ms");
  record(EventKind::Granted, credential, &key);
  unlock_.open(clock_.millis(), ms);
}

void Controller::record(EventKind kind, Credential credential, const Hash* key, int32_t detail) {
  Event e;
  e.unixTime = clock_.unixTime() > 0 ? clock_.unixTime() : 0;
  e.uptimeMs = clock_.millis();
  e.kind = kind;
  e.credential = credential;
  if (key) memcpy(e.keyPrefix, key->data(), sizeof(e.keyPrefix));
  e.detail = detail;
  events_.add(e);
  eventsDirty_ = true;
}

void Controller::saveEvents() {
  if (!saveFile(fs_, config_.eventsPath, events_.encode())) log_.line("event log save failed");
  eventsDirty_ = false;
  lastEventSaveMs_ = clock_.millis();
}

void Controller::loadBootState() {
  std::string payload;
  uint32_t attempts = 0;
  if (loadFile(fs_, config_.bootPath, payload) == LoadResult::Loaded && payload.size() >= 4) {
    Reader r(payload);
    r.u32(attempts);
    lastGoodVersion_ = payload.substr(4);
  }
  bootAttempts_ = attempts + 1;
  std::string out;
  putU32(out, bootAttempts_);
  out += lastGoodVersion_;
  saveFile(fs_, config_.bootPath, out);
}

void Controller::markGoodBoot() {
  if (bootAttempts_ == 0 && lastGoodVersion_ == config_.firmwareVersion) return;
  bootAttempts_ = 0;
  lastGoodVersion_ = config_.firmwareVersion;
  std::string out;
  putU32(out, 0);
  out += lastGoodVersion_;
  saveFile(fs_, config_.bootPath, out);
}

std::string Controller::url(const std::string& path) const { return config_.baseUrl + path; }

Headers Controller::headers() const {
  return {{"X-Device-Secret", config_.deviceSecret}, {"X-Firmware-Version", config_.firmwareVersion}};
}

}  // namespace ac
