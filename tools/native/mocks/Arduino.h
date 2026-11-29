// Minimal host-side Arduino core for native tests. Covers what the
// sketches in this repo use; extend when a sketch needs more.
#pragma once
#include <cmath>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <type_traits>

#include "WString.h"
#include "sim.h"

typedef bool boolean;
typedef uint8_t byte;
typedef unsigned int word;

#define HIGH 0x1
#define LOW 0x0
#define INPUT 0x0
#define OUTPUT 0x1
#define INPUT_PULLUP 0x2

#define LED_BUILTIN 13
#define A0 14
#define A1 15
#define A2 16
#define A3 17
#define A4 18
#define A5 19

#define DEC 10
#define HEX 16
#define OCT 8
#define BIN 2

#define PROGMEM
#define F(s) (s)
#define PI 3.1415926535897932384626433832795

using std::abs;
template <class T, class U> auto min(T a, U b) -> typename std::common_type<T, U>::type { return a < b ? a : b; }
template <class T, class U> auto max(T a, U b) -> typename std::common_type<T, U>::type { return a > b ? a : b; }
template <class T, class L, class H> T constrain(T x, L lo, H hi) { return x < lo ? lo : (x > hi ? hi : x); }
long map(long x, long in_min, long in_max, long out_min, long out_max);

void pinMode(uint8_t pin, uint8_t mode);
void digitalWrite(uint8_t pin, uint8_t val);
int digitalRead(uint8_t pin);
int analogRead(uint8_t pin);
void analogWrite(uint8_t pin, int val);
// ESP32 ADC (arduino-esp32 core 3.x)
typedef enum { ADC_0db, ADC_2_5db, ADC_6db, ADC_11db } adc_attenuation_t;
uint32_t analogReadMilliVolts(uint8_t pin);
inline void analogReadResolution(uint8_t) {}
inline void analogSetAttenuation(adc_attenuation_t) {}
inline void analogSetPinAttenuation(uint8_t, adc_attenuation_t) {}

// ESP32 internal temperature sensor (degC), returns sim::chipTempC.
float temperatureRead();

unsigned long millis();
unsigned long micros();
void delay(unsigned long ms);
void delayMicroseconds(unsigned int us);

long random(long max);
long random(long min, long max);
void randomSeed(unsigned long seed);

class Print;
class Printable {
public:
  virtual ~Printable() = default;
  virtual size_t printTo(Print &p) const = 0;
};

class Print {
public:
  virtual ~Print() = default;
  virtual size_t write(uint8_t c) = 0;
  size_t write(const char *s) { size_t n = 0; while (*s) n += write((uint8_t)*s++); return n; }

  size_t print(const char *s) { return write(s); }
  size_t print(const std::string &s) { return write(s.c_str()); }
  size_t print(const String &s) { return write(s.c_str()); }
  size_t print(const Printable &p) { return p.printTo(*this); }
  size_t print(char c) { return write((uint8_t)c); }
  size_t print(unsigned char v, int base = DEC) { return print((unsigned long)v, base); }
  size_t print(int v, int base = DEC) { return print((long)v, base); }
  size_t print(unsigned int v, int base = DEC) { return print((unsigned long)v, base); }
  size_t print(long v, int base = DEC);
  size_t print(unsigned long v, int base = DEC);
  size_t print(double v, int digits = 2);

  size_t printf(const char *fmt, ...) __attribute__((format(printf, 2, 3))) {
    char b[256];
    va_list ap; va_start(ap, fmt);
    int n = vsnprintf(b, sizeof b, fmt, ap);
    va_end(ap);
    if (n < 0) return 0;
    return write(b);  // truncated at 255 chars, like a small stack buffer
  }

  size_t println() { return write("\r\n"); }
  template <class T> size_t println(T v) { size_t n = print(v); return n + println(); }
  template <class T> size_t println(T v, int fmt) { size_t n = print(v, fmt); return n + println(); }
};

#define SERIAL_8N1 0x800001c  // value from the ESP32 core; only passed through

// Each instance has its own RX/TX buffers in sim::. Serial = serialIn/serialOut,
// Serial1 = gpsIn/gpsOut, Serial2 = serial2In/serial2Out.
class HardwareSerial : public Print {
public:
  HardwareSerial() : in_(&sim::serialIn), out_(&sim::serialOut) {}
  HardwareSerial(std::string *in, std::string *out, int uart = 0) : in_(in), out_(out), uart_(uart) {}
  // ESP32 signature; AVR-style begin(baud) still works through the defaults.
  void begin(unsigned long baud, uint32_t config = SERIAL_8N1, int8_t rxPin = -1, int8_t txPin = -1,
             bool invert = false);
  void end() {}
  size_t setRxBufferSize(size_t n) { if (uart_ == 1) sim::gpsRxBuf = n; return n; }
  size_t setTxBufferSize(size_t n) { return n; }
  int available() { return (int)in_->size(); }
  int read();
  int peek() { return in_->empty() ? -1 : (uint8_t)(*in_)[0]; }
  void flush() {}
  size_t write(uint8_t c) override { out_->push_back((char)c); return 1; }
  using Print::write;
  explicit operator bool() const { return true; }

private:
  std::string *in_;
  std::string *out_;
  int uart_ = 0;
};

extern HardwareSerial Serial;
extern HardwareSerial Serial1;
extern HardwareSerial Serial2;

// ESP32 core: Arduino.h also brings in FreeRTOS, Esp.h and esp_system.h.
#include "Esp.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"

// Sketch entry points (defined by the .ino under test).
void setup();
void loop();
