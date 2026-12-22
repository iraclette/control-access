// The v2 controller as a Linux program (layer 2 of the firmware tests): the same
// lib/access_core code as the ESP32 build, with the hardware swapped for a folder
// (flash), libcurl (WiFi + HTTP), stdout (relay) and stdin (keypad and tag reader).
// Build: `pio run -e host`. Driven by backend/tests/test_firmware_host.py against a
// local backend; never point it at production.
//
// Commands, one per line, each answered with "OK" once handled:
//   pin 123456      type the digits then #        key 5 | key * | key #
//   tag 3735928559  present a tag (26-bit frame)  wiegand <bits> <code>
//   advance <s>     move the clock forward, running the loop every 0.5 s
//   net on|off      WiFi up/down                  clock on|off   NTP answered or not
//   status          one-line summary              events         dump the event log
//   quit            save and exit                 crash          exit at once, like a power cut

#include <curl/curl.h>
#include <unistd.h>

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>

#include "controller.h"
#include "sha256.h"

namespace fs = std::filesystem;

namespace {

void say(const std::string& line) {
  std::cout << line << "\n";
  std::cout.flush();
}

struct HostClock : ac::Clock {
  std::chrono::steady_clock::time_point base = std::chrono::steady_clock::now();
  uint32_t startMillis = 0;
  uint64_t offsetMs = 0;
  bool ntpAnswers = true;

  uint32_t millis() override {
    auto real = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - base).count();
    return (uint32_t)(startMillis + real + offsetMs);
  }
  int64_t unixTime() override { return ntpAnswers ? (int64_t)time(nullptr) + (int64_t)(offsetMs / 1000) : 0; }
  void startTimeSync() override { say("ntp requested"); }
};

struct DirFs : ac::FileSystem {
  fs::path root;
  explicit DirFs(fs::path dir) : root(std::move(dir)) { fs::create_directories(root); }
  fs::path at(const std::string& path) const { return root / fs::path(path).relative_path(); }

  bool read(const std::string& path, std::string& out) override {
    std::ifstream in(at(path), std::ios::binary);
    if (!in) return false;
    std::ostringstream buf;
    buf << in.rdbuf();
    out = buf.str();
    return true;
  }
  bool write(const std::string& path, const std::string& data) override {
    std::ofstream out(at(path), std::ios::binary | std::ios::trunc);
    out.write(data.data(), (std::streamsize)data.size());
    out.flush();
    return (bool)out;
  }
  bool rename(const std::string& from, const std::string& to) override {
    return std::rename(at(from).c_str(), at(to).c_str()) == 0;  // POSIX: atomic, replaces
  }
  bool remove(const std::string& path) override { return std::remove(at(path).c_str()) == 0; }
};

size_t collect(char* data, size_t size, size_t n, void* out) {
  static_cast<std::string*>(out)->append(data, size * n);
  return size * n;
}

ac::HttpResponse curlGet(const std::string& url, const ac::Headers& headers, long timeoutSeconds) {
  ac::HttpResponse res;
  CURL* curl = curl_easy_init();
  if (!curl) return res;
  curl_slist* list = nullptr;
  for (auto& h : headers) list = curl_slist_append(list, (h.first + ": " + h.second).c_str());
  curl_easy_setopt(curl, CURLOPT_URL, url.c_str());
  curl_easy_setopt(curl, CURLOPT_HTTPHEADER, list);
  curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, collect);
  curl_easy_setopt(curl, CURLOPT_WRITEDATA, &res.body);
  curl_easy_setopt(curl, CURLOPT_TIMEOUT, timeoutSeconds);
  curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, 3L);
  if (curl_easy_perform(curl) == CURLE_OK) {
    long status = 0;
    curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &status);
    res.status = (int)status;
  } else {
    res.body.clear();
  }
  curl_slist_free_all(list);
  curl_easy_cleanup(curl);
  return res;
}

struct CurlHttp : ac::Http {
  ac::HttpResponse get(const std::string& url, const ac::Headers& headers) override { return curlGet(url, headers, 10); }
};

struct PrintRelay : ac::Relay {
  void set(bool on) override { say(on ? "relay on" : "relay off"); }
};

struct PrintLog : ac::Log {
  void line(const std::string& message) override { say(message); }
};

// Downloads the image and checks its sha256 like the ESP32 build does while
// streaming, then "restarts": exits with code 3 so the test can boot the next version.
struct HostUpdater : ac::Updater {
  fs::path dir;
  bool install(const std::string& url, const std::string& sha256Hex, const ac::Headers& headers) override {
    ac::HttpResponse res = curlGet(url, headers, 60);
    if (res.status != 200 || res.body.empty()) {
      say("ota download failed http=" + std::to_string(res.status));
      return false;
    }
    ac::Hash expected;
    std::string got = ac::toHex(ac::sha256(res.body));
    if (!ac::parseHex(sha256Hex, expected) || got != ac::toHex(expected)) {
      say("ota sha256 mismatch got=" + got);
      return false;
    }
    std::ofstream(dir / "installed.bin", std::ios::binary).write(res.body.data(), (std::streamsize)res.body.size());
    say("ota installed bytes=" + std::to_string(res.body.size()) + ", restarting");
    std::exit(3);
  }
};

