// TFT dashboard (ILI9488 480x320) and its serial draw-op mirror ("tft ..." lines).
#include <sstream>
#include <vector>

#include "tt_common.h"

using namespace tt;

namespace {
void cmd(const std::string &c, unsigned long ms = 60) {
  sim::serialIn += c + "\n";
  sim::runFor(ms);
}

// Every "tft <op> ..." line in `out` (without \r\n), in order.
std::vector<std::string> ops(const std::string &out) {
  std::vector<std::string> v;
  size_t p = 0;
  while (p < out.size()) {
    size_t e = out.find("\r\n", p);
    if (e == std::string::npos) e = out.size();
    std::string l = out.substr(p, e - p);
    if (l.rfind("tft ", 0) == 0 && l != "tft sync" && l.rfind("tft mirror", 0) != 0) v.push_back(l);
    p = e + 2;
  }
  return v;
}

// Checks one op line: known op, right field count, everything inside 480x320.
bool opInBounds(const std::string &l, std::string &why) {
  std::istringstream in(l);
  std::string tag, op;
  in >> tag >> op;
  auto inX = [](long v) { return v >= 0 && v < 480; };
  auto inY = [](long v) { return v >= 0 && v < 320; };
  auto hex4 = [](const std::string &c) {
    return c.size() == 4 && c.find_first_not_of("0123456789abcdef") == std::string::npos;
  };
  std::string c;
  if (l.size() >= 400) { why = "too long"; return false; }
  if (op == "F") { in >> c; return hex4(c) || (why = "colour", false); }
  if (op == "R" || op == "r") {
    long x, y, w, h;
    if (!(in >> x >> y >> w >> h >> c) || !hex4(c)) { why = "fields"; return false; }
    if (!(inX(x) && inY(y) && w > 0 && h > 0 && x + w <= 480 && y + h <= 320)) { why = "rect out"; return false; }
    return true;
  }
  if (op == "L") {
    long x0, y0, x1, y1;
    if (!(in >> x0 >> y0 >> x1 >> y1 >> c) || !hex4(c)) { why = "fields"; return false; }
    if (!(inX(x0) && inY(y0) && inX(x1) && inY(y1))) { why = "line out"; return false; }
    return true;
  }
  if (op == "C" || op == "c") {
    long x, y, r;
    if (!(in >> x >> y >> r >> c) || !hex4(c)) { why = "fields"; return false; }
    if (!(r > 0 && x - r >= 0 && x + r < 480 && y - r >= 0 && y + r < 320)) { why = "circle out"; return false; }
    return true;
  }
  if (op == "T") {
    long x, y, sx, sy;
    std::string fg, bg;
    if (!(in >> x >> y >> sx >> sy >> fg >> bg) || !hex4(fg) || !(bg == "-" || hex4(bg))) { why = "fields"; return false; }
    // text = rest after exactly one space
    size_t n = 0, pos = 0;
    for (int k = 0; k < 8; k++) { pos = l.find(' ', pos) + 1; }
    std::string text = l.substr(pos);
    n = text.size();
    if (n == 0 || n > 40) { why = "text len"; return false; }
    if (!(inX(x) && inY(y) && x + 6 * sx * (long)n <= 480 + sx && y + 8 * sy <= 320)) { why = "text out"; return false; }
    return true;
  }
  why = "unknown op";
  return false;
}

void checkAllInBounds(const std::vector<std::string> &v) {
  for (const std::string &l : v) {
    std::string why;
    if (!opInBounds(l, why)) {
      std::printf("    bad op (%s): %s\n", why.c_str(), l.c_str());
      CHECK(false);
    }
  }
}

int countPrefix(const std::vector<std::string> &v, const std::string &p) {
  int n = 0;
  for (const std::string &l : v) if (l.rfind(p, 0) == 0) n++;
  return n;
}
}  // namespace

TEST(tft_boot_draws_full_screen_first_op_is_fill) {
  bootWithOled();
  std::vector<std::string> v = ops(sim::serialOut);
  CHECK(v.size() > 30);
  CHECK(v[0] == "tft F 0000");
  CHECK_EQ(countPrefix(v, "tft F"), 1);
  CHECK_EQ(countPrefix(v, "tft T"), 17);  // km/h + 16 widgets
  checkAllInBounds(v);
  CHECK_EQ(tftmock::backlight, 255);
}

