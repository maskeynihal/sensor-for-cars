// Native tests for kline_tester against a simulated ECU (ecu_model.h).
// Run: make test P=kline_tester
//
// These prove the sketch speaks ISO 9141-2 / KWP2000 the way the ECU model
// does. They do NOT prove Toyota MOBD, or that the Land Cruiser answers.
#include "hwtest.h"
#include "ecu_model.h"

using namespace kline;

static EcuModel *ecu = nullptr;

static int tapMv(float v) { return (int)(v * 1000.0f / 11.0f + 0.5f); }

static void run(unsigned long ms) {
  unsigned long end = sim::now + ms;
  while (sim::now < end) {
    ecu->tick();
    loop();
    ecu->tick();
    sim::now += 1;
  }
}

static void boot(EcuModel &m) {
  ecu = &m;
  sim::analogMv[5] = tapMv(12.3f);
  sim::analogMv[4] = tapMv(12.0f);
  m.tick();
  setup();
  run(50);
}

static void command(const char *c, unsigned long ms) {
  sim::serialIn += c;
  sim::serialIn += "\n";
  run(ms);
}

static std::string after(size_t mark) { return sim::serialOut.substr(mark); }

// ---------------------------------------------------------------- boot
TEST(boot_releases_line_and_inverts_tx_only) {
  EcuModel m;
  boot(m);
  CHECK_CONTAINS(sim::serialOut, "kline_tester boot ok");
  CHECK_CONTAINS(sim::serialOut, "wifi ap KLINE-TESTER pass kt-");
  CHECK_EQ(mock_uart_inverse[2], (uint32_t)UART_SIGNAL_TXD_INV);  // TX inverted, RX not
  CHECK_EQ(sim::pinLevel[8], HIGH);                               // line idle high
  CHECK(m.edges.empty());                                         // never pulled low at boot
}

TEST(check_reports_line_with_pullup) {
  EcuModel m;
  boot(m);
  command("check", 20);
  CHECK_CONTAINS(sim::serialOut, "line batt=12.30V k=12.00V ratio=0.98 idle=high");
  CHECK_CONTAINS(sim::serialOut, "state idle");
}

// ---------------------------------------------------------------- 5-baud
TEST(init5_iso9141_success_with_spec_timing) {
  EcuModel m;
  m.replies[{0x01, 0x00}] = {0x41, 0x00, 0xBE, 0x3E, 0xB8, 0x13};
  boot(m);
  unsigned long tc = sim::now;
  command("init5 33", 3000);
  // first falling edge only after >= 300 ms of idle (W5), start bit 200 ms
  CHECK(m.edges.size() >= 2);
  CHECK(m.edges[0].first >= tc + W5_IDLE_MS);
  CHECK(!m.edges[0].second);
  CHECK_EQ(m.edges[1].first - m.edges[0].first, 200UL);  // 0x33 bit 0 is 1: start bit ends
  CHECK_EQ(m.addrsDecoded.size(), (size_t)1);
  CHECK_EQ(m.addrsDecoded[0], 0x33);
  // inverted KB2 sent W4 (25..50 ms) after KB2
  CHECK(m.invKb2At >= m.kb2SentAt + 25 && m.invKb2At <= m.kb2SentAt + 50);
  CHECK_CONTAINS(sim::serialOut, "init5 ok kb=08 08 proto=iso9141");
  CHECK_CONTAINS(sim::serialOut, "session open method=init5 addr=0x33 baud=10400 proto=iso9141 kb=08 08");
  CHECK_CONTAINS(sim::serialOut, "tx 68 6A F1 01 00 C4");
  CHECK_CONTAINS(sim::serialOut, "data 41 00 BE 3E B8 13");
}

TEST(init5_wrong_address_times_out) {
  EcuModel m;
  m.addr5 = 0x13;
  boot(m);
  command("init5 33", 3000);
  CHECK_EQ(m.addrsDecoded[0], 0x33);  // what the tester put on the wire
  CHECK_CONTAINS(sim::serialOut, "init5 sync timeout");
  CHECK_NOT_CONTAINS(sim::serialOut, "session open");
  CHECK_EQ(mock_uart_inverse[2], (uint32_t)UART_SIGNAL_TXD_INV);  // line released afterwards
}

