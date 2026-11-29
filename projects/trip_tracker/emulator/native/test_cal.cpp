// Tumble calibration over the serial console, NVS persistence, reject reasons.
#include "tt_common.h"

using namespace tt;

namespace {

const char *POS[6] = {"x+", "x-", "y+", "y-", "z+", "z-"};

// mV on the three pins for tumble position p, given per-axis zero/gain.
void setPos(int p, const float z[3], const float g[3]) {
  int axis = p / 2;
  for (int a = 0; a < 3; a++) sim::analogMv[4 + a] = (int)std::lround(z[a]);
  sim::analogMv[4 + axis] = (int)std::lround(z[axis] + ((p % 2) ? -g[axis] : g[axis]));
}

void capture(int p, const float z[3], const float g[3]) {
  setPos(p, z, g);
  sim::serialIn += std::string("cal ") + POS[p] + "\n";
  sim::runFor(2100);
}

void captureAll(const float z[3], const float g[3]) {
  for (int p = 0; p < 6; p++) capture(p, z, g);
}

const float NZ[3] = {1650, 1650, 1650};
const float NG[3] = {330, 330, 330};

void cmd(const char *c, unsigned long ms = 60) {
  sim::serialIn += std::string(c) + "\n";
  sim::runFor(ms);
}

}  // namespace

TEST(cal_guide_printed) {
  bootWithOled();
  cmd("cal");
  CHECK_CONTAINS(sim::serialOut, "cal tumble: warm up 5 min");
  CHECK_CONTAINS(sim::serialOut, "cal z+");
  CHECK_CONTAINS(sim::serialOut, "cal y-");
  CHECK_CONTAINS(sim::serialOut, "cal save");
}

TEST(capture_reports_averaged_mv_after_2s) {
  bootWithOled();
  sim::runFor(300);
  setPos(0, NZ, NG);
  cmd("cal x+", 200);
  CHECK_CONTAINS(sim::serialOut, "cal x+ capturing 2 s, keep still");
  CHECK_NOT_CONTAINS(sim::serialOut, "cal x+ mv=");
  sim::runFor(1700);
  CHECK_NOT_CONTAINS(sim::serialOut, "cal x+ mv=");  // 1.96 s in
  sim::runFor(300);
  CHECK_CONTAINS(sim::serialOut, "cal x+ mv=1980,1650,1650");
}

TEST(full_tumble_nominal_sensor_saves_ok) {
  bootWithOled();
  captureAll(NZ, NG);
  cmd("cal save");
  CHECK_CONTAINS(sim::serialOut, "cal tumble ok zx=1650 gx=330 zy=1650 gy=330 zz=1650 gz=330");
  CHECK_CONTAINS(sim::serialOut, "acc UNCAL -> OK");
  CHECK_CONTAINS(status(), "acc=OK");
  CHECK_CONTAINS(sim::httpGet("/api/status").body, "\"uncal\":false");
}

TEST(full_tumble_custom_sensor_changes_zero_and_gain) {
  bootWithOled();
  float z[3] = {1700, 1620, 1500}, g[3] = {300, 345, 360};
  captureAll(z, g);
  cmd("cal save");
  CHECK_CONTAINS(sim::serialOut, "cal tumble ok zx=1700 gx=300 zy=1620 gy=345 zz=1500 gz=360");
  // the new cal is applied: a reading of zero-g on X/Y and +1 g on Z reads 0/0/1
  sim::analogMv[4] = 1700;
  sim::analogMv[5] = 1620;
  sim::analogMv[6] = 1860;
  sim::runFor(1500);  // filter settles from the last tumble position
  CHECK_CONTAINS(status(), "acc=OK x=+0.00 y=+0.00 z=+1.00");
}

TEST(saved_cal_is_written_to_nvs) {
  bootWithOled();
  float z[3] = {1700, 1620, 1500}, g[3] = {300, 345, 360};
  captureAll(z, g);
  cmd("cal save");
  CHECK(sim::prefs["trip"].count("cal_ok") == 1);
  float zx;
  std::memcpy(&zx, sim::prefs["trip"]["zx"].data(), sizeof zx);
  CHECK_EQ((int)zx, 1700);
  float gz;
  std::memcpy(&gz, sim::prefs["trip"]["gz"].data(), sizeof gz);
  CHECK_EQ((int)gz, 360);
}

