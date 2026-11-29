// =====================================================================
//  kline_tester  --  K-line tester: NPN transmit + resistor receive
// ---------------------------------------------------------------------
//  Board : ESP32-S3 DevKitC-1 (N16R8), FQBN esp32:esp32:esp32s3 (ADR 0017)
//          GPIO26-37 are flash/PSRAM on this module: do not use them.
//          ADC2 (GPIO11-20) can't be read while WiFi is on: ADC uses ADC1.
//  Pins  : (full BOM + wiring: docs/README.md, hardware review 2026-11-27)
//          +B          OBD pin 16 -> 250 mA fuse (at the plug) -> +B
//          Pull-up     1k 1 W metal oxide (or 510 ohm 2 W) from +B to pin 7
//          Protection  SMBJ26A TVS pin 7 -> GND; 1N4148 in the collector
//          K_TX_PIN    GPIO17  UART2 TX -> 1k -> NPN base (10k base pull-down).
//                              MPSA06 (or PN2222A / BC547, NOT S8050);
//                              collector -> 1N4148 -> OBD pin 7, emitter GND.
//                              TX HIGH = transistor on = K-line LOW (~1 V).
//          RX node     OBD pin 7 -> 22k -> node -> 10k -> GND, BAT54S clamp
//          K_RX_PIN    GPIO18  UART2 RX, via 1k from the RX node
//          K_LEVEL_PIN GPIO8   plain input, via 1k from the same node (core
//                              3.x won't digitalRead() a UART pin; ADR 0018)
//          K_ADC_PIN   GPIO4   ADC1, OBD pin 7 via 100k / 10k (x11), 100 nF, BAT54S
//          BATT_ADC_PIN GPIO5  ADC1, +B via 100k / 10k (x11), 100 nF, BAT54S
//          Power: USB with the Mac ON BATTERY, or from the car (ADR 0009) + WiFi.
//  Line  : the UART stays attached to GPIO17 at all times. TX is inverted
//          (uart_set_line_inverse TXD) so an idle UART leaves the line high.
//          5-baud bits and the fast-init 25 ms low are made by switching
//          the TX inversion off (line low) and on (line high): no GPIO /
//          UART pin hand-over (ADR 0019). The UART is begun once at boot;
//          speed changes use uart_set_baudrate(), so TX is never re-attached.
//  Files : kline_proto.h (frames, checksum, keywords, read-only allowlist),
//          dashboard.h (web page)
//  WiFi  : softAP "KLINE-TESTER", WPA2 password "kt-" + 8 hex of an FNV-1a
//          hash of the factory MAC (printed at boot; public algorithm).
//          http://192.168.4.1/  /status.json  /cmd?c=<command>
//  Safety: READ-ONLY. Every request passes kline::isReadOnlyService() before
//          it is written; 04 / 14 (clear codes), 10, 11, 27, 2E, 2F, 31,
//          3B ... are refused.
//
//  Serial @ 115200. Log lines (stable, tests assert on them):
//    kline_tester boot ok
//    wifi ap KLINE-TESTER pass kt-1a2b3c4d ip 192.168.4.1 | wifi ap failed
//    line batt=12.31V k=12.05V ratio=0.98 idle=high
//    attempt 3/10 init5 addr=0x13 baud=9600 | attempt 1/10 fast addr=0x10
//    line stuck low: pin 7 held low with our pull-up (short, transistor on, or ECU pulling)
//    init5 sync timeout | init5 heard 0xFE (not 0x55): speed mismatch?
//    init5 keyword timeout (got 1) | init5 ok kb=08 08 proto=iso9141
//    init5 no inverted address | init5 bad inverted address 0x12
//    fast ok kb=EF 8F proto=kwp2000 | fast no response | fast bad response
//    line did not go low: NPN not pulling pin 7 down (check transistor / base resistor)
//    no echo: bytes not heard back (check the RX tap) | echo mismatch at byte 2: sent 81 got 01
//    session open method=init5 addr=0x33 baud=10400 proto=iso9141 kb=08 08
//    tx 68 6A F1 01 00 C4 | rx 48 6B 10 41 00 BE 3E B8 13 91 | data 41 00 BE 3E B8 13
//    no response | rx bad checksum | rx incomplete
//    refused 04: not a read-only service | no session | busy: stop first
//    session lost | sweep done: no response | stopped
//  Commands (serial or /cmd?c=): check, status, help, stop,
//    sweep quick|full|scan, init5 <hex addr> [baud], fast <hex addr>,
//    send <hex bytes>   e.g. "send 21 01"
// =====================================================================
#include <WiFi.h>
#include <WebServer.h>
#include <driver/uart.h>

