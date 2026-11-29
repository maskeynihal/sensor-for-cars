// =====================================================================
//  kline_listener  --  listen-only K-line probe (OBD pin 7), resistors only
// ---------------------------------------------------------------------
//  Board : ESP32-S3 DevKitC-1 (N16R8), FQBN esp32:esp32:esp32s3 (ADR 0017)
//          GPIO26-37 are flash/PSRAM on this module: do not use them.
//          ADC2 (GPIO11-20) can't be read while WiFi is on: ADC uses ADC1.
//  Pins  : (full BOM + wiring: docs/README.md, hardware review 2026-11-27)
//          RX node    OBD pin 7 -> 220k -> node -> 100k -> GND, BAT54S clamp
//                     (to 3V3 and GND). High at >= 7.9 V on the line.
//          K_RX_PIN   GPIO18  UART2 RX, via 1k from the RX node
//          K_LEVEL_PIN GPIO8  plain input, via 1k from the SAME node.
//                             Core 3.x won't digitalRead() a pin the UART
//                             owns (it returns 0), so the 5-baud / fast-init
//                             detectors sample this second pin (ADR 0018).
//          K_ADC_PIN  GPIO4   ADC1. OBD pin 7 via 1M / 100k (x11), 100 nF, BAT54S
//          BATT_ADC_PIN GPIO5 ADC1. OBD pin 16 via 100k (at the plug) / 10k
//                             (x11), 100 nF, BAT54S
//          GND        OBD pin 4 / 5 (chassis + signal ground)
//          Power from USB with the Mac ON BATTERY (or from the car per ADR 0009
//          and use WiFi only): a charging Mac makes a ground loop.
//          The probe NEVER drives the K-line.
//  Files : kline_sniff.h (pure logic: verdict, 5-baud decoder, fast-init
//          pulse, frame grouping), dashboard.h (web page)
//  WiFi  : softAP "KLINE-LISTENER", WPA2 password "kl-" + 8 hex of an
//          FNV-1a hash of the factory MAC (printed at boot). The algorithm
//          is public: it keeps casual passers-by out, nothing more.
//          http://192.168.4.1/  (page)   /status.json   /cmd?c=<command>
//
//  Serial @ 115200. Log lines (stable, tests assert on them):
//    kline_listener boot ok
//    wifi ap KLINE-LISTENER pass kl-1a2b3c4d ip 192.168.4.1   | wifi ap failed
//    line batt=12.31V k=12.05V ratio=0.98 state=pulled_up      (every 5 s)
//    state pulled_up: <help text>                              (on change)
//    rx baud=10400 bytes=55 08 08                              (one frame)
//    init5 addr=0x33                                           (5-baud wake-up)
//    init5 framing error                                       (bad stop bit)
//    fastinit wakeup low=25ms                                  (fast-init pulse)
//    baud 9600 | baud rejected 50
//  Commands (serial line or /cmd?c=): baud <1200..115200>, status, clear, help
// =====================================================================
#include <WiFi.h>
#include <WebServer.h>

#include "kline_sniff.h"
#include "dashboard.h"

#define K_RX_PIN 18
#define K_LEVEL_PIN 8
#define K_ADC_PIN 4
#define BATT_ADC_PIN 5

const float K_TAP_RATIO = 11.0f;     // 1M / 100k
const float BATT_TAP_RATIO = 11.0f;  // 100k / 10k
const unsigned long DEFAULT_BAUD = 10400;
const unsigned long SAMPLE_MS = 250;     // ADC read interval
const unsigned long LINE_LOG_MS = 5000;  // periodic "line ..." log
const int ADC_SAMPLES = 8;
const int LOG_LINES = 24;
const int LOG_LEN = 96;

using namespace ksniff;

WebServer server(80);

unsigned long uartBaud = DEFAULT_BAUD;
float battV = 0, kV = 0;
LineState lineState = LS_UNKNOWN;
unsigned long lastSample = 0, lastLineLog = 0;
unsigned long framesSeen = 0, initsSeen = 0, wakeupsSeen = 0;
bool wifiUp = false;
char wifiPass[16];

