// =====================================================================
//  nmea.h  --  minimal NMEA 0183 parser for the NEO-6M (ADR 0014)
// ---------------------------------------------------------------------
//  Feed one byte at a time with nmeaFeed(). A sentence is accepted only
//  with a valid *HH checksum. Talkers GP and GN; sentences RMC, GGA, GSA
//  and GSV (GSV also from GL = GLONASS). Other good-checksum sentences
//  (VTG, GLL, TXT, ...) count as good data but are not decoded.
//  GSV (satellites in view) is multi-part: total, msg no, sats in view, then
//  up to 4 x PRN/elev/azim/SNR (empty SNR = not heard; empty PRN = slot
//  skipped; one trailing NMEA 4.1 signal-ID field tolerated). A group is
//  assembled in a pending table and becomes the satellite table (per talker
//  system: GP/GN = 0, GL = 1, merged on read) only when its last part
//  arrives in sequence. A missing / out-of-order part or a malformed part
//  drops the pending group (gsvDropped / malformed) and leaves the table.
//  GSA: fix mode (1/2/3) and up to 12 PRNs used in the fix. A malformed GSA
//  clears both (mode unknown, no used PRNs): never a stale "used" list.
//  The parser has no clock: call nmeaSatTick(p, nowMs) from the loop; a
//  system's table / the GSA is cleared NMEA_SAT_STALE_MS after its last
//  complete GSV group / GSA. With GNGSA (one per system per epoch) the
//  last GSA wins; the NEO-6M sends one GPGSA.
//  Robust to: garbage between sentences, split sentences (any '$' restarts),
//  missing/bad checksum (counted, rejected), overlong lines (dropped until
//  the next '$'), empty fields (",,"). A GGA with the wrong field count is
//  counted as malformed and decoded as no fix (quality 0, sats 0). An RMC
//  with fewer than 10 fields is counted as malformed and returned as
//  NMEA_OTHER (not decoded, so it cannot refresh a fix).
//  Absurd values are treated as unknown (NAN / no position): |lat| > 90,
//  |lon| > 180, speed > 1000 kn, course outside 0..360, UTC outside
//  0..235960, alt outside -1000..20000 m, HDOP > 99.99, sats outside 0..99.
//  Pure logic: no Arduino calls, no globals. Safe to include twice.
// =====================================================================
#pragma once
#include <math.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#define NMEA_MAX_LEN     100   // bytes between '$' and end of line (spec max 82)
#define NMEA_MAX_FIELDS  24
#define NMEA_KNOTS_TO_KMH 1.852
#define NMEA_RMC_MIN_FIELDS 10   // GPRMC + time..date
#define NMEA_MAX_KNOTS   1000.0f
#define NMEA_ALT_MIN_M   -1000.0f
#define NMEA_ALT_MAX_M   20000.0f
#define NMEA_HDOP_MAX    99.99f
#define NMEA_SATS_MAX    99
#define NMEA_SAT_MAX     24    // satellite table entries (all systems)
#define NMEA_SAT_SYS     2     // 0 = GPS (GP/GN talker), 1 = GLONASS (GL)
#define NMEA_GSA_USED_MAX 12
#define NMEA_GSV_MAX_MSGS 9
#define NMEA_SAT_STALE_MS 5000UL  // table / GSA cleared this long after the last one
#define NMEA_GSA_FIELDS  18    // GPGSA + 17 (NMEA 4.1 adds a system ID: 19)

enum NmeaSentence : uint8_t { NMEA_NONE = 0, NMEA_RMC, NMEA_GGA, NMEA_OTHER, NMEA_GSV, NMEA_GSA };

struct NmeaSat {
  uint8_t prn = 0;    // 1..255
  int8_t elev = -1;   // deg 0..90, -1 = unknown
  int16_t azim = -1;  // deg 0..359, -1 = unknown
  int8_t snr = 0;     // dB-Hz 1..99, 0 = in view but not heard (empty field)
  uint8_t sys = 0;    // 0 = GPS (GP/GN), 1 = GLONASS (GL)
};