TEST(tft_text_op_format_exact) {
  bootWithOled();
  CHECK_CONTAINS(sim::serialOut, "tft T 168 64 2 2 7bcf - km/h\r\n");
  CHECK_CONTAINS(sim::serialOut, "tft R 240 8 120 28 e0e3\r\ntft T 246 14 2 2 ffff - NO_DATA\r\n");
  CHECK_CONTAINS(sim::serialOut, "tft R 8 16 156 64 0000\r\ntft T 8 16 8 8 7bcf -  --\r\n");  // text keeps its leading space
  CHECK_CONTAINS(sim::serialOut, "tft L 0 134 479 134 422b\r\n");
  CHECK_CONTAINS(sim::serialOut, "tft R 0 270 480 50 10c7\r\n");
  CHECK_CONTAINS(sim::serialOut, "tft C 72 204 56 422b\r\n");
}

TEST(tft_nothing_emitted_when_nothing_changes) {
  bootWithOled();
  sim::runFor(600);  // first accel samples: g numbers + dot appear
  sim::serialOut.clear();
  sim::runFor(4000);
  CHECK_EQ((int)ops(sim::serialOut).size(), 0);
  CHECK_CONTAINS(sim::serialOut, "heartbeat");
}

TEST(tft_widget_change_emits_only_that_widget) {
  bootWithOled();
  sim::runFor(600);
  sim::serialOut.clear();
  sim::analogMv[4] = mvOf(0.30);  // +0.30 g forward
  sim::runFor(3000);
  std::vector<std::string> v = ops(sim::serialOut);
  CHECK_CONTAINS(sim::serialOut, "tft R 150 146 186 18 0000\r\ntft T 150 146 2 2 ffff - G LON +0.30\r\n");
  CHECK_EQ(countPrefix(v, "tft F"), 0);
  CHECK_EQ(countPrefix(v, "tft T 150 170"), 0);  // G LAT unchanged
  CHECK_EQ(countPrefix(v, "tft T 240"), 0);      // GPS widgets unchanged
  // ball: dot moved up by 0.30 * 56 = 17 px (erase old, ring, crosshair, new dot)
  CHECK_CONTAINS(sim::serialOut, "tft c 72 187 6 fee0\r\n");
  CHECK_CONTAINS(scr(), "G LON +0.30\n");
  checkAllInBounds(v);
}

TEST(tft_widget_redraws_at_most_4_per_second) {
  bootWithOled();
  sim::runFor(600);
  sim::analogMvFn = [](uint8_t pin) {  // X ramps ~0.6 g/s: G LON changes on every 250 ms check
    if (pin == 4) return 1650 + (int)((sim::now / 5) % 600);
    return pin == 6 ? 1980 : 1650;
  };
  sim::serialOut.clear();
  sim::runFor(4000);
  int n = countPrefix(ops(sim::serialOut), "tft T 150 146");
  CHECK(n >= 14 && n <= 17);
}

TEST(tft_ball_dot_clamped_to_ring_and_hidden_on_fault) {
  bootWithOled();
  sim::runFor(600);
  sim::analogMv[5] = mvOf(-1.4);  // hard right: lat -1.4 g (still inside the rail limits)
  sim::runFor(1500);
  CHECK_CONTAINS(sim::serialOut, "tft c 128 204 6 fee0\r\n");  // cx + r: on the ring, not past it
  sim::analogMv[5] = 12;                                         // Y wire broken -> FAULT_RAIL
  sim::serialOut.clear();
  sim::runFor(1000);
  std::vector<std::string> v = ops(sim::serialOut);
  CHECK_CONTAINS(sim::serialOut, "tft c 128 204 6 0000\r\n");  // old dot erased
  CHECK_EQ(countPrefix(v, "tft c") , 1);                         // no new dot
  CHECK_CONTAINS(scr(), "\nG LON --\n");
  CHECK_CONTAINS(scr(), "\nG LAT --\n");
  CHECK_CONTAINS(scr(), "\nACC FAULT_RAIL\n");
  CHECK_CONTAINS(sim::serialOut, "tft T 150 194 2 2 e0e3 - ACC FAULT_RAIL\r\n");
}

