// Unit tests for src/core/time_util: civil <-> epoch, EU DST, local time,
// daily windows, ISO-8601 parsing and UI formatting.

#include <string.h>
#include <unity.h>

#include "core/time_util.h"

using namespace pocket;

void setUp() {}
void tearDown() {}

namespace {

int64_t iso(const char* s) {
  int64_t e = 0;
  TEST_ASSERT_TRUE_MESSAGE(parseIso8601(s, e), s);
  return e;
}

const TimeZone kVienna{60, true};
const TimeZone kUtc{0, false};

}  // namespace

// --- civil <-> epoch ---------------------------------------------------------

void test_days_from_civil_known_dates() {
  TEST_ASSERT_EQUAL_INT64(0, daysFromCivil(1970, 1, 1));
  TEST_ASSERT_EQUAL_INT64(-1, daysFromCivil(1969, 12, 31));
  TEST_ASSERT_EQUAL_INT64(951782400 / 86400, daysFromCivil(2000, 2, 29));
  TEST_ASSERT_EQUAL_INT64(-2208988800LL / 86400, daysFromCivil(1900, 1, 1));
}

void test_civil_from_epoch_basic() {
  CivilTime t = civilFromEpoch(1797342454);  // 2026-12-15T13:47:34Z, Tuesday
  TEST_ASSERT_EQUAL_INT32(2026, t.year);
  TEST_ASSERT_EQUAL_UINT8(12, t.month);
  TEST_ASSERT_EQUAL_UINT8(15, t.day);
  TEST_ASSERT_EQUAL_UINT8(13, t.hour);
  TEST_ASSERT_EQUAL_UINT8(47, t.minute);
  TEST_ASSERT_EQUAL_UINT8(34, t.second);
  TEST_ASSERT_EQUAL_UINT8(2, t.weekday);
}

void test_civil_from_epoch_zero_is_thursday() {
  CivilTime t = civilFromEpoch(0);
  TEST_ASSERT_EQUAL_INT32(1970, t.year);
  TEST_ASSERT_EQUAL_UINT8(1, t.month);
  TEST_ASSERT_EQUAL_UINT8(1, t.day);
  TEST_ASSERT_EQUAL_UINT8(0, t.hour);
  TEST_ASSERT_EQUAL_UINT8(4, t.weekday);
}

void test_civil_from_epoch_negative() {
  CivilTime t = civilFromEpoch(-1);  // 1969-12-31T23:59:59Z, Wednesday
  TEST_ASSERT_EQUAL_INT32(1969, t.year);
  TEST_ASSERT_EQUAL_UINT8(12, t.month);
  TEST_ASSERT_EQUAL_UINT8(31, t.day);
  TEST_ASSERT_EQUAL_UINT8(23, t.hour);
  TEST_ASSERT_EQUAL_UINT8(59, t.minute);
  TEST_ASSERT_EQUAL_UINT8(59, t.second);
  TEST_ASSERT_EQUAL_UINT8(3, t.weekday);

  CivilTime u = civilFromEpoch(-2208988800LL);  // 1900-01-01, Monday
  TEST_ASSERT_EQUAL_INT32(1900, u.year);
  TEST_ASSERT_EQUAL_UINT8(1, u.month);
  TEST_ASSERT_EQUAL_UINT8(1, u.day);
  TEST_ASSERT_EQUAL_UINT8(1, u.weekday);
}

void test_leap_day() {
  CivilTime t = civilFromEpoch(951782400);
  TEST_ASSERT_EQUAL_INT32(2000, t.year);
  TEST_ASSERT_EQUAL_UINT8(2, t.month);
  TEST_ASSERT_EQUAL_UINT8(29, t.day);
}

void test_epoch_civil_roundtrip() {
  const int64_t samples[] = {0,           -1,          59,         86399,
                             86400,       951782400,   1797342454, -2208988800LL,
                             4102444799LL, 1774745999, 1792890000};
  for (int64_t e : samples) {
    TEST_ASSERT_EQUAL_INT64(e, epochFromCivil(civilFromEpoch(e)));
  }
  // Sweep a few years in odd steps.
  for (int64_t e = -400LL * 86400; e < 3LL * 366 * 86400; e += 86400 / 3 + 17) {
    TEST_ASSERT_EQUAL_INT64(e, epochFromCivil(civilFromEpoch(e)));
  }
}