#include "kline_proto.h"
#include "dashboard.h"

using namespace kline;

#define K_TX_PIN 17
#define K_RX_PIN 18
#define K_LEVEL_PIN 8
#define K_ADC_PIN 4
#define BATT_ADC_PIN 5
#define KLINE_UART UART_NUM_2

const float TAP_RATIO = 11.0f;            // both ADC taps are 100k / 10k
const unsigned long DEFAULT_BAUD = 10400;
const unsigned long SAMPLE_MS = 250;
const unsigned long ATTEMPT_GAP_MS = 600; // between sweep attempts
const unsigned long STUCK_LOW_MS = 1000;  // waiting this long for an idle bus = stuck
const unsigned long ECHO_MAX_MS = 60;     // our own bytes must come back by then
const int MAX_FAILS = 3;                  // failed exchanges before "session lost"
const unsigned long LOW_CHECK_MS = 5;     // into a driven-low bit: pin 7 must read low by now
const int LOG_LINES = 28;
const int LOG_LEN = 120;

WebServer server(80);

const char NOT_LOW_MSG[] = "line did not go low: NPN not pulling pin 7 down (check transistor / base resistor)";
const char NO_ECHO_MSG[] = "no echo: bytes not heard back (check the RX tap)";

// ---- line / UART ------------------------------------------------------
unsigned long klineBaud = DEFAULT_BAUD;  // current UART speed (the native ECU model reads it)
bool lineDrivenLow = false;
float battV = 0, kV = 0;
unsigned long lastSample = 0;

// ---- state machine ----------------------------------------------------
enum St : uint8_t {
  ST_IDLE, ST_BUS_IDLE, ST_5B_BITS, ST_5B_SYNC, ST_5B_KB, ST_5B_W4, ST_5B_ECHO, ST_5B_INVADDR,
  ST_FAST_LOW, ST_FAST_HIGH, ST_REQ_ECHO, ST_REQ_RESP, ST_SESSION, ST_GAP
};
enum Method : uint8_t { M_NONE, M_INIT5, M_FAST };
enum Purpose : uint8_t { PU_STARTCOMM, PU_USER, PU_KEEPALIVE, PU_PROBE };

St st = ST_IDLE;
unsigned long stAt = 0, idleSince = 0, t0 = 0;
int bitIdx = 0;
bool lowChecked = false;  // did we confirm pin 7 really went low this attempt?

struct Attempt { Method m; uint8_t addr; unsigned long baud; };
const int MAX_ATTEMPTS = 300;
Attempt attempts[MAX_ATTEMPTS];
int attemptCount = 0, attemptIdx = -1;
bool sweeping = false;
Method curMethod = M_NONE;
uint8_t curAddr = 0;
unsigned long curBaud = DEFAULT_BAUD;
uint8_t kb[2];
int kbCount = 0;

// ---- session ----------------------------------------------------------
bool sessionOpen = false;
Proto sessProto = P_NONE;
Method sessMethod = M_NONE;
uint8_t sessAddr = 0, sessKb1 = 0, sessKb2 = 0;
unsigned long sessBaud = 0, lastExchange = 0;
int fails = 0;
uint8_t probe[3][4];
int probeLen[3], probeCount = 0, probeIdx = 0;
uint8_t userReq[16];
int userReqLen = 0;

