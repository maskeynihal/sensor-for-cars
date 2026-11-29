// WiFi AP, HTTP endpoints, JSON builder, serial commands, OLED text.
#include "dashboard.h"
#include "tt_common.h"

using namespace tt;

namespace {
// Independent copy of the sketch's default password rule:
// "tt-" + 8 hex of FNV-1a over the 6 MAC bytes (LSB first) then "trip_tracker".
std::string expectedPass(uint64_t mac) {
  uint32_t h = 2166136261u;
  for (int i = 0; i < 6; i++) { h ^= (uint8_t)(mac >> (8 * i)); h *= 16777619u; }
  for (const char *p = "trip_tracker"; *p; p++) { h ^= (uint8_t)*p; h *= 16777619u; }
  char b[16];
  std::snprintf(b, sizeof b, "tt-%08x", h);
  return b;
}
void cmd(const std::string &c, unsigned long ms = 60) {
  sim::serialIn += c + "\n";
  sim::runFor(ms);
}
// The last complete line in the serial output that starts with `prefix` ("" if none).
std::string lastLine(const std::string &prefix) {
  const std::string &o = sim::serialOut;
  for (size_t p = o.rfind(prefix); p != std::string::npos; p = p ? o.rfind(prefix, p - 1) : std::string::npos) {
    if (p != 0 && o[p - 1] != '\n') continue;
    size_t e = o.find("\r\n", p);
    return e == std::string::npos ? "" : o.substr(p, e - p);
  }
  return "";
}
}  // namespace

// ---------------- WiFi AP ----------------

TEST(wifi_ap_started_with_ssid_password_and_server) {
  bootWithOled();
  CHECK_EQ(sim::wifiApCalls, 1);
  CHECK(sim::wifiApSsid == "trip_tracker");
  CHECK(sim::wifiApPass != "tripdash1");  // no shared literal default any more
  CHECK(sim::wifiApPass == expectedPass(sim::efuseMac));
  CHECK(sim::wifiApPass.size() == 11);
  CHECK_CONTAINS(sim::serialOut, "wifi ap trip_tracker 192.168.4.1 pass=" + sim::wifiApPass + "\r\n");
  CHECK_EQ(count(sim::serialOut, "wifi ap trip_tracker"), 1);
  CHECK_EQ(sim::httpGet("/").code, 200);
}

TEST(wifi_default_password_is_deterministic_per_mac) {
  sim::efuseMac = 0x112233445566ULL;
  bootWithOled();
  std::string a = sim::wifiApPass;
  CHECK(a == expectedPass(0x112233445566ULL));
  CHECK(a.compare(0, 3, "tt-") == 0);
  for (size_t i = 3; i < a.size(); i++) CHECK(std::isxdigit((unsigned char)a[i]));
  setup();  // same device, reboot: same password
  CHECK(sim::wifiApPass == a);
  sim::efuseMac = 0x112233445567ULL;  // another device (one MAC bit differs)
  setup();
  CHECK(sim::wifiApPass != a);
  CHECK(sim::wifiApPass == expectedPass(0x112233445567ULL));
}

TEST(wifi_password_shown_on_tft_for_10s_then_clients) {
  bootWithOled();
  sim::runFor(600);
  CHECK_CONTAINS(scr(), "PW " + sim::wifiApPass + "\n");
  CHECK_NOT_CONTAINS(scr(), "clients=");
  sim::runFor(9200);  // 9.8 s
  CHECK_CONTAINS(scr(), "PW ");
  sim::runFor(500);   // 10.3 s
  CHECK_NOT_CONTAINS(scr(), "PW ");
  CHECK_CONTAINS(scr(), "\nclients=0\n");
  sim::wifiClients = 2;
  sim::runFor(1300);
  CHECK_CONTAINS(scr(), "\nclients=2\n");
  CHECK_CONTAINS(scr(), "WiFi trip_tracker 192.168.4.1\n");
}