TEST(init5_wrong_speed_reports_mismatch) {
  EcuModel m;
  m.baud = 9600;
  boot(m);
  command("init5 33", 3000);
  CHECK_CONTAINS(sim::serialOut, "init5 heard 0xFE (not 0x55): speed mismatch?");
}

TEST(init5_right_speed_after_retry) {
  EcuModel m;
  m.baud = 9600;
  boot(m);
  int inversions = mock_uart_inverse_calls;
  command("init5 33 9600", 3000);
  CHECK_CONTAINS(sim::serialOut, "session open method=init5 addr=0x33 baud=9600");
  CHECK_EQ(mock_uart_baud[2], 9600u);  // speed changed on the running UART
  CHECK(mock_uart_inverse_calls > inversions);
}

TEST(speed_change_never_glitches_the_line) {
  EcuModel m;
  m.fiveBaud = false;
  boot(m);
  command("init5 33 9600", 300);  // switches speed, then waits W5
  CHECK(m.edges.empty());          // no low pulse before the address byte
  CHECK_EQ(mock_uart_baud[2], 9600u);
}

TEST(watchdog_enabled) {
  EcuModel m;
  boot(m);
  CHECK(sim::loopWdtEnabled);
}

TEST(init5_ecu_reset_after_sync) {
  EcuModel m;
  m.silentAfterSync = true;
  boot(m);
  command("init5 33", 3000);
  CHECK_CONTAINS(sim::serialOut, "init5 keyword timeout (got 0)");
}

TEST(init5_no_inverted_address) {
  EcuModel m;
  m.sendInvAddr = false;
  boot(m);
  command("init5 33", 3000);
  CHECK_CONTAINS(sim::serialOut, "init5 ok kb=08 08");
  CHECK_CONTAINS(sim::serialOut, "init5 no inverted address");
  CHECK_NOT_CONTAINS(sim::serialOut, "session open");
}

TEST(init5_dead_transistor_detected_on_start_bit) {
  EcuModel m;
  m.txWorks = false;
  boot(m);
  command("init5 33", 3000);
  CHECK_CONTAINS(sim::serialOut, "line did not go low: NPN not pulling pin 7 down");
  CHECK(m.addrsDecoded.empty());  // the ECU never saw an address
  CHECK_EQ(mock_uart_inverse[2], (uint32_t)UART_SIGNAL_TXD_INV);
}

TEST(fast_init_dead_transistor_detected) {
  EcuModel m;
  m.txWorks = false;
  m.fastInit = true;
  boot(m);
  command("fast 10", 1500);
  CHECK_CONTAINS(sim::serialOut, "line did not go low");
  CHECK(sim::serial2Out.empty());  // gave up before StartComm
}

TEST(fast_init_dead_rx_tap_means_no_echo) {
  EcuModel m;
  m.rxWorks = false;
  m.fastInit = true;
  boot(m);
  command("fast 10", 1500);
  CHECK_CONTAINS(sim::serialOut, "no echo: bytes not heard back (check the RX tap)");
}

// ---------------------------------------------------------------- fast init
TEST(fast_init_kwp_success) {
  EcuModel m;
  m.fiveBaud = false;
  m.fastInit = true;
  m.replies[{0x21, 0x01}] = {0x61, 0x01, 0x12, 0x34};
  boot(m);
  command("fast 10", 1500);
  CHECK_EQ(m.fastWakeups, 1);
  // 25 ms low, then 25 ms high before StartComm
  CHECK(m.edges.size() >= 2);
  CHECK_EQ(m.edges[1].first - m.edges[0].first, TINIL_MS);
  CHECK_CONTAINS(sim::serial2Out, std::string("\x81\x10\xF1\x81\x03", 5));
  CHECK_CONTAINS(sim::serialOut, "fast ok kb=EF 8F proto=kwp2000");
  CHECK_CONTAINS(sim::serialOut, "session open method=fast addr=0x10 baud=10400 proto=kwp2000 kb=EF 8F");
  CHECK_CONTAINS(sim::serialOut, "tx 82 10 F1 21 01 A5");
  CHECK_CONTAINS(sim::serialOut, "data 61 01 12 34");
  CHECK_CONTAINS(sim::serialOut, "data 7F 1A 11");  // ECU id not supported: negative response, still read-only
}

