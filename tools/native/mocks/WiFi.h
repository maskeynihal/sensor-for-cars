// Minimal ESP32 WiFi (softAP only) for native tests.
// softAP() returns sim::wifiApOk and records ssid/pass in sim::.
// softAPgetStationNum() returns sim::wifiClients.
#pragma once
#include "Arduino.h"
#include "IPAddress.h"

typedef enum { WIFI_MODE_NULL = 0, WIFI_MODE_STA, WIFI_MODE_AP, WIFI_MODE_APSTA } wifi_mode_t;
#define WIFI_OFF    WIFI_MODE_NULL
#define WIFI_STA    WIFI_MODE_STA
#define WIFI_AP     WIFI_MODE_AP
#define WIFI_AP_STA WIFI_MODE_APSTA

class WiFiClass {
public:
  bool mode(wifi_mode_t m) { sim::wifiMode = (int)m; return true; }
  bool softAP(const char *ssid, const char *passphrase = nullptr, int channel = 1, int ssid_hidden = 0,
              int max_connection = 4) {
    (void)channel; (void)ssid_hidden; (void)max_connection;
    sim::wifiApCalls++;
    sim::wifiApSsid = ssid ? ssid : "";
    sim::wifiApPass = passphrase ? passphrase : "";
    // Real core: WPA2 passphrase must be 8..63 chars, otherwise softAP fails.
    if (passphrase && *passphrase && (std::strlen(passphrase) < 8 || std::strlen(passphrase) > 63)) return false;
    apUp_ = sim::wifiApOk;
    return apUp_;
  }
  bool softAPdisconnect(bool = false) { apUp_ = false; return true; }
  IPAddress softAPIP() { return apUp_ ? IPAddress(192, 168, 4, 1) : IPAddress(); }
  uint8_t softAPgetStationNum() { return (uint8_t)sim::wifiClients; }

private:
  bool apUp_ = false;
};

extern WiFiClass WiFi;
