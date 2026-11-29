// Harsh-driving events: thresholds, hold, hysteresis, lockout, speed gates, flags.
#include "accel.h"
#include "tt_common.h"

using namespace tt;

namespace {

// Pure helper: feed a constant (ax, ay) every 10 ms from t0 to t1 (inclusive of t0, exclusive of t1).
// Returns true if an event finished during the span (fills out).
bool hold(EvtChannel &c, uint8_t type, float ax, float ay, unsigned long t0, unsigned long t1, bool gpsOk,
          float kmh, EvtResult &out) {
  bool got = false;
  for (unsigned long t = t0; t < t1; t += 10) got |= evtStep(c, type, ax, ay, t, gpsOk, kmh, out);
  return got;
}

// One event channel run: signal `s` (oriented positive) for holdMs starting at t=100, then released at t=100+holdMs.
// Returns whether an event was reported.
bool pulse(uint8_t type, float s, unsigned long holdMs, bool gpsOk = true, float kmh = 50.0f, EvtResult *res = nullptr) {
  EvtChannel c;
  EvtResult r = {};
  float ax = 0, ay = 0;
  float mag = s;
  switch (type) {
    case EVT_BRAKE: ax = -mag; break;
    case EVT_ACCEL: ax = mag; break;
    case EVT_CORNER_L: ay = mag; break;
    default: ay = -mag; break;
  }
  bool got = false;
  got |= hold(c, type, ax, ay, 100, 100 + holdMs, gpsOk, kmh, r);
  got |= evtStep(c, type, 0, 0, 100 + holdMs, gpsOk, kmh, r);  // release
  if (res) *res = r;
  return got;
}

// ---- sketch-level helpers ----
void driveBrake(Gps *g, float mvX = 1452 /* -0.6 g */, unsigned long holdMs = 1000) {
  sim::analogMv[4] = (int)mvX;
  if (g) g->run(holdMs); else sim::runFor(holdMs);
  sim::analogMv[4] = 1650;
  if (g) g->run(600); else sim::runFor(600);
}

}  // namespace

// ================= pure logic: thresholds =================

TEST(brake_threshold_exactly_and_just_below) {
  CHECK(pulse(EVT_BRAKE, 0.35f, 500));
  CHECK(!pulse(EVT_BRAKE, 0.349f, 500));
  CHECK(!pulse(EVT_BRAKE, 0.34f, 500));
  CHECK(pulse(EVT_BRAKE, 0.351f, 500));
}

TEST(accel_threshold_exactly_and_just_below) {
  CHECK(pulse(EVT_ACCEL, 0.30f, 500));
  CHECK(!pulse(EVT_ACCEL, 0.299f, 500));
  CHECK(pulse(EVT_ACCEL, 0.301f, 500));
}

TEST(corner_threshold_exactly_and_just_below_both_directions) {
  CHECK(pulse(EVT_CORNER_L, 0.40f, 700));
  CHECK(!pulse(EVT_CORNER_L, 0.399f, 700));
  CHECK(pulse(EVT_CORNER_R, 0.40f, 700));
  CHECK(!pulse(EVT_CORNER_R, 0.399f, 700));
}

TEST(wrong_direction_never_triggers) {
  EvtChannel c;
  EvtResult r;
  CHECK(!hold(c, EVT_BRAKE, +0.8f, 0, 0, 1000, true, 50, r));  // accelerating is not braking
  CHECK(!hold(c, EVT_ACCEL, -0.8f, 0, 0, 1000, true, 50, r));
  CHECK(!hold(c, EVT_CORNER_L, 0, -0.8f, 0, 1000, true, 50, r));
  CHECK(!hold(c, EVT_CORNER_R, 0, +0.8f, 0, 1000, true, 50, r));
}

// ================= pure logic: hold time =================

TEST(brake_hold_exactly_300ms_counts_299_does_not) {
  EvtResult r = {};
  CHECK(pulse(EVT_BRAKE, 0.5f, 300, true, 50, &r));
  CHECK_EQ(r.durMs, 300UL);
  CHECK(!pulse(EVT_BRAKE, 0.5f, 299));
  CHECK(!pulse(EVT_BRAKE, 0.5f, 290));
}

