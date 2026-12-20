#pragma once
#include <atomic>
#include <ff.h>
#include "control75.h"

// 全部簇数和空闲簇数必须来自同一次成功的查询。读卡失败时不动上次结果。
static bool sdReadSpace(uint64_t& total, uint64_t& used)
{
  FATFS* fs = nullptr;
  DWORD freeClusters = 0;
  if (f_getfree("0:", &freeClusters, &fs) != FR_OK || !fs ||
      fs->n_fatent <= 2 || !fs->csize || freeClusters > fs->n_fatent - 2) return false;
#if FF_MAX_SS != FF_MIN_SS
  const uint32_t sectorSize = fs->ssize;
#else
  const uint32_t sectorSize = FF_MIN_SS;
#endif
  if (!sectorSize) return false;
  const uint64_t bytes = uint64_t(fs->csize) * sectorSize;
  total = (fs->n_fatent - 2) * bytes;
  used = total - freeClusters * bytes;
  return true;
}

// 本工程唯一的 FatFs 卷是 SD，沿用 SD.begin() 分配的默认卷。调用者持有 SdGuard。
// openNextFile() 在打开某一项失败时也会返回空文件，无法区分中断和正常到达末尾。
// 直接读取目录项就有文件名和长度。仅在完整遍历并关闭成功后，调用者才能发布结果。
template<class Visitor>
static bool sdWalkDir(const char* path, Visitor visit)
{
  FF_DIR dir;
  FRESULT result = f_opendir(&dir, path);
  if (result == FR_NO_PATH || result == FR_NO_FILE) return true; // 空卡上允许目录尚未创建
  if (result != FR_OK) return false;
  FILINFO item;
  while ((result = f_readdir(&dir, &item)) == FR_OK && item.fname[0]) {
    if (!(item.fattrib & AM_DIR)) visit(item.fname, uint64_t(item.fsize));
  }
  return f_closedir(&dir) == FR_OK && result == FR_OK;
}

// 查询失败不能当作“文件不存在”，特别是只允许新建照片的请求。
static bool sdFileInfo(const char* path, bool& exists, uint64_t& size)
{
  FILINFO item;
  const FRESULT result = f_stat(path, &item);
  exists = result == FR_OK;
  size = exists ? uint64_t(item.fsize) : 0;
  return exists || result == FR_NO_FILE || result == FR_NO_PATH;
}

// 所有遍历和失效都由 SdGuard 保护。对外只公布完整的快照。缓存过大或
// PSRAM 紧张时，仍直接从目录中取出所请求的一页，不截断图库。
struct GalleryIndex {
  struct Entry { char name[sizeof(Cfg::imgFix)]; uint64_t size; };
  static constexpr int Capacity = 512, Page = 40;
  static constexpr uint32_t LifetimeMs = 30000;
  Entry* entries = nullptr;
  int count = -1;
  uint64_t bytes = 0;
  uint32_t scannedAt = 0;
  std::atomic<uint32_t> revision{0};

  void changed() { count = -1; ++revision; }

  template<class Emit>
  bool readPage(const char* path, int start, uint32_t now, bool refresh, Emit emit) {
    if (start < 0) start = 0;
    if (!refresh && entries && count >= 0 && count <= Capacity &&
        uint32_t(now - scannedAt) < LifetimeMs) {
      for (int i = start; i < count && i - start < Page; ++i)
        emit(entries[i].name, entries[i].size);
      return true;
    }
    count = -1; // 之后即使只读了一项就中断，也不会用半份数据回答下一次请求。
    int n = 0;
    uint64_t sum = 0;
    bool ok = sdWalkDir(path, [&](const char* name, uint64_t size) {
      if (!validBmpName(name)) return;
      if (entries && n < Capacity) {
        memcpy(entries[n].name, name, strlen(name) + 1);
        entries[n].size = size;
      }
      if (n >= start && n - start < Page) emit(name, size);
      ++n;
      sum += size;
    });
    if (!ok) return false;
    scannedAt = now;
    count = n;
    bytes = sum;
    return true;
  }
};
