// GPS state machine (NO_DATA / NO_FIX / FIX / STALE), thresholds, log lines, OLED.
#include "tt_common.h"

using namespace tt;

namespace {
const char *RMC_FIX = "$GPRMC,060000.00,A,2743.03200,N,08519.44000,E,0.0,0.0,161126,,,A*5D\r\n";
const char *GGA_FIX = "$GPGGA,060000.00,2743.03200,N,08519.44000,E,1,08,0.90,1400.0,M,-41.0,M,,*40\r\n";
const char *RMC_VOID = "$GPRMC,060003.00,V,,,,,,,161126,,,N*7B\r\n";
const char *GGA_NOFIX = "$GPGGA,060003.00,,,,,0,00,99.99,,,,,,*63\r\n";
const char *GGA_MALFORMED = "$GPGGA,060003.00,,,,,,0,00,99.99,,,,,,*4F\r\n";

// Boot, then run a GPS feed `secs` seconds with given quality settings.
void fixWith(int sats, double hdop, int quality = 1, int secs = 3) {
  Gps g;
  g.sats = sats;
  g.hdop = hdop;
  g.quality = quality;
  g.run(secs * 1000UL);
}
}  // namespace

TEST(boot_state_is_no_data_without_a_log_line) {
  bootWithOled();
  sim::runFor(1000);
  CHECK_NOT_CONTAINS(sim::serialOut, "gps NO_DATA");
  CHECK_CONTAINS(status(), "status gps=NO_DATA");
}

TEST(no_data_state_after_3s_of_silence_exact) {
  bootWithOled();
  Gps g;
  g.kmh = 0;
  g.run(1500);
  CHECK_CONTAINS(sim::serialOut, "gps NO_FIX -> FIX sats=8 hdop=0.9");
  unsigned long last = g.lastPush;
  sim::runFor(last + 2900 - sim::now);  // 2.9 s after the last sentence
  CHECK_NOT_CONTAINS(sim::serialOut, "-> NO_DATA");
  sim::runFor(last + 3500 - sim::now);
  CHECK_CONTAINS(sim::serialOut, "gps FIX -> NO_DATA sats=8 hdop=0.9\r\n");
  CHECK_CONTAINS(scr(), "\nNO_DATA\n");
}

TEST(garbage_bytes_do_not_count_as_data) {
  bootWithOled();
  for (int i = 0; i < 5; i++) {
    sim::gpsIn += "garbage without dollar\r\n$GPRMC,bad*01\r\n";
    sim::runFor(1000);
  }
  CHECK_NOT_CONTAINS(sim::serialOut, "gps ");
  CHECK_CONTAINS(status(), "gps=NO_DATA");
  CHECK_CONTAINS(sim::serialOut, "nmea_ok=0 nmea_bad=5");
}

TEST(void_sentences_only_give_no_fix_searching) {
  bootWithOled();
  for (int i = 0; i < 4; i++) {
    sim::gpsIn += RMC_VOID;
    sim::gpsIn += GGA_NOFIX;
    sim::runFor(1000);
  }
  CHECK_CONTAINS(sim::serialOut, "gps NO_DATA -> NO_FIX sats=0 hdop=--\r\n");
  CHECK_NOT_CONTAINS(sim::serialOut, "-> FIX");
  CHECK_NOT_CONTAINS(sim::serialOut, "-> NO_DATA");
  CHECK_CONTAINS(scr(), "\nNO_FIX\n");
  CHECK_CONTAINS(scr(), "\nSAT 0 HDOP");
  CHECK_CONTAINS(status(), "nmea_ok=8 nmea_bad=0 nmea_malformed=0");
}

TEST(no_fix_at_3_sats) {
  bootWithOled();
  fixWith(3, 0.9);
  CHECK_NOT_CONTAINS(sim::serialOut, "-> FIX");
  CHECK_CONTAINS(scr(), "\nNO_FIX\n");
  CHECK_CONTAINS(scr(), "\nSAT 3 HDOP 0.9\n");
}

