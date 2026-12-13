#pragma once
#include <stdint.h>
#include <stdio.h>
#include <string.h>

// 每次只读一个字节。截断的中文或 emoji 在 NUL 处停止。
static inline uint32_t cpDecode(const char*& p)
{
  uint8_t c = (uint8_t)*p;
  if (!c) return 0;
  ++p;
  if (c < 0x80) return c;
  if (c < 0xC2 || c > 0xF4) return 0;
  int count = (c < 0xE0) ? 1 : (c < 0xF0 ? 2 : 3);
  uint32_t cp = c & (0x3F >> count);
  for (int i = 0; i < count; i++) {
    uint8_t b = (uint8_t)*p;
    if ((b & 0xC0) != 0x80) return 0;
    cp = (cp << 6) | (b & 0x3F);
    ++p;
  }
  if ((count == 2 && cp < 0x800) || (count == 3 && cp < 0x10000) ||
      (cp >= 0xD800 && cp <= 0xDFFF) || cp > 0x10FFFF) return 0;
  return cp;
}

// snprintf cuts on a byte boundary, which can leave half a Chinese character at
// the end. Trim the tail back to the last complete UTF-8 sequence.
static inline void utf8FixTail(char* s)
{
  size_t n = strlen(s);
  while (n > 0 && ((uint8_t)s[n - 1] & 0xC0) == 0x80) n--;
  if (n == 0) return;
  uint8_t c = (uint8_t)s[n - 1];
  int need = 1;
  if ((c & 0xE0) == 0xC0) need = 2;
  else if ((c & 0xF0) == 0xE0) need = 3;
  else if ((c & 0xF8) == 0xF0) need = 4;
  int have = 1;
  for (const char* p = s + n; *p && have < need; p++) have++;
  if (have < need) s[n - 1] = 0;
}

static inline void copyUtf8(char* dst, size_t n, const char* src)
{
  snprintf(dst, n, "%s", src);
  utf8FixTail(dst);
}
