// Trip statistics: distance, max speed, checkpoints, restore, reset.
#include "tt_common.h"
#include "trip.h"

using namespace tt;

namespace {
// The checkpoint blob as stored in NVS (valid CRC required), or false.
bool nvsCkpt(TripCkpt &k) {
  if (!sim::prefs["trip"].count("trip")) return false;
  const std::string &v = sim::prefs["trip"]["trip"];
  if (v.size() != sizeof k) return false;
  std::memcpy(&k, v.data(), sizeof k);
  return k.crc == tripCkptCrc(k) && k.version == TRIP_CKPT_VERSION;
}
double nvsDist() {
  TripCkpt k;
  return nvsCkpt(k) ? k.distM : NAN;
}
}  // namespace

// ---------------- pure logic (trip.h) ----------------

TEST(haversine_known_distances) {
  CHECK(std::fabs(haversineM(0, 0, 0, 0)) < 1e-9);
  CHECK(std::fabs(haversineM(0, 0, 1, 0) - 111194.9) < 50);  // 1 degree of latitude
  CHECK(std::fabs(haversineM(27.7172, 85.324, 27.7172 + 10 / 111194.9, 85.324) - 10) < 0.05);
}

TEST(trip_add_fix_speed_gate_is_strictly_above_3kmh) {
  Trip t;
  tripAddFix(t, 10, 10, 20, 0);
  CHECK(tripAddFix(t, 10 + 10 / 111194.9, 10, 3.0f, 1000) == 0);   // exactly 3.0: not counted
  CHECK(tripAddFix(t, 10 + 20 / 111194.9, 10, 3.01f, 2000) > 9);  // just above: counted
  CHECK(t.distM > 9 && t.distM < 11);
}

TEST(trip_glitch_step_over_500m_skipped_and_pause_prevents_bridging) {
  Trip t;
  tripAddFix(t, 10, 10, 50, 0);
  CHECK(tripAddFix(t, 10.01, 10, 50, 1000) == 0);  // 1.1 km in 1 s
  CHECK(t.distM == 0);
  tripPause(t);
  tripAddFix(t, 20, 20, 50, 2000);
  CHECK(tripAddFix(t, 20, 20, 50, 3000) == 0);
  CHECK(t.distM == 0);
}

TEST(trip_moving_time_credit_capped_at_2s_per_step) {
  Trip t;
  tripAddFix(t, 10, 10, 50, 0);
  tripAddFix(t, 10.00001, 10, 50, 1000);
  CHECK_EQ(t.movingS, 1U);
  tripAddFix(t, 10.00002, 10, 50, 9000);
  CHECK_EQ(t.movingS, 3U);
}

TEST(trip_moving_seconds_keep_the_sub_second_remainder) {
  Trip t;
  unsigned long ms = 0;
  tripAddFix(t, 10, 10, 50, ms);
  for (int i = 0; i < 10; i++) {  // GPS epochs 999 ms apart: 9.99 s
    ms += 999;
    tripAddFix(t, 10 + (i + 1) * 1e-5, 10, 50, ms);
  }
  CHECK_EQ(t.movingS, 9U);
  CHECK_EQ(t.movingRemMs, 990);
  ms += 999;
  tripAddFix(t, 10.0002, 10, 50, ms);
  CHECK_EQ(t.movingS, 10U);
}

// ---------------- checkpoint blob (trip.h) ----------------

TEST(ckpt_round_trip_and_crc_detects_any_flipped_byte) {
  Trip t;
  t.distM = 1234.5; t.maxKmh = 88; t.movingS = 3600;
  t.events[0] = 1; t.events[3] = 7; t.maxGLon = 0.61f; t.maxGLat = 0.42f;
  TripCkpt k;
  tripToCkpt(t, k);
  CHECK_EQ(k.version, TRIP_CKPT_VERSION);
  Trip u;
  CHECK(tripFromCkpt(k, u));
  CHECK(u.distM == 1234.5 && u.maxKmh == 88 && u.movingS == 3600U && u.events[3] == 7U);
  CHECK(std::fabs(u.maxGLon - 0.61f) < 1e-6 && std::fabs(u.maxGLat - 0.42f) < 1e-6);
  for (size_t i = 0; i < sizeof k; i++) {
    TripCkpt bad = k;
    ((uint8_t *)&bad)[i] ^= 0x10;
    Trip v;
    v.distM = 5;
    bool ok = tripFromCkpt(bad, v);
    if (i < offsetof(TripCkpt, crc) + sizeof k.crc) {  // trailing struct padding (if any) is not checked
      CHECK(!ok);
      CHECK(v.distM == 5);  // untouched on failure
    }
  }
}

