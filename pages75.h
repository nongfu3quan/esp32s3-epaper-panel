// Information pages laid out with the exact geometry of the PC carousel scripts, so the
// standalone board looks like the serial build it replaces.
#pragma once
#include "gfx75.h"
#include "lunar.h"
#include "net75.h"
#include "alm75.h"

struct Env {
  struct tm now;
  WxData* wx;
  MktTile* tiles; int tileN;
  NewsRow* news; int newsN;
  const char* newsSrc;
  String quote;
  String quoteSrc;         // 关键词版接口给的出处，空则不画
  AlmData* alm = nullptr;  // 日历右栏和宜忌
};


static const char* WEEK_CN7[7] = {"日", "一", "二", "三", "四", "五", "六"};

static void lunarMonthDay(int y, int m, int d, char* out, size_t n)
{
  LunarDay L;
  if (!lunarAt(y, m, d, L)) { out[0] = 0; return; }
  char day[12];
  lunarDayCn(L.ld, day, sizeof(day));
  snprintf(out, n, "%s%s%s", L.leap ? "闰" : "", MONTH_CN[L.lm - 1], day);
}

// The full page and the minute tick must share exactly the same clock window.
static constexpr int CLK_X = 656, CLK_Y = 0, CLK_W = 128, CLK_H = 58, HDR_RULE = 50;
static void fitEllipsis(const char* in, char* out, size_t n, int maxW, const Fnt& f);

static void drawHeaderClock(const struct tm& t)
{
  char clock[12] = "--:--";
  if (validClock(t)) snprintf(clock, sizeof(clock), "%02d:%02d", t.tm_hour, t.tm_min);
  drawText(CLK_X + CLK_W, 2 - gDy, clock, F48B, CB, 2);
}

static void drawHeader(const struct tm& t)
{
  char date[128] = "时间未同步";
  if (validClock(t)) {
    char lunar[40] = "";
    lunarMonthDay(t.tm_year + 1900, t.tm_mon + 1, t.tm_mday, lunar, sizeof(lunar));
    snprintf(date, sizeof(date), "%d/%02d/%02d  星期%s  农历%s", t.tm_year + 1900,
             t.tm_mon + 1, t.tm_mday, WEEK_CN7[t.tm_wday], lunar);
  }
  constexpr int left = 16, gap = 28, end = CLK_X - 8;
  int dateWidth = textWidth(date, F30B);
  Fnt dateFont = F30B;
  if (dateWidth > end - left - gap - 66) {
    dateFont = F22B;
    dateWidth = textWidth(date, dateFont);
  }
  const int available = end - left - dateWidth;
  Fnt cityFont = F30B;
  if (textWidth(cfg.city, cityFont) + 10 > available) cityFont = F22B;
  char city[sizeof(cfg.city) + 4];
  fitEllipsis(cfg.city, city, sizeof(city), available - 10, cityFont);
  const int cityWidth = textWidth(city, cityFont);
  const int dx = left + cityWidth + min(gap, available - cityWidth);
  drawText(left, (cityFont.px == 30 ? 4 : 8) - gDy, city, cityFont, CB);
  drawText(dx, (dateFont.px == 30 ? 4 : 8) - gDy, date, dateFont, CB);
  drawHeaderClock(t);
  hLine(left, CLK_X + CLK_W, HDR_RULE - gDy, CB, 1);
}

// ---------------------------------------------------------------- weather
static const char* WMO_CN(int c)
{
  switch (c) {
    case 0: return "晴";
    case 1: return "晴间多云";
    case 2: return "多云";
    case 3: return "阴";
    case 45: case 48: return "雾";
    case 51: case 53: return "毛毛雨";
    case 55: return "细雨";
    case 61: return "小雨";
    case 63: return "中雨";
    case 65: return "大雨";
    case 71: return "小雪";
    case 73: return "中雪";
    case 75: return "大雪";
    case 77: return "米雪";
    case 80: return "阵雨";
    case 81: return "强阵雨";
    case 82: return "暴雨";
    case 85: return "阵雪";
    case 86: return "强阵雪";
    case 95: return "雷阵雨";
    case 96: return "雷阵雨伴冰雹";
    case 99: return "雷暴";
    default: return "—";
  }
}

static const char* WMO_ICON(int c, bool day)
{
  switch (c) {
    case 0: return day ? "sun--v1" : "bright-moon--v1";
    case 1: case 2: return day ? "partly-cloudy-day--v1" : "partly-cloudy-night--v1";
    case 3: return "cloud--v1";
    case 45: return day ? "fog-day--v1" : "fog-night--v1";
    case 48: return day ? "fog-day--v1" : "fog-night--v1";
    case 51: case 53: case 55: case 61: return "light-rain--v1";
    case 56: case 57: case 66: case 67: return "sleet";
    case 63: return "moderate-rain";
    case 65: return "heavy-rain";
    case 71: case 77: return "light-snow--v1";
    case 73: case 85: return "snow";
    case 75: case 86: return "snow-storm--v1";
    case 80: case 81: return "partly-cloudy-rain--v1";
    case 82: return "torrential-rain--v1";
    case 95: case 99: return "cloud-lighting--v1";
    case 96: return "hail";
    default: return "clouds";
  }
}