// --- EU DST ------------------------------------------------------------------

void test_dst_march_boundary_2026() {
  TEST_ASSERT_FALSE(isEuDst(iso("2026-03-29T00:59:59Z")));
  TEST_ASSERT_TRUE(isEuDst(iso("2026-03-29T01:00:00Z")));
}

void test_dst_october_boundary_2026() {
  TEST_ASSERT_TRUE(isEuDst(iso("2026-10-25T00:59:59Z")));
  TEST_ASSERT_FALSE(isEuDst(iso("2026-10-25T01:00:00Z")));
}

void test_dst_other_years() {
  // 2025: 30 March / 26 October.
  TEST_ASSERT_FALSE(isEuDst(iso("2025-03-30T00:59:59Z")));
  TEST_ASSERT_TRUE(isEuDst(iso("2025-03-30T01:00:00Z")));
  TEST_ASSERT_TRUE(isEuDst(iso("2025-10-26T00:59:59Z")));
  TEST_ASSERT_FALSE(isEuDst(iso("2025-10-26T01:00:00Z")));
  // 2024: 31 March / 27 October (last day of March is the Sunday).
  TEST_ASSERT_FALSE(isEuDst(iso("2024-03-31T00:59:59Z")));
  TEST_ASSERT_TRUE(isEuDst(iso("2024-03-31T01:00:00Z")));
  TEST_ASSERT_TRUE(isEuDst(iso("2024-10-27T00:59:59Z")));
  TEST_ASSERT_FALSE(isEuDst(iso("2024-10-27T01:00:00Z")));
}

void test_dst_mid_season() {
  TEST_ASSERT_TRUE(isEuDst(iso("2026-07-01T12:00:00Z")));
  TEST_ASSERT_FALSE(isEuDst(iso("2026-01-15T12:00:00Z")));
  TEST_ASSERT_FALSE(isEuDst(iso("2026-12-15T12:00:00Z")));
}

void test_utc_offset() {
  TEST_ASSERT_EQUAL_INT32(3600, utcOffsetSec(iso("2026-01-15T12:00:00Z"), kVienna));
  TEST_ASSERT_EQUAL_INT32(7200, utcOffsetSec(iso("2026-07-01T12:00:00Z"), kVienna));
  TEST_ASSERT_EQUAL_INT32(0, utcOffsetSec(iso("2026-07-01T12:00:00Z"), kUtc));
  const TimeZone noDst{60, false};
  TEST_ASSERT_EQUAL_INT32(3600, utcOffsetSec(iso("2026-07-01T12:00:00Z"), noDst));
  const TimeZone ny{-300, false};
  TEST_ASSERT_EQUAL_INT32(-18000, utcOffsetSec(0, ny));
}

void test_to_local_winter_and_summer() {
  CivilTime w = toLocal(iso("2026-12-15T23:30:00Z"), kVienna);
  TEST_ASSERT_EQUAL_UINT8(16, w.day);
  TEST_ASSERT_EQUAL_UINT8(0, w.hour);
  TEST_ASSERT_EQUAL_UINT8(30, w.minute);
  TEST_ASSERT_EQUAL_UINT8(3, w.weekday);  // Wednesday

  CivilTime s = toLocal(iso("2026-07-01T20:00:00Z"), kVienna);
  TEST_ASSERT_EQUAL_UINT8(22, s.hour);
}

void test_local_minute_of_day() {
  TEST_ASSERT_EQUAL_UINT16(0, localMinuteOfDay(iso("2026-12-15T23:00:00Z"), kVienna));
  TEST_ASSERT_EQUAL_UINT16(14 * 60 + 47,
                           localMinuteOfDay(iso("2026-12-15T13:47:34Z"), kVienna));
  TEST_ASSERT_EQUAL_UINT16(1439, localMinuteOfDay(iso("2026-12-15T22:59:59Z"), kVienna));
  TEST_ASSERT_EQUAL_UINT16(23 * 60 + 59, localMinuteOfDay(-1, kUtc));
}

// --- daily window ------------------------------------------------------------

