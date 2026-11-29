// =====================================================================
//  kline_sniff.h -- pure logic for kline_listener (no Arduino I/O here)
// ---------------------------------------------------------------------
//  Everything in this file takes plain numbers (millivolts, line levels,
//  millisecond timestamps, bytes) so the host tests can drive it with
//  synthetic inputs. The sketch does the pin / ADC / UART reads.
//
//  LineState      pin 7 (K-line) judged against pin 16 (battery)
//  FiveBaudDecoder decodes a 5-baud wake-up (ISO 9141 / KWP2000 slow init)
//                  from line levels sampled every loop
//  WakeupDetector  spots the 25 ms low pulse of a KWP2000 fast init
//  FrameGrouper    groups UART bytes into frames by the gap between them
// =====================================================================
#pragma once
#include <stdint.h>
#include <stdio.h>

namespace ksniff {

// ---- Divider maths --------------------------------------------------
// Volts at the OBD pin from the millivolts the ESP32 measured at the tap.
// ratio = (Rtop + Rbottom) / Rbottom, e.g. 1M/100k -> 11.0
inline float tapToVolts(uint32_t tapMv, float ratio) { return tapMv * ratio / 1000.0f; }

// ---- Line verdict ---------------------------------------------------
enum LineState : uint8_t { LS_UNKNOWN = 0, LS_NO_BATTERY, LS_LOW, LS_MID, LS_PULLED_UP };

const float MIN_BATTERY_V = 8.0f;   // below this pin 16 isn't really powered
const float PULLED_UP_RATIO = 0.70f; // pin 7 >= 70 % of battery: something pulls it up
const float LOW_RATIO = 0.20f;       // pin 7 <= 20 % of battery: low (ISO 9141 "0")

inline LineState classify(float battV, float kV) {
  if (!(battV >= MIN_BATTERY_V)) return LS_NO_BATTERY;  // also catches NaN
  float r = kV / battV;
  if (r >= PULLED_UP_RATIO) return LS_PULLED_UP;
  if (r <= LOW_RATIO) return LS_LOW;
  return LS_MID;
}

inline const char *stateName(LineState s) {
  switch (s) {
    case LS_NO_BATTERY: return "no_battery";
    case LS_LOW: return "low";
    case LS_MID: return "mid";
    case LS_PULLED_UP: return "pulled_up";
    default: return "unknown";
  }
}

// One-line explanation shown on serial and the web page. Deliberately never
// says "not connected": on ISO 9141 the TESTER supplies the pull-up, so an
// idle ECU line can read low even when it is wired.
inline const char *stateHelp(LineState s) {
  switch (s) {
    case LS_NO_BATTERY: return "pin 16 below 8 V: probe not powered from the car (check plug / ignition)";
    case LS_LOW: return "pin 7 low: inconclusive (the tester normally supplies the pull-up); try kline_tester";
    case LS_MID: return "pin 7 part-way up: weak pull-up loaded by the probe, or the line is being driven";
    case LS_PULLED_UP: return "pin 7 held near battery: something on the K-line pulls it up (ECU present)";
    default: return "measuring";
  }
}

// ---- 5-baud wake-up decoder ----------------------------------------
// A 5-baud init is one byte at 5 bit/s: start bit (low), 8 data bits LSB
// first, stop bit (high); 200 ms per bit, 2 s in all. The line must have
// been idle high for at least IDLE_MS before the falling edge (ISO W0 /
// W5 is >= 300 ms; we accept 250 to allow for sampling jitter).
// feed() is called every loop with the current line level (1 = high).
// It samples at the middle of each bit, so loop jitter of tens of ms is fine.
struct FiveBaudDecoder {
  static const unsigned long BIT_MS = 200;
  static const unsigned long IDLE_MS = 250;

  bool active = false;     // inside a candidate byte
  int bit = 0;             // next bit index to sample (0 = start ... 9 = stop)
  unsigned long t0 = 0;    // falling edge time
  unsigned long highSince = 0;
  bool lastLevel = false;
  bool haveLast = false;
  uint8_t value = 0;