void pageWeather(const Env& e)
{
  WxData& w = *e.wx;
  canvasClear(CW);
  drawHeader(e.now);
  if (!w.ok) {
    drawText(400, 225, "暂无天气数据", F30B, CB, 1);
    return;
  }

  char buf[64];
  int temp = (int)lroundf(w.temp);
  snprintf(buf, sizeof(buf), "%d", temp);
  int tw = textWidth(buf, N122B);
  drawText(16, 76, buf, N122B, CB);
  ring(16 + tw + 16, 104, 18, 10, CB);      // degree mark, drawn as a ring so it can be any size

  snprintf(buf, sizeof(buf), "体感 %d°", (int)lroundf(w.feels));
  drawText(18, 244, buf, F22G, CG);
  if (w.cachedYmd) {
    snprintf(buf, sizeof(buf), "缓存 %04d/%02d/%02d", w.cachedYmd / 10000,
             w.cachedYmd / 100 % 100, w.cachedYmd % 100);
    drawText(18, 273, buf, F16G, CG);
  }

  int L = 16 + tw + 24, R = 430;
  int isize = (R - L) - 8;
  if (isize > 226) isize = 226;
  int icx = (L + R) / 2;
  int iconLeft = icx - isize / 2;
  pasteIcon(WMO_ICON(w.code, w.isDay != 0), icx, 182, isize);

  const char* ctext = WMO_CN(w.code);
  if (18 + textWidth(ctext, F30B) <= iconLeft - 8)
    drawText(18, 200, ctext, F30B, CB);
  else if (18 + textWidth(ctext, F22) <= iconLeft - 8)
    drawText(18, 204, ctext, F22, CB);
  else
    drawText(18, 208, ctext, F16, CB);

  // right column: two blocks of four metrics, labels grey, values 27 px
  const int sy = 74, ch = 54;
  const int cols[2] = {440, 640};
  struct Cell { const char* lab; char val[24]; };
  Cell cells[8];
  cells[0] = {"日出/日落", ""};
  snprintf(cells[0].val, 24, "%s / %s", w.sunrise, w.sunset);
  cells[1] = {"湿度", ""};
  snprintf(cells[1].val, 24, "%d%%", w.hum);
  cells[2] = {"风速", ""};
  snprintf(cells[2].val, 24, "%d km/h", w.wind);
  cells[3] = {"气压", ""};
  snprintf(cells[3].val, 24, "%d hPa", w.pres);
  cells[4] = {"降水量", ""};
  snprintf(cells[4].val, 24, "%.1f mm", w.rain);
  cells[5] = {"紫外线", ""};
  snprintf(cells[5].val, 24, "%d", (int)(w.uv < 0 ? 0 : w.uv));
  cells[6] = {"降水概率", ""};
  snprintf(cells[6].val, 24, "%d%%", w.pp0);
  cells[7] = {"空气质量", ""};
  if (w.aqi < 0) snprintf(cells[7].val, 24, "—");
  else {
    const char* lvl = "优";
    if (w.aqi >= 25) lvl = "良";
    if (w.aqi >= 50) lvl = "轻度";
    if (w.aqi >= 75) lvl = "中度";
    if (w.aqi >= 100) lvl = "重度";
    snprintf(cells[7].val, 24, "%d %s", w.aqi, lvl);
  }
  for (int i = 0; i < 8; i++) {
    int lx = cols[i & 1];
    int y = sy + (i / 2) * ch;
    drawText(lx, y, cells[i].lab, F16G, CG);
    drawText(lx, y + 24, cells[i].val, F22B, CB);
  }

  // seven-day row
  hLine(16, 784, 298, CB, 1);
  const float cellw = (784 - 16) / 7.0f;
  // 温度行：七天统一用同一档字号。以前逐格自动缩，谁的字串长谁就掉到更小更细的一档，
  // 「11°/-1°」这类就明显和邻居不是一个字体；现在先算七格都能放下的最大档，再一律用它。
  static const Fnt* const tf[6] = {&F30B, &F30B, &F30, &F22B, &F22, &F16};
  // 温度墨迹垂直居中于「图标底 374」和「天气行顶 432」之间：中心 ~403
  static const int ty[6] = {395, 399, 403, 407, 411, 417};
  char dayBuf[7][16];
  for (int i = 0; i < 7; i++)
    snprintf(dayBuf[i], sizeof(dayBuf[i]), "%d°/%d°", (int)lroundf(w.day[i].hi), (int)lroundf(w.day[i].lo));
  int pick = 5;
  for (int k = 0; k < 6; k++) {
    bool fits = true;
    for (int i = 0; i < 7; i++)
      if (textWidth(dayBuf[i], *tf[k]) > (int)cellw - 8) { fits = false; break; }
    if (fits) { pick = k; break; }
  }

  if (!validClock(e.now)) {
    drawText(400, 365, "校时后显示七日预报", F22, CB, 1);
    return;
  }
  time_t tt = time(nullptr);
  for (int i = 0; i < 7; i++) {
    int x = 16 + (int)(i * cellw);
    time_t d = tt + (time_t)i * 86400;
    struct tm dd;
    localtime_r(&d, &dd);
    const char* wd = (i == 0) ? "今天" : NULL;
    char wdbuf[8];
    if (!wd) { snprintf(wdbuf, sizeof(wdbuf), "周%s", WEEK_CN7[dd.tm_wday]); wd = wdbuf; }
    drawText(x + 10, 304, wd, i == 0 ? F20 : F20G, i == 0 ? CB : CG);
    pasteIcon(WMO_ICON(w.day[i].code, true), x + (int)cellw / 2 + 4, 366, 66);

    int tw = textWidth(dayBuf[i], *tf[pick]);
    drawText(x + ((int)cellw - tw) / 2, ty[pick], dayBuf[i], *tf[pick], CB);

    const char* wt = WMO_CN(w.day[i].code);          // 图标下面一行改成天气，不再显示降水概率
    int ww = textWidth(wt, F16G);
    drawText(x + ((int)cellw - ww) / 2, 446, wt, F16G, CG);
  }
}