void test_daily_window_simple() {
  TEST_ASSERT_FALSE(inDailyWindow(599, 600, 720));
  TEST_ASSERT_TRUE(inDailyWindow(600, 600, 720));
  TEST_ASSERT_TRUE(inDailyWindow(719, 600, 720));
  TEST_ASSERT_FALSE(inDailyWindow(720, 600, 720));
}

void test_daily_window_wraps_midnight() {
  const uint16_t s = 22 * 60, e = 7 * 60;
  TEST_ASSERT_FALSE(inDailyWindow(s - 1, s, e));
  TEST_ASSERT_TRUE(inDailyWindow(s, s, e));
  TEST_ASSERT_TRUE(inDailyWindow(1439, s, e));
  TEST_ASSERT_TRUE(inDailyWindow(0, s, e));
  TEST_ASSERT_TRUE(inDailyWindow(e - 1, s, e));
  TEST_ASSERT_FALSE(inDailyWindow(e, s, e));
  TEST_ASSERT_FALSE(inDailyWindow(12 * 60, s, e));
}

void test_daily_window_empty() {
  TEST_ASSERT_FALSE(inDailyWindow(0, 0, 0));
  TEST_ASSERT_FALSE(inDailyWindow(600, 600, 600));
  TEST_ASSERT_FALSE(inDailyWindow(1000, 600, 600));
}

// --- ISO-8601 ----------------------------------------------------------------

void test_parse_iso_zulu() {
  TEST_ASSERT_EQUAL_INT64(1797342454, iso("2026-12-15T13:47:34Z"));
}

void test_parse_iso_naive_is_utc() {
  TEST_ASSERT_EQUAL_INT64(1797371593, iso("2026-12-15T21:53:13"));
}

void test_parse_iso_fraction() {
  TEST_ASSERT_EQUAL_INT64(1797371593, iso("2026-12-15T21:53:13.123456"));
  TEST_ASSERT_EQUAL_INT64(1797342454, iso("2026-12-15T13:47:34.5Z"));
}

void test_parse_iso_offsets() {
  TEST_ASSERT_EQUAL_INT64(1797342454, iso("2026-12-15T14:47:34+01:00"));
  TEST_ASSERT_EQUAL_INT64(1797342454, iso("2026-12-15T08:17:34-05:30"));
  TEST_ASSERT_EQUAL_INT64(1797342454, iso("2026-12-15T14:47:34.999+01:00"));
  TEST_ASSERT_EQUAL_INT64(1797342454, iso("2026-12-15T13:47:34+00:00"));
}

void test_parse_iso_rejects_garbage() {
  const char* bad[] = {
      "",
      "garbage",
      "2026-12-15",
      "2026-12-15T13:47",
      "2026-12-15 13:47:34",
      "2026-13-15T13:47:34Z",
      "2026-00-15T13:47:34Z",
      "2026-12-32T13:47:34Z",
      "2026-12-00T13:47:34Z",
      "2026-02-30T00:00:00Z",
      "2026-12-15T24:00:00Z",
      "2026-12-15T13:60:00Z",
      "2026-12-15T13:47:60Z",
      "2026-12-15T13:47:34ZZ",
      "2026-12-15T13:47:34X",
      "2026-12-15T13:47:34.",
      "2026-12-15T13:47:34+01",
      "2026-12-15T13:47:34+0100",
      "2026-12-15T13:47:34+25:00",
      "2026-12-15T13:47:34+01:60",
      "2026-1-15T13:47:34Z",
      "2026-12-15T13:47:34Z trailing",
      "abcd-12-15T13:47:34Z",
  };
  for (const char* s : bad) {
    int64_t e = 42;
    TEST_ASSERT_FALSE_MESSAGE(parseIso8601(s, e), s);
  }
  int64_t e = 0;
  TEST_ASSERT_FALSE(parseIso8601(nullptr, e));
}

void test_parse_iso_leap_day() {
  TEST_ASSERT_EQUAL_INT64(951782400, iso("2000-02-29T00:00:00Z"));
  int64_t e = 0;
  TEST_ASSERT_FALSE(parseIso8601("2100-02-29T00:00:00Z", e));
  TEST_ASSERT_TRUE(parseIso8601("2024-02-29T00:00:00Z", e));
}