TEST(accel_hold_exactly_300ms_counts_299_does_not) {
  CHECK(pulse(EVT_ACCEL, 0.5f, 300));
  CHECK(!pulse(EVT_ACCEL, 0.5f, 299));
}

TEST(corner_hold_exactly_500ms_counts_499_does_not) {
  CHECK(pulse(EVT_CORNER_L, 0.6f, 500));
  CHECK(!pulse(EVT_CORNER_L, 0.6f, 499));
  CHECK(pulse(EVT_CORNER_R, 0.6f, 500));
  CHECK(!pulse(EVT_CORNER_R, 0.6f, 499));
}

// ================= pure logic: hysteresis =================

TEST(hysteresis_band_keeps_one_event_and_release_is_at_or_below_025) {
  EvtChannel c;
  EvtResult r = {};
  CHECK(!hold(c, EVT_BRAKE, -0.40f, 0, 0, 400, true, 50, r));
  // 0.30 g is between release (0.25) and trigger (0.35): still inside the event
  CHECK(!hold(c, EVT_BRAKE, -0.30f, 0, 400, 900, true, 50, r));
  CHECK(!hold(c, EVT_BRAKE, -0.2501f, 0, 900, 1000, true, 50, r));
  // back up over the trigger: same event, not a second one
  CHECK(!hold(c, EVT_BRAKE, -0.45f, 0, 1000, 1200, true, 50, r));
  // exactly at release ends it
  CHECK(evtStep(c, EVT_BRAKE, -0.25f, 0, 1200, true, 50, r));
  CHECK_EQ(r.durMs, 1200UL);
  CHECK(std::fabs(r.peakG + 0.45f) < 1e-6);
}

TEST(hysteresis_release_thresholds_for_accel_and_corner) {
  EvtChannel a;
  EvtResult r = {};
  hold(a, EVT_ACCEL, 0.4f, 0, 0, 400, true, 50, r);
  CHECK(!evtStep(a, EVT_ACCEL, 0.2001f, 0, 400, true, 50, r));
  CHECK(evtStep(a, EVT_ACCEL, 0.20f, 0, 410, true, 50, r));
  EvtChannel k;
  hold(k, EVT_CORNER_L, 0, 0.6f, 0, 600, true, 50, r);
  CHECK(!evtStep(k, EVT_CORNER_L, 0, 0.3001f, 600, true, 50, r));
  CHECK(evtStep(k, EVT_CORNER_L, 0, 0.30f, 610, true, 50, r));
}

TEST(chatter_around_trigger_without_hold_gives_no_event) {
  EvtChannel c;
  EvtResult r;
  bool got = false;
  for (unsigned long t = 0; t < 2000; t += 10) {
    float ax = ((t / 50) % 2) ? -0.40f : -0.10f;  // 50 ms bursts
    got |= evtStep(c, EVT_BRAKE, ax, 0, t, true, 50, r);
  }
  CHECK(!got);
}

// ================= pure logic: lockout =================

TEST(lockout_blocks_same_type_for_3000ms_then_allows) {
  EvtChannel c;
  EvtResult r = {};
  CHECK(!hold(c, EVT_BRAKE, -0.5f, 0, 0, 500, true, 50, r));
  CHECK(evtStep(c, EVT_BRAKE, 0, 0, 500, true, 50, r));  // ends at 500
  // trigger again 2999 ms after the end: blocked (stays idle)
  CHECK(!evtStep(c, EVT_BRAKE, -0.5f, 0, 3499, true, 50, r));
  CHECK(c.phase == EVP_IDLE);
  // exactly 3000 ms after the end: allowed to start
  CHECK(!evtStep(c, EVT_BRAKE, -0.5f, 0, 3500, true, 50, r));
  CHECK(c.phase == EVP_PENDING);
  hold(c, EVT_BRAKE, -0.5f, 0, 3510, 3900, true, 50, r);
  CHECK(evtStep(c, EVT_BRAKE, 0, 0, 3900, true, 50, r));
}

