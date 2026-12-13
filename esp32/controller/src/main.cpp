#include <Arduino.h>
#include <WiFi.h>
#include <HTTPClient.h>
#include <ArduinoJson.h>
#include <Wiegand.h>
#include "mbedtls/sha256.h"
#include <Update.h>
#include <WiFiClientSecure.h>
#include <Preferences.h>
#include <time.h>
#include <esp_system.h>
#include "certs.h"
#include "secrets.h"
// Stop storing keys while the sync's own TLS session is still open and the heap gets
// below these, so whatever list we end up holding still leaves room for the next TLS
// handshake (sync and OTA download). With a 40 KB floor, a fresh boot stored 3500 keys
// and every later handshake failed allocation -- no sync, no OTA, ever (C3 bench).
#define KEYS_MIN_FREE_HEAP (60 * 1024)
#define KEYS_MIN_MAX_BLOCK (32 * 1024)
#define KEYS_HEAP_OK() (ESP.getFreeHeap() > KEYS_MIN_FREE_HEAP && ESP.getMaxAllocHeap() > KEYS_MIN_MAX_BLOCK)
#include "sync_parser.h"

// ================= CONFIG =================
#define D0_PIN 26
#define D1_PIN 27
#define RELAY_PIN 25
#define LED 2

#include "common.h"

#define RELAY_ACTIVE_HIGH false

const char* WIFI_SSID     = SECRET_WIFI_SSID;
const char* WIFI_PASSWORD = SECRET_WIFI_PASSWORD;

const char* BASE_URL      = "https://control-access.onrender.com";

// Shared across devices for now (per-device secrets already exist in the
// devices table for /sync; this one gates /device_logs). Must match backend/.env.
const char* DEVICE_SECRET = SECRET_DEVICE_SECRET;

const char* PIN_SALT      = SECRET_PIN_SALT;

const char* TAG_SALT      = SECRET_TAG_SALT;

// version firmware actuelle -- set via -DFW_VERSION in platformio.ini per env,
// so bumping it is a build-config change instead of an easy-to-forget source edit.
#ifndef FW_VERSION
#define FW_VERSION "1.0.0"
#endif
static const char* CURRENT_FW_VERSION = FW_VERSION;

// timing
static const uint32_t PIN_TIMEOUT_MS = 8000;
// Full sync (fetches every pin/tag -- the expensive part) runs on this long interval.
// Actual responsiveness comes from VERSION_CHECK_EVERY_MS below: a full sync also
// runs immediately whenever that cheap check notices the backend's version counter
// changed (any admin edit, or an explicit "force refresh" click, bumps it).
static const uint32_t SYNC_EVERY_MS          = 5UL * 60 * 60 * 1000;  // 5 hours
static const uint32_t VERSION_CHECK_EVERY_MS = 2UL * 60 * 60 * 1000;       // 2 hours

// boot-loop detection: if we reboot this many times without a syncOnce() ever
// completing on the currently running firmware, assume the last OTA was bad.
static const uint32_t BOOT_FAIL_THRESHOLD = 3;

// WiFiClientSecure waits 120 s for a TLS handshake by default, and everything runs in
// loop(): a server/4G link stalling mid-handshake froze the keypad and reader for two
// minutes on the bench. Cap it (seconds).
static const unsigned long TLS_HANDSHAKE_TIMEOUT_S = 15;

// A failed sync or OTA used to wait for the next scheduled sync (5 h). Retry sooner,
// backing off 1, 2, 4 ... 60 min, until a sync completes with nothing left to install.
// After RETRY_MAX_COUNT tries (~3 h) fall back to the normal schedule, so an OTA that
// can never succeed doesn't pull ~1 MB over 4G every hour forever.
static const uint32_t RETRY_MIN_MS = 60UL * 1000;
static const uint32_t RETRY_MAX_MS = 60UL * 60 * 1000;
static const uint8_t RETRY_MAX_COUNT = 8;
uint8_t retryCount = 0;
bool retryPending = false;
uint32_t retryDelayMs = 0;
uint32_t retryStartMs = 0;
bool otaFailedThisSync = false;
Preferences prefs;

