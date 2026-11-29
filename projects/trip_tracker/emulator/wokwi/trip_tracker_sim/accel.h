// =====================================================================
//  accel.h  --  GY-61 / ADXL335 analog accelerometer: mV -> g, filter,
//               rail-fault detection, harsh-driving event detector
// ---------------------------------------------------------------------
//  Vehicle frame (ISO 8855, README "Mounting"): X = forward (+ when
//  accelerating, - when braking), Y = left (+ in a left turn), Z = up.
//  Pure logic: no Arduino calls, no globals. Safe to include twice.
//  All tunables are #defines here; see docs/architecture.md for sources.
// =====================================================================
#pragma once
#include <math.h>
#include <stdint.h>

// ---- sensor / calibration defaults (uncalibrated GY-61 at Vs = 3.3 V) ----
#define ACC_ZERO_MV_DEFAULT   1650.0f  // zero-g output = Vs/2
#define ACC_MV_PER_G_DEFAULT  330.0f   // ratiometric: 0.1 * Vs per g
#define ACC_SIGN_X  1    // +1 / -1: flip if the silkscreen arrow points backwards (README cal part 2, step 5)
#define ACC_SIGN_Y  1
#define ACC_SIGN_Z  1

// ---- sampling / filter ----
#define ACC_SAMPLE_MS    10     // 100 Hz
#define ACC_OVERSAMPLE   16     // ADC reads averaged per axis per sample
#define ACC_LPF_TAU_MS   150.0f // first-order low-pass time constant

// ---- rail fault (broken/shorted axis wire) ----
#define ACC_RAIL_LOW_MV   150   // below = axis at GND / open with pull-down
#define ACC_RAIL_HIGH_MV  3150  // above = axis at Vs. NOTE: the S3 ADC at 11 dB tops out near 3100 mV,
                                // so a short to 3V3 is caught by ACC_MAX_G below instead.
#define ACC_MAX_G         3.6f  // |g| beyond the ADXL335 +-3 g full scale = not a real reading
#define ACC_FAULT_MS      200   // bad for this long -> FAULT_RAIL
#define ACC_RECOVER_MS    2000  // good for this long -> back to OK/UNCAL

// ---- range fault (floating / mis-wired input: total |g| is not ~1 g) ----
// A parked car always reads |g| = 1. A road car cannot hold |g| < 0.5 or
// > 1.5 (= more than 1.1 g horizontal) for seconds, so this only trips on a
// broken sensor. Checked while parked (GPS < 2 km/h) or with no GPS speed.
#define ACC_RANGE_MIN_G       0.5f
#define ACC_RANGE_MAX_G       1.5f
#define ACC_RANGE_FAULT_MS    5000
#define ACC_RANGE_RECOVER_MS  2000
#define ACC_RANGE_PARKED_KMH  2.0f

// ---- mount level calibration ("cal level") ----
#define ACC_LEVEL_CAPTURE_MS  5000
#define ACC_LEVEL_MAG_TOL_G   0.10f   // | |g| - 1 | must be <= this
#define ACC_LEVEL_MAX_SD_G    0.05f   // per-axis standard deviation above this = moving
#define ACC_LEVEL_MAX_DEG     45.0f   // a stored angle beyond this is treated as corrupt

// ---- tumble calibration sanity windows (README cal part 1, step 5) ----
#define ACC_CAL_CAPTURE_MS   2000
#define ACC_CAL_GAIN_MIN     270.0f
#define ACC_CAL_GAIN_MAX     360.0f
#define ACC_CAL_ZERO_XY_MIN  1325.0f  // Vs/2 - 150 at Vs = 2.95 V
#define ACC_CAL_ZERO_XY_MAX  1825.0f  // Vs/2 + 150 at Vs = 3.35 V
#define ACC_CAL_ZERO_Z_MIN   1175.0f  // Vs/2 - 300 at Vs = 2.95 V
#define ACC_CAL_ZERO_Z_MAX   1975.0f  // Vs/2 + 300 at Vs = 3.35 V
#define ACC_CAL_CROSS_G      0.05f    // other two axes must read 0 +- this in each position