TEST(tft_sync_replays_full_screen) {
  bootWithOled();
  Gps g;
  g.kmh = 48.6;
  g.course = 92;
  g.run(3000);
  sim::serialOut.clear();
  cmd("tft sync");
  std::vector<std::string> v = ops(sim::serialOut);
  CHECK(v[0] == "tft F 0000");
  CHECK_EQ(countPrefix(v, "tft T"), 17);
  CHECK_CONTAINS(sim::serialOut, "tft T 8 16 8 8 ffff -  49\r\n");
  CHECK_CONTAINS(sim::serialOut, "tft T 246 14 2 2 0000 - FIX\r\n");
  CHECK_CONTAINS(sim::serialOut, "tft T 240 66 2 2 ffff - HDG 092 E\r\n");
  CHECK_CONTAINS(sim::serialOut, "- LAT +27.71");
  // reply comes after the ops
  size_t reply = sim::serialOut.find("tft sync\r\n");
  CHECK(reply != std::string::npos);
  CHECK(reply > sim::serialOut.rfind("tft T "));
  checkAllInBounds(v);
  CHECK_CONTAINS(scr(), " 49\n");
}

TEST(tft_mirror_off_stops_lines_but_screen_updates_and_persists) {
  bootWithOled();
  sim::runFor(600);
  sim::serialOut.clear();
  cmd("tft mirror off");
  CHECK_CONTAINS(sim::serialOut, "tft mirror off\r\n");
  sim::analogMv[4] = mvOf(0.30);
  sim::runFor(3000);
  CHECK_EQ((int)ops(sim::serialOut).size(), 0);
  CHECK_CONTAINS(scr(), "G LON +0.30\n");  // the panel still draws
  cmd("tft sync");
  CHECK_CONTAINS(sim::serialOut, "tft sync\r\n");
  CHECK_EQ((int)ops(sim::serialOut).size(), 0);

  sim::serialOut.clear();
  setup();  // reboot: off is remembered
  sim::runFor(600);
  CHECK_EQ((int)ops(sim::serialOut).size(), 0);
  CHECK_CONTAINS(scr(), "ACC UNCAL\n");

  cmd("tft mirror on");
  CHECK_CONTAINS(sim::serialOut, "tft mirror on\r\n");
  sim::serialOut.clear();
  setup();  // reboot: on is remembered, boot draw is mirrored
  CHECK(ops(sim::serialOut)[0] == "tft F 0000");
}

TEST(tft_mirror_default_on_and_nvs_key) {
  bootWithOled();
  CHECK_CONTAINS(sim::serialOut, "tft F 0000\r\n");
  cmd("tft mirror off");
  CHECK(sim::prefs["trip"].count("tft_mir") == 1);
  CHECK_EQ((int)sim::prefs["trip"]["tft_mir"][0], 0);
  cmd("tft mirror on");
  CHECK_EQ((int)sim::prefs["trip"]["tft_mir"][0], 1);
}

TEST(tft_all_ops_in_bounds_while_driving) {
  bootWithOled();
  Gps g;
  g.kmh = 123.4;
  g.course = 359;
  g.move = true;
  sim::analogMvFn = [](uint8_t pin) {
    if (pin == 4) return 1650 + (int)((sim::now / 50) % 300) - 150;
    if (pin == 5) return 1650 - (int)((sim::now / 30) % 400) + 200;
    return 1980;
  };
  g.run(20000);
  checkAllInBounds(ops(sim::serialOut));
  CHECK_CONTAINS(scr(), "123\n");
  CHECK_CONTAINS(scr(), "HDG 359 N\n");
}

TEST(tft_mirror_bandwidth_while_driving_with_raw_20hz) {
  bootWithOled();
  cmd("raw 20");
  Gps g;
  g.kmh = 60;
  g.move = true;
  g.run(3000);
  sim::analogMvFn = [](uint8_t pin) {  // shaky road: every widget that can move, moves
    if (pin == 4) return 1650 + (int)((sim::now * 13) % 160) - 80;
    if (pin == 5) return 1650 + (int)((sim::now * 7) % 160) - 80;
    return 1980;
  };
  sim::serialOut.clear();
  g.run(10000);
  size_t tftBytes = 0;
  for (const std::string &l : ops(sim::serialOut)) tftBytes += l.size() + 2;
  size_t total = sim::serialOut.size();
  std::fprintf(stderr, "    tft %zu B/s, all serial %zu B/s\n", tftBytes / 10, total / 10);
  CHECK(tftBytes / 10 < 2500);
  CHECK(total / 10 < 9000);  // 115200 baud ~= 11520 B/s
}

TEST(status_reports_tft_always_1) {
  bootWithOled();
  CHECK_CONTAINS(status(), " wifi=1 tft=1 mvx=");
}

