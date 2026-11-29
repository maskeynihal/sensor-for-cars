// NMEA parser (nmea.h) edge cases, plus the checksum helper used by all tests.
#include "tt_common.h"

using namespace tt;

namespace {
const char *RMC_FIX = "$GPRMC,060000.00,A,2743.03200,N,08519.44000,E,0.0,0.0,161126,,,A*5D\r\n";
const char *GGA_FIX = "$GPGGA,060000.00,2743.03200,N,08519.44000,E,1,08,0.90,1400.0,M,-41.0,M,,*40\r\n";
const char *RMC_VOID = "$GPRMC,060003.00,V,,,,,,,161126,,,N*7B\r\n";
const char *GGA_NOFIX = "$GPGGA,060003.00,,,,,0,00,99.99,,,,,,*63\r\n";
const char *GGA_MALFORMED = "$GPGGA,060003.00,,,,,,0,00,99.99,,,,,,*4F\r\n";  // 16 fields
}  // namespace

TEST(helper_checksum_matches_known_good_sentences) {
  CHECK(line("GPRMC,060000.00,A,2743.03200,N,08519.44000,E,0.0,0.0,161126,,,A") == RMC_FIX);
  CHECK(line("GPGGA,060000.00,2743.03200,N,08519.44000,E,1,08,0.90,1400.0,M,-41.0,M,,") == GGA_FIX);
  CHECK(line("GPRMC,060003.00,V,,,,,,,161126,,,N") == RMC_VOID);
  CHECK(line("GPGGA,060003.00,,,,,0,00,99.99,,,,,,") == GGA_NOFIX);
  CHECK(line("GPGGA,060003.00,,,,,,0,00,99.99,,,,,,") == GGA_MALFORMED);
}

TEST(rmc_decodes_position_speed_course_time) {
  NmeaParser p;
  CHECK_EQ(feed(p, RMC_FIX), NMEA_RMC);
  CHECK(p.data.rmcActive);
  CHECK(p.data.posValid);
  CHECK(std::fabs(p.data.lat - 27.7172) < 1e-6);
  CHECK(std::fabs(p.data.lon - 85.324) < 1e-6);
  CHECK(std::fabs(p.data.kmh - 0.0f) < 1e-6);
  CHECK(std::fabs(p.data.courseDeg - 0.0f) < 1e-6);
  CHECK_EQ(p.data.utcHms, 60000L);
  CHECK_EQ(p.data.dateDmy, 161126L);
  CHECK_EQ(p.good, 1UL);
  CHECK_EQ(p.rmcCount, 1UL);
}

TEST(rmc_knots_converted_to_kmh) {
  NmeaParser p;
  feed(p, line("GPRMC,060000.00,A,2743.03200,N,08519.44000,E,10.0,90.5,161126,,,A"));
  CHECK(std::fabs(p.data.kmh - 18.52f) < 0.001f);
  CHECK(std::fabs(p.data.courseDeg - 90.5f) < 0.001f);
  feed(p, line("GPRMC,060000.00,A,2743.03200,N,08519.44000,E,0.54,0.0,161126,,,A"));
  CHECK(std::fabs(p.data.kmh - 1.0f) < 0.001f);
}

TEST(southern_western_hemispheres_are_negative) {
  NmeaParser p;
  feed(p, line("GPRMC,060000.00,A,2743.03200,S,08519.44000,W,0.0,0.0,161126,,,A"));
  CHECK(std::fabs(p.data.lat + 27.7172) < 1e-6);
  CHECK(std::fabs(p.data.lon + 85.324) < 1e-6);
  feed(p, line("GPRMC,060000.00,A,2743.03200,N,08519.44000,W,0.0,0.0,161126,,,A"));
  CHECK(p.data.lat > 0 && p.data.lon < 0);
  // bad hemisphere letter or minutes >= 60 -> no position
  feed(p, line("GPRMC,060000.00,A,2743.03200,X,08519.44000,E,0.0,0.0,161126,,,A"));
  CHECK(!p.data.posValid);
  feed(p, line("GPRMC,060000.00,A,2760.00000,N,08519.44000,E,0.0,0.0,161126,,,A"));
  CHECK(!p.data.posValid);
}