// ---- events (architecture.md "Event detection") ----
#define EVT_BRAKE_G         0.35f   // ax <= -0.35 g
#define EVT_BRAKE_REL_G     0.25f   // released when ax > -0.25 g
#define EVT_BRAKE_HOLD_MS   300
#define EVT_BRAKE_MIN_KMH   15.0f
#define EVT_ACCEL_G         0.30f   // ax >= +0.30 g
#define EVT_ACCEL_REL_G     0.20f
#define EVT_ACCEL_HOLD_MS   300
#define EVT_ACCEL_MIN_KMH   5.0f    // ... or speed rising by EVT_ACCEL_RISE_KMH (launch from a stop)
#define EVT_ACCEL_RISE_KMH  5.0f
#define EVT_CORNER_G        0.40f   // |ay| >= 0.40 g
#define EVT_CORNER_REL_G    0.30f
#define EVT_CORNER_HOLD_MS  500
#define EVT_CORNER_MIN_KMH  20.0f
#define EVT_LOCKOUT_MS      3000    // per event type, from the end of the last one
#define EVT_MAX_MS          5000    // longer = not a driving event (tilted mount, sag): dropped, re-armed on release
#define EVT_Z_TOL_G         0.25f   // event only while |az - 1| <= this (start and throughout)

enum AccAxis { AX_X = 0, AX_Y = 1, AX_Z = 2 };

struct AccelCal {
  float zeroMv[3];
  float mvPerG[3];
  bool valid;  // true = tumble calibration loaded/saved; false = nominal (UNCAL)
};

inline void accelCalNominal(AccelCal &c) {
  for (int i = 0; i < 3; i++) { c.zeroMv[i] = ACC_ZERO_MV_DEFAULT; c.mvPerG[i] = ACC_MV_PER_G_DEFAULT; }
  c.valid = false;
}

inline int accelSign(int axis) { return axis == AX_X ? ACC_SIGN_X : axis == AX_Y ? ACC_SIGN_Y : ACC_SIGN_Z; }

// mV on one axis -> g in the vehicle frame.
inline float accelMvToG(float mv, const AccelCal &c, int axis) {
  return accelSign(axis) * (mv - c.zeroMv[axis]) / c.mvPerG[axis];
}

// First-order low-pass, dt-aware (alpha = dt / (tau + dt)).
inline float accelLpf(float prev, float x, float dtMs, float tauMs) {
  if (dtMs <= 0) return prev;
  float a = dtMs / (tauMs + dtMs);
  return prev + a * (x - prev);
}

// Returns the first axis whose reading is not plausible (near a rail, or
// beyond full scale), or -1 when all three are fine.
inline int accelBadAxis(const float mv[3], const AccelCal &c) {
  for (int i = 0; i < 3; i++) {
    if (isnan(mv[i]) || mv[i] < ACC_RAIL_LOW_MV || mv[i] > ACC_RAIL_HIGH_MV) return i;
    if (fabsf(accelMvToG(mv[i], c, i)) > ACC_MAX_G) return i;
  }
  return -1;
}

inline char accelAxisName(int axis) { return axis == AX_X ? 'x' : axis == AX_Y ? 'y' : 'z'; }

inline float accelMag(const float g[3]) { return sqrtf(g[0] * g[0] + g[1] * g[1] + g[2] * g[2]); }

// ---- mount level: rotate sensor-frame g into the vehicle frame ----
// Removes roll (about X) then pitch (about Y) so the gravity vector seen at
// calibration maps to (0, 0, |g|). Yaw (sensor turned on the dash) cannot be
// seen from gravity and is not corrected.
struct AccelLevel {
  bool valid = false;
  float pitchDeg = 0, rollDeg = 0;   // + pitch = X arrow tilted up, + roll = Y arrow tilted up
  float sp = 0, cp = 1, sr = 0, cr = 1;
};

inline void accelLevelSet(AccelLevel &l, float pitchDeg, float rollDeg) {
  const float d2r = 3.14159265f / 180.0f;
  l.valid = true;
  l.pitchDeg = pitchDeg;
  l.rollDeg = rollDeg;
  l.sp = sinf(pitchDeg * d2r); l.cp = cosf(pitchDeg * d2r);
  l.sr = sinf(rollDeg * d2r);  l.cr = cosf(rollDeg * d2r);
}

inline void accelLevelClear(AccelLevel &l) { l = AccelLevel(); }

// Mean gravity vector (sensor frame) -> mount angles in degrees.
inline void accelLevelFromGravity(const float m[3], float &pitchDeg, float &rollDeg) {
  const float r2d = 180.0f / 3.14159265f;
  rollDeg = atan2f(m[AX_Y], m[AX_Z]) * r2d;
  pitchDeg = atan2f(m[AX_X], sqrtf(m[AX_Y] * m[AX_Y] + m[AX_Z] * m[AX_Z])) * r2d;
}