TEST(cal_persists_across_reboot_setup_again) {
  bootWithOled();
  float z[3] = {1700, 1620, 1500}, g[3] = {300, 345, 360};
  captureAll(z, g);
  cmd("cal save");
  sim::serialOut.clear();
  setup();  // simulated reboot: prefs survive (flash), sketch reloads them
  CHECK_CONTAINS(sim::serialOut, "cal loaded zx=1700 gx=300 zy=1620 gy=345 zz=1500 gz=360");
  CHECK_NOT_CONTAINS(sim::serialOut, "cal nominal");
}

TEST(cal_loaded_on_fresh_boot_from_prefilled_nvs_gives_ok_state) {
  float z[3] = {1700, 1620, 1500}, g[3] = {300, 345, 360};
  putCal(z, g);
  bootWithOled();
  CHECK_CONTAINS(sim::serialOut, "cal loaded zx=1700 gx=300 zy=1620 gy=345 zz=1500 gz=360");
  sim::runFor(300);
  CHECK_CONTAINS(status(), "acc=OK");
}

TEST(corrupt_nvs_cal_gain_out_of_window_falls_back_to_nominal) {
  float z[3] = {1650, 1650, 1650}, g[3] = {330, 269, 330};
  putCal(z, g);
  bootWithOled();
  CHECK_CONTAINS(sim::serialOut, "cal nominal");
  sim::runFor(300);
  CHECK_CONTAINS(status(), "acc=UNCAL");
}

TEST(nvs_cal_gain_window_edges_270_and_360_load) {
  float z[3] = {1650, 1650, 1650}, g[3] = {270, 360, 330};
  putCal(z, g);
  bootWithOled();
  CHECK_CONTAINS(sim::serialOut, "cal loaded");
}

TEST(nvs_cal_gain_361_rejected_on_load) {
  float z[3] = {1650, 1650, 1650}, g[3] = {330, 361, 330};
  putCal(z, g);
  bootWithOled();
  CHECK_CONTAINS(sim::serialOut, "cal nominal");
}

TEST(nvs_cal_flag_without_values_loads_nominal) {
  putPref("cal_ok", (uint8_t)1);
  bootWithOled();
  CHECK_CONTAINS(sim::serialOut, "cal nominal");
}

TEST(cal_clear_returns_to_nominal_and_removes_flag) {
  putNominalCal();
  bootWithOled();
  sim::runFor(300);
  CHECK_CONTAINS(status(), "acc=OK");
  cmd("cal clear");
  CHECK_CONTAINS(sim::serialOut, "cal cleared");
  CHECK_CONTAINS(sim::serialOut, "acc OK -> UNCAL");
  CHECK(sim::prefs["trip"].count("cal_ok") == 0);
  CHECK_CONTAINS(sim::httpGet("/api/status").body, "\"uncal\":true");
  sim::serialOut.clear();
  setup();  // reboot after clear
  CHECK_CONTAINS(sim::serialOut, "cal nominal");
}

TEST(cal_clear_also_forgets_captured_positions) {
  bootWithOled();
  for (int p = 0; p < 5; p++) capture(p, NZ, NG);  // 5 of 6
  cmd("cal clear");
  capture(5, NZ, NG);
  cmd("cal save");
  CHECK_CONTAINS(sim::serialOut, "cal tumble reject missing x+ x- y+ y- z+\r\n");
}

TEST(save_with_nothing_captured_lists_all_missing) {
  bootWithOled();
  cmd("cal save");
  CHECK_CONTAINS(sim::serialOut, "cal tumble reject missing x+ x- y+ y- z+ z-");
  CHECK(sim::prefs["trip"].count("cal_ok") == 0);
}

