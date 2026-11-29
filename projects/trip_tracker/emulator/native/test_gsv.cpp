// NMEA GSV (satellites in view) and GSA (fix mode, used PRNs) decoding in nmea.h.
#include "tt_common.h"

using namespace tt;

namespace {
// The three GPGSV parts of one 11-satellite group (u-blox 6 style, empty SNR = not heard).
const char *G1 = "GPGSV,3,1,11,01,40,083,46,02,17,308,,12,07,344,29,14,22,228,30";
const char *G2 = "GPGSV,3,2,11,15,10,120,,17,55,045,12,19,33,250,,22,05,010,";
const char *G3 = "GPGSV,3,3,11,24,62,180,41,25,12,090,,32,02,300,";

const NmeaSat *find(const NmeaData &d, int prn) {
  for (int i = 0; i < d.satN; i++)
    if (d.sat[i].prn == prn) return &d.sat[i];
  return nullptr;
}
}  // namespace

TEST(gsv_full_group_becomes_table_only_on_last_part) {
  NmeaParser p;
  CHECK_EQ(feed(p, line(G1)), NMEA_GSV);
  CHECK_EQ(p.data.satN, 0);  // nothing visible yet
  CHECK_EQ(feed(p, line(G2)), NMEA_GSV);
  CHECK_EQ(p.data.satN, 0);
  CHECK_EQ(p.data.satGen, 0UL);
  CHECK_EQ(feed(p, line(G3)), NMEA_GSV);
  CHECK_EQ(p.data.satN, 11);
  CHECK_EQ(p.data.satView[0], 11);
  CHECK(p.data.satValid[0]);
  CHECK_EQ(p.data.satGen, 1UL);
  CHECK_EQ(p.gsvCount, 3UL);
  CHECK_EQ(p.malformed, 0UL);
  const NmeaSat *s = find(p.data, 1);
  CHECK(s != nullptr);
  CHECK_EQ(s->snr, 46);
  CHECK_EQ(s->elev, 40);
  CHECK_EQ(s->azim, 83);
  CHECK_EQ(find(p.data, 2)->snr, 0);   // empty SNR = in view, not heard
  CHECK_EQ(find(p.data, 32)->snr, 0);  // last field empty (line ends with ",")
  CHECK_EQ(find(p.data, 24)->snr, 41);
}

TEST(gsv_split_bytes_across_feeds) {
  NmeaParser p;
  std::string all = line(G1) + line(G2) + line(G3);
  for (size_t i = 0; i < all.size(); i += 7) feed(p, all.substr(i, 7));
  CHECK_EQ(p.data.satN, 11);
  CHECK_EQ(p.gsvDropped, 0UL);
}

TEST(gsv_missing_middle_part_drops_group_keeps_old_table) {
  NmeaParser p;
  feed(p, line(G1) + line(G2) + line(G3));
  CHECK_EQ(p.data.satN, 11);
  // next epoch: PRN 1 now 20 dB, but part 2 lost
  feed(p, line("GPGSV,3,1,11,01,40,083,20,02,17,308,,12,07,344,29,14,22,228,30"));
  CHECK_EQ(feed(p, line(G3)), NMEA_GSV);
  CHECK_EQ(p.gsvDropped, 1UL);
  CHECK_EQ(p.data.satGen, 1UL);           // no new commit
  CHECK_EQ(find(p.data, 1)->snr, 46);     // old complete table kept
  // a fresh complete group is accepted again
  feed(p, line(G1) + line(G2) + line(G3));
  CHECK_EQ(p.data.satGen, 2UL);
}

TEST(gsv_missing_last_part_then_new_group_counts_drop) {
  NmeaParser p;
  feed(p, line(G1) + line(G2));  // part 3 lost
  feed(p, line(G1));             // next epoch starts
  CHECK_EQ(p.gsvDropped, 1UL);
  CHECK_EQ(p.data.satN, 0);
  feed(p, line(G2) + line(G3));
  CHECK_EQ(p.data.satN, 11);
}

TEST(gsv_part_without_first_is_ignored) {
  NmeaParser p;
  CHECK_EQ(feed(p, line(G2)), NMEA_GSV);
  CHECK_EQ(feed(p, line(G3)), NMEA_GSV);
  CHECK_EQ(p.data.satN, 0);
  CHECK_EQ(p.data.satGen, 0UL);
}

TEST(gsv_zero_in_view_single_part) {
  NmeaParser p;
  feed(p, line(G1) + line(G2) + line(G3));
  CHECK_EQ(feed(p, "$GPGSV,1,1,00*79\r\n"), NMEA_GSV);  // u-blox cold start, nothing in view
  CHECK_EQ(p.data.satN, 0);
  CHECK(p.data.satValid[0]);
  CHECK_EQ(p.data.satView[0], 0);
  CHECK_EQ(p.data.satGen, 2UL);
  CHECK_EQ(p.malformed, 0UL);
}

