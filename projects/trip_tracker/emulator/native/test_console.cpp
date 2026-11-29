// Console streams: periodic "raw ..." sensor line and the NMEA echo.
#include "tt_common.h"

using namespace tt;

namespace {
void cmd(const std::string &c, unsigned long ms = 20) {
  sim::serialIn += c + "\n";
  sim::runFor(ms);
}
// The last complete "raw ..." line in the serial output ("" if none).
std::string lastRaw() {
  size_t p = sim::serialOut.rfind("raw t=");
  if (p == std::string::npos) return "";
  size_t e = sim::serialOut.find("\r\n", p);
  return e == std::string::npos ? "" : sim::serialOut.substr(p, e - p);
}
bool endsWith(const std::string &s, const std::string &t) {
  return s.size() >= t.size() && s.compare(s.size() - t.size(), t.size(), t) == 0;
}
const char *KEYS[] = {"raw t=", " mvx=", " mvy=", " mvz=", " gx=", " gy=", " gz=", " lon=", " lat=", " gps=",
                      " sats=", " hdop=", " lat_deg=", " lon_deg=", " kmh=", " crs=", " alt=", " utc=",
                      " wifi=", " cli=", " view=", " heard="};
}  // namespace

TEST(raw_default_on_at_2hz) {
  bootWithOled();
  sim::runFor(5000);
  int n = count(sim::serialOut, "raw t=");
  CHECK(n >= 9 && n <= 10);
  CHECK_CONTAINS(sim::serialOut, "raw t=500 ");
  CHECK_CONTAINS(sim::serialOut, "raw t=1000 ");
}

TEST(raw_line_has_every_key_in_fixed_order_on_one_line) {
  bootWithOled();
  sim::runFor(600);
  std::string l = lastRaw();
  CHECK(!l.empty());
  size_t at = 0;
  for (const char *k : KEYS) {
    size_t p = l.find(k, at);
    CHECK(p != std::string::npos);
    at = p + 1;
  }
  CHECK(l.find('\n') == std::string::npos);
  CHECK_NOT_CONTAINS(l, "nan");
}

TEST(raw_line_ends_with_wifi_and_clients) {
  bootWithOled();
  sim::runFor(600);
  std::string l = lastRaw();
  CHECK(endsWith(l, " utc=-- wifi=1 cli=0 view=0 heard=0"));
  sim::wifiClients = 3;
  sim::runFor(1100);
  l = lastRaw();
  const std::string tail = " utc=-- wifi=1 cli=3 view=0 heard=0";
  CHECK(endsWith(l, tail));
  CHECK_CONTAINS(l, tail);
}

TEST(raw_line_wifi_0_when_ap_failed) {
  sim::wifiApOk = false;
  sim::wifiClients = 2;
  bootWithOled();
  sim::runFor(1600);
  std::string l = lastRaw();
  const std::string tail = " utc=-- wifi=0 cli=0 view=0 heard=0";
  CHECK(endsWith(l, tail));
  CHECK_CONTAINS(l, tail);
}

TEST(raw_values_before_gps_and_at_rest) {
  bootWithOled();
  sim::analogMv[4] = 1716;  // +0.2 g on X
  sim::runFor(2000);
  std::string l = lastRaw();
  CHECK_CONTAINS(l, " mvx=1716 mvy=1650 mvz=1980 gx=+0.200 gy=+0.000 gz=+1.000 lon=+0.200 lat=+0.000");
  CHECK_CONTAINS(l, " gps=NO_DATA sats=0 hdop=-- lat_deg=-- lon_deg=-- kmh=-- crs=-- alt=-- utc=--");
}

TEST(raw_gps_fields_match_injected_nmea) {
  bootWithOled();
  Gps g;
  g.lat = -33.5;
  g.lon = 151.25;
  g.kmh = 55.6;
  g.course = 270.4;
  g.sats = 9;
  g.hdop = 1.2;
  g.hms = 123456;
  g.run(1600);
  std::string l = lastRaw();
  CHECK_CONTAINS(l, " gps=FIX sats=9 hdop=1.2 lat_deg=-33.500000 lon_deg=151.250000 kmh=55.6 crs=270 alt=1400");
  CHECK_CONTAINS(l, " utc=12345");
}

TEST(raw_lon_lat_follow_level_and_filter_gx_is_unfiltered) {
  bootWithOled();
  sim::runFor(500);
  sim::analogMv[5] = 1650 + 165;  // step to +0.5 g on Y
  sim::runFor(30);                // raw sample moved at once, filter only ~17 %
  sim::serialOut.clear();
  cmd("raw 20", 60);
  std::string l = lastRaw();
  CHECK_CONTAINS(l, " gy=+0.500 ");
  double lat = numAfter(l, " lat=");
  CHECK(lat > 0.05 && lat < 0.4);
}

TEST(raw_shows_dashes_for_g_when_faulted_but_keeps_mv) {
  bootWithOled();
  sim::runFor(300);
  sim::analogMv[6] = 12;
  sim::runFor(1000);
  std::string l = lastRaw();
  CHECK_CONTAINS(l, " mvz=12 gx=-- gy=-- gz=-- lon=-- lat=--");
}