TEST(fix_at_exactly_4_sats) {
  bootWithOled();
  fixWith(4, 0.9);
  CHECK_CONTAINS(sim::serialOut, "gps NO_FIX -> FIX sats=4 hdop=0.9");
  CHECK_CONTAINS(scr(), "\nFIX\n");
  CHECK_CONTAINS(scr(), "\nSAT 4 HDOP 0.9\n");
}

TEST(no_fix_at_hdop_5_1) {
  bootWithOled();
  fixWith(8, 5.1);
  CHECK_NOT_CONTAINS(sim::serialOut, "-> FIX");
}

TEST(fix_at_exactly_hdop_5_0) {
  bootWithOled();
  fixWith(8, 5.0);
  CHECK_CONTAINS(sim::serialOut, "gps NO_FIX -> FIX sats=8 hdop=5.0");
}

TEST(gga_quality_zero_is_not_a_fix) {
  bootWithOled();
  fixWith(8, 0.9, 0);
  CHECK_NOT_CONTAINS(sim::serialOut, "-> FIX");
}

TEST(rmc_status_void_with_position_is_not_a_fix) {
  bootWithOled();
  Gps g;
  g.active = false;
  g.run(3000);
  CHECK_NOT_CONTAINS(sim::serialOut, "-> FIX");
}

TEST(rmc_without_any_gga_is_not_a_fix) {
  bootWithOled();
  for (int i = 0; i < 3; i++) {  // RMC only, never a GGA
    sim::gpsIn += RMC_FIX;
    sim::runFor(1000);
  }
  CHECK_NOT_CONTAINS(sim::serialOut, "-> FIX");
}

TEST(dgps_quality_2_counts_as_fix) {
  bootWithOled();
  fixWith(8, 0.9, 2);
  CHECK_CONTAINS(sim::serialOut, "gps NO_FIX -> FIX");
}

TEST(fix_log_line_exact_and_once_per_second) {
  bootWithOled();
  sim::runFor(100);
  sim::gpsIn += RMC_FIX;
  sim::gpsIn += GGA_FIX;
  sim::runFor(3000);
  CHECK_CONTAINS(sim::serialOut, "fix lat=27.717200 lon=85.324000 kmh=0.0 crs=0 sats=8\r\n");
  int n = count(sim::serialOut, "fix lat=");
  CHECK(n >= 2 && n <= 4);
}

TEST(fix_log_shows_speed_course_and_negative_coordinates) {
  bootWithOled();
  Gps g;
  g.lat = -33.5;
  g.lon = -70.25;
  g.kmh = 55.6;  // 30.02 kn
  g.course = 270.4;
  g.run(1500);
  CHECK_CONTAINS(sim::serialOut, "fix lat=-33.500000 lon=-70.250000 kmh=55.6 crs=270 sats=8");
}

TEST(fix_log_with_empty_speed_and_course_prints_dashes) {
  bootWithOled();
  sim::runFor(50);
  sim::gpsIn += line("GPRMC,060000.00,A,2743.03200,N,08519.44000,E,,,161126,,,A");
  sim::gpsIn += GGA_FIX;
  sim::runFor(1200);
  CHECK_CONTAINS(sim::serialOut, "fix lat=27.717200 lon=85.324000 kmh=-- crs=-- sats=8");
  CHECK_CONTAINS(sim::httpGet("/api/status").body, "\"kmh\":null");
}

TEST(stale_exactly_after_5s_without_a_valid_fix) {
  bootWithOled();
  Gps g;
  g.run(1500);
  // STALE is timed from the arrival of the last good GGA, not from a later RMC.
  unsigned long lastFix = g.lastPush;
  g.sats = 2;
  g.run(lastFix + 4900 - sim::now);
  CHECK_NOT_CONTAINS(sim::serialOut, "FIX -> STALE");
  g.run(lastFix + 5300 - sim::now);
  CHECK_CONTAINS(sim::serialOut, "gps FIX -> STALE sats=2");
  CHECK_CONTAINS(scr(), "\nSTALE\n");
}