// ---------------------------------------------------------------- calendar
// cnlunar's solar holidays ("孙中山诞辰"), baked offline so the standalone build
// prints exactly the five characters the PC calendar prints.
static const char* solarFestName(int y, int m, int d)
{
  int32_t off = daysFromCivil(y, m, d) - daysFromCivil(FEST_SOLAR_BASE_Y, FEST_SOLAR_BASE_M, FEST_SOLAR_BASE_D);
  if (off < 0) return nullptr;
  uint16_t lo = 0, hi = FEST_SOLAR_N;
  while (lo < hi) {
    uint16_t mid = lo + (hi - lo) / 2;
    uint16_t v = pgm_read_word(&FEST_SOLAR_OFF[mid]);
    if (v == (uint16_t)off) return FEST_SOLAR_NAMES[pgm_read_byte(&FEST_SOLAR_IDX[mid])];
    if (v < (uint16_t)off) lo = mid + 1; else hi = mid;
  }
  return nullptr;
}
// 纪念日一律不印（西安事变/南京大屠杀/毛泽东诞辰…），只留公众节日。
static bool festKeep(const char* s)
{
  static const char* keep[] = {"元旦节", "春节", "情人节", "国际母", "国际儿", "清明节",
                               "母亲节", "父亲节", "端午节", "中秋节", "国庆节", "国际劳",
                               "中国教", "国际愚", "平安夜", "圣诞节"};
  for (unsigned i = 0; i < sizeof(keep) / sizeof(keep[0]); i++)
    if (!strcmp(s, keep[i])) return true;
  return false;
}

// Physical panel coordinates for the four compact page bodies. Do not change
// gDy: the shared header and the other renderers still use the legacy origin.

enum BodyAlign { BodyLeft, BodyCenter, BodyRight };
static void bodyText(int x, int cy, const char* text, Fnt font, int maxW,
                     BodyAlign align = BodyLeft, int color = CB)
{
  if (!text || !*text) return;
  int l, t, r, b;
  strInk(text, font, 0, 0, &l, &t, &r, &b);
  char shortened[100];
  if (r - l > maxW) {
    // Keep narrow columns and timestamps clear even for long UTF-8 titles.
    int px = (int)font.px * maxW / (r - l);
    font.px = (uint8_t)(px < 14 ? 14 : px);
    strInk(text, font, 0, 0, &l, &t, &r, &b);
    if (r - l > maxW) {
      fitEllipsis(text, shortened, sizeof(shortened), maxW - 3, font);
      text = shortened;
      strInk(text, font, 0, 0, &l, &t, &r, &b);
    }
  }
  if (r <= l || b <= t || r - l > maxW) return;
  const int anchor = align == BodyCenter ? (l + r) / 2 : align == BodyRight ? r : l;
  drawText(x - anchor, cy - (t + b) / 2 - gDy, text, font, color);
}

static void bodyBox(int x, int y, int w, int h, int radius, int color)
{
  for (int j = 0; j < h; ++j) {
    const int edge = j < h / 2 ? j : h - 1 - j;
    int inset = 0;
    if (edge < radius) {
      const float dy = radius - edge - 0.5f;
      inset = (int)lroundf(radius - sqrtf(radius * radius - dy * dy));
    }
    hLine(x + inset, x + w - 1 - inset, y + j - gDy, color);
  }
}

static void bodyDashes(int x, int end, int y, int step)
{
  for (; x < end; x += step) hLine(x, x + 1, y - gDy, CB);
}

// The calendar stays usable without a network connection. All geometry here
// uses physical screen coordinates, including on a prefetched plane.
static void monthGrid(const struct tm& t)
{
  const int y = t.tm_year + 1900, m = t.tm_mon + 1;
  for (int col = 0; col < 7; ++col) {
    int x = 49 + col * 66;
    if (col >= 5) bodyBox(x - 22, 62, 44, 24, 12, CB);
    bodyText(x, 74, WEEK_CN7[(col + 1) % 7], {18, 1, 0}, 40, BodyCenter, col >= 5 ? CW : CB);
  }
  hLine(17, 477, 95 - gDy, CB);
  const int first = (weekdayOf(y, m, 1) + 6) % 7;
  const int days = daysInMonth(y, m), rows = (first + days + 6) / 7;
  const bool small = rows == 6;
  for (int day = 1; day <= days; ++day) {
    const int k = first + day - 1, row = k / 7;
    const int x = 49 + 66 * (k % 7);
    const int top = 98 + row * 249 / rows, end = 98 + (row + 1) * 249 / rows;
    const int cy = (top + end) / 2;
    const bool today = day == t.tm_mday;
    const int color = today ? CW : CB;
    if (today) bodyBox(x - 28, top + 1, 57, end - top - 2, 8, CB);
    char num[12];
    snprintf(num, sizeof(num), "%d", day);
    bodyText(x, cy - (small ? 8 : 10), num, {uint8_t(small ? 22 : 27), 1, 0}, 49, BodyCenter, color);

    LunarDay L;
    char lab[48] = "";
    bool hi = false;
    const char* sf = solarFestName(y, m, day);
    if (sf && festKeep(sf)) {
      snprintf(lab, sizeof(lab), "%s", sf);
      hi = true;
    } else if (lunarAt(y, m, day, L)) {
      uint8_t fi = pgm_read_byte(&FEST_TAB[L.idx]);
      if (fi && festKeep(FEST_NAMES[fi - 1])) {
        snprintf(lab, sizeof(lab), "%s", FEST_NAMES[fi - 1]);
        hi = true;
      } else if (L.term) { snprintf(lab, sizeof(lab), "%s", TERM_NAMES[L.term]); hi = true; }
      else if (L.ld == 1) { snprintf(lab, sizeof(lab), "%s%s", L.leap ? "闰" : "", MONTH_CN[L.lm - 1]); hi = true; }
      else lunarDayCn(L.ld, lab, sizeof(lab));
    }
    bodyText(x, cy + (small ? 10 : 13), lab, {uint8_t(small ? 14 : 16), uint8_t(hi || today), 0},
             today ? 49 : 58, BodyCenter, color);
  }
}

