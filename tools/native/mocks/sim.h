// =====================================================================
//  Native sim state -- the "fake world" the mocks read from / write to.
// ---------------------------------------------------------------------
//  Tests set inputs (sensor values, I2C devices) and read outputs (pin
//  levels, serial text, OLED text) through this namespace. Time is fake:
//  millis() returns sim::now, delay() advances it.
// =====================================================================
#pragma once
#include <cmath>
#include <cstdint>
#include <functional>
#include <map>
#include <string>
#include <vector>

namespace sim {

struct PinEvent {
  unsigned long t;
  uint8_t pin;
  uint8_t value;
};

constexpr int kPins = 64;

// ---- time ----
extern unsigned long now;  // ms

// ---- GPIO ----
extern uint8_t pinLevel[kPins];
extern uint8_t pinModeOf[kPins];
extern int analogValue[kPins];
// ESP32 analogReadMilliVolts(): returns analogMvFn(pin) if set (time-varying
// inputs, e.g. a pulsing gauge regulator; read sim::now inside), else analogMv[pin].
extern int analogMv[kPins];
extern std::function<int(uint8_t pin)> analogMvFn;
extern std::vector<PinEvent> pinLog;  // every digitalWrite that changed a level

// ---- Serial ----
extern std::string serialOut;  // everything printed since reset()
extern std::string serialIn;   // bytes waiting to be read

// ---- Serial1 / Serial2 (ESP32 UARTs) ----
// Serial1 is wired to the GPS in trip_tracker: tests push NMEA into gpsIn.
extern std::string gpsIn;     // bytes waiting on Serial1 RX
extern std::string gpsOut;    // everything written to Serial1
extern unsigned long gpsBaud; // last Serial1.begin() baud (0 = not begun)
extern int gpsRxPin, gpsTxPin;
extern std::string serial2In, serial2Out;

// ---- I2C ----
extern std::vector<uint8_t> i2cDevices;  // addresses that ACK

// ---- OLED (any Adafruit_GFX display) ----
extern bool displayBeginOk;
extern std::string frameText;     // text drawn since last clearDisplay()
extern std::string lastFrameText; // text of the last frame pushed by display()
extern unsigned long framesShown;

// ---- DS18B20 (DallasTemperature) ----
// NAN == probe unplugged (library returns DEVICE_DISCONNECTED_C).
extern float ds18b20C[8];
extern int ds18b20Count;

// ---- DHT11/22 ----
// NAN == read failure.
extern float dhtTempC;
extern float dhtHumidity;

// ---- ESP32 chip ----
extern float chipTempC;  // temperatureRead()
extern uint64_t efuseMac;   // ESP.getEfuseMac() (default 0x5E1F2A3B4C3D)
extern int resetReason;     // esp_reset_reason() (default ESP_RST_POWERON = 1)
extern bool loopWdtEnabled; // enableLoopWDT() called
extern int tasksCreated;    // xTaskCreatePinnedToCore() calls
extern int lastTaskCore;    // core id of the last one (-1 = none)
extern uint32_t lastTaskStack;
extern size_t gpsRxBuf;     // last Serial1.setRxBufferSize()

// ---- WiFi (softAP) ----
extern bool wifiApOk;           // what WiFi.softAP() returns
extern int wifiApCalls;         // softAP() attempts
extern std::string wifiApSsid;  // last softAP() ssid / pass
extern std::string wifiApPass;
extern int wifiMode;            // last WiFi.mode() argument
extern int wifiClients;         // WiFi.softAPgetStationNum() (stations connected to the AP)

// ---- WebServer ----
struct HttpResponse {
  int code = 0;              // 0 = no server began / handler sent nothing
  std::string contentType;
  std::string body;
};
// Set by WebServer::begin(); serves one GET synchronously.
extern std::function<HttpResponse(const std::string &pathAndQuery)> httpServe;
// GET "/path?a=1&b=2" against the sketch's WebServer. code 0 if none began.
HttpResponse httpGet(const std::string &pathAndQuery);

// ---- Preferences (NVS) ----
// namespace -> key -> raw bytes. Persists across begin()/end() within a test
// (models flash surviving a reboot of the sketch); cleared by reset().
extern std::map<std::string, std::map<std::string, std::string>> prefs;
void prefsClear();

void reset();

// Run the sketch's loop() until `ms` of fake time has passed.
// If one loop() call does not advance time, 1 ms is added (models CPU time).
void runFor(unsigned long ms);

// Count digitalWrite level changes on `pin` within [from, to).
int togglesBetween(uint8_t pin, unsigned long from, unsigned long to);

}  // namespace sim