TEST(stale_does_not_become_no_data_while_sentences_arrive) {
  bootWithOled();
  Gps g;
  g.run(2000);
  g.quality = 0;
  g.run(20000);
  CHECK_CONTAINS(sim::serialOut, "gps FIX -> STALE");
  CHECK_NOT_CONTAINS(sim::serialOut, "-> NO_DATA");
}

TEST(stale_then_malformed_gga_is_no_fix_and_counted) {
  bootWithOled();
  Gps g;
  g.run(1500);
  for (int i = 0; i < 7; i++) {
    sim::gpsIn += RMC_VOID;
    sim::gpsIn += GGA_MALFORMED;
    sim::runFor(1000);
  }
  CHECK_CONTAINS(sim::serialOut, "gps FIX -> STALE");
  CHECK_CONTAINS(status(), "nmea_malformed=7");
}

TEST(recovery_stale_to_fix) {
  bootWithOled();
  Gps g;
  g.run(1500);
  g.quality = 0;
  g.run(7000);
  CHECK_CONTAINS(sim::serialOut, "gps FIX -> STALE");
  g.quality = 1;
  g.run(1500);
  CHECK_CONTAINS(sim::serialOut, "gps STALE -> FIX sats=8 hdop=0.9\r\n");
  CHECK_CONTAINS(scr(), "\nFIX\n");
  CHECK_CONTAINS(scr(), "\nSAT 8 HDOP 0.9\n");
}

TEST(recovery_no_data_to_stale_to_fix_after_cable_pulled) {
  bootWithOled();
  Gps g;
  g.run(1500);
  sim::runFor(8000);  // GPS silent
  CHECK_CONTAINS(sim::serialOut, "gps FIX -> NO_DATA");
  sim::gpsIn += RMC_VOID;
  sim::gpsIn += GGA_NOFIX;
  sim::runFor(300);
  CHECK_CONTAINS(sim::serialOut, "gps NO_DATA -> STALE");
  g.pushed = false;
  g.run(1500);
  CHECK_CONTAINS(sim::serialOut, "gps STALE -> FIX");
}

TEST(sentence_split_across_gps_reads_is_assembled) {
  bootWithOled();
  std::string a = RMC_FIX, b = GGA_FIX;
  sim::gpsIn += a.substr(0, 25);
  sim::runFor(300);
  CHECK_NOT_CONTAINS(sim::serialOut, "gps ");
  sim::gpsIn += a.substr(25) + b.substr(0, 40);
  sim::runFor(300);
  sim::gpsIn += b.substr(40);
  sim::runFor(300);
  CHECK_CONTAINS(sim::serialOut, "gps NO_DATA -> NO_FIX");
  CHECK_CONTAINS(sim::serialOut, "gps NO_FIX -> FIX sats=8");
}

TEST(rmc_gga_bad_checksum_never_makes_a_fix) {
  bootWithOled();
  std::string bad = RMC_FIX;
  bad.replace(bad.find("*5D"), 3, "*5C");
  for (int i = 0; i < 4; i++) {
    sim::gpsIn += bad;
    sim::gpsIn += GGA_FIX;
    sim::runFor(1000);
  }
  CHECK_NOT_CONTAINS(sim::serialOut, "-> FIX");
  CHECK_CONTAINS(status(), "nmea_bad=4");
}

TEST(gn_talker_sentences_give_fix) {
  bootWithOled();
  for (int i = 0; i < 2; i++) {
    sim::gpsIn += line("GNRMC,060000.00,A,2743.03200,N,08519.44000,E,0.0,0.0,161126,,,A");
    sim::gpsIn += line("GNGGA,060000.00,2743.03200,N,08519.44000,E,1,08,0.90,1400.0,M,-41.0,M,,");
    sim::runFor(1000);
  }
  CHECK_CONTAINS(sim::serialOut, "gps NO_FIX -> FIX");
}

