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
  if (stride * height > UINT32_MAX - b.off || stride * height > fileSize - b.off) return b;
  b.rowB = (uint32_t)stride;
  if (exact && (declared != fileSize || stride * height != fileSize - b.off)) return b;
  b.ok = true;
  return b;
}

static inline uint8_t bmpLuma(uint8_t b, uint8_t g, uint8_t r)
{
  return (uint8_t)(((uint32_t)r * 30 + (uint32_t)g * 59 + (uint32_t)b * 11) / 100);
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
static bool bmpReadSpan(uint32_t off, uint8_t* buf, uint32_t n, Reader read, Expired expired,
                        uint32_t block = 32768)
{
  if (!block || n > UINT32_MAX - off) return false;
  while (n) {
    const uint32_t part = n > block ? block : n;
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
// 正序 / 倒序 BMP 使用相同的原图坐标。
template<class ReadAt>
static bool bmpDecode(const BmpInfo& b, ReadAt readAt, uint8_t* buf, size_t capacity,
                      uint8_t* out, int step)
{
  if (!b.ok || !buf || !out || !b.rowB || capacity < b.rowB || step < 1) return false;
  const int height = b.h < 0 ? -b.h : b.h;
  if (b.w % step || height % step) return false;
  uint8_t pal[256];
  bool identity = true;
  if (b.bpp == 8) {
    if (capacity < b.colors * 4U || !readAt(b.palette, buf, b.colors * 4U)) return false;
    for (int i = 0; i < b.colors; ++i) {
      const uint8_t* p = buf + 4 * i;
      pal[i] = bmpLuma(p[0], p[1], p[2]);
      if (pal[i] != i) identity = false;
    }
  }
  // 小调色板要逐像素校验，包括不参与采样的行。其余 BMP 可跳过整行。
  // 8 位二倍预览的相邻采样行间隔太小，连续读比频繁寻道更划算。
  const bool checkIndices = b.bpp == 8 && b.colors < 256;
  const bool sparse = !checkIndices && (step >= 5 || (step > 1 && b.bpp == 24));
  const int chunk = sparse ? 1 : int(capacity / b.rowB);
  const int advance = sparse ? step : chunk;
  const uint32_t end = b.off + uint32_t(height) * b.rowB;
  for (int y = sparse && b.h > 0 ? step - 1 : 0; y < height; y += advance) {
    const int count = height - y < chunk ? height - y : chunk;
    const uint32_t off = b.off + uint32_t(y) * b.rowB;
    uint32_t skip = 0, length = b.rowB * count;
    if (sparse) {
      // 一次多扇区读覆盖整行，避免行首、行中、行尾分别发 SD 指令。
      // 末行不可读过文件尾，调用方提供的缓冲较小时仍可精确读取一行。
      const uint32_t prefix = off % 512;
      const uint32_t aligned = (prefix + length + 511U) & ~511U;
      if (aligned <= capacity) {
        skip = prefix;
        const uint32_t available = end - (off - skip);
        length = aligned < available ? aligned : available;
      }
    }
    if (!readAt(off - skip, buf, length)) return false;
    for (int j = 0; j < count; ++j) {
      const int sy = b.h < 0 ? y + j : height - 1 - y - j;
      const uint8_t* src = buf + skip + size_t(j) * b.rowB;
      if (checkIndices) {
        for (int x = 0; x < b.w; ++x) if (src[x] >= b.colors) return false;
      }
      if (sy % step) continue;
      uint8_t* dst = out + size_t(sy / step) * (b.w / step);
      if (b.bpp == 24) {
        for (int x = 0; x < b.w; x += step) {
          const uint8_t* p = src + size_t(x) * 3;
          *dst++ = bmpLuma(p[0], p[1], p[2]);
        }
      } else if (identity && step == 1) {
        memcpy(dst, src, b.w);
      } else {
        for (int x = 0; x < b.w; x += step) *dst++ = pal[src[x]];
      }
    }
  }
  return true;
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
