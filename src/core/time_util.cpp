#include "core/time_util.h"

#include <stdio.h>

namespace pocket {

namespace {

constexpr int64_t kSecPerDay = 86400;

// Floor division / modulo for possibly negative numerators.
int64_t floorDiv(int64_t a, int64_t b) {
  int64_t q = a / b;
  if ((a % b != 0) && ((a < 0) != (b < 0))) --q;
  return q;
}

int64_t floorMod(int64_t a, int64_t b) { return a - floorDiv(a, b) * b; }

// Howard Hinnant's civil_from_days: days since 1970-01-01 -> y/m/d.
void civilFromDays(int64_t z, int32_t& y, unsigned& m, unsigned& d) {
  z += 719468;
  const int64_t era = (z >= 0 ? z : z - 146096) / 146097;
  const unsigned doe = static_cast<unsigned>(z - era * 146097);            // [0, 146096]
  const unsigned yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;  // [0, 399]
  const int64_t yy = static_cast<int64_t>(yoe) + era * 400;
  const unsigned doy = doe - (365 * yoe + yoe / 4 - yoe / 100);  // [0, 365]
  const unsigned mp = (5 * doy + 2) / 153;                        // [0, 11]
  d = doy - (153 * mp + 2) / 5 + 1;                               // [1, 31]
  m = mp < 10 ? mp + 3 : mp - 9;                                  // [1, 12]
  y = static_cast<int32_t>(yy + (m <= 2 ? 1 : 0));
}

// 0 = Sunday .. 6 = Saturday for days since 1970-01-01 (a Thursday).
uint8_t weekdayFromDays(int64_t days) {
  return static_cast<uint8_t>(floorMod(days + 4, 7));
}

bool isLeapYear(int32_t y) {
  return (y % 4 == 0 && y % 100 != 0) || y % 400 == 0;
}

unsigned daysInMonth(int32_t y, unsigned m) {
  static const uint8_t kDays[12] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
  if (m == 2 && isLeapYear(y)) return 29;
  return kDays[m - 1];
}

// UTC epoch of 01:00 UTC on the last Sunday of a 31-day month.
int64_t lastSunday0100Utc(int32_t year, unsigned month) {
  const int64_t last = daysFromCivil(year, month, 31);
  const int64_t sunday = last - weekdayFromDays(last);
  return sunday * kSecPerDay + 3600;
}

bool isDigit(char c) { return c >= '0' && c <= '9'; }

// Reads exactly `n` decimal digits from `p`, advancing it.
bool readDigits(const char*& p, int n, int& out) {
  int v = 0;
  for (int i = 0; i < n; ++i) {
    if (!isDigit(p[i])) return false;
    v = v * 10 + (p[i] - '0');
  }
  p += n;
  out = v;
  return true;
}

bool expect(const char*& p, char c) {
  if (*p != c) return false;
  ++p;
  return true;
}

}  // namespace

int64_t daysFromCivil(int32_t year, unsigned month, unsigned day) {
  const int64_t y = static_cast<int64_t>(year) - (month <= 2 ? 1 : 0);
  const int64_t era = (y >= 0 ? y : y - 399) / 400;
  const unsigned yoe = static_cast<unsigned>(y - era * 400);                     // [0, 399]
  const unsigned doy = (153 * (month > 2 ? month - 3 : month + 9) + 2) / 5 + day - 1;  // [0, 365]
  const unsigned doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;                    // [0, 146096]
  return era * 146097 + static_cast<int64_t>(doe) - 719468;
}

CivilTime civilFromEpoch(int64_t epoch) {
  const int64_t days = floorDiv(epoch, kSecPerDay);
  const int64_t secs = epoch - days * kSecPerDay;  // [0, 86399]
  CivilTime t;
  unsigned m = 1, d = 1;
  civilFromDays(days, t.year, m, d);
  t.month = static_cast<uint8_t>(m);
  t.day = static_cast<uint8_t>(d);
  t.hour = static_cast<uint8_t>(secs / 3600);
  t.minute = static_cast<uint8_t>((secs / 60) % 60);
  t.second = static_cast<uint8_t>(secs % 60);
  t.weekday = weekdayFromDays(days);
  return t;
}

int64_t epochFromCivil(const CivilTime& t) {
  return daysFromCivil(t.year, t.month, t.day) * kSecPerDay +
         static_cast<int64_t>(t.hour) * 3600 + static_cast<int64_t>(t.minute) * 60 +
         t.second;
}

bool isEuDst(int64_t epochUtc) {
  const int32_t year = civilFromEpoch(epochUtc).year;
  return epochUtc >= lastSunday0100Utc(year, 3) && epochUtc < lastSunday0100Utc(year, 10);
}

int32_t utcOffsetSec(int64_t epochUtc, const TimeZone& tz) {
  int32_t off = static_cast<int32_t>(tz.utcOffsetMin) * 60;
  if (tz.euDst && isEuDst(epochUtc)) off += 3600;
  return off;
}

CivilTime toLocal(int64_t epochUtc, const TimeZone& tz) {
  return civilFromEpoch(epochUtc + utcOffsetSec(epochUtc, tz));
}

uint16_t localMinuteOfDay(int64_t epochUtc, const TimeZone& tz) {
  const int64_t local = epochUtc + utcOffsetSec(epochUtc, tz);
  return static_cast<uint16_t>(floorMod(local, kSecPerDay) / 60);
}

namespace {

/// UTC instant of local midnight at the start of civil date `d`. The offset
/// is taken at that instant (looked up twice: a guess from the day's noon
/// is right except on DST change days, where midnight has the other one).
int64_t localMidnight(const CivilTime& d, const TimeZone& tz) {
  CivilTime m = d;
  m.hour = m.minute = m.second = 0;
  const int64_t civil = epochFromCivil(m);
  int64_t utc = civil - utcOffsetSec(civil + 12 * 3600, tz);
  return civil - utcOffsetSec(utc, tz);
}

}  // namespace

LocalDay localDay(int64_t epochUtc, const TimeZone& tz, char* day, size_t daySize) {
  const CivilTime t = toLocal(epochUtc, tz);
  // The next day's date via its noon (days have 23..25 hours).
  CivilTime noon = t;
  noon.hour = 12;
  noon.minute = noon.second = 0;
  const CivilTime next = civilFromEpoch(epochFromCivil(noon) + kSecPerDay);
  LocalDay r;
  r.start = localMidnight(t, tz);
  r.end = localMidnight(next, tz);
  if (day != nullptr && daySize > 0) {
    snprintf(day, daySize, "%04ld-%02u-%02u", static_cast<long>(t.year), t.month, t.day);
  }
  return r;
}

bool inDailyWindow(uint16_t minuteOfDay, uint16_t startMin, uint16_t endMin) {
  if (startMin == endMin) return false;
  if (startMin < endMin) return minuteOfDay >= startMin && minuteOfDay < endMin;
  return minuteOfDay >= startMin || minuteOfDay < endMin;  // wraps midnight
}

bool parseIso8601(const char* s, int64_t& epochOut) {
  if (s == nullptr) return false;
  const char* p = s;
  int year, month, day, hour, minute, second;
  if (!readDigits(p, 4, year) || !expect(p, '-') || !readDigits(p, 2, month) ||
      !expect(p, '-') || !readDigits(p, 2, day) || !expect(p, 'T') ||
      !readDigits(p, 2, hour) || !expect(p, ':') || !readDigits(p, 2, minute) ||
      !expect(p, ':') || !readDigits(p, 2, second)) {
    return false;
  }
  if (month < 1 || month > 12) return false;
  if (day < 1 || static_cast<unsigned>(day) > daysInMonth(year, static_cast<unsigned>(month)))
    return false;
  if (hour > 23 || minute > 59 || second > 59) return false;

  // Optional fractional seconds (ignored, truncated).
  if (*p == '.') {
    ++p;
    if (!isDigit(*p)) return false;
    while (isDigit(*p)) ++p;
  }

  int32_t offsetSec = 0;
  if (*p == 'Z') {
    ++p;
  } else if (*p == '+' || *p == '-') {
    const int sign = (*p == '-') ? -1 : 1;
    ++p;
    int oh, om;
    if (!readDigits(p, 2, oh) || !expect(p, ':') || !readDigits(p, 2, om)) return false;
    if (oh > 23 || om > 59) return false;
    offsetSec = sign * (oh * 3600 + om * 60);
  }
  if (*p != '\0') return false;

  epochOut = daysFromCivil(year, static_cast<unsigned>(month), static_cast<unsigned>(day)) *
                 kSecPerDay +
             static_cast<int64_t>(hour) * 3600 + minute * 60 + second - offsetSec;
  return true;
}

char* formatClock(int64_t epochUtc, const TimeZone& tz, char* buf, size_t size) {
  if (buf == nullptr || size == 0) return buf;
  const CivilTime t = toLocal(epochUtc, tz);
  snprintf(buf, size, "%02u:%02u", static_cast<unsigned>(t.hour),
           static_cast<unsigned>(t.minute));
  return buf;
}

char* formatDurationMin(int32_t minutes, char* buf, size_t size) {
  if (buf == nullptr || size == 0) return buf;
  if (minutes < 0) minutes = 0;
  const long m = minutes;
  if (m < 60) {
    snprintf(buf, size, "%ldm", m);
  } else if (m < 24 * 60) {
    snprintf(buf, size, "%ldh %02ldm", m / 60, m % 60);
  } else {
    snprintf(buf, size, "%ldd %ldh", m / (24 * 60), (m % (24 * 60)) / 60);
  }
  return buf;
}

}  // namespace pocket
