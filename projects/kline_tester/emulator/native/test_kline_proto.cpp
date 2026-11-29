// Pure protocol tests (kline_proto.h): frames, checksums, parsing, 5-baud
// bits, keywords, the read-only allowlist, hex parsing. Known-good frames
// (C1 33 F1 81 66, 68 6A F1 01 00 C4, 81 10 F1 81 03) are the standard ones.
#include <vector>

#include "hwtest.h"
#include "kline_proto.h"

using namespace kline;

static std::string hex(const uint8_t *b, int n) {
  char out[300];
  toHex(b, n, out, sizeof out);
  return out;
}

TEST(proto_checksum) {
  const uint8_t b[] = {0x68, 0x6A, 0xF1, 0x01, 0x00};
  CHECK_EQ(checksum(b, 5), 0xC4);
  CHECK_EQ(checksum(b, 0), 0);
}

TEST(proto_kwp_frame) {
  uint8_t f[16];
  const uint8_t d[] = {0x21, 0x01};
  int n = buildKwp(f, sizeof f, 0x10, d, 2);
  CHECK(hex(f, n) == "82 10 F1 21 01 A5");
  n = buildKwp(f, sizeof f, 0x33, d, 2, true);
  CHECK_EQ(f[0], 0xC2);
  uint8_t big[64] = {0};
  CHECK_EQ(buildKwp(f, sizeof f, 0x10, big, 64), 0);  // too long
}

TEST(proto_startcomm_frames) {
  uint8_t f[8];
  CHECK(hex(f, buildStartComm(f, sizeof f, 0x33)) == "C1 33 F1 81 66");
  CHECK(hex(f, buildStartComm(f, sizeof f, 0x10)) == "81 10 F1 81 03");
}

TEST(proto_iso9141_frame) {
  uint8_t f[12];
  const uint8_t d[] = {0x01, 0x00};
  CHECK(hex(f, buildIso9141(f, sizeof f, d, 2)) == "68 6A F1 01 00 C4");
}

TEST(proto_parse_kwp_and_iso) {
  std::vector<uint8_t> r = {0x83, 0xF1, 0x10, 0xC1, 0xEF, 0x8F};
  r.push_back(checksum(r.data(), (int)r.size()));
  Frame f = parse(r.data(), (int)r.size());
  CHECK(f.ok && f.complete);
  CHECK_EQ(f.dataLen, 3);
  CHECK_EQ(f.data[0], 0xC1);
  CHECK_EQ(f.source, 0x10);

  std::vector<uint8_t> sep = {0x80, 0xF1, 0x10, 0x03, 0x61, 0x01, 0x05};  // separate length byte
  sep.push_back(checksum(sep.data(), (int)sep.size()));
  f = parse(sep.data(), (int)sep.size());
  CHECK(f.ok);
  CHECK_EQ(f.dataLen, 3);
  CHECK_EQ(f.data[0], 0x61);

  std::vector<uint8_t> iso = {0x48, 0x6B, 0x10, 0x41, 0x00, 0xBE, 0x3E, 0xB8, 0x13};
  iso.push_back(checksum(iso.data(), (int)iso.size()));
  f = parse(iso.data(), (int)iso.size());
  CHECK(f.ok);
  CHECK_EQ(f.dataLen, 6);
  CHECK_EQ(f.data[0], 0x41);
}

TEST(proto_parse_rejects_bad_and_short) {
  std::vector<uint8_t> r = {0x83, 0xF1, 0x10, 0xC1, 0xEF, 0x8F, 0x00};  // wrong checksum
  Frame f = parse(r.data(), (int)r.size());
  CHECK(f.complete);
  CHECK(!f.ok);
  f = parse(r.data(), 5);  // header says 3 data bytes + checksum: incomplete
  CHECK(!f.complete);
  const uint8_t junk[] = {0x12, 0x34, 0x56, 0x78};
  CHECK(!parse(junk, 4).ok);
}

TEST(proto_5baud_bits_for_0x33_and_0x13) {
  // 0x33 = 0011 0011 -> LSB first 1 1 0 0 1 1 0 0
  const bool want33[10] = {false, true, true, false, false, true, true, false, false, true};
  for (int i = 0; i < 10; i++) CHECK_EQ(fiveBaudBit(0x33, i), want33[i]);
  // 0x13 = 0001 0011 -> 1 1 0 0 1 0 0 0
  const bool want13[10] = {false, true, true, false, false, true, false, false, false, true};
  for (int i = 0; i < 10; i++) CHECK_EQ(fiveBaudBit(0x13, i), want13[i]);
}

TEST(proto_keywords) {
  CHECK_EQ(protoFromKeywords(0x08, 0x08), P_ISO9141);
  CHECK_EQ(protoFromKeywords(0x94, 0x94), P_ISO9141);
  CHECK_EQ(protoFromKeywords(0xEF, 0x8F), P_KWP2000);
  CHECK_EQ(protoFromKeywords(0x6B, 0x8F), P_KWP2000);
  CHECK_EQ(protoFromKeywords(0x12, 0x34), P_NONE);
}

TEST(proto_allowlist_reads_only) {
  const uint8_t ok[] = {0x01, 0x02, 0x03, 0x05, 0x06, 0x07, 0x09, 0x0A, 0x13, 0x17, 0x18, 0x1A, 0x21, 0x22, 0x3E, 0x81, 0x82};
  for (uint8_t s : ok) CHECK(isReadOnlyService(s));
  const uint8_t bad[] = {0x04, 0x08, 0x10, 0x11, 0x14, 0x27, 0x2E, 0x2F, 0x30, 0x31, 0x34, 0x35, 0x36, 0x37, 0x3B, 0x3D, 0x85};
  for (uint8_t s : bad) CHECK(!isReadOnlyService(s));
}

TEST(proto_parse_hex) {
  uint8_t b[8];
  CHECK_EQ(parseHex("21 01", b, 8), 2);
  CHECK_EQ(b[0], 0x21);
  CHECK_EQ(parseHex("2101", b, 8), 2);
  CHECK_EQ(parseHex("1A,80", b, 8), 2);
  CHECK_EQ(b[1], 0x80);
  CHECK_EQ(parseHex("2", b, 8), -1);      // odd nibble
  CHECK_EQ(parseHex("2 1", b, 8), -1);    // split byte
  CHECK_EQ(parseHex("zz", b, 8), -1);
  CHECK_EQ(parseHex("", b, 8), 0);
}