// ---- current request ----------------------------------------------------
Purpose purpose = PU_USER;
uint8_t txBuf[72];
int txLen = 0, echoIdx = 0;
uint8_t rxBuf[260];
int rxLen = 0;
unsigned long rxLastAt = 0, respDeadline = 0;

// ---- log ------------------------------------------------------------------
char eventLog[LOG_LINES][LOG_LEN];
int logCount = 0;
char cmdBuf[64];
int cmdLen = 0;
bool wifiUp = false;
char wifiPass[16];

// =====================================================================
void addEvent(const char *line) {
  Serial.println(line);
  snprintf(eventLog[logCount % LOG_LINES], LOG_LEN, "%lu.%03lu %s", millis() / 1000, millis() % 1000, line);
  logCount++;
}

void eventf(const char *fmt, ...) {
  char b[LOG_LEN];
  va_list ap;
  va_start(ap, fmt);
  vsnprintf(b, sizeof b, fmt, ap);
  va_end(ap);
  addEvent(b);
}

void go(St s) { st = s; stAt = millis(); }

// Line low = TX inversion off (idle UART TX high -> NPN on). Line high = on.
void setLineLow(bool low) {
  lineDrivenLow = low;
  uart_set_line_inverse(KLINE_UART, low ? UART_SIGNAL_INV_DISABLE : UART_SIGNAL_TXD_INV);
}

void flushRx() { while (Serial2.available()) Serial2.read(); }

// Started once at boot. Serial2.begin() attaches TX before the inversion
// can be set, so the line dips low for microseconds here; that's before any
// init and long before the W5 idle wait (hardware review W4).
void uartStart(unsigned long baud) {
  Serial2.begin(baud, SERIAL_8N1, K_RX_PIN, K_TX_PIN);
  setLineLow(false);
  klineBaud = baud;
  flushRx();
}

// Speed changes reprogram the running UART: no end()/begin(), so the TX pin
// is never re-attached and the line never glitches between attempts.
void setBaud(unsigned long baud) {
  uart_set_baudrate(KLINE_UART, baud);
  klineBaud = baud;
  flushRx();
}

uint32_t readTapMv(uint8_t pin) {
  uint32_t sum = 0;
  for (int i = 0; i < 8; i++) sum += analogReadMilliVolts(pin);
  return sum / 8;
}

void sampleLine() {
  battV = readTapMv(BATT_ADC_PIN) * TAP_RATIO / 1000.0f;
  kV = readTapMv(K_ADC_PIN) * TAP_RATIO / 1000.0f;
}

void logLine() {
  sampleLine();
  float ratio = battV > 0.1f ? kV / battV : 0;
  eventf("line batt=%.2fV k=%.2fV ratio=%.2f idle=%s", battV, kV, ratio,
         digitalRead(K_LEVEL_PIN) == HIGH ? "high" : "low");
}

const char *stateName() {
  switch (st) {
    case ST_IDLE: return "idle";
    case ST_BUS_IDLE: return "waiting for idle bus";
    case ST_5B_BITS: return "sending 5-baud address";
    case ST_5B_SYNC: return "waiting for sync";
    case ST_5B_KB: return "reading keywords";
    case ST_5B_W4: case ST_5B_ECHO: case ST_5B_INVADDR: return "finishing 5-baud handshake";
    case ST_FAST_LOW: case ST_FAST_HIGH: return "fast-init wake-up";
    case ST_REQ_ECHO: case ST_REQ_RESP: return "request in flight";
    case ST_SESSION: return "session open";
    case ST_GAP: return "between attempts";
  }
  return "?";
}

// ---------------------------------------------------------------------
void closeSession() {
  sessionOpen = false;
  probeCount = probeIdx = 0;
  userReqLen = 0;
}

void finishIdle() {
  setLineLow(false);
  go(ST_IDLE);
}

void nextAttemptOrDone();