TEST(save_with_one_missing_names_it) {
  bootWithOled();
  for (int p = 0; p < 6; p++)
    if (p != 3) capture(p, NZ, NG);
  cmd("cal save");
  CHECK_CONTAINS(sim::serialOut, "cal tumble reject missing y-\r\n");
  CHECK_CONTAINS(status(), "acc=UNCAL");
}

TEST(reject_gain_too_low_269) {
  bootWithOled();
  float g[3] = {269, 330, 330};
  captureAll(NZ, g);
  cmd("cal save");
  CHECK_CONTAINS(sim::serialOut, "cal tumble reject gain x=269");
  CHECK(sim::prefs["trip"].count("cal_ok") == 0);
}

TEST(accept_gain_exactly_270) {
  bootWithOled();
  float g[3] = {330, 270, 330};
  captureAll(NZ, g);
  cmd("cal save");
  CHECK_CONTAINS(sim::serialOut, "cal tumble ok");
  CHECK_CONTAINS(sim::serialOut, "gy=270");
}

TEST(accept_gain_exactly_360) {
  bootWithOled();
  float g[3] = {330, 330, 360};
  captureAll(NZ, g);
  cmd("cal save");
  CHECK_CONTAINS(sim::serialOut, "cal tumble ok");
}

TEST(reject_gain_too_high_361) {
  bootWithOled();
  float g[3] = {330, 330, 361};
  captureAll(NZ, g);
  cmd("cal save");
  CHECK_CONTAINS(sim::serialOut, "cal tumble reject gain z=361");
}

TEST(accept_zero_xy_at_1325_and_1825) {
  bootWithOled();
  float z[3] = {1325, 1825, 1650};
  captureAll(z, NG);
  cmd("cal save");
  CHECK_CONTAINS(sim::serialOut, "cal tumble ok zx=1325 gx=330 zy=1825");
}

TEST(reject_zero_x_1324) {
  bootWithOled();
  float z[3] = {1324, 1650, 1650};
  captureAll(z, NG);
  cmd("cal save");
  CHECK_CONTAINS(sim::serialOut, "cal tumble reject zero x=1324");
}

TEST(reject_zero_y_1826) {
  bootWithOled();
  float z[3] = {1650, 1826, 1650};
  captureAll(z, NG);
  cmd("cal save");
  CHECK_CONTAINS(sim::serialOut, "cal tumble reject zero y=1826");
}

TEST(accept_zero_z_at_1175) {
  bootWithOled();
  float z[3] = {1650, 1650, 1175};
  captureAll(z, NG);
  cmd("cal save");
  CHECK_CONTAINS(sim::serialOut, "cal tumble ok");
}

TEST(accept_zero_z_at_1975) {
  bootWithOled();
  float z[3] = {1650, 1650, 1975};
  captureAll(z, NG);
  cmd("cal save");
  CHECK_CONTAINS(sim::serialOut, "cal tumble ok");
}

TEST(reject_zero_z_1174) {
  bootWithOled();
  float z[3] = {1650, 1650, 1174};
  captureAll(z, NG);
  cmd("cal save");
  CHECK_CONTAINS(sim::serialOut, "cal tumble reject zero z=1174");
}

TEST(reject_zero_z_1976) {
  bootWithOled();
  float z[3] = {1650, 1650, 1976};
  captureAll(z, NG);
  cmd("cal save");
  CHECK_CONTAINS(sim::serialOut, "cal tumble reject zero z=1976");
}

TEST(reject_cross_axis_tilt_0_0515_g) {
  bootWithOled();
  for (int p = 0; p < 6; p++) {
    if (p == 0) {
      sim::analogMv[4] = 1980;
      sim::analogMv[5] = 1650 + 17;  // y reads +0.0515 g in the x+ position
      sim::analogMv[6] = 1650;
      sim::serialIn += "cal x+\n";
      sim::runFor(2100);
    } else {
      capture(p, NZ, NG);
    }
  }
  cmd("cal save");
  CHECK_CONTAINS(sim::serialOut, "cal tumble reject cross x+ y=+0.05");
  CHECK(sim::prefs["trip"].count("cal_ok") == 0);
}

