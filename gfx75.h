// Raster + text for the 800x480 tri-colour panel. Two 48 KB bit planes only:
// glyphs and icons live in PROGMEM and are punched straight into the frame.
#pragma once
#include <math.h>
#include <Arduino.h>
#include <esp_heap_caps.h>


#include "icons75.h"
#include "ft75.h"

// Glyph bitmaps live on the SD card (/fonts/all.bin); everything else (codepoint
// indexes, advances, offsets) stays in flash. Defined in sd75.h.


static const int SCR_W = 800, SCR_H = 480;
static const int ROW_B = SCR_W / 8;              // 100 bytes per row

static uint8_t planeBW[ROW_B * SCR_H];
static uint8_t planeRD[ROW_B * SCR_H];
// 预渲染用的第二块 BW 平面。48 KB 放静态会把内部 DRAM 吃光（appTask 的 40 KB 栈就开不出来），
// 所以放 PSRAM，用完即弃也不回收。
static uint8_t* planeAlt = nullptr;
static uint8_t* gPlane = planeBW;          // 当前绘制目标（默认就是屏幕上那块）

static bool allocAltPlane()
{
  if (planeAlt) return true;
  planeAlt = (uint8_t*)heap_caps_malloc(sizeof(planeBW), MALLOC_CAP_SPIRAM);
  if (!planeAlt) return false;
  memset(planeAlt, 0xFF, sizeof(planeBW));
  return true;
}

enum { CB = 0, CW = 1, CR = 2, CG = 3 };   // black, paper, red, 50% dither grey

// Dry pass: a page can be rendered purely to pull its glyphs into the cache.
// Nothing touches the frame, so the picture on the glass stays intact.
bool gDry = false;

// Whole-canvas vertical shift. The page header draws with -gDy compensation, so
// its text stays where it was while every page body moves up to use the space.
int gDy = -16;

inline void canvasClear(int c)
{
  if (gDry) return;
  memset(gPlane, (c == CW) ? 0xFF : 0x00, sizeof(planeBW));
  if (gPlane == planeBW) memset(planeRD, 0xFF, sizeof(planeRD));   // inverted on write -> no red
}

static inline void setPx(int x, int y, int c)
{
  if (gDry) return;
  y += gDy;
  if ((unsigned)x >= (unsigned)SCR_W || (unsigned)y >= (unsigned)SCR_H) return;
  size_t i = (size_t)y * ROW_B + (x >> 3);
  uint8_t m = 0x80 >> (x & 7);
  uint8_t* pb = gPlane;
  const bool onScreen = (pb == planeBW);        // 红色平面只跟屏幕那块同步
  if (c == CB)       { pb[i] &= ~m; if (onScreen) planeRD[i] &= ~m; }
  else if (c == CW)  { pb[i] |=  m; if (onScreen) planeRD[i] &= ~m; }
  else if (c == CG)  { pb[i] &= ~m; }   // PC threshold (th=195) printed grey as solid ink
  else               { pb[i] &= ~m; if (onScreen) planeRD[i] |=  m; }
}

void fillRect(int x, int y, int w, int h, int c)
{
  for (int j = 0; j < h; j++)
    for (int i = 0; i < w; i++) setPx(x + i, y + j, c);
}

void hLine(int x0, int x1, int y, int c, int t = 1)
{
  for (int k = 0; k < t; k++)
    for (int x = x0; x <= x1; x++) setPx(x, y + k, c);
}

void vLine(int x, int y0, int y1, int c, int t = 1)
{
  for (int k = 0; k < t; k++)
    for (int y = y0; y <= y1; y++) setPx(x + k, y, c);
}

void lineSeg(int x0, int y0, int x1, int y1, int c, int t = 1)
{
  int dx = abs(x1 - x0), dy = -abs(y1 - y0);
  int sx = x0 < x1 ? 1 : -1, sy = y0 < y1 ? 1 : -1, err = dx + dy;
  for (;;) {
    if (t <= 1) setPx(x0, y0, c);
    else fillRect(x0 - t / 2, y0 - t / 2, t, t, c);
    if (x0 == x1 && y0 == y1) break;
    int e2 = 2 * err;
    if (e2 >= dy) { err += dy; x0 += sx; }
    if (e2 <= dx) { err += dx; y0 += sy; }
    if (x0 < -50 || x0 > SCR_W + 50) break;
  }
}

void disc(int cx, int cy, int r, int c)
{
  for (int y = -r; y <= r; y++)
    for (int x = -r; x <= r; x++)
      if (x * x + y * y <= r * r) setPx(cx + x, cy + y, c);
}

// Ring (annulus): used for the big weather degree mark, whose font glyph is
// only a tiny dot at any size.
void ring(int cx, int cy, int ro, int ri, int c)
{
  int ro2 = ro * ro, ri2 = ri * ri;
  for (int y = -ro; y <= ro; y++)
    for (int x = -ro; x <= ro; x++) {
      int d = x * x + y * y;
      if (d <= ro2 && d >= ri2) setPx(cx + x, cy + y, c);
    }
}

void roundRect(int x, int y, int w, int h, int r, int c)
{
  if (r * 2 > h) r = h / 2;
  if (r * 2 > w) r = w / 2;
  for (int j = 0; j < h; j++) {
    int dy = (j < r) ? r - 1 - j : (j >= h - r) ? j - (h - r) : -1;
    int dx = r;
    if (dy >= 0) {
      int v = r * r - dy * dy;
      dx = (int)(sqrt((double)(v > 0 ? v : 0)));
    }
    fillRect(x + r - dx, y + j, w - 2 * (r - dx), 1, c);
  }
}

