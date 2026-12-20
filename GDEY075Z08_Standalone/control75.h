#pragma once
#include <stdint.h>
#include <string.h>
#include <stdio.h>
#include "calendar75.h"

#ifndef APIHZ_ID
#define APIHZ_ID ""
#endif
#ifndef APIHZ_KEY
#define APIHZ_KEY ""
#endif

// 显示模式：两个模式互斥，所以只需要一个字段。
// （以前是 infoOn / imgOn 两个 bool 描述同一件事，还要 cfgPageModeFix() 兜底归一，
//   网页 /api/state 里还得同时发 cast 和 info 两个反相字段。）
static const uint8_t MODE_INFO  = 0;      // 信息轮播：天气、日历黄历、行情、倒计时、金句、热点
static const uint8_t MODE_FRAME = 1;      // 电子相框：SD /img 一张图定格

struct Cfg {
  char  ssid[33] = "YOUR_SSID";
  char  pass[64] = "YOUR_PASSWORD";
  char  city[40] = "秦皇岛";
  float lat = 39.94f;
  float lon = 119.60f;
  uint16_t turn = 180;              // 信息轮播：每页停几秒
  uint8_t  mode = MODE_INFO;        // 显示模式（唯一真相）
  uint32_t imgEvery = 600;          // 相框换图间隔（秒）
  uint8_t  pageMask = 0x3F;         // 6 个信息页，读取时兼容旧黄历位
  uint8_t  pSeq[8] = {0,1,2,3,4,5,6,7};  // 轮播顺序：只取其中启用的页，长度 = pSeqN
  uint8_t  pSeqN = 6;
  char  apihz_id[16]  = APIHZ_ID;   // apihz.cn 用户 ID / KEY，空 = 不联网取句
  char  apihz_key[40] = APIHZ_KEY;
  uint8_t payday = 15;              // 每月发薪日（1..28，遇周末提前到周五）
  char  cdName[16] = "";            // 自定义倒计时名称（空 = 用「元旦」）
  char  cdDate[11] = "";            // 自定义倒计时日期 YYYY-MM-DD
  char  imgFix[64]  = "";           // 「固定这张」：落盘，重启还在（空 = 每轮随机）
};

// The wire format still accepts IDs 0..6. ID 7 stays reserved for the photo frame.
static const uint8_t CFG_PAGES = 7;
static const uint8_t PAGE_CALENDAR = 1;
static const uint8_t LEGACY_ALMANAC = 6;

// Filter disabled IDs before merging the two old slots. Keep the first enabled
// occurrence in display order, then append missing pages once in numeric order.
static inline void cfgSeqFix(Cfg& cfg)
{
  const uint8_t raw = cfg.pageMask & 0x7F;
  uint8_t mask = raw & 0x3F;
  if (raw & (1U << LEGACY_ALMANAC)) mask |= 1U << PAGE_CALENDAR;
  uint8_t out[6], n = 0, seen = 0;
  for (int i = 0; i < cfg.pSeqN && i < 8; ++i) {
    uint8_t v = cfg.pSeq[i];
    if (v >= CFG_PAGES || !(raw & (1U << v))) continue;
    if (v == LEGACY_ALMANAC) v = PAGE_CALENDAR;
    if (seen & (1U << v)) continue;
    out[n++] = v;
    seen |= 1U << v;
  }
  for (uint8_t v = 0; v < 6; ++v)
    if ((mask & ~seen) & (1U << v)) out[n++] = v;
  memcpy(cfg.pSeq, out, n);
  cfg.pSeqN = n;
  cfg.pageMask = mask;
}

static inline uint32_t frameInterval(int64_t seconds)
{
  return seconds < 30 ? 30 : seconds > 86400 ? 86400 : (uint32_t)seconds;
}

