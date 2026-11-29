// Minimal Arduino String for native tests, backed by std::string.
// Only what mocked library APIs return (e.g. WebServer::arg()). Numeric
// constructors are explicit, as in the real core.
#pragma once
#include <cstdio>
#include <cstdlib>
#include <string>

class String {
public:
  String() {}
  String(const char *s) : s_(s ? s : "") {}
  String(const std::string &s) : s_(s) {}
  explicit String(char c) : s_(1, c) {}
  explicit String(int v) : s_(std::to_string(v)) {}
  explicit String(unsigned int v) : s_(std::to_string(v)) {}
  explicit String(long v) : s_(std::to_string(v)) {}
  explicit String(unsigned long v) : s_(std::to_string(v)) {}
  explicit String(double v, unsigned int decimals = 2) {
    char b[48]; std::snprintf(b, sizeof b, "%.*f", (int)decimals, v); s_ = b;
  }

  const char *c_str() const { return s_.c_str(); }
  unsigned int length() const { return (unsigned int)s_.size(); }
  bool isEmpty() const { return s_.empty(); }
  bool reserve(unsigned int n) { s_.reserve(n); return true; }
  long toInt() const { return std::strtol(s_.c_str(), nullptr, 10); }
  float toFloat() const { return std::strtof(s_.c_str(), nullptr); }
  int indexOf(char c, unsigned int from = 0) const { auto p = s_.find(c, from); return p == std::string::npos ? -1 : (int)p; }
  int indexOf(const char *t, unsigned int from = 0) const { auto p = s_.find(t, from); return p == std::string::npos ? -1 : (int)p; }
  String substring(unsigned int from) const { return from >= s_.size() ? String() : String(s_.substr(from)); }
  String substring(unsigned int from, unsigned int to) const {
    if (from >= s_.size() || to <= from) return String();
    return String(s_.substr(from, to - from));
  }
  bool startsWith(const String &p) const { return s_.compare(0, p.s_.size(), p.s_) == 0; }
  bool equals(const String &o) const { return s_ == o.s_; }
  char operator[](unsigned int i) const { return i < s_.size() ? s_[i] : 0; }

  String &operator+=(const String &o) { s_ += o.s_; return *this; }
  String &operator+=(const char *o) { s_ += (o ? o : ""); return *this; }
  String &operator+=(char c) { s_ += c; return *this; }
  bool concat(const String &o) { s_ += o.s_; return true; }

  friend String operator+(const String &a, const String &b) { return String(a.s_ + b.s_); }
  friend String operator+(const String &a, const char *b) { return String(a.s_ + (b ? b : "")); }
  friend String operator+(const char *a, const String &b) { return String((a ? a : "") + b.s_); }
  friend bool operator==(const String &a, const String &b) { return a.s_ == b.s_; }
  friend bool operator==(const String &a, const char *b) { return a.s_ == (b ? b : ""); }
  friend bool operator!=(const String &a, const String &b) { return a.s_ != b.s_; }
  friend bool operator!=(const String &a, const char *b) { return a.s_ != (b ? b : ""); }

  const std::string &str() const { return s_; }

private:
  std::string s_;
};