  // Returns -1 normally, or 0..255 when a full byte with a valid start and
  // stop bit was decoded (the address). -2 = framing error (start/stop bad).
  int feed(bool level, unsigned long nowMs) {
    if (!haveLast) { haveLast = true; lastLevel = level; highSince = nowMs; }
    int result = -1;
    if (!active) {
      if (lastLevel && !level && nowMs - highSince >= IDLE_MS) {  // falling edge after idle
        active = true; bit = 0; t0 = nowMs; value = 0;
      }
    } else {
      unsigned long sampleAt = t0 + BIT_MS / 2 + (unsigned long)bit * BIT_MS;
      if (nowMs >= sampleAt) {
        if (bit == 0) {
          if (level) { active = false; }  // glitch / UART byte, not a 200 ms start bit
          else bit++;
        } else if (bit <= 8) {
          if (level) value |= (uint8_t)(1u << (bit - 1));
          bit++;
        } else {  // stop bit
          active = false;
          result = level ? value : -2;
        }
      }
    }
    if (level && !lastLevel) highSince = nowMs;
    lastLevel = level;
    return result;
  }

  bool busy() const { return active; }
};

// ---- Fast-init wake-up pulse ----------------------------------------
// KWP2000 fast init: line low for 25 +-1 ms, then high 25 ms, then the
// StartCommunication request at 10400 baud. We report any low pulse of
// 20..30 ms that follows >= 250 ms of idle high (tolerant of loop jitter).
struct WakeupDetector {
  static const unsigned long MIN_LOW_MS = 20, MAX_LOW_MS = 30, IDLE_MS = 250;
  bool lastLevel = true, haveLast = false;
  unsigned long fellAt = 0, roseAt = 0;
  bool idleBeforeFall = false;

  // Returns the low-pulse width in ms when a wake-up pulse just ended, else 0.
  unsigned long feed(bool level, unsigned long nowMs) {
    if (!haveLast) { haveLast = true; lastLevel = level; roseAt = nowMs; }
    unsigned long hit = 0;
    if (lastLevel && !level) { fellAt = nowMs; idleBeforeFall = (nowMs - roseAt) >= IDLE_MS; }
    if (!lastLevel && level) {
      unsigned long w = nowMs - fellAt;
      if (idleBeforeFall && w >= MIN_LOW_MS && w <= MAX_LOW_MS) hit = w;
      roseAt = nowMs;
    }
    lastLevel = level;
    return hit;
  }
};

// ---- Frame grouping --------------------------------------------------
// K-line frames are separated by >= 25 ms (P2/P3); bytes inside a frame are
// <= 20 ms apart (P1/P4). A gap of GAP_MS closes the current frame.
struct FrameGrouper {
  static const int MAX = 64;
  static const unsigned long GAP_MS = 15;
  uint8_t buf[MAX];
  int len = 0;
  unsigned long lastByteAt = 0;

  void add(uint8_t b, unsigned long nowMs) {
    if (len < MAX) buf[len++] = b;
    lastByteAt = nowMs;
  }
  // True when a frame is complete (gap elapsed or buffer full).
  bool ready(unsigned long nowMs) const {
    return len > 0 && (len >= MAX || nowMs - lastByteAt >= GAP_MS);
  }
  void clear() { len = 0; }
};

// "55 08 08" -> out (needs 3*len chars + 1)
inline void toHex(const uint8_t *b, int len, char *out, int outSize) {
  int p = 0;
  for (int i = 0; i < len && p + 3 < outSize; i++)
    p += snprintf(out + p, outSize - p, i ? " %02X" : "%02X", b[i]);
  if (p < outSize) out[p] = 0;
}

// Baud rates the listener accepts (K-line is 10400; Toyota tools report 9600).
inline bool validBaud(unsigned long b) { return b >= 1200 && b <= 115200; }

}  // namespace ksniff