TEST(lockout_is_per_type_and_first_event_never_locked) {
  EvtChannel b, a;
  EvtResult r = {};
  hold(b, EVT_BRAKE, -0.5f, 0, 10, 500, true, 50, r);
  CHECK(evtStep(b, EVT_BRAKE, 0, 0, 500, true, 50, r));
  // accel channel is independent of the brake lockout and starts at t=600 < 3000
  CHECK(!hold(a, EVT_ACCEL, 0.5f, 0, 600, 1000, true, 50, r));
  CHECK(evtStep(a, EVT_ACCEL, 0, 0, 1000, true, 50, r));
}

// ================= pure logic: speed gates =================

TEST(brake_speed_gate_15kmh_exact) {
  CHECK(pulse(EVT_BRAKE, 0.5f, 500, true, 15.0f));
  CHECK(!pulse(EVT_BRAKE, 0.5f, 500, true, 14.99f));
  CHECK(!pulse(EVT_BRAKE, 0.5f, 500, true, 0.0f));
}

TEST(corner_speed_gate_20kmh_exact) {
  CHECK(pulse(EVT_CORNER_L, 0.6f, 700, true, 20.0f));
  CHECK(!pulse(EVT_CORNER_L, 0.6f, 700, true, 19.99f));
  CHECK(pulse(EVT_CORNER_R, 0.6f, 700, true, 20.0f));
  CHECK(!pulse(EVT_CORNER_R, 0.6f, 700, true, 19.99f));
}

TEST(accel_speed_gate_5kmh_exact_without_rise) {
  CHECK(pulse(EVT_ACCEL, 0.5f, 500, true, 5.0f));
  CHECK(!pulse(EVT_ACCEL, 0.5f, 500, true, 4.99f));  // needs a rise and none comes
}

TEST(speed_gate_is_not_applied_without_gps_and_event_is_nogps) {
  EvtResult r = {};
  CHECK(pulse(EVT_BRAKE, 0.5f, 500, false, NAN, &r));
  CHECK(r.nogps);
  CHECK(std::isnan(r.kmh));
  CHECK(pulse(EVT_CORNER_R, 0.6f, 700, false, NAN, &r));
  CHECK(r.nogps);
}

TEST(nan_speed_with_fix_counts_as_too_slow) {
  CHECK(!pulse(EVT_BRAKE, 0.5f, 500, true, NAN));
  CHECK(!pulse(EVT_CORNER_L, 0.6f, 700, true, NAN));
}

TEST(accel_rise_rule_launch_from_standstill) {
  EvtChannel c;
  EvtResult r = {};
  // start at 3 km/h (< 5), speed reaches 8 km/h by the end: rise 5.0 exactly -> event
  CHECK(!hold(c, EVT_ACCEL, 0.5f, 0, 0, 400, true, 3.0f, r));
  CHECK(evtStep(c, EVT_ACCEL, 0, 0, 400, true, 8.0f, r));
  CHECK(!r.nogps);
  CHECK(std::fabs(r.kmh - 3.0f) < 1e-6);
  // rise of 4.9: no event
  EvtChannel d;
  hold(d, EVT_ACCEL, 0.5f, 0, 0, 400, true, 3.0f, r);
  CHECK(!evtStep(d, EVT_ACCEL, 0, 0, 400, true, 7.9f, r));
  // GPS lost at the end: no event
  EvtChannel e;
  hold(e, EVT_ACCEL, 0.5f, 0, 0, 400, true, 3.0f, r);
  CHECK(!evtStep(e, EVT_ACCEL, 0, 0, 400, false, NAN, r));
}

TEST(rise_rule_does_not_apply_to_brake_or_corner) {
  EvtChannel c;
  EvtResult r;
  hold(c, EVT_BRAKE, -0.5f, 0, 0, 400, true, 2.0f, r);
  CHECK(c.phase == EVP_IDLE);
}

// ================= pure logic: sign / peak =================