void failAttempt(const char *reason) {
  addEvent(reason);
  setLineLow(false);
  flushRx();
  if (sweeping) go(ST_GAP);
  else finishIdle();
}

void startAttempt(int i) {
  attemptIdx = i;
  curMethod = attempts[i].m;
  curAddr = attempts[i].addr;
  curBaud = attempts[i].baud;
  if (curMethod == M_INIT5)
    eventf("attempt %d/%d init5 addr=0x%02X baud=%lu", i + 1, attemptCount, curAddr, curBaud);
  else
    eventf("attempt %d/%d fast addr=0x%02X", i + 1, attemptCount, curAddr);
  unsigned long need = curMethod == M_FAST ? 10400UL : curBaud;
  if (klineBaud != need) setBaud(need);
  setLineLow(false);
  idleSince = millis();
  go(ST_BUS_IDLE);
}

void nextAttemptOrDone() {
  if (sweeping && attemptIdx + 1 < attemptCount) { startAttempt(attemptIdx + 1); return; }
  if (sweeping) addEvent("sweep done: no response");
  sweeping = false;
  finishIdle();
}

void runSingle(Method m, uint8_t addr, unsigned long baud) {
  attempts[0] = {m, addr, baud};
  attemptCount = 1;
  sweeping = false;
  startAttempt(0);
}

void addAttempt(Method m, uint8_t addr, unsigned long baud) {
  if (attemptCount < MAX_ATTEMPTS) attempts[attemptCount++] = {m, addr, baud};
}

// quick: likely Toyota / OBD addresses. full: more addresses and speeds.
// scan: every 7-bit 5-baud address at 10400 (about 6 minutes).
bool buildSweep(const char *kind) {
  attemptCount = 0;
  if (strcmp(kind, "quick") == 0) {
    const uint8_t fast[] = {0x33, 0x10, 0x11, 0x13};
    for (uint8_t a : fast) addAttempt(M_FAST, a, 10400);
    const uint8_t slow[] = {0x33, 0x13, 0x10, 0x11};
    for (uint8_t a : slow) { addAttempt(M_INIT5, a, 10400); addAttempt(M_INIT5, a, 9600); }
  } else if (strcmp(kind, "full") == 0) {
    const uint8_t addrs[] = {0x33, 0x01, 0x10, 0x11, 0x12, 0x13, 0x14, 0x15, 0x16, 0x17, 0x18};
    for (uint8_t a : addrs) addAttempt(M_FAST, a, 10400);
    const unsigned long bauds[] = {10400, 9600, 4800};
    for (uint8_t a : addrs) for (unsigned long b : bauds) addAttempt(M_INIT5, a, b);
  } else if (strcmp(kind, "scan") == 0) {
    for (int a = 0; a < 0x80; a++) addAttempt(M_INIT5, (uint8_t)a, 10400);
  } else {
    return false;
  }
  return true;
}

// ---------------------------------------------------------------------
void startRequest(const uint8_t *frame, int len, Purpose p) {
  memcpy(txBuf, frame, len);
  txLen = len;
  echoIdx = 0;
  rxLen = 0;
  purpose = p;
  flushRx();
  if (p != PU_KEEPALIVE && p != PU_STARTCOMM) {
    char hex[3 * 72];
    toHex(frame, len, hex, sizeof hex);
    eventf("tx %s", hex);
  }
  for (int i = 0; i < len; i++) Serial2.write(frame[i]);
  go(ST_REQ_ECHO);
}

// Frames a service request for the open session. Refuses anything that
// isn't on the read-only allowlist (defence in depth: callers check too).
bool sendService(const uint8_t *data, int len, Purpose p) {
  if (len < 1 || !isReadOnlyService(data[0])) {
    eventf("refused %02X: not a read-only service", len ? data[0] : 0);
    return false;
  }
  uint8_t f[72];
  int n = sessProto == P_ISO9141 ? buildIso9141(f, sizeof f, data, len)
                                 : buildKwp(f, sizeof f, sessAddr, data, len, sessAddr == 0x33);
  if (!n) { addEvent("request too long"); return false; }
  startRequest(f, n, p);
  return true;
}

