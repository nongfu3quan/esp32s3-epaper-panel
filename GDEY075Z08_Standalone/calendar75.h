#pragma once
#include <stdint.h>

// Howard Hinnant's civil-date arithmetic, valid far beyond 2035.
static inline int32_t daysFromCivil(int y, int m, int d)
{
  y -= m <= 2;
  int era = (y >= 0 ? y : y - 399) / 400;
  unsigned yoe = (unsigned)(y - era * 400);
  unsigned doy = (unsigned)((153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1);
  unsigned doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
  return (int32_t)era * 146097 + (int32_t)doe - 719468;
}

static inline void civilFromDays(int32_t z, int& y, int& m, int& d)
{
  z += 719468;
  int era = (z >= 0 ? z : z - 146096) / 146097;
  unsigned doe = (unsigned)(z - era * 146097);
  unsigned yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
  y = (int)yoe + era * 400;
  unsigned doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
  unsigned mp = (5 * doy + 2) / 153;
  d = (int)(doy - (153 * mp + 2) / 5 + 1);
  m = (int)(mp < 10 ? mp + 3 : mp - 9);
  y += (m <= 2);
}

static inline int weekdayOf(int y, int m, int d)   // Sunday = 0
{
  int32_t n = daysFromCivil(y, m, d);
  return (int)(((n + 4) % 7 + 7) % 7);
}

static inline int daysInMonth(int y, int m)
{
  static const int len[12] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
  if (m == 2 && ((y % 4 == 0 && y % 100 != 0) || y % 400 == 0)) return 29;
  return len[m - 1];
}

// 发薪日落在周末时往前移到周五，允许跨月、跨年。若下月的提前发薪日也已过，
// 再向后看一个月（例如 1 号为周日，而今天已经是上月最后一个周六）。
static inline void nextPayday(int y, int m, int d, int payday, int& py, int& pm, int& pd)
{
  if (payday < 1 || payday > 28) payday = 15;
  const int32_t today = daysFromCivil(y, m, d);
  for (;;) {
    int wd = weekdayOf(y, m, payday);
    int32_t pay = daysFromCivil(y, m, payday) - (wd == 6 ? 1 : wd == 0 ? 2 : 0);
    if (pay >= today) { civilFromDays(pay, py, pm, pd); return; }
    if (++m > 12) { m = 1; ++y; }
  }
}
