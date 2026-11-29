// Minimal ESP32 Preferences (NVS) for native tests. Values live in
// sim::prefs[namespace][key] as raw bytes, so they survive end()/begin()
// within a test (like flash across a reboot). sim::reset() clears them.
#pragma once
#include <cstring>
#include <string>

#include "Arduino.h"

class Preferences {
public:
  bool begin(const char *name, bool readOnly = false, const char * = nullptr) {
    if (!name || !*name || std::strlen(name) > 15) return false;  // NVS key/namespace max 15 chars
    ns_ = name; ro_ = readOnly; open_ = true;
    return true;
  }
  void end() { open_ = false; }
  bool clear() { if (!open_ || ro_) return false; sim::prefs[ns_].clear(); return true; }
  bool remove(const char *key) {
    if (!open_ || ro_) return false;
    return sim::prefs[ns_].erase(key) > 0;
  }
  bool isKey(const char *key) { return open_ && sim::prefs[ns_].count(key) > 0; }

  size_t putBool(const char *k, bool v) { uint8_t b = v ? 1 : 0; return put(k, &b, 1); }
  size_t putUChar(const char *k, uint8_t v) { return put(k, &v, sizeof v); }
  size_t putShort(const char *k, int16_t v) { return put(k, &v, sizeof v); }
  size_t putUShort(const char *k, uint16_t v) { return put(k, &v, sizeof v); }
  size_t putInt(const char *k, int32_t v) { return put(k, &v, sizeof v); }
  size_t putUInt(const char *k, uint32_t v) { return put(k, &v, sizeof v); }
  size_t putLong(const char *k, int32_t v) { return put(k, &v, sizeof v); }
  size_t putULong(const char *k, uint32_t v) { return put(k, &v, sizeof v); }
  size_t putFloat(const char *k, float v) { return put(k, &v, sizeof v); }
  size_t putDouble(const char *k, double v) { return put(k, &v, sizeof v); }
  size_t putString(const char *k, const char *v) { return put(k, v, std::strlen(v)); }
  size_t putBytes(const char *k, const void *v, size_t n) { return put(k, v, n); }

  bool getBool(const char *k, bool d = false) { uint8_t b; return get(k, &b, 1) ? b != 0 : d; }
  uint8_t getUChar(const char *k, uint8_t d = 0) { return getT(k, d); }
  int16_t getShort(const char *k, int16_t d = 0) { return getT(k, d); }
  uint16_t getUShort(const char *k, uint16_t d = 0) { return getT(k, d); }
  int32_t getInt(const char *k, int32_t d = 0) { return getT(k, d); }
  uint32_t getUInt(const char *k, uint32_t d = 0) { return getT(k, d); }
  int32_t getLong(const char *k, int32_t d = 0) { return getT(k, d); }
  uint32_t getULong(const char *k, uint32_t d = 0) { return getT(k, d); }
  float getFloat(const char *k, float d = NAN) { return getT(k, d); }
  double getDouble(const char *k, double d = NAN) { return getT(k, d); }
  size_t getString(const char *k, char *buf, size_t maxLen) {
    if (!open_ || !sim::prefs[ns_].count(k)) return 0;
    const std::string &v = sim::prefs[ns_][k];
    if (v.size() + 1 > maxLen) return 0;
    std::memcpy(buf, v.data(), v.size()); buf[v.size()] = 0;
    return v.size() + 1;
  }
  size_t getBytesLength(const char *k) { return open_ && sim::prefs[ns_].count(k) ? sim::prefs[ns_][k].size() : 0; }
  size_t getBytes(const char *k, void *buf, size_t maxLen) {
    if (!open_ || !sim::prefs[ns_].count(k)) return 0;
    const std::string &v = sim::prefs[ns_][k];
    if (v.size() > maxLen) return 0;
    std::memcpy(buf, v.data(), v.size());
    return v.size();
  }

private:
  size_t put(const char *k, const void *v, size_t n) {
    if (!open_ || ro_ || !k || std::strlen(k) > 15) return 0;
    sim::prefs[ns_][k] = std::string((const char *)v, n);
    return n;
  }
  bool get(const char *k, void *out, size_t n) {
    if (!open_ || !sim::prefs[ns_].count(k)) return false;
    const std::string &v = sim::prefs[ns_][k];
    if (v.size() != n) return false;  // type/size mismatch reads as missing
    std::memcpy(out, v.data(), n);
    return true;
  }
  template <class T> T getT(const char *k, T d) { T v; return get(k, &v, sizeof v) ? v : d; }

  std::string ns_;
  bool ro_ = false, open_ = false;
};
