// Accelerometer: mV -> g, low-pass, rail/range faults, recovery, LED, status text.
#include "accel.h"
#include "tt_common.h"

using namespace tt;

// ---------------- pure logic (accel.h) ----------------

TEST(mv_to_g_nominal_cal) {
  AccelCal c;
  accelCalNominal(c);
  CHECK(!c.valid);
  CHECK(std::fabs(accelMvToG(1650, c, AX_X)) < 1e-6);
  CHECK(std::fabs(accelMvToG(1980, c, AX_Z) - 1.0f) < 1e-6);
  CHECK(std::fabs(accelMvToG(1320, c, AX_Y) + 1.0f) < 1e-6);
  CHECK(std::fabs(accelMvToG(1815, c, AX_X) - 0.5f) < 1e-6);
}

TEST(mv_to_g_custom_cal_per_axis) {
  AccelCal c = {{1700, 1600, 1500}, {300, 340, 360}, true};
  CHECK(std::fabs(accelMvToG(1700, c, AX_X)) < 1e-6);
  CHECK(std::fabs(accelMvToG(2000, c, AX_X) - 1.0f) < 1e-6);
  CHECK(std::fabs(accelMvToG(1260, c, AX_Y) + 1.0f) < 1e-6);
  CHECK(std::fabs(accelMvToG(1860, c, AX_Z) - 1.0f) < 1e-6);
}

TEST(lpf_time_constant_and_dt_awareness) {
  // one tau of 10 ms steps reaches about 63 %
  float y = 0;
  for (int i = 0; i < 15; i++) y = accelLpf(y, 1.0f, 10, ACC_LPF_TAU_MS);
  CHECK(y > 0.60f && y < 0.65f);
  // 10 tau is settled
  for (int i = 0; i < 135; i++) y = accelLpf(y, 1.0f, 10, ACC_LPF_TAU_MS);
  CHECK(y > 0.999f);
  // dt <= 0 holds the value
  CHECK_EQ(accelLpf(0.5f, 1.0f, 0, 150), 0.5f);
  // a big dt moves further than a small one
  CHECK(accelLpf(0, 1, 100, 150) > accelLpf(0, 1, 10, 150));
}

TEST(bad_axis_g_limit_boundary) {
  AccelCal c;
  accelCalNominal(c);
  float ok[3] = {1650 + 3.59f * 330, 1650, 1650};
  CHECK_EQ(accelBadAxis(ok, c), -1);
  float hi[3] = {1650, 1650, 1650 + 3.61f * 330};
  CHECK_EQ(accelBadAxis(hi, c), 2);
  float lo[3] = {1650, 1650 - 3.61f * 330, 1650};
  CHECK_EQ(accelBadAxis(lo, c), 1);
  float lo2[3] = {1650 - 3.59f * 330, 1650, 1650};
  CHECK_EQ(accelBadAxis(lo2, c), -1);
  // first bad axis wins
  float both[3] = {100, 100, 1650};
  CHECK_EQ(accelBadAxis(both, c), 0);
  float nan3[3] = {1650, NAN, 1650};
  CHECK_EQ(accelBadAxis(nan3, c), 1);
}

TEST(bad_axis_rail_limits_exactly_150_and_3150_mv) {
  // With nominal cal the +-3.6 g window (462..2838 mV) hides the rail limits,
  // so use a cal whose window is wide enough to expose them.
  AccelCal low = {{600, 600, 600}, {330, 330, 330}, true};
  float a[3] = {ACC_RAIL_LOW_MV, 600, 600};
  CHECK_EQ(accelBadAxis(a, low), -1);  // exactly 150 mV is still good
  float b[3] = {600, ACC_RAIL_LOW_MV - 1, 600};
  CHECK_EQ(accelBadAxis(b, low), 1);
  AccelCal high = {{2700, 2700, 2700}, {330, 330, 330}, true};
  float c[3] = {2700, 2700, ACC_RAIL_HIGH_MV};
  CHECK_EQ(accelBadAxis(c, high), -1);  // exactly 3150 mV is still good
  float d[3] = {ACC_RAIL_HIGH_MV + 1, 2700, 2700};
  CHECK_EQ(accelBadAxis(d, high), 0);
}