struct NmeaData {
  // RMC
  bool rmcActive = false;  // status 'A'
  bool posValid = false;   // lat/lon fields present in the last RMC
  double lat = NAN, lon = NAN;  // degrees, +N / +E
  float kmh = NAN;         // speed over ground
  float courseDeg = NAN;   // true course
  long utcHms = -1;        // hhmmss (integer), -1 = unknown
  long dateDmy = -1;       // ddmmyy, -1 = unknown
  // GGA
  int quality = 0;         // 0 = no fix, 1 = GPS, 2 = DGPS, ...
  int sats = 0;            // satellites used
  float hdop = NAN;
  float altM = NAN;
  bool ggaSeen = false;
  // GSV: satellite table (complete groups only), any order; sys tags each entry
  NmeaSat sat[NMEA_SAT_MAX];
  uint8_t satN = 0;
  uint8_t satView[NMEA_SAT_SYS] = {0, 0};  // "sats in view" field of the last complete group
  bool satValid[NMEA_SAT_SYS] = {false, false};
  unsigned long satGen = 0;   // +1 per committed GSV group
  // GSA
  int gsaMode = 0;            // 1 = no fix, 2 = 2D, 3 = 3D, 0 = unknown / none / expired
  uint8_t gsaUsed[NMEA_GSA_USED_MAX];
  uint8_t gsaUsedN = 0;
  unsigned long gsaGen = 0;   // +1 per decoded GSA
};

// GSV group being assembled (not visible until committed).
struct NmeaGsvPending {
  bool active = false;
  uint8_t sys = 0, total = 0, next = 0, view = 0;
  uint8_t n = 0;
  NmeaSat sat[NMEA_SAT_MAX];
};

// nmeaSatTick() bookkeeping.
struct NmeaSatClock {
  unsigned long satGen[NMEA_SAT_SYS] = {0, 0};  // satGen seen at the last stamp, per system
  unsigned long satMs[NMEA_SAT_SYS] = {0, 0};
  unsigned long gsaGen = 0, gsaMs = 0;
};

struct NmeaParser {
  char buf[NMEA_MAX_LEN + 1];
  uint8_t len = 0;
  bool inSentence = false;
  // counters
  unsigned long good = 0;         // checksum OK (any sentence type)
  unsigned long badChecksum = 0;  // wrong or missing *HH
  unsigned long overflow = 0;     // line longer than NMEA_MAX_LEN
  unsigned long malformed = 0;    // good checksum but wrong field count (GGA: no fix; RMC: ignored)
  unsigned long rmcCount = 0, ggaCount = 0;
  unsigned long gsvCount = 0;     // GSV parts accepted (good format)
  unsigned long gsaCount = 0;     // GSA sentences decoded
  unsigned long gsvDropped = 0;   // pending GSV groups dropped (missing / out-of-order part)
  NmeaData data;
  NmeaGsvPending gsv;
  NmeaSatClock clk;
  unsigned long sysGen[NMEA_SAT_SYS] = {0, 0};  // satGen per system
};

// ---- helpers ----
inline int nmeaHex(char c) {
  if (c >= '0' && c <= '9') return c - '0';
  if (c >= 'A' && c <= 'F') return c - 'A' + 10;
  if (c >= 'a' && c <= 'f') return c - 'a' + 10;
  return -1;
}

// "ddmm.mmmm" / "dddmm.mmmm" + hemisphere -> signed degrees. NAN if empty/bad.
inline double nmeaCoord(const char *v, const char *hemi) {
  if (!v || !*v || !hemi || !*hemi) return NAN;
  char *end = nullptr;
  double raw = strtod(v, &end);
  if (end == v || raw < 0) return NAN;
  double deg = floor(raw / 100.0);
  double minutes = raw - deg * 100.0;
  if (minutes >= 60.0) return NAN;
  double d = deg + minutes / 60.0;
  bool lat = (*hemi == 'N' || *hemi == 'S');
  if (*hemi == 'S' || *hemi == 'W') d = -d;
  else if (*hemi != 'N' && *hemi != 'E') return NAN;
  if (fabs(d) > (lat ? 90.0 : 180.0)) return NAN;
  return d;
}

inline float nmeaFloat(const char *v) {
  if (!v || !*v) return NAN;
  char *end = nullptr;
  double x = strtod(v, &end);
  if (end == v || !(x > -1e30 && x < 1e30)) return NAN;
  return (float)x;
}