TEST(wifi_pass_override_applies_persists_and_clears) {
  bootWithOled();
  std::string def = sim::wifiApPass;
  sim::runFor(300);
  cmd("wifi pass correct horse battery");
  CHECK_CONTAINS(sim::serialOut, "wifi pass set\r\n");
  CHECK(sim::wifiApPass == "correct horse battery");
  CHECK_CONTAINS(sim::serialOut, "wifi ap trip_tracker 192.168.4.1 pass=correct horse battery\r\n");
  CHECK_EQ(sim::httpGet("/api/status").code, 200);  // server still up after the AP change
  sim::serialOut.clear();
  setup();  // reboot: override loaded from NVS
  CHECK(sim::wifiApPass == "correct horse battery");
  CHECK_CONTAINS(sim::serialOut, "pass=correct horse battery");
  cmd("wifi pass clear");
  CHECK_CONTAINS(sim::serialOut, "wifi pass cleared");
  CHECK(sim::wifiApPass == def);
  setup();
  CHECK(sim::wifiApPass == def);
}

TEST(wifi_pass_length_limits_8_and_63) {
  bootWithOled();
  std::string def = sim::wifiApPass;
  cmd("wifi pass 1234567");  // 7
  CHECK_CONTAINS(sim::serialOut, "wifi pass reject len=7 (8..63)");
  CHECK(sim::wifiApPass == def);
  CHECK(sim::prefs["trip"].count("ap_pass") == 0);
  cmd("wifi pass " + std::string(64, 'p'));
  CHECK_CONTAINS(sim::serialOut, "wifi pass reject len=64 (8..63)");
  CHECK(sim::wifiApPass == def);
  cmd("wifi pass 12345678");  // 8
  CHECK(sim::wifiApPass == "12345678");
  cmd("wifi pass " + std::string(63, 'q'));
  CHECK(sim::wifiApPass == std::string(63, 'q'));
}

TEST(wifi_pass_with_control_chars_rejected) {
  bootWithOled();
  cmd("wifi pass abc\tdefghij");
  CHECK_CONTAINS(sim::serialOut, "wifi pass reject chars");
}

TEST(wifi_pass_corrupt_nvs_value_falls_back_to_default) {
  sim::prefs["trip"]["ap_pass"] = "short";
  bootWithOled();
  CHECK(sim::wifiApPass == expectedPass(sim::efuseMac));
}

TEST(wifi_pass_set_while_ap_down_is_used_on_retry) {
  sim::wifiApOk = false;
  bootWithOled();
  cmd("wifi pass newpassword1");
  CHECK_CONTAINS(sim::serialOut, "wifi pass set");
  sim::wifiApOk = true;
  sim::runFor(61000);
  CHECK(sim::wifiApPass == "newpassword1");
  CHECK_CONTAINS(sim::serialOut, "pass=newpassword1");
}

// ---------------- `wifi` command / clients ----------------

TEST(wifi_command_reply_with_derived_default_pass) {
  bootWithOled();
  sim::serialOut.clear();
  cmd("wifi");
  std::string want = "wifi ap trip_tracker 192.168.4.1 pass=" + expectedPass(sim::efuseMac) + " clients=0 up=1";
  CHECK_CONTAINS(sim::serialOut, want + "\r\n");
  CHECK(lastLine("wifi ap ") == want);
  CHECK_EQ(count(sim::serialOut, "wifi ap "), 1);
  CHECK_NOT_CONTAINS(sim::serialOut, "unknown command");
  CHECK_EQ(sim::wifiApCalls, 1);  // read-only: does not restart the AP
}

TEST(wifi_command_reply_with_override_pass_and_clients) {
  bootWithOled();
  cmd("wifi pass correct horse battery");
  sim::wifiClients = 2;
  sim::serialOut.clear();
  cmd("wifi");
  std::string want = "wifi ap trip_tracker 192.168.4.1 pass=correct horse battery clients=2 up=1";
  CHECK_CONTAINS(sim::serialOut, want + "\r\n");
  CHECK(lastLine("wifi ap ") == want);
  CHECK(sim::wifiApPass == "correct horse battery");  // same pass the AP uses
}

