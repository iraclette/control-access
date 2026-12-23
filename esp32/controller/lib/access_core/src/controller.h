#pragma once

// The door/elevator controller: keys from the keypad and tag reader, the relay, the
// on-flash key cache, the event log and the backend sync, wired together. Talks to
// the backend through the same endpoints and headers as v1 (/device/{id}/sync and
// /device/{id}/version), so it needs no backend change.
//
// Differences from v1, each covered by a test:
// - keys are cached on flash and loaded before the network, so a reboot during an
//   internet outage keeps doors working;
// - the cheap version check runs every minute (v1: every 2 hours), so a revoked key
//   stops working within about a minute while the device is online;
// - NTP is retried with backoff until it answers (v1 only tried once, at boot);
// - wrong keypad codes trigger a lockout;
// - the relay is driven without delay(), and no network call starts while the door
//   is open or someone is typing;
// - a firmware update whose sha256 didn't match isn't retried for an hour.

#include <cstdint>
#include <string>

#include "credentials.h"
#include "event_log.h"
#include "hal.h"
#include "keypad.h"
#include "unlock.h"

namespace ac {

struct ControllerConfig {
  std::string baseUrl;  // no trailing slash
  std::string deviceId;
  std::string deviceSecret;
  std::string firmwareVersion;
  std::string pinSalt;
  std::string tagSalt;

  uint32_t defaultUnlockMs = 5000;  // until the backend sends device.unlock_ms
  uint32_t versionCheckMs = 60UL * 1000;
  uint32_t fullSyncMs = 6UL * 60 * 60 * 1000;
  uint32_t retryMinMs = 5000;
  uint32_t retryMaxMs = 5UL * 60 * 1000;
  uint32_t timeRetryMinMs = 30UL * 1000;
  uint32_t timeRetryMaxMs = 10UL * 60 * 1000;
  bool requireTimeForNetwork = true;  // TLS certificate checks need the date
  uint32_t eventSaveMs = 60UL * 1000;
  size_t eventCapacity = 512;
  uint32_t bootLoopThreshold = 3;
  uint32_t otaRetryMs = 60UL * 60 * 1000;
  KeypadConfig keypad;

  std::string credentialsPath = "/creds.bin";
  std::string eventsPath = "/events.bin";
  std::string bootPath = "/boot.bin";
};

class Controller {
 public:
  Controller(const ControllerConfig& config, Clock& clock, FileSystem& fs, Http& http, Relay& relay,
             Updater* updater, Log& log);

  void begin();
  void tick();
  void onWiegand(uint8_t bits, uint32_t code);
  void setNetworkUp(bool up) { networkUp_ = up; }

  bool syncNow();
  void saveEvents();

  const CredentialSet& credentials() const { return credentials_; }
  const EventLog& events() const { return events_; }
  bool doorOpen() const { return unlock_.isOpen(); }
  uint32_t bootAttempts() const { return bootAttempts_; }
  bool lockedOut() { return keypad_.lockedOut(clock_.millis()); }

 private:
  void record(EventKind kind, Credential credential = Credential::None, const Hash* key = nullptr,
              int32_t detail = 0);
  void decide(Credential credential, const Hash& key, bool known);
  void handleKey(uint32_t code);
  void networkTick(uint32_t now);
  bool checkVersion();
  void maybeUpdate(const OtaOffer& offer);
  void loadBootState();
  void markGoodBoot();
  std::string url(const std::string& path) const;
  Headers headers() const;

  ControllerConfig config_;
  Clock& clock_;
  FileSystem& fs_;
  Http& http_;
  Updater* updater_;
  Log& log_;

  CredentialSet credentials_;
  CredentialCache cache_;
  EventLog events_;
  Keypad keypad_;
  Unlock unlock_;

  bool networkUp_ = false;
  bool syncedThisBoot_ = false;
  uint32_t lastNetMs_ = 0;
  uint32_t netWaitMs_ = 0;
  uint32_t retryMs_ = 0;
  uint32_t lastFullSyncMs_ = 0;

  uint32_t lastTimeRequestMs_ = 0;
  uint32_t timeWaitMs_ = 0;
  bool timeRequested_ = false;

  bool eventsDirty_ = false;
  uint32_t lastEventSaveMs_ = 0;

  uint32_t bootAttempts_ = 0;
  std::string lastGoodVersion_;

  std::string failedOtaVersion_;
  uint32_t failedOtaMs_ = 0;
};

}  // namespace ac