// Only *enabled* hashes are kept (a disabled one behaves exactly like an unknown one),
// stored as raw 32-byte digests in a sorted vector: ~32 bytes per key instead of the
// ~150+ a std::map<String,bool> node costs, so the list can grow a lot before the
// heap runs out.
KeyList allowedPins;
KeyList allowedTags;

WIEGAND wg;
String pinBuffer = "";
String tagBuffer = "";
uint32_t lastKeyMs = 0;

uint32_t unlockMs = 800;
uint32_t lastSyncMs = 0;
uint32_t lastVersionCheckMs = 0;
long lastKnownVersion = -1;  // -1 = unknown yet, forces a sync on the first real check

String deviceId;

// Last reason the station dropped/failed to join (wifi_err_reason_t, 0 = none yet).
volatile uint8_t lastWifiReason = 0;

// ---------- Relay ----------
void relayOn()  { digitalWrite(RELAY_PIN, RELAY_ACTIVE_HIGH ? HIGH : LOW); }
void relayOff() { digitalWrite(RELAY_PIN, RELAY_ACTIVE_HIGH ? LOW  : HIGH); }

void unlockDoor() {
  Serial.println("UNLOCK");
  relayOn();
  delay(unlockMs);
  relayOff();
  Serial.println("RELAY off");
}

// ---------- Remote logging ----------
// Lands in the Render logs as "[ESP LOG] <deviceId> fw=<ver> <msg>". Opens its own
// TLS connection, so never call it while another HTTPS client is still alive --
// two TLS contexts at once can run the heap out.
void logRemote(const String &msg) {
  Serial.print("[remote] ");
  Serial.println(msg);
  if (WiFi.status() != WL_CONNECTED) return;

  WiFiClientSecure client;
  client.setCACert(ROOT_CA);
  client.setHandshakeTimeout(TLS_HANDSHAKE_TIMEOUT_S);

  HTTPClient http;
  String url = String(BASE_URL) + "/device_logs";
  http.setReuse(false);
  if (!http.begin(client, url)) return;
  http.setTimeout(5000);

  http.addHeader("X-Device-Secret", DEVICE_SECRET);
  http.addHeader("Content-Type", "application/json");

  JsonDocument doc;
  doc["msg"] = deviceId + " fw=" + CURRENT_FW_VERSION + " " + msg;
  String body;
  serializeJson(doc, body);

  http.POST(body);
  http.end();
}

static const char* resetReasonStr(esp_reset_reason_t r) {
  switch (r) {
    case ESP_RST_POWERON:  return "power-on";
    case ESP_RST_SW:       return "software";
    case ESP_RST_PANIC:    return "crash";
    case ESP_RST_INT_WDT:  return "int-watchdog";
    case ESP_RST_TASK_WDT: return "task-watchdog";
    case ESP_RST_WDT:      return "watchdog";
    case ESP_RST_BROWNOUT: return "brownout";
    case ESP_RST_EXT:      return "reset-pin";
    case ESP_RST_DEEPSLEEP:return "deepsleep";
    default: {
      static char buf[16];
      snprintf(buf, sizeof(buf), "code-%d", (int)r);
      return buf;
    }
  }
}

static const char* wifiStatusStr(wl_status_t s) {
  switch (s) {
    case WL_CONNECTED:      return "connected";
    case WL_NO_SSID_AVAIL:  return "SSID not found";
    case WL_CONNECT_FAILED: return "connect failed (wrong password?)";
    case WL_CONNECTION_LOST:return "connection lost";
    case WL_DISCONNECTED:   return "disconnected";
    case WL_IDLE_STATUS:    return "idle";
    default:                return "other";
  }
}