TEST(event_peak_sign_matches_vehicle_frame) {
  EvtResult r = {};
  pulse(EVT_BRAKE, 0.5f, 500, true, 50, &r);
  CHECK(std::fabs(r.peakG + 0.5f) < 1e-6);  // braking negative
  pulse(EVT_ACCEL, 0.5f, 500, true, 50, &r);
  CHECK(std::fabs(r.peakG - 0.5f) < 1e-6);
  pulse(EVT_CORNER_L, 0.6f, 700, true, 50, &r);
  CHECK(std::fabs(r.peakG - 0.6f) < 1e-6);  // left positive
  pulse(EVT_CORNER_R, 0.6f, 700, true, 50, &r);
  CHECK(std::fabs(r.peakG + 0.6f) < 1e-6);  // right negative
  CHECK(std::string(evtName(EVT_CORNER_L)) == "CORNER_L");
  CHECK(std::string(evtName(EVT_CORNER_R)) == "CORNER_R");
}

TEST(reset_drops_a_pending_event) {
  EvtChannel c;
  EvtResult r;
  hold(c, EVT_BRAKE, -0.5f, 0, 0, 400, true, 50, r);
  CHECK(c.phase == EVP_ACTIVE);
  evtReset(c);
  CHECK(!evtStep(c, EVT_BRAKE, 0, 0, 410, true, 50, r));
}

// ================= sketch: end to end =================

TEST(brake_at_1535mv_just_below_threshold_does_not_trigger) {
  // 1 mV = 0.003 g: -0.3485 g (below 0.35)
  bootWithOled();
  sim::analogMv[4] = 1535;
  sim::runFor(3000);
  sim::analogMv[4] = 1650;
  sim::runFor(600);
  CHECK_NOT_CONTAINS(sim::serialOut, "event ");
}

TEST(brake_at_1534mv_just_above_threshold_triggers) {
  // -0.3515 g
  bootWithOled();
  sim::analogMv[4] = 1534;
  sim::runFor(3000);
  sim::analogMv[4] = 1650;
  sim::runFor(600);
  CHECK_CONTAINS(sim::serialOut, "event BRAKE g=-0.35");
}

TEST(accel_at_1750mv_triggers_1748mv_does_not) {
  bootWithOled();
  sim::analogMv[4] = 1748;  // +0.297 g
  sim::runFor(3000);
  sim::analogMv[4] = 1650;
  sim::runFor(600);
  CHECK_NOT_CONTAINS(sim::serialOut, "event ");
  sim::analogMv[4] = 1750;  // +0.303 g
  sim::runFor(3000);
  sim::analogMv[4] = 1650;
  sim::runFor(600);
  CHECK_CONTAINS(sim::serialOut, "event ACCEL g=+0.30");
}

TEST(corner_left_and_right_at_threshold_edges) {
  bootWithOled();
  sim::analogMv[5] = 1781;  // +0.397 g
  sim::runFor(4000);
  sim::analogMv[5] = 1519;  // -0.397 g
  sim::runFor(4000);
  sim::analogMv[5] = 1650;
  sim::runFor(600);
  CHECK_NOT_CONTAINS(sim::serialOut, "event ");
  sim::analogMv[5] = 1783;  // +0.403 g
  sim::runFor(4000);
  sim::analogMv[5] = 1650;
  sim::runFor(600);
  CHECK_CONTAINS(sim::serialOut, "event CORNER_L g=+0.40");
  CHECK_NOT_CONTAINS(sim::serialOut, "CORNER_R");
  sim::analogMv[5] = 1517;  // -0.403 g
  sim::runFor(4000);
  sim::analogMv[5] = 1650;
  sim::runFor(600);
  CHECK_CONTAINS(sim::serialOut, "event CORNER_R g=-0.40");
  CHECK_CONTAINS(sim::httpGet("/api/status").body, "\"corner_l\":1,\"corner_r\":1");
}