TEST(ckpt_wrong_version_rejected_even_with_matching_crc) {
  Trip t;
  t.distM = 10;
  TripCkpt k;
  tripToCkpt(t, k);
  k.version = TRIP_CKPT_VERSION + 1;
  k.crc = tripCkptCrc(k);
  Trip u;
  CHECK(!tripFromCkpt(k, u));
}

TEST(crc16_ccitt_false_check_value) {
  CHECK_EQ(crc16Ccitt((const uint8_t *)"123456789", 9), 0x29B1);
}

TEST(trip_nan_position_ignored_nan_speed_is_zero) {
  Trip t;
  CHECK(tripAddFix(t, NAN, 10, 50, 0) == 0);
  CHECK(!t.havePrev);
  tripAddFix(t, 10, 10, NAN, 0);
  CHECK(t.maxKmh == 0);
}

// ---------------- sketch integration ----------------

TEST(distance_accumulates_while_driving_at_10m_per_s) {
  bootWithOled();
  Gps g;
  g.kmh = 36;
  g.move = true;
  g.run(20000);  // 20 pushes -> 18 counted steps
  double d = numAfter(status(), "dist_m=");
  CHECK(d >= 175 && d <= 185);
  std::string j = sim::httpGet("/api/status").body;
  CHECK_CONTAINS(j, "\"dist_km\":0.1");
  double mv = numAfter(j, "\"moving_s\":");
  CHECK(mv >= 16 && mv <= 19);
}

TEST(parked_position_jitter_adds_no_distance) {
  bootWithOled();
  Gps g;
  g.kmh = 0;
  g.move = true;
  g.stepM = 8;  // GPS wanders 8 m per second while standing still
  g.run(20000);
  CHECK_CONTAINS(status(), "dist_m=0 ");
}

TEST(speed_exactly_at_and_below_3kmh_adds_nothing_above_adds) {
  bootWithOled();
  Gps g;
  g.move = true;
  g.stepM = 10;
  g.kmh = 2.9;
  g.run(15000);
  CHECK_CONTAINS(status(), "dist_m=0 ");
  g.kmh = 3.1;  // 1.67 kn -> 3.09 km/h
  g.run(15000);
  double d = numAfter(status(), "dist_m=");
  CHECK(d >= 130 && d <= 150);
}

TEST(distance_only_counted_with_a_fix_not_while_no_fix) {
  bootWithOled();
  Gps g;
  g.kmh = 36;
  g.move = true;
  g.sats = 3;  // never qualifies
  g.run(15000);
  CHECK_CONTAINS(status(), "dist_m=0 max_kmh=0.0");
}

TEST(max_speed_tracks_peak_even_when_slowing) {
  bootWithOled();
  Gps g;
  g.kmh = 20;
  g.run(3000);
  g.kmh = 50;
  g.run(3000);
  g.kmh = 30;
  g.run(3000);
  CHECK_CONTAINS(status(), "max_kmh=50.0");
  CHECK_CONTAINS(sim::httpGet("/api/status").body, "\"max_kmh\":50.0");
}

TEST(fix_loss_pauses_distance_no_straight_line_across_the_gap) {
  bootWithOled();
  Gps g;
  g.kmh = 36;
  g.move = true;
  g.run(8000);
  double before = numAfter(status(), "dist_m=");
  g.sats = 2;  // tunnel
  g.stepM = 1000;  // car meanwhile moves 1 km per second
  g.run(8000);
  CHECK_CONTAINS(sim::serialOut, "gps FIX -> STALE");
  g.sats = 8;
  g.stepM = 10;
  g.run(1500);
  double after = numAfter(status(), "dist_m=");
  CHECK(after - before < 40);  // nothing from the gap
}

TEST(position_jump_over_500m_in_one_step_is_ignored_while_fix) {
  bootWithOled();
  Gps g;
  g.kmh = 36;
  g.move = true;
  g.run(6000);
  double before = numAfter(status(), "dist_m=");
  g.stepM = 2000;
  g.run(1000);  // one jump
  g.stepM = 10;
  g.run(2000);
  double after = numAfter(status(), "dist_m=");
  CHECK(after - before < 40);
}

