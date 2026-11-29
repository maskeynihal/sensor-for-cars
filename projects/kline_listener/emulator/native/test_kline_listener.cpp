// Native tests for kline_listener. Compiled against the real .ino with the
// mocks in tools/native/mocks. Run: make test P=kline_listener
//
// The K-line is simulated by setting sim::pinLevel[K_LEVEL_PIN] (GPIO8, the
// level the sketch samples) and pushing bytes into sim::serial2In (what UART2 receives).
// ADC taps are set in millivolts at the ESP32 pin via sim::analogMv.
#include <functional>

#include "hwtest.h"
#include "kline_sniff.h"

using namespace ksniff;

#define CHECK_NEAR(a, b, eps) CHECK(std::fabs((double)(a) - (double)(b)) <= (eps))

static const uint8_t RX = 8 /* K_LEVEL_PIN */, KADC = 4, BADC = 5;

// Tap millivolts for a given OBD pin voltage (both dividers are x11).
static int tapMv(float volts) { return (int)(volts * 1000.0f / 11.0f + 0.5f); }

static void setLine(float battV, float kV) {
  sim::analogMv[BADC] = tapMv(battV);
  sim::analogMv[KADC] = tapMv(kV);
}

// Step the sketch 1 ms at a time with the K-line level given by levelAt(t).
static void runWithLine(unsigned long ms, const std::function<bool(unsigned long)> &levelAt) {
  unsigned long end = sim::now + ms;
  while (sim::now < end) {
    sim::pinLevel[RX] = levelAt(sim::now) ? HIGH : LOW;
    loop();
    sim::now += 1;
  }
}

static void runIdleHigh(unsigned long ms) { runWithLine(ms, [](unsigned long) { return true; }); }

// Level of a 5-baud byte starting (falling edge) at t0: start, 8 bits LSB first, stop.
static bool fiveBaudLevel(uint8_t value, unsigned long t0, unsigned long t, bool stopHigh = true) {
  if (t < t0) return true;
  unsigned long bit = (t - t0) / 200;
  if (bit == 0) return false;
  if (bit <= 8) return (value >> (bit - 1)) & 1;
  if (bit == 9) return stopHigh;
  return true;
}

static void boot() {
  setLine(12.3f, 12.0f);
  sim::pinLevel[RX] = HIGH;
  setup();
}

// ---------------------------------------------------------------- boot / wifi
TEST(boot_message_and_wifi_ap) {
  boot();
  CHECK_CONTAINS(sim::serialOut, "kline_listener boot ok");
  CHECK_CONTAINS(sim::serialOut, "wifi ap KLINE-LISTENER pass kl-");
  CHECK_CONTAINS(sim::serialOut, " ip 192.168.4.1");
  CHECK(sim::wifiApSsid == "KLINE-LISTENER");
  CHECK_EQ((int)sim::wifiApPass.size(), 11);  // "kl-" + 8 hex
}

TEST(wifi_failure_keeps_probe_running) {
  sim::wifiApOk = false;
  boot();
  CHECK_CONTAINS(sim::serialOut, "wifi ap failed");
  runIdleHigh(400);
  CHECK_CONTAINS(sim::serialOut, "state pulled_up");
  CHECK_EQ(sim::httpGet("/status.json").code, 0);  // no server
}

// ---------------------------------------------------------------- line verdict
TEST(classify_boundaries) {
  CHECK_EQ(classify(10.0f, 7.0f), LS_PULLED_UP);  // exactly 70 %
  CHECK_EQ(classify(10.0f, 6.99f), LS_MID);
  CHECK_EQ(classify(10.0f, 2.0f), LS_LOW);        // exactly 20 %
  CHECK_EQ(classify(10.0f, 2.01f), LS_MID);
  CHECK_EQ(classify(8.0f, 8.0f), LS_PULLED_UP);   // exactly the battery minimum
  CHECK_EQ(classify(7.99f, 7.99f), LS_NO_BATTERY);
  CHECK_EQ(classify(NAN, 1.0f), LS_NO_BATTERY);
}

TEST(divider_maths) {
  CHECK_NEAR(tapToVolts(1119, 11.0f), 12.309f, 0.001f);
  CHECK_NEAR(tapToVolts(0, 11.0f), 0.0f, 0.0001f);
}

