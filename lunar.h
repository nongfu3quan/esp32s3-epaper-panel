// Lunar helpers, table-driven: no cnlunar on the MCU, ~13 KB of flash instead.
#pragma once
#include "lunar_tab.h"

static const char* const MONTH_CN[12] = {"正月", "二月", "三月", "四月", "五月", "六月",
                                         "七月", "八月", "九月", "十月", "冬月", "腊月"};
static const char* const WEEK_CN[7] = {"日", "一", "二", "三", "四", "五", "六"};

#include "calendar75.h"

struct LunarDay {
  int idx;
  uint8_t lm, ld, leap, term;
};

static bool lunarAt(int y, int m, int d, LunarDay& L)
{
  int32_t n = daysFromCivil(y, m, d) - daysFromCivil(LUNAR_Y0, LUNAR_M0, LUNAR_D0);
  if (n < 0 || n >= (int32_t)LUNAR_DAYS) return false;
  uint16_t v = pgm_read_word(&LUNAR_TAB[n]);
  L.idx = (int)n;
  L.leap = v & 1;
  L.ld = (v >> 1) & 0x3F;
  L.lm = (v >> 7) & 0x1F;
  L.term = pgm_read_byte(&TERM_TAB[n]);
  return true;
}

static void lunarDayCn(uint8_t d, char* out, size_t n)
{
  // UTF-8 chars, one array entry per glyph -- indexing a "一二三..." string
  // would hand snprintf a raw byte instead of a character.
  static const char* const NUM[9] = {"一", "二", "三", "四", "五", "六", "七", "八", "九"};
  if (d == 10) { snprintf(out, n, "初十"); return; }
  if (d == 20) { snprintf(out, n, "二十"); return; }
  if (d == 30) { snprintf(out, n, "三十"); return; }
  if (d < 1 || d > 30) { snprintf(out, n, "—"); return; }
  if (d < 10)       snprintf(out, n, "初%s", NUM[d - 1]);
  else if (d < 20)  snprintf(out, n, "十%s", NUM[d % 10 - 1]);
  else              snprintf(out, n, "廿%s", NUM[d % 10 - 1]);
}