TEST(checkpoint_every_60s_not_before) {
  bootWithOled();
  Gps g;
  g.kmh = 36;
  g.move = true;
  g.run(59000);
  CHECK_NOT_CONTAINS(sim::serialOut, "trip checkpoint");
  g.run(2000);
  CHECK_EQ(count(sim::serialOut, "trip checkpoint"), 1);
  CHECK(nvsDist() > 500);
  g.run(60000);
  CHECK_EQ(count(sim::serialOut, "trip checkpoint"), 2);
}

TEST(checkpoint_line_format) {
  bootWithOled();
  Gps g;
  g.kmh = 36;
  g.move = true;
  g.run(61000);
  CHECK_CONTAINS(sim::serialOut, "trip checkpoint dist_m=5");
  CHECK_CONTAINS(sim::serialOut, " max_kmh=36.0 events=0");
}

TEST(no_checkpoint_when_nothing_changed) {
  bootWithOled();
  Gps g;
  g.run(130000);  // parked, FIX, nothing dirty
  CHECK_NOT_CONTAINS(sim::serialOut, "trip checkpoint");
  CHECK(sim::prefs["trip"].count("trip") == 0);
}

TEST(checkpoint_when_the_car_stops_after_driving) {
  bootWithOled();
  Gps g;
  g.kmh = 36;
  g.move = true;
  g.run(15000);
  CHECK_NOT_CONTAINS(sim::serialOut, "trip checkpoint");
  g.kmh = 0;
  g.move = false;
  g.run(2500);
  CHECK_EQ(count(sim::serialOut, "trip checkpoint"), 1);
  CHECK(nvsDist() > 100);
}

TEST(stop_checkpoint_is_rate_limited_to_one_per_10s) {
  bootWithOled();
  Gps g;
  g.kmh = 36;
  g.move = true;
  g.run(15000);
  g.kmh = 0;
  g.run(2500);  // checkpoint 1
  g.kmh = 36;
  g.run(3000);
  g.kmh = 0;
  g.run(3000);  // stop again within 10 s: no new one
  CHECK_EQ(count(sim::serialOut, "trip checkpoint"), 1);
}

TEST(event_count_is_checkpointed) {
  bootWithOled();
  Gps g;
  g.kmh = 40;
  g.run(1500);
  sim::analogMv[4] = mvOf(-0.6);
  g.run(1000);
  sim::analogMv[4] = 1650;
  g.run(62000);
  CHECK_CONTAINS(sim::serialOut, "trip checkpoint dist_m=0 max_kmh=40.0 events=1");
  TripCkpt k;
  CHECK(nvsCkpt(k));
  CHECK_EQ((int)k.events[0], 1);
  CHECK(k.maxGLon > 0.55f && k.maxGLon < 0.65f);  // peak longitudinal g is checkpointed too
}

TEST(restore_on_boot_from_nvs) {
  Trip t;
  t.distM = 1234; t.maxKmh = 88; t.movingS = 3600;
  t.events[0] = t.events[1] = t.events[2] = 1;
  t.maxGLon = 0.5f; t.maxGLat = 0.25f;
  putTrip(t);
  bootWithOled();
  CHECK_CONTAINS(sim::serialOut, "trip restored dist_m=1234 max_kmh=88.0 events=3");
  sim::runFor(300);
  CHECK_CONTAINS(status(), "dist_m=1234 max_kmh=88.0 brake=1 accel=1 corner_l=1 corner_r=0");
  std::string j = sim::httpGet("/api/status").body;
  CHECK_CONTAINS(j, "\"dist_km\":1.234");
  CHECK_CONTAINS(j, "\"moving_s\":3600");
  CHECK_CONTAINS(j, "\"ev\":{\"brake\":1,\"accel\":1,\"corner_l\":1,\"corner_r\":0}");
  CHECK_CONTAINS(j, "\"max_g\":{\"lon\":0.50,\"lat\":0.25}");
}

TEST(no_restore_line_without_saved_trip) {
  bootWithOled();
  CHECK_NOT_CONTAINS(sim::serialOut, "trip restored");
  CHECK_NOT_CONTAINS(sim::serialOut, "trip restore failed");
}

TEST(restore_bad_crc_starts_fresh) {
  Trip t;
  t.distM = 1234;
  putTrip(t);
  sim::prefs["trip"]["trip"][3] ^= 0x01;  // one bit of distM flipped (torn / corrupt write)
  bootWithOled();
  CHECK_CONTAINS(sim::serialOut, "trip restore failed, starting fresh\r\n");
  CHECK_NOT_CONTAINS(sim::serialOut, "trip restored");
  sim::runFor(300);
  CHECK_CONTAINS(status(), "dist_m=0 max_kmh=0.0");
}