TEST(fast_init_bad_checksum) {
  EcuModel m;
  m.fiveBaud = false;
  m.fastInit = true;
  m.badChecksum = true;
  boot(m);
  command("fast 10", 1500);
  CHECK_CONTAINS(sim::serialOut, "fast bad response");
}

TEST(fast_init_no_answer) {
  EcuModel m;
  m.fiveBaud = false;
  boot(m);
  command("fast 10", 1500);
  CHECK_CONTAINS(sim::serialOut, "fast no response");
}

TEST(fast_init_echo_mismatch_is_collision) {
  EcuModel m;
  m.fastInit = true;
  m.corruptEcho = true;
  boot(m);
  command("fast 10", 1500);
  CHECK_CONTAINS(sim::serialOut, "echo mismatch at byte 5: sent 03 got 02");
}

// ---------------------------------------------------------------- line faults
TEST(line_held_low_aborts_before_sending) {
  EcuModel m;
  m.holdLow = true;
  boot(m);
  command("init5 33", 2000);
  CHECK_CONTAINS(sim::serialOut, "line stuck low");
  CHECK(m.edges.empty());  // the tester never started the address byte
}

// ---------------------------------------------------------------- safety
TEST(refuses_write_and_clear_services_without_session) {
  EcuModel m;
  boot(m);
  command("send 04", 20);
  command("send 14 FF 00", 20);
  command("send 31 01", 20);
  command("send 2E 01 02", 20);
  CHECK_CONTAINS(sim::serialOut, "refused 04: not a read-only service");
  CHECK_CONTAINS(sim::serialOut, "refused 14: not a read-only service");
  CHECK_CONTAINS(sim::serialOut, "refused 31: not a read-only service");
  CHECK_CONTAINS(sim::serialOut, "refused 2E: not a read-only service");
  CHECK(sim::serial2Out.empty());
}

TEST(refuses_clear_codes_inside_open_session) {
  EcuModel m;
  m.fiveBaud = false;
  m.fastInit = true;
  boot(m);
  command("fast 10", 1500);
  size_t before = sim::serial2Out.size();
  command("send 14 FF 00", 300);
  command("send 04", 300);
  CHECK_CONTAINS(sim::serialOut, "refused 14");
  CHECK_CONTAINS(sim::serialOut, "refused 04");
  CHECK(sim::serial2Out.size() == before);  // nothing reached the wire
  for (auto &r : m.requests) CHECK(r[0] != 0x14 && r[0] != 0x04);
}

TEST(send_needs_session) {
  EcuModel m;
  boot(m);
  command("send 21 01", 20);
  CHECK_CONTAINS(sim::serialOut, "no session");
}

// ---------------------------------------------------------------- session
TEST(session_request_with_response_pending) {
  EcuModel m;
  m.fiveBaud = false;
  m.fastInit = true;
  boot(m);
  command("fast 10", 1500);
  m.responsePending = true;
  m.replies[{0x21, 0x05}] = {0x61, 0x05, 0x40};
  command("send 21 05", 800);
  CHECK_CONTAINS(sim::serialOut, "tx 82 10 F1 21 05 A9");
  CHECK_CONTAINS(sim::serialOut, "data 61 05 40");
}

TEST(keepalive_after_two_seconds_idle) {
  EcuModel m;
  m.fiveBaud = false;
  m.fastInit = true;
  boot(m);
  command("fast 10", 1500);
  size_t mark = sim::serialOut.size();
  run(2600);
  CHECK_CONTAINS(sim::serial2Out, std::string("\x81\x10\xF1\x3E\xC0", 5));
  CHECK_NOT_CONTAINS(after(mark), "tx 81 10 F1 3E");  // keep-alives are not logged
  CHECK_NOT_CONTAINS(after(mark), "session lost");
}