// ---------- OTA download ----------
bool otaDownloadAndUpdate(String binUrl, const char* expectedSha256 /* can be null */) {
  // fail closed: never flash a binary we can't verify
  if (!expectedSha256 || strlen(expectedSha256) != 64) {
    Serial.println("OTA refused: missing/invalid sha256");
    setLedMode(LED_OTA_FAIL);
    logRemote("OTA REFUSED: missing/invalid sha256");
    return false;
  }

  // The backend builds this URL from its own request.base_url, which behind Render's
  // proxy can come out as http://... (port 80 or a redirect, both fatal to a TLS
  // client). Only trust the path and always fetch it from our own HTTPS base.
  if (!binUrl.startsWith("/")) {
    int scheme = binUrl.indexOf("://");
    int pathStart = scheme >= 0 ? binUrl.indexOf('/', scheme + 3) : -1;
    if (pathStart < 0) {
      Serial.println("OTA refused: bad url");
      setLedMode(LED_OTA_FAIL);
      logRemote("OTA REFUSED: bad url " + binUrl);
      return false;
    }
    binUrl = binUrl.substring(pathStart);
  }
  binUrl = String(BASE_URL) + binUrl;

  Serial.print("OTA downloading: ");
  Serial.println(binUrl);
  setLedMode(LED_OTA_DOWNLOADING);

  WiFiClientSecure client;
  client.setCACert(ROOT_CA);
  client.setHandshakeTimeout(TLS_HANDSHAKE_TIMEOUT_S);

  HTTPClient http;
  http.setReuse(false);
  if (!http.begin(client, binUrl)) {
    Serial.println("OTA http.begin failed");
    logRemote("OTA FAILED: http.begin");
    return false;
  }

  http.addHeader("X-Device-Secret", DEVICE_SECRET);

  int code = http.GET();
  if (code != 200) {
    Serial.print("OTA HTTP ");
    Serial.println(code);
    http.end();
    logRemote("OTA FAILED: HTTP " + String(code) + " " + HTTPClient::errorToString(code) +
              " freeHeap=" + String(ESP.getFreeHeap()) + " maxBlock=" + String(ESP.getMaxAllocHeap()));
    return false;
  }

  int len = http.getSize();
  if (len <= 0) {
    Serial.println("OTA invalid content length");
    http.end();
    logRemote("OTA FAILED: invalid content length " + String(len));
    return false;
  }

  WiFiClient* stream = http.getStreamPtr();

  if (!Update.begin(len)) {
    Serial.println("OTA Update.begin failed");
    http.end();
    logRemote("OTA FAILED: Update.begin(" + String(len) + "): " + Update.errorString());
    return false;
  }

  // Stream manually (instead of Update.writeStream) so we can hash each chunk
  // as it's written and verify integrity BEFORE Update.end() finalizes the flash.
  mbedtls_sha256_context shaCtx;
  mbedtls_sha256_init(&shaCtx);
  mbedtls_sha256_starts_ret(&shaCtx, 0);

  uint8_t buf[1024];
  size_t written = 0;
  uint32_t lastDataMs = millis();
  bool streamError = false;

  while (written < (size_t)len) {
    size_t avail = stream->available();
    if (avail == 0) {
      if (!client.connected() || millis() - lastDataMs > 15000) {
        Serial.println("OTA stream timeout/disconnected");
        streamError = true;
        break;
      }
      delay(10);
      continue;
    }

    size_t toRead = avail > sizeof(buf) ? sizeof(buf) : avail;
    int n = stream->read(buf, toRead);
    if (n <= 0) continue;
    lastDataMs = millis();

    mbedtls_sha256_update_ret(&shaCtx, buf, n);
    if (Update.write(buf, n) != (size_t)n) {
      Serial.println("OTA flash write failed");
      streamError = true;
      break;
    }
    written += n;
  }

  http.end();

  if (streamError || written != (size_t)len) {
    Serial.println("OTA download incomplete");
    Update.abort();
    mbedtls_sha256_free(&shaCtx);
    setLedMode(LED_OTA_FAIL);
    logRemote("OTA FAILED: download incomplete " + String((unsigned)written) + "/" + String(len) +
              " bytes freeHeap=" + String(ESP.getFreeHeap()));
    return false;
  }

  uint8_t hash[32];
  mbedtls_sha256_finish_ret(&shaCtx, hash);
  mbedtls_sha256_free(&shaCtx);

  const char* hex = "0123456789abcdef";
  char gotHash[65];
  for (int i = 0; i < 32; i++) {
    gotHash[i * 2]     = hex[(hash[i] >> 4) & 0xF];
    gotHash[i * 2 + 1] = hex[hash[i] & 0xF];
  }
  gotHash[64] = 0;

  if (strcasecmp(gotHash, expectedSha256) != 0) {
    Serial.print("OTA sha256 mismatch, expected=");
    Serial.print(expectedSha256);
    Serial.print(" got=");
    Serial.println(gotHash);
    Update.abort();
    setLedMode(LED_OTA_FAIL);
    logRemote("OTA REJECTED: sha256 mismatch for " + binUrl);
    return false;
  }

  if (!Update.end(true)) {
    Serial.print("OTA Update.end failed: ");
    Serial.println(Update.errorString());
    setLedMode(LED_OTA_FAIL);
    logRemote(String("OTA FAILED: Update.end: ") + Update.errorString());
    return false;
  }

  Serial.println("OTA success (sha256 verified), rebooting...");
  setLedMode(LED_OTA_SUCCESS);
  logRemote("OTA OK (" + String(len) + " bytes, sha256 verified), rebooting");
  delay(500);
  ESP.restart();
  return true;
}