TEST(gsv_malformed_counted_and_drops_pending) {
  NmeaParser p;
  feed(p, line(G1));
  // 3 data fields in the last group (not a multiple of 4, not +1 signal id)
  CHECK_EQ(feed(p, line("GPGSV,3,2,11,15,10,120")), NMEA_OTHER);
  CHECK_EQ(p.malformed, 1UL);
  CHECK_EQ(p.gsvDropped, 1UL);
  feed(p, line(G3));
  CHECK_EQ(p.data.satN, 0);
  // msg no > total, bad numbers, letters in a PRN
  CHECK_EQ(feed(p, line("GPGSV,2,3,05,01,40,083,46")), NMEA_OTHER);
  CHECK_EQ(feed(p, line("GPGSV,1,1,05,01,40,083,146")), NMEA_OTHER);
  CHECK_EQ(feed(p, line("GPGSV,1,1,05,X1,40,083,46")), NMEA_OTHER);
  CHECK_EQ(feed(p, line("GPGSV,0,1,05,01,40,083,46")), NMEA_OTHER);
  CHECK_EQ(feed(p, line("GPGSV,1,1")), NMEA_OTHER);
  CHECK_EQ(p.malformed, 6UL);
  CHECK_EQ(p.data.satN, 0);
  CHECK_EQ(p.gsvCount, 2UL);
}

TEST(gsv_nmea41_signal_id_and_gn_talker_accepted) {
  NmeaParser p;
  CHECK_EQ(feed(p, line("GNGSV,1,1,02,05,40,083,33,07,17,308,,1")), NMEA_GSV);
  CHECK_EQ(p.data.satN, 2);
  CHECK_EQ(find(p.data, 5)->snr, 33);
  CHECK_EQ(p.malformed, 0UL);
}

TEST(gsv_empty_prn_slot_skipped_and_empty_elev_azim_unknown) {
  NmeaParser p;
  feed(p, line("GPGSV,1,1,02,,,,,07,,,25"));
  CHECK_EQ(p.data.satN, 1);
  CHECK_EQ(p.data.sat[0].prn, 7);
  CHECK_EQ(p.data.sat[0].elev, -1);
  CHECK_EQ(p.data.sat[0].azim, -1);
  CHECK_EQ(p.data.sat[0].snr, 25);
}

TEST(gsv_glonass_kept_separately_from_gps) {
  NmeaParser p;
  feed(p, line(G1) + line(G2) + line(G3));
  feed(p, line("GLGSV,1,1,03,65,40,083,35,66,17,308,,72,07,344,22"));
  CHECK_EQ(p.data.satN, 14);
  CHECK_EQ(p.data.satView[1], 3);
  CHECK_EQ(find(p.data, 65)->sys, 1);
  // a new GPS group replaces only the GPS entries
  feed(p, line("GPGSV,1,1,01,01,40,083,44"));
  CHECK_EQ(p.data.satN, 4);
  CHECK_EQ(find(p.data, 1)->snr, 44);
  CHECK(find(p.data, 66) != nullptr);
  CHECK(find(p.data, 2) == nullptr);
}

TEST(gsv_group_interrupted_by_other_system_is_dropped) {
  NmeaParser p;
  feed(p, line(G1));
  feed(p, line("GLGSV,1,1,01,65,40,083,35"));  // GL group in the middle: GP pending dropped
  feed(p, line(G2) + line(G3));
  CHECK_EQ(p.gsvDropped, 1UL);
  CHECK_EQ(p.data.satN, 1);
  CHECK_EQ(p.data.sat[0].prn, 65);
}

TEST(gsv_table_capped_at_24) {
  NmeaParser p;
  // 7 parts x 4 = 28 sats in view
  for (int part = 1; part <= 7; part++) {
    char b[120];
    int b0 = (part - 1) * 4 + 1;
    std::snprintf(b, sizeof b, "GPGSV,7,%d,28,%02d,10,010,20,%02d,10,010,21,%02d,10,010,22,%02d,10,010,23", part, b0,
                  b0 + 1, b0 + 2, b0 + 3);
    feed(p, line(b));
  }
  CHECK_EQ(p.data.satN, NMEA_SAT_MAX);
  CHECK_EQ(p.data.satView[0], 28);
}

TEST(gsv_stale_table_expires_after_5s_without_complete_group) {
  NmeaParser p;
  feed(p, line(G1) + line(G2) + line(G3));
  nmeaSatTick(p, 1000);
  CHECK(!nmeaSatTick(p, 6000));  // exactly 5 s: still kept
  CHECK_EQ(p.data.satN, 11);
  feed(p, line(G1) + line(G2));   // incomplete groups do not refresh it
  CHECK(nmeaSatTick(p, 6001));
  CHECK_EQ(p.data.satN, 0);
  CHECK_EQ(p.data.satView[0], 0);
  CHECK(!p.data.satValid[0]);
  CHECK(!nmeaSatTick(p, 9000));  // nothing more to clear
  // a new complete group is fresh again
  feed(p, line(G3));  // completes the pending G1+G2 group
  nmeaSatTick(p, 9000);
  CHECK_EQ(p.data.satN, 11);
  CHECK(!nmeaSatTick(p, 14000));
  CHECK(nmeaSatTick(p, 14001));
}