static inline void cfgSanitize(Cfg& cfg)
{
  if (cfg.turn < 10) cfg.turn = 10;
  cfg.imgEvery = frameInterval(cfg.imgEvery);
  if ((cfg.pageMask & 0x7F) == 0) cfg.pageMask = 0x7F;   // 全关会卡死在翻页里
  if (cfg.mode > MODE_FRAME) cfg.mode = MODE_INFO;       // 两个都关没有意义，回到信息轮播
  cfg.pageMask &= 0x7F;
  cfgSeqFix(cfg);
}


static inline void cfgSetSequence(Cfg& cfg, const char* p)
{
  cfg.pSeqN = 0;
  while (p && *p && cfg.pSeqN < CFG_PAGES) {
    const char* end = strchr(p, ',');
    if (!end) end = p + strlen(p);
    if (end - p == 1 && *p >= '0' && *p < '0' + CFG_PAGES) {
      uint8_t v = *p - '0';
      if (!memchr(cfg.pSeq, v, cfg.pSeqN)) cfg.pSeq[cfg.pSeqN++] = v;
    }
    p = *end ? end + 1 : end;
  }
  cfgSeqFix(cfg);
}

static inline int firstEnabled(const Cfg& cfg)
{
  return cfg.pSeqN ? cfg.pSeq[0] : 0;
}

static inline int nextEnabled(const Cfg& cfg, int current, bool* wrap)
{
  if (wrap) *wrap = false;
  for (int i = 0; i < cfg.pSeqN; ++i) {
    if (cfg.pSeq[i] != current) continue;
    if (i + 1 < cfg.pSeqN) return cfg.pSeq[i + 1];
    if (wrap) *wrap = cfg.pSeqN > 1;
    break;
  }
  return firstEnabled(cfg);
}

// 起点、间隔与调度器共用。先做无符号减法，再向上取整到秒。
static inline uint32_t remainingSeconds(uint32_t now, uint32_t start, uint32_t seconds)
{
  uint32_t elapsed = (now - start) / 1000U;
  return elapsed >= seconds ? 0U : seconds - elapsed;
}

// 只比较无符号时间差，跨 millis() 回绕仍适用。间隔修改后从新的起点算。
static inline bool frameDue(uint32_t now, uint32_t start, uint32_t seconds)
{
  return uint32_t(now - start) >= seconds * 1000U;
}

static inline bool validCountdown(const char* s)
{
  if (!s || !*s) return true;
  if (strlen(s) != 10) return false;
  for (int i = 0; i < 10; ++i) {
    if (i == 4 || i == 7) { if (s[i] != '-') return false; }
    else if (s[i] < '0' || s[i] > '9') return false;
  }
  int y, m, d;
  if (sscanf(s, "%d-%d-%d", &y, &m, &d) != 3 ||
      y < 2020 || y > 2100 || m < 1 || m > 12 || d < 1) return false;
  return d <= daysInMonth(y, m);
}

static inline bool validBmpName(const char* name)
{
  if (!name) return false;
  size_t n = strlen(name);
  if (n <= 4 || n >= sizeof(Cfg::imgFix)) return false;
  for (size_t i = 0; i < n; ++i)
    if ((uint8_t)name[i] < 32 || strchr("/\\:*?\"<>|", name[i])) return false;
  const char* ext = name + n - 4;
  return ext[0] == '.' && (ext[1] == 'B' || ext[1] == 'b') &&
         (ext[2] == 'M' || ext[2] == 'm') && (ext[3] == 'P' || ext[3] == 'p');
}

// 仅 appTask 操作。后来的跳页覆盖前一次点播，不会写入配置。
struct CmdQ {
  int jump = 0;                      // 1..8，0 表示无请求
  bool redraw = false;
  bool modeFlush = false;
  char once[sizeof(Cfg::imgFix)] = ""; // "" 跟随固定设置，"0" 临时随机
  void askJump(int n, const char* image = "") {
    jump = n == LEGACY_ALMANAC + 1 ? PAGE_CALENDAR + 1 : n;
    snprintf(once, sizeof(once), "%s", image);
  }
  void askRedraw() { redraw = true; }
  bool pending() const { return jump || redraw; }
};