TEST(brake_only_fires_brake_and_accel_only_fires_accel) {
  bootWithOled();
  sim::runFor(300);
  driveBrake(nullptr, mvOf(-0.6));
  CHECK_CONTAINS(sim::serialOut, "event BRAKE g=-0.60");
  CHECK_NOT_CONTAINS(sim::serialOut, "event ACCEL");
  CHECK_NOT_CONTAINS(sim::serialOut, "event CORNER");
  sim::analogMv[4] = mvOf(0.5);
  sim::runFor(1000);
  sim::analogMv[4] = 1650;
  sim::runFor(600);
  CHECK_CONTAINS(sim::serialOut, "event ACCEL g=+0.50");
  CHECK_EQ(count(sim::serialOut, "event BRAKE"), 1);
}

TEST(brake_event_log_line_exact_with_fix_and_cal) {
  putNominalCal();
  bootWithOled();
  Gps g;
  g.kmh = 40;
  g.run(2000);
  driveBrake(&g);
  CHECK_CONTAINS(sim::serialOut, "ms=");
  CHECK_CONTAINS(sim::serialOut, " kmh=40 flags=none");
  CHECK_CONTAINS(sim::serialOut, "event BRAKE g=-0.60 ms=");
  CHECK_CONTAINS(sim::httpGet("/api/status").body, "\"brake\":1");
  CHECK_CONTAINS(sim::httpGet("/api/status").body, "\"last_event\":\"BRAKE -0.60g none\"");
}

TEST(flags_uncal_fix) {
  bootWithOled();
  Gps g;
  g.kmh = 40;
  g.run(2000);
  driveBrake(&g);
  CHECK_CONTAINS(sim::serialOut, " kmh=40 flags=uncal\r\n");
}

TEST(flags_cal_nogps_is_nogps) {
  putNominalCal();
  bootWithOled();
  sim::runFor(500);
  driveBrake(nullptr);
  CHECK_CONTAINS(sim::serialOut, " kmh=-- flags=nogps\r\n");
}

TEST(flags_uncal_nogps_both) {
  bootWithOled();
  sim::runFor(500);
  driveBrake(nullptr);
  CHECK_CONTAINS(sim::serialOut, " kmh=-- flags=uncal,nogps\r\n");
}

TEST(brake_gate_integration_14kmh_ignored_16kmh_logged) {
  bootWithOled();
  Gps g;
  g.kmh = 14;
  g.run(2000);
  driveBrake(&g);
  CHECK_NOT_CONTAINS(sim::serialOut, "event ");
  g.kmh = 16;
  g.run(1100);
  driveBrake(&g);
  CHECK_CONTAINS(sim::serialOut, "event BRAKE");
  CHECK_CONTAINS(sim::serialOut, " kmh=16 flags=uncal");
}

TEST(corner_gate_integration_19_vs_21kmh) {
  bootWithOled();
  Gps g;
  g.kmh = 19;
  g.run(2000);
  sim::analogMv[5] = mvOf(0.7);
  g.run(1500);
  sim::analogMv[5] = 1650;
  g.run(600);
  CHECK_NOT_CONTAINS(sim::serialOut, "event ");
  g.kmh = 21;
  g.run(1100);
  sim::analogMv[5] = mvOf(0.7);
  g.run(1500);
  sim::analogMv[5] = 1650;
  g.run(600);
  CHECK_CONTAINS(sim::serialOut, "event CORNER_L");
}

TEST(accel_launch_rise_rule_integration) {
  bootWithOled();
  Gps g;
  g.kmh = 2;
  g.run(2000);
  // hard launch, but speed stays 2 km/h: not a drive event
  sim::analogMv[4] = mvOf(0.5);
  g.run(1000);
  sim::analogMv[4] = 1650;
  g.run(600);
  CHECK_NOT_CONTAINS(sim::serialOut, "event ");
  // wait out nothing (no lockout yet); launch again, speed climbs to 9 km/h while accelerating
  g.run(1000);
  sim::analogMv[4] = mvOf(0.5);
  g.run(400);
  g.kmh = 9;
  g.run(1500);
  sim::analogMv[4] = 1650;
  g.run(600);
  CHECK_CONTAINS(sim::serialOut, "event ACCEL g=+0.50");
  CHECK_CONTAINS(sim::serialOut, " kmh=2 flags=uncal");
}