TEST(wifi_command_when_ap_failed_shows_down) {
  sim::wifiApOk = false;
  bootWithOled();
  sim::wifiClients = 3;  // whatever the driver says, a down AP has no stations
  sim::runFor(3000);
  sim::serialOut.clear();
  cmd("wifi");
  std::string want = "wifi ap trip_tracker ip=-- pass=" + expectedPass(sim::efuseMac) + " clients=0 up=0";
  CHECK_CONTAINS(sim::serialOut, want + "\r\n");
  CHECK(lastLine("wifi ap ") == want);
  CHECK_NOT_CONTAINS(sim::serialOut, "wifi clients");
  CHECK_CONTAINS(status(), " wifi=0 ");
  CHECK_CONTAINS(sim::serialOut, " clients=0\r\n");
}

TEST(wifi_clients_change_logged_once_per_change) {
  bootWithOled();
  sim::runFor(2500);
  CHECK_NOT_CONTAINS(sim::serialOut, "wifi clients");  // 0 at boot is not a change
  sim::serialOut.clear();
  sim::wifiClients = 1;
  sim::runFor(1100);  // seen within one 1 s poll
  CHECK_CONTAINS(sim::serialOut, "\nwifi clients 1\r\n");
  sim::runFor(3000);
  CHECK_EQ(count(sim::serialOut, "wifi clients"), 1);
  sim::wifiClients = 2;
  sim::runFor(3000);
  CHECK_EQ(count(sim::serialOut, "wifi clients 2\r\n"), 1);
  sim::wifiClients = 0;
  sim::runFor(3000);
  CHECK_EQ(count(sim::serialOut, "wifi clients 0\r\n"), 1);
  CHECK_EQ(count(sim::serialOut, "wifi clients"), 3);
  CHECK_CONTAINS(status(), " clients=0\r\n");
}

TEST(status_ends_with_clients) {
  bootWithOled();
  sim::wifiClients = 2;
  sim::runFor(1100);
  std::string s = status();
  CHECK_CONTAINS(s, " wifi=1 ");
  CHECK_CONTAINS(s, " pitch=-- roll=-- clients=2\r\n");
  CHECK_EQ(count(s, "\r\n"), 1);
}

// ---------------- web task / snapshot ----------------

TEST(web_server_runs_in_its_own_task_on_core_0) {
  bootWithOled();
  CHECK_EQ(sim::tasksCreated, 1);
  CHECK_EQ(sim::lastTaskCore, 0);
  CHECK(sim::lastTaskStack >= 6144);
  setup();  // second boot of the same image: no second task
  CHECK_EQ(sim::tasksCreated, 1);
}

TEST(web_task_not_started_while_ap_is_down) {
  sim::wifiApOk = false;
  bootWithOled();
  CHECK_EQ(sim::tasksCreated, 0);
  sim::wifiApOk = true;
  sim::runFor(61000);
  CHECK_EQ(sim::tasksCreated, 1);
}

TEST(json_snapshot_is_at_most_250ms_old) {
  bootWithOled();
  sim::runFor(500);
  sim::analogMv[6] = 2310;  // Z 1 g -> 2 g, settles in ~1 s
  sim::runFor(1500);
  CHECK_CONTAINS(sim::httpGet("/api/status").body, "\"gz\":2.00");
}

TEST(loop_watchdog_enabled_and_reset_reason_logged) {
  sim::resetReason = ESP_RST_TASK_WDT;
  bootWithOled();
  CHECK(sim::loopWdtEnabled);
  CHECK_CONTAINS(sim::serialOut, "trip_tracker boot ok reset=task_wdt\r\n");
}

TEST(reset_reason_names) {
  struct { int r; const char *name; } m[] = {
      {ESP_RST_POWERON, "poweron"}, {ESP_RST_SW, "sw"},       {ESP_RST_PANIC, "panic"},
      {ESP_RST_INT_WDT, "int_wdt"}, {ESP_RST_TASK_WDT, "task_wdt"}, {ESP_RST_WDT, "wdt"},
      {ESP_RST_BROWNOUT, "brownout"}, {ESP_RST_DEEPSLEEP, "deepsleep"}, {ESP_RST_EXT, "ext"},
      {ESP_RST_UNKNOWN, "other"},   {ESP_RST_USB, "other"},
  };
  for (auto &e : m) {
    sim::serialOut.clear();
    sim::resetReason = e.r;
    setup();
    CHECK_CONTAINS(sim::serialOut, std::string("trip_tracker boot ok reset=") + e.name + "\r\n");
  }
}

