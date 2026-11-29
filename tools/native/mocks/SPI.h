#pragma once
#include "Arduino.h"

class SPIClass {
public:
  void begin() {}
  void begin(int8_t, int8_t = -1, int8_t = -1, int8_t = -1) {}  // ESP32: sck, miso, mosi, ss
  void end() {}
  uint8_t transfer(uint8_t) { return 0; }
};

extern SPIClass SPI;