TEST(accel_gate_integration_stopped_vs_6kmh) {
  bootWithOled();
  Gps g;
  g.kmh = 4;
  g.run(2000);
  sim::analogMv[4] = mvOf(0.5);
  g.run(1000);
  sim::analogMv[4] = 1650;
  g.run(600);
  CHECK_NOT_CONTAINS(sim::serialOut, "event ");
  g.kmh = 6;
  g.run(1100);
  sim::analogMv[4] = mvOf(0.5);
  g.run(1000);
  sim::analogMv[4] = 1650;
  g.run(600);
  CHECK_CONTAINS(sim::serialOut, "event ACCEL");
}

TEST(lockout_integration_second_brake_within_3s_dropped_later_one_logged) {
  bootWithOled();
  sim::runFor(300);
  driveBrake(nullptr, mvOf(-0.6), 900);  // event 1
  CHECK_EQ(count(sim::serialOut, "event BRAKE"), 1);
  sim::runFor(500);
  driveBrake(nullptr, mvOf(-0.6), 900);  // ~1.5 s after the end: inside the lockout
  CHECK_EQ(count(sim::serialOut, "event BRAKE"), 1);
  sim::runFor(3200);
  driveBrake(nullptr, mvOf(-0.6), 900);  // well after
  CHECK_EQ(count(sim::serialOut, "event BRAKE"), 2);
}

TEST(short_spikes_ignored_for_every_event_type_end_to_end) {
  bootWithOled();
  sim::runFor(500);
  int mvs[2] = {mvOf(0.9), mvOf(-0.9)};
  for (int pin = 4; pin <= 5; pin++)
    for (int v : mvs) {
      sim::analogMv[pin] = v;
      sim::runFor(120);
      sim::analogMv[pin] = 1650;
      sim::runFor(1500);
    }
  CHECK_NOT_CONTAINS(sim::serialOut, "event ");
}

TEST(stale_gps_is_treated_as_no_gps_for_events) {
  putNominalCal();
  bootWithOled();
  Gps g;
  g.kmh = 40;
  g.run(2000);
  // sentences keep coming but no longer qualify -> STALE after 5 s
  g.sats = 2;
  g.run(7000);
  CHECK_CONTAINS(sim::serialOut, "gps FIX -> STALE");
  driveBrake(&g);
  CHECK_CONTAINS(sim::serialOut, " kmh=-- flags=nogps");
}

// ================= stuck events / Z plausibility =================

TEST(pure_event_longer_than_5s_dropped_and_rearmed_after_release) {
  EvtChannel c;
  EvtResult r = {};
  CHECK(!hold(c, EVT_BRAKE, -0.5f, 0, 0, 5001, true, 50, r));
  CHECK(c.phase == EVP_ACTIVE);
  CHECK(!c.justDropped);
  CHECK(!evtStep(c, EVT_BRAKE, -0.5f, 0, 1.0f, 5010, true, 50, r));  // 5010 ms in: > 5000
  CHECK(c.phase == EVP_STUCK);
  CHECK(c.justDropped);
  c.justDropped = false;
  CHECK(!hold(c, EVT_BRAKE, -0.5f, 0, 5020, 9000, true, 50, r));  // still in: stays stuck, no second drop
  CHECK(!c.justDropped);
  CHECK(!evtStep(c, EVT_BRAKE, 0, 0, 9000, true, 50, r));  // release: no event
  CHECK(c.phase == EVP_IDLE);
  CHECK(!c.hadEvent);  // no lockout from a dropped one
  CHECK(!hold(c, EVT_BRAKE, -0.5f, 0, 9010, 9400, true, 50, r));
  CHECK(evtStep(c, EVT_BRAKE, 0, 0, 9400, true, 50, r));  // re-armed: a real one counts
}

TEST(pure_event_of_exactly_5000ms_still_counts) {
  EvtResult r = {};
  CHECK(pulse(EVT_BRAKE, 0.5f, 5000, true, 50, &r));
  CHECK_EQ(r.durMs, 5000UL);
}

