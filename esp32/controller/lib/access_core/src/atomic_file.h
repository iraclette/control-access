#pragma once

// Saving a file so that a power cut at any moment leaves either the old or the new
// contents, never a mix: write `<path>.tmp` with a checksum, then rename it over
// `<path>`. Loading prefers a complete `.tmp` (it only survives when the power went
// out between the write and the rename, so it's the newer one) and rejects anything
// whose checksum doesn't match.

#include <cstdint>
#include <string>

#include "hal.h"

namespace ac {

uint32_t crc32(const void* data, size_t len);

enum class LoadResult { Loaded, Missing, Corrupt };

bool saveFile(FileSystem& fs, const std::string& path, const std::string& payload);
LoadResult loadFile(FileSystem& fs, const std::string& path, std::string& payload);

// Little-endian helpers for the small binary formats stored with saveFile().
void putU16(std::string& out, uint16_t v);
void putU32(std::string& out, uint32_t v);
void putU64(std::string& out, uint64_t v);

class Reader {
 public:
  explicit Reader(const std::string& data) : data_(data) {}
  bool u16(uint16_t& v);
  bool u32(uint32_t& v);
  bool u64(uint64_t& v);
  bool bytes(void* out, size_t len);
  bool atEnd() const { return pos_ == data_.size(); }
  size_t remaining() const { return data_.size() - pos_; }

 private:
  const std::string& data_;
  size_t pos_ = 0;
};

}  // namespace ac
