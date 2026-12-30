#pragma once
#include <cstdint>
#include <cstddef>
struct Preferences {
  bool begin(const char*, bool) { return false; }
  void end() {}
  uint8_t getUChar(const char*, uint8_t d) { return d; }
  uint32_t getULong(const char*, uint32_t d) { return d; }
  bool getBool(const char*, bool d) { return d; }
  size_t getBytesLength(const char*) { return 0; }
  size_t getBytes(const char*, void*, size_t) { return 0; }
  void putUChar(const char*, uint8_t) {}
  void putULong(const char*, uint32_t) {}
  void putBool(const char*, bool) {}
  void putBytes(const char*, const void*, size_t) {}
  void remove(const char*) {}
};
