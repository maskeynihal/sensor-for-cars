// Shared helpers for the trip_tracker native tests (not a test file itself).
// Builds NMEA sentences with a computed checksum, drives a 1 Hz GPS feed,
// sets up the accelerometer pins and pre-loads NVS.
#pragma once
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>

#include "hwtest.h"
#include "DIYables_TFT_SPI.h"
#include "nmea.h"
#include "trip.h"

namespace tt {

// ---- NMEA building ----
inline std::string line(const std::string &body) {
  uint8_t cs = 0;
  for (char c : body) cs ^= (uint8_t)c;
  char hex[8];
  std::snprintf(hex, sizeof hex, "*%02X\r\n", cs);
  return "$" + body + hex;
}

// ddmm.mmmmm / dddmm.mmmmm from signed-less degrees
inline std::string dm(double deg, bool isLat) {
  double a = std::fabs(deg);
  int d = (int)a;
  double m = (a - d) * 60.0;
  char b[24];
  std::snprintf(b, sizeof b, isLat ? "%02d%08.5f" : "%03d%08.5f", d, m);
  return b;
}

inline std::string rmcLine(double lat, double lon, double knots, double course = 0.0, bool active = true,
                           int hms = 60000) {
  char b[160];
  std::snprintf(b, sizeof b, "GPRMC,%06d.00,%c,%s,%c,%s,%c,%.2f,%.1f,161126,,,A", hms, active ? 'A' : 'V',
                dm(lat, true).c_str(), lat < 0 ? 'S' : 'N', dm(lon, false).c_str(), lon < 0 ? 'W' : 'E', knots,
                course);
  return line(b);
}

inline std::string ggaLine(double lat, double lon, int quality, int sats, double hdop, int hms = 60000) {
  char b[160];
  std::snprintf(b, sizeof b, "GPGGA,%06d.00,%s,%c,%s,%c,%d,%02d,%.1f,1400.0,M,-41.0,M,,", hms, dm(lat, true).c_str(),
                lat < 0 ? 'S' : 'N', dm(lon, false).c_str(), lon < 0 ? 'W' : 'E', quality, sats, hdop);
  return line(b);
}

// ---- 1 Hz GPS feed ----
struct Gps {
  double lat = 27.7172, lon = 85.324;
  double kmh = 0;
  double course = 0;
  int sats = 8, quality = 1;
  double hdop = 0.9;
  bool active = true;
  bool move = false;  // advance north on every push by stepM (default kmh/3.6 m)
  double stepM = -1;  // >= 0 overrides the step length (position jitter / jumps)
  int hms = 60000;
  unsigned long lastPush = 0;
  bool pushed = false;
  std::string extra;  // sent after RMC+GGA on every push (GSV / GSA lines)

  void push() {
    if (move) lat += (stepM >= 0 ? stepM : kmh / 3.6) / 111194.9;  // metres per degree of latitude
    sim::gpsIn += rmcLine(lat, lon, kmh / 1.852, course, active, hms);
    sim::gpsIn += ggaLine(lat, lon, quality, sats, hdop, hms);
    sim::gpsIn += extra;
    hms++;
    lastPush = sim::now;
    pushed = true;
  }
  // Run `ms` of fake time, pushing RMC+GGA every 1000 ms (first push immediately).
  void run(unsigned long ms) {
    unsigned long end = sim::now + ms;
    while (sim::now < end) {
      if (!pushed || sim::now - lastPush >= 1000) push();
      unsigned long step = end - sim::now < 100 ? end - sim::now : 100;
      sim::runFor(step);
    }
  }
};

// ---- satellites ----
// One 11-satellite GPGSV group (empty SNR = not heard): heard 1:46 12:29 14:30 17:12 24:41.
inline std::string gsv11() {
  return line("GPGSV,3,1,11,01,40,083,46,02,17,308,,12,07,344,29,14,22,228,30") +
         line("GPGSV,3,2,11,15,10,120,,17,55,045,12,19,33,250,,22,05,010,") +
         line("GPGSV,3,3,11,24,62,180,41,25,12,090,,32,02,300,");
}
inline std::string gsaNoFix() { return line("GPGSA,A,1,,,,,,,,,,,,,99.99,99.99,99.99"); }
inline std::string gsa3d() { return line("GPGSA,A,3,01,14,24,12,,,,,,,,,2.5,1.3,2.1"); }
// A NO_FIX feed (RMC void, GGA quality 0) that also sends `extra` every second.
inline Gps noFixGps(const std::string &extra) {
  Gps g;
  g.active = false;
  g.quality = 0;
  g.sats = 0;
  g.hdop = 99.99;
  g.extra = extra;
  return g;
}

// ---- accelerometer ----
inline void accelAtRest() {
  sim::analogMv[4] = 1650;
  sim::analogMv[5] = 1650;
  sim::analogMv[6] = 1980;
}
// Nominal cal: g -> mV on X/Y (1650 + 330 g)
inline int mvOf(double g) { return (int)std::lround(1650 + 330 * g); }

// (name kept from the SSD1306 days; the TFT needs no bus setup)
inline void bootWithOled() {
  accelAtRest();
  setup();
}

// ---- NVS ----
template <class T> inline void putPref(const char *key, T v, const char *ns = "trip") {
  sim::prefs[ns][key] = std::string((const char *)&v, sizeof v);
}
inline void putCal(float z[3], float g[3]) {
  const char *zk[3] = {"zx", "zy", "zz"}, *gk[3] = {"gx", "gy", "gz"};
  for (int i = 0; i < 3; i++) { putPref(zk[i], z[i]); putPref(gk[i], g[i]); }
  putPref("cal_ok", (uint8_t)1);
}
// Store a trip checkpoint blob exactly as the sketch would.
inline void putTrip(const Trip &t) {
  TripCkpt k;
  tripToCkpt(t, k);
  sim::prefs["trip"]["trip"] = std::string((const char *)&k, sizeof k);
}
inline void putNominalCal() {
  float z[3] = {1650, 1650, 1650}, g[3] = {330, 330, 330};
  putCal(z, g);
}

// ---- TFT ----
// What the panel shows now: one text item per line (see the DIYables_TFT_SPI mock).
// Starts with "\n" so every item can be matched as "\n<text>\n".
inline std::string scr() { return "\n" + tftmock::screen(); }

// ---- parsing helpers ----
inline bool has(const std::string &h, const std::string &n) { return h.find(n) != std::string::npos; }
inline int count(const std::string &h, const std::string &n) {
  int c = 0;
  for (size_t p = h.find(n); p != std::string::npos; p = h.find(n, p + n.size())) c++;
  return c;
}
// number following `key` in `s` (NAN when absent)
inline double numAfter(const std::string &s, const std::string &key) {
  size_t p = s.rfind(key);
  if (p == std::string::npos) return NAN;
  return std::atof(s.c_str() + p + key.size());
}
// last "status ..." line
inline std::string status() {
  sim::serialOut.clear();
  sim::serialIn += "status\n";
  sim::runFor(30);
  return sim::serialOut;
}

// Feed a string to a bare parser; returns the type of the last completed sentence.
inline NmeaSentence feed(NmeaParser &p, const std::string &s) {
  NmeaSentence last = NMEA_NONE;
  for (char c : s) {
    NmeaSentence t = nmeaFeed(p, c);
    if (t != NMEA_NONE) last = t;
  }
  return last;
}

}  // namespace tt