TEST(pulled_up_line_logs_volts_ratio_and_help) {
  boot();
  runIdleHigh(300);
  CHECK_CONTAINS(sim::serialOut, "state pulled_up: pin 7 held near battery");
  CHECK_CONTAINS(sim::serialOut, "line batt=12.30V k=12.00V ratio=0.98 state=pulled_up");
}

TEST(low_line_is_inconclusive_never_not_connected) {
  boot();
  setLine(12.3f, 0.4f);
  runIdleHigh(300);
  CHECK_CONTAINS(sim::serialOut, "state low: pin 7 low: inconclusive");
  CHECK_NOT_CONTAINS(sim::serialOut, "not connected");
}

TEST(no_battery_when_pin16_unpowered) {
  boot();
  setLine(0.0f, 0.0f);
  runIdleHigh(300);
  CHECK_CONTAINS(sim::serialOut, "state no_battery: pin 16 below 8 V");
}

TEST(state_change_logged_once_then_periodic_line) {
  boot();
  runIdleHigh(300);
  setLine(12.3f, 6.0f);  // 49 % -> mid
  runIdleHigh(300);
  CHECK_CONTAINS(sim::serialOut, "state mid:");
  size_t before = sim::serialOut.size();
  runIdleHigh(5200);  // no further change: only the periodic line log
  std::string tail = sim::serialOut.substr(before);
  CHECK_NOT_CONTAINS(tail, "state ");
  CHECK_CONTAINS(tail, "line batt=12.30V k=5.99V ratio=0.49 state=mid");
}

// ---------------------------------------------------------------- UART frames
TEST(bytes_grouped_into_one_frame) {
  boot();
  runIdleHigh(50);
  sim::serial2In += std::string("\x55\x08\x08", 3);
  runIdleHigh(30);
  CHECK_CONTAINS(sim::serialOut, "rx baud=10400 bytes=55 08 08");
}

TEST(gap_under_15ms_stays_in_frame_over_splits) {
  boot();
  runIdleHigh(50);
  sim::serial2In += std::string("\x83\xF1", 2);
  runIdleHigh(10);
  sim::serial2In += std::string("\x10", 1);
  runIdleHigh(40);
  sim::serial2In += std::string("\xC1", 1);
  runIdleHigh(40);
  CHECK_CONTAINS(sim::serialOut, "rx baud=10400 bytes=83 F1 10\r\n");
  CHECK_CONTAINS(sim::serialOut, "rx baud=10400 bytes=C1\r\n");
}

TEST(baud_command_changes_uart_and_rejects_bad_values) {
  boot();
  sim::serialIn = "baud 9600\n";
  runIdleHigh(20);
  CHECK_CONTAINS(sim::serialOut, "baud 9600");
  sim::serial2In += std::string("\x55", 1);
  runIdleHigh(30);
  CHECK_CONTAINS(sim::serialOut, "rx baud=9600 bytes=55");
  sim::serialIn = "baud 50\n";
  runIdleHigh(20);
  CHECK_CONTAINS(sim::serialOut, "baud rejected 50");
}

// ---------------------------------------------------------------- 5-baud init
TEST(decodes_5baud_address_0x33) {
  boot();
  runIdleHigh(400);
  unsigned long t0 = sim::now;
  runWithLine(2400, [&](unsigned long t) { return fiveBaudLevel(0x33, t0, t); });
  CHECK_CONTAINS(sim::serialOut, "init5 addr=0x33");
}

TEST(decodes_5baud_address_0x13_toyota) {
  boot();
  runIdleHigh(400);
  unsigned long t0 = sim::now;
  runWithLine(2400, [&](unsigned long t) { return fiveBaudLevel(0x13, t0, t); });
  CHECK_CONTAINS(sim::serialOut, "init5 addr=0x13");
}

TEST(5baud_bad_stop_bit_is_framing_error) {
  boot();
  runIdleHigh(400);
  unsigned long t0 = sim::now;
  runWithLine(2400, [&](unsigned long t) { return fiveBaudLevel(0x33, t0, t, false); });
  CHECK_CONTAINS(sim::serialOut, "init5 framing error");
  CHECK_NOT_CONTAINS(sim::serialOut, "init5 addr=");
}