TEST(restore_wrong_size_or_version_starts_fresh) {
  putPref("trip", (uint32_t)42);  // 4 bytes: not a checkpoint
  bootWithOled();
  CHECK_CONTAINS(sim::serialOut, "trip restore failed, starting fresh");
  sim::reset();
  Trip t;
  t.distM = 99;
  TripCkpt k;
  tripToCkpt(t, k);
  k.version = 0;
  k.crc = tripCkptCrc(k);
  sim::prefs["trip"]["trip"] = std::string((const char *)&k, sizeof k);
  bootWithOled();
  CHECK_CONTAINS(sim::serialOut, "trip restore failed, starting fresh");
}

TEST(restore_rejects_negative_or_nan_values_even_with_good_crc) {
  Trip t;
  t.distM = -5;
  putTrip(t);
  bootWithOled();
  CHECK_CONTAINS(sim::serialOut, "trip restore failed, starting fresh");
  sim::reset();
  t.distM = 10;
  t.maxKmh = NAN;
  putTrip(t);
  bootWithOled();
  CHECK_CONTAINS(sim::serialOut, "trip restore failed, starting fresh");
}

TEST(checkpoint_is_a_single_blob_key) {
  bootWithOled();
  Gps g;
  g.kmh = 36;
  g.move = true;
  g.run(61000);
  CHECK(sim::prefs["trip"].count("trip") == 1);
  CHECK_EQ(sim::prefs["trip"]["trip"].size(), sizeof(TripCkpt));
  for (const char *old : {"t_dist", "t_max", "t_mov", "t_brk", "t_acc", "t_crl", "t_crr"})
    CHECK(sim::prefs["trip"].count(old) == 0);
  TripCkpt k;
  CHECK(nvsCkpt(k));
  CHECK(k.movingS >= 57 && k.movingS <= 61);
}

TEST(restored_trip_keeps_accumulating) {
  Trip t;
  t.distM = 1000;
  t.maxKmh = 60;
  putTrip(t);
  bootWithOled();
  Gps g;
  g.kmh = 36;
  g.move = true;
  g.run(12000);
  double d = numAfter(status(), "dist_m=");
  CHECK(d >= 1080 && d <= 1100);
  CHECK_CONTAINS(sim::serialOut, "max_kmh=60.0");
}

TEST(reboot_after_checkpoint_resumes_trip) {
  bootWithOled();
  Gps g;
  g.kmh = 36;
  g.move = true;
  g.run(62000);
  double cp = nvsDist();
  sim::serialOut.clear();
  setup();  // power cycle
  char want[64];
  std::snprintf(want, sizeof want, "trip restored dist_m=%.0f", cp);
  CHECK_CONTAINS(sim::serialOut, want);
}

TEST(trip_reset_clears_stats_and_nvs) {
  Trip t;
  t.distM = 1234; t.maxKmh = 88; t.events[0] = 2;
  putTrip(t);
  bootWithOled();
  sim::runFor(300);
  sim::serialIn += "trip reset\n";
  sim::runFor(100);
  CHECK_CONTAINS(sim::serialOut, "trip reset\r\n");
  CHECK_CONTAINS(status(), "dist_m=0 max_kmh=0.0 brake=0 accel=0 corner_l=0 corner_r=0");
  CHECK(sim::prefs["trip"].count("trip") == 0);
  CHECK_CONTAINS(sim::httpGet("/api/status").body, "\"last_event\":\"\"");
  sim::serialOut.clear();
  setup();
  CHECK_NOT_CONTAINS(sim::serialOut, "trip restored");
}

TEST(trip_reset_keeps_calibration) {
  putNominalCal();
  Trip t;
  t.distM = 50;
  putTrip(t);
  bootWithOled();
  sim::serialIn += "trip reset\n";
  sim::runFor(100);
  CHECK(sim::prefs["trip"].count("cal_ok") == 1);
  CHECK_CONTAINS(status(), "acc=OK");
}

TEST(trip_reset_while_driving_restarts_from_zero) {
  bootWithOled();
  Gps g;
  g.kmh = 36;
  g.move = true;
  g.run(10000);
  sim::serialIn += "trip reset\n";
  g.run(5000);
  double d = numAfter(status(), "dist_m=");
  CHECK(d > 20 && d < 70);
}