// NAN unless lo <= x <= hi.
inline float nmeaRange(float x, float lo, float hi) { return (x >= lo && x <= hi) ? x : NAN; }

inline long nmeaInt(const char *v, long dflt) {
  if (!v || !*v) return dflt;
  char *end = nullptr;
  long x = strtol(v, &end, 10);
  return end == v ? dflt : x;
}

// Splits buf in place at ','. Returns field count. f[0] is the address ("GPRMC").
inline int nmeaSplit(char *s, char **f, int maxFields) {
  int n = 0;
  f[n++] = s;
  for (char *p = s; *p && n < maxFields; p++) {
    if (*p == ',') { *p = 0; f[n++] = p + 1; }
  }
  return n;
}

// Returns false (nothing decoded) when there are too few fields.
inline bool nmeaDecodeRmc(NmeaData &d, char **f, int n) {
  // 0 GPRMC,1 time,2 status,3 lat,4 N/S,5 lon,6 E/W,7 knots,8 course,9 date
  if (n < NMEA_RMC_MIN_FIELDS) return false;
  float t = nmeaRange(nmeaFloat(f[1]), 0.0f, 235960.99f);
  if (!isnan(t)) d.utcHms = (long)t;
  d.rmcActive = (f[2][0] == 'A');
  double la = nmeaCoord(f[3], f[4]);
  double lo = nmeaCoord(f[5], f[6]);
  d.posValid = !isnan(la) && !isnan(lo);
  d.lat = la;
  d.lon = lo;
  float kn = nmeaRange(nmeaFloat(f[7]), 0.0f, NMEA_MAX_KNOTS);
  d.kmh = isnan(kn) ? NAN : (float)(kn * NMEA_KNOTS_TO_KMH);
  d.courseDeg = nmeaRange(nmeaFloat(f[8]), 0.0f, 360.0f);
  d.dateDmy = nmeaInt(f[9], -1);
  return true;
}

#define NMEA_GGA_FIELDS 15  // GPGGA + 14 data fields

// Returns false when the field count is wrong (fields would be shifted).
// A malformed GGA is decoded as "no fix" (fail safe), never as stale/fake values.
inline bool nmeaDecodeGga(NmeaData &d, char **f, int n) {
  // 0 GPGGA,1 time,2 lat,3 N/S,4 lon,5 E/W,6 quality,7 sats,8 hdop,9 alt,10 M
  d.ggaSeen = true;
  if (n != NMEA_GGA_FIELDS) {
    d.quality = 0;
    d.sats = 0;
    d.hdop = NAN;
    d.altM = NAN;
    return false;
  }
  long q = nmeaInt(f[6], 0), sv = nmeaInt(f[7], 0);
  d.quality = (q >= 0 && q <= 9) ? (int)q : 0;
  d.sats = (sv >= 0 && sv <= NMEA_SATS_MAX) ? (int)sv : 0;
  d.hdop = nmeaRange(nmeaFloat(f[8]), 0.0f, NMEA_HDOP_MAX);
  d.altM = nmeaRange(nmeaFloat(f[9]), NMEA_ALT_MIN_M, NMEA_ALT_MAX_M);
  return true;
}

// Integer field in lo..hi; `empty` when the field is empty; -2 when bad.
inline long nmeaIntField(const char *v, long lo, long hi, long empty) {
  if (!v || !*v) return empty;
  char *end = nullptr;
  long x = strtol(v, &end, 10);
  if (end == v || *end || x < lo || x > hi) return -2;
  return x;
}

inline void nmeaSatsClear(NmeaData &d, uint8_t sys) {
  uint8_t k = 0;
  for (uint8_t i = 0; i < d.satN; i++)
    if (d.sat[i].sys != sys) d.sat[k++] = d.sat[i];
  d.satN = k;
  d.satView[sys] = 0;
  d.satValid[sys] = false;
}

inline void nmeaGsaClear(NmeaData &d) {
  d.gsaMode = 0;
  d.gsaUsedN = 0;
}