TEST(health_fault_after_200ms_and_recover_after_2000ms_exact) {
  AccelHealth h;
  CHECK(!accelHealthUpdate(h, 1, 12, 1000));
  CHECK(!accelHealthUpdate(h, 1, 12, 1199));
  CHECK(!h.faulted);
  CHECK(accelHealthUpdate(h, 1, 12, 1200));  // exactly 200 ms
  CHECK(h.faulted);
  CHECK_EQ(h.axis, 1);
  CHECK_EQ(h.mv, 12);
  CHECK(!accelHealthUpdate(h, -1, 0, 2000));
  CHECK(!accelHealthUpdate(h, -1, 0, 3999));
  CHECK(h.faulted);
  CHECK(accelHealthUpdate(h, -1, 0, 4000));  // exactly 2000 ms good
  CHECK(!h.faulted);
}

TEST(health_good_blip_restarts_bad_timer_and_bad_blip_restarts_recovery) {
  AccelHealth h;
  accelHealthUpdate(h, 0, 5, 0);
  accelHealthUpdate(h, 0, 5, 150);
  accelHealthUpdate(h, -1, 0, 160);  // one good sample resets the run
  accelHealthUpdate(h, 0, 5, 170);
  CHECK(!accelHealthUpdate(h, 0, 5, 369));
  CHECK(accelHealthUpdate(h, 0, 5, 370));
  // recovery restarts on a bad blip
  accelHealthUpdate(h, -1, 0, 400);
  accelHealthUpdate(h, 2, 3000, 1500);
  accelHealthUpdate(h, -1, 0, 1510);
  CHECK(!accelHealthUpdate(h, -1, 0, 3509));
  CHECK(h.faulted);
  CHECK(accelHealthUpdate(h, -1, 0, 3510));
}

// ---------------- sketch integration ----------------

TEST(default_unwired_inputs_fault_on_x_at_boot) {
  sim::i2cDevices.push_back(0x3C);
  setup();  // analogMv all 0
  sim::runFor(150);
  CHECK_NOT_CONTAINS(sim::serialOut, "FAULT_RAIL");
  sim::runFor(150);
  CHECK_CONTAINS(sim::serialOut, "acc UNCAL -> FAULT_RAIL axis=x mv=0");
}

TEST(rest_reads_zero_zero_one_g_with_no_fault) {
  bootWithOled();
  sim::runFor(500);
  std::string s = status();
  CHECK_CONTAINS(s, "acc=UNCAL x=+0.00 y=+0.00 z=+1.00");
  CHECK_NOT_CONTAINS(sim::serialOut, "FAULT");
  CHECK_CONTAINS(sim::httpGet("/api/status").body, "\"gz\":1.00");
}

TEST(lowpass_settles_in_about_150ms_and_fully_in_1s) {
  bootWithOled();
  sim::runFor(500);
  sim::analogMv[6] = 2310;  // Z 1.0 g -> 2.0 g
  sim::runFor(150);
  double gz = numAfter(status(), " z=");
  CHECK(gz > 1.55 && gz < 1.70);  // about 63 % of the step
  sim::runFor(1500);
  gz = numAfter(status(), " z=");
  CHECK(gz > 1.99 && gz < 2.01);
}

TEST(custom_calibration_loaded_from_nvs_changes_g_scale) {
  float z[3] = {1700, 1600, 1500}, g[3] = {300, 340, 360};
  putCal(z, g);
  sim::analogMv[4] = 2000;  // +1 g on X with zx=1700 gx=300
  sim::analogMv[5] = 1600;
  sim::analogMv[6] = 1860;  // +1 g on Z with zz=1500 gz=360
  sim::i2cDevices.push_back(0x3C);
  setup();
  CHECK_CONTAINS(sim::serialOut, "cal loaded zx=1700 gx=300 zy=1600 gy=340 zz=1500 gz=360");
  sim::runFor(500);
  std::string s = status();
  CHECK_CONTAINS(s, "acc=OK x=+1.00 y=+0.00 z=+1.00");
}

TEST(axis_at_2837_mv_ok_2839_mv_faults_by_g_limit) {
  bootWithOled();
  sim::analogMv[6] = 2837;  // +3.597 g
  sim::runFor(1000);
  CHECK_NOT_CONTAINS(sim::serialOut, "FAULT");
  sim::analogMv[6] = 2839;  // +3.603 g
  sim::runFor(300);
  CHECK_CONTAINS(sim::serialOut, "acc UNCAL -> FAULT_RAIL axis=z mv=2839");
}