// ---------- Sync + OTA embedded ----------
bool syncOnce() {
  otaFailedThisSync = false;
  if (WiFi.status() != WL_CONNECTED) return false;

  // Fallbacks: anything the response doesn't carry keeps its current value.
  SyncData data;
  data.version = lastKnownVersion;
  data.unlockMs = unlockMs;
  bool parsed = false;
  String syncErr;
  {
    // Scoped so client/http (and their TLS buffers) are fully destructed before
    // we get to the OTA download below -- otherwise this connection's SSL context
    // is still holding memory when otaDownloadAndUpdate() opens a second one,
    // which reliably fails allocation on the ESP32's fragmented heap.
    WiFiClientSecure client;
    client.setCACert(ROOT_CA);
    client.setHandshakeTimeout(TLS_HANDSHAKE_TIMEOUT_S);
  client.setHandshakeTimeout(TLS_HANDSHAKE_TIMEOUT_S);

    HTTPClient http;
    // HTTP/1.0 => no chunked transfer encoding, so the raw stream is pure JSON.
    http.useHTTP10(true);
    http.setReuse(false);
    String url = String(BASE_URL) + "/device/" + deviceId + "/sync";
    if (!http.begin(client, url)) {
      Serial.println("Sync http.begin failed");
      syncErr = "http.begin failed";
    } else {
      http.addHeader("X-Device-Secret", DEVICE_SECRET);
      http.addHeader("X-Firmware-Version", CURRENT_FW_VERSION);

      int code = http.GET();
      if (code != 200) {
        Serial.print("Sync HTTP ");
        Serial.println(code);
        syncErr = "HTTP " + String(code) + " " + HTTPClient::errorToString(code);
      } else {
        Stream &stream = http.getStream();
        stream.setTimeout(5000);
        parsed = parseSync(stream, data);
      }
      http.end();
    }
  }

  if (syncErr.length() > 0) {
    logRemote("SYNC FAILED: " + syncErr + " rssi=" + String(WiFi.RSSI()) +
              " freeHeap=" + String(ESP.getFreeHeap()) + " maxBlock=" + String(ESP.getMaxAllocHeap()));
    return false;
  }

  if (!parsed) {
    // Keep the previous lists rather than locking everyone out, but make it visible.
    Serial.print("Sync parse failed, freeHeap=");
    Serial.println(ESP.getFreeHeap());
    logRemote("SYNC PARSE FAILED: pins=" + String(data.pins.size()) + " tags=" + String(data.tags.size()) +
              " freeHeap=" + String(ESP.getFreeHeap()) + " maxBlock=" + String(ESP.getMaxAllocHeap()) + " -- keeping previous key lists");
    return false;
  }

  bool holdingNothing = allowedPins.empty() && allowedTags.empty();
  if (data.truncated && !holdingNothing) {
    // Too many keys for the heap: keep the previous (complete) lists, but carry on --
    // the OTA offer was still parsed, and a newer firmware may be the way out.
    Serial.println("Sync truncated (low heap), keeping previous key lists");
    logRemote("SYNC TRUNCATED: heap ran low after pins=" + String((int)data.pins.size()) + " tags=" +
              String((int)data.tags.size()) + " freeHeap=" + String(ESP.getFreeHeap()) + " maxBlock=" + String(ESP.getMaxAllocHeap()) +
              " -- keeping previous key lists");
  } else if (data.truncated) {
    // Fresh boot, nothing held yet: a partial list beats locking everyone out.
    // lastKnownVersion stays put and the sync reports failure, so it keeps retrying.
    Serial.println("Sync truncated (low heap), nothing held yet: using the partial list");
    logRemote("SYNC TRUNCATED: heap ran low after pins=" + String((int)data.pins.size()) + " tags=" +
              String((int)data.tags.size()) + " freeHeap=" + String(ESP.getFreeHeap()) + " maxBlock=" + String(ESP.getMaxAllocHeap()) +
              " -- nothing held yet, using the partial list");
    finalizeKeys(data.pins);
    finalizeKeys(data.tags);
    allowedPins.swap(data.pins);
    allowedTags.swap(data.tags);
    unlockMs = data.unlockMs;
  } else {
    finalizeKeys(data.pins);
    finalizeKeys(data.tags);
    allowedPins.swap(data.pins);
    allowedTags.swap(data.tags);
    unlockMs = data.unlockMs;
    // Remember the version this sync reflects, so the lightweight check-in knows
    // it's already up to date and doesn't trigger a redundant full sync.
    lastKnownVersion = data.version;
  }
  // data now holds the old (or partial) lists: free them before a possible OTA
  // download, which needs the heap for its own TLS session.
  KeyList().swap(data.pins);
  KeyList().swap(data.tags);

  Serial.print("Sync OK. allowedPins=");
  Serial.print((int)allowedPins.size());
  Serial.print(" allowedTags=");
  Serial.print((int)allowedTags.size());
  Serial.print(" freeHeap=");
  Serial.println(ESP.getFreeHeap());
  Serial.print("unlockMs=");
  Serial.println(unlockMs);
  static bool reportedFirstSync = false;
  if (!reportedFirstSync && !data.truncated) {
    reportedFirstSync = true;
    logRemote("FIRST SYNC OK: pins=" + String((int)allowedPins.size()) + " tags=" +
              String((int)allowedTags.size()) + " version=" + String(lastKnownVersion) +
              " freeHeap=" + String(ESP.getFreeHeap()) + " maxBlock=" + String(ESP.getMaxAllocHeap()));
  }
  // OTA embedded in sync
  {
    const String &targetVer = data.otaVersion;
    const String &binUrl    = data.otaUrl;
    const String &shaStr    = data.otaSha256;

    if (targetVer.length() > 0 && binUrl.length() > 0 && targetVer != CURRENT_FW_VERSION) {
      Serial.print("🧩 OTA available. target=");
      Serial.println(targetVer);
      logRemote("OTA START: " + String(CURRENT_FW_VERSION) + " -> " + targetVer +
                " freeHeap=" + String(ESP.getFreeHeap()) + " maxBlock=" + String(ESP.getMaxAllocHeap()));
      if (!otaDownloadAndUpdate(binUrl, shaStr.length() > 0 ? shaStr.c_str() : nullptr)) otaFailedThisSync = true;
    }
  }

  // This sync cycle completed fully on the currently running firmware -- mark it good,
  // so a bad OTA doesn't get mistaken for a boot loop after a later, unrelated reset.
  // Only actually write if something's changing: this runs every 30s, and writing
  // unconditionally would needlessly widen the window for a power-loss-mid-write to
  // corrupt flash. Reads are cheap/safe, so check first.
  prefs.begin("ota", false);
  uint32_t curAttempt = prefs.getUInt("bootAttempt", 0);
  String curLastGood = prefs.getString("lastGood", "");
  if (curAttempt != 0 || curLastGood != CURRENT_FW_VERSION) {
    prefs.putUInt("bootAttempt", 0);
    prefs.putString("lastGood", CURRENT_FW_VERSION);
  }
  prefs.end();

  return !data.truncated;  // truncated -> doSync() schedules a retry
}