TEST(pure_z_gate_at_start_and_throughout) {
  EvtChannel c;
  EvtResult r = {};
  // Z 0.75 / 1.25 exactly at the tolerance: allowed
  for (unsigned long t = 0; t < 400; t += 10) evtStep(c, EVT_BRAKE, -0.5f, 0, 0.75f, t, true, 50, r);
  CHECK(evtStep(c, EVT_BRAKE, 0, 0, 1.25f, 400, true, 50, r));
  // Z 0.74 at the start: never starts
  EvtChannel d;
  for (unsigned long t = 0; t < 400; t += 10) evtStep(d, EVT_BRAKE, -0.5f, 0, 0.74f, t, true, 50, r);
  CHECK(d.phase == EVP_IDLE);
  // Z leaves the window mid-event: aborted silently, nothing on release
  EvtChannel e;
  for (unsigned long t = 0; t < 350; t += 10) evtStep(e, EVT_BRAKE, -0.5f, 0, 1.0f, t, true, 50, r);
  CHECK(e.phase == EVP_ACTIVE);
  evtStep(e, EVT_BRAKE, -0.5f, 0, 1.26f, 350, true, 50, r);
  CHECK(e.phase == EVP_IDLE);
  CHECK(!e.justDropped);
  CHECK(!evtStep(e, EVT_BRAKE, 0, 0, 1.0f, 360, true, 50, r));
}

TEST(constant_minus_0_4g_on_x_for_10s_is_not_an_event) {
  putNominalCal();
  bootWithOled();
  Gps g;
  g.kmh = 40;
  g.run(2000);
  sim::analogMv[4] = mvOf(-0.4);  // mount slipped / tilted: a constant offset
  g.run(10000);
  sim::analogMv[4] = 1650;
  g.run(1000);
  CHECK_NOT_CONTAINS(sim::serialOut, "event BRAKE g=");
  CHECK_EQ(count(sim::serialOut, "event BRAKE dropped ms>5000\r\n"), 1);
  CHECK_CONTAINS(status(), "brake=0");
  // re-armed: a real brake afterwards is logged
  driveBrake(&g);
  CHECK_CONTAINS(sim::serialOut, "event BRAKE g=-0.60");
}

TEST(crank_sag_x_and_z_together_is_not_a_brake_even_when_long) {
  putNominalCal();
  bootWithOled();
  Gps g;
  g.kmh = 40;  // speed gate open, so only the Z gate can stop it
  g.run(2000);
  // ratiometric: Vs 3.3 -> 2.9 V moves zero-g to 1450 mV and Z (+1 g) to 1740 mV
  sim::analogMv[4] = 1450; sim::analogMv[5] = 1450; sim::analogMv[6] = 1740;
  g.run(1500);
  accelAtRest();
  g.run(1500);
  CHECK_NOT_CONTAINS(sim::serialOut, "event ");
  CHECK_NOT_CONTAINS(sim::serialOut, "dropped");
}

TEST(real_brake_with_z_steady_still_logs) {
  putNominalCal();
  bootWithOled();
  Gps g;
  g.kmh = 40;
  g.run(2000);
  sim::analogMv[4] = mvOf(-0.45);
  sim::analogMv[6] = mvOf(1.05) ;  // slight nose-dive load change on Z
  g.run(1200);
  accelAtRest();
  g.run(600);
  CHECK_CONTAINS(sim::serialOut, "event BRAKE g=-0.45");
  CHECK_CONTAINS(sim::serialOut, " kmh=40 flags=none");
}

// ================= cal commands suppress events =================

TEST(no_events_within_3s_of_a_cal_command_then_events_again) {
  bootWithOled();
  sim::runFor(500);
  sim::serialIn += "cal\n";  // just the guide, the board is in someone's hand
  sim::runFor(20);
  driveBrake(nullptr, mvOf(-0.6), 1000);  // Z stays at 1 g: only the quiet window can stop it
  CHECK_NOT_CONTAINS(sim::serialOut, "event BRAKE");
  sim::runFor(2000);  // > 3 s after the command
  driveBrake(nullptr, mvOf(-0.6), 1000);
  CHECK_CONTAINS(sim::serialOut, "event BRAKE g=-0.60");
}

