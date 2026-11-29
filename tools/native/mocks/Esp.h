// Minimal ESP32 system APIs for native tests: ESP.getEfuseMac(),
// esp_reset_reason(), enableLoopWDT(). The real core pulls these in through
// Arduino.h (Esp.h, esp_system.h, esp32-hal.h), so the mock Arduino.h does too.
#pragma once
#include <cstdint>

#include "sim.h"

typedef enum {
  ESP_RST_UNKNOWN,
  ESP_RST_POWERON,
  ESP_RST_EXT,
  ESP_RST_SW,
  ESP_RST_PANIC,
  ESP_RST_INT_WDT,
  ESP_RST_TASK_WDT,
  ESP_RST_WDT,
  ESP_RST_DEEPSLEEP,
  ESP_RST_BROWNOUT,
  ESP_RST_SDIO,
  ESP_RST_USB,
  ESP_RST_JTAG,
  ESP_RST_EFUSE,
  ESP_RST_PWR_GLITCH,
  ESP_RST_CPU_LOCKUP,
} esp_reset_reason_t;

// Returns sim::resetReason (default ESP_RST_POWERON).
inline esp_reset_reason_t esp_reset_reason() { return (esp_reset_reason_t)sim::resetReason; }

// Loop-task watchdog: a no-op on the host, but counted so tests can see it was armed.
inline void enableLoopWDT() { sim::loopWdtEnabled = true; }
inline void disableLoopWDT() { sim::loopWdtEnabled = false; }
inline void feedLoopWDT() {}

class EspClass {
public:
  uint64_t getEfuseMac() { return sim::efuseMac; }  // factory MAC, low 48 bits
};

extern EspClass ESP;
