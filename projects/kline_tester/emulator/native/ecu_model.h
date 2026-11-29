// =====================================================================
//  ecu_model.h -- a simulated K-line ECU for kline_tester's native tests
// ---------------------------------------------------------------------
//  The wire: the sketch drives the K-line by toggling UART2's TX inversion
//  (mock_uart_inverse[2]): TXD_INV set = line high, cleared = line low.
//  Bytes the sketch writes land in sim::serial2Out; bytes the ECU (and
//  the single-wire echo) put on the line go to sim::serial2In. The level
//  the sketch samples on K_LEVEL_PIN (GPIO8) is written to sim::pinLevel.
//
//  Call tick() before and after every loop(). Bytes are instantaneous;
//  timing is modelled per millisecond with a delivery queue.
//
//  What it models: 5-baud address decoding (sampled mid-bit like a real
//  ECU), W1/W2/W3/W4 delays, the sync byte at the right / wrong speed,
//  inverted KB2 -> inverted address, fast-init 25 ms wake-up + StartComm,
//  echo, request/response in ISO 9141-2 or KWP2000 framing, response
//  pending (7F xx 78), and faults (bad checksum, dead NPN, dead RX tap, corrupted echo,
//  reset after sync, no inverted address, line held low, going mute).
// =====================================================================
#pragma once
#include <deque>
#include <map>
#include <string>
#include <utility>
#include <vector>

#include <driver/uart.h>
#include "kline_proto.h"

extern unsigned long klineBaud;  // the sketch's current UART speed

struct EcuModel {
  // ---- config ----
  bool fiveBaud = true;           // answers a 5-baud init at addr5
  uint8_t addr5 = 0x33;
  unsigned long baud = 10400;     // speed the ECU talks at after a 5-baud init
  uint8_t kb1 = 0x08, kb2 = 0x08; // ISO 9141-2 keywords
  bool fastInit = false;          // answers fast init StartComm to fastAddr (or 0x33)
  uint8_t fastAddr = 0x10;
  uint8_t fkb1 = 0xEF, fkb2 = 0x8F;
  uint8_t ecuAddr = 0x10;         // source address in its responses
  unsigned long w1 = 60, w2 = 10, w3 = 5, w4 = 30, p2 = 25;
  bool txWorks = true;            // false: dead NPN, the tester can't pull the line low
  bool rxWorks = true;            // false: dead RX tap, the tester hears nothing (no echo, no replies)
  bool corruptEcho = false;       // echo comes back with a flipped bit (collision)
  bool badChecksum = false;       // responses carry a wrong checksum
  bool silentAfterSync = false;   // sends 0x55 then nothing (reset mid-init)
  bool sendInvAddr = true;        // ISO 9141: send ~address after ~KB2
  bool holdLow = false;           // something holds the line low
  bool mute = false;              // stops answering requests (session dies)
  bool responsePending = false;   // first answer 7F <sid> 78, the real one 300 ms later
  std::map<std::vector<uint8_t>, std::vector<uint8_t>> replies;  // request data -> response data

  // ---- observations for the tests ----
  std::vector<std::pair<unsigned long, bool>> edges;  // tester line changes (t, high)
  std::vector<int> addrsDecoded;                       // every 5-baud address seen
  int fastWakeups = 0;
  unsigned long kb2SentAt = 0, invKb2At = 0;
  std::vector<std::vector<uint8_t>> requests;          // request data received in session
  bool session = false;
  kline::Proto proto = kline::P_NONE;

  // ---- internals ----
  size_t outSeen = 0;
  std::deque<std::pair<unsigned long, std::string>> queue;
  bool haveLast = false, lastHigh = true;
  unsigned long highSince = 0, fellAt = 0, idleBeforeFall = 0;
  bool decoding = false;
  unsigned long t0 = 0;
  int bit = 0;
  uint8_t val = 0;
  bool expectInvKb2 = false;
  bool armedFast = false;
  unsigned long armedUntil = 0;
  bool pendingSent = false;

  static bool testerDrivesLow() {
    return mock_uart_inverse_calls > 0 && !(mock_uart_inverse[2] & UART_SIGNAL_TXD_INV);
  }
  bool testerLow() const { return txWorks && testerDrivesLow(); }

  void say(unsigned long at, const std::vector<uint8_t> &b) { queue.push_back({at, std::string(b.begin(), b.end())}); }

  std::vector<uint8_t> frameResponse(const std::vector<uint8_t> &data) {
    std::vector<uint8_t> f;
    if (proto == kline::P_ISO9141) f = {0x48, 0x6B, ecuAddr};
    else f = {(uint8_t)(0x80 | data.size()), kline::TESTER_ADDR, ecuAddr};
    f.insert(f.end(), data.begin(), data.end());
    uint8_t cs = kline::checksum(f.data(), (int)f.size());
    f.push_back(badChecksum ? (uint8_t)(cs ^ 0xFF) : cs);
    return f;
  }

