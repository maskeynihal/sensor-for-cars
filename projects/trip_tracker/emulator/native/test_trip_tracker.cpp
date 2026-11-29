// Native smoke tests for trip_tracker. Compiled against the real .ino with
// the mocks in tools/native/mocks. Run: make test P=trip_tracker
// Smoke tests: prove the main paths are wired. The detailed suite is in
// test_nmea / test_gps / test_accel / test_events / test_cal / test_trip / test_web.
#include "hwtest.h"

#include <WebServer.h>
#include "DIYables_TFT_SPI.h"

namespace {

std::string scr() { return "\n" + tftmock::screen(); }
std::string status() {
  sim::serialOut.clear();
  sim::serialIn += "status\n";
  sim::runFor(30);
  return sim::serialOut;
}

const char *RMC_FIX = "$GPRMC,060000.00,A,2743.03200,N,08519.44000,E,0.0,0.0,161126,,,A*5D\r\n";
const char *GGA_FIX = "$GPGGA,060000.00,2743.03200,N,08519.44000,E,1,08,0.90,1400.0,M,-41.0,M,,*40\r\n";
const char *RMC_VOID = "$GPRMC,060003.00,V,,,,,,,161126,,,N*7B\r\n";
const char *GGA_VOID = "$GPGGA,060003.00,,,,,0,00,99.99,,,,,,*63\r\n";  // correct 15-field no-fix GGA

// GY-61 at rest, flat: X = Y = zero-g, Z = +1 g (nominal 1650 mV, 330 mV/g).
void accelAtRest() {
  sim::analogMv[4] = 1650;
  sim::analogMv[5] = 1650;
  sim::analogMv[6] = 1980;
}

void bootWithOled() {
  accelAtRest();
  setup();
}

}  // namespace

TEST(boot_message_and_wifi) {
  bootWithOled();
  CHECK_CONTAINS(sim::serialOut, "trip_tracker boot ok");
  CHECK_CONTAINS(sim::serialOut, "wifi ap trip_tracker 192.168.4.1");
  CHECK_CONTAINS(sim::serialOut, "cal nominal");
  CHECK_NOT_CONTAINS(sim::serialOut, "oled");  // no I2C display any more
  CHECK_EQ(sim::gpsBaud, 9600UL);
  CHECK_EQ(sim::gpsRxPin, 18);
  CHECK_EQ(sim::gpsTxPin, 17);
}

TEST(boot_needs_nothing_on_i2c) {
  accelAtRest();  // empty I2C bus: the TFT is on SPI and cannot be detected
  setup();
  sim::runFor(1500);
  CHECK_NOT_CONTAINS(sim::serialOut, "missing");
  CHECK_CONTAINS(sim::serialOut, "trip_tracker boot ok");
  CHECK_CONTAINS(sim::serialOut, "heartbeat 1");
  CHECK_CONTAINS(status(), " tft=1 ");
}

TEST(gps_no_data_shows_on_tft_and_fast_led) {
  bootWithOled();
  sim::runFor(2000);
  CHECK_CONTAINS(scr(), "\nNO_DATA\n");
  CHECK(sim::togglesBetween(21, 0, 2000) >= 9);  // 200 ms toggles
}

TEST(gps_fix_from_nmea) {
  bootWithOled();
  sim::runFor(100);
  sim::gpsIn += RMC_FIX;
  sim::gpsIn += GGA_FIX;
  sim::runFor(1100);
  CHECK_CONTAINS(sim::serialOut, "gps NO_DATA -> NO_FIX sats=0");
  CHECK_CONTAINS(sim::serialOut, "gps NO_FIX -> FIX sats=8 hdop=0.9");
  CHECK_CONTAINS(sim::serialOut, "fix lat=27.717200 lon=85.324000 kmh=0.0 crs=0 sats=8");
  CHECK_CONTAINS(scr(), "\nFIX\n");
  CHECK_CONTAINS(scr(), "\nSAT 8 HDOP 0.9\n");
  sim::HttpResponse r = sim::httpGet("/api/status");
  CHECK_EQ(r.code, 200);
  CHECK_CONTAINS(r.body, "\"gps\":\"FIX\"");
  CHECK_CONTAINS(r.body, "\"lat\":27.717200");
}

TEST(gps_void_sentences_go_stale_after_fix) {
  bootWithOled();
  sim::gpsIn += RMC_FIX;
  sim::gpsIn += GGA_FIX;
  sim::runFor(1000);
  for (int i = 0; i < 7; i++) {
    sim::gpsIn += RMC_VOID;
    sim::gpsIn += GGA_VOID;
    sim::runFor(1000);
  }
  CHECK_CONTAINS(sim::serialOut, "gps FIX -> STALE");
  CHECK_NOT_CONTAINS(sim::serialOut, "-> NO_DATA");
}

TEST(brake_event_without_gps_is_flagged) {
  bootWithOled();
  sim::runFor(1000);
  sim::analogMv[4] = 1511;  // about -0.42 g on X
  sim::runFor(1200);
  sim::analogMv[4] = 1650;
  sim::runFor(500);
  CHECK_CONTAINS(sim::serialOut, "event BRAKE g=-0.4");
  CHECK_CONTAINS(sim::serialOut, "flags=uncal,nogps");
  CHECK_CONTAINS(sim::httpGet("/api/status").body, "\"brake\":1");
}

TEST(short_brake_spike_is_ignored) {
  bootWithOled();
  sim::runFor(1000);
  sim::analogMv[4] = 1400;  // -0.76 g but only 100 ms (pothole)
  sim::runFor(100);
  sim::analogMv[4] = 1650;
  sim::runFor(1000);
  CHECK_NOT_CONTAINS(sim::serialOut, "event BRAKE");
}

TEST(accel_rail_fault) {
  bootWithOled();
  sim::runFor(500);
  sim::analogMv[5] = 12;  // Y wire broken
  sim::runFor(500);
  CHECK_CONTAINS(sim::serialOut, "acc UNCAL -> FAULT_RAIL axis=y mv=12");
  CHECK_CONTAINS(scr(), "ACC FAULT_RAIL");
}

TEST(dashboard_page_served) {
  bootWithOled();
  sim::HttpResponse r = sim::httpGet("/");
  CHECK_EQ(r.code, 200);
  CHECK(r.contentType == "text/html");
  CHECK_CONTAINS(r.body, "/api/status");
  CHECK_EQ(sim::httpGet("/nope").code, 404);
}