TEST(gsv_stale_expiry_is_per_system) {
  NmeaParser p;
  feed(p, line("GLGSV,1,1,01,65,40,083,35"));
  nmeaSatTick(p, 0);
  for (unsigned long t = 1000; t <= 8000; t += 1000) {
    feed(p, line("GPGSV,1,1,01,01,40,083,44"));
    nmeaSatTick(p, t);
  }
  CHECK_EQ(p.data.satN, 1);
  CHECK_EQ(p.data.sat[0].prn, 1);
}

TEST(gsa_decodes_mode_and_used_prns) {
  NmeaParser p;
  CHECK_EQ(feed(p, line("GPGSA,A,3,01,14,24,12,,,,,,,,,2.5,1.3,2.1")), NMEA_GSA);
  CHECK_EQ(p.data.gsaMode, 3);
  CHECK_EQ(p.data.gsaUsedN, 4);
  CHECK(nmeaGsaUses(p.data, 24));
  CHECK(!nmeaGsaUses(p.data, 2));
  CHECK_EQ(p.gsaCount, 1UL);
  CHECK_EQ(feed(p, line("GPGSA,A,2,01,14,24,,,,,,,,,,3.5,2.3,2.6")), NMEA_GSA);
  CHECK_EQ(p.data.gsaMode, 2);
  CHECK_EQ(p.data.gsaUsedN, 3);
  CHECK_EQ(feed(p, line("GPGSA,A,1,,,,,,,,,,,,,99.99,99.99,99.99")), NMEA_GSA);
  CHECK_EQ(p.data.gsaMode, 1);
  CHECK_EQ(p.data.gsaUsedN, 0);
  // NMEA 4.1 system id field, GN talker
  CHECK_EQ(feed(p, line("GNGSA,A,3,05,07,,,,,,,,,,,1.5,0.9,1.2,1")), NMEA_GSA);
  CHECK_EQ(p.data.gsaUsedN, 2);
  CHECK_EQ(p.malformed, 0UL);
}

TEST(gsa_malformed_clears_mode_and_used) {
  NmeaParser p;
  feed(p, line("GPGSA,A,3,01,14,24,12,,,,,,,,,2.5,1.3,2.1"));
  CHECK_EQ(feed(p, line("GPGSA,A,3,01,14,24,12,,,,,,,,2.5,1.3,2.1")), NMEA_OTHER);  // one field short
  CHECK_EQ(p.malformed, 1UL);
  CHECK_EQ(p.data.gsaMode, 0);
  CHECK_EQ(p.data.gsaUsedN, 0);
  feed(p, line("GPGSA,A,3,01,14,24,12,,,,,,,,,2.5,1.3,2.1"));
  CHECK_EQ(feed(p, line("GPGSA,A,3,01,X4,24,12,,,,,,,,,2.5,1.3,2.1")), NMEA_OTHER);  // bad PRN
  CHECK_EQ(p.data.gsaUsedN, 0);
  CHECK_EQ(feed(p, line("GPGSA,A,7,01,,,,,,,,,,,,2.5,1.3,2.1")), NMEA_GSA);  // unknown mode: 0, PRNs kept
  CHECK_EQ(p.data.gsaMode, 0);
  CHECK_EQ(p.data.gsaUsedN, 1);
  CHECK_EQ(p.malformed, 2UL);
}

TEST(gsa_expires_after_5s) {
  NmeaParser p;
  feed(p, line("GPGSA,A,3,01,14,24,12,,,,,,,,,2.5,1.3,2.1"));
  nmeaSatTick(p, 2000);
  CHECK(!nmeaSatTick(p, 7000));
  CHECK_EQ(p.data.gsaMode, 3);
  CHECK(nmeaSatTick(p, 7001));
  CHECK_EQ(p.data.gsaMode, 0);
  CHECK_EQ(p.data.gsaUsedN, 0);
}

TEST(gsa_bad_checksum_rejected_data_unchanged) {
  NmeaParser p;
  feed(p, line("GPGSA,A,3,01,14,24,12,,,,,,,,,2.5,1.3,2.1"));
  std::string bad = line("GPGSA,A,2,01,,,,,,,,,,,,2.5,1.3,2.1");
  bad[bad.size() - 3] ^= 1;  // flip the checksum
  CHECK_EQ(feed(p, bad), NMEA_NONE);
  CHECK_EQ(p.badChecksum, 1UL);
  CHECK_EQ(p.data.gsaMode, 3);
  CHECK_EQ(p.data.gsaUsedN, 4);
}