  void onAddress(int addr, unsigned long now) {
    addrsDecoded.push_back(addr);
    if (!fiveBaud || addr != addr5) return;  // wrong address: stay silent
    unsigned long stopEnd = t0 + 10 * kline::BIT5_MS;
    unsigned long at = (now > stopEnd ? now : stopEnd) + w1;
    if (klineBaud != baud) { say(at, {0xFE}); return; }  // 0x55 at another speed reads as junk
    say(at, {0x55});
    if (silentAfterSync) return;
    say(at + w2, {kb1});
    say(at + w2 + w3, {kb2});
    kb2SentAt = at + w2 + w3;
    expectInvKb2 = true;
  }

  void onTesterBytes(const std::string &s, unsigned long now) {
    if (rxWorks && txWorks) {
      std::string e = s;
      if (corruptEcho) e.back() = (char)(e.back() ^ 0x01);
      sim::serial2In += e;
    }
    std::vector<uint8_t> b(s.begin(), s.end());
    if (expectInvKb2 && b.size() == 1 && b[0] == (uint8_t)~kb2) {
      expectInvKb2 = false;
      invKb2At = now;
      if (!sendInvAddr) return;
      say(now + w4, {(uint8_t)~addr5});
      session = true;
      proto = kline::protoFromKeywords(kb1, kb2);
      return;
    }
    if (armedFast && now <= armedUntil) {
      armedFast = false;
      kline::Frame f = kline::parse(b.data(), (int)b.size());
      if (fastInit && f.ok && f.dataLen == 1 && f.data[0] == 0x81 && (f.target == fastAddr || f.target == 0x33)) {
        proto = kline::P_KWP2000;
        session = true;
        say(now + p2, frameResponse({0xC1, fkb1, fkb2}));
      }
      return;
    }
    if (!session || mute) return;
    std::vector<uint8_t> data;
    if (proto == kline::P_ISO9141) {
      if (b.size() < 5 || b[0] != 0x68 || b[1] != 0x6A || kline::checksum(b.data(), (int)b.size() - 1) != b.back())
        return;
      data.assign(b.begin() + 3, b.end() - 1);
    } else {
      kline::Frame f = kline::parse(b.data(), (int)b.size());
      if (!f.ok) return;
      data.assign(f.data, f.data + f.dataLen);
    }
    requests.push_back(data);
    std::vector<uint8_t> resp;
    auto it = replies.find(data);
    if (it != replies.end()) resp = it->second;
    else if (data[0] == 0x3E) resp = {0x7E};
    else resp = {0x7F, data[0], 0x11};  // serviceNotSupported
    if (responsePending && !pendingSent) {
      pendingSent = true;
      say(now + p2, frameResponse({0x7F, data[0], 0x78}));
      say(now + p2 + 300, frameResponse(resp));
    } else {
      say(now + p2, frameResponse(resp));
    }
  }

  void tick() {
    unsigned long now = sim::now;
    bool high = !testerLow();
    sim::pinLevel[8] = (high && !holdLow) ? HIGH : LOW;

    if (!haveLast) { haveLast = true; lastHigh = high; highSince = now; }
    if (high != lastHigh) {
      edges.push_back({now, high});
      if (!high) {  // falling
        fellAt = now;
        idleBeforeFall = now - highSince;
        if (!decoding && idleBeforeFall >= 250) { decoding = true; t0 = now; bit = 0; val = 0; }
      } else {  // rising
        unsigned long w = now - fellAt;
        if (w >= 24 && w <= 26 && idleBeforeFall >= 300) { fastWakeups++; armedFast = true; armedUntil = now + 200; }
        highSince = now;
      }
      lastHigh = high;
    }
    if (decoding && now >= t0 + kline::BIT5_MS / 2 + (unsigned long)bit * kline::BIT5_MS) {
      if (bit == 0) { if (high) decoding = false; else bit++; }
      else if (bit <= 8) { if (high) val |= (uint8_t)(1u << (bit - 1)); bit++; }
      else { decoding = false; if (high) onAddress(val, now); }
    }

    if (sim::serial2Out.size() > outSeen) {
      std::string s = sim::serial2Out.substr(outSeen);
      outSeen = sim::serial2Out.size();
      onTesterBytes(s, now);
    }
    while (!queue.empty() && queue.front().first <= now) {
      if (rxWorks) sim::serial2In += queue.front().second;
      queue.pop_front();
    }
  }
};