// The pending group becomes system `sys`'s part of the table.
inline void nmeaGsvCommit(NmeaParser &p) {
  NmeaData &d = p.data;
  uint8_t sys = p.gsv.sys;
  nmeaSatsClear(d, sys);
  for (uint8_t i = 0; i < p.gsv.n && d.satN < NMEA_SAT_MAX; i++) d.sat[d.satN++] = p.gsv.sat[i];
  d.satView[sys] = p.gsv.view;
  d.satValid[sys] = true;
  d.satGen++;
  p.sysGen[sys]++;
  p.gsv.active = false;
}

// 0 GPGSV,1 total,2 msg no,3 in view,{4+4i prn,elev,azim,snr} x k (k <= 4)[, signal id]
// Returns false when malformed (pending group dropped).
inline bool nmeaDecodeGsv(NmeaParser &p, uint8_t sys, char **f, int n) {
  NmeaGsvPending &g = p.gsv;
  int k = (n - 4) / 4, extra = (n - 4) % 4;
  long total = nmeaIntField(n > 1 ? f[1] : nullptr, 1, NMEA_GSV_MAX_MSGS, -2);
  long no = nmeaIntField(n > 2 ? f[2] : nullptr, 1, NMEA_GSV_MAX_MSGS, -2);
  long view = nmeaIntField(n > 3 ? f[3] : nullptr, 0, NMEA_SATS_MAX, -2);
  if (n < 4 || k > 4 || extra > 1 || total < 0 || no < 0 || view < 0 || no > total) {
    if (g.active) { g.active = false; p.gsvDropped++; }
    return false;
  }
  NmeaSat part[4];
  int m = 0;
  for (int i = 0; i < k; i++) {
    char **q = f + 4 + 4 * i;
    long prn = nmeaIntField(q[0], 1, 255, 0);
    long el = nmeaIntField(q[1], 0, 90, -1);
    long az = nmeaIntField(q[2], 0, 359, -1);
    long snr = nmeaIntField(q[3], 0, 99, 0);
    if (prn < 0 || el < -1 || az < -1 || snr < 0) {  // bad number in a field
      if (g.active) { g.active = false; p.gsvDropped++; }
      return false;
    }
    if (prn == 0) continue;  // empty slot
    part[m].prn = (uint8_t)prn;
    part[m].elev = (int8_t)el;
    part[m].azim = (int16_t)az;
    part[m].snr = (int8_t)snr;
    part[m].sys = sys;
    m++;
  }
  if (no == 1) {
    if (g.active) p.gsvDropped++;  // the previous group never finished
    g.active = true;
    g.sys = sys;
    g.total = (uint8_t)total;
    g.view = (uint8_t)view;
    g.next = 1;
    g.n = 0;
  } else if (!g.active || g.sys != sys || g.total != total || g.next != no) {
    if (g.active) { g.active = false; p.gsvDropped++; }  // gap / out of order / other system
    return true;  // well-formed, just not usable
  }
  for (int i = 0; i < m && g.n < NMEA_SAT_MAX; i++) g.sat[g.n++] = part[i];
  g.next++;
  if (no == total) nmeaGsvCommit(p);
  return true;
}

// 0 GPGSA,1 A/M,2 mode 1/2/3,3..14 used PRNs,15 PDOP,16 HDOP,17 VDOP[,18 system id]
inline bool nmeaDecodeGsa(NmeaData &d, char **f, int n) {
  nmeaGsaClear(d);
  if (n != NMEA_GSA_FIELDS && n != NMEA_GSA_FIELDS + 1) return false;
  long mode = nmeaIntField(f[2], 1, 3, 0);
  uint8_t used[NMEA_GSA_USED_MAX], un = 0;
  for (int i = 3; i < 15; i++) {
    long prn = nmeaIntField(f[i], 1, 255, 0);
    if (prn < 0) return false;
    if (prn > 0) used[un++] = (uint8_t)prn;
  }
  d.gsaMode = mode < 0 ? 0 : (int)mode;
  memcpy(d.gsaUsed, used, un);
  d.gsaUsedN = un;
  d.gsaGen++;
  return true;
}

inline bool nmeaGsaUses(const NmeaData &d, uint8_t prn) {
  for (uint8_t i = 0; i < d.gsaUsedN; i++)
    if (d.gsaUsed[i] == prn) return true;
  return false;
}