// Every full sync goes through here: runs it, resets the schedule, and arms or clears
// the fast retry.
bool doSync() {
  bool ok = syncOnce();
  lastSyncMs = millis();
  lastVersionCheckMs = millis();
  if (ok && !otaFailedThisSync) {
    if (retryPending) Serial.println("retry cleared");
    retryPending = false;
    retryDelayMs = 0;
    retryCount = 0;
  } else if (retryCount >= RETRY_MAX_COUNT) {
    if (retryPending) logRemote(String(ok ? "OTA" : "SYNC") + " still failing after " + String(retryCount) +
                                " retries, back to the normal schedule");
    // retryCount stays maxed: no new fast-retry round until a sync fully succeeds.
    retryPending = false;
    retryDelayMs = 0;
  } else {
    retryDelayMs = retryDelayMs == 0 ? RETRY_MIN_MS : min(retryDelayMs * 2, RETRY_MAX_MS);
    retryPending = true;
    retryStartMs = millis();
    retryCount++;
    Serial.printf("%s failed, retry %u/%u in %lus\n", ok ? "OTA" : "sync", retryCount, RETRY_MAX_COUNT,
                  (unsigned long)(retryDelayMs / 1000));
  }
  return ok;
}

// ---------- Lightweight version check ----------
// Cheap check-in (no flat/tag data, just a counter) so we can poll often without
// the cost of a full sync every time. Triggers an immediate full syncOnce() the
// moment the backend's version counter differs from what we last synced --
// covers both routine admin edits and an explicit "force refresh" click.
// Returns the server's sync version, or -2 on any failure. Its own function so the TLS
// session is completely gone before the caller starts a full sync: doing the sync while
// this client was still alive (HTTPClient keeps connections for reuse) held ~40 KB, and
// with a big key list the sync's own handshake then failed allocation every time.
long fetchServerVersion() {
  WiFiClientSecure client;
  client.setCACert(ROOT_CA);
  client.setHandshakeTimeout(TLS_HANDSHAKE_TIMEOUT_S);

  HTTPClient http;
  http.setReuse(false);
  String url = String(BASE_URL) + "/device/" + deviceId + "/version";
  if (!http.begin(client, url)) {
    Serial.println("Version check http.begin failed");
    return -2;
  }
  http.addHeader("X-Device-Secret", DEVICE_SECRET);

  int code = http.GET();
  if (code != 200) {
    Serial.print("Version check HTTP ");
    Serial.println(code);
    http.end();
    client.stop();
    logRemote("VERSION CHECK FAILED: HTTP " + String(code) + " " + HTTPClient::errorToString(code));
    return -2;
  }

  String body = http.getString();
  http.end();
  client.stop();

  JsonDocument doc;
  auto err = deserializeJson(doc, body);
  if (err) {
    Serial.print("Version check JSON error: ");
    Serial.println(err.c_str());
    logRemote(String("VERSION CHECK FAILED: JSON ") + err.c_str());
    return -2;
  }
  return doc["version"] | -1L;
}

