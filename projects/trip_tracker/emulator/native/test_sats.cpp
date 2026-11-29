// Satellite view on the console: "sat ..." line, raw view=/heard= tail, expiry,
// and the last-event text after a reboot.
#include "tt_common.h"

using namespace tt;

namespace {
const char *SAT11 =
    "sat view=11 heard=5 strong=3 best=46 mode=1 used=0 "
    "list=1:46,2:-,12:29,14:30,15:-,17:12,19:-,22:-,24:41,25:-,32:-\r\n";

std::string lastLine(const std::string &prefix) {
  size_t p = sim::serialOut.rfind(prefix);
  if (p == std::string::npos) return "";
  size_t e = sim::serialOut.find("\r\n", p);
  return e == std::string::npos ? "" : sim::serialOut.substr(p, e - p);
}
}  // namespace

TEST(sat_line_exact_format_no_fix) {
  bootWithOled();
  Gps g = noFixGps(gsv11() + gsaNoFix());
  g.run(2500);
  CHECK_CONTAINS(sim::serialOut, SAT11);
  CHECK_CONTAINS(sim::serialOut, "gps NO_DATA -> NO_FIX");
}

TEST(sat_line_used_and_mode_from_gsa) {
  bootWithOled();
  Gps g;  // fix
  g.extra = gsv11() + gsa3d();
  g.run(2500);
  CHECK_CONTAINS(sim::serialOut,
                 "sat view=11 heard=5 strong=3 best=46 mode=3 used=4 "
                 "list=1:46,2:-,12:29,14:30,15:-,17:12,19:-,22:-,24:41,25:-,32:-\r\n");
}

TEST(sat_line_not_printed_without_gsv_or_gsa) {
  bootWithOled();
  Gps g;
  g.run(5000);
  CHECK_NOT_CONTAINS(sim::serialOut, "sat view=");
}

TEST(sat_line_only_when_changed_at_most_1hz) {
  bootWithOled();
  Gps g = noFixGps(gsv11() + gsaNoFix());
  g.run(6000);
  CHECK_EQ(count(sim::serialOut, "sat view="), 1);
  // SNR of PRN 17 changes every push: one line per second, never more
  sim::serialOut.clear();
  for (int i = 0; i < 5; i++) {
    char b[80];
    std::snprintf(b, sizeof b, "GPGSV,1,1,01,17,55,045,%02d", 10 + i);
    g.extra = line(b);
    g.run(1000);
  }
  int n = count(sim::serialOut, "sat view=");
  CHECK(n >= 4 && n <= 5);
  CHECK_CONTAINS(sim::serialOut, "sat view=1 heard=1 strong=0 best=14 mode=1 used=0 list=17:14\r\n");
}

TEST(sat_line_and_table_expire_5s_after_gsv_stops) {
  bootWithOled();
  Gps g = noFixGps(gsv11() + gsaNoFix());
  g.run(3000);
  CHECK_CONTAINS(sim::serialOut, SAT11);
  g.extra.clear();  // GPS keeps talking RMC/GGA only
  unsigned long stopped = sim::now;
  g.run(4500);
  CHECK_NOT_CONTAINS(sim::serialOut, "sat view=0");  // < 5 s: still shown
  g.run(2600);
  CHECK_CONTAINS(sim::serialOut, "sat view=0 heard=0 strong=0 best=-- mode=-- used=0 list=--\r\n");
  CHECK(sim::now - stopped <= 7200);
  CHECK_CONTAINS(lastLine("raw t="), " view=0 heard=0");
}

TEST(sat_incomplete_groups_do_not_keep_table_alive) {
  bootWithOled();
  Gps g = noFixGps(gsv11());
  g.run(2500);
  CHECK_CONTAINS(sim::serialOut, "sat view=11 heard=5");
  // part 3 never arrives from now on
  g.extra = line("GPGSV,3,1,11,01,40,083,46,02,17,308,,12,07,344,29,14,22,228,30") +
            line("GPGSV,3,2,11,15,10,120,,17,55,045,12,19,33,250,,22,05,010,");
  g.run(8000);
  CHECK_CONTAINS(sim::serialOut, "sat view=0 heard=0 strong=0 best=-- mode=-- used=0 list=--\r\n");
}

TEST(sat_raw_line_ends_with_view_and_heard) {
  bootWithOled();
  Gps g = noFixGps(gsv11());
  g.run(2600);
  std::string l = lastLine("raw t=");
  const std::string tail = " cli=0 view=11 heard=5";
  CHECK(l.size() > tail.size() && l.compare(l.size() - tail.size(), tail.size(), tail) == 0);
}

TEST(sat_line_24_entries_fits) {
  bootWithOled();
  std::string grp;
  for (int part = 1; part <= 6; part++) {
    char b[120];
    int p0 = 100 + (part - 1) * 4;
    std::snprintf(b, sizeof b, "GPGSV,6,%d,24,%d,10,010,40,%d,10,010,41,%d,10,010,42,%d,10,010,43", part, p0, p0 + 1,
                  p0 + 2, p0 + 3);
    grp += line(b);
  }
  Gps g = noFixGps(grp);
  g.run(2500);
  std::string l = lastLine("sat view=");
  CHECK_CONTAINS(l, "sat view=24 heard=24 strong=24 best=43 mode=-- used=0 list=100:40,101:41,");
  CHECK_CONTAINS(l, ",123:43");
  CHECK_EQ(count(l, ":"), 24);
}

TEST(sat_gsv_and_gsa_stream_is_not_malformed) {
  bootWithOled();
  Gps g = noFixGps(gsv11() + gsaNoFix());
  g.run(3500);
  std::string s = status();
  CHECK_CONTAINS(s, "nmea_malformed=0");
}

// ---- last event after a reboot (counts restored, text not persisted) ----

TEST(last_event_after_reboot_says_before_reboot_then_live_then_reset) {
  Trip t;
  t.events[0] = 2;
  putTrip(t);
  bootWithOled();
  sim::runFor(600);
  CHECK_CONTAINS(scr(), "\nlast event before reboot\n");
  CHECK_NOT_CONTAINS(scr(), "no events yet");
  CHECK_CONTAINS(sim::serialOut, "tft T 150 246 2 2 7bcf - last event before reboot\r\n");  // grey
  // an event this boot replaces it
  sim::runFor(2000);
  sim::analogMv[4] = 1452;  // -0.6 g brake, no GPS
  sim::runFor(1000);
  sim::analogMv[4] = 1650;
  sim::runFor(600);
  CHECK_CONTAINS(sim::serialOut, "event BRAKE");
  CHECK_CONTAINS(scr(), "\nBRAKE -0.");
  CHECK_NOT_CONTAINS(scr(), "before reboot");
  // trip reset: counts 0 -> no events yet
  sim::serialIn += "trip reset\n";
  sim::runFor(600);
  CHECK_CONTAINS(scr(), "\nno events yet\n");
}

TEST(last_event_fresh_trip_says_no_events_yet) {
  Trip t;
  t.distM = 500;
  putTrip(t);
  bootWithOled();
  sim::runFor(600);
  CHECK_CONTAINS(scr(), "\nno events yet\n");
}