TEST(5baud_needs_idle_high_first) {
  boot();
  runIdleHigh(100);  // only 100 ms idle before the start bit
  unsigned long t0 = sim::now;
  runWithLine(2400, [&](unsigned long t) { return fiveBaudLevel(0x33, t0, t); });
  CHECK_NOT_CONTAINS(sim::serialOut, "init5 addr=0x33");
}

TEST(uart_junk_during_5baud_is_dropped) {
  boot();
  runIdleHigh(400);
  unsigned long t0 = sim::now;
  runWithLine(700, [&](unsigned long t) { return fiveBaudLevel(0x33, t0, t); });
  sim::serial2In += std::string("\x00\x00", 2);  // what a 10400-baud UART makes of 200 ms bits
  runWithLine(1700, [&](unsigned long t) { return fiveBaudLevel(0x33, t0, t); });
  CHECK_CONTAINS(sim::serialOut, "init5 addr=0x33");
  CHECK_NOT_CONTAINS(sim::serialOut, "rx baud=");
}

TEST(decoder_ignores_short_uart_like_pulses) {
  FiveBaudDecoder d;
  unsigned long t = 0;
  for (; t < 400; t++) CHECK_EQ(d.feed(true, t), -1);
  CHECK_EQ(d.feed(false, t), -1);  // 1 ms low = a UART start bit, not 200 ms
  for (t++; t < 3000; t++) CHECK_EQ(d.feed(true, t), -1);
  CHECK(!d.busy());
}

// ---------------------------------------------------------------- fast init
static bool pulseLevel(unsigned long t0, unsigned long width, unsigned long t) {
  return !(t >= t0 && t < t0 + width);
}

TEST(fast_init_25ms_pulse_detected) {
  boot();
  runIdleHigh(400);
  unsigned long t0 = sim::now;
  runWithLine(100, [&](unsigned long t) { return pulseLevel(t0, 25, t); });
  CHECK_CONTAINS(sim::serialOut, "fastinit wakeup low=25ms");
}

TEST(fast_init_rejects_50ms_pulse_and_no_idle) {
  boot();
  runIdleHigh(400);
  unsigned long t0 = sim::now;
  runWithLine(150, [&](unsigned long t) { return pulseLevel(t0, 50, t); });
  CHECK_NOT_CONTAINS(sim::serialOut, "fastinit wakeup");
  // 25 ms pulse only 60 ms after the last one: no idle before it
  unsigned long t1 = sim::now + 10;
  runWithLine(100, [&](unsigned long t) { return pulseLevel(t1, 25, t); });
  CHECK_NOT_CONTAINS(sim::serialOut, "fastinit wakeup");
}

// ---------------------------------------------------------------- web
TEST(web_page_and_status_json) {
  boot();
  runIdleHigh(400);
  unsigned long t0 = sim::now;
  runWithLine(2400, [&](unsigned long t) { return fiveBaudLevel(0x33, t0, t); });
  sim::HttpResponse page = sim::httpGet("/");
  CHECK_EQ(page.code, 200);
  CHECK_CONTAINS(page.body, "K-line listener");
  sim::HttpResponse s = sim::httpGet("/status.json");
  CHECK_EQ(s.code, 200);
  CHECK(s.contentType == "application/json");
  CHECK_CONTAINS(s.body, "\"state\":\"pulled_up\"");
  CHECK_CONTAINS(s.body, "\"baud\":10400");
  CHECK_CONTAINS(s.body, "\"inits\":1");
  CHECK_CONTAINS(s.body, "init5 addr=0x33");
  CHECK(s.body.front() == '{');
  CHECK(s.body.substr(s.body.size() - 2) == "]}");
}

TEST(web_commands) {
  boot();
  runIdleHigh(400);
  CHECK(sim::httpGet("/cmd?c=status").body == "ok");
  CHECK(sim::httpGet("/cmd?c=bogus").body == "unknown");
  CHECK(sim::httpGet("/cmd?c=clear").body == "ok");
  CHECK_CONTAINS(sim::httpGet("/status.json").body, "\"log\":[]");
}

TEST(never_transmits_on_kline) {
  boot();
  runIdleHigh(2000);
  sim::serialIn = "status\nbaud 4800\n";
  runIdleHigh(100);
  CHECK(sim::serial2Out.empty());
}

TEST(watchdog_enabled) {
  boot();
  CHECK(sim::loopWdtEnabled);
}