// Measure and render with the same advances, wrapping only between activities.
// A zero pitch is the measuring pass. Reserve a final ellipsis on very long lists.
static int almItems(const char* list, Fnt font, int y = 0, int pitch = 0, int limit = 0)
{
  char words[200];
  copyUtf8(words, sizeof(words), list[0] ? list : "—");
  const int gap = font.px == 20 ? 16 : font.px / 2;
  int x = 80, row = 0;
  char* save = nullptr;
  for (char* word = strtok_r(words, " ", &save); word; word = strtok_r(nullptr, " ", &save)) {
    int w = textWidth(word, font);
    if (x > 80 && x + w > 784) { ++row; x = 80; }
    if (pitch) {
      if (row >= limit) break;
      const int cy = y + row * pitch;
      if (row + 1 == limit && save && *save && x + w + gap + font.px > 784) {
        bodyText(x, cy, "…", font, 784 - x);
        break;
      }
      bodyText(x, cy, word, font, 784 - x);
    }
    x += w + gap;
  }
  return row + 1;
}

static void almAdvice(const AlmData& a)
{
  Fnt font = {20, 1, 0};
  int n[2];
  for (;;) {
    n[0] = almItems(a.yi, font);
    n[1] = almItems(a.ji, font);
    if ((n[0] <= 2 && n[1] <= 2) || font.px == 16) break;
    font.px -= 2;
  }
  const int pitch = font.px == 16 ? 17 : (n[0] + n[1] <= 3 ? 29 : 24);
  for (int& lines : n) if (lines > 3) lines = 3;
  const int size = n[0] + n[1] <= 3 ? 42 : 36;
  const int h0 = n[0] * pitch > size ? n[0] * pitch : size;
  const int h1 = n[1] * pitch > size ? n[1] * pitch : size;
  const int gap = (125 - h0 - h1) / 3;
  for (int i = 0; i < 2; ++i) {
    const int cy = 353 + gap + (i ? h0 + gap + h1 / 2 : h0 / 2);
    bodyBox(18, cy - size / 2, size, size, 7, CB);
    if (i) bodyBox(20, cy - size / 2 + 2, size - 4, size - 4, 5, CW);
    bodyText(18 + size / 2, cy, i ? "忌" : "宜", {uint8_t(size * 2 / 3), 1, 0},
             size - 6, BodyCenter, i ? CB : CW);
    almItems(i ? a.ji : a.yi, font, cy - (n[i] - 1) * pitch / 2, pitch, n[i]);
  }
}

static void calendarDay(const struct tm& t, const AlmData* a)
{
  LunarDay L;
  char day[12] = "", month[20] = "";
  if (lunarAt(t.tm_year + 1900, t.tm_mon + 1, t.tm_mday, L)) {
    lunarDayCn(L.ld, day, sizeof(day));
    snprintf(month, sizeof(month), "%s%s", L.leap ? "闰" : "", MONTH_CN[L.lm - 1]);
  } else if (a) {
    copyUtf8(month, sizeof(month), a->nyue);
    copyUtf8(day, sizeof(day), a->nri);
  }
  if (!day[0]) return;
  bodyBox(548, 67, 34, 73, 5, CB);
  bodyBox(550, 69, 30, 69, 3, CW);
  const char* p = month;
  int count = 0;
  while (cpDecode(p)) ++count;
  p = month;
  for (int i = 0; i < count; ++i) {
    const char* begin = p;
    cpDecode(p);
    char glyph[5] = "";
    memcpy(glyph, begin, p - begin);
    bodyText(565, 72 + (2 * i + 1) * 62 / (2 * count), glyph,
             {uint8_t(count < 3 ? 21 : 17), 1, 0}, 26, BodyCenter);
  }
  bodyText(594, 103, day, {80, 1, 0}, 186);
}

void pageCalendar(const Env& e)
{
  canvasClear(CW);
  drawHeader(e.now);
  monthGrid(e.now);
  vLine(495, 65 - gDy, 341 - gDy, CB);
  hLine(16, 784, 353 - gDy, CB);
  const AlmData* a = e.alm;
  if (a && (!a->ok || a->y != e.now.tm_year + 1900 ||
            a->m != e.now.tm_mon + 1 || a->d != e.now.tm_mday)) a = nullptr;
  calendarDay(e.now, a);
  if (!a) {
    bodyText(648, 228, "暂无今日黄历", F22B, 256, BodyCenter);
    bodyText(400, 415, "未取得当天的宜忌，下次显示时重试", F20, 750, BodyCenter);
    return;
  }
  bodyText(648, 161, a->gz, {20, 1, 0}, 265, BodyCenter);
  bodyText(648, 191, a->jieqi, {18, 0, 0}, 265, BodyCenter);
  hLine(514, 782, 212 - gDy, CB);
  char star[sizeof(a->xiu)] = "";
  copyUtf8(star, sizeof(star), a->xiu);
  const char* open = strstr(a->xiu, "（");
  const char* luck = open ? open + strlen("（") : nullptr;
  const char* close = luck ? strstr(luck, "）") : nullptr;
  if (close && close > luck)
    snprintf(star, sizeof(star), "%.*s·%.*s", int(open - a->xiu), a->xiu, int(close - luck), luck);
  const char* tags[] = {"值神", "五行", "冲煞", "生肖", "建除", "星宿"};
  const char* vals[] = {a->zhishen, a->wuxing, a->chong, a->shengxiao, a->jianchu, star};
  for (int i = 0; i < 6; ++i) {
    int cy = 234 + (i % 4) * 31;
    bodyText(i < 4 ? 514 : 673, cy, tags[i], F16, 37);
    bodyText(i < 4 ? 558 : 715, cy, vals[i], {19, 1, 0}, i < 2 ? 106 : i < 4 ? 221 : 69);
  }
  almAdvice(*a);
}

// ---------------------------------------------------------------- market (six tiles)
// Three columns, with a separate price line and compact change badge.