TEST(tft_heading_rounds_359_6_to_000_north) {
  bootWithOled();
  Gps g;
  g.kmh = 30;
  g.course = 359.6;
  g.run(2500);
  CHECK_CONTAINS(scr(), "\nHDG 000 N\n");
  CHECK_NOT_CONTAINS(scr(), "HDG 360");
}

TEST(tft_sync_burst_fits_serial_tx_buffer) {
  bootWithOled();
  Gps g;
  g.kmh = 123.4;
  g.run(3000);
  cmd("wifi pass correct horse battery staple and then some more words!");
  sim::serialOut.clear();
  cmd("tft sync", 5);
  size_t bytes = 0;
  for (const std::string &l : ops(sim::serialOut)) bytes += l.size() + 2;
  std::fprintf(stderr, "    tft sync burst %zu B\n", bytes);
  CHECK(bytes < 4096 - 400);  // whole redraw queues in SERIAL_TX_BUF with a raw line to spare
}

// ---------------- satellite signal bars ----------------
namespace {
// 11-sat group with PRN 17 at `snr17` dB (other SNRs as gsv11()).
std::string gsv11With17(int snr17) {
  char b[100];
  std::snprintf(b, sizeof b, "GPGSV,3,2,11,15,10,120,,17,55,045,%02d,19,33,250,,22,05,010,", snr17);
  return line("GPGSV,3,1,11,01,40,083,46,02,17,308,,12,07,344,29,14,22,228,30") + line(b) +
         line("GPGSV,3,3,11,24,62,180,41,25,12,090,,32,02,300,");
}
// Every SNR moves by 0..2 dB each epoch (real receivers jitter like this).
std::string gsvJitter(int epoch) {
  std::string s;
  const int prn[12] = {1, 2, 5, 7, 12, 14, 15, 17, 19, 22, 24, 25};
  for (int part = 0; part < 3; part++) {
    char b[120];
    int n = std::snprintf(b, sizeof b, "GPGSV,3,%d,12", part + 1);
    for (int i = 0; i < 4; i++) {
      int k = part * 4 + i;
      n += std::snprintf(b + n, sizeof b - n, ",%02d,40,100,%02d", prn[k], 18 + 3 * k + (epoch + k) % 3);
    }
    s += line(b);
  }
  return s;
}
}  // namespace

TEST(tft_sat_bars_big_view_while_no_fix) {
  bootWithOled();
  Gps g = noFixGps(gsv11() + gsaNoFix());
  g.run(3000);
  std::string s = scr();
  CHECK_CONTAINS(s, "\nSAT 5/11 best 46dB\n");
  CHECK_NOT_CONTAINS(s, "\nkm/h\n");   // speed area belongs to the bars
  CHECK_NOT_CONTAINS(s, "\n --\n");
  CHECK_CONTAINS(s, "\nNO_FIX\n");
  CHECK_CONTAINS(sim::serialOut, "tft R 8 8 228 120 0000\r\n");      // speed box cleared on NO_DATA -> NO_FIX
  CHECK_CONTAINS(sim::serialOut, "tft L 8 68 235 68 422b\r\n");      // 30 dB line
  CHECK_CONTAINS(sim::serialOut, "tft R 11 42 13 74 2bdf\r\n");      // PRN 1, 46 dB: blue
  CHECK_CONTAINS(sim::serialOut, "tft R 30 113 13 3 5acb\r\n");      // PRN 2, not heard: grey stub
  CHECK_CONTAINS(sim::serialOut, "tft R 49 70 13 46 fc60\r\n");      // PRN 12, 29 dB: orange
  CHECK_CONTAINS(sim::serialOut, "tft R 68 68 13 48 2bdf\r\n");      // PRN 14, exactly 30 dB: blue
  CHECK_CONTAINS(sim::serialOut, "tft T 15 119 1 1 7bcf - 1\r\n");   // PRN labels, size 1
  CHECK_CONTAINS(sim::serialOut, "tft T 50 119 1 1 7bcf - 12\r\n");
  for (const char *p : {"\n1\n", "\n2\n", "\n12\n", "\n14\n", "\n15\n", "\n17\n", "\n19\n", "\n22\n", "\n24\n", "\n25\n", "\n32\n"})
    CHECK_CONTAINS(s, p);
  checkAllInBounds(ops(sim::serialOut));
}

