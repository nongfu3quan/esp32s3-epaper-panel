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
#include "lru75.h"
#include "utf8_75.h"
#include "sdguard75.h"
#include <new>

// ---- 供 ftsystem.c 使用的 PSRAM 分配器（extern C，符号必须与 C 侧一致）
extern "C" void* ft_psram_alloc(long size)
{
  if (size <= 0) return nullptr;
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
  if (size <= 0) { ft_psram_free(block); return nullptr; }
  if (!block) return ft_psram_alloc(size);
  // 小对象当初走的是内部 RAM，这里不能再硬指定 SPIRAM，否则等于强行搬家，
  // PSRAM 紧张时直接返回 NULL 让 FreeType 报内存错。要求"任意可分配区"即可。
  void* p = heap_caps_realloc(block, (size_t)size, MALLOC_CAP_8BIT);
  if (!p) p = heap_caps_realloc(block, (size_t)size, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  return p;
}

// ---- SD 分页缓存：FreeType 每次只读几十字节，直接落 SD 会被 remount 拖死。
// 块号和字体 ID 组合为键，两个字体共用一个缓存。
#define PC_BLOCKS 384          // 1.5 MB 分页缓存（PSRAM 有 6 MB 空闲）：字形在 TTC 里按 gid 聚簇，
                           // 缓存越大，翻页时越少重新落盘
#define PC_SIZE   4096

struct PBlock { uint32_t len; uint8_t data[PC_SIZE]; };
struct FontPages {
  LruIndex<PC_BLOCKS, 512> index;
  PBlock blocks[PC_BLOCKS];
  uint8_t scratch[PC_SIZE];  // 读完才覆盖旧槽，失败不会留下带旧键的半块新数据
};
static FontPages* pages = nullptr;
static File     gFile[2];
static bool     gFileOpen[2] = {false, false};
static bool   (*gSdReboot)() = nullptr;
static void   (*gReadProgress)() = nullptr;
static const char* gFontPath[2] = {nullptr, nullptr};

// 统计：真正落到 SD 的 4 KB 块读次数 / FT 字形加载次数（调优和日志用）
uint32_t gFtSdReads = 0;
uint32_t gFtGlyphLoads = 0;

// Block repeated attempts from glyph lookups until the retry interval or a remount.
static bool gRetryPending = false;
static uint32_t gFailedAt = 0;

// SD.end() 前收掉两个长期开着的文件，下一次缺页才重新开。
void ftCloseSd()
{
  for (int id = 0; id < 2; ++id) {
    if (gFileOpen[id]) gFile[id].close();
    gFileOpen[id] = false;
  }
  if (pages) pages->index.clear();
  gRetryPending = false;
}

static bool loadBlock(int fileId, uint32_t idx, PBlock** out)
{
  if (!pages) {
    void* mem = heap_caps_malloc(sizeof(FontPages), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!mem) return false;
    pages = new(mem) FontPages;
  }
  uint32_t tag = (idx << 1) | (uint32_t)fileId;
  int hit = pages->index.find(tag);
  if (hit >= 0) { *out = &pages->blocks[hit]; return true; }
  SdGuard guard;
  if (!guard.held || !gFontPath[fileId]) return false;
  uint32_t off = idx * PC_SIZE;
  for (int attempt = 0; attempt < 8; attempt++) {
    File& f = gFile[fileId];
    if (!gFileOpen[fileId]) {
      f = SD.open(gFontPath[fileId], FILE_READ);
      gFileOpen[fileId] = (bool)f;
    }
    if (gFileOpen[fileId] && f.seek(off)) {
      size_t size = f.size();
      if (size && off >= size) return false;
      const size_t available = size ? size - off : 0;
      const size_t want = available < PC_SIZE ? available : PC_SIZE;
      size_t total = 0;
      while (total < want) {
        size_t got = f.read(pages->scratch + total, want - total);
        if (!got || got > want - total) break;
        total += got;
      }
      if (want && total == want) {
        ++gFtSdReads;
        if (gReadProgress) gReadProgress();
        PBlock& b = pages->blocks[pages->index.insertMiss(tag)];
        memcpy(b.data, pages->scratch, total);
        b.len = (uint32_t)total;
        *out = &b;
        return true;
      }
    }
    // FAT 读失败后原文件句柄可能持续报错。只重开出错的字体，保留已缓存字形。
    if (gFileOpen[fileId]) { f.close(); gFileOpen[fileId] = false; }
    if (attempt == 3 && gSdReboot) gSdReboot();
    delay(12);
  }
  return false;
}

static bool sdReadSpan(int fileId, uint32_t off, uint8_t* dst, uint32_t len)
{
  while (len) {
    uint32_t idx = off / PC_SIZE, inblk = off % PC_SIZE;
    PBlock* b = nullptr;
    if (!loadBlock(fileId, idx, &b)) return false;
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
static bool          gBold = false;
static PutPixelFn    gPut = nullptr;

void ftSetPutPixel(PutPixelFn fn) { gPut = fn; }
void ftSetSdHooks(bool (*remount)(), void (*progress)())
{
  gSdReboot = remount;
  gReadProgress = progress;
}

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
      gFace[id] = nullptr;
      if (pages) pages->index.clear();
    }
    // 整轮都没开起来：可能是 SD 读坏块（err=85 就是 CFF 头读坏），重挂载再试一次
    if (pass == 0) {
      if (pages) pages->index.clear();
      if (!gSdReboot || !gSdReboot()) break;
    }
  }
  return false;
}

