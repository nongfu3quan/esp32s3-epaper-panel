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
static const uint8_t MODE_INFO  = 0;      // 信息轮播：天气…黄历七页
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
  uint8_t  pageMask = 0x7F;         // 信息轮播参与页，bit0..bit6 = 页 0..6（6 = 黄历）
  uint8_t  pSeq[8] = {0,1,2,3,4,5,6,7};  // 轮播顺序：只取其中启用的页，长度 = pSeqN
  uint8_t  pSeqN = 7;
  char  apihz_id[16]  = APIHZ_ID;   // apihz.cn 用户 ID / KEY，空 = 不联网取句
  char  apihz_key[40] = APIHZ_KEY;
  uint8_t payday = 15;              // 每月发薪日（1..28，遇周末提前到周五）
  char  cdName[16] = "";            // 自定义倒计时名称（空 = 用「元旦」）
  char  cdDate[11] = "";            // 自定义倒计时日期 YYYY-MM-DD
  char  imgFix[64]  = "";           // 「固定这张」：落盘，重启还在（空 = 每轮随机）
};

static const uint8_t CFG_PAGES = 7;     // 0..6 是信息页（6 = 黄历），7 是相框图片页

// 把 pSeq 收拾干净：只留启用的页、去重，缺的按自然顺序补到末尾。
// 网页上改勾选 / 拖顺序、老配置文件升级，最后都过这一道。
static inline void cfgSeqFix(Cfg& cfg)
{
  uint8_t out[8]; int n = 0;
  for (int i = 0; i < cfg.pSeqN && i < 8; i++) {
    uint8_t v = cfg.pSeq[i];
    if (v >= CFG_PAGES || !((cfg.pageMask >> v) & 1)) continue;
    bool dup = false;
    for (int k = 0; k < n; k++) if (out[k] == v) dup = true;
    if (!dup) out[n++] = v;
  }
  for (uint8_t v = 0; v < CFG_PAGES && n < 8; v++) {
    if (!((cfg.pageMask >> v) & 1)) continue;
    bool dup = false;
    for (int k = 0; k < n; k++) if (out[k] == v) dup = true;
    if (!dup) out[n++] = v;
  }
  for (int i = 0; i < n; i++) cfg.pSeq[i] = out[i];
  cfg.pSeqN = (uint8_t)n;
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

// 只比较无符号时间差，跨 millis() 回绕仍适用。间隔修改后从新的起点算。
// 起点、间隔与调度器共用。先做无符号减法，再向上取整到秒。
static inline uint32_t remainingSeconds(uint32_t now, uint32_t start, uint32_t seconds)
{
  uint32_t elapsed = (now - start) / 1000U;
  return elapsed >= seconds ? 0U : seconds - elapsed;
}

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
    jump = n;
    snprintf(once, sizeof(once), "%s", image);
  }
  void askRedraw() { redraw = true; }
  bool pending() const { return jump || redraw; }
};