// In place: sensor frame -> vehicle frame. No-op when not valid.
inline void accelLevelApply(const AccelLevel &l, float g[3]) {
  if (!l.valid) return;
  float y1 = l.cr * g[AX_Y] - l.sr * g[AX_Z];
  float z1 = l.sr * g[AX_Y] + l.cr * g[AX_Z];
  float x2 = l.cp * g[AX_X] - l.sp * z1;
  float z2 = l.sp * g[AX_X] + l.cp * z1;
  g[AX_X] = x2;
  g[AX_Y] = y1;
  g[AX_Z] = z2;
}

// ---- range fault latch: |g| out of window > ACC_RANGE_FAULT_MS (while allowed) -> faulted ----
struct AccelRange {
  bool faulted = false;
  bool outRun = false, inRun = false;
  unsigned long outSince = 0, inSince = 0;
  float mag = 0;  // magnitude when it faulted
};

// mag = filtered |g|; allowed = car parked or speed unknown. Returns true when `faulted` changed.
inline bool accelRangeUpdate(AccelRange &r, float mag, bool allowed, unsigned long nowMs) {
  bool out = !(mag >= ACC_RANGE_MIN_G && mag <= ACC_RANGE_MAX_G);
  if (!out) {
    r.outRun = false;
    if (!r.inRun) { r.inRun = true; r.inSince = nowMs; }
    if (r.faulted && nowMs - r.inSince >= ACC_RANGE_RECOVER_MS) { r.faulted = false; return true; }
    return false;
  }
  r.inRun = false;
  if (!allowed) { r.outRun = false; return false; }  // driving: no verdict, timer restarts
  if (!r.outRun) { r.outRun = true; r.outSince = nowMs; }
  if (!r.faulted && nowMs - r.outSince >= ACC_RANGE_FAULT_MS) { r.faulted = true; r.mag = mag; return true; }
  return false;
}

// ---- fault latch: bad > ACC_FAULT_MS -> faulted; good > ACC_RECOVER_MS -> clear ----
struct AccelHealth {
  bool faulted = false;
  bool badRun = false, goodRun = false;
  unsigned long badSince = 0, goodSince = 0;
  int axis = -1;     // axis that caused the (pending) fault
  int mv = 0;        // its reading
};

// Feed one sample's verdict. Returns true when `faulted` changed.
inline bool accelHealthUpdate(AccelHealth &h, int badAxis, float badMv, unsigned long nowMs) {
  if (badAxis >= 0) {
    h.goodRun = false;
    if (!h.badRun) { h.badRun = true; h.badSince = nowMs; }
    h.axis = badAxis;
    h.mv = isnan(badMv) ? -1 : (int)lroundf(badMv);
    if (!h.faulted && nowMs - h.badSince >= ACC_FAULT_MS) { h.faulted = true; return true; }
  } else {
    h.badRun = false;
    if (!h.goodRun) { h.goodRun = true; h.goodSince = nowMs; }
    if (h.faulted && nowMs - h.goodSince >= ACC_RECOVER_MS) { h.faulted = false; return true; }
  }
  return false;
}

// ---- event detector ----
enum EvtType : uint8_t { EVT_BRAKE = 0, EVT_ACCEL, EVT_CORNER_L, EVT_CORNER_R, EVT_TYPES };

inline const char *evtName(uint8_t t) {
  static const char *const names[] = {"BRAKE", "ACCEL", "CORNER_L", "CORNER_R"};
  return t < EVT_TYPES ? names[t] : "?";
}

struct EvtParams {
  float triggerG;   // signal (oriented so the event is positive) >= this starts it
  float releaseG;   // signal <= this ends it
  unsigned long holdMs;
  float minKmh;     // GPS speed gate at the start (only when GPS has a fix)
  float riseKmh;    // > 0: below minKmh is allowed if speed rises this much by the end
};

inline EvtParams evtParams(uint8_t t) {
  switch (t) {
    case EVT_BRAKE: return {EVT_BRAKE_G, EVT_BRAKE_REL_G, EVT_BRAKE_HOLD_MS, EVT_BRAKE_MIN_KMH, 0};
    case EVT_ACCEL: return {EVT_ACCEL_G, EVT_ACCEL_REL_G, EVT_ACCEL_HOLD_MS, EVT_ACCEL_MIN_KMH, EVT_ACCEL_RISE_KMH};
    default:        return {EVT_CORNER_G, EVT_CORNER_REL_G, EVT_CORNER_HOLD_MS, EVT_CORNER_MIN_KMH, 0};
  }
}