TEST(accept_cross_axis_tilt_0_0485_g) {
  bootWithOled();
  for (int p = 0; p < 6; p++) {
    if (p == 0) {
      sim::analogMv[4] = 1980;
      sim::analogMv[5] = 1650 + 16;  // +0.0485 g
      sim::analogMv[6] = 1650;
      sim::serialIn += "cal x+\n";
      sim::runFor(2100);
    } else {
      capture(p, NZ, NG);
    }
  }
  cmd("cal save");
  CHECK_CONTAINS(sim::serialOut, "cal tumble ok");
}

TEST(capture_rejected_when_an_axis_is_on_a_rail) {
  bootWithOled();
  sim::runFor(300);
  sim::analogMv[4] = 1980;
  sim::analogMv[5] = 1650;
  sim::analogMv[6] = 1650;
  cmd("cal x+", 500);
  sim::analogMv[5] = 100;  // Y wire breaks mid-capture
  sim::runFor(300);
  CHECK_CONTAINS(sim::serialOut, "cal x+ reject fault");
  sim::runFor(2000);
  CHECK_NOT_CONTAINS(sim::serialOut, "cal x+ mv=");
}

TEST(capture_refused_while_latched_in_fault) {
  bootWithOled();
  sim::runFor(300);
  sim::analogMv[5] = 12;
  sim::runFor(500);
  CHECK_CONTAINS(sim::serialOut, "FAULT_RAIL");
  sim::serialOut.clear();
  cmd("cal z+");
  CHECK_CONTAINS(sim::serialOut, "cal z+ reject fault");
  CHECK_NOT_CONTAINS(sim::serialOut, "capturing");
}

TEST(retaking_a_position_replaces_the_old_capture) {
  bootWithOled();
  for (int p = 0; p < 6; p++) capture(p, NZ, NG);
  // redo x+ with a different gain; the saved gain follows the newest capture
  float g[3] = {300, 330, 330};
  float z[3] = {1650, 1650, 1650};
  setPos(0, z, g);
  cmd("cal x+", 2100);
  cmd("cal save");
  CHECK_CONTAINS(sim::serialOut, "cal tumble ok zx=1635 gx=315");
}

TEST(unknown_cal_subcommand_is_reported) {
  bootWithOled();
  cmd("cal q+");
  CHECK_CONTAINS(sim::serialOut, "unknown command: cal q+");
  cmd("cal save now");
  CHECK_CONTAINS(sim::serialOut, "unknown command: cal save now");
}

// ================= mount level ("cal level") =================

namespace {
// Physical mount: sensor pitched nose-up by `pitch`, then rolled by `roll` about
// its own X (Y arrow up for + roll). Sets the pins for a vehicle-frame specific
// force (fx forward, fy left, fz up), nominal cal (1650 mV, 330 mV/g).
void mount(double pitchDeg, double rollDeg, double fx, double fy, double fz) {
  double t = pitchDeg * M_PI / 180, p = rollDeg * M_PI / 180;
  double xs[3] = {cos(t), 0, sin(t)};
  double yp[3] = {0, 1, 0}, zp[3] = {-sin(t), 0, cos(t)};
  double ys[3], zs[3];
  for (int i = 0; i < 3; i++) {
    ys[i] = cos(p) * yp[i] + sin(p) * zp[i];
    zs[i] = -sin(p) * yp[i] + cos(p) * zp[i];
  }
  double f[3] = {fx, fy, fz};
  double r[3] = {0, 0, 0};
  for (int i = 0; i < 3; i++) { r[0] += f[i] * xs[i]; r[1] += f[i] * ys[i]; r[2] += f[i] * zs[i]; }
  for (int a = 0; a < 3; a++) sim::analogMv[4 + a] = mvOf(r[a]);
}

void levelCal() {
  cmd("cal level", 5100);
}
// 1 mV = 0.003 g = ~0.17 deg, so angles are checked to +-0.25 deg
bool levelOk(double pitch, double roll) {
  size_t p = sim::serialOut.rfind("cal level ok pitch=");
  if (p == std::string::npos) return false;
  std::string l = sim::serialOut.substr(p);
  return std::fabs(numAfter(l, "pitch=") - pitch) <= 0.25 && std::fabs(numAfter(l, "roll=") - roll) <= 0.25;
}
}  // namespace

