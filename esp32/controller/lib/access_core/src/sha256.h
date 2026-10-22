#pragma once

// Plain SHA-256 so PIN/tag hashing is the same code on the ESP32 and on a PC (the
// ESP32 build could use mbedtls, but then the tests would check a different function).

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>

namespace ac {

using Hash = std::array<uint8_t, 32>;

class Sha256 {
 public:
  Sha256();
  void update(const void* data, size_t len);
  Hash finish();

 private:
  void block(const uint8_t* p);
  uint32_t h_[8];
  uint8_t buf_[64];
  size_t bufLen_ = 0;
  uint64_t totalLen_ = 0;
};

Hash sha256(const std::string& data);
std::string toHex(const Hash& hash);
// Accepts upper or lower case; false unless exactly 64 hex digits.
bool parseHex(const std::string& hex, Hash& out);

}  // namespace ac
