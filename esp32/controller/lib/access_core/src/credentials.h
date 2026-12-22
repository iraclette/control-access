#pragma once

// The keys a controller accepts, as received from /device/{id}/sync, and their
// on-flash cache (so a reboot while the internet is down doesn't lock everyone out).

#include <cstdint>
#include <string>
#include <vector>

#include "atomic_file.h"
#include "hal.h"
#include "sha256.h"

namespace ac {

struct CredentialSet {
  int64_t version = -1;   // backend sync counter; -1 = never synced
  uint32_t unlockMs = 0;  // 0 = not sent by the backend
  std::vector<Hash> pins;  // only enabled keys are kept, sorted
  std::vector<Hash> tags;

  void normalize();  // sort and remove duplicates
  bool hasPin(const Hash& h) const;
  bool hasTag(const Hash& h) const;
  bool sameKeys(const CredentialSet& other) const;
};

std::string encodeCredentials(const CredentialSet& set);
bool decodeCredentials(const std::string& data, CredentialSet& out);

struct OtaOffer {
  std::string version;
  std::string url;
  std::string sha256;
};

struct SyncResult {
  CredentialSet credentials;
  bool hasOta = false;
  OtaOffer ota;
};

// Parses a /sync response. All or nothing: anything malformed rejects the whole
// response (the caller keeps its current keys) instead of applying half a list.
bool parseSync(const std::string& body, SyncResult& out, std::string& error);
// Parses a /version response ({"version": n}).
bool parseVersion(const std::string& body, int64_t& version);

// Same hashing as the backend (sha256(PIN_SALT + pin)) and the enroller
// (sha256(TAG_SALT + decimal Wiegand code)).
Hash hashPin(const std::string& salt, const std::string& pin);
Hash hashTag(const std::string& salt, uint32_t wiegandCode);

class CredentialCache {
 public:
  CredentialCache(FileSystem& fs, std::string path) : fs_(fs), path_(std::move(path)) {}
  bool save(const CredentialSet& set);
  LoadResult load(CredentialSet& out);

 private:
  FileSystem& fs_;
  std::string path_;
};

}  // namespace ac