TEST(session_lost_after_three_failures) {
  EcuModel m;
  m.fiveBaud = false;
  m.fastInit = true;
  boot(m);
  command("fast 10", 1500);
  m.mute = true;
  run(8000);
  CHECK_CONTAINS(sim::serialOut, "no response");
  CHECK_CONTAINS(sim::serialOut, "session lost");
}

// ---------------------------------------------------------------- sweeps
TEST(quick_sweep_finds_toyota_address_at_9600) {
  EcuModel m;
  m.addr5 = 0x13;
  m.baud = 9600;
  boot(m);
  command("sweep quick", 40000);
  CHECK_CONTAINS(sim::serialOut, "sweep quick: 12 attempts");
  CHECK_CONTAINS(sim::serialOut, "attempt 1/12 fast addr=0x33");
  CHECK_CONTAINS(sim::serialOut, "init5 heard 0xFE (not 0x55): speed mismatch?");  // 0x13 at 10400
  CHECK_CONTAINS(sim::serialOut, "session open method=init5 addr=0x13 baud=9600");
  CHECK_NOT_CONTAINS(sim::serialOut, "sweep done");
}

TEST(quick_sweep_with_no_ecu_finishes) {
  EcuModel m;
  m.fiveBaud = false;
  boot(m);
  command("sweep quick", 45000);
  CHECK_CONTAINS(sim::serialOut, "attempt 12/12");
  CHECK_CONTAINS(sim::serialOut, "sweep done: no response");
  CHECK_EQ(mock_uart_inverse[2], (uint32_t)UART_SIGNAL_TXD_INV);
}

TEST(stop_aborts_sweep_and_releases_line) {
  EcuModel m;
  m.fiveBaud = false;
  boot(m);
  command("sweep full", 1000);
  command("init5 13", 10);
  CHECK_CONTAINS(sim::serialOut, "busy: stop first");
  run(5000);  // somewhere inside a 5-baud address byte
  command("stop", 10);
  CHECK_CONTAINS(sim::serialOut, "stopped");
  CHECK_EQ(mock_uart_inverse[2], (uint32_t)UART_SIGNAL_TXD_INV);
  size_t edges = m.edges.size();
  run(3000);
  CHECK_EQ(m.edges.size(), edges);  // nothing more sent
}

// ---------------------------------------------------------------- commands / web
TEST(bad_arguments) {
  EcuModel m;
  boot(m);
  command("init5 zz", 10);
  command("init5 33 50", 10);
  command("sweep bogus", 10);
  command("send 2", 10);
  CHECK_CONTAINS(sim::serialOut, "bad address");
  CHECK_CONTAINS(sim::serialOut, "bad baud");
  CHECK_CONTAINS(sim::serialOut, "sweep kinds: quick, full, scan");
  CHECK_CONTAINS(sim::serialOut, "bad hex");
}

TEST(web_status_and_commands) {
  EcuModel m;
  m.fiveBaud = false;
  m.fastInit = true;
  boot(m);
  CHECK_CONTAINS(sim::httpGet("/").body, "K-line tester");
  CHECK(sim::httpGet("/cmd?c=check").body == "ok");
  command("fast 10", 1500);
  sim::HttpResponse s = sim::httpGet("/status.json");
  CHECK_EQ(s.code, 200);
  CHECK_CONTAINS(s.body, "\"session\":true");
  CHECK_CONTAINS(s.body, "\"method\":\"fast\"");
  CHECK_CONTAINS(s.body, "\"proto\":\"kwp2000\"");
  CHECK_CONTAINS(s.body, "\"kb\":\"EF 8F\"");
  CHECK_CONTAINS(s.body, "session open");
  CHECK(s.body.substr(s.body.size() - 2) == "]}");
  CHECK(sim::httpGet("/cmd?c=stop").body == "ok");
  CHECK_CONTAINS(sim::httpGet("/status.json").body, "\"session\":false");
}
