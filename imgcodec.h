// 上传、图库缩略图和上屏共用 BMP 校验、解码和量化。纯 C++，可在主机测试。
#pragma once
#include <stdint.h>
#include <string.h>
#include <math.h>

struct BmpInfo {
  bool ok = false;
  uint32_t off = 0, palette = 0;
  uint16_t colors = 0, bpp = 0;
  int32_t w = 0, h = 0;
  uint32_t rowB = 0;  // 含行尾对齐
};

static inline uint32_t bmpU32(const uint8_t* p)
{
  return uint32_t(p[0]) | uint32_t(p[1]) << 8 | uint32_t(p[2]) << 16 | uint32_t(p[3]) << 24;
}

// h 至少指向前 54 字节。fileSize 是实际文件长度，不能信任文件头声明。
static inline BmpInfo bmpParse(const uint8_t* h, size_t fileSize, int width, int height,
                               bool exact = false)
{
  BmpInfo b;
  if (!h || fileSize < 54 || h[0] != 'B' || h[1] != 'M' || width <= 0 || height <= 0) return b;
  const uint32_t declared = bmpU32(h + 2), dib = bmpU32(h + 14);
  b.off = bmpU32(h + 10);
  b.w = (int32_t)bmpU32(h + 18);
  b.h = (int32_t)bmpU32(h + 22);
  b.bpp = h[28] | uint16_t(h[29]) << 8;
  if (b.w != width || (b.h != height && b.h != -height) || (b.bpp != 8 && b.bpp != 24) ||
      h[26] != 1 || h[27] != 0 || bmpU32(h + 30) != 0 ||
      dib < 40 || dib > fileSize - 14 || b.off > fileSize || b.off < 14ULL + dib) return b;
  if (b.bpp == 8) {
    const uint32_t count = bmpU32(h + 46);
    if (count > 256) return b;
    b.colors = count ? (uint16_t)count : 256;
    b.palette = 14 + dib;
    if (b.off - b.palette < b.colors * 4U) return b;
  }
  uint64_t stride = (uint64_t(width) * (b.bpp / 8) + 3) & ~uint64_t(3);
  if (stride > UINT32_MAX || stride * height > fileSize - b.off) return b;
  b.rowB = (uint32_t)stride;
  if (exact && (declared != fileSize || stride * height != fileSize - b.off)) return b;
  b.ok = true;
  return b;
}

static inline uint8_t bmpLuma(uint8_t b, uint8_t g, uint8_t r)
{
  return (uint8_t)(((uint32_t)r * 30 + (uint32_t)g * 59 + (uint32_t)b * 11) / 100);
}

// 直方图 → (nlv+1) 级映射表：2% 分位当黑、99% 分位当白，双端拉伸后按 ref 的 nlv 个中点分档。
// 表里值是 0..nlv（nlv = 纸白，不驱动），和 PC 端 photo_gray20.py 一字不差。
// shadow > 1 时只压暗部（L<0.5 段加 gamma），中点和高光不动——PC 端同名参数同一公式。
// IMG_PAPER_MATCH=1 时先做 L = ref[0]+(ref[nlv]-ref[0])*L 再分档（B 版），0 为旧的 A 版。
static void bmpLevelLut(const uint32_t* hist, uint32_t total, const float* ref, int nlv,
                        float shadow, uint8_t* out256)
{
  uint8_t lo8 = 0, hi8 = 255;
  if (total) {
    uint32_t c2 = total * 2 / 100, c99 = total * 99 / 100, acc = 0;
    bool gotLo = false;
    for (int v = 0; v < 256; v++) {
      acc += hist[v];
      if (!gotLo && acc >= c2) { lo8 = (uint8_t)v; gotLo = true; }
      if (acc >= c99) { hi8 = (uint8_t)v; break; }
    }
    if (hi8 <= lo8) { lo8 = 0; hi8 = 255; }
  }
  float cuts[32];
  for (int i = 0; i < nlv; i++) cuts[i] = (ref[i] + ref[i + 1]) * 0.5f;
  for (int v = 0; v < 256; v++) {
    float L = ((float)v - (float)lo8) / (float)(hi8 - lo8);
    if (L < 0) L = 0;
    if (L > 1) L = 1;
    if (shadow > 1.0f && L < 0.5f) L = 0.5f * powf(L / 0.5f, shadow);
#if IMG_PAPER_MATCH          // B 版：先把 L 摊到面板可达的反射率区间，再按中点分档
    L = ref[0] + (ref[nlv] - ref[0]) * L;
#endif
    int lvl = 0;
    for (int i = 0; i < nlv; i++) if (L >= cuts[i]) lvl = i + 1;
    out256[v] = (uint8_t)lvl;
  }
}

