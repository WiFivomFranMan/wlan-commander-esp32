#pragma once
#include <cstdint>
#include <cstddef>
#include <cstring>
#include <map>
#include <string>
// Keeps the values in memory and counts the changes.
struct Preferences {
  static std::map<std::string, std::string>& store() { static std::map<std::string, std::string> s; return s; }
  static int& writes() { static int n = 0; return n; }
  std::string ns;
  bool begin(const char* n, bool) { ns = std::string(n) + "/"; return true; }
  void end() {}
  template <class T> T get(const char* k, T d) { auto it = store().find(ns + k); if (it != store().end()) std::memcpy(&d, it->second.data(), sizeof(d)); return d; }
  void put(const char* k, const void* v, size_t n) { store()[ns + k] = std::string(static_cast<const char*>(v), n); writes()++; }
  uint8_t getUChar(const char* k, uint8_t d) { return get(k, d); }
  uint32_t getULong(const char* k, uint32_t d) { return get(k, d); }
  bool getBool(const char* k, bool d) { return get(k, d); }
  size_t getBytesLength(const char* k) { auto it = store().find(ns + k); return it == store().end() ? 0 : it->second.size(); }
  size_t getBytes(const char* k, void* v, size_t n) { const std::string& s = store()[ns + k]; std::memcpy(v, s.data(), s.size() < n ? s.size() : n); return s.size(); }
  void putUChar(const char* k, uint8_t v) { put(k, &v, sizeof(v)); }
  void putULong(const char* k, uint32_t v) { put(k, &v, sizeof(v)); }
  void putBool(const char* k, bool v) { put(k, &v, sizeof(v)); }
  void putBytes(const char* k, const void* v, size_t n) { put(k, v, n); }
  void remove(const char* k) { store().erase(ns + k); }
};