void openSession(Method m, Proto p, uint8_t kb1, uint8_t kb2) {
  sessionOpen = true;
  sessMethod = m;
  sessProto = p == P_NONE ? P_KWP2000 : p;
  sessAddr = curAddr;
  sessKb1 = kb1;
  sessKb2 = kb2;
  sessBaud = klineBaud;
  sweeping = false;
  fails = 0;
  lastExchange = millis();
  eventf("session open method=%s addr=0x%02X baud=%lu proto=%s kb=%02X %02X", m == M_INIT5 ? "init5" : "fast",
         sessAddr, sessBaud, protoName(sessProto), kb1, kb2);
  // Read-only first look: supported PIDs, then Toyota/KWP local data and ECU id.
  probeCount = probeIdx = 0;
  probe[0][0] = 0x01; probe[0][1] = 0x00; probeLen[0] = 2;
  probe[1][0] = 0x21; probe[1][1] = 0x01; probeLen[1] = 2;
  probe[2][0] = 0x1A; probe[2][1] = 0x80; probeLen[2] = 2;
  probeCount = sessProto == P_ISO9141 ? 1 : 3;
  go(ST_SESSION);
}

void exchangeFailed(const char *why) {
  addEvent(why);
  if (++fails >= MAX_FAILS) {
    addEvent("session lost");
    closeSession();
    finishIdle();
    return;
  }
  go(ST_SESSION);
}

void handleResponse() {
  Frame f = parse(rxBuf, rxLen);
  lastExchange = millis();
  if (purpose == PU_STARTCOMM) {
    if (f.complete && f.ok && f.dataLen >= 3 && f.data[0] == 0xC1) {
      Proto p = protoFromKeywords(f.data[1], f.data[2]);
      eventf("fast ok kb=%02X %02X proto=%s", f.data[1], f.data[2], protoName(p == P_NONE ? P_KWP2000 : p));
      openSession(M_FAST, P_KWP2000, f.data[1], f.data[2]);
    } else {
      failAttempt(rxLen ? "fast bad response" : "fast no response");
    }
    return;
  }
  if (!rxLen) { exchangeFailed("no response"); return; }
  char hex[3 * 64];
  toHex(rxBuf, rxLen < 64 ? rxLen : 64, hex, sizeof hex);
  if (purpose != PU_KEEPALIVE) eventf("rx %s", hex);
  if (!f.complete) { exchangeFailed("rx incomplete"); return; }
  if (!f.ok) { exchangeFailed("rx bad checksum"); return; }
  fails = 0;
  if (purpose != PU_KEEPALIVE) {
    toHex(f.data, f.dataLen < 64 ? f.dataLen : 64, hex, sizeof hex);
    eventf("data %s", hex);
  }
  go(ST_SESSION);
}