// 写 BMP 头（含 256 阶灰调色板），共 BMP_HDR 字节；像素区由调用方跟在后面填
#define BMP_HDR 1078
static void bmpHeader(uint8_t* b, uint32_t w, uint32_t h, uint32_t pixBytes)
{
  memset(b, 0, BMP_HDR);
  const uint32_t fsz = BMP_HDR + pixBytes;
  b[0] = 'B'; b[1] = 'M';
  b[2] = fsz & 0xFF; b[3] = (fsz >> 8) & 0xFF; b[4] = (fsz >> 16) & 0xFF; b[5] = (fsz >> 24) & 0xFF;
  b[10] = BMP_HDR & 0xFF; b[11] = (BMP_HDR >> 8) & 0xFF;      // 数据偏移（1078 已够小，高字节为 0）
  b[14] = 40;                                                  // BITMAPINFOHEADER
  b[18] = w & 0xFF; b[19] = (w >> 8) & 0xFF; b[20] = (w >> 16) & 0xFF; b[21] = (w >> 24) & 0xFF;
  b[22] = h & 0xFF; b[23] = (h >> 8) & 0xFF; b[24] = (h >> 16) & 0xFF; b[25] = (h >> 24) & 0xFF;
  b[26] = 1;                                                   // planes
  b[28] = 8;                                                   // 8bpp
  b[34] = pixBytes & 0xFF; b[35] = (pixBytes >> 8) & 0xFF;
  b[36] = (pixBytes >> 16) & 0xFF; b[37] = (pixBytes >> 24) & 0xFF;
  b[38] = 0x13; b[39] = 0x0B;                                  // 2835 px/m
  b[42] = 0x13; b[43] = 0x0B;
  b[46] = 0; b[47] = 1;                                        // 256 色调色板
  for (int i = 0; i < 256; i++) {
    b[54 + i * 4]     = (uint8_t)i;
    b[55 + i * 4]     = (uint8_t)i;
    b[56 + i * 4]     = (uint8_t)i;
    b[57 + i * 4]     = 0;
  }
}


// 分段检查读卡预算，失败只重读当前段。限时在两次底层 I/O 之间生效。
// 每段先按当前位置取，出错后由调用者重新打开文件并定位到段首。
template<class Reader, class Expired>
static bool bmpReadSpan(uint32_t off, uint8_t* buf, uint32_t n, Reader read, Expired expired)
{
  while (n) {
    const uint32_t part = n > 4096 ? 4096 : n;
    for (unsigned t = 0; ; ++t) {
      if (expired()) return false;
      if (read(off, buf, part, t)) break;
      if (t == 2) return false;
    }
    off += part;
    buf += part;
    n -= part;
  }
  return true;
}

// readAt(offset, dst, bytes) 负责短读重试。step=1 原图，2 大图，5 缩略图。
// 三者都用所有像素统计直方图，正序 / 倒序 BMP 的采样位置也完全相同。
template<class ReadAt>
static bool bmpDecode(const BmpInfo& b, ReadAt readAt, uint8_t* buf, size_t capacity,
                      uint8_t* out, int step, uint32_t (&hist)[256])
{
  if (!b.ok || !buf || !out || !b.rowB || capacity < b.rowB || step < 1) return false;
  const int height = b.h < 0 ? -b.h : b.h;
  if (b.w % step || height % step) return false;
  uint8_t pal[256];
  if (b.bpp == 8) {
    if (capacity < b.colors * 4U || !readAt(b.palette, buf, b.colors * 4U)) return false;
    for (int i = 0; i < b.colors; ++i) {
      const uint8_t* p = buf + 4 * i;
      pal[i] = bmpLuma(p[0], p[1], p[2]);
    }
  }
  memset(hist, 0, sizeof(hist));
  int chunk = (int)(capacity / b.rowB);
  for (int y = 0; y < height; y += chunk) {
    int count = height - y < chunk ? height - y : chunk;
    if (!readAt(b.off + uint32_t(y) * b.rowB, buf, b.rowB * count)) return false;
    for (int j = 0; j < count; ++j) {
      int sy = b.h < 0 ? y + j : height - 1 - y - j;
      uint8_t* dst = (sy % step == 0) ? out + size_t(sy / step) * (b.w / step) : nullptr;
      const uint8_t* src = buf + size_t(j) * b.rowB;
      int sample = 0;
      for (int x = 0; x < b.w; ++x) {
        uint8_t v;
        if (b.bpp == 8) {
          if (*src >= b.colors) return false;
          v = pal[*src++];
        } else {
          v = bmpLuma(src[0], src[1], src[2]);
          src += 3;
        }
        ++hist[v];
        if (dst && x == sample) { *dst++ = v; sample += step; }
      }
    }
  }
  return true;
}

static inline uint8_t bmpReflect(uint8_t level, const float* ref, int nlv)
{
  return (uint8_t)(ref[level < nlv ? level : nlv] * 255.0f + 0.5f);
}

// 每轮只给旧平面加上本轮退出的像素。首轮旧平面全零，纸白始终不进两个平面。
static inline void bmpInitPlanes(const uint8_t* levels, size_t bytes, uint8_t white,
                                 uint8_t* all, uint8_t* old)
{
  memset(old, 0, bytes);
  for (size_t i = 0; i < bytes; ++i) {
    uint8_t m = 0;
    for (int bit = 0; bit < 8; ++bit)
      m = (uint8_t)((m << 1) | (*levels++ < white));
    all[i] = m;
  }
}

static inline void bmpDropLevel(const uint8_t* levels, size_t bytes, uint8_t drop, uint8_t* old)
{
  for (size_t i = 0; i < bytes; ++i) {
    uint8_t m = 0;
    for (int bit = 0; bit < 8; ++bit)
      m = (uint8_t)((m << 1) | (*levels++ == drop));
    if (m) old[i] |= m;
  }
}