TEST(axis_at_463_mv_ok_461_mv_faults_low_side) {
  bootWithOled();
  sim::analogMv[5] = 463;
  sim::runFor(1000);
  CHECK_NOT_CONTAINS(sim::serialOut, "FAULT");
  sim::analogMv[5] = 461;
  sim::runFor(300);
  CHECK_CONTAINS(sim::serialOut, "acc UNCAL -> FAULT_RAIL axis=y mv=461");
}

TEST(axis_shorted_to_rail_or_ground_faults) {
  bootWithOled();
  sim::runFor(300);
  sim::analogMv[6] = 3100;  // ESP32-S3 ADC top, short to 3V3
  sim::runFor(300);
  CHECK_CONTAINS(sim::serialOut, "acc UNCAL -> FAULT_RAIL axis=z mv=3100");
}

TEST(fault_needs_200ms_short_glitch_is_ignored) {
  bootWithOled();
  sim::runFor(500);
  sim::analogMv[5] = 0;
  sim::runFor(150);
  sim::analogMv[5] = 1650;
  sim::runFor(500);
  CHECK_NOT_CONTAINS(sim::serialOut, "FAULT");
  sim::analogMv[5] = 0;
  sim::runFor(300);
  CHECK_CONTAINS(sim::serialOut, "FAULT_RAIL axis=y mv=0");
}

TEST(fault_shows_on_tft_status_and_json_with_no_readings) {
  bootWithOled();
  sim::runFor(500);
  sim::analogMv[5] = 12;
  sim::runFor(600);
  CHECK_CONTAINS(scr(), "ACC FAULT_R");
  CHECK_CONTAINS(status(), "acc=FAULT_RAIL x=-- y=-- z=--");
  std::string j = sim::httpGet("/api/status").body;
  CHECK_CONTAINS(j, "\"acc\":\"FAULT_RAIL\"");
  CHECK_CONTAINS(j, "\"gx\":null,\"gy\":null,\"gz\":null");
}

TEST(recovery_after_2s_good_back_to_uncal_and_events_work_again) {
  bootWithOled();
  sim::runFor(500);
  sim::analogMv[5] = 12;
  sim::runFor(500);
  sim::analogMv[5] = 1650;
  sim::runFor(1900);
  CHECK_NOT_CONTAINS(sim::serialOut, "FAULT_RAIL -> ");
  sim::runFor(300);
  CHECK_CONTAINS(sim::serialOut, "acc FAULT_RAIL -> UNCAL");
  CHECK_CONTAINS(status(), "acc=UNCAL x=+0.00 y=+0.00 z=+1.00");
  // brake detection is live again
  sim::analogMv[4] = mvOf(-0.6);
  sim::runFor(1200);
  sim::analogMv[4] = 1650;
  sim::runFor(500);
  CHECK_CONTAINS(sim::serialOut, "event BRAKE");
}

TEST(recovery_with_nvs_cal_goes_to_ok_not_uncal) {
  putNominalCal();
  bootWithOled();
  sim::runFor(300);
  sim::analogMv[6] = 0;
  sim::runFor(500);
  CHECK_CONTAINS(sim::serialOut, "acc OK -> FAULT_RAIL axis=z mv=0");
  sim::analogMv[6] = 1980;
  sim::runFor(2300);
  CHECK_CONTAINS(sim::serialOut, "acc FAULT_RAIL -> OK");
}

TEST(no_events_while_faulted_even_with_hard_braking_on_x) {
  bootWithOled();
  sim::runFor(500);
  sim::analogMv[5] = 12;  // y broken
  sim::runFor(400);
  sim::analogMv[4] = mvOf(-0.8);
  sim::runFor(1500);
  sim::analogMv[4] = 1650;
  sim::runFor(500);
  CHECK_NOT_CONTAINS(sim::serialOut, "event ");
}

TEST(led_slow_when_healthy_fast_in_fault_slow_after_recovery) {
  bootWithOled();
  Gps g;
  g.run(4000);                  // FIX, healthy
  unsigned long t0 = sim::now;  // slow phase
  g.run(4000);
  int slow = sim::togglesBetween(21, t0, sim::now);
  CHECK(slow >= 3 && slow <= 5);  // 1 s toggles
  sim::analogMv[5] = 12;
  g.run(500);                   // fault latched
  t0 = sim::now;
  g.run(2000);
  int fast = sim::togglesBetween(21, t0, sim::now);
  CHECK(fast >= 9 && fast <= 11);  // 200 ms toggles
  sim::analogMv[5] = 1650;
  g.run(2500);                  // recovery after 2 s of good readings
  t0 = sim::now;
  g.run(4000);
  int after = sim::togglesBetween(21, t0, sim::now);
  CHECK(after >= 3 && after <= 5);
}