// Call from the loop with the current time. Clears a system's table / the GSA
// once nothing new has completed for NMEA_SAT_STALE_MS. Returns true if it cleared something.
inline bool nmeaSatTick(NmeaParser &p, unsigned long nowMs) {
  NmeaSatClock &c = p.clk;
  NmeaData &d = p.data;
  bool cleared = false;
  for (uint8_t s = 0; s < NMEA_SAT_SYS; s++) {
    if (p.sysGen[s] != c.satGen[s]) { c.satGen[s] = p.sysGen[s]; c.satMs[s] = nowMs; }
    else if (d.satValid[s] && nowMs - c.satMs[s] > NMEA_SAT_STALE_MS) { nmeaSatsClear(d, s); cleared = true; }
  }
  if (d.gsaGen != c.gsaGen) { c.gsaGen = d.gsaGen; c.gsaMs = nowMs; }
  else if ((d.gsaMode || d.gsaUsedN) && nowMs - c.gsaMs > NMEA_SAT_STALE_MS) { nmeaGsaClear(d); cleared = true; }
  return cleared;
}

// Checks and decodes buf ("GPRMC,...*HH", no '$'). Returns the sentence type,
// NMEA_NONE when rejected.
inline NmeaSentence nmeaProcess(NmeaParser &p) {
  char *star = strchr(p.buf, '*');
  if (!star || nmeaHex(star[1]) < 0 || nmeaHex(star[2]) < 0) { p.badChecksum++; return NMEA_NONE; }
  uint8_t want = (uint8_t)(nmeaHex(star[1]) * 16 + nmeaHex(star[2]));
  uint8_t cs = 0;
  for (char *c = p.buf; c < star; c++) cs ^= (uint8_t)*c;
  if (cs != want) { p.badChecksum++; return NMEA_NONE; }
  p.good++;
  *star = 0;

  char *f[NMEA_MAX_FIELDS];
  int n = nmeaSplit(p.buf, f, NMEA_MAX_FIELDS);
  const char *addr = f[0];
  if (strlen(addr) != 5) return NMEA_OTHER;
  if (addr[0] == 'G' && addr[1] == 'L' && strcmp(addr + 2, "GSV") == 0) {  // GLONASS: GSV only
    if (!nmeaDecodeGsv(p, 1, f, n)) { p.malformed++; return NMEA_OTHER; }
    p.gsvCount++;
    return NMEA_GSV;
  }
  bool talkerOk = (addr[0] == 'G' && (addr[1] == 'P' || addr[1] == 'N'));
  if (!talkerOk) return NMEA_OTHER;
  if (strcmp(addr + 2, "GSV") == 0) {
    if (!nmeaDecodeGsv(p, 0, f, n)) { p.malformed++; return NMEA_OTHER; }
    p.gsvCount++;
    return NMEA_GSV;
  }
  if (strcmp(addr + 2, "GSA") == 0) {
    if (!nmeaDecodeGsa(p.data, f, n)) { p.malformed++; return NMEA_OTHER; }
    p.gsaCount++;
    return NMEA_GSA;
  }
  if (strcmp(addr + 2, "RMC") == 0) {
    if (!nmeaDecodeRmc(p.data, f, n)) { p.malformed++; return NMEA_OTHER; }
    p.rmcCount++;
    return NMEA_RMC;
  }
  if (strcmp(addr + 2, "GGA") == 0) {
    if (!nmeaDecodeGga(p.data, f, n)) p.malformed++;
    p.ggaCount++;
    return NMEA_GGA;
  }
  return NMEA_OTHER;
}

// Feed one byte. Returns the type of a sentence completed by this byte
// (NMEA_RMC / NMEA_GGA / NMEA_GSV / NMEA_GSA / NMEA_OTHER), or NMEA_NONE.
inline NmeaSentence nmeaFeed(NmeaParser &p, char c) {
  if (c == '$') { p.inSentence = true; p.len = 0; return NMEA_NONE; }
  if (!p.inSentence) return NMEA_NONE;
  if (c == '\r' || c == '\n') {
    p.inSentence = false;
    p.buf[p.len] = 0;
    if (p.len == 0) return NMEA_NONE;
    return nmeaProcess(p);
  }
  if (p.len >= NMEA_MAX_LEN) { p.overflow++; p.inSentence = false; p.len = 0; return NMEA_NONE; }
  p.buf[p.len++] = c;
  return NMEA_NONE;
}