TEST(empty_fields_decode_as_unknown) {
  NmeaParser p;
  CHECK_EQ(feed(p, RMC_VOID), NMEA_RMC);
  CHECK(!p.data.rmcActive);
  CHECK(!p.data.posValid);
  CHECK(std::isnan(p.data.lat) && std::isnan(p.data.lon));
  CHECK(std::isnan(p.data.kmh));
  CHECK(std::isnan(p.data.courseDeg));
  CHECK_EQ(p.data.utcHms, 60003L);
  CHECK_EQ(p.data.dateDmy, 161126L);
  // active but empty speed/course
  feed(p, line("GPRMC,060004.00,A,2743.03200,N,08519.44000,E,,,161126,,,A"));
  CHECK(p.data.rmcActive && p.data.posValid);
  CHECK(std::isnan(p.data.kmh) && std::isnan(p.data.courseDeg));
}

TEST(gga_decodes_quality_sats_hdop_alt) {
  NmeaParser p;
  CHECK_EQ(feed(p, GGA_FIX), NMEA_GGA);
  CHECK(p.data.ggaSeen);
  CHECK_EQ(p.data.quality, 1);
  CHECK_EQ(p.data.sats, 8);
  CHECK(std::fabs(p.data.hdop - 0.9f) < 1e-4);
  CHECK(std::fabs(p.data.altM - 1400.0f) < 1e-3);
  CHECK_EQ(p.malformed, 0UL);
}

TEST(gga_no_fix_with_correct_field_count_is_not_malformed) {
  NmeaParser p;
  feed(p, GGA_FIX);
  CHECK_EQ(feed(p, GGA_NOFIX), NMEA_GGA);
  CHECK_EQ(p.data.quality, 0);
  CHECK_EQ(p.data.sats, 0);
  CHECK(std::fabs(p.data.hdop - 99.99f) < 1e-3);
  CHECK(std::isnan(p.data.altM));
  CHECK_EQ(p.malformed, 0UL);
  CHECK_EQ(p.good, 2UL);
}

TEST(gga_malformed_field_count_counts_and_decodes_as_no_fix) {
  NmeaParser p;
  feed(p, GGA_FIX);
  CHECK_EQ(p.data.sats, 8);
  CHECK_EQ(feed(p, GGA_MALFORMED), NMEA_GGA);
  CHECK_EQ(p.malformed, 1UL);
  CHECK_EQ(p.good, 2UL);  // checksum was good
  CHECK_EQ(p.data.quality, 0);
  CHECK_EQ(p.data.sats, 0);
  CHECK(std::isnan(p.data.hdop));
  // 14 fields (one missing) is malformed too
  feed(p, line("GPGGA,060003.00,2743.03200,N,08519.44000,E,1,08,0.90,1400.0,M,-41.0,M,"));
  CHECK_EQ(p.malformed, 2UL);
  CHECK_EQ(p.data.quality, 0);
}

TEST(sentence_split_across_feeds) {
  NmeaParser p;
  std::string s = RMC_FIX;
  CHECK_EQ(feed(p, s.substr(0, 20)), NMEA_NONE);
  CHECK_EQ(p.good, 0UL);
  CHECK_EQ(feed(p, s.substr(20, 30)), NMEA_NONE);
  CHECK_EQ(feed(p, s.substr(50)), NMEA_RMC);
  CHECK_EQ(p.good, 1UL);
  CHECK_EQ(p.badChecksum, 0UL);
}

TEST(garbage_before_dollar_is_ignored) {
  NmeaParser p;
  std::string s = std::string("\x01\xff garbage ,*5D\r\n\r\n") + RMC_FIX;
  CHECK_EQ(feed(p, s), NMEA_RMC);
  CHECK_EQ(p.good, 1UL);
  CHECK_EQ(p.badChecksum, 0UL);
}

TEST(new_dollar_restarts_a_truncated_sentence) {
  NmeaParser p;
  std::string s = std::string("$GPRMC,0600") + RMC_FIX;
  CHECK_EQ(feed(p, s), NMEA_RMC);
  CHECK_EQ(p.good, 1UL);
  CHECK_EQ(p.badChecksum, 0UL);
}

TEST(missing_checksum_rejected) {
  NmeaParser p;
  CHECK_EQ(feed(p, "$GPRMC,060000.00,A,2743.03200,N,08519.44000,E,0.0,0.0,161126,,,A\r\n"), NMEA_NONE);
  CHECK_EQ(p.badChecksum, 1UL);
  CHECK_EQ(p.good, 0UL);
  CHECK(!p.data.rmcActive);
  CHECK_EQ(feed(p, "$GPRMC,060000.00,A,2743.03200,N,08519.44000,E,0.0,0.0,161126,,,A*5\r\n"), NMEA_NONE);
  CHECK_EQ(p.badChecksum, 2UL);
}