// --- formatting --------------------------------------------------------------

void test_format_clock() {
  char buf[6];
  TEST_ASSERT_EQUAL_STRING("14:47", formatClock(iso("2026-12-15T13:47:34Z"), kVienna,
                                                buf, sizeof buf));
  TEST_ASSERT_EQUAL_STRING("00:05", formatClock(iso("2026-07-01T22:05:00Z"), kVienna,
                                                buf, sizeof buf));
}

void test_format_clock_small_buffer_is_safe() {
  char buf[4] = {'x', 'x', 'x', 'x'};
  formatClock(0, kUtc, buf, sizeof buf);
  TEST_ASSERT_EQUAL_STRING("00:", buf);
  char one[1] = {'x'};
  formatClock(0, kUtc, one, sizeof one);
  TEST_ASSERT_EQUAL_CHAR('\0', one[0]);
  TEST_ASSERT_NULL(formatClock(0, kUtc, nullptr, 0));
}

void test_format_duration() {
  char buf[12];
  TEST_ASSERT_EQUAL_STRING("0m", formatDurationMin(0, buf, sizeof buf));
  TEST_ASSERT_EQUAL_STRING("0m", formatDurationMin(-5, buf, sizeof buf));
  TEST_ASSERT_EQUAL_STRING("45m", formatDurationMin(45, buf, sizeof buf));
  TEST_ASSERT_EQUAL_STRING("59m", formatDurationMin(59, buf, sizeof buf));
  TEST_ASSERT_EQUAL_STRING("1h 00m", formatDurationMin(60, buf, sizeof buf));
  TEST_ASSERT_EQUAL_STRING("1h 07m", formatDurationMin(67, buf, sizeof buf));
  TEST_ASSERT_EQUAL_STRING("23h 59m", formatDurationMin(1439, buf, sizeof buf));
  TEST_ASSERT_EQUAL_STRING("1d 0h", formatDurationMin(1440, buf, sizeof buf));
  TEST_ASSERT_EQUAL_STRING("2d 3h", formatDurationMin(2 * 1440 + 3 * 60 + 59, buf,
                                                      sizeof buf));
  TEST_ASSERT_EQUAL_STRING("1491308d 2h",
                           formatDurationMin(INT32_MAX, buf, sizeof buf));
  TEST_ASSERT_EQUAL_STRING("0m", formatDurationMin(INT32_MIN, buf, sizeof buf));
}

void test_format_duration_small_buffer_is_safe() {
  char buf[4];
  formatDurationMin(67, buf, sizeof buf);
  TEST_ASSERT_EQUAL_STRING("1h ", buf);
  char one[1] = {'x'};
  formatDurationMin(67, one, sizeof one);
  TEST_ASSERT_EQUAL_CHAR('\0', one[0]);
}


void test_local_day_bounds() {
  TimeZone tz;  // CET + EU DST
  char day[11];
  // 2026-12-15 00:30 local = 2026-12-14T23:30Z.
  int64_t t = 0;
  TEST_ASSERT_TRUE(parseIso8601("2026-12-14T23:30:00Z", t));
  LocalDay d = localDay(t, tz, day, sizeof day);
  TEST_ASSERT_EQUAL_STRING("2026-12-15", day);
  int64_t s = 0, e = 0;
  TEST_ASSERT_TRUE(parseIso8601("2026-12-14T23:00:00Z", s));
  TEST_ASSERT_TRUE(parseIso8601("2026-12-15T23:00:00Z", e));
  TEST_ASSERT_EQUAL_INT64(s, d.start);
  TEST_ASSERT_EQUAL_INT64(e, d.end);
  // 22:59:59Z is still the 14th locally.
  TEST_ASSERT_TRUE(parseIso8601("2026-12-14T22:59:59Z", t));
  localDay(t, tz, day, sizeof day);
  TEST_ASSERT_EQUAL_STRING("2026-12-14", day);
  // Summer time: 2026-07-01 local = [06-30T22:00Z, 07-01T22:00Z).
  TEST_ASSERT_TRUE(parseIso8601("2026-07-01T21:59:00Z", t));
  d = localDay(t, tz, day, sizeof day);
  TEST_ASSERT_EQUAL_STRING("2026-07-01", day);
  TEST_ASSERT_TRUE(parseIso8601("2026-06-30T22:00:00Z", s));
  TEST_ASSERT_EQUAL_INT64(s, d.start);
  TEST_ASSERT_EQUAL_INT64(s + 86400, d.end);
  // Day without a date buffer.
  TEST_ASSERT_EQUAL_INT64(s, localDay(t, tz).start);
}