// Icons are baked at two sizes; cx/cy is the centre like Image.paste.
void pasteIcon(const char* name, int cx, int cy, int size)
{
  const bool big = (size > 100);
  const char* const* names = big ? icons226_name : icons66_name;
  const uint16_t n = big ? icons226_n : icons66_n;
  const uint8_t* bm = big ? icons226_bm : icons66_bm;
  int px = big ? icons226_px : icons66_px;
  int stride = big ? icons226_stride : icons66_stride;
  int hit = -1;
  for (uint16_t i = 0; i < n; i++) if (!strcmp(names[i], name)) { hit = (int)i; break; }
  if (hit < 0) return;
  const uint8_t* g = bm + (size_t)hit * stride * px;
  int x0 = cx - px / 2, y0 = cy - px / 2;
  for (int r = 0; r < px; r++)
    for (int cbyte = 0; cbyte < stride; cbyte++) {
      uint8_t v = pgm_read_byte(g + r * stride + cbyte);
      if (!v) continue;
      for (int bit = 0; bit < 8; bit++)
        if (v & (0x80 >> bit)) {
          int xx = cbyte * 8 + bit;
          if (xx < px) setPx(x0 + xx, y0 + r, CB);
        }
    }
}

// --------------------------------------------------------------------------


// ---------------------------------------------------------------- text (FreeType)
// ---------------------------------------------------------------- text (FreeType)
// 字号只保留 8 档：14 / 16 / 20 / 22 / 30 / 48 / 122 / 232，正文用思源黑体（SD 卡上 Regular+Bold 两份）。
struct Fnt { uint8_t px; uint8_t bold; uint8_t grey; };

static const Fnt F12   = {14, 0, 0};
static const Fnt F14   = {14, 0, 0};
static const Fnt F15   = {16, 0, 0};
static const Fnt F15G  = {16, 0, 1};
static const Fnt F16   = {16, 0, 0};
static const Fnt F16G  = {16, 0, 1};
static const Fnt F20   = {20, 0, 0};
static const Fnt F20G  = {20, 0, 1};
static const Fnt G21   = {20, 0, 0};
static const Fnt F22   = {22, 0, 0};
static const Fnt F22G  = {22, 0, 1};
static const Fnt F22DG = {22, 1, 1};
static const Fnt F24B  = {22, 1, 0};
static const Fnt F26B  = {22, 1, 0};
static const Fnt F26S  = {22, 1, 0};
static const Fnt F28B  = {30, 1, 0};
static const Fnt F30   = {30, 0, 0};
static const Fnt F30B  = {30, 1, 0};
static const Fnt F30G  = {30, 0, 1};
static const Fnt F34   = {30, 0, 0};
static const Fnt F34B  = {30, 1, 0};
static const Fnt F38B  = {30, 1, 0};
static const Fnt F48   = {48, 0, 0};
static const Fnt F48B  = {48, 1, 0};
static const Fnt F48G  = {48, 0, 1};
static const Fnt F52   = {48, 0, 0};
static const Fnt F56   = {48, 0, 0};
static const Fnt F64   = {48, 0, 0};
static const Fnt L15B  = {16, 1, 0};
static const Fnt L15BG = {16, 1, 1};
static const Fnt N46   = {48, 1, 0};
static const Fnt N54   = {48, 1, 0};
static const Fnt N58   = {48, 1, 0};
static const Fnt N76   = {48, 1, 0};
static const Fnt N122  = {122, 1, 0};
static const Fnt N160  = {122, 1, 0};
static const Fnt N232  = {232, 1, 0};

static uint32_t cpDecode(const char*& p)
{
  uint8_t c = (uint8_t)*p++;
  if (!c) return 0;
  if (c < 0x80) return c;
  if ((c & 0xE0) == 0xC0) { uint32_t v = c & 0x1F; v = (v << 6) | ((uint8_t)*p++ & 0x3F); return v; }
  if ((c & 0xF0) == 0xE0) { uint32_t v = c & 0x0F; v = (v << 6) | ((uint8_t)*p++ & 0x3F); v = (v << 6) | ((uint8_t)*p++ & 0x3F); return v; }
  uint32_t v = c & 0x07;
  for (int i = 0; i < 3; i++) v = (v << 6) | ((uint8_t)*p++ & 0x3F);
  return v;
}

bool hasGlyph(const Fnt& f, uint32_t cp)
{
  if (cp < 0x20) return true;
  return ftHasGlyph(cp);
}

bool textAllGlyphs(const char* s, const Fnt& f)
{
  const char* p = s;
  for (;;) {
    uint32_t cp = cpDecode(p);
    if (!cp) break;
    if (cp <= 0x20) continue;
    if (!ftHasGlyph(cp)) return false;
  }
  return true;
}

int textWidth(const char* s, const Fnt& f) { return ftTextWidth(s, f.px, f.bold != 0); }

// y 是文字框顶（与原位图字同一约定）：基线 = 框顶 + 3 + capTop
int drawText(int x, int y, const char* s, const Fnt& f, int color, int align = 0)
{
  int w = ftTextWidth(s, f.px, f.bold != 0);
  if (align == 1) x -= w / 2;
  else if (align == 2) x -= w;
  ftDraw(x, y + 3 + ftCapTop(f.px, f.bold != 0), s, f.px, color, 0, f.bold != 0,
         f.grey != 0 && f.px >= 22);      // 20 px 以下的"灰"改用实心，棋盘抖动会把细笔画打碎
  return w;
}

void strInk(const char* s, const Fnt& f, int x, int y, int* bl, int* bt, int* br, int* bb)
{
  ftInkBox(s, f.px, x, y, bl, bt, br, bb, f.bold != 0);
}