TEST(wifi_ap_failure_logged_boot_continues_server_not_started) {
  sim::wifiApOk = false;
  bootWithOled();
  CHECK_CONTAINS(sim::serialOut, "wifi ap failed, retry 60 s");
  CHECK_CONTAINS(sim::serialOut, "trip_tracker boot ok");
  CHECK_EQ(sim::httpGet("/").code, 0);
  sim::runFor(2000);
  CHECK_CONTAINS(status(), "wifi=0");
}

TEST(wifi_ap_retried_after_exactly_60s_not_before) {
  sim::wifiApOk = false;
  bootWithOled();
  sim::runFor(59000);
  CHECK_EQ(sim::wifiApCalls, 1);
  sim::runFor(1500);
  CHECK_EQ(sim::wifiApCalls, 2);
  CHECK_EQ(count(sim::serialOut, "wifi ap failed, retry 60 s"), 2);
  sim::runFor(60000);
  CHECK_EQ(sim::wifiApCalls, 3);
}

TEST(wifi_ap_recovers_on_retry_and_serves_pages) {
  sim::wifiApOk = false;
  bootWithOled();
  sim::runFor(30000);
  sim::wifiApOk = true;
  sim::runFor(31000);
  CHECK_CONTAINS(sim::serialOut, "wifi ap trip_tracker 192.168.4.1");
  CHECK_EQ(sim::httpGet("/").code, 200);
  CHECK_EQ(sim::httpGet("/api/status").code, 200);
  int calls = sim::wifiApCalls;
  sim::runFor(130000);
  CHECK_EQ(sim::wifiApCalls, calls);  // no more retries once up
  CHECK_CONTAINS(status(), "wifi=1");
}

TEST(gps_and_accel_keep_working_while_wifi_is_down) {
  sim::wifiApOk = false;
  bootWithOled();
  Gps g;
  g.run(2000);
  CHECK_CONTAINS(sim::serialOut, "gps NO_FIX -> FIX");
}

// ---------------- HTTP ----------------

TEST(root_serves_html_page) {
  bootWithOled();
  sim::HttpResponse r = sim::httpGet("/");
  CHECK_EQ(r.code, 200);
  CHECK(r.contentType == "text/html");
  CHECK_CONTAINS(r.body, "<!doctype html>");
  CHECK_CONTAINS(r.body, "/api/status");
  CHECK_CONTAINS(r.body, "</html>");
}

TEST(unknown_paths_404) {
  bootWithOled();
  CHECK_EQ(sim::httpGet("/nope").code, 404);
  CHECK_EQ(sim::httpGet("/api").code, 404);
  CHECK_EQ(sim::httpGet("/api/status/x").code, 404);
}

TEST(status_json_is_json_content_type_and_braced) {
  bootWithOled();
  sim::runFor(300);
  sim::HttpResponse r = sim::httpGet("/api/status");
  CHECK_EQ(r.code, 200);
  CHECK(r.contentType == "application/json");
  CHECK(r.body.front() == '{' && r.body.back() == '}');
  CHECK_NOT_CONTAINS(r.body, ",}");
  CHECK_NOT_CONTAINS(r.body, "nan");
  CHECK_NOT_CONTAINS(r.body, "inf");
}