TEST(tft_shows_speed_white_then_orange_when_stale) {
  bootWithOled();
  Gps g;
  g.kmh = 48.6;
  g.run(2000);
  CHECK_CONTAINS(scr(), " 49\n");
  CHECK_CONTAINS(sim::serialOut, "tft T 8 16 8 8 ffff -  49\r\n");  // white while FIX
  sim::serialOut.clear();
  g.quality = 0;
  g.run(7000);
  CHECK_CONTAINS(scr(), " 49\n");
  CHECK_CONTAINS(sim::serialOut, "tft T 8 16 8 8 fc60 -  49\r\n");  // orange while STALE
  CHECK_CONTAINS(scr(), "\nSTALE\n");
}

TEST(fast_led_only_in_no_data) {
  bootWithOled();
  Gps g;
  g.run(5000);
  unsigned long t0 = sim::now;
  g.run(4000);
  CHECK(sim::togglesBetween(21, t0, sim::now) <= 5);
  t0 = sim::now;
  sim::runFor(6000);  // silence -> NO_DATA after 3 s
  CHECK(sim::togglesBetween(21, t0 + 3500, sim::now) >= 9);
}

TEST(chip_temp_logged_at_boot_and_every_60s) {
  sim::chipTempC = 41.0f;
  bootWithOled();
  CHECK_CONTAINS(sim::serialOut, "chip temp=41.0C");
  sim::runFor(59000);
  CHECK_EQ(count(sim::serialOut, "chip temp="), 1);
  sim::runFor(1500);
  CHECK_EQ(count(sim::serialOut, "chip temp="), 2);
}

// ---------------- FIX qualification: GGA age / RMC-only / short RMC ----------------

namespace {
// One 1 Hz cycle at the current time: optional RMC and GGA.
void cycle(bool rmc, bool gga, int sats = 8) {
  if (rmc) sim::gpsIn += rmcLine(27.7172, 85.324, 20.0, 0, true);
  if (gga) sim::gpsIn += ggaLine(27.7172, 85.324, 1, sats, 0.9);
}
}  // namespace

TEST(stale_exactly_5s_after_last_good_gga_when_stream_turns_rmc_only) {
  bootWithOled();
  sim::runFor(100);
  for (int i = 0; i < 2; i++) { cycle(true, true); sim::runFor(1000); }
  CHECK_CONTAINS(sim::serialOut, "gps NO_FIX -> FIX");
  unsigned long lastGga = 1100;  // arrival of the second (last) GGA
  for (int i = 0; i < 4; i++) { cycle(true, false); sim::runFor(1000); }  // RMC only, still status A
  sim::runFor(lastGga + 4990 - sim::now);
  CHECK_NOT_CONTAINS(sim::serialOut, "FIX -> STALE");
  cycle(true, false);
  sim::runFor(lastGga + 5002 - sim::now);
  CHECK_CONTAINS(sim::serialOut, "gps FIX -> STALE");
  for (int i = 0; i < 5; i++) { cycle(true, false); sim::runFor(1000); }
  CHECK_NOT_CONTAINS(sim::serialOut, "STALE -> FIX");  // RMC alone never brings it back
  cycle(true, true);
  sim::runFor(200);
  CHECK_CONTAINS(sim::serialOut, "gps STALE -> FIX");
}

TEST(gga_only_stream_does_not_keep_fix_with_a_frozen_speed) {
  bootWithOled();
  for (int i = 0; i < 2; i++) { cycle(true, true); sim::runFor(1000); }
  for (int i = 0; i < 7; i++) { cycle(false, true); sim::runFor(1000); }
  CHECK_CONTAINS(sim::serialOut, "gps FIX -> STALE");
}

TEST(gga_older_than_1500ms_does_not_pair_with_a_new_rmc) {
  bootWithOled();
  sim::runFor(100);
  sim::gpsIn += ggaLine(27.7172, 85.324, 1, 8, 0.9);  // good GGA, no RMC yet
  sim::runFor(1501);
  sim::gpsIn += rmcLine(27.7172, 85.324, 20.0);
  sim::runFor(200);
  CHECK_NOT_CONTAINS(sim::serialOut, "-> FIX");
  sim::gpsIn += ggaLine(27.7172, 85.324, 1, 8, 0.9);  // fresh GGA pairs with the 200 ms old RMC
  sim::runFor(50);
  CHECK_CONTAINS(sim::serialOut, "gps NO_FIX -> FIX");
}