void checkVersionAndMaybeSync() {
  if (WiFi.status() != WL_CONNECTED) return;

  long serverVersion = fetchServerVersion();
  if (serverVersion == -2) return;
  if (serverVersion != lastKnownVersion) {
    Serial.print("Version changed (");
    Serial.print(lastKnownVersion);
    Serial.print(" -> ");
    Serial.print(serverVersion);
    Serial.println("), doing a full sync");
    doSync();
  }
}

// ---------- PIN handling ----------
void resetPin() { pinBuffer = ""; }

void handlePin() {
  Serial.print("PIN entered: ");
  Serial.println(pinBuffer);

  if (pinBuffer.length() < 4) {
    Serial.println("PIN too short");
    resetPin();
    return;
  }

  String hash = sha256Hex(String(PIN_SALT) + pinBuffer);
  Serial.print("Hash: ");
  Serial.println(hash);

  if (isAllowed(allowedPins, hash)) {
    Serial.println("ACCESS GRANTED");
    unlockDoor();
  } else {
    Serial.println("ACCESS DENIED");
  }

  resetPin();
}

// ---------- Tag handling ----------
void resetTag() { tagBuffer = ""; }

void handleTag(){
  String hash = sha256Hex(String(TAG_SALT) + tagBuffer);
  Serial.print("Hash: ");
  Serial.println(hash);

  if (isAllowed(allowedTags, hash)) {
    Serial.println("ACCESS GRANTED");
    unlockDoor();
  } else {
    Serial.println("ACCESS DENIED");
  }  

  resetTag();
}

