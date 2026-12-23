// The desk enroller as a Linux program against a LOCAL backend, for tests/test_enroller_host.py.
//   program <base url> <device id> <device secret> <tag salt>
// Reads one command a line: "key 4", "card 1193046" (the number the reader gives) or
// "wait 3000" (ms), and prints the screen it ends on: "<screen number> <flat> <cards>".
#include <curl/curl.h>

#include <iostream>
#include <sstream>

#include "flow.h"
#include "sha256.h"

using namespace enroller;

static size_t append(char* d, size_t s, size_t n, void* out) {
  static_cast<std::string*>(out)->append(d, s * n);
  return s * n;
}

int main(int argc, char** argv) {
  if (argc != 5) return 2;
  std::string base = std::string(argv[1]) + "/device/" + argv[2] + "/enroll/", salt = argv[4];
  Flow flow;
  uint32_t now = 0;
  flow.online(true, now);
  std::string line;
  while (std::getline(std::cin, line)) {
    std::istringstream in(line);
    std::string what, arg;
    in >> what >> arg;
    if (what == "key") flow.key(arg[0], now);
    else if (what == "card") flow.card(ac::toHex(ac::sha256(salt + arg)), now);
    else if (what == "wait") now += (uint32_t)std::stoul(arg);
    Request r;
    if (flow.takeRequest(r)) {
      CURL* c = curl_easy_init();
      std::string body = r.body(), answer;
      curl_slist* h = curl_slist_append(nullptr, "Content-Type: application/json");
      h = curl_slist_append(h, (std::string("X-Device-Secret: ") + argv[3]).c_str());
      curl_easy_setopt(c, CURLOPT_URL, (base + r.path()).c_str());
      curl_easy_setopt(c, CURLOPT_HTTPHEADER, h);
      curl_easy_setopt(c, CURLOPT_POSTFIELDS, body.c_str());
      curl_easy_setopt(c, CURLOPT_WRITEFUNCTION, append);
      curl_easy_setopt(c, CURLOPT_WRITEDATA, &answer);
      curl_easy_setopt(c, CURLOPT_TIMEOUT, 10L);
      long status = -1;
      curl_off_t retry = 0;
      if (curl_easy_perform(c) == CURLE_OK) {
        curl_easy_getinfo(c, CURLINFO_RESPONSE_CODE, &status);
        curl_easy_getinfo(c, CURLINFO_RETRY_AFTER, &retry);
      }
      curl_slist_free_all(h);
      curl_easy_cleanup(c);
      flow.reply(Reply::parse((int)status, answer, (uint32_t)retry), now);
    }
    flow.tick(now);
    const View& v = flow.view();
    std::cout << (int)v.screen << " " << (v.flat.empty() ? "-" : v.flat) << " " << v.cards << std::endl;
  }
}
