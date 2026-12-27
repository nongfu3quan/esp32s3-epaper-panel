#pragma once
#include <ff.h>
#include <memory>
#include <new>
#include <stdint.h>

// 只读路径和 sdWalkDir 共用 SD.begin 挂载的卷。调用者持有 SdGuard。
// 绕过 stdio 的再次缓冲，让 FatFs 直接把多扇区数据送进目标缓冲。
// 此板 FIL 含 4 KiB 扇区缓冲，不能放在 Arduino 的启动任务栈上。
class SdReadFile {
  std::unique_ptr<FIL> file;
public:
  ~SdReadFile() { close(); }
  explicit operator bool() const { return bool(file); }

  bool open(const char* path) {
    close();
    file.reset(new (std::nothrow) FIL{});
    if (file && f_open(file.get(), path, FA_READ) != FR_OK) file.reset();
    return bool(file);
  }

  void close() {
    if (file) {
      f_close(file.get());
      file.reset();
    }
  }

  uint64_t size() const { return file ? f_size(file.get()) : 0; }

  bool seek(uint32_t offset) {
    if (!file || offset > size()) return false;
    if (f_tell(file.get()) == offset) return true;
    return f_lseek(file.get(), offset) == FR_OK && f_tell(file.get()) == offset;
  }

  bool read(uint8_t* dst, uint32_t length) {
    UINT got = 0;
    return file && f_read(file.get(), dst, length, &got) == FR_OK && got == length;
  }
};