TEST(noisy_readings_do_not_trigger_events_or_faults) {
  bootWithOled();
  // +-60 mV (0.18 g) square wave, 50 Hz: heavily filtered by the 150 ms low-pass.
  sim::analogMvFn = [](uint8_t pin) -> int {
    int sign = ((sim::now / 10) % 2) ? 1 : -1;
    if (pin == 4) return 1650 + 60 * sign;
    if (pin == 5) return 1650 - 60 * sign;
    return 1980 + 60 * sign;
  };
  sim::runFor(5000);
  CHECK_NOT_CONTAINS(sim::serialOut, "event ");
  CHECK_NOT_CONTAINS(sim::serialOut, "FAULT");
  std::string s = status();
  CHECK(std::fabs(numAfter(s, " x=")) < 0.05);
}

TEST(supply_sag_on_crank_shorter_than_hold_is_ignored) {
  bootWithOled();
  sim::runFor(500);
  // ratiometric sensor: Vs 3.3 -> 2.9 V moves 0 g to 1450 mV (-0.6 g on X)
  sim::analogMv[4] = 1450; sim::analogMv[5] = 1450; sim::analogMv[6] = 1740;
  sim::runFor(150);
  accelAtRest();
  sim::runFor(1500);
  CHECK_NOT_CONTAINS(sim::serialOut, "event ");
  CHECK_NOT_CONTAINS(sim::serialOut, "FAULT");
}

TEST(supply_sag_while_parked_with_fix_does_not_log_a_brake) {
  bootWithOled();
  Gps g;  // parked, FIX, 0 km/h
  g.run(2000);
  sim::analogMv[4] = 1450; sim::analogMv[5] = 1450; sim::analogMv[6] = 1740;
  g.run(1500);
  accelAtRest();
  g.run(1500);
  CHECK_CONTAINS(sim::serialOut, "gps NO_FIX -> FIX");
  CHECK_NOT_CONTAINS(sim::serialOut, "event ");
}

TEST(boot_with_signal_already_applied_is_seeded_not_ramped) {
  sim::i2cDevices.push_back(0x3C);
  sim::analogMv[4] = mvOf(-0.5);
  sim::analogMv[5] = 1650;
  sim::analogMv[6] = 1980;
  setup();
  sim::runFor(30);
  CHECK(numAfter(status(), " x=") < -0.45);  // first sample seeds the filter
}

TEST(status_line_exact_at_rest_before_any_gps) {
  bootWithOled();
  sim::runFor(500);
  CHECK_CONTAINS(status(),
                 "status gps=NO_DATA sats=0 hdop=-- kmh=-- acc=UNCAL x=+0.00 y=+0.00 z=+1.00 dist_m=0 max_kmh=0.0 "
                 "brake=0 accel=0 corner_l=0 corner_r=0 nmea_ok=0 nmea_bad=0 nmea_malformed=0 wifi=1 tft=1 "
                 "mvx=1650 mvy=1650 mvz=1980 pitch=-- roll=-- clients=0\r\n");
}

// ---------------- FAULT_RANGE (floating / mis-wired input) ----------------

TEST(range_fault_after_5s_of_impossible_magnitude_while_no_gps) {
  bootWithOled();
  sim::runFor(500);
  sim::analogMv[6] = 1650;  // Z input floating at mid-rail: |g| = 0, every axis "in range" for the rail check
  sim::runFor(4900);
  CHECK_NOT_CONTAINS(sim::serialOut, "FAULT_RANGE");
  sim::runFor(400);
  CHECK_CONTAINS(sim::serialOut, "acc UNCAL -> FAULT_RANGE mag=0.0");
  CHECK_CONTAINS(status(), "acc=FAULT_RANGE x=-- y=-- z=--");
  std::string j = sim::httpGet("/api/status").body;
  CHECK_CONTAINS(j, "\"acc\":\"FAULT_RANGE\"");
  CHECK_CONTAINS(j, "\"gx\":null");
  sim::runFor(300);
  CHECK_CONTAINS(scr(), "ACC FAULT_R");
  unsigned long t0 = sim::now;
  sim::runFor(2000);
  CHECK(sim::togglesBetween(21, t0, sim::now) >= 9);  // fast LED
}