TEST(tft_sat_big_view_without_gsv_says_so) {
  bootWithOled();
  Gps g = noFixGps("");
  g.run(2500);
  CHECK_CONTAINS(scr(), "\nSAT -- no GSV data\n");
  CHECK_NOT_CONTAINS(sim::serialOut, "tft L 8 68 235 68");  // no bars, no 30 dB line
}

TEST(tft_sat_bars_compact_with_fix_used_are_green) {
  bootWithOled();
  Gps g;
  g.kmh = 48.6;
  g.extra = gsv11() + gsa3d();
  g.run(3000);
  std::string s = scr();
  CHECK_CONTAINS(s, "\nkm/h\n");
  CHECK_CONTAINS(s, " 49\n");
  CHECK_NOT_CONTAINS(s, "SAT 5/11");
  CHECK_CONTAINS(sim::serialOut, "tft L 8 99 235 99 422b\r\n");   // 30 dB line in the strip
  CHECK_CONTAINS(sim::serialOut, "tft R 11 89 13 28 06e0\r\n");   // PRN 1 used: green
  CHECK_CONTAINS(sim::serialOut, "tft R 30 114 13 3 5acb\r\n");   // PRN 2 stub
  CHECK_CONTAINS(sim::serialOut, "tft T 15 120 1 1 7bcf - 1\r\n");
  CHECK_CONTAINS(s, "\n24\n");
  checkAllInBounds(ops(sim::serialOut));
}

TEST(tft_sat_no_fix_to_fix_restores_speed_and_back) {
  bootWithOled();
  Gps g = noFixGps(gsv11() + gsaNoFix());
  g.run(3000);
  CHECK_CONTAINS(scr(), "SAT 5/11 best 46dB\n");
  sim::serialOut.clear();
  g.active = true;
  g.quality = 1;
  g.sats = 8;
  g.hdop = 0.9;
  g.kmh = 30;
  g.extra = gsv11() + gsa3d();
  g.run(2000);
  CHECK_CONTAINS(sim::serialOut, "gps NO_FIX -> FIX");
  CHECK_CONTAINS(sim::serialOut, "tft R 8 8 228 120 0000\r\ntft T 168 64 2 2 7bcf - km/h\r\n");
  CHECK_CONTAINS(scr(), "\nkm/h\n");
  CHECK_CONTAINS(scr(), " 30\n");
  CHECK_NOT_CONTAINS(scr(), "SAT 5/11");
  checkAllInBounds(ops(sim::serialOut));
}

TEST(tft_sat_one_snr_change_redraws_only_that_bar) {
  bootWithOled();
  Gps g = noFixGps(gsv11With17(12) + gsaNoFix());
  g.run(3000);
  sim::serialOut.clear();
  g.extra = gsv11With17(35) + gsaNoFix();
  g.run(2000);
  std::vector<std::string> v = ops(sim::serialOut);
  CHECK_CONTAINS(sim::serialOut, "tft R 103 36 19 80 0000\r\ntft L 103 68 121 68 422b\r\ntft R 106 60 13 56 2bdf\r\n");
  CHECK_EQ((int)v.size(), 3);  // column clear, line segment, bar: no labels, no summary (unchanged)
}

TEST(tft_sat_bars_redraw_at_most_once_per_second) {
  bootWithOled();
  Gps g = noFixGps("");
  g.run(1000);
  sim::serialOut.clear();
  for (int e = 0; e < 40; e++) {  // a new table every 250 ms (4 Hz)
    sim::gpsIn += gsvJitter(e);
    sim::runFor(250);
  }
  // PRN 1 (slot 0) bar changes with every table: one column clear per redraw, at most 1 Hz
  int n = countPrefix(ops(sim::serialOut), "tft R 8 36 19 80 ");
  CHECK(n >= 8 && n <= 10);
  int lines = count(sim::serialOut, "sat view=");
  CHECK(lines >= 8 && lines <= 10);  // the sat line is capped at 1 Hz too
}