TEST(wrong_checksum_rejected_and_data_unchanged) {
  NmeaParser p;
  CHECK_EQ(feed(p, "$GPRMC,060000.00,A,2743.03200,N,08519.44000,E,0.0,0.0,161126,,,A*5E\r\n"), NMEA_NONE);
  CHECK_EQ(p.badChecksum, 1UL);
  CHECK_EQ(p.good, 0UL);
  CHECK(!p.data.rmcActive);
  CHECK(std::isnan(p.data.lat));
  // one corrupted data byte, original checksum
  CHECK_EQ(feed(p, "$GPRMC,060000.00,A,2743.03200,N,08519.44000,E,9.0,0.0,161126,,,A*5D\r\n"), NMEA_NONE);
  CHECK_EQ(p.badChecksum, 2UL);
}

TEST(lowercase_hex_checksum_accepted) {
  NmeaParser p;
  CHECK_EQ(feed(p, "$GPRMC,060000.00,A,2743.03200,N,08519.44000,E,0.0,0.0,161126,,,A*5d\r\n"), NMEA_RMC);
  CHECK_EQ(feed(p, "$GPGGA,060000.00,2743.03200,N,08519.44000,E,1,08,0.90,1400.0,M,-41.0,M,,*40\r\n"), NMEA_GGA);
  // 0x7B has a letter: lowercase form of the void RMC
  CHECK_EQ(feed(p, "$GPRMC,060003.00,V,,,,,,,161126,,,N*7b\r\n"), NMEA_RMC);
  CHECK_EQ(p.good, 3UL);
  CHECK_EQ(p.badChecksum, 0UL);
}

TEST(overlong_line_counted_and_dropped_until_next_dollar) {
  NmeaParser p;
  std::string longLine = "$GPRMC," + std::string(150, 'A') + "*00\r\n";
  CHECK_EQ(feed(p, longLine), NMEA_NONE);
  CHECK_EQ(p.overflow, 1UL);
  CHECK_EQ(p.good, 0UL);
  CHECK_EQ(p.badChecksum, 0UL);
  CHECK_EQ(feed(p, RMC_FIX), NMEA_RMC);  // parser recovered
  CHECK_EQ(p.good, 1UL);
}

TEST(line_length_limit_is_exactly_100_bytes) {
  NmeaParser p;
  // body = payload + "*HH"; NMEA_MAX_LEN counts the whole thing
  std::string payload = "GPTXT,";
  payload.append(NMEA_MAX_LEN - 3 - payload.size(), 'x');
  std::string ok = line(payload);  // "$" + 100 bytes + CRLF
  CHECK_EQ(ok.size(), (size_t)(1 + NMEA_MAX_LEN + 2));
  CHECK_EQ(feed(p, ok), NMEA_OTHER);
  CHECK_EQ(p.good, 1UL);
  CHECK_EQ(p.overflow, 0UL);
  std::string tooLong = line(payload + "x");  // 101 bytes
  CHECK_EQ(feed(p, tooLong), NMEA_NONE);
  CHECK_EQ(p.overflow, 1UL);
  CHECK_EQ(p.good, 1UL);
}

TEST(gn_talker_accepted_other_talkers_not_decoded) {
  NmeaParser p;
  CHECK_EQ(feed(p, line("GNRMC,060000.00,A,2743.03200,N,08519.44000,E,5.0,0.0,161126,,,A")), NMEA_RMC);
  CHECK(p.data.rmcActive);
  CHECK(std::fabs(p.data.kmh - 9.26f) < 0.001f);
  CHECK_EQ(feed(p, line("GNGGA,060000.00,2743.03200,N,08519.44000,E,1,09,0.80,1400.0,M,-41.0,M,,")), NMEA_GGA);
  CHECK_EQ(p.data.sats, 9);
  // other talker / other sentence: good checksum, not decoded
  CHECK_EQ(feed(p, line("GLRMC,060000.00,A,2743.03200,N,08519.44000,E,50.0,0.0,161126,,,A")), NMEA_OTHER);
  CHECK(std::fabs(p.data.kmh - 9.26f) < 0.001f);
  CHECK_EQ(feed(p, line("GPGSV,3,1,12,01,40,083,46,02,17,308,41,12,07,344,39,14,22,228,45")), NMEA_GSV);
  CHECK_EQ(feed(p, line("GLGGA,060000.00,2743.03200,N,08519.44000,E,1,09,0.80,1400.0,M,-41.0,M,,")), NMEA_OTHER);
  CHECK_EQ(feed(p, line("GPVTG,0.0,T,,M,0.0,N,0.0,K,A")), NMEA_OTHER);
  CHECK_EQ(p.good, 6UL);
}