TEST(range_fault_blocks_events_and_cal) {
  bootWithOled();
  sim::analogMv[6] = 1650;
  sim::runFor(6000);
  CHECK_CONTAINS(sim::serialOut, "FAULT_RANGE");
  sim::analogMv[4] = mvOf(-0.6);
  sim::runFor(1000);
  sim::analogMv[4] = 1650;
  sim::runFor(500);
  CHECK_NOT_CONTAINS(sim::serialOut, "event ");
  sim::serialIn += "cal level\n";
  sim::runFor(50);
  CHECK_CONTAINS(sim::serialOut, "cal level reject fault");
}

TEST(range_fault_recovers_after_2s_in_range) {
  putNominalCal();
  bootWithOled();
  sim::analogMv[6] = 1650;
  sim::runFor(6000);
  CHECK_CONTAINS(sim::serialOut, "acc OK -> FAULT_RANGE");
  sim::analogMv[6] = 1980;
  sim::runFor(1900);
  CHECK_NOT_CONTAINS(sim::serialOut, "FAULT_RANGE -> ");
  sim::runFor(400);
  CHECK_CONTAINS(sim::serialOut, "acc FAULT_RANGE -> OK\r\n");
  CHECK_CONTAINS(status(), "acc=OK x=+0.00 y=+0.00 z=+1.00");
}

TEST(range_window_edges_0_5_and_1_5_g) {
  bootWithOled();
  sim::analogMv[6] = 1650 + 330 * 0.52;
  sim::runFor(7000);
  sim::analogMv[6] = 1650 + 330 * 1.48;
  sim::runFor(7000);
  CHECK_NOT_CONTAINS(sim::serialOut, "FAULT_RANGE");
  sim::analogMv[6] = 1650 + 330 * 1.53;
  sim::runFor(5500);
  CHECK_CONTAINS(sim::serialOut, "FAULT_RANGE mag=1.53");
}

TEST(range_check_paused_while_driving_with_fix) {
  bootWithOled();
  Gps g;
  g.kmh = 40;
  g.run(2000);
  sim::analogMv[6] = 1650;
  g.run(10000);
  CHECK_NOT_CONTAINS(sim::serialOut, "FAULT_RANGE");
  g.kmh = 0;  // parks: the check runs again
  g.run(6000);
  CHECK_CONTAINS(sim::serialOut, "FAULT_RANGE");
}

TEST(range_check_runs_parked_with_fix_at_1_9_kmh) {
  bootWithOled();
  Gps g;
  g.kmh = 1.9;
  g.run(2000);
  sim::analogMv[6] = 1650;
  g.run(6000);
  CHECK_CONTAINS(sim::serialOut, "FAULT_RANGE");
}

TEST(rail_fault_has_priority_over_range_fault) {
  bootWithOled();
  sim::analogMv[6] = 1650;
  sim::runFor(6000);
  CHECK_CONTAINS(sim::serialOut, "acc UNCAL -> FAULT_RANGE");
  sim::analogMv[6] = 12;  // now the wire is off completely
  sim::runFor(300);
  CHECK_CONTAINS(sim::serialOut, "acc FAULT_RANGE -> FAULT_RAIL axis=z mv=12");
  sim::analogMv[6] = 1980;
  sim::runFor(2300);
  CHECK_CONTAINS(sim::serialOut, "acc FAULT_RAIL -> UNCAL");  // range check starts over, input is fine
  sim::runFor(6000);
  CHECK_EQ(count(sim::serialOut, "-> FAULT_RANGE"), 1);
}

TEST(status_shows_raw_mv_and_level) {
  bootWithOled();
  sim::analogMv[4] = 1700;
  sim::runFor(300);
  std::string s = status();
  CHECK_CONTAINS(s, " tft=1 mvx=1700 mvy=1650 mvz=1980 pitch=-- roll=-- clients=0\r\n");
}

TEST(status_raw_mv_shown_even_in_rail_fault) {
  bootWithOled();
  sim::runFor(300);
  sim::analogMv[5] = 12;
  sim::runFor(500);
  CHECK_CONTAINS(status(), "x=-- y=-- z=-- ");
  CHECK_CONTAINS(sim::serialOut, "mvx=1650 mvy=12 mvz=1980");
}

TEST(status_before_first_sample_has_dashes_for_mv) {
  sim::i2cDevices.push_back(0x3C);
  accelAtRest();
  setup();
  sim::serialIn += "status\n";
  sim::runFor(1);
  CHECK_CONTAINS(sim::serialOut, "mvx=-- mvy=-- mvz=--");
}