// ---------- Setup ----------
void setup() {
  Serial.begin(115200);
  delay(200);

  deviceId = getDeviceId();
  Serial.print("DEVICE_ID=");
  Serial.println(deviceId);
  Serial.print("FW_VERSION=");
  Serial.println(CURRENT_FW_VERSION);
  Serial.print("RESET_REASON=");
  Serial.println(resetReasonStr(esp_reset_reason()));

  prefs.begin("ota", false);
  uint32_t bootAttempt = prefs.getUInt("bootAttempt", 0) + 1;
  prefs.putUInt("bootAttempt", bootAttempt);
  String lastGoodVersion = prefs.getString("lastGood", "");
  prefs.end();
  Serial.print("bootAttempt=");
  Serial.println(bootAttempt);

  pinMode(RELAY_PIN, OUTPUT);
  pinMode(LED, OUTPUT);
  setLedMode(LED_WIFI_CONNECTING);
  relayOff();

  wg.begin(D0_PIN, D1_PIN);

  // We always pass credentials explicitly from secrets.h -- ESP32's own NVS
  // credential caching buys us nothing and is one more thing that can get
  // corrupted by a power loss mid-write, so skip it entirely.
  WiFi.persistent(false);
  WiFi.setAutoReconnect(true);
  // Say *why* WiFi fails (wrong password, AP not found, handshake timeout, ...):
  // on site that's the first thing anyone needs to know.
  WiFi.onEvent([](WiFiEvent_t, WiFiEventInfo_t info) {
    static uint8_t prevReason = 0;
    static uint32_t prevMs = 0;
    uint8_t r = info.wifi_sta_disconnected.reason;
    lastWifiReason = r;
    if (r != prevReason || millis() - prevMs > 30000) {
      prevReason = r;
      prevMs = millis();
      Serial.printf("WiFi disconnect reason=%u (%s)\n", r, WiFi.disconnectReasonName((wifi_err_reason_t)r));
    }
  }, ARDUINO_EVENT_WIFI_STA_DISCONNECTED);
  WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
  Serial.print("WiFi");
  uint32_t t0 = millis();
  while (WiFi.status() != WL_CONNECTED && millis() - t0 < 20000) {
    delay(250);
    Serial.print(".");
  }
  Serial.println();

  if (WiFi.status() == WL_CONNECTED) {
    Serial.print("WiFi connected, IP=");
    Serial.print(WiFi.localIP());
    Serial.print(" RSSI=");
    Serial.println(WiFi.RSSI());

    syncTime();

    logRemote(String("BOOT: reset=") + resetReasonStr(esp_reset_reason()) +
              " attempt=" + String(bootAttempt) + " rssi=" + String(WiFi.RSSI()) +
              " ip=" + WiFi.localIP().toString() + " freeHeap=" + String(ESP.getFreeHeap()) + " maxBlock=" + String(ESP.getMaxAllocHeap()) +
              " clock=" + String((long)time(nullptr)));

    if (bootAttempt > BOOT_FAIL_THRESHOLD && lastGoodVersion.length() > 0 && lastGoodVersion != CURRENT_FW_VERSION) {
      // Rebooted repeatedly without ever completing a sync on this firmware -- likely a bad OTA.
      // We don't auto-reflash here (no verified source for the old binary on-device); this makes
      // the failure visible so an admin can re-activate lastGoodVersion from the firmware page,
      // which the normal OTA check below will then pick up and apply.
      setLedMode(LED_OTA_FAIL);
      logRemote("BOOT LOOP: fw=" + String(CURRENT_FW_VERSION) + " lastGood=" + lastGoodVersion +
                " attempts=" + String(bootAttempt) + " -- re-activate lastGood in admin to recover");
    }

    doSync();
    setLedMode(LED_SYNC_OK); // or LED_SYNC_OK after sync
  } else {
    Serial.print("WiFi not connected (offline mode): ");
    Serial.print(wifiStatusStr(WiFi.status()));
    Serial.print(", last reason=");
    Serial.println(lastWifiReason);
  }

}