std::string arg(int argc, char** argv, const std::string& name, const std::string& fallback = "") {
  for (int i = 1; i + 1 < argc; i++) {
    if (name == argv[i]) return argv[i + 1];
  }
  return fallback;
}

bool flag(int argc, char** argv, const std::string& name) {
  for (int i = 1; i < argc; i++) {
    if (name == argv[i]) return true;
  }
  return false;
}

uint32_t keyCode(const std::string& k) {
  if (k == "*") return 27;
  if (k == "#") return 13;
  return (uint32_t)std::stoul(k);
}

}  // namespace

int main(int argc, char** argv) {
  ac::ControllerConfig config;
  config.baseUrl = arg(argc, argv, "--backend", "http://127.0.0.1:8000");
  config.deviceId = arg(argc, argv, "--device-id", "HOST0001");
  config.deviceSecret = arg(argc, argv, "--secret", "local-device-secret");
  config.firmwareVersion = arg(argc, argv, "--fw", "2.0.0-host");
  config.pinSalt = arg(argc, argv, "--pin-salt", "local");
  config.tagSalt = arg(argc, argv, "--tag-salt", "local-tag-salt");
  // Plain HTTP to a local backend: no certificate, so no need to wait for NTP.
  config.requireTimeForNetwork = flag(argc, argv, "--require-time");
  std::string dataDir = arg(argc, argv, "--data", "host-data");

  curl_global_init(CURL_GLOBAL_DEFAULT);
  HostClock clock;
  clock.startMillis = (uint32_t)std::stoul(arg(argc, argv, "--start-millis", "0"));
  clock.ntpAnswers = !flag(argc, argv, "--no-ntp");
  DirFs files(dataDir);
  CurlHttp http;
  PrintRelay relay;
  PrintLog log;
  HostUpdater updater;
  updater.dir = dataDir;

  ac::Controller c(config, clock, files, http, relay, &updater, log);
  c.setNetworkUp(!flag(argc, argv, "--offline"));
  c.begin();
  c.tick();
  say("OK");

  std::string line;
  while (std::getline(std::cin, line)) {
    std::istringstream in(line);
    std::string cmd;
    in >> cmd;
    try {
      if (cmd == "pin") {
        std::string digits;
        in >> digits;
        for (char d : digits) c.onWiegand(4, (uint32_t)(d - '0'));
        c.onWiegand(4, 13);
      } else if (cmd == "key") {
        std::string k;
        in >> k;
        c.onWiegand(4, keyCode(k));
      } else if (cmd == "tag") {
        unsigned long code = 0;
        in >> code;
        c.onWiegand(26, (uint32_t)code);
      } else if (cmd == "wiegand") {
        unsigned bits = 0;
        unsigned long code = 0;
        in >> bits >> code;
        c.onWiegand((uint8_t)bits, (uint32_t)code);
      } else if (cmd == "advance") {
        double seconds = 0;
        in >> seconds;
        uint64_t left = (uint64_t)(seconds * 1000);
        while (left > 0) {
          uint64_t step = left > 500 ? 500 : left;
          clock.offsetMs += step;
          left -= step;
          c.tick();
        }
      } else if (cmd == "net") {
        std::string state;
        in >> state;
        c.setNetworkUp(state == "on");
      } else if (cmd == "clock") {
        std::string state;
        in >> state;
        clock.ntpAnswers = state == "on";
      } else if (cmd == "status") {
        const ac::CredentialSet& k = c.credentials();
        say("status version=" + std::to_string(k.version) + " pins=" + std::to_string(k.pins.size()) +
            " tags=" + std::to_string(k.tags.size()) + " door=" + (c.doorOpen() ? "open" : "closed") +
            " locked=" + (c.lockedOut() ? "yes" : "no") + " events=" + std::to_string(c.events().size()));
      } else if (cmd == "events") {
        for (const ac::Event& e : c.events().oldest(10000)) {
          say("event " + std::to_string(e.seq) + " " + ac::eventName(e.kind) + " detail=" + std::to_string(e.detail));
        }
      } else if (cmd == "quit") {
        c.saveEvents();
        say("OK");
        return 0;
      } else if (cmd == "crash") {
        _exit(1);
      } else if (!cmd.empty()) {
        say("error unknown command: " + cmd);
      }
    } catch (const std::exception& e) {
      say(std::string("error ") + e.what());
    }
    c.tick();
    say("OK");
  }
  c.saveEvents();
  return 0;
}