static int tileY(float v, float lo, float hi, int cy0, int cy1)
{
  if (hi <= lo) return (cy0 + cy1) / 2;
  int y = cy1 - (int)lroundf((v - lo) / (hi - lo) * (float)(cy1 - cy0));
  if (y < cy0) y = cy0;
  if (y > cy1) y = cy1;
  return y;
}

static void tileCandles(int cx0, int cy0, int cx1, int cy1, const MktTile& t)
{
  float hi = t.kh[0], lo = t.kl[0];
  for (int i = 1; i < t.kn; i++) {
    if (t.kh[i] > hi) hi = t.kh[i];
    if (t.kl[i] < lo) lo = t.kl[i];
  }
  float pad = (hi - lo) * 0.025f;
  if (pad <= 0) pad = 1;
  hi += pad; lo -= pad;

  float cw = (float)(cx1 - cx0) / (float)t.kn;
  int bw = (int)(cw * 0.72f);
  if (bw < 4) bw = 4;
  for (int i = 0; i < t.kn; i++) {
    int px = cx0 + (int)(cw * (i + 0.5f));
    int yh = tileY(t.kh[i], lo, hi, cy0, cy1);
    int yl = tileY(t.kl[i], lo, hi, cy0, cy1);
    int yo = tileY(t.ko[i], lo, hi, cy0, cy1);
    int yc = tileY(t.kc[i], lo, hi, cy0, cy1);
    vLine(px, yh, yl, CB, 1);
    int ytop = yo < yc ? yo : yc, ybot = yo < yc ? yc : yo;
    if (ybot - ytop <= 1) {                     // 十字星：实心短横
      fillRect(px - bw / 2, ytop, bw, 2, CB);
      continue;
    }
    if (t.kc[i] >= t.ko[i]) {                   // 涨：空心
      hLine(px - bw / 2, px + bw / 2, ytop, CB, 1);
      hLine(px - bw / 2, px + bw / 2, ybot, CB, 1);
      vLine(px - bw / 2, ytop, ybot, CB, 1);
      vLine(px + bw / 2, ytop, ybot, CB, 1);
    } else {                                    // 跌：实心
      fillRect(px - bw / 2, ytop, bw, ybot - ytop + 1, CB);
    }
  }
}

static void tileLine(int cx0, int cy0, int cx1, int cy1, const MktTile& t)
{
  const int n = t.n;
  if (n < 2) {
    bodyDashes(cx0, cx1, (cy0 + cy1) / 2 + gDy, 4);
    return;
  }
  // Fit the actual range, including the reference line. One-sided moves
  // no longer reserve half the plot for an empty mirror of the data.
  float lo = t.prev, hi = t.prev;
  if (t.lo > 0 && t.lo < lo) lo = t.lo;
  if (t.hi > hi) hi = t.hi;
  for (int i = 0; i < n; ++i) {
    if (t.pts[i] < lo) lo = t.pts[i];
    if (t.pts[i] > hi) hi = t.pts[i];
  }
  const float span = hi - lo;
  const float minSpan = t.prev * 0.004f;  // Keep the quiet-market scale floor.
  const float pad = span < minSpan ? (minSpan - span) * 0.5f : 0;
  lo -= pad;
  hi += pad;
  // Leave three pixels at either end for the latest-price marker.
  cy0 += 3;
  cy1 -= 3;
  bodyDashes(cx0, cx1, tileY(t.prev, lo, hi, cy0, cy1) + gDy, 4);
  int px = cx0, py = 0;
  for (int i = 0; i < n; i++) {
    int x = cx0 + (int)((long)(cx1 - cx0) * i / (n - 1));
    int y = tileY(t.pts[i], lo, hi, cy0, cy1);
    if (i) lineSeg(px, py, x, y, CB, 2);
    px = x; py = y;
  }
  ring(px, py, 3, 0, CB);
}

static void triArrow(int cx, int y0, bool up, int w, int h, int c)
{
  for (int k = 0; k < h; k++) {
    int ww = up ? (int)((k + 1) * w / h) : (int)((h - k) * w / h);
    if (ww < 1) ww = 1;
    hLine(cx - ww / 2, cx - ww / 2 + ww - 1, y0 + k, c, 1);
  }
}

void pageMarket(const Env& e)
{
  canvasClear(CW);
  drawHeader(e.now);
  hLine(23, 776, 269 - gDy, CB);
  for (int x = 270; x <= 530; x += 260) {
    vLine(x, 80 - gDy, 252 - gDy, CB);
    vLine(x, 286 - gDy, 461 - gDy, CB);
  }

  for (int i = 0; i < e.tileN && i < 6; ++i) {
    const MktTile& t = e.tiles[i];
    const int x = 24 + i % 3 * 260, y = 84 + i / 3 * 207;
    const int end = x + 232, bx = end - 84;
    const bool up = t.pct > 0;
    const int fg = up ? CW : CB;
    char buf[32];

    bodyText(x, y + 10, t.name, F22B, t.stale ? 98 : 140);
    if (!(t.price > 0)) {
      bodyText(x + 116, y + 84, "暂无数据", F22, 224, BodyCenter);
      continue;
    }
    if (t.stale) bodyText(bx - 8, y + 10, "缓存", F16, 38, BodyRight);
    bodyBox(bx, y - 3, 84, 27, 6, CB);
    if (!up) bodyBox(bx + 2, y - 1, 80, 23, 4, CW);
    if (t.pct != 0) triArrow(bx + 15, y + 7 - gDy, up, 15, 8, fg);
    else hLine(bx + 9, bx + 21, y + 10 - gDy, fg, 2);
    snprintf(buf, sizeof(buf), "%.2f%%", fabs(t.pct));
    bodyText(bx + 52, y + 11, buf, {17, 1, 0}, 54, BodyCenter, fg);

    if (t.price > 0) snprintf(buf, sizeof(buf), "%.*f", t.dec, t.price);
    else snprintf(buf, sizeof(buf), "—");
    bodyText(x, y + 48, buf, {34, 1, 0}, 232);

    const int top = y + 68 - gDy, bottom = y + 146 - gDy;
    if (t.isK && t.kn > 2) tileCandles(x, top, end, bottom, t);
    else tileLine(x, top, end - 2, bottom, t);

    snprintf(buf, sizeof(buf), "低 %.*f", t.dec, t.lo);
    bodyText(x, y + 161, buf, F16, 110);
    snprintf(buf, sizeof(buf), "高 %.*f", t.dec, t.hi);
    bodyText(end, y + 161, buf, F16, 110, BodyRight);
  }
}

