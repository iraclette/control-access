#pragma once

// Fakes for the unit tests: a clock you move by hand, a filesystem in memory that can
// "lose power" in the middle of a write, scripted HTTP answers, and a relay that
// remembers every switch.

#include <deque>
#include <map>
#include <string>
#include <vector>

#include "hal.h"

struct FakeClock : ac::Clock {
  uint32_t ms = 1000;
  int64_t unix = 1760000000;
  int timeSyncRequests = 0;
  uint32_t millis() override { return ms; }
  int64_t unixTime() override { return unix; }
  void startTimeSync() override { timeSyncRequests++; }
  void advance(uint32_t delta) { ms += delta; }
};

struct PowerCut {};  // thrown by FakeFs to stop the program mid-operation

struct FakeFs : ac::FileSystem {
  std::map<std::string, std::string> files;
  // Operations (write or rename) left before the power goes out; -1 = never.
  int opsBeforeCut = -1;
  // How much of the interrupted write reaches the disk.
  size_t bytesOnCut = 0;
  bool renameOverExistingFails = false;
  int writes = 0;

  bool read(const std::string& path, std::string& out) override {
    auto it = files.find(path);
    if (it == files.end()) return false;
    out = it->second;
    return true;
  }
  bool write(const std::string& path, const std::string& data) override {
    if (opsBeforeCut == 0) {
      files[path] = data.substr(0, bytesOnCut);
      throw PowerCut();
    }
    if (opsBeforeCut > 0) opsBeforeCut--;
    writes++;
    files[path] = data;
    return true;
  }
  bool rename(const std::string& from, const std::string& to) override {
    if (opsBeforeCut == 0) throw PowerCut();
    if (opsBeforeCut > 0) opsBeforeCut--;
    auto it = files.find(from);
    if (it == files.end()) return false;
    if (renameOverExistingFails && files.count(to)) return false;
    files[to] = it->second;
    files.erase(it);
    return true;
  }
  bool remove(const std::string& path) override {
    if (opsBeforeCut == 0) throw PowerCut();
    if (opsBeforeCut > 0) opsBeforeCut--;
    return files.erase(path) > 0;
  }
};

struct FakeHttp : ac::Http {
  struct Call {
    std::string url;
    ac::Headers headers;
  };
  std::vector<Call> calls;
  // Answer per URL suffix ("/sync", "/version"); unknown URLs get status 0.
  std::map<std::string, ac::HttpResponse> answers;

  ac::HttpResponse get(const std::string& url, const ac::Headers& headers) override {
    calls.push_back({url, headers});
    for (auto& kv : answers) {
      const std::string& suffix = kv.first;
      if (url.size() >= suffix.size() && url.compare(url.size() - suffix.size(), suffix.size(), suffix) == 0) {
        return kv.second;
      }
    }
    return ac::HttpResponse();
  }
  int count(const std::string& suffix) const {
    int n = 0;
    for (auto& c : calls) {
      if (c.url.size() >= suffix.size() && c.url.compare(c.url.size() - suffix.size(), suffix.size(), suffix) == 0) n++;
    }
    return n;
  }
};

struct FakeRelay : ac::Relay {
  bool energized = false;
  std::vector<bool> history;
  void set(bool on) override {
    energized = on;
    history.push_back(on);
  }
};

struct FakeUpdater : ac::Updater {
  bool succeed = false;
  std::vector<std::string> urls;
  std::string lastSha;
  bool install(const std::string& url, const std::string& sha, const ac::Headers&) override {
    urls.push_back(url);
    lastSha = sha;
    return succeed;
  }
};

struct FakeLog : ac::Log {
  std::vector<std::string> lines;
  void line(const std::string& message) override { lines.push_back(message); }
  bool has(const std::string& text) const {
    for (auto& l : lines) {
      if (l.find(text) != std::string::npos) return true;
    }
    return false;
  }
  void clear() { lines.clear(); }
};