TEST(short_rmc_does_not_refresh_the_fix) {
  bootWithOled();
  sim::runFor(100);
  for (int i = 0; i < 2; i++) { cycle(true, true); sim::runFor(1000); }
  unsigned long lastGga = 1100;
  for (int i = 0; i < 8; i++) {
    sim::gpsIn += line("GPRMC,060000.00,A,2743.03200,N,08519.44000,E");  // truncated: 7 fields
    sim::gpsIn += ggaLine(27.7172, 85.324, 1, 8, 0.9);                    // GGA still good
    sim::runFor(1000);
  }
  CHECK_CONTAINS(sim::serialOut, "gps FIX -> STALE");
  CHECK(lastGga + 5000 < sim::now);
  CHECK_CONTAINS(status(), "nmea_malformed=8");
}

// ---------------- GPS config / UART ----------------

TEST(gps_config_pubx_lines_sent_when_gps_first_talks) {
  bootWithOled();
  CHECK_EQ(sim::gpsOut.size(), (size_t)0);  // nothing until the GPS is heard
  cycle(true, true);
  sim::runFor(100);
  CHECK_CONTAINS(sim::serialOut, "gps cfg sent\r\n");
  // independently checksummed with tt::line(): GLL/VTG off everywhere, GSV/GSA on (UART1, rate 1)
  for (const char *m : {"GLL", "VTG"})
    CHECK_CONTAINS(sim::gpsOut, line(std::string("PUBX,40,") + m + ",0,0,0,0,0,0"));
  for (const char *m : {"GSV", "GSA"})
    CHECK_CONTAINS(sim::gpsOut, line(std::string("PUBX,40,") + m + ",0,1,0,0,0,0"));
  CHECK_CONTAINS(sim::gpsOut, "$PUBX,40,GLL,0,0,0,0,0,0*5C\r\n");
  CHECK_CONTAINS(sim::gpsOut, "$PUBX,40,VTG,0,0,0,0,0,0*5E\r\n");
  CHECK_NOT_CONTAINS(sim::gpsOut, "GSV,0,0,0,0,0,0");  // satellites in view no longer turned off
  CHECK_NOT_CONTAINS(sim::gpsOut, "GSA,0,0,0,0,0,0");
  CHECK_EQ(count(sim::gpsOut, "$PUBX"), 4);
  for (int i = 0; i < 5; i++) { cycle(true, true); sim::runFor(1000); }
  CHECK_EQ(count(sim::serialOut, "gps cfg sent"), 1);  // not repeated while data flows
}

TEST(gps_config_resent_when_data_returns_after_no_data) {
  bootWithOled();
  cycle(true, true);
  sim::runFor(5000);  // silent -> NO_DATA
  CHECK_CONTAINS(sim::serialOut, "-> NO_DATA");
  cycle(true, true);  // GPS power-cycled: back, with its default messages again
  sim::runFor(100);
  CHECK_EQ(count(sim::serialOut, "gps cfg sent"), 2);
  CHECK_EQ(count(sim::gpsOut, "$PUBX"), 8);
}

TEST(gps_uart_rx_buffer_is_4k) {
  bootWithOled();
  CHECK_EQ(sim::gpsRxBuf, (size_t)4096);
}

TEST(tft_no_fix_shows_sat_count) {
  bootWithOled();
  for (int i = 0; i < 2; i++) {
    sim::gpsIn += ggaLine(27.7172, 85.324, 0, 12, 0.9);
    sim::runFor(1000);
  }
  CHECK_CONTAINS(scr(), "\nNO_FIX\n");
  CHECK_CONTAINS(scr(), "\nSAT 12 HDOP 0.9\n");
}
