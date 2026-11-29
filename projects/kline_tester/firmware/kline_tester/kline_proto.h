// =====================================================================
//  kline_proto.h -- pure K-line protocol logic for kline_tester
// ---------------------------------------------------------------------
//  No Arduino I/O here: frames, checksums, 5-baud bit patterns, keyword
//  decoding and the read-only service allowlist. The host tests drive
//  these directly with synthetic bytes.
//
//  ISO 9141-2  : 5-baud init, keywords 08 08 or 94 94, frames
//                68 6A F1 <data> <cs>  (functional OBD request)
//  ISO 14230-4 : KWP2000. 5-baud or fast init. Frames
//                <fmt> <tgt> <src> [len] <data> <cs>, fmt = 0x80 | len
//                (physical) or 0xC0 | len (functional); len 0 means a
//                separate length byte follows the source.
//  Checksum    : 8-bit sum of every byte before it.
// =====================================================================
#pragma once
#include <stdint.h>
#include <stdio.h>
#include <string.h>

namespace kline {

const uint8_t TESTER_ADDR = 0xF1;

// ---- Timing (ISO 9141-2 / ISO 14230-2), ms --------------------------
const unsigned long W5_IDLE_MS = 300;       // bus idle before any init
const unsigned long BIT5_MS = 200;          // one bit at 5 baud
const unsigned long W1_MAX_MS = 300;        // address end -> sync 0x55
const unsigned long W2_MAX_MS = 50;         // sync -> KB1 (spec 20; Toyota slack)
const unsigned long W3_MAX_MS = 50;         // KB1 -> KB2 (spec 20; slack)
const unsigned long W4_MS = 30;             // KB2 -> tester's inverted KB2 (25..50)
const unsigned long W4_MAX_MS = 60;         // inverted KB2 -> ECU's inverted address
const unsigned long TINIL_MS = 25;          // fast init: low
const unsigned long TWUP_MS = 50;           // fast init: whole wake-up pattern
const unsigned long P2_MAX_MS = 50;         // request end -> response start (normal)
const unsigned long P2_EXT_MS = 5000;       // after 7F xx 78 (response pending)
const unsigned long P1_GAP_MS = 20;         // max gap inside one ECU frame
const unsigned long P3_KEEPALIVE_MS = 2000; // send tester-present when idle (P3max 5 s)

// ---- Checksum ---------------------------------------------------------
inline uint8_t checksum(const uint8_t *b, int len) {
  uint8_t s = 0;
  for (int i = 0; i < len; i++) s = (uint8_t)(s + b[i]);
  return s;
}

// ---- Frames -----------------------------------------------------------
// KWP2000 request. Returns the frame length, or 0 if data is too long.
inline int buildKwp(uint8_t *out, int outSize, uint8_t target, const uint8_t *data, int len,
                    bool functional = false) {
  if (len < 1 || len > 63 || outSize < len + 4) return 0;
  out[0] = (uint8_t)((functional ? 0xC0 : 0x80) | len);
  out[1] = target;
  out[2] = TESTER_ADDR;
  memcpy(out + 3, data, len);
  out[3 + len] = checksum(out, 3 + len);
  return len + 4;
}

// ISO 9141-2 functional OBD request: 68 6A F1 <data> <cs>.
inline int buildIso9141(uint8_t *out, int outSize, const uint8_t *data, int len) {
  if (len < 1 || len > 7 || outSize < len + 4) return 0;
  out[0] = 0x68; out[1] = 0x6A; out[2] = TESTER_ADDR;
  memcpy(out + 3, data, len);
  out[3 + len] = checksum(out, 3 + len);
  return len + 4;
}

// StartCommunication for fast init: physical 81 <tgt> F1 81 <cs>, or
// functional C1 33 F1 81 66 when target is 0x33.
inline int buildStartComm(uint8_t *out, int outSize, uint8_t target) {
  const uint8_t sc = 0x81;
  return buildKwp(out, outSize, target, &sc, 1, target == 0x33);
}

struct Frame {
  bool ok = false;        // header and checksum valid
  bool complete = false;  // enough bytes for the declared length
  int total = 0;          // bytes the full frame occupies (incl. checksum)
  uint8_t target = 0, source = 0;
  const uint8_t *data = nullptr;
  int dataLen = 0;
};

// Parse an ECU response. Handles KWP2000 (fmt 0x80/0xC0 with length in fmt
// or a separate length byte) and ISO 9141-2 (48 6B <src> ...: no length,
// the whole buffer minus the checksum is data).
inline Frame parse(const uint8_t *b, int len) {
  Frame f;
  if (len < 4) return f;
  if (b[0] == 0x48 && b[1] == 0x6B) {  // ISO 9141-2 response
    f.complete = true; f.total = len;
    f.target = b[1]; f.source = b[2];
    f.data = b + 3; f.dataLen = len - 4;
    f.ok = checksum(b, len - 1) == b[len - 1] && f.dataLen > 0;
    return f;
  }
  if ((b[0] & 0x80) == 0) return f;  // not a KWP header
  int dl = b[0] & 0x3F, hdr = 3;
  if (dl == 0) { dl = b[3]; hdr = 4; }
  f.total = hdr + dl + 1;
  if (len < f.total) return f;
  f.complete = true;
  f.target = b[1]; f.source = b[2];
  f.data = b + hdr; f.dataLen = dl;
  f.ok = dl > 0 && checksum(b, f.total - 1) == b[f.total - 1];
  return f;
}

// ---- 5-baud wake-up -------------------------------------------------------
// Line level of bit i (0 = start ... 9 = stop) for an address byte sent
// 8N1, LSB first. true = line high (idle / recessive), false = low.
inline bool fiveBaudBit(uint8_t addr, int i) {
  if (i <= 0) return false;
  if (i >= 9) return true;
  return (addr >> (i - 1)) & 1;
}

// ---- Keywords ---------------------------------------------------------------
enum Proto : uint8_t { P_NONE = 0, P_ISO9141, P_KWP2000 };

// ISO 9141-2: 08 08 or 94 94. KWP2000: KB2 = 0x8F (KB1 usually E9/6B/6D/EF).
inline Proto protoFromKeywords(uint8_t kb1, uint8_t kb2) {
  if ((kb1 == 0x08 && kb2 == 0x08) || (kb1 == 0x94 && kb2 == 0x94)) return P_ISO9141;
  if (kb2 == 0x8F) return P_KWP2000;
  return P_NONE;
}

inline const char *protoName(Proto p) {
  return p == P_ISO9141 ? "iso9141" : p == P_KWP2000 ? "kwp2000" : "unknown";
}

// ---- Read-only allowlist --------------------------------------------------
// Only services that read. Everything else (04 clear codes, 14 clear
// diagnostic info, 10 session, 11 ECU reset, 27 security, 2E/3B write,
// 2F/30 actuate, 31 routine, 34-37 download/upload ...) is refused before
// it reaches the wire.
inline bool isReadOnlyService(uint8_t sid) {
  switch (sid) {
    case 0x01:  // OBD current data
    case 0x02:  // OBD freeze frame
    case 0x03:  // OBD stored DTCs
    case 0x05:  // OBD O2 sensor test results
    case 0x06:  // OBD on-board monitoring results
    case 0x07:  // OBD pending DTCs
    case 0x09:  // OBD vehicle information
    case 0x0A:  // OBD permanent DTCs
    case 0x13:  // KWP readDiagnosticTroubleCodes
    case 0x17:  // KWP readStatusOfDiagnosticTroubleCodes
    case 0x18:  // KWP readDiagnosticTroubleCodesByStatus
    case 0x1A:  // KWP readEcuIdentification
    case 0x21:  // KWP readDataByLocalIdentifier
    case 0x22:  // KWP readDataByCommonIdentifier
    case 0x3E:  // testerPresent (keep-alive)
    case 0x81:  // startCommunication
    case 0x82:  // stopCommunication
      return true;
    default:
      return false;
  }
}

// Parse "21 01" / "2101" into bytes. Returns count, or -1 on bad input.
inline int parseHex(const char *s, uint8_t *out, int outSize) {
  int n = 0, nib = -1;
  for (; *s; s++) {
    char c = *s;
    int v;
    if (c >= '0' && c <= '9') v = c - '0';
    else if (c >= 'a' && c <= 'f') v = c - 'a' + 10;
    else if (c >= 'A' && c <= 'F') v = c - 'A' + 10;
    else if (c == ' ' || c == ',' || c == ':') { if (nib >= 0) return -1; continue; }
    else return -1;
    if (nib < 0) nib = v;
    else {
      if (n >= outSize) return -1;
      out[n++] = (uint8_t)((nib << 4) | v);
      nib = -1;
    }
  }
  return nib >= 0 ? -1 : n;
}

inline void toHex(const uint8_t *b, int len, char *out, int outSize) {
  int p = 0;
  if (outSize > 0) out[0] = 0;
  for (int i = 0; i < len && p + 3 < outSize; i++)
    p += snprintf(out + p, outSize - p, i ? " %02X" : "%02X", b[i]);
}

}  // namespace kline