// ---------------------------------------------------------------- countdown
struct CDEvent { char label[16]; int days; int y, m, d; };

static int daysUntil(const struct tm& now, int y, int m, int d)
{
  int32_t a = daysFromCivil(now.tm_year + 1900, now.tm_mon + 1, now.tm_mday);
  int32_t b = daysFromCivil(y, m, d);
  return (int)(b - a);
}

static int nextSpringFestival(const struct tm& now, int& y, int& m, int& d)
{
  int ly = now.tm_year + 1900, lm = now.tm_mon + 1, ld = now.tm_mday;
  for (int32_t n = daysFromCivil(ly, lm, ld) + 1; n < daysFromCivil(ly, lm, ld) + 800; n++) {
    int yy, mm, dd;
    civilFromDays(n, yy, mm, dd);
    LunarDay L;
    if (lunarAt(yy, mm, dd, L) && L.lm == 1 && L.ld == 1 && !L.leap) { y = yy; m = mm; d = dd; return 1; }
  }
  return 0;
}

void pageCountdown(const Env& e)
{
  canvasClear(CW);
  drawHeader(e.now);

  int y = e.now.tm_year + 1900, m = e.now.tm_mon + 1;
  int dim = daysInMonth(y, m);
  int lastY = y, lastM = m, lastD = dim;
  int payY, payM, payD;
  nextPayday(y, m, e.now.tm_mday, cfg.payday, payY, payM, payD);
  // next Saturday
  int wd = (e.now.tm_wday + 6) % 7;          // Monday=0
  int delta = (5 - wd + 7) % 7;
  if (delta == 0) delta = 7;
  time_t ns = time(nullptr) + (time_t)delta * 86400;
  struct tm st; localtime_r(&ns, &st);

  int sfY = 0, sfM = 0, sfD = 0;
  nextSpringFestival(e.now, sfY, sfM, sfD);

  // 自定义倒计时：配了 cd_date 就用它（已过期则忽略），否则沿用「元旦」
  char cdLabel[16];
  strcpy(cdLabel, "元旦");
  int cdY = y + 1, cdM = 1, cdD = 1;
  if (cfg.cdDate[0]) {
    int py = 0, pm = 0, pdd = 0;
    if (sscanf(cfg.cdDate, "%d-%d-%d", &py, &pm, &pdd) == 3 && pm >= 1 && pm <= 12 && pdd >= 1 && pdd <= 31 &&
        daysUntil(e.now, py, pm, pdd) >= 0) {
      cdY = py; cdM = pm; cdD = pdd;
      copyUtf8(cdLabel, sizeof(cdLabel), cfg.cdName[0] ? cfg.cdName : "倒计时");
    }
  }

  CDEvent ev[5] = {
    {"周末", daysUntil(e.now, st.tm_year + 1900, st.tm_mon + 1, st.tm_mday), st.tm_year + 1900, st.tm_mon + 1, st.tm_mday},
    {"月底", daysUntil(e.now, lastY, lastM, lastD), lastY, lastM, lastD},
    {"发薪日", daysUntil(e.now, payY, payM, payD), payY, payM, payD},
    {"", daysUntil(e.now, cdY, cdM, cdD), cdY, cdM, cdD},
    {"春节", sfY ? daysUntil(e.now, sfY, sfM, sfD) : 0, sfY, sfM, sfD},
  };
  snprintf(ev[3].label, sizeof(ev[3].label), "%s", cdLabel);   // 数组不能用变量初始化，单独拷
  // 春节那格只在真的扫到了才参与排序，否则会带着 days=0 / 00-00 顶到第一位
  int cnt = sfY ? 5 : 4;
  // same order as the PC: soonest first, then the remaining four stacked on the right
  for (int i = 0; i < cnt - 1; i++)
    for (int k = 0; k + 1 < cnt - i; k++)
      if (ev[k].days > ev[k + 1].days) { CDEvent t = ev[k]; ev[k] = ev[k + 1]; ev[k + 1] = t; }

  const CDEvent& main = ev[0];
  char buf[64];
  const int target = (weekdayOf(main.y, main.m, main.d) + 6) % 7;
  vLine(354, 94 - gDy, 449 - gDy, CB);
  snprintf(buf, sizeof(buf), "距离%s还有", main.label);
  bodyText(185, 117, buf, {28, 1, 0}, 304, BodyCenter);
  snprintf(buf, sizeof(buf), "%d", main.days);
  bodyText(155, 242, buf, {207, 1, 0}, 144, BodyCenter);
  bodyText(237, 298, "天", {39, 1, 0}, 56);
  snprintf(buf, sizeof(buf), "%d 月 %d 日   周%s", main.m, main.d, WEEK_CN7[(target + 1) % 7]);
  bodyText(185, 370, buf, {25, 1, 0}, 310, BodyCenter);

  for (int i = 0; i < 7; ++i) {
    const int x = 59 + i * 42;
    if (i == wd) ring(x, 422 - gDy, 17, 0, CB);
    else if (i == target) ring(x, 422 - gDy, 17, 15, CB);
    bodyText(x, 422, WEEK_CN7[(i + 1) % 7], {17, 1, 0}, 25, BodyCenter, i == wd ? CW : CB);
  }

  const int step = 96;
  vLine(399, 126 - gDy, 126 + (cnt - 2) * step - gDy, CB);
  for (int i = 1; i < cnt; ++i) {
    const CDEvent& item = ev[i];
    const int cy = 126 + (i - 1) * step;
    if (i < cnt - 1) bodyDashes(425, 775, cy + step / 2, 5);
    ring(399, cy - gDy, 7, 0, CW);
    ring(399, cy - gDy, 6, 4, CB);
    bodyText(427, cy - 14, item.label, {27, 1, 0}, 170);
    snprintf(buf, sizeof(buf), "%d 月 %d 日   周%s", item.m, item.d, WEEK_CN7[weekdayOf(item.y, item.m, item.d)]);
    bodyText(427, cy + 20, buf, {18, 0, 0}, 170);
    snprintf(buf, sizeof(buf), "%d", item.days);
    bodyText(740, cy, buf, {51, 1, 0}, 130, BodyRight);
    bodyText(754, cy + 10, "天", F20, 24);
  }
}

