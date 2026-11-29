// =====================================================================
//  trip.h  --  trip statistics from GPS fixes
// ---------------------------------------------------------------------
//  Distance = sum of haversine steps between consecutive fixes, only while
//  speed > TRIP_MIN_KMH (a parked car's position jitter adds nothing).
//  The caller passes only real FIX positions and calls tripPause() when
//  the fix is lost, so a tunnel gap is not bridged with a straight line.
//  Moving time is whole seconds (movingS); the sub-second remainder is kept
//  in RAM so 999 ms steps are not truncated to 0.
//  TripCkpt is the NVS checkpoint: one blob (version + CRC-16) written with
//  a single putBytes(), so a power cut mid-write can never mix old and new
//  fields; a bad CRC/version/size is rejected as a whole.
//  Pure logic: no Arduino calls, no globals. Safe to include twice.
// =====================================================================
#pragma once
#include <math.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#define TRIP_MIN_KMH      3.0f
#define TRIP_MAX_STEP_M   500.0   // one step longer than this (1800 km/h at 1 Hz) is a glitch: skipped
#define TRIP_MAX_GAP_MS   2000UL  // moving time credited per step at most
#define EARTH_RADIUS_M    6371000.0

struct Trip {
  double distM = 0;
  float maxKmh = 0;
  uint32_t movingS = 0;
  uint16_t movingRemMs = 0;           // not persisted
  uint32_t events[4] = {0, 0, 0, 0};  // indexed by EvtType: BRAKE, ACCEL, CORNER_L, CORNER_R
  float maxGLon = 0, maxGLat = 0;     // peak |longitudinal| / |lateral| g this trip (plausible samples only)
  bool havePrev = false;
  double prevLat = 0, prevLon = 0;
  unsigned long prevMs = 0;
};

inline double haversineM(double lat1, double lon1, double lat2, double lon2) {
  const double r = M_PI / 180.0;
  double dLat = (lat2 - lat1) * r, dLon = (lon2 - lon1) * r;
  double a = sin(dLat / 2) * sin(dLat / 2) + cos(lat1 * r) * cos(lat2 * r) * sin(dLon / 2) * sin(dLon / 2);
  return 2.0 * EARTH_RADIUS_M * atan2(sqrt(a), sqrt(1.0 - a));
}

inline void tripReset(Trip &t) { t = Trip(); }

inline void tripPause(Trip &t) { t.havePrev = false; }

// One valid fix. Returns the metres added.
inline double tripAddFix(Trip &t, double lat, double lon, float kmh, unsigned long nowMs) {
  if (isnan(lat) || isnan(lon)) return 0;
  if (isnan(kmh)) kmh = 0;
  if (kmh > t.maxKmh) t.maxKmh = kmh;
  double added = 0;
  if (t.havePrev && kmh > TRIP_MIN_KMH) {
    double step = haversineM(t.prevLat, t.prevLon, lat, lon);
    if (step <= TRIP_MAX_STEP_M) { t.distM += step; added = step; }
    unsigned long gap = nowMs - t.prevMs;
    uint32_t ms = (uint32_t)(gap < TRIP_MAX_GAP_MS ? gap : TRIP_MAX_GAP_MS) + t.movingRemMs;
    t.movingS += ms / 1000;
    t.movingRemMs = (uint16_t)(ms % 1000);
  }
  t.havePrev = true;
  t.prevLat = lat;
  t.prevLon = lon;
  t.prevMs = nowMs;
  return added;
}

inline uint32_t tripEventTotal(const Trip &t) { return t.events[0] + t.events[1] + t.events[2] + t.events[3]; }

// ---- peak g ("max_g") ----
// A peak counts only if it was held: the value is the minimum |g| over the
// last TRIP_PEAK_BUCKETS x TRIP_PEAK_BUCKET_MS (300 ms, like the brake hold),
// and every sample in that window was plausible (Z gate). So filter ramps
// during a supply sag, bumps and door slams do not set a record.
#define TRIP_PEAK_BUCKET_MS 100UL
#define TRIP_PEAK_BUCKETS   3

struct PeakHold {
  bool started = false;
  unsigned long bucketStart = 0;
  float curMin[2] = {0, 0};
  bool curOk = true;
  float mins[TRIP_PEAK_BUCKETS][2] = {};
  bool ok[TRIP_PEAK_BUCKETS] = {};
  uint8_t n = 0;  // completed buckets held (<= TRIP_PEAK_BUCKETS)
};

inline void peakHoldReset(PeakHold &h) { h = PeakHold(); }

