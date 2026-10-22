#include "credentials.h"

#include <ArduinoJson.h>

#include <algorithm>
#include <cstring>

#include "atomic_file.h"

namespace ac {

namespace {

const char FORMAT[4] = {'C', 'R', 'D', '1'};
const uint32_t MAX_KEYS = 20000;  // sanity bound when decoding a cache file

void sortUnique(std::vector<Hash>& v) {
  std::sort(v.begin(), v.end());
  v.erase(std::unique(v.begin(), v.end()), v.end());
}

bool readKeys(JsonVariantConst list, const char* hashField, std::vector<Hash>& out, std::string& error) {
  if (!list.is<JsonArrayConst>()) {
    error = std::string("missing list for ") + hashField;
    return false;
  }
  for (JsonVariantConst item : list.as<JsonArrayConst>()) {
    JsonVariantConst hash = item[hashField];
    JsonVariantConst enabled = item["access_enabled"];
    Hash h;
    if (!hash.is<const char*>() || !parseHex(hash.as<const char*>(), h) || !enabled.is<bool>()) {
      error = std::string("malformed ") + hashField + " entry";
      return false;
    }
    if (enabled.as<bool>()) out.push_back(h);
  }
  return true;
}

}  // namespace

void CredentialSet::normalize() {
  sortUnique(pins);
  sortUnique(tags);
}

bool CredentialSet::hasPin(const Hash& h) const { return std::binary_search(pins.begin(), pins.end(), h); }
bool CredentialSet::hasTag(const Hash& h) const { return std::binary_search(tags.begin(), tags.end(), h); }

bool CredentialSet::sameKeys(const CredentialSet& other) const {
  return pins == other.pins && tags == other.tags && unlockMs == other.unlockMs;
}

std::string encodeCredentials(const CredentialSet& set) {
  std::string out(FORMAT, 4);
  putU64(out, (uint64_t)set.version);
  putU32(out, set.unlockMs);
  putU32(out, (uint32_t)set.pins.size());
  putU32(out, (uint32_t)set.tags.size());
  for (const Hash& h : set.pins) out.append((const char*)h.data(), h.size());
  for (const Hash& h : set.tags) out.append((const char*)h.data(), h.size());
  return out;
}

bool decodeCredentials(const std::string& data, CredentialSet& out) {
  Reader r(data);
  char format[4];
  uint64_t version = 0;
  uint32_t unlockMs = 0, nPins = 0, nTags = 0;
  if (!r.bytes(format, 4) || memcmp(format, FORMAT, 4) != 0) return false;
  if (!r.u64(version) || !r.u32(unlockMs) || !r.u32(nPins) || !r.u32(nTags)) return false;
  if (nPins > MAX_KEYS || nTags > MAX_KEYS || r.remaining() != (size_t)(nPins + nTags) * 32) return false;
  CredentialSet set;
  set.version = (int64_t)version;
  set.unlockMs = unlockMs;
  set.pins.resize(nPins);
  set.tags.resize(nTags);
  for (Hash& h : set.pins) r.bytes(h.data(), 32);
  for (Hash& h : set.tags) r.bytes(h.data(), 32);
  set.normalize();
  out = std::move(set);
  return true;
}

bool parseSync(const std::string& body, SyncResult& out, std::string& error) {
  JsonDocument doc;
  DeserializationError err = deserializeJson(doc, body);
  if (err) {
    error = std::string("invalid JSON: ") + err.c_str();
    return false;
  }
  if (!doc["version"].is<int64_t>()) {
    error = "missing version";
    return false;
  }
  SyncResult result;
  result.credentials.version = doc["version"].as<int64_t>();
  if (!readKeys(doc["entries"], "pin_hash", result.credentials.pins, error)) return false;
  if (!readKeys(doc["tags"], "hash", result.credentials.tags, error)) return false;
  result.credentials.normalize();

  JsonVariantConst unlock = doc["device"]["unlock_ms"];
  if (unlock.is<uint32_t>()) result.credentials.unlockMs = unlock.as<uint32_t>();

  JsonVariantConst ota = doc["ota"];
  if (ota.is<JsonObjectConst>()) {
    if (!ota["version"].is<const char*>() || !ota["url"].is<const char*>() || !ota["sha256"].is<const char*>()) {
      error = "malformed ota";
      return false;
    }
    result.hasOta = true;
    result.ota.version = ota["version"].as<const char*>();
    result.ota.url = ota["url"].as<const char*>();
    result.ota.sha256 = ota["sha256"].as<const char*>();
  } else if (!ota.isNull()) {
    error = "malformed ota";
    return false;
  }

  out = std::move(result);
  return true;
}

bool parseVersion(const std::string& body, int64_t& version) {
  JsonDocument doc;
  if (deserializeJson(doc, body) || !doc["version"].is<int64_t>()) return false;
  version = doc["version"].as<int64_t>();
  return true;
}

Hash hashPin(const std::string& salt, const std::string& pin) { return sha256(salt + pin); }

Hash hashTag(const std::string& salt, uint32_t wiegandCode) { return sha256(salt + std::to_string(wiegandCode)); }

bool CredentialCache::save(const CredentialSet& set) { return saveFile(fs_, path_, encodeCredentials(set)); }

LoadResult CredentialCache::load(CredentialSet& out) {
  std::string payload;
  LoadResult result = loadFile(fs_, path_, payload);
  if (result != LoadResult::Loaded) return result;
  return decodeCredentials(payload, out) ? LoadResult::Loaded : LoadResult::Corrupt;
}

}  // namespace ac