TEST(rmc_with_too_few_fields_is_not_rmc_and_counted_malformed) {
  NmeaParser p;
  CHECK_EQ(feed(p, line("GPRMC,060000.00,A,2743.03200,N")), NMEA_OTHER);
  CHECK(!p.data.rmcActive);
  CHECK(std::isnan(p.data.lat));
  CHECK_EQ(p.malformed, 1UL);
  CHECK_EQ(p.rmcCount, 0UL);
  CHECK_EQ(p.good, 1UL);
  // 9 fields (one short of the date) is still too short; 10 is enough
  CHECK_EQ(feed(p, line("GPRMC,060000.00,A,2743.03200,N,08519.44000,E,0.0,0.0")), NMEA_OTHER);
  CHECK_EQ(p.malformed, 2UL);
  CHECK_EQ(feed(p, line("GPRMC,060000.00,A,2743.03200,N,08519.44000,E,0.0,0.0,161126")), NMEA_RMC);
  CHECK(p.data.rmcActive);
}

TEST(short_rmc_after_a_good_one_leaves_data_untouched) {
  NmeaParser p;
  feed(p, RMC_FIX);
  CHECK_EQ(feed(p, line("GPRMC,060001.00,V")), NMEA_OTHER);
  CHECK(p.data.rmcActive);  // not decoded, the sketch's freshness timer decides
  CHECK_EQ(p.data.utcHms, 60000L);
}

TEST(absurd_values_are_unknown_not_numbers) {
  NmeaParser p;
  // speed 1000.1 kn, course 400, position beyond the poles
  feed(p, line("GPRMC,060000.00,A,9130.00000,N,18130.00000,E,1000.1,400.0,161126,,,A"));
  CHECK(std::isnan(p.data.kmh));
  CHECK(std::isnan(p.data.courseDeg));
  CHECK(!p.data.posValid);
  // speed exactly 1000 kn is accepted
  feed(p, line("GPRMC,060000.00,A,2743.03200,N,08519.44000,E,1000.0,359.9,161126,,,A"));
  CHECK(std::fabs(p.data.kmh - 1852.0f) < 0.01f);
  CHECK(p.data.posValid);
  // alt -1000.1 / 20000.1 unknown, -1000 / 20000 kept; hdop 99.99 kept, 100 unknown
  feed(p, line("GPGGA,060000.00,2743.03200,N,08519.44000,E,1,08,100.0,20000.1,M,-41.0,M,,"));
  CHECK(std::isnan(p.data.altM));
  CHECK(std::isnan(p.data.hdop));
  feed(p, line("GPGGA,060000.00,2743.03200,N,08519.44000,E,1,08,99.99,-1000.0,M,-41.0,M,,"));
  CHECK(std::fabs(p.data.altM + 1000.0f) < 0.01f);
  CHECK(std::fabs(p.data.hdop - 99.99f) < 0.001f);
  feed(p, line("GPGGA,060000.00,2743.03200,N,08519.44000,E,1,08,0.9,-1000.1,M,-41.0,M,,"));
  CHECK(std::isnan(p.data.altM));
  feed(p, line("GPGGA,060000.00,2743.03200,N,08519.44000,E,1,08,0.9,20000.0,M,-41.0,M,,"));
  CHECK(std::fabs(p.data.altM - 20000.0f) < 0.01f);
  // 1e40 / huge integers / time
  feed(p, line("GPGGA,060000.00,2743.03200,N,08519.44000,E,1,99999999999,0.9,1e40,M,-41.0,M,,"));
  CHECK(std::isnan(p.data.altM));
  CHECK_EQ(p.data.sats, 0);
  feed(p, line("GPRMC,1e30,A,2743.03200,N,08519.44000,E,0.0,0.0,161126,,,A"));
  CHECK_EQ(p.data.utcHms, 60000L);  // unchanged
}