void test_local_day_dst_change_days() {
  TimeZone tz;
  char day[11];
  int64_t t = 0, s = 0, e = 0;
  // 2026-03-29: clocks go 02:00 -> 03:00 (23 h day).
  TEST_ASSERT_TRUE(parseIso8601("2026-03-29T10:00:00Z", t));
  LocalDay d = localDay(t, tz, day, sizeof day);
  TEST_ASSERT_EQUAL_STRING("2026-03-29", day);
  TEST_ASSERT_TRUE(parseIso8601("2026-03-28T23:00:00Z", s));
  TEST_ASSERT_TRUE(parseIso8601("2026-03-29T22:00:00Z", e));
  TEST_ASSERT_EQUAL_INT64(s, d.start);
  TEST_ASSERT_EQUAL_INT64(e, d.end);
  // 2026-10-25: clocks go 03:00 -> 02:00 (25 h day).
  TEST_ASSERT_TRUE(parseIso8601("2026-10-25T10:00:00Z", t));
  d = localDay(t, tz, day, sizeof day);
  TEST_ASSERT_EQUAL_STRING("2026-10-25", day);
  TEST_ASSERT_TRUE(parseIso8601("2026-10-24T22:00:00Z", s));
  TEST_ASSERT_TRUE(parseIso8601("2026-10-25T23:00:00Z", e));
  TEST_ASSERT_EQUAL_INT64(s, d.start);
  TEST_ASSERT_EQUAL_INT64(e, d.end);
  // Fixed offset without DST (UTC).
  TimeZone utc;
  utc.utcOffsetMin = 0;
  utc.euDst = false;
  TEST_ASSERT_TRUE(parseIso8601("2026-12-31T23:59:59Z", t));
  d = localDay(t, utc, day, sizeof day);
  TEST_ASSERT_EQUAL_STRING("2026-12-31", day);
  TEST_ASSERT_TRUE(parseIso8601("2027-01-01T00:00:00Z", e));
  TEST_ASSERT_EQUAL_INT64(e, d.end);
}

int main(int, char**) {
  UNITY_BEGIN();
  RUN_TEST(test_days_from_civil_known_dates);
  RUN_TEST(test_civil_from_epoch_basic);
  RUN_TEST(test_civil_from_epoch_zero_is_thursday);
  RUN_TEST(test_civil_from_epoch_negative);
  RUN_TEST(test_leap_day);
  RUN_TEST(test_epoch_civil_roundtrip);
  RUN_TEST(test_dst_march_boundary_2026);
  RUN_TEST(test_dst_october_boundary_2026);
  RUN_TEST(test_dst_other_years);
  RUN_TEST(test_dst_mid_season);
  RUN_TEST(test_utc_offset);
  RUN_TEST(test_to_local_winter_and_summer);
  RUN_TEST(test_local_minute_of_day);
  RUN_TEST(test_daily_window_simple);
  RUN_TEST(test_daily_window_wraps_midnight);
  RUN_TEST(test_daily_window_empty);
  RUN_TEST(test_parse_iso_zulu);
  RUN_TEST(test_parse_iso_naive_is_utc);
  RUN_TEST(test_parse_iso_fraction);
  RUN_TEST(test_parse_iso_offsets);
  RUN_TEST(test_parse_iso_rejects_garbage);
  RUN_TEST(test_parse_iso_leap_day);
  RUN_TEST(test_format_clock);
  RUN_TEST(test_format_clock_small_buffer_is_safe);
  RUN_TEST(test_format_duration);
  RUN_TEST(test_format_duration_small_buffer_is_safe);
  RUN_TEST(test_local_day_bounds);
  RUN_TEST(test_local_day_dst_change_days);
  return UNITY_END();
}