// One sample (vehicle frame g). Returns true when a trip peak grew by >= 0.01 g.
inline bool tripPeakSample(Trip &t, PeakHold &h, float gLon, float gLat, bool plausible, unsigned long nowMs) {
  float a[2] = {fabsf(gLon), fabsf(gLat)};
  if (isnan(a[0]) || isnan(a[1])) plausible = false;
  if (!h.started) {
    h.started = true;
    h.bucketStart = nowMs;
    h.curMin[0] = a[0]; h.curMin[1] = a[1];
    h.curOk = plausible;
    return false;
  }
  if (nowMs - h.bucketStart < TRIP_PEAK_BUCKET_MS) {
    for (int i = 0; i < 2; i++) if (!(a[i] >= h.curMin[i])) h.curMin[i] = a[i];
    h.curOk = h.curOk && plausible;
    return false;
  }
  // close the bucket, shift it into the window, open a new one with this sample
  for (int b = TRIP_PEAK_BUCKETS - 1; b > 0; b--) {
    h.mins[b][0] = h.mins[b - 1][0]; h.mins[b][1] = h.mins[b - 1][1]; h.ok[b] = h.ok[b - 1];
  }
  h.mins[0][0] = h.curMin[0]; h.mins[0][1] = h.curMin[1]; h.ok[0] = h.curOk;
  if (h.n < TRIP_PEAK_BUCKETS) h.n++;
  h.bucketStart = nowMs;
  h.curMin[0] = a[0]; h.curMin[1] = a[1];
  h.curOk = plausible;
  if (h.n < TRIP_PEAK_BUCKETS) return false;
  float held[2] = {h.mins[0][0], h.mins[0][1]};
  for (int b = 0; b < TRIP_PEAK_BUCKETS; b++) {
    if (!h.ok[b]) return false;
    for (int i = 0; i < 2; i++) if (h.mins[b][i] < held[i]) held[i] = h.mins[b][i];
  }
  bool grew = false;
  float *peak[2] = {&t.maxGLon, &t.maxGLat};
  for (int i = 0; i < 2; i++)
    if (held[i] > *peak[i]) { grew |= (held[i] - *peak[i] >= 0.01f); *peak[i] = held[i]; }
  return grew;
}

// ---- NVS checkpoint blob ----
#define TRIP_CKPT_VERSION 1

struct TripCkpt {        // fixed-width fields; memset to 0 before filling (padding is CRC'd)
  double distM;
  float maxKmh;
  uint32_t movingS;
  uint32_t events[4];
  float maxGLon, maxGLat;
  uint8_t version;
  uint8_t reserved;
  uint16_t crc;          // CRC-16/CCITT-FALSE over every byte before this field
};

inline uint16_t crc16Ccitt(const uint8_t *p, size_t n) {
  uint16_t c = 0xFFFF;
  while (n--) {
    c ^= (uint16_t)(*p++) << 8;
    for (int i = 0; i < 8; i++) c = (c & 0x8000) ? (uint16_t)((c << 1) ^ 0x1021) : (uint16_t)(c << 1);
  }
  return c;
}

inline uint16_t tripCkptCrc(const TripCkpt &k) { return crc16Ccitt((const uint8_t *)&k, offsetof(TripCkpt, crc)); }

inline void tripToCkpt(const Trip &t, TripCkpt &k) {
  memset(&k, 0, sizeof k);
  k.distM = t.distM;
  k.maxKmh = t.maxKmh;
  k.movingS = t.movingS;
  for (int i = 0; i < 4; i++) k.events[i] = t.events[i];
  k.maxGLon = t.maxGLon;
  k.maxGLat = t.maxGLat;
  k.version = TRIP_CKPT_VERSION;
  k.crc = tripCkptCrc(k);
}

// false = wrong version / CRC / implausible numbers: `t` untouched.
inline bool tripFromCkpt(const TripCkpt &k, Trip &t) {
  if (k.version != TRIP_CKPT_VERSION || k.crc != tripCkptCrc(k)) return false;
  if (!(k.distM >= 0 && k.distM < 1e9) || !(k.maxKmh >= 0 && k.maxKmh < 2000)) return false;
  if (!(k.maxGLon >= 0 && k.maxGLon < 10) || !(k.maxGLat >= 0 && k.maxGLat < 10)) return false;
  tripReset(t);
  t.distM = k.distM;
  t.maxKmh = k.maxKmh;
  t.movingS = k.movingS;
  for (int i = 0; i < 4; i++) t.events[i] = k.events[i];
  t.maxGLon = k.maxGLon;
  t.maxGLat = k.maxGLat;
  return true;
}