// ---------------------------------------------------------------------
void stepMachine(unsigned long now) {
  int c;
  switch (st) {
    case ST_IDLE:
      break;

    case ST_BUS_IDLE:  // W5: bus must be idle (high) for 300 ms before an init
      if (digitalRead(K_LEVEL_PIN) == LOW) idleSince = now;
      if (now - idleSince >= W5_IDLE_MS) {
        flushRx();
        lowChecked = false;
        if (curMethod == M_FAST) { setLineLow(true); go(ST_FAST_LOW); }
        else { t0 = now; bitIdx = 0; setLineLow(!fiveBaudBit(curAddr, 0)); go(ST_5B_BITS); }
      } else if (now - stAt >= STUCK_LOW_MS + W5_IDLE_MS) {
        failAttempt("line stuck low: pin 7 held low with our pull-up (short, transistor on, or ECU pulling)");
      }
      break;

    case ST_5B_BITS: {  // 10 bits x 200 ms, made by toggling TX inversion
      if (!lowChecked && now - t0 >= LOW_CHECK_MS) {  // start bit: is pin 7 really low?
        lowChecked = true;
        if (digitalRead(K_LEVEL_PIN) == HIGH) { failAttempt(NOT_LOW_MSG); break; }
      }
      int idx = (int)((now - t0) / BIT5_MS);
      if (idx > bitIdx && idx <= 9) {
        bitIdx = idx;
        setLineLow(!fiveBaudBit(curAddr, idx));
        if (idx == 9) flushRx();  // the low bits arrive at the UART as junk 00s
      }
      if (now - t0 >= 10 * BIT5_MS) { flushRx(); go(ST_5B_SYNC); }
      break;
    }

    case ST_5B_SYNC:
      if ((c = Serial2.read()) >= 0) {
        if (c == 0x55) { kbCount = 0; go(ST_5B_KB); }
        else {
          char b[64];
          snprintf(b, sizeof b, "init5 heard 0x%02X (not 0x55): speed mismatch?", c);
          failAttempt(b);
        }
      } else if (now - stAt > W1_MAX_MS + 20) {
        failAttempt("init5 sync timeout");
      }
      break;

    case ST_5B_KB:
      while (kbCount < 2 && (c = Serial2.read()) >= 0) kb[kbCount++] = (uint8_t)c;
      if (kbCount == 2) {
        eventf("init5 ok kb=%02X %02X proto=%s", kb[0], kb[1], protoName(protoFromKeywords(kb[0], kb[1])));
        go(ST_5B_W4);
      } else if (now - stAt > W2_MAX_MS + W3_MAX_MS) {
        char b[40];
        snprintf(b, sizeof b, "init5 keyword timeout (got %d)", kbCount);
        failAttempt(b);
      }
      break;

    case ST_5B_W4:  // wait W4, then send the inverted KB2
      if (now - stAt >= W4_MS) {
        txBuf[0] = (uint8_t)~kb[1];
        txLen = 1;
        echoIdx = 0;
        Serial2.write(txBuf[0]);
        go(ST_5B_ECHO);
      }
      break;

    case ST_5B_ECHO:
      if ((c = Serial2.read()) >= 0) {
        if (c == txBuf[0]) go(ST_5B_INVADDR);
        else {
          char b[64];
          snprintf(b, sizeof b, "echo mismatch at byte 1: sent %02X got %02X", txBuf[0], c);
          failAttempt(b);
        }
      } else if (now - stAt > ECHO_MAX_MS) {
        failAttempt(NO_ECHO_MSG);
      }
      break;

    case ST_5B_INVADDR:
      if ((c = Serial2.read()) >= 0) {
        if (c == (uint8_t)~curAddr) openSession(M_INIT5, protoFromKeywords(kb[0], kb[1]), kb[0], kb[1]);
        else {
          char b[48];
          snprintf(b, sizeof b, "init5 bad inverted address 0x%02X", c);
          failAttempt(b);
        }
      } else if (now - stAt > W4_MAX_MS) {
        failAttempt("init5 no inverted address");
      }
      break;

    case ST_FAST_LOW:
      if (!lowChecked && now - stAt >= LOW_CHECK_MS) {
        lowChecked = true;
        if (digitalRead(K_LEVEL_PIN) == HIGH) { failAttempt(NOT_LOW_MSG); break; }
      }
      if (now - stAt >= TINIL_MS) { setLineLow(false); go(ST_FAST_HIGH); }
      break;

    case ST_FAST_HIGH:
      if (now - stAt >= TWUP_MS - TINIL_MS) {
        uint8_t f[8];
        int n = buildStartComm(f, sizeof f, curAddr);
        startRequest(f, n, PU_STARTCOMM);
      }
      break;

    case ST_REQ_ECHO:
      while (echoIdx < txLen && (c = Serial2.read()) >= 0) {
        if (c != txBuf[echoIdx]) {
          char b[64];
          snprintf(b, sizeof b, "echo mismatch at byte %d: sent %02X got %02X", echoIdx + 1, txBuf[echoIdx], c);
          if (purpose == PU_STARTCOMM) failAttempt(b); else exchangeFailed(b);
          return;
        }
        echoIdx++;
      }
      if (echoIdx == txLen) { respDeadline = now + P2_MAX_MS; go(ST_REQ_RESP); }
      else if (now - stAt > ECHO_MAX_MS) {
        if (purpose == PU_STARTCOMM) failAttempt(NO_ECHO_MSG);
        else exchangeFailed(NO_ECHO_MSG);
      }
      break;

    case ST_REQ_RESP:
      while ((c = Serial2.read()) >= 0 && rxLen < (int)sizeof rxBuf) { rxBuf[rxLen++] = (uint8_t)c; rxLastAt = now; }
      if (rxLen) {
        Frame f = parse(rxBuf, rxLen);
        if (f.complete && f.ok && f.dataLen >= 3 && f.data[0] == 0x7F && f.data[2] == 0x78) {
          rxLen = 0;  // response pending: the ECU asked for more time
          respDeadline = now + P2_EXT_MS;
        } else if (f.complete || now - rxLastAt > P1_GAP_MS) {
          handleResponse();
        }
      } else if (now > respDeadline) {
        handleResponse();  // rxLen == 0 -> no response
      }
      break;

    case ST_SESSION:
      if (probeIdx < probeCount) { sendService(probe[probeIdx], probeLen[probeIdx], PU_PROBE); probeIdx++; }
      else if (userReqLen) { int n = userReqLen; userReqLen = 0; sendService(userReq, n, PU_USER); }
      else if (now - lastExchange >= P3_KEEPALIVE_MS) {
        const uint8_t tp[] = {0x01, 0x00}, kw[] = {0x3E};
        if (sessProto == P_ISO9141) sendService(tp, 2, PU_KEEPALIVE);
        else sendService(kw, 1, PU_KEEPALIVE);
      }
      break;

    case ST_GAP:
      if (now - stAt >= ATTEMPT_GAP_MS) nextAttemptOrDone();
      break;
  }
}