// ---------------------------------------------------------------- daily quote
static bool isBreak(char c)
{
  static const char* P = "，。！？、；：,.!?;:~～…“”‘’（）()【】";
  return c && strchr(P, c) != nullptr;
}


// split at punctuation like the PC: the punctuation itself is dropped, segments
// are what gets one line each
static int splitSegs(const char* s, char segs[][64], int maxSegs)
{
  int n = 0, len = 0;
  const char* p = s;
  while (*p) {
    if (isBreak(*p)) {
      if (len) { segs[n][len] = 0; n++; len = 0; }
      p++;
      continue;
    }
    unsigned char c = (unsigned char)*p;
    int bytes = (c < 0x80) ? 1 : (c < 0xE0 ? 2 : (c < 0xF0 ? 3 : 4));
    if (c == ' ') { p++; continue; }
    if (n < maxSegs && len + bytes < 63) { memcpy(segs[n] + len, p, bytes); len += bytes; }
    p += bytes;
  }
  if (len && n < maxSegs) { segs[n][len] = 0; n++; }
  return n;
}

// 墨迹宽度：按字形包围盒量（strInk），不靠 advance 累加，长句才不会量偏
static int inkW(const char* s, const Fnt& f)
{
  int bl, bt, br, bb;
  strInk(s, f, 0, 0, &bl, &bt, &br, &bb);
  return (br < bl) ? 0 : (br - bl + 1);
}

static int wrapInk(const char* seg, char out[][64], int maxLines, int maxW, const Fnt& f)
{
  int n = 0, len = 0;
  const char* p = seg;
  out[0][0] = 0;
  while (*p && n < maxLines) {
    unsigned char c = (unsigned char)*p;
    int bytes = (c < 0x80) ? 1 : (c < 0xE0 ? 2 : (c < 0xF0 ? 3 : 4));
    char tmp[64];
    memcpy(tmp, out[n], len + 1);
    memcpy(tmp + len, p, bytes);
    tmp[len + bytes] = 0;
    if (inkW(tmp, f) > maxW && len) { n++; len = 0; if (n < maxLines) out[n][0] = 0; continue; }
    memcpy(out[n], p, bytes);
    len += bytes;
    out[n][len] = 0;
    p += bytes;
  }
  if (len) n++;
  return n;
}

// 卡上只有 48 / 30 / 22 三档实字。行高必须跟着真实字号走，不能再沿用 PC 的
// 64/56/52 行高，否则 48 px 的字会按 89 px 行距排，块整体下沉、上下空一大截。
struct QTier { const Fnt* f; int lh; };
static const QTier QTIER[3] = {{&F48B, 66}, {&F30B, 42}, {&F22B, 31}};

bool quoteDrawable(const char* s)
{
  static char segs[8][64];
  int ns = splitSegs(s, segs, 8);
  if (ns == 0 || ns > 8) return false;
  for (int t = 0; t < 2; t++) {                   // 只收 48 / 30 两档，22 px 太碎
    const Fnt& f = *QTIER[t].f;
    int n = 0; bool ok = true;
    for (int i = 0; i < ns && ok; i++) {
      if (!textAllGlyphs(segs[i], f)) { ok = false; break; }
      if (inkW(segs[i], f) <= 700) { if (n >= 6) { ok = false; break; } n++; continue; }
      char tmp[6][64];
      int k = wrapInk(segs[i], tmp, 6 - n, 700, f);
      if (k <= 0) { ok = false; break; }
      n += k;
    }
    if (ok && n > 0 && (n - 1) * QTIER[t].lh + (int)f.px <= 456 - 84) return true;
  }
  return false;
}

