#pragma once
#include <stddef.h>
#include <stdint.h>

// 调用者持有 SD 锁。FAT 通常不能直接 rename 覆盖已有文件。
// 临时文件完整写入且关闭后才移动旧文件；若最终改名失败，尽力恢复旧文件。
// 断电留下的 .bak 在下一次启动或写入时恢复，不把不完整的 .tmp 当成有效数据。
template<class FS>
static bool restoreBackup(FS& fs, const char* target, const char* backup)
{
  return fs.exists(target) || !fs.exists(backup) || fs.rename(backup, target);
}

template<class FS>
static bool replaceFile(FS& fs, const char* target, const char* tmp, const char* backup,
                        const uint8_t* bytes, size_t size)
{
  if (!bytes || !size || !restoreBackup(fs, target, backup)) return false;
  if (fs.exists(tmp) && !fs.remove(tmp)) return false;
  auto f = fs.open(tmp, "w");
  if (!f) return false;
  size_t wrote = f.write(bytes, size);
  f.flush();
  bool complete = wrote == size && f.size() == size && !f.getWriteError();
  f.close();
  if (!complete) { fs.remove(tmp); return false; }

  bool hadOld = fs.exists(target);
  if (hadOld && ((fs.exists(backup) && !fs.remove(backup)) || !fs.rename(target, backup))) {
    fs.remove(tmp);
    return false;
  }
  if (!fs.rename(tmp, target)) {
    if (hadOld) fs.rename(backup, target);
    fs.remove(tmp);
    return false;
  }
  if (hadOld) fs.remove(backup);
  return true;
}