// ---------------------------------------------------------------------
bool busy() { return st != ST_IDLE && st != ST_SESSION; }

void printHelp() {
  Serial.println(F("commands: check, status, stop, sweep quick|full|scan, init5 <hex> [baud], fast <hex>, send <hex bytes>"));
}

const char *runCommand(const char *c) {
  if (strcmp(c, "help") == 0) { printHelp(); return "ok"; }
  if (strcmp(c, "check") == 0 || strcmp(c, "status") == 0) {
    logLine();
    eventf("state %s%s", stateName(), sessionOpen ? " (session open)" : "");
    return "ok";
  }
  if (strcmp(c, "stop") == 0) {
    sweeping = false;
    closeSession();
    finishIdle();
    flushRx();
    addEvent("stopped");
    return "ok";
  }
  if (strncmp(c, "send ", 5) == 0) {
    uint8_t d[16];
    int n = parseHex(c + 5, d, sizeof d);
    if (n < 1) { addEvent("bad hex"); return "bad hex"; }
    if (!isReadOnlyService(d[0])) { eventf("refused %02X: not a read-only service", d[0]); return "refused"; }
    if (!sessionOpen) { addEvent("no session"); return "no session"; }
    memcpy(userReq, d, n);
    userReqLen = n;
    return "queued";
  }
  if (busy()) { addEvent("busy: stop first"); return "busy"; }
  if (strncmp(c, "sweep ", 6) == 0) {
    if (!buildSweep(c + 6)) { addEvent("sweep kinds: quick, full, scan"); return "bad sweep"; }
    closeSession();
    sweeping = true;
    eventf("sweep %s: %d attempts", c + 6, attemptCount);
    startAttempt(0);
    return "ok";
  }
  if (strncmp(c, "init5 ", 6) == 0 || strncmp(c, "fast ", 5) == 0) {
    bool five = c[0] == 'i';
    const char *arg = c + (five ? 6 : 5);
    char *end;
    unsigned long a = strtoul(arg, &end, 16);
    unsigned long b = five ? strtoul(end, nullptr, 10) : 10400;
    if (a > 0xFF || end == arg) { addEvent("bad address"); return "bad address"; }
    if (!b) b = 10400;
    if (b < 1200 || b > 115200) { addEvent("bad baud"); return "bad baud"; }
    closeSession();
    runSingle(five ? M_INIT5 : M_FAST, (uint8_t)a, b);
    return "ok";
  }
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
  static char json[LOG_LINES * (LOG_LEN + 8) + 768];
  float ratio = battV > 0.1f ? kV / battV : 0;
  int p = snprintf(json, sizeof json,
                   "{\"state\":\"%s\",\"batt\":%.2f,\"k\":%.2f,\"ratio\":%.3f,\"idle\":%s,\"baud\":%lu,"
                   "\"sweeping\":%s,\"attempt\":%d,\"attempts\":%d,\"session\":%s,\"method\":\"%s\","
                   "\"addr\":%u,\"proto\":\"%s\",\"kb\":\"%02X %02X\",\"uptime\":%lu,\"log\":[",
                   stateName(), battV, kV, ratio, digitalRead(K_LEVEL_PIN) == HIGH ? "true" : "false", klineBaud,
                   sweeping ? "true" : "false", attemptIdx + 1, attemptCount, sessionOpen ? "true" : "false",
                   sessMethod == M_INIT5 ? "init5" : sessMethod == M_FAST ? "fast" : "", sessAddr,
                   protoName(sessProto), sessKb1, sessKb2, millis() / 1000);
  int n = logCount < LOG_LINES ? logCount : LOG_LINES;
  for (int i = 0; i < n && p < (int)sizeof json - LOG_LEN - 8; i++)
    p += snprintf(json + p, sizeof json - p, "%s\"%s\"", i ? "," : "", eventLog[(logCount - n + i) % LOG_LINES]);
  snprintf(json + p, sizeof json - p, "]}");
  server.send(200, "application/json", json);
}