// ---------- Loop ----------
void loop() {
  ledTask();

  static bool wasConnected = (WiFi.status() == WL_CONNECTED);
  static uint32_t wifiDownSinceMs = wasConnected ? 0 : millis();
  bool connected = (WiFi.status() == WL_CONNECTED);
  if (!connected && wasConnected) {
    wifiDownSinceMs = millis();
    Serial.println("WiFi lost");
  } else if (connected && !wasConnected) {
    uint32_t downS = (millis() - wifiDownSinceMs) / 1000;
    Serial.print("WiFi back after ");
    Serial.print(downS);
    Serial.println("s");
    // Booted (or stayed) offline long enough to miss NTP: without a real clock
    // every TLS cert check fails, so fix the clock before anything else.
    if (time(nullptr) < 8 * 3600 * 2) syncTime();
    logRemote("WIFI BACK after " + String(downS) + "s rssi=" + String(WiFi.RSSI()) +
              " last_reason=" + String(lastWifiReason) +
              " never_synced=" + String(lastKnownVersion == -1 ? "yes" : "no"));
    if (lastKnownVersion == -1) {
      if (doSync()) setLedMode(LED_SYNC_OK);
    }
  }
  wasConnected = connected;

  if (!pinBuffer.isEmpty() && millis() - lastKeyMs > PIN_TIMEOUT_MS) resetPin();

  if (WiFi.status() == WL_CONNECTED && millis() - lastSyncMs > SYNC_EVERY_MS) {
    doSync();
  } else if (WiFi.status() == WL_CONNECTED && retryPending && millis() - retryStartMs >= retryDelayMs) {
    Serial.println("retrying sync");
    doSync();
  } else if (WiFi.status() == WL_CONNECTED && millis() - lastVersionCheckMs > VERSION_CHECK_EVERY_MS) {
    checkVersionAndMaybeSync();
    lastVersionCheckMs = millis();
  }

  if (wg.available()) {
    unsigned long code = wg.getCode();
    int bits = wg.getWiegandType();

    Serial.print("Wiegand bits=");
    Serial.print(bits);
    Serial.print(" code=");
    Serial.println(code);

    if (bits == 4 || bits == 8) {
      lastKeyMs = millis();

      if (code <= 9) {
        pinBuffer += char('0' + code);
        Serial.print("PIN: ");
        Serial.println(pinBuffer);
      } else if (code == 27) { // clear (*)
        resetPin();
      } else if (code == 13) { // enter (#)
        handlePin();
      }
    } else if (bits == 26 || bits == 32) {
      tagBuffer = String(code);
      handleTag();
    }
  }
}