TEST(status_json_before_any_gps_has_nulls_and_no_fix) {
  bootWithOled();
  sim::runFor(500);
  std::string j = sim::httpGet("/api/status").body;
  CHECK_CONTAINS(j, "\"gps\":\"NO_DATA\"");
  CHECK_CONTAINS(j, "\"fix\":false");
  CHECK_CONTAINS(j, "\"sats\":0");
  CHECK_CONTAINS(j, "\"hdop\":null");
  CHECK_CONTAINS(j, "\"lat\":null,\"lon\":null");
  CHECK_CONTAINS(j, "\"kmh\":null,\"crs\":null,\"alt\":null,\"utc\":null");
  CHECK_CONTAINS(j, "\"acc\":\"UNCAL\",\"uncal\":true");
  CHECK_CONTAINS(j, "\"gx\":0.00,\"gy\":0.00,\"gz\":1.00");
  CHECK_CONTAINS(j, "\"dist_km\":0.000,\"max_kmh\":0.0,\"moving_s\":0");
  CHECK_CONTAINS(j, "\"ev\":{\"brake\":0,\"accel\":0,\"corner_l\":0,\"corner_r\":0}");
  CHECK_CONTAINS(j, "\"max_g\":{\"lon\":0.00,\"lat\":0.00}");
  CHECK_CONTAINS(j, "\"last_event\":\"\"");
  CHECK_CONTAINS(j, "\"vsup\":null");
}

TEST(status_json_gx_null_until_first_accel_sample) {
  sim::i2cDevices.push_back(0x3C);
  accelAtRest();
  setup();
  CHECK_CONTAINS(sim::httpGet("/api/status").body, "\"gx\":null,\"gy\":null,\"gz\":null");
}

TEST(status_json_with_fix_all_fields) {
  bootWithOled();
  Gps g;
  g.kmh = 36;
  g.course = 90;
  g.run(2500);
  std::string j = sim::httpGet("/api/status").body;
  CHECK_CONTAINS(j, "\"gps\":\"FIX\",\"fix\":true,\"sats\":8,\"hdop\":0.9");
  CHECK_CONTAINS(j, "\"lat\":27.717200,\"lon\":85.324000");
  CHECK_CONTAINS(j, "\"kmh\":36.0");
  CHECK_CONTAINS(j, "\"crs\":90");
  CHECK_CONTAINS(j, "\"alt\":1400");
  CHECK_CONTAINS(j, "\"utc\":\"06:00:0");
  CHECK_CONTAINS(j, "\"up_s\":2");
}

TEST(status_json_stale_keeps_last_speed_but_fix_false) {
  bootWithOled();
  Gps g;
  g.kmh = 36;
  g.run(2000);
  g.quality = 0;
  g.run(7000);
  std::string j = sim::httpGet("/api/status").body;
  CHECK_CONTAINS(j, "\"gps\":\"STALE\",\"fix\":false");
  CHECK_CONTAINS(j, "\"kmh\":36.0");
  CHECK_CONTAINS(j, "\"lat\":27.717200");
}

TEST(status_json_no_data_hides_speed_but_keeps_last_position) {
  bootWithOled();
  Gps g;
  g.kmh = 36;
  g.run(2000);
  sim::runFor(8000);
  std::string j = sim::httpGet("/api/status").body;
  CHECK_CONTAINS(j, "\"gps\":\"NO_DATA\",\"fix\":false");
  CHECK_CONTAINS(j, "\"kmh\":null,\"crs\":null");
  CHECK_CONTAINS(j, "\"lat\":27.717200");
}

TEST(status_json_negative_coordinates) {
  bootWithOled();
  Gps g;
  g.lat = -12.5;
  g.lon = -77.25;
  g.run(2000);
  CHECK_CONTAINS(sim::httpGet("/api/status").body, "\"lat\":-12.500000,\"lon\":-77.250000");
}

// ---------------- dashboard.h pure ----------------