void setupWeb() {
  uint64_t mac = ESP.getEfuseMac();
  uint32_t h = 2166136261u;
  for (int i = 0; i < 6; i++) { h ^= (uint8_t)(mac >> (8 * i)); h *= 16777619u; }
  snprintf(wifiPass, sizeof wifiPass, "kt-%08lx", (unsigned long)h);
  WiFi.mode(WIFI_AP);
  wifiUp = WiFi.softAP("KLINE-TESTER", wifiPass);
  if (!wifiUp) { Serial.println(F("wifi ap failed")); return; }
  Serial.print(F("wifi ap KLINE-TESTER pass "));
  Serial.print(wifiPass);
  Serial.println(F(" ip 192.168.4.1"));
  server.on("/", []() { server.send(200, "text/html", TESTER_PAGE); });
  server.on("/status.json", sendStatus);
  server.on("/cmd", []() {
    String c = server.arg("c");
    server.send(200, "text/plain", runCommand(c.c_str()));
  });
  server.begin();
}

void setup() {
  Serial.begin(115200);
  pinMode(K_TX_PIN, OUTPUT);
  digitalWrite(K_TX_PIN, LOW);  // NPN off until the UART owns the pin
  pinMode(K_LEVEL_PIN, INPUT);
  analogSetPinAttenuation(K_ADC_PIN, ADC_11db);
  analogSetPinAttenuation(BATT_ADC_PIN, ADC_11db);
  uartStart(DEFAULT_BAUD);
  enableLoopWDT();  // a hung sketch resets instead of holding the line low
  Serial.println(F("kline_tester boot ok"));
  setupWeb();
  printHelp();
}

void loop() {
  unsigned long now = millis();
  if (now - lastSample >= SAMPLE_MS || lastSample == 0) { lastSample = now ? now : 1; sampleLine(); }
  stepMachine(now);
  readSerialCommands();
  if (wifiUp) server.handleClient();
}