// 版式：先量每句的墨迹宽度，48 装不下就换 30，再换 22；每行按真实墨迹盒水平居中并夹在 24..776，
// 再长的句子也不会被画布右边裁掉。
void pageDaily(const Env& e)
{
  canvasClear(CW);
  drawHeader(e.now);

  static char segs[8][64];
  int ns = splitSegs(e.quote.c_str(), segs, 8);
  if (ns == 0) return;

  const int maxW = 720;                          // 40..760 的墨迹安全区
  bool hasSrc = false;                           // 有字、而且是这版字库能画出来的字，才占出处那一行
  for (size_t i = 0; i < e.quoteSrc.length() && !hasSrc; i++) {
    unsigned char c = (unsigned char)e.quoteSrc[i];
    if (c == ' ' || c == '\t' || c == '\r' || c == '\n') continue;
    hasSrc = true;
  }
  if (hasSrc && !textAllGlyphs(e.quoteSrc.c_str(), F16)) hasSrc = false;
  const int areaTop = 84;
  const int areaBot = hasSrc ? 428 : 456;

  static char lines[6][64];
  int nl = 0; const Fnt* pf = nullptr; int lh = 0;
  for (int t = 0; t < 3 && !pf; t++) {
    const Fnt& f = *QTIER[t].f;
    int n = 0; bool ok = true;
    for (int i = 0; i < ns && ok; i++) {
      if (!textAllGlyphs(segs[i], f)) { ok = false; break; }
      if (inkW(segs[i], f) <= maxW) {
        if (n >= 6) { ok = false; break; }
        copyUtf8(lines[n++], 64, segs[i]);
      } else {
        char tmp[6][64];
        int k = wrapInk(segs[i], tmp, 6 - n, maxW, f);
        for (int j = 0; j < k; j++) {
          if (n >= 6) { ok = false; break; }
          copyUtf8(lines[n++], 64, tmp[j]);
        }
      }
    }
    if (ok && n > 0 && (n - 1) * QTIER[t].lh + (int)f.px <= areaBot - areaTop) {
      pf = &f; lh = QTIER[t].lh; nl = n;
    }
  }
  if (!pf) {                                     // 极端长句：22 px 硬切，兜底不空屏
    const Fnt& f = *QTIER[2].f;
    nl = 0;
    for (int i = 0; i < ns && nl < 6; i++) {
      char tmp[6][64];
      int k = wrapInk(segs[i], tmp, 6 - nl, maxW, f);
      for (int j = 0; j < k && nl < 6; j++) copyUtf8(lines[nl++], 64, tmp[j]);
    }
    pf = &f; lh = QTIER[2].lh;
  }

  const Fnt& f = *pf;
  Serial.printf("daily: ns=%d nl=%d fs=%d q=[%s] src=[%s]\n", ns, nl, (int)f.px,
                e.quote.c_str(), e.quoteSrc.c_str());

  int total = (nl - 1) * lh + (int)f.px;
  int y = areaTop + ((areaBot - areaTop) - total) / 2;
  {                                              // 用首末行的真实墨迹再垂直校一次
    int bl, bt, br, bb, bl2, bt2, br2, bb2;
    strInk(lines[0], f, 0, y, &bl, &bt, &br, &bb);
    strInk(lines[nl - 1], f, 0, y + (nl - 1) * lh, &bl2, &bt2, &br2, &bb2);
    // strInk 给的是画布坐标，落屏时 setPx 还要再加 gDy；这里一起算进去，否则整块会高 16 px
    int d = ((areaTop + areaBot) / 2) - ((bt + bb2) / 2 + gDy);
    y += d;
    Serial.printf("daily: area=%d..%d y0=%d dy=%d inkTop=%d inkBot=%d\n",
                  areaTop, areaBot, y - d, d, bt + gDy, bb2 + gDy);
  }
  for (int i = 0; i < nl; i++) {
    int bl, bt, br, bb;
    strInk(lines[i], f, 0, 0, &bl, &bt, &br, &bb);
    int x = 400 - (bl + br) / 2;                 // 按墨迹居中
    if (x + bl < 24) x = 24 - bl;                // 再夹一次，保证不出画布
    if (x + br > 776) x = 776 - br;
    drawText(x, y, lines[i], f, CB, 0);
    y += lh;
  }
  if (hasSrc) {                                  // 出处紧跟在正文下面，不甩到屏幕底
    int sy = y + 4;
    if (sy > 448) sy = 448;
    if (sy < 96) sy = 96;
    drawText(400, sy, e.quoteSrc.c_str(), F16, CB, 1);
  }
}

// ---------------------------------------------------------------- global news
static void fitEllipsis(const char* in, char* out, size_t n, int maxW, const Fnt& f)
{
  copyUtf8(out, n, in);
  if (textWidth(out, f) <= maxW) return;
  int len = (int)strlen(out);
  while (len > 3) {
    len--;
    while (len > 0 && ((uint8_t)out[len] & 0xC0) == 0x80) len--;   // 退到完整字符边界
    out[len] = 0;
    char tmp[100];
    copyUtf8(tmp, sizeof(tmp), out);            // 先拷再补省略号，别把半截字带进去
    size_t tl = strlen(tmp);
    if (tl + 3 < sizeof(tmp)) { tmp[tl] = (char)0xE2; tmp[tl + 1] = (char)0x80; tmp[tl + 2] = (char)0xA6; tmp[tl + 3] = 0; }
    if (textWidth(tmp, f) <= maxW) { copyUtf8(out, n, tmp); return; }
  }
}

void pageGlobal(const Env& e)
{
  canvasClear(CW);
  drawHeader(e.now);

  char buf[160];
  snprintf(buf, sizeof(buf), "全球热点 · %s", e.newsSrc);
  drawText(16, 68, buf, F16G, CG);

  if (e.newsN <= 0) {                        // 一条都没抓到：别拿上一次的残留标题配"暂无来源"画出去
    drawText(400, 250, "暂无数据", F30, CB, 1);
    hLine(16, 784, 310, CG, 1);
    return;
  }
  const int n = e.newsN > 9 ? 9 : e.newsN;
  for (int i = 0; i < n; ++i) {
    const int cy = i == 0 ? 100 : 111 + 42 * i;
    snprintf(buf, sizeof(buf), "%02d", i + 1);
    if (!i) bodyBox(23, cy - 16, 40, 32, 5, CB);
    bodyText(43, cy, buf, {19, 1, 0}, 34, BodyCenter, i ? CB : CW);
    const Fnt titleFont = i ? F22 : Fnt{28, 1, 0};
    char title[100];
    fitEllipsis(e.news[i].title, title, sizeof(title), 619, titleFont);
    bodyText(80, cy, title, titleFont, 619);
    if (e.news[i].hm[0]) bodyText(776, cy, e.news[i].hm, {18, 0, 0}, 65, BodyRight);
    if (!i && n > 1) hLine(23, 776, 132 - gDy, CB, 2);
    if ((i == 3 || i == 6) && i + 1 < n) hLine(23, 776, cy + 21 - gDy, CB);
  }
}

// incremental-build timing probe 193318
// probe2 194044
// probe3 194846
// incr probe 211531
