// FreeType 运行时接入：思源黑体（Regular / Bold 两个文件）放在 SD 卡上，
// 按需分页读取，渲染固定 MONO + 无 hinting，字形走 LRU 缓存，绝不全量载入。

#include <Arduino.h>
#include <SD.h>
#include <esp_heap_caps.h>

#include <ft2build.h>
#include FT_FREETYPE_H
#include FT_MODULE_H
#include FT_SYSTEM_H
#include <freetype/internal/ftstream.h>   // FT_StreamRec / FT_Stream_IoFunc

#include "ft75.h"

// ---- 供 ftsystem.c 使用的 PSRAM 分配器（extern C，符号必须与 C 侧一致）
extern "C" void* ft_psram_alloc(long size)
{
  if (size <= 2048) {                       // CFF 每字几十次小分配，走内部 RAM 快得多
    void* q = malloc((size_t)size);
    if (q) return q;
  }
  void* p = heap_caps_malloc((size_t)size, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  if (!p) p = malloc((size_t)size);
  return p;
}
extern "C" void ft_psram_free(void* block)
{
  if (!block) return;
  heap_caps_free(block);            // 内部 RAM / PSRAM 都由 heap_caps 管，不能混用 free()
}
extern "C" void* ft_psram_realloc(void* block, long size)
{
  if (!block) return ft_psram_alloc(size);
  return heap_caps_realloc(block, (size_t)size, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
}

// ---- SD 分页缓存：FreeType 每次只读几十字节，直接落 SD 会被 remount 拖死。
// tag = faceId * PB_STRIDE + 块号，两个字体文件共用一份缓存不会串味。
#define PC_BLOCKS 128          // 0.5 MB 分页缓存
#define PC_SIZE   4096
#define PB_STRIDE 8192            // 每份字体最多 8192 块（128 MB），足够

struct PBlock { uint32_t tag; uint32_t used; uint32_t len; uint8_t data[PC_SIZE]; };

static PBlock*  pcBlk = nullptr;
static uint32_t pcTick = 0;
static File     gFile[2];
static bool     gFileOpen[2] = {false, false};
static bool   (*gSdReboot)() = nullptr;
static const char* gFontPath[2] = {nullptr, nullptr};

static bool loadBlock(int fileId, uint32_t idx)
{
  if (!pcBlk) {
    pcBlk = (PBlock*)heap_caps_malloc(sizeof(PBlock) * PC_BLOCKS, MALLOC_CAP_SPIRAM);
    if (!pcBlk) return false;
    memset(pcBlk, 0, sizeof(PBlock) * PC_BLOCKS);
  }
  uint32_t tag = (uint32_t)fileId * PB_STRIDE + idx;
  PBlock* lru = &pcBlk[0];
  for (int i = 0; i < PC_BLOCKS; i++) {
    if (pcBlk[i].tag == tag && pcBlk[i].used) { pcBlk[i].used = ++pcTick; return true; }
    if (pcBlk[i].used < lru->used) lru = &pcBlk[i];
  }
  if (!gFileOpen[fileId]) return false;

  uint32_t off = idx * PC_SIZE;
  for (int attempt = 0; attempt < 8; attempt++) {
    if (gFile[fileId].seek(off)) {
      size_t total = 0;
      while (total < PC_SIZE) {
        size_t got = gFile[fileId].read(lru->data + total, PC_SIZE - total);
        if (!got) break;
        total += got;
      }
      if (total > 0) {                     // 文件末尾的短块也算成功
        lru->tag = tag;
        lru->len = (uint32_t)total;
        lru->used = ++pcTick;
        return true;
      }
    }
    delay(3);
  }
  return false;
}

static PBlock* findBlock(int fileId, uint32_t idx)
{
  uint32_t tag = (uint32_t)fileId * PB_STRIDE + idx;
  for (int i = 0; i < PC_BLOCKS; i++)
    if (pcBlk[i].tag == tag && pcBlk[i].used) return &pcBlk[i];
  return nullptr;
}

static bool sdReadSpan(int fileId, uint32_t off, uint8_t* dst, uint32_t len)
{
  while (len) {
    uint32_t idx = off / PC_SIZE, inblk = off % PC_SIZE;
    if (!loadBlock(fileId, idx)) return false;
    PBlock* b = findBlock(fileId, idx);
    if (!b) return false;
    if (inblk >= b->len) return false;                  // 超出文件尾
    uint32_t take = b->len - inblk;
    if (take > len) take = len;
    if (take > PC_SIZE - inblk) take = PC_SIZE - inblk;
    memcpy(dst, b->data + inblk, take);
    dst += take; off += take; len -= take;
  }
  return true;
}

// ---- FreeType 本体
static FT_Library    gLib = nullptr;
static FT_Face       gFace[2] = {nullptr, nullptr};
static FT_MemoryRec_ gMem;
static FT_StreamRec_ gStream[2];
static bool          gOk = false;
static bool          gGrayRender = false;   // CFF(OTF) 不支持 MONO 目标：出灰度再二值化
static bool          gTried = false;
static bool          gBold = false;
static PutPixelFn    gPut = nullptr;

void ftSetPutPixel(PutPixelFn fn) { gPut = fn; }
void ftSetSdReboot(bool (*fn)()) { gSdReboot = fn; }

static void* memAlloc(FT_Memory, long size) { return ft_psram_alloc(size); }
static void  memFree(FT_Memory, void* block) { ft_psram_free(block); }
static void* memRealloc(FT_Memory, long cur, long nw, void* block)
{
  (void)cur;
  return ft_psram_realloc(block, nw);
}

// descriptor 里存 faceId（0=Regular，1=Bold），据此选文件
static unsigned long streamRead(FT_Stream s, unsigned long off, unsigned char* buf, unsigned long cnt)
{
  int id = (int)s->descriptor.value;
  if (id != 0 && id != 1) id = 0;
  if (!sdReadSpan(id, (uint32_t)off, (uint8_t*)buf, (uint32_t)cnt)) return 0;
  return cnt;
}

static void streamClose(FT_Stream) { }

static const char* kFontR[] = {"/fonts/msyh.ttc", "/fonts/ui.ttc"};
static const char* kFontB[] = {"/fonts/msyhbd.ttc"};


static bool openFace(int id, const char* const* names, int n)
{
  for (int pass = 0; pass < 2; pass++) {
    for (int k = 0; k < n; k++) {
      gFile[id] = SD.open(names[k], FILE_READ);
      if (!gFile[id]) continue;
      uint32_t sz = gFile[id].size();
      if (sz < 10000) { gFile[id].close(); continue; }
      gFileOpen[id] = true;
      gFontPath[id] = names[k];

      memset(&gStream[id], 0, sizeof(gStream[id]));
      gStream[id].size = sz;
      gStream[id].read = streamRead;
      gStream[id].close = streamClose;
      gStream[id].memory = &gMem;
      gStream[id].descriptor.value = id;

      FT_Open_Args args;
      memset(&args, 0, sizeof(args));
      args.flags = FT_OPEN_STREAM;
      args.stream = &gStream[id];

      FT_Error err = FT_Open_Face(gLib, &args, 0, &gFace[id]);
      if (!err) {
        if (strstr(names[k], ".otf")) gGrayRender = true;   // CFF：走灰度+阈值更稳
        Serial.printf("ft: [%d] %s %lu KB, faces=%ld\n", id, names[k],
                      (unsigned long)(sz / 1024), (long)gFace[id]->num_faces);
        return true;
      }
      Serial.printf("ft: open %s err=%d%s\n", names[k], (int)err,
                    pass ? "" : " -> sd remount + retry");
      gFile[id].close();
      gFileOpen[id] = false;
    }
    // 整轮都没开起来：可能是 SD 读坏块（err=85 就是 CFF 头读坏），重挂载再试一次
    if (pass == 0) {
      if (pcBlk) for (int i = 0; i < PC_BLOCKS; i++) { pcBlk[i].used = 0; pcBlk[i].tag = 0; }
      if (!gSdReboot || !gSdReboot()) break;
    }
  }
  return false;
}

bool ftInit()
{
  if (gOk) return true;
  if (gTried) return false;
  gTried = true;

  gMem.user = nullptr;
  gMem.alloc = memAlloc;
  gMem.free = memFree;
  gMem.realloc = memRealloc;
  if (FT_New_Library(&gMem, &gLib)) { Serial.println("ft: New_Library FAIL"); return false; }
  FT_Add_Default_Modules(gLib);

  // 先开 Bold：它偶尔要 remount，这时候不能有别的字体句柄开着（remount 会让旧句柄静默失效）
  if (!openFace(1, kFontB, sizeof(kFontB) / sizeof(kFontB[0])))
    Serial.println("ft: bold face missing, fallback to pseudo bold");
  if (!openFace(0, kFontR, sizeof(kFontR) / sizeof(kFontR[0]))) {
    Serial.println("ft: no usable font on /fonts");
    return false;
  }
  gOk = true;
  {
    if (FT_Set_Pixel_Sizes(gFace[0], 0, 16)) gGrayRender = true;
    else if (FT_Load_Glyph(gFace[0], FT_Get_Char_Index(gFace[0], 'H'),
                          FT_LOAD_TARGET_MONO | FT_LOAD_NO_HINTING | FT_LOAD_RENDER)) gGrayRender = true;
    else if (gFace[0]->glyph->bitmap.pixel_mode != FT_PIXEL_MODE_MONO) gGrayRender = true;
    Serial.printf("ft: %s render\n", gGrayRender ? "gray(threshold)" : "mono");
  }
  gBold = gFace[1] != nullptr;
  Serial.printf("ft: psram free %lu KB\n",
                (unsigned long)(heap_caps_get_free_size(MALLOC_CAP_SPIRAM) / 1024));
  return true;
}

// 实际使用的 face 序号：bold 缺失时退回 Regular
static inline int faceIdx(bool bold) { return (bold && gBold) ? 1 : 0; }
static inline bool widen(bool bold) { return bold && !gBold; }   // 无 Bold face 时用 1 px 伪粗

// ---- 字形缓存（1bpp）
#define GC_N    1000
#define GC_MAXW 72
#define GC_MAXH 72
#define GC_STR  ((GC_MAXW + 7) / 8)

struct GC {
  uint32_t cp;
  uint8_t  px;
  uint8_t  w, h;
  uint8_t  bold;
  int16_t  adv, xoff, ytop;
  uint32_t used;
  uint8_t  pinned;
  uint8_t  bits[GC_MAXH * GC_STR];
};

static GC*      gCache = nullptr;
static uint32_t gTick = 0;

static bool cacheInit()
{
  if (gCache) return true;
  gCache = (GC*)heap_caps_malloc(sizeof(GC) * GC_N, MALLOC_CAP_SPIRAM);
  if (!gCache) { Serial.println("ft: glyph cache alloc FAIL"); return false; }
  memset(gCache, 0, sizeof(GC) * GC_N);
  return true;
}

static uint32_t utf8Next(const char*& p)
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

// 字体读盘失败后的自愈：重挂 SD、作废 4 KB 块缓存、重开两个字体文件。
// FT 那边的流对象不动，size 对得上就继续用。
static bool fontRecover()
{
  if (!gSdReboot || !gSdReboot()) return false;
  if (pcBlk) for (int i = 0; i < PC_BLOCKS; i++) { pcBlk[i].used = 0; pcBlk[i].tag = 0; }
  for (int i = 0; i < 2; i++) {
    if (!gFontPath[i]) continue;
    if (gFileOpen[i]) gFile[i].close();
    gFile[i] = SD.open(gFontPath[i], FILE_READ);
    if (!gFile[i]) { gFileOpen[i] = false; Serial.printf("ft: reopen %s FAIL\n", gFontPath[i]); return false; }
    gFileOpen[i] = true;
    uint32_t sz = (uint32_t)gFile[i].size();
    if (sz > 10000) gStream[i].size = sz;
  }
  return true;
}

static bool loadSlot(uint32_t cp, int px, bool bold)
{
  FT_Face f = gFace[faceIdx(bold)];
  if (!f) return false;
  static int lastPx[2] = {-1, -1};
  int fi = faceIdx(bold);
  if (lastPx[fi] != px) {                    // CFF 每换一次字号都要重设尺寸，别每字都调
    if (FT_Set_Pixel_Sizes(f, 0, (FT_UInt)px)) return false;
    lastPx[fi] = px;
  }
  FT_UInt gid = FT_Get_Char_Index(f, cp);
  if (!gid) return false;
  FT_Int32 flags = FT_LOAD_NO_HINTING | FT_LOAD_RENDER | FT_LOAD_NO_BITMAP;
  if (!gGrayRender) flags |= FT_LOAD_TARGET_MONO;
  if (FT_Load_Glyph(f, gid, flags)) {
    // 读盘被打断（WiFi/写卡之后常见）会让整个字悄悄丢掉：重挂 SD + 重开文件再取一次
    Serial.printf("ft: glyph U+%04X px=%d load FAIL -> recover\n", (unsigned)cp, px);
    if (!fontRecover()) return false;
    lastPx[fi] = -1;
    if (FT_Set_Pixel_Sizes(f, 0, (FT_UInt)px)) return false;
    lastPx[fi] = px;
    if (FT_Load_Glyph(f, gid, flags)) { Serial.println("ft: recover FAIL"); return false; }
  }
  uint8_t m = f->glyph->bitmap.pixel_mode;
  return m == FT_PIXEL_MODE_MONO || m == FT_PIXEL_MODE_GRAY;
}

inline bool inkAt(const FT_Bitmap* bm, int r, int c)
{
  if (c >= (int)bm->width) return false;
  if (bm->pixel_mode == FT_PIXEL_MODE_MONO)
    return bm->buffer[r * bm->pitch + (c >> 3)] & (0x80 >> (c & 7));
  return bm->buffer[r * bm->pitch + c] >= 110;       // 阈值略低，保细笔画
}

bool ftHasGlyph(uint32_t cp)
{
  if (!ftInit()) return false;
  return FT_Get_Char_Index(gFace[0], cp) != 0;
}

// 取缓存槽；px 超过上限的大字形返回槽位但 w=h=0，由调用方直接画
static GC* cacheGet(uint32_t cp, int px, bool bold)
{
  if (!cacheInit()) return nullptr;
  uint8_t b = (uint8_t)(bold && gBold ? 1 : 0);
  GC* lru = nullptr;
  GC* oldPin = nullptr;
  for (int i = 0; i < GC_N; i++) {
    if (gCache[i].used && gCache[i].cp == cp && gCache[i].px == (uint8_t)px && gCache[i].bold == b) {
      gCache[i].used = ++gTick;
      return &gCache[i];
    }
    if (!gCache[i].pinned && (!lru || gCache[i].used < lru->used)) lru = &gCache[i];
    if (gCache[i].pinned && (!oldPin || gCache[i].used < oldPin->used)) oldPin = &gCache[i];
  }
  // 槽位全被 pin 住时不能再直接放弃：挑最老的 pin 换掉，否则整页新字全丢
  if (!lru) lru = oldPin;
  if (!lru) return nullptr;

  memset(lru->bits, 0, sizeof(lru->bits));
  if (!loadSlot(cp, px, bold)) { lru->used = 0; lru->cp = 0; return nullptr; }
  FT_Face f = gFace[faceIdx(bold)];
  FT_Bitmap* bm = &f->glyph->bitmap;
  lru->cp = cp;
  lru->px = (uint8_t)px;
  lru->bold = b;
  lru->adv = (int16_t)(f->glyph->advance.x >> 6);
  lru->xoff = (int16_t)f->glyph->bitmap_left;
  lru->ytop = (int16_t)f->glyph->bitmap_top;
  lru->used = ++gTick;
  lru->pinned = (px >= 96) ? 1 : 0;               // 只钉住 122/232 的倒计时大数字；48 号标题不钉，钉满会把新字挤掉
  int w = bm->width, h = bm->rows;
  if (w > GC_MAXW || h > GC_MAXH) { lru->w = lru->h = 0; return lru; }
  lru->w = (uint8_t)w;
  lru->h = (uint8_t)h;
  for (int r = 0; r < h; r++)
    for (int c = 0; c < w; c++)
      if (inkAt(bm, r, c)) lru->bits[r * GC_STR + (c >> 3)] |= (0x80 >> (c & 7));
  return lru;
}

static int advOf(uint32_t cp, int px, bool bold)
{
  FT_Face f = gFace[faceIdx(bold)];
  if (!f) return px;
  if (FT_Set_Pixel_Sizes(f, 0, (FT_UInt)px)) return px;
  FT_UInt gid = FT_Get_Char_Index(f, cp);
  if (!gid) return px;
  FT_Load_Glyph(f, gid, FT_LOAD_TARGET_MONO | FT_LOAD_NO_HINTING | FT_LOAD_NO_BITMAP);
  return (int)(f->glyph->advance.x >> 6);
}

int ftTextWidth(const char* s, int px, bool bold)
{
  if (!ftInit()) return 0;
  int w = 0;
  const char* p = s;
  for (;;) {
    uint32_t cp = utf8Next(p);
    if (!cp) break;
    w += advOf(cp, px, bold);
  }
  return w;
}

int ftCapTop(int px, bool bold)
{
  if (!ftInit()) return px;
  static int memoPx[2] = {-1, -1}, memo[2] = {0, 0};
  int id = faceIdx(bold);
  if (px == memoPx[id]) return memo[id];
  if (!loadSlot('H', px, bold)) return px;
  memoPx[id] = px;
  memo[id] = gFace[id]->glyph->bitmap_top;
  return memo[id];
}

void ftDraw(int x, int yBase, const char* s, int px, int color, int align, bool bold, bool grey)
{
  if (!ftInit() || !gPut) return;
  int w = ftTextWidth(s, px, bold);
  if (align == 1) x -= w / 2;
  else if (align == 2) x -= w;

  FT_Face f = gFace[faceIdx(bold)];
  int pen = x;
  const char* p = s;
  for (;;) {
    uint32_t cp = utf8Next(p);
    if (!cp) break;

    GC* gc = (px <= GC_MAXH) ? cacheGet(cp, px, bold) : nullptr;
    int adv = gc ? gc->adv : advOf(cp, px, bold);
    if (px > GC_MAXH) {                            // 大字形：FT 直接渲，不进缓存
      if (loadSlot(cp, px, bold)) {
        FT_Bitmap* bm = &f->glyph->bitmap;
        int bx = pen + f->glyph->bitmap_left;
        int by = yBase - f->glyph->bitmap_top;
        for (int r = 0; r < (int)bm->rows; r++)
          for (int c = 0; c < (int)bm->width; c++) {
            if (!inkAt(bm, r, c)) continue;
            int cx = bx + c;
            int cy = by + r;
            if (grey && ((cx ^ cy) & 1)) continue;
            gPut(cx, cy, color);
            if (widen(bold)) gPut(cx + 1, cy, color);
          }
      }
    } else if (gc && gc->w && gc->h) {
      GC* g = gc;
      for (int r = 0; r < g->h; r++)
        for (int c = 0; c < g->w; c++) {
          if (!(g->bits[r * GC_STR + (c >> 3)] & (0x80 >> (c & 7)))) continue;
          int cx = pen + g->xoff + c;
          int cy = yBase - g->ytop + r;
          if (grey && ((cx ^ cy) & 1)) continue;
          gPut(cx, cy, color);
          if (widen(bold)) gPut(cx + 1, cy, color);
        }
    }
    pen += adv;
  }
}

void ftInkBox(const char* s, int px, int x, int yTop, int* bl, int* bt, int* br, int* bb, bool bold)
{
  *bl = 32000; *bt = 32000; *br = -32000; *bb = -32000;
  if (!ftInit()) return;
  FT_Face f = gFace[faceIdx(bold)];
  int yBase = yTop + 3 + ftCapTop(px, bold);
  int pen = x;
  const char* p = s;
  for (;;) {
    uint32_t cp = utf8Next(p);
    if (!cp) break;
    if (loadSlot(cp, px, bold)) {
      int l = pen + f->glyph->bitmap_left;
      int t = yBase - f->glyph->bitmap_top;
      int r = l + (int)f->glyph->bitmap.width;
      int b = t + (int)f->glyph->bitmap.rows;
      if (l < *bl) *bl = l;
      if (r > *br) *br = r;
      if (t < *bt) *bt = t;
      if (b > *bb) *bb = b;
    }
    pen += advOf(cp, px, bold);
  }
}
















