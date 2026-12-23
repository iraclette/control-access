#include "atomic_file.h"

#include <cstring>

namespace ac {

namespace {

const char MAGIC[4] = {'A', 'C', 'F', '1'};

bool unwrap(const std::string& file, std::string& payload) {
  // MAGIC | u32 payload length | payload | u32 crc32(payload)
  if (file.size() < 12 || memcmp(file.data(), MAGIC, 4) != 0) return false;
  Reader r(file);
  uint8_t magic[4];
  uint32_t len = 0, crc = 0;
  if (!r.bytes(magic, 4) || !r.u32(len) || r.remaining() != (size_t)len + 4) return false;
  std::string body(len, '\0');
  if (len && !r.bytes(&body[0], len)) return false;
  if (!r.u32(crc) || crc != crc32(body.data(), body.size())) return false;
  payload.swap(body);
  return true;
}

}  // namespace

uint32_t crc32(const void* data, size_t len) {
  const uint8_t* p = static_cast<const uint8_t*>(data);
  uint32_t crc = 0xFFFFFFFF;
  for (size_t i = 0; i < len; i++) {
    crc ^= p[i];
    for (int k = 0; k < 8; k++) crc = (crc >> 1) ^ (0xEDB88320 & (0u - (crc & 1)));
  }
  return ~crc;
}

bool saveFile(FileSystem& fs, const std::string& path, const std::string& payload) {
  std::string file(MAGIC, 4);
  putU32(file, (uint32_t)payload.size());
  file += payload;
  putU32(file, crc32(payload.data(), payload.size()));
  const std::string tmp = path + ".tmp";
  if (!fs.write(tmp, file)) return false;
  if (fs.rename(tmp, path)) return true;
  // Some filesystems refuse to rename over an existing file. Removing first opens a
  // window with no `<path>`, which is safe: loadFile() picks the complete .tmp.
  fs.remove(path);
  return fs.rename(tmp, path);
}

LoadResult loadFile(FileSystem& fs, const std::string& path, std::string& payload) {
  std::string file;
  bool anyFile = false;
  if (fs.read(path + ".tmp", file)) {
    anyFile = true;
    if (unwrap(file, payload)) return LoadResult::Loaded;
  }
  if (fs.read(path, file)) {
    anyFile = true;
    if (unwrap(file, payload)) return LoadResult::Loaded;
  }
  return anyFile ? LoadResult::Corrupt : LoadResult::Missing;
}

void putU16(std::string& out, uint16_t v) {
  for (int i = 0; i < 2; i++) out += (char)(v >> (8 * i));
}
void putU32(std::string& out, uint32_t v) {
  for (int i = 0; i < 4; i++) out += (char)(v >> (8 * i));
}
void putU64(std::string& out, uint64_t v) {
  for (int i = 0; i < 8; i++) out += (char)(v >> (8 * i));
}

bool Reader::bytes(void* out, size_t len) {
  if (remaining() < len) return false;
  memcpy(out, data_.data() + pos_, len);
  pos_ += len;
  return true;
}

bool Reader::u16(uint16_t& v) {
  uint8_t b[2];
  if (!bytes(b, 2)) return false;
  v = (uint16_t)(b[0] | b[1] << 8);
  return true;
}

bool Reader::u32(uint32_t& v) {
  uint8_t b[4];
  if (!bytes(b, 4)) return false;
  v = (uint32_t)b[0] | (uint32_t)b[1] << 8 | (uint32_t)b[2] << 16 | (uint32_t)b[3] << 24;
  return true;
}

bool Reader::u64(uint64_t& v) {
  uint32_t lo = 0, hi = 0;
  if (!u32(lo) || !u32(hi)) return false;
  v = (uint64_t)hi << 32 | lo;
  return true;
}

}  // namespace ac
