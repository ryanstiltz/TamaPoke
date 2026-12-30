#pragma once
#include <stdint.h>

// Calendar arithmetic with no library behind it (fork, 2026-12-29): the Settings > DATE page and the
// internet clock both turn a day count into year / month / day and back, on the board and in the host
// tests, and mktime / gmtime are not something to lean on for either (the RTC code already warns about
// the time zone they carry). Proleptic Gregorian; days are counted from 1970-01-01.
inline int32_t dmDaysFromCivil(int32_t y, uint32_t m, uint32_t d) {
  y -= m <= 2;
  const int32_t era = (y >= 0 ? y : y - 399) / 400;
  const uint32_t yoe = (uint32_t)(y - era * 400);
  const uint32_t doy = (153 * (m > 2 ? m - 3 : m + 9) + 2) / 5 + d - 1;
  const uint32_t doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
  return era * 146097 + (int32_t)doe - 719468;
}
inline void dmCivilFromDays(int32_t z, int32_t *y, uint32_t *m, uint32_t *d) {
  z += 719468;
  const int32_t era = (z >= 0 ? z : z - 146096) / 146097;
  const uint32_t doe = (uint32_t)(z - era * 146097);
  const uint32_t yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
  const int32_t yy = (int32_t)yoe + era * 400;
  const uint32_t doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
  const uint32_t mp = (5 * doy + 2) / 153;
  *d = doy - (153 * mp + 2) / 5 + 1;
  *m = mp < 10 ? mp + 3 : mp - 9;
  *y = yy + (*m <= 2);
}
inline bool dmLeap(int32_t y) { return (y % 4 == 0 && y % 100 != 0) || y % 400 == 0; }
inline uint8_t dmMonthDays(int32_t y, uint32_t m) {
  static const uint8_t n[12] = { 31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31 };
  return (uint8_t)(m == 2 && dmLeap(y) ? 29 : n[(m - 1) % 12]);
}
// seconds since 1970 from a date and a time of day; the day is clamped to the month
inline uint32_t dmEpoch(int32_t y, uint32_t m, uint32_t d, uint32_t secOfDay) {
  const uint8_t md = dmMonthDays(y, m);
  if (d > md) d = md;
  return (uint32_t)dmDaysFromCivil(y, m, d) * 86400UL + secOfDay;
}
