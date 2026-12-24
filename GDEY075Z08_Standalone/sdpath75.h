#pragma once
#include <initializer_list>
#include <strings.h>
#include "utf8_75.h"

// 管理器只接受卡根目录下的绝对路径。先校验收到的每一段，绝不自动改名或折叠 ..。
namespace card {
constexpr size_t MaxPath = 768, MaxName = 255;
constexpr unsigned PageSize = 24;
enum class Access { Normal, ReadOnly, Private };

inline bool nameOK(const char* name, size_t n) {
  if (!n || n > MaxName || name[0] == ' ' || name[n-1] == ' ' || name[n-1] == '.') return false;
  for (const char* p = name; p < name + n; ) {
    const uint32_t c = cpDecode(p);
    if (p > name+n || c < 32 || c == 127 || (c < 128 && strchr("/\\:*?\"<>|", c))) return false;
  }
  return true;
}

inline bool pathOK(const char* path, size_t length) {
  if (!path || !length || length > MaxPath || path[0] != '/' || strlen(path) != length) return false;
  if (length == 1) return true;
  for (const char* p = path+1;;) {
    const char* end = strchr(p, '/');
    if (!nameOK(p, end ? size_t(end-p) : strlen(p))) return false;
    if (!end) return true;
    p = end+1;
  }
}

inline bool ends(const char* path, const char* suffix) {
  const size_t n = strlen(path), m = strlen(suffix);
  return n >= m && !strcasecmp(path+n-m, suffix);
}

inline bool inGallery(const char* path) {
  return !strncasecmp(path, "/img/", 5) && !strchr(path+5, '/');
}

inline bool photo(const char* path) {
  return inGallery(path) && ends(path, ".bmp");
}

// 仅允许显式清理保留在根目录的未完成上传。格式与 Upload::begin 完全一致。
inline bool uploadPart(const char* path) {
  if (strncmp(path, "/.epd-upload-", 13)) return false;
  const size_t n = strspn(path+13, "0123456789abcdef");
  return n && n <= 8 && !strcmp(path+13+n, ".part");
}

inline Access accessFor(const char* path) {
  // 配置及其备份含网络凭据。拒绝下载、改名和删除，保护上传临时文件。
  if (!strncasecmp(path, "/config.", 8) || !strncasecmp(path, "/.epd-upload-", 13) ||
      !strcasecmp(path, "/System Volume Information") || !strcasecmp(path, "/$RECYCLE.BIN"))
    return Access::Private;
  // 固件管理的目录可进入，常开的字体、日志和成组写入的缓存可下载。
  for (const char* system : {"/", "/fonts", "/quotes", "/img", "/alm",
      "/fonts/msyh.ttc", "/fonts/msyhbd.ttc", "/fonts/ui.ttc",
      "/boot.log", "/boot.log.1", "/weather.json", "/weather.tmp", "/weather.bak",
      "/alm.txt", "/alm.tmp", "/alm.bak", "/quotes/cache.txt", "/quotes/cache.tmp", "/quotes/cache.bak"})
    if (!strcasecmp(path, system)) return Access::ReadOnly;
  if (inGallery(path) && (ends(path, ".bmp.part") || ends(path, ".bmp.bak"))) return Access::ReadOnly;
  return Access::Normal;
}

inline bool contains(const char* name, const char* query) {
  const size_t n = strlen(query);
  if (!n) return true;
  for (; *name; ++name) if (!strncasecmp(name, query, n)) return true;
  return false;
}
} // namespace card