// Signal for an event type, oriented so the event direction is positive.
inline float evtSignal(uint8_t t, float ax, float ay) {
  switch (t) {
    case EVT_BRAKE: return -ax;
    case EVT_ACCEL: return ax;
    case EVT_CORNER_L: return ay;
    default: return -ay;
  }
}

enum EvtPhase : uint8_t { EVP_IDLE = 0, EVP_PENDING, EVP_ACTIVE, EVP_STUCK /* dropped, waiting for release */ };

struct EvtChannel {
  EvtPhase phase = EVP_IDLE;
  unsigned long startMs = 0;
  unsigned long endMs = 0;
  bool hadEvent = false;   // lockout only applies after a first event
  float peak = 0;          // oriented (positive)
  float startKmh = NAN;
  bool nogps = false;      // no GPS fix at the start: accel-only, no speed gate
  bool needRise = false;   // started below minKmh; must see a speed rise
  bool justDropped = false;  // set once when an event runs past EVT_MAX_MS; the caller logs and clears it
};

struct EvtResult {
  uint8_t type;
  float peakG;             // signed, vehicle frame (brake negative, right corner negative)
  unsigned long durMs;
  float kmh;               // speed at the start, NAN when nogps
  bool nogps;
};

inline void evtReset(EvtChannel &c) { c.phase = EVP_IDLE; c.justDropped = false; }

// One filtered sample. gpsOk = GPS has a current FIX (kmh valid).
// az = vertical g: outside 1 +- EVT_Z_TOL_G the event is not started, or is
// aborted silently (supply sag moves all three axes; a real brake does not).
// Returns true and fills `out` when an event finished (released after the hold).
// An event still in after EVT_MAX_MS is dropped (justDropped set once) and the
// channel waits for the release before it can trigger again.
inline bool evtStep(EvtChannel &c, uint8_t type, float ax, float ay, float az, unsigned long nowMs, bool gpsOk,
                    float kmh, EvtResult &out) {
  const EvtParams p = evtParams(type);
  float s = evtSignal(type, ax, ay);
  bool zOk = fabsf(az - 1.0f) <= EVT_Z_TOL_G;
  if (c.phase == EVP_STUCK) {
    if (s <= p.releaseG) c.phase = EVP_IDLE;
    return false;
  }
  if (c.phase == EVP_IDLE) {
    if (s < p.triggerG) return false;
    if (!zOk) return false;
    if (c.hadEvent && nowMs - c.endMs < EVT_LOCKOUT_MS) return false;
    bool slow = gpsOk && !(kmh >= p.minKmh);
    if (slow && p.riseKmh <= 0) return false;  // parked / too slow: not a driving event
    c.phase = EVP_PENDING;
    c.startMs = nowMs;
    c.peak = s;
    c.nogps = !gpsOk;
    c.startKmh = gpsOk ? kmh : NAN;
    c.needRise = slow;
    return false;
  }
  if (!zOk) { c.phase = EVP_IDLE; return false; }  // implausible: abort, count nothing
  if (s > c.peak) c.peak = s;
  if (c.phase == EVP_PENDING && nowMs - c.startMs >= p.holdMs) c.phase = EVP_ACTIVE;
  if (s > p.releaseG) {  // still in (hysteresis band counts as in)
    if (nowMs - c.startMs > EVT_MAX_MS) { c.phase = EVP_STUCK; c.justDropped = true; }
    return false;
  }

  bool wasActive = (c.phase == EVP_ACTIVE);
  c.phase = EVP_IDLE;
  if (!wasActive) return false;  // too short: bump, pothole, door slam
  if (c.needRise && !(gpsOk && kmh - c.startKmh >= p.riseKmh)) return false;
  c.hadEvent = true;
  c.endMs = nowMs;
  bool negative = (type == EVT_BRAKE || type == EVT_CORNER_R);
  out.type = type;
  out.peakG = negative ? -c.peak : c.peak;
  out.durMs = nowMs - c.startMs;
  out.kmh = c.startKmh;
  out.nogps = c.nogps;
  return true;
}

// Without a Z reading (pure tests, level ground): az = 1 g.
inline bool evtStep(EvtChannel &c, uint8_t type, float ax, float ay, unsigned long nowMs, bool gpsOk, float kmh,
                    EvtResult &out) {
  return evtStep(c, type, ax, ay, 1.0f, nowMs, gpsOk, kmh, out);
}
