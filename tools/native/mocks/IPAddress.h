// Minimal IPAddress (Printable, prints dotted quad) for native tests.
#pragma once
#include "Arduino.h"

class IPAddress : public Printable {
public:
  IPAddress() {}
  IPAddress(uint8_t a, uint8_t b, uint8_t c, uint8_t d) : o_{a, b, c, d} {}
  uint8_t operator[](int i) const { return (i >= 0 && i < 4) ? o_[i] : 0; }
  String toString() const {
    char b[16]; snprintf(b, sizeof b, "%u.%u.%u.%u", o_[0], o_[1], o_[2], o_[3]); return String(b);
  }
  size_t printTo(Print &p) const override { return p.print(toString()); }

private:
  uint8_t o_[4] = {0, 0, 0, 0};
};