TEST(level_tilted_mount_reads_zero_after_cal_and_brake_threshold_is_real) {
  bootWithOled();
  mount(8, 5, 0, 0, 1);
  sim::runFor(1000);
  double x0 = numAfter(status(), " x=");
  CHECK(x0 > 0.12 && x0 < 0.16);  // sin(8 deg) = 0.139 g of fake acceleration
  levelCal();
  CHECK_CONTAINS(sim::serialOut, "cal level capturing 5 s, keep still");
  CHECK(levelOk(8, 5));
  sim::runFor(3100);  // quiet window after the command
  std::string s = status();
  CHECK(std::fabs(numAfter(s, " x=")) <= 0.01);
  CHECK(std::fabs(numAfter(s, " y=")) <= 0.01);
  CHECK(std::fabs(numAfter(s, " z=") - 1.0) <= 0.01);
  CHECK(std::fabs(numAfter(s, "pitch=") - 8) <= 0.25 && std::fabs(numAfter(s, "roll=") - 5) <= 0.25);
  // a real 0.37 g stop (nose-up mount would read only ~-0.23 g on raw X)
  mount(8, 5, -0.37, 0, 1);
  sim::runFor(1000);
  mount(8, 5, 0, 0, 1);
  sim::runFor(600);
  CHECK_CONTAINS(sim::serialOut, "event BRAKE g=-0.3");
  double g = numAfter(sim::serialOut, "event BRAKE g=");
  CHECK(g < -0.355 && g > -0.385);
  // and a real 0.33 g one stays below the threshold
  sim::runFor(3000);
  mount(8, 5, -0.33, 0, 1);
  sim::runFor(1000);
  mount(8, 5, 0, 0, 1);
  sim::runFor(600);
  CHECK_EQ(count(sim::serialOut, "event BRAKE"), 1);
  // lateral is level too: a real 0.45 g left turn
  sim::runFor(3000);
  mount(8, 5, 0, 0.45, 1);
  sim::runFor(1000);
  mount(8, 5, 0, 0, 1);
  sim::runFor(600);
  CHECK_CONTAINS(sim::serialOut, "event CORNER_L g=+0.4");
}

TEST(level_without_cal_a_nose_up_mount_misses_a_real_brake) {
  bootWithOled();
  mount(8, 0, 0, 0, 1);
  sim::runFor(1000);
  mount(8, 0, -0.37, 0, 1);
  sim::runFor(1000);
  mount(8, 0, 0, 0, 1);
  sim::runFor(600);
  CHECK_NOT_CONTAINS(sim::serialOut, "event BRAKE");  // the bug the level cal fixes
}

TEST(level_persists_across_reboot_and_clear_removes_it) {
  bootWithOled();
  mount(-6, 3, 0, 0, 1);
  sim::runFor(500);
  levelCal();
  CHECK(levelOk(-6, 3));
  CHECK(sim::prefs["trip"].count("lvl_p") == 1);
  CHECK(sim::prefs["trip"].count("lvl_r") == 1);
  sim::serialOut.clear();
  setup();
  CHECK_CONTAINS(sim::serialOut, "level loaded pitch=-");
  CHECK(std::fabs(numAfter(sim::serialOut, "level loaded pitch=") + 6) <= 0.25);
  sim::runFor(500);
  CHECK(std::fabs(numAfter(status(), " x=")) <= 0.01);
  cmd("cal level clear");
  CHECK_CONTAINS(sim::serialOut, "cal level cleared\r\n");
  CHECK(sim::prefs["trip"].count("lvl_p") == 0);
  sim::runFor(500);
  std::string s = status();
  CHECK(numAfter(s, " x=") < -0.09);  // raw tilt is back
  CHECK_CONTAINS(s, "pitch=-- roll=--");
  sim::serialOut.clear();
  setup();
  CHECK_NOT_CONTAINS(sim::serialOut, "level loaded");
}