TEST(json_builder_returns_minus_one_when_buffer_too_small) {
  StatusSnapshot s = {};
  s.gps = "FIX"; s.acc = "OK"; s.lastEvent = "";
  s.hdop = s.kmh = s.course = s.altM = s.gx = s.gy = s.gz = s.maxKmh = s.supplyV = NAN;
  s.lat = s.lon = NAN;
  s.utcHms = -1;
  char big[STATUS_JSON_MAX];
  int n = buildStatusJson(big, sizeof big, s);
  CHECK(n > 100 && n < STATUS_JSON_MAX);
  char small[64];
  CHECK_EQ(buildStatusJson(small, sizeof small, s), -1);
  CHECK_EQ(buildStatusJson(big, 1, s), -1);
  CHECK_EQ(buildStatusJson(nullptr, 100, s), -1);
  // exact fit: n bytes + NUL succeeds, n bytes fails
  char fit[STATUS_JSON_MAX];
  CHECK_EQ(buildStatusJson(fit, (size_t)n + 1, s), n);
  CHECK_EQ(buildStatusJson(fit, (size_t)n, s), -1);
}

TEST(json_worst_case_snapshot_fits_in_reserved_buffer) {
  StatusSnapshot s = {};
  s.upS = 4294967295UL; s.gps = "NO_DATA"; s.fix = true; s.sats = 99; s.hdop = 99.9f;
  s.lat = -89.123456; s.lon = -179.123456; s.kmh = 299.9f; s.course = 359; s.altM = -9999;
  s.utcHms = 235959; s.acc = "FAULT_RAIL"; s.uncal = true; s.gx = s.gy = s.gz = -3.59f;
  s.distM = 99999999.0; s.maxKmh = 299.9f; s.movingS = 4294967295UL;
  s.ev[0] = s.ev[1] = s.ev[2] = s.ev[3] = 4294967295U;
  s.lastEvent = "CORNER_R -0.40g uncal,nogps";
  s.supplyV = 14.4f;
  s.maxGLon = s.maxGLat = 9.99f;
  char buf[STATUS_JSON_MAX];
  int n = buildStatusJson(buf, sizeof buf, s);
  CHECK(n > 0);
  CHECK(n < STATUS_JSON_MAX - 64);  // headroom left
}

TEST(json_with_absurd_gps_values_from_the_wire_stays_valid) {
  bootWithOled();
  for (int i = 0; i < 3; i++) {
    sim::gpsIn += line("GPRMC,060000.00,A,2743.03200,N,08519.44000,E,99999999,1e38,161126,,,A");
    sim::gpsIn += line("GPGGA,060000.00,2743.03200,N,08519.44000,E,1,08,0.9,1e38,M,-41.0,M,,");
    sim::runFor(1000);
  }
  sim::HttpResponse r = sim::httpGet("/api/status");
  CHECK_EQ(r.code, 200);
  CHECK_CONTAINS(r.body, "\"gps\":\"FIX\"");
  CHECK_CONTAINS(r.body, "\"kmh\":null,\"crs\":null,\"alt\":null");
  CHECK(r.body.back() == '}');
  CHECK_NOT_CONTAINS(r.body, "nan");
  CHECK_NOT_CONTAINS(r.body, "inf");
}

TEST(json_utc_formatted_hh_mm_ss) {
  StatusSnapshot s = {};
  s.gps = "FIX"; s.acc = "OK"; s.lastEvent = "";
  s.utcHms = 51203;
  char buf[STATUS_JSON_MAX];
  buildStatusJson(buf, sizeof buf, s);
  CHECK_CONTAINS(std::string(buf), "\"utc\":\"05:12:03\"");
}

// ---------------- serial commands ----------------

TEST(status_command_with_fix_and_event_counts) {
  bootWithOled();
  Gps g;
  g.kmh = 36;
  g.run(2000);
  std::string s = status();
  CHECK_CONTAINS(s, "status gps=FIX sats=8 hdop=0.9 kmh=36.0 acc=UNCAL x=+0.00 y=+0.00 z=+1.00");
  CHECK_CONTAINS(s, "brake=0 accel=0 corner_l=0 corner_r=0 nmea_ok=");
}

TEST(status_command_shows_dashes_for_speed_when_not_fix) {
  bootWithOled();
  Gps g;
  g.kmh = 36;
  g.run(2000);
  sim::runFor(8000);
  CHECK_CONTAINS(status(), "gps=NO_DATA sats=8 hdop=0.9 kmh=--");
}

TEST(unknown_command_reply) {
  bootWithOled();
  sim::serialIn += "frobnicate\n";
  sim::runFor(50);
  CHECK_CONTAINS(sim::serialOut, "unknown command: frobnicate\r\n");
}