bool ftReady() { return gOk; }

static bool ftInitFailed()
{
  // FT_Done_Library releases faces too, including a bold face opened before the error.
  if (gLib) FT_Done_Library(gLib);
  gLib = nullptr;
  ftCloseSd();
  for (int id = 0; id < 2; ++id) {
    gFace[id] = nullptr;
    gFontPath[id] = nullptr;
  }
  gGrayRender = gBold = false;
  gFailedAt = millis();
  gRetryPending = true;
  return false;
}

bool ftInit()
{
  if (gOk) return true;
  if (gRetryPending && uint32_t(millis() - gFailedAt) < 30000U) return false;
  SdGuard guard;
  if (!guard.held) {
    gFailedAt = millis();
    gRetryPending = true;
    return false;
  }

  gMem.user = nullptr;
  gMem.alloc = memAlloc;
  gMem.free = memFree;
  gMem.realloc = memRealloc;
  if (FT_New_Library(&gMem, &gLib)) { Serial.println("ft: New_Library FAIL"); return ftInitFailed(); }
  FT_Add_Default_Modules(gLib);

  // 先开 Bold：它偶尔要 remount，这时候不能有别的字体句柄开着（remount 会让旧句柄静默失效）
  if (!openFace(1, kFontB, sizeof(kFontB) / sizeof(kFontB[0])))
    Serial.println("ft: bold face missing, fallback to pseudo bold");
  if (!openFace(0, kFontR, sizeof(kFontR) / sizeof(kFontR[0]))) {
    Serial.println("ft: no usable font on /fonts");
    return ftInitFailed();
  }
  gRetryPending = false;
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
// 3000 槽 ≈ 2.0 MB PSRAM：六页轮播全部字形实例约 1500–2000 个，
// 扩到 3000 后预热完基本不再回 SD（原来 2000 槽翻到第二圈还会零星落盘）。
#define GC_N    3000
#define GC_MAXW 72
#define GC_MAXH 72
#define GC_STR  ((GC_MAXW + 7) / 8)

struct GC {
  uint8_t  w, h;
  int16_t  adv, xoff, ytop;
  uint8_t  bits[GC_MAXH * GC_STR];
};

struct GlyphCache {
  LruIndex<GC_N, 4096> index;
  GC glyphs[GC_N];
};
static GlyphCache* gCache = nullptr;
static bool cacheInit()
{
  if (gCache) return true;
  void* mem = heap_caps_malloc(sizeof(GlyphCache), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  if (!mem) { Serial.println("ft: glyph cache alloc FAIL"); return false; }
  gCache = new(mem) GlyphCache;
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
  gFtGlyphLoads++;
  if (FT_Load_Glyph(f, gid, flags)) {
    // 读盘被打断（WiFi/写卡之后常见）会让整个字悄悄丢掉：重挂 SD + 重开文件再取一次
    Serial.printf("ft: glyph U+%04X px=%d load FAIL -> recover\n", (unsigned)cp, px);
    if (!gSdReboot || !gSdReboot()) return false;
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

// 小字号最多 72 px，Unicode、字号和实际 face 可无损合并为一个 32 位键。
static GC* cacheGet(uint32_t cp, int px, bool bold)
{
  if (px < 1 || px > GC_MAXH || !cacheInit()) return nullptr;
  uint32_t key = (cp << 8) | ((uint32_t)px << 1) | (uint32_t)faceIdx(bold);
  int hit = gCache->index.find(key);
  if (hit >= 0) return &gCache->glyphs[hit];
  if (!loadSlot(cp, px, bold)) return nullptr;
  FT_Face f = gFace[faceIdx(bold)];
  FT_Bitmap* bm = &f->glyph->bitmap;
  GC* lru = &gCache->glyphs[gCache->index.insertMiss(key)];
  lru->adv = (int16_t)(f->glyph->advance.x >> 6);
  lru->xoff = (int16_t)f->glyph->bitmap_left;
  lru->ytop = (int16_t)f->glyph->bitmap_top;
  int w = bm->width, h = bm->rows;
  if (w > GC_MAXW || h > GC_MAXH) { lru->w = lru->h = 0; return lru; }
  memset(lru->bits, 0, (size_t)h * GC_STR);
  lru->w = (uint8_t)w;
  lru->h = (uint8_t)h;
  for (int r = 0; r < h; r++)
    for (int c = 0; c < w; c++)
      if (inkAt(bm, r, c)) lru->bits[r * GC_STR + (c >> 3)] |= (0x80 >> (c & 7));
  return lru;
}

// ---- 大字号字形缓存（px > GC_MAXH）
// 倒计时页的 232 / 122 px 数字以前不进任何缓存：每帧 textWidth 一次、ftDraw 一次，
// 每个字至少两次 FT_Load_Glyph，而每次加载都要从 SD 读 CFF 字形程序。
// 11 个字形（0-9 + 天）× 两三档字号，24 槽够用，占 PSRAM 约 210 KB。
#define BC_N     24
#define BC_MAXW  264
#define BC_MAXH  264
#define BC_STR   ((BC_MAXW + 7) / 8)

struct BC {
  uint32_t cp;
  uint16_t px;
  uint8_t  bold;
  uint16_t w, h;
  int16_t  adv, xoff, ytop;
  uint32_t used;
  uint8_t  bits[BC_MAXH * BC_STR];
};

static BC*      gBig = nullptr;
static uint32_t gBigTick = 0;

static BC* bigGet(uint32_t cp, int px, bool bold)
{
  if (px > 254) return nullptr;                     // px 存在 uint16，超了不进缓存
  if (!gBig) {
    gBig = (BC*)heap_caps_malloc(sizeof(BC) * BC_N, MALLOC_CAP_SPIRAM);
    if (!gBig) return nullptr;
    memset(gBig, 0, sizeof(BC) * BC_N);
  }
  uint8_t b = (uint8_t)(bold && gBold ? 1 : 0);
  BC* lru = &gBig[0];
  for (int i = 0; i < BC_N; i++) {
    if (gBig[i].used && gBig[i].cp == cp && gBig[i].px == (uint16_t)px && gBig[i].bold == b) {
      gBig[i].used = ++gBigTick;
      return &gBig[i];
    }
    if (gBig[i].used < lru->used) lru = &gBig[i];
  }
  if (!loadSlot(cp, px, bold)) return nullptr;
  FT_Face f = gFace[faceIdx(bold)];
  FT_Bitmap* bm = &f->glyph->bitmap;
  if ((int)bm->width > BC_MAXW || (int)bm->rows > BC_MAXH) return nullptr;   // 太大，调用方直接画
  lru->cp   = cp;
  lru->px   = (uint16_t)px;
  lru->bold = b;
  lru->adv  = (int16_t)(f->glyph->advance.x >> 6);
  lru->xoff = (int16_t)f->glyph->bitmap_left;
  lru->ytop = (int16_t)f->glyph->bitmap_top;
  lru->w    = (uint16_t)bm->width;
  lru->h    = (uint16_t)bm->rows;
  lru->used = ++gBigTick;
  memset(lru->bits, 0, sizeof(lru->bits));
  for (int r = 0; r < lru->h; r++)
    for (int c = 0; c < lru->w; c++)
      if (inkAt(bm, r, c)) lru->bits[r * BC_STR + (c >> 3)] |= (0x80 >> (c & 7));
  return lru;
}

static int advOf(uint32_t cp, int px, bool bold)
{
  // 走字形缓存：一个字符串的 textWidth 会把字先烤进 GC，后面 ftDraw 直接命中，
  // 不再每个字重新 FT_Load_Glyph（那就是每次排版 3 倍的 SD 读）
  if (px <= GC_MAXH) {
    GC* gc = cacheGet(cp, px, bold);
    if (gc && gc->adv) return gc->adv;
  } else {
    BC* bc = bigGet(cp, px, bold);
    if (bc && bc->adv) return bc->adv;
  }
  FT_Face f = gFace[faceIdx(bold)];
  if (!f) return px;
  if (FT_Set_Pixel_Sizes(f, 0, (FT_UInt)px)) return px;
  FT_UInt gid = FT_Get_Char_Index(f, cp);
  if (!gid) return px;
  gFtGlyphLoads++;
  FT_Load_Glyph(f, gid, FT_LOAD_TARGET_MONO | FT_LOAD_NO_HINTING | FT_LOAD_NO_BITMAP);
  return (int)(f->glyph->advance.x >> 6);
}

int ftTextWidth(const char* s, int px, bool bold)
{
  if (!ftInit()) return 0;
  int w = 0;
  const char* p = s;
  for (;;) {
    uint32_t cp = cpDecode(p);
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
  int w = align ? ftTextWidth(s, px, bold) : 0;   // 只有需要对齐时才测量；调用方已经算过就别再算一遍
  if (align == 1) x -= w / 2;
  else if (align == 2) x -= w;

  int pen = x;
  const char* p = s;
  for (;;) {
    uint32_t cp = cpDecode(p);
    if (!cp) break;

    if (px > GC_MAXH) {                            // 大字形：走 BC 缓存，取不到就直接画
      BC* b = bigGet(cp, px, bold);
      if (!b) { pen += advOf(cp, px, bold); continue; }
      for (int r = 0; r < b->h; r++)
        for (int c = 0; c < b->w; c++) {
          if (!(b->bits[r * BC_STR + (c >> 3)] & (0x80 >> (c & 7)))) continue;
          int cx = pen + b->xoff + c;
          int cy = yBase - b->ytop + r;
          if (grey && ((cx ^ cy) & 1)) continue;
          gPut(cx, cy, color);
          if (widen(bold)) gPut(cx + 1, cy, color);
        }
      pen += b->adv;
      continue;
    }

    GC* gc = cacheGet(cp, px, bold);
    int adv = gc ? gc->adv : advOf(cp, px, bold);
    if (gc && gc->w && gc->h) {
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
  int yBase = yTop + 3 + ftCapTop(px, bold);
  int pen = x;
  const char* p = s;
  for (;;) {
    uint32_t cp = cpDecode(p);
    if (!cp) break;
    if (px > GC_MAXH) {                           // 大字形：度量直接来自 BC，不再单独读盘
      BC* b = bigGet(cp, px, bold);
      if (b && b->w && b->h) {
        int l = pen + b->xoff, t = yBase - b->ytop;
        int r = l + b->w,      bt2 = t + b->h;
        if (l < *bl) *bl = l;
        if (r > *br) *br = r;
        if (t < *bt) *bt = t;
        if (bt2 > *bb) *bb = bt2;
        pen += b->adv;
      } else {
        pen += advOf(cp, px, bold);
      }
      continue;
    }
    GC* gc = cacheGet(cp, px, bold);
    if (gc && gc->w && gc->h) {                   // 缓存里已有位图，墨迹盒直接算，不再读盘
      int l = pen + gc->xoff;
      int t = yBase - gc->ytop;
      int r = l + gc->w;
      int b = t + gc->h;
      if (l < *bl) *bl = l;
      if (r > *br) *br = r;
      if (t < *bt) *bt = t;
      if (b > *bb) *bb = b;
    }
    pen += gc ? gc->adv : advOf(cp, px, bold);
  }
}