TEST(level_second_cal_replaces_not_compounds) {
  bootWithOled();
  mount(8, 5, 0, 0, 1);
  sim::runFor(500);
  levelCal();
  CHECK(levelOk(8, 5));
  size_t first = sim::serialOut.rfind("cal level ok");
  std::string a = sim::serialOut.substr(first, sim::serialOut.find('\r', first) - first);
  levelCal();  // again on the same mount: same angles, measured in the raw frame
  CHECK_EQ(count(sim::serialOut, a), 2);
}

TEST(level_reject_moving) {
  bootWithOled();
  sim::runFor(500);
  sim::analogMvFn = [](uint8_t pin) -> int {  // +-0.2 g at 2.5 Hz on X: engine running / someone in the car
    if (pin == 4) return ((sim::now / 200) % 2) ? 1716 : 1584;
    return pin == 6 ? 1980 : 1650;
  };
  levelCal();
  CHECK_CONTAINS(sim::serialOut, "cal level reject moving\r\n");
  CHECK(sim::prefs["trip"].count("lvl_p") == 0);
}

TEST(level_accepts_small_noise) {
  bootWithOled();
  sim::runFor(500);
  sim::analogMvFn = [](uint8_t pin) -> int {  // +-0.03 g
    int n = ((sim::now / 10) % 2) ? 10 : -10;
    return (pin == 6 ? 1980 : 1650) + n;
  };
  levelCal();
  CHECK_CONTAINS(sim::serialOut, "cal level ok pitch=+0.0 roll=+0.0\r\n");
}

TEST(level_reject_magnitude_off_by_more_than_0_1g) {
  bootWithOled();
  sim::analogMv[6] = 1650 + 330 * 1.12;  // |g| 1.12: wrong supply / gain
  sim::runFor(500);
  levelCal();
  CHECK_CONTAINS(sim::serialOut, "cal level reject mag=1.12\r\n");
  accelAtRest();
  sim::analogMv[6] = 1650 + 330 * 1.09;  // 1.09: accepted
  sim::runFor(500);
  levelCal();
  CHECK_CONTAINS(sim::serialOut, "cal level ok pitch=+0.0 roll=+0.0\r\n");
}

TEST(level_reject_tilt_over_45_deg) {
  bootWithOled();
  mount(50, 0, 0, 0, 1);
  sim::runFor(500);
  levelCal();
  CHECK_CONTAINS(sim::serialOut, "cal level reject tilt\r\n");
}

TEST(level_reject_fault_at_start_and_mid_capture) {
  bootWithOled();
  sim::runFor(300);
  sim::analogMv[5] = 12;
  sim::runFor(500);
  cmd("cal level");
  CHECK_CONTAINS(sim::serialOut, "cal level reject fault\r\n");
  CHECK_NOT_CONTAINS(sim::serialOut, "cal level capturing");
  sim::analogMv[5] = 1650;
  sim::runFor(2500);
  cmd("cal level", 1000);
  sim::analogMv[4] = 0;  // X wire breaks mid-capture
  sim::runFor(500);
  CHECK_EQ(count(sim::serialOut, "cal level reject fault"), 2);
  sim::runFor(5000);
  CHECK_NOT_CONTAINS(sim::serialOut, "cal level ok");
}

TEST(level_corrupt_nvs_angles_ignored) {
  putPref("lvl_p", 91.0f);
  putPref("lvl_r", 0.0f);
  bootWithOled();
  CHECK_NOT_CONTAINS(sim::serialOut, "level loaded");
  sim::reset();
  putPref("lvl_p", NAN);
  putPref("lvl_r", 0.0f);
  bootWithOled();
  CHECK_NOT_CONTAINS(sim::serialOut, "level loaded");
}

TEST(cal_busy_while_a_capture_runs) {
  bootWithOled();
  sim::runFor(300);
  cmd("cal level", 500);
  cmd("cal z+");
  CHECK_CONTAINS(sim::serialOut, "cal busy\r\n");
  cmd("cal level");
  CHECK_EQ(count(sim::serialOut, "cal busy"), 2);
  sim::runFor(5000);
  CHECK_CONTAINS(sim::serialOut, "cal level ok");
}