FiveBaudDecoder fiveBaud;
WakeupDetector wakeup;
FrameGrouper frame;

char eventLog[LOG_LINES][LOG_LEN];
int logCount = 0;  // total lines ever added (ring index = logCount % LOG_LINES)
char cmdBuf[48];
int cmdLen = 0;

// ---------------------------------------------------------------------
void addEvent(const char *line) {
  Serial.println(line);
  snprintf(eventLog[logCount % LOG_LINES], LOG_LEN, "%lu.%03lu %s", millis() / 1000, millis() % 1000, line);
  logCount++;
}

void startUart(unsigned long baud) {
  Serial2.end();
  uartBaud = baud;
  Serial2.begin(uartBaud, SERIAL_8N1, K_RX_PIN, -1);  // RX only: never transmit
}

uint32_t readTapMv(uint8_t pin) {
  uint32_t sum = 0;
  for (int i = 0; i < ADC_SAMPLES; i++) sum += analogReadMilliVolts(pin);
  return sum / ADC_SAMPLES;
}

void logLine() {
  char b[LOG_LEN];
  float ratio = battV > 0.1f ? kV / battV : 0;
  snprintf(b, sizeof b, "line batt=%.2fV k=%.2fV ratio=%.2f state=%s", battV, kV, ratio, stateName(lineState));
  Serial.println(b);
}

void sampleLine(unsigned long now) {
  battV = tapToVolts(readTapMv(BATT_ADC_PIN), BATT_TAP_RATIO);
  kV = tapToVolts(readTapMv(K_ADC_PIN), K_TAP_RATIO);
  LineState s = classify(battV, kV);
  if (s != lineState) {
    lineState = s;
    char b[LOG_LEN + 40];
    snprintf(b, sizeof b, "state %s: %s", stateName(s), stateHelp(s));
    addEvent(b);
    logLine();
    lastLineLog = now;
  }
  if (now - lastLineLog >= LINE_LOG_MS) { logLine(); lastLineLog = now; }
}

void flushFrame() {
  char hex[FrameGrouper::MAX * 3 + 1];
  toHex(frame.buf, frame.len, hex, sizeof hex);
  char b[LOG_LEN + FrameGrouper::MAX * 3];
  snprintf(b, sizeof b, "rx baud=%lu bytes=%s", uartBaud, hex);
  addEvent(b);
  framesSeen++;
  frame.clear();
}

void watchLine(unsigned long now) {
  bool level = digitalRead(K_LEVEL_PIN) == HIGH;
  int addr = fiveBaud.feed(level, now);
  if (addr >= 0) {
    char b[32];
    snprintf(b, sizeof b, "init5 addr=0x%02X", addr);
    addEvent(b);
    initsSeen++;
    frame.clear();
    while (Serial2.available()) Serial2.read();  // the 200 ms bits arrive as junk 0x00 bytes
  } else if (addr == -2) {
    addEvent("init5 framing error");
  }
  unsigned long w = wakeup.feed(level, now);
  if (w) {
    char b[40];
    snprintf(b, sizeof b, "fastinit wakeup low=%lums", w);
    addEvent(b);
    wakeupsSeen++;
  }
}

void readUart(unsigned long now) {
  while (Serial2.available()) {
    int c = Serial2.read();
    if (c < 0) break;
    if (fiveBaud.busy()) continue;  // a 5-baud bit is in progress: bytes are junk
    frame.add((uint8_t)c, now);
  }
  if (frame.ready(now)) flushFrame();
}

void printHelp() {
  Serial.println(F("commands: baud <1200..115200>, status, clear, help"));
}

