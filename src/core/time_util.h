#pragma once
// Wall-clock helpers: UTC epoch <-> civil time, local time with EU DST,
// ISO-8601 parsing and short formatting for the UI. Pure functions, no
// dependency on the C library's time zone state.

#include <stddef.h>
#include <stdint.h>

#include "config.h"

namespace pocket {

/// Epochs before 2020-01-01 mean "clock not set yet".
constexpr int64_t kMinValidEpoch = 1577836800;

/// Broken-down civil time.
struct CivilTime {
  int32_t year = 1970;
  uint8_t month = 1;    ///< 1..12
  uint8_t day = 1;      ///< 1..31
  uint8_t hour = 0;     ///< 0..23
  uint8_t minute = 0;   ///< 0..59
  uint8_t second = 0;   ///< 0..59
  uint8_t weekday = 4;  ///< 0 = Sunday .. 6 = Saturday (1970-01-01 was a Thursday)
};

/// Time zone rule: fixed standard offset plus optional EU daylight saving
/// (+60 min from the last Sunday of March 01:00 UTC to the last Sunday of
/// October 01:00 UTC).
/// Defaults come from include/config.h.
struct TimeZone {
  int16_t utcOffsetMin = config::kUtcOffsetMin;
  bool euDst = config::kUseEuDst;
};

/// Days since 1970-01-01 for a proleptic Gregorian date.
int64_t daysFromCivil(int32_t year, unsigned month, unsigned day);

/// UTC epoch seconds -> civil UTC time.
CivilTime civilFromEpoch(int64_t epoch);

/// Civil UTC time -> UTC epoch seconds (fields are not range-checked).
int64_t epochFromCivil(const CivilTime& t);

/// True if EU summer time is in effect at the given UTC instant.
bool isEuDst(int64_t epochUtc);

/// Offset of local time from UTC in seconds at the given UTC instant.
int32_t utcOffsetSec(int64_t epochUtc, const TimeZone& tz);

/// UTC epoch -> civil local time.
CivilTime toLocal(int64_t epochUtc, const TimeZone& tz);

/// Minutes since local midnight (0..1439).
uint16_t localMinuteOfDay(int64_t epochUtc, const TimeZone& tz);

/// The local calendar day containing `epochUtc`: its UTC bounds
/// [start, end) (23 or 25 hours long on DST change days) and, if `day` is
/// not null, its date as "YYYY-MM-DD" (needs >= 11 bytes).
struct LocalDay {
  int64_t start = 0;
  int64_t end = 0;
};
LocalDay localDay(int64_t epochUtc, const TimeZone& tz, char* day = nullptr, size_t daySize = 0);

/// True if `minuteOfDay` lies in [startMin, endMin). Handles windows that
/// wrap midnight (e.g. 22:00–07:00). start == end means "never".
bool inDailyWindow(uint16_t minuteOfDay, uint16_t startMin, uint16_t endMin);

/// Parses "YYYY-MM-DDTHH:MM:SS" with optional fractional seconds and an
/// optional "Z" / "+HH:MM" / "-HH:MM" suffix (no suffix = UTC, as Bambuddy
/// emits naive UTC timestamps). Returns false on malformed input.
bool parseIso8601(const char* s, int64_t& epochOut);

/// Writes "HH:MM" (local) into buf (needs >= 6 bytes). Returns buf.
char* formatClock(int64_t epochUtc, const TimeZone& tz, char* buf, size_t size);

/// Writes a compact duration: "45m", "1h 07m", "2d 3h" (needs >= 12 bytes).
/// Negative values are clamped to "0m". Returns buf.
char* formatDurationMin(int32_t minutes, char* buf, size_t size);

}  // namespace pocket