TEST(raw_off_on_and_hz_persist_across_reboot) {
  bootWithOled();
  cmd("raw off");
  CHECK_CONTAINS(sim::serialOut, "raw off\r\n");
  sim::serialOut.clear();
  sim::runFor(3000);
  CHECK_EQ(count(sim::serialOut, "raw t="), 0);
  setup();  // reboot
  sim::serialOut.clear();
  sim::runFor(3000);
  CHECK_EQ(count(sim::serialOut, "raw t="), 0);
  cmd("raw 10");
  CHECK_CONTAINS(sim::serialOut, "raw on hz=10\r\n");
  sim::serialOut.clear();
  sim::runFor(2000);
  int n = count(sim::serialOut, "raw t=");
  CHECK(n >= 19 && n <= 20);
  setup();
  sim::serialOut.clear();
  sim::runFor(2000);
  n = count(sim::serialOut, "raw t=");
  CHECK(n >= 19 && n <= 20);
  cmd("raw off");
  cmd("raw on");  // resumes at the stored rate
  CHECK_CONTAINS(sim::serialOut, "raw on hz=10\r\n");
}

TEST(raw_20hz_is_the_max_and_loop_keeps_up) {
  bootWithOled();
  cmd("raw 20");
  sim::serialOut.clear();
  Gps g;
  g.run(5000);
  int n = count(sim::serialOut, "raw t=");
  CHECK(n >= 99 && n <= 100);
  CHECK_EQ(count(sim::serialOut, "heartbeat "), 5);
  CHECK_CONTAINS(sim::serialOut, "gps NO_FIX -> FIX");
}

TEST(raw_invalid_hz_rejected_and_setting_unchanged) {
  bootWithOled();
  for (const char *bad : {"0", "21", "abc", "5x", "-3", ""}) {
    sim::serialOut.clear();
    cmd(std::string("raw ") + bad);
    if (*bad) CHECK_CONTAINS(sim::serialOut, std::string("raw reject hz=") + bad + " (1..20)\r\n");
  }
  sim::serialOut.clear();
  sim::runFor(2000);
  int n = count(sim::serialOut, "raw t=");
  CHECK(n >= 3 && n <= 4);  // still 2 Hz
  CHECK(sim::prefs["trip"].count("raw_hz") == 0);
}

TEST(raw_1hz_edge) {
  bootWithOled();
  cmd("raw 1");
  sim::serialOut.clear();
  sim::runFor(5000);
  int n = count(sim::serialOut, "raw t=");
  CHECK(n >= 4 && n <= 5);
}

TEST(nmea_echo_default_off_then_on_shows_good_and_bad_lines) {
  bootWithOled();
  std::string good = rmcLine(27.7172, 85.324, 10.0);
  std::string bad = good;
  bad[bad.size() - 3] = bad[bad.size() - 3] == '0' ? '1' : '0';  // corrupt the checksum
  sim::gpsIn += good;
  sim::runFor(200);
  CHECK_NOT_CONTAINS(sim::serialOut, "nmea $");
  cmd("nmea on");
  CHECK_CONTAINS(sim::serialOut, "nmea echo on\r\n");
  sim::gpsIn += "junk" + good + bad + "$GPRMC,no checksum\r\n";
  sim::runFor(200);
  CHECK_CONTAINS(sim::serialOut, "nmea " + good);  // good already ends in \r\n
  CHECK_CONTAINS(sim::serialOut, "nmea! " + bad);
  CHECK_CONTAINS(sim::serialOut, "nmea! $GPRMC,no checksum\r\n");
  CHECK_NOT_CONTAINS(sim::serialOut, "junk");
  setup();  // persists
  sim::serialOut.clear();
  sim::gpsIn += good;
  sim::runFor(200);
  CHECK_CONTAINS(sim::serialOut, "nmea " + good);
  cmd("nmea off");
  CHECK_CONTAINS(sim::serialOut, "nmea echo off\r\n");
  sim::serialOut.clear();
  sim::gpsIn += good;
  sim::runFor(200);
  CHECK_NOT_CONTAINS(sim::serialOut, "nmea $");
  setup();
  sim::serialOut.clear();
  sim::gpsIn += good;
  sim::runFor(200);
  CHECK_NOT_CONTAINS(sim::serialOut, "nmea $");
}

TEST(nmea_echo_split_sentence_and_overlong_line) {
  bootWithOled();
  cmd("nmea on");
  std::string good = ggaLine(27.7172, 85.324, 1, 8, 0.9);
  sim::gpsIn += good.substr(0, 20);
  sim::runFor(100);
  sim::gpsIn += good.substr(20);
  sim::runFor(100);
  CHECK_EQ(count(sim::serialOut, "nmea " + good), 1);
  sim::gpsIn += "$GPTXT," + std::string(150, 'x') + "*00\r\n";
  sim::runFor(100);
  CHECK_NOT_CONTAINS(sim::serialOut, "xxxxxxxx");  // overflow: counted by the parser, not echoed
}