TEST(commands_accept_crlf_trailing_spaces_and_ignore_blank_lines) {
  bootWithOled();
  sim::serialIn += "\r\n\n   \nstatus  \r\n";
  sim::runFor(50);
  CHECK_EQ(count(sim::serialOut, "status gps="), 1);
  CHECK_NOT_CONTAINS(sim::serialOut, "unknown command");  // blank / all-space lines are ignored
}

TEST(command_is_case_sensitive) {
  bootWithOled();
  sim::serialIn += "STATUS\n";
  sim::runFor(50);
  CHECK_CONTAINS(sim::serialOut, "unknown command: STATUS");
}

TEST(overlong_command_is_rejected_not_truncated_and_run) {
  bootWithOled();
  sim::serialIn += "wifi pass " + std::string(71, 'a') + "\nstatus\n";  // 81 chars
  sim::runFor(50);
  CHECK_CONTAINS(sim::serialOut, "command too long (max 80)\r\n");
  CHECK_NOT_CONTAINS(sim::serialOut, "wifi pass");
  CHECK_NOT_CONTAINS(sim::serialOut, "unknown command");
  CHECK_CONTAINS(sim::serialOut, "status gps=");  // next line works
  sim::serialIn += std::string(80, 'b') + "\n";  // exactly 80 is accepted
  sim::runFor(50);
  CHECK_CONTAINS(sim::serialOut, "unknown command: " + std::string(80, 'b') + "\r\n");
}

TEST(command_split_across_reads) {
  bootWithOled();
  sim::serialIn += "sta";
  sim::runFor(30);
  CHECK_NOT_CONTAINS(sim::serialOut, "status gps=");
  sim::serialIn += "tus\n";
  sim::runFor(30);
  CHECK_CONTAINS(sim::serialOut, "status gps=");
}

// ---------------- boot / OLED / heartbeat ----------------

TEST(heartbeat_every_second) {
  bootWithOled();
  sim::runFor(5500);
  CHECK_EQ(count(sim::serialOut, "heartbeat "), 5);
  CHECK_CONTAINS(sim::serialOut, "heartbeat 5\r\n");
}

TEST(tft_widgets_uncal_and_trip_summary) {
  bootWithOled();
  sim::runFor(600);
  std::string s = scr();
  CHECK_CONTAINS(s, "km/h\n");
  CHECK_CONTAINS(s, "\n --\n");
  CHECK_CONTAINS(s, "G LON +0.00\n");
  CHECK_CONTAINS(s, "G LAT +0.00\n");
  CHECK_CONTAINS(s, "ACC UNCAL\n");
  CHECK_CONTAINS(s, "0.0 km\n");
  CHECK_CONTAINS(s, "MAX 0km/h\n");
  CHECK_CONTAINS(s, "EVENTS B0 A0 L0 R0\n");
  CHECK_CONTAINS(s, "no events yet\n");
  CHECK_CONTAINS(s, "HDG --\n");
  CHECK_CONTAINS(s, "LAT --\n");
  CHECK_CONTAINS(s, "LON --\n");
  CHECK_CONTAINS(s, "40.0C\n");
}

TEST(tft_calibrated_shows_acc_ok) {
  putNominalCal();
  bootWithOled();
  sim::runFor(600);
  CHECK_CONTAINS(scr(), "\nG LON +0.00\n");
  CHECK_CONTAINS(scr(), "\nG LAT +0.00\n");
  CHECK_CONTAINS(scr(), "ACC OK\n");
  CHECK_NOT_CONTAINS(scr(), "UNCAL");
}

TEST(tft_shows_restored_trip) {
  Trip t;
  t.distM = 12340;
  t.events[0] = 2;
  t.events[1] = 1;
  putTrip(t);
  bootWithOled();
  sim::runFor(600);
  CHECK_CONTAINS(scr(), "12.3 km\n");
  CHECK_CONTAINS(scr(), "EVENTS B2 A1 L0 R0\n");
}