TEST(no_events_during_a_cal_capture) {
  bootWithOled();
  sim::runFor(500);
  sim::serialIn += "cal level\n";  // 5 s capture
  sim::runFor(3500);               // past the 3 s quiet window, capture still running
  driveBrake(nullptr, mvOf(-0.6), 1000);
  CHECK_NOT_CONTAINS(sim::serialOut, "event BRAKE");
  CHECK_CONTAINS(sim::serialOut, "cal level reject moving");  // the shake spoiled the capture
}

TEST(any_cal_subcommand_starts_the_quiet_window) {
  bootWithOled();
  sim::runFor(500);
  sim::serialIn += "cal save\n";  // rejected (nothing captured) but still a cal command
  sim::runFor(20);
  driveBrake(nullptr, mvOf(-0.6), 1000);
  CHECK_CONTAINS(sim::serialOut, "cal tumble reject missing");
  CHECK_NOT_CONTAINS(sim::serialOut, "event BRAKE");
}

// ================= peak g =================

TEST(max_g_tracks_peak_longitudinal_and_lateral_this_trip) {
  putNominalCal();
  bootWithOled();
  sim::runFor(500);
  driveBrake(nullptr, mvOf(-0.6), 1000);
  sim::analogMv[5] = mvOf(-0.45);
  sim::runFor(1000);
  sim::analogMv[5] = 1650;
  sim::runFor(600);
  std::string j = sim::httpGet("/api/status").body;
  double lon = numAfter(j, "\"lon\":"), lat = numAfter(j, "\"lat\":");
  CHECK(lon > 0.58 && lon < 0.61);  // held 300 ms through the 150 ms low-pass: a hair under 0.60
  CHECK(lat > 0.43 && lat < 0.46);
  sim::serialIn += "trip reset\n";
  sim::runFor(50);
  CHECK_CONTAINS(sim::httpGet("/api/status").body, "\"max_g\":{\"lon\":0.00,\"lat\":0.00}");
}

TEST(max_g_ignores_crank_sag_and_cal_handling) {
  putNominalCal();
  bootWithOled();
  sim::runFor(500);
  sim::analogMv[4] = 1450; sim::analogMv[5] = 1450; sim::analogMv[6] = 1740;  // sag: Z implausible
  sim::runFor(1500);
  accelAtRest();
  sim::runFor(1000);
  sim::serialIn += "cal x+\n";  // tumble: X reads +1 g
  sim::analogMv[4] = 1980; sim::analogMv[6] = 1650;
  sim::runFor(2100);
  accelAtRest();
  sim::runFor(500);
  std::string j = sim::httpGet("/api/status").body;
  // the sag itself (-0.6 g on X/Y) and the tumble +1 g are not records; only the
  // tail of the filter ramp after Z is plausible again leaves a trace (< 0.05 g)
  CHECK(numAfter(j, "\"lon\":") < 0.05);
  CHECK(numAfter(j, "\"lat\":") < 0.05);
}

TEST(pure_peak_needs_300ms_held_and_plausible) {
  Trip t;
  PeakHold h;
  unsigned long ms = 0;
  for (; ms < 290; ms += 10) tripPeakSample(t, h, -0.8f, 0, true, ms);  // 290 ms spike
  for (; ms < 1000; ms += 10) tripPeakSample(t, h, 0, 0, true, ms);
  CHECK(t.maxGLon < 0.01f);
  for (; ms < 1500; ms += 10) tripPeakSample(t, h, -0.5f, 0.3f, ms < 1200, ms);  // Z bad after 200 ms
  CHECK(t.maxGLon < 0.01f);
  for (; ms < 2000; ms += 10) tripPeakSample(t, h, -0.5f, 0.3f, true, ms);
  CHECK(std::fabs(t.maxGLon - 0.5f) < 1e-6);
  CHECK(std::fabs(t.maxGLat - 0.3f) < 1e-6);
  for (; ms < 3000; ms += 10) tripPeakSample(t, h, 0.2f, 0.1f, true, ms);  // smaller: peak kept
  CHECK(std::fabs(t.maxGLon - 0.5f) < 1e-6);
}