// Returns a short result for the web page.
const char *runCommand(const char *c) {
  if (strncmp(c, "baud ", 5) == 0) {
    unsigned long b = strtoul(c + 5, nullptr, 10);
    char m[40];
    if (!validBaud(b)) { snprintf(m, sizeof m, "baud rejected %lu", b); addEvent(m); return "rejected"; }
    startUart(b);
    snprintf(m, sizeof m, "baud %lu", b);
    addEvent(m);
    return "ok";
  }
  if (strcmp(c, "status") == 0) { logLine(); return "ok"; }
  if (strcmp(c, "clear") == 0) {
    logCount = 0; framesSeen = initsSeen = wakeupsSeen = 0;
    Serial.println(F("log cleared"));
    return "ok";
  }
  if (strcmp(c, "help") == 0) { printHelp(); return "ok"; }
  Serial.print(F("unknown command: ")); Serial.println(c);
  return "unknown";
}

void readSerialCommands() {
  while (Serial.available()) {
    int c = Serial.read();
    if (c == '\n' || c == '\r') {
      if (cmdLen) { cmdBuf[cmdLen] = 0; runCommand(cmdBuf); cmdLen = 0; }
    } else if (cmdLen < (int)sizeof cmdBuf - 1) {
      cmdBuf[cmdLen++] = (char)c;
    }
  }
}

// ---------------------------------------------------------------------
void sendStatus() {
  static char json[LOG_LINES * (LOG_LEN + 8) + 512];
  float ratio = battV > 0.1f ? kV / battV : 0;
  int p = snprintf(json, sizeof json,
                   "{\"batt\":%.2f,\"k\":%.2f,\"ratio\":%.3f,\"state\":\"%s\",\"help\":\"%s\","
                   "\"baud\":%lu,\"frames\":%lu,\"inits\":%lu,\"wakeups\":%lu,\"uptime\":%lu,\"log\":[",
                   battV, kV, ratio, stateName(lineState), stateHelp(lineState), uartBaud, framesSeen,
                   initsSeen, wakeupsSeen, millis() / 1000);
  int n = logCount < LOG_LINES ? logCount : LOG_LINES;
  for (int i = 0; i < n && p < (int)sizeof json - LOG_LEN - 8; i++) {
    const char *line = eventLog[(logCount - n + i) % LOG_LINES];
    p += snprintf(json + p, sizeof json - p, "%s\"%s\"", i ? "," : "", line);  // log text has no quotes
  }
  snprintf(json + p, sizeof json - p, "]}");
  server.send(200, "application/json", json);
}

void setupWeb() {
  uint64_t mac = ESP.getEfuseMac();
  uint32_t h = 2166136261u;  // FNV-1a over the 6 MAC bytes
  for (int i = 0; i < 6; i++) { h ^= (uint8_t)(mac >> (8 * i)); h *= 16777619u; }
  snprintf(wifiPass, sizeof wifiPass, "kl-%08lx", (unsigned long)h);
  WiFi.mode(WIFI_AP);
  wifiUp = WiFi.softAP("KLINE-LISTENER", wifiPass);
  if (!wifiUp) { Serial.println(F("wifi ap failed")); return; }
  Serial.print(F("wifi ap KLINE-LISTENER pass "));
  Serial.print(wifiPass);
  Serial.println(F(" ip 192.168.4.1"));
  server.on("/", []() { server.send(200, "text/html", LISTENER_PAGE); });
  server.on("/status.json", sendStatus);
  server.on("/cmd", []() {
    String c = server.arg("c");
    server.send(200, "text/plain", runCommand(c.c_str()));
  });
  server.begin();
}

void setup() {
  Serial.begin(115200);
  analogSetPinAttenuation(K_ADC_PIN, ADC_11db);
  analogSetPinAttenuation(BATT_ADC_PIN, ADC_11db);
  pinMode(K_LEVEL_PIN, INPUT);
  startUart(DEFAULT_BAUD);
  Serial.println(F("kline_listener boot ok"));
  setupWeb();
  printHelp();
  enableLoopWDT();
}

void loop() {
  unsigned long now = millis();
  watchLine(now);
  readUart(now);
  if (now - lastSample >= SAMPLE_MS || lastSample == 0) { lastSample = now ? now : 1; sampleLine(now); }
  readSerialCommands();
  if (wifiUp) server.handleClient();
}