TEST(tft_sat_more_than_12_shows_best_12_sorted_by_prn) {
  bootWithOled();
  std::string grp;
  for (int part = 1; part <= 4; part++) {
    char b[120];
    int n = std::snprintf(b, sizeof b, "GPGSV,4,%d,14", part);
    for (int i = 0; i < 4; i++) {
      int prn = (part - 1) * 4 + i + 1;
      if (prn > 14) break;
      if (prn <= 2) n += std::snprintf(b + n, sizeof b - n, ",%02d,10,100,", prn);  // not heard
      else n += std::snprintf(b + n, sizeof b - n, ",%02d,10,100,%02d", prn, 10 + prn);
    }
    grp += line(b);
  }
  Gps g = noFixGps(grp);
  g.run(3000);
  std::string s = scr();
  CHECK_CONTAINS(s, "SAT 12/14 best 24dB\n");
  CHECK_NOT_CONTAINS(s, "\n1\n");
  CHECK_NOT_CONTAINS(s, "\n2\n");
  CHECK_CONTAINS(s, "\n3\n");
  CHECK_CONTAINS(s, "\n14\n");
  CHECK_CONTAINS(sim::serialOut, "tft T 15 119 1 1 7bcf - 3\r\n");  // PRN 3 in slot 0
  checkAllInBounds(ops(sim::serialOut));
}

TEST(tft_sat_table_expiry_clears_bars) {
  bootWithOled();
  Gps g = noFixGps(gsv11() + gsaNoFix());
  g.run(3000);
  g.extra.clear();
  sim::serialOut.clear();
  g.run(7000);
  CHECK_CONTAINS(sim::serialOut, "tft R 8 28 228 100 0000\r\n");  // bar area wiped
  CHECK_CONTAINS(scr(), "\nSAT -- no GSV data\n");
  CHECK_NOT_CONTAINS(scr(), "\n24\n");
}

TEST(tft_sync_includes_sat_bars) {
  bootWithOled();
  Gps g = noFixGps(gsvJitter(0) + gsaNoFix());
  g.run(3000);
  sim::serialOut.clear();
  cmd("tft sync", 5);
  std::vector<std::string> v = ops(sim::serialOut);
  CHECK(v[0] == "tft F 0000");
  CHECK_CONTAINS(sim::serialOut, "tft L 8 68 235 68 422b\r\n");
  CHECK_CONTAINS(sim::serialOut, "- SAT 12/12 best ");
  CHECK_CONTAINS(sim::serialOut, "tft T 15 119 1 1 7bcf - 1\r\n");
  CHECK_NOT_CONTAINS(sim::serialOut, " - km/h\r\n");
  CHECK_EQ(countPrefix(v, "tft T"), 15 + 1 + 12);  // 15 widgets (no speed) + summary + 12 labels
  size_t bytes = 0;
  for (const std::string &l : v) bytes += l.size() + 2;
  std::fprintf(stderr, "    tft sync burst with 12 sats %zu B\n", bytes);
  CHECK(bytes < 4096 - 400);
  checkAllInBounds(v);
}

TEST(tft_mirror_bandwidth_fix_with_jittering_sats_and_raw_20hz) {
  bootWithOled();
  cmd("raw 20");
  Gps g;
  g.kmh = 60;
  g.move = true;
  g.extra = gsvJitter(0) + gsa3d();
  g.run(3000);
  sim::analogMvFn = [](uint8_t pin) {
    if (pin == 4) return 1650 + (int)((sim::now * 13) % 160) - 80;
    if (pin == 5) return 1650 + (int)((sim::now * 7) % 160) - 80;
    return 1980;
  };
  sim::serialOut.clear();
  for (int e = 1; e <= 10; e++) {
    g.extra = gsvJitter(e) + gsa3d();
    g.run(1000);
  }
  size_t tftBytes = 0;
  for (const std::string &l : ops(sim::serialOut)) tftBytes += l.size() + 2;
  size_t total = sim::serialOut.size();
  std::fprintf(stderr, "    fix+sats: tft %zu B/s, all serial %zu B/s\n", tftBytes / 10, total / 10);
  CHECK(tftBytes / 10 < 2500);
  CHECK(total / 10 < 9000);
}

TEST(tft_mirror_bandwidth_no_fix_with_jittering_sats) {
  bootWithOled();
  Gps g = noFixGps(gsvJitter(0) + gsaNoFix());
  g.run(3000);
  sim::serialOut.clear();
  for (int e = 1; e <= 10; e++) {
    g.extra = gsvJitter(e) + gsaNoFix();
    g.run(1000);
  }
  size_t tftBytes = 0;
  for (const std::string &l : ops(sim::serialOut)) tftBytes += l.size() + 2;
  std::fprintf(stderr, "    no fix+sats: tft %zu B/s, all serial %zu B/s\n", tftBytes / 10, sim::serialOut.size() / 10);
  CHECK(tftBytes / 10 < 1500);
}
