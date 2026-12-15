#pragma once
// Only the filesystem calls made by sdlist75.h. Placed on the host test
// include path, never on Arduino's. A failed read also clears fname.
#include <cstdint>
#include <vector>

enum FRESULT {FR_OK, FR_NO_PATH, FR_NO_FILE, FR_DISK_ERR};
struct FILINFO { char fname[64]; uint64_t fsize; int fattrib; };
struct FF_DIR { int cursor; };
#define FF_MIN_SS 512
#define FF_MAX_SS 4096
using DWORD = uint32_t;
struct FATFS { DWORD n_fatent; uint16_t csize,ssize; };
constexpr int AM_DIR=16;
namespace testFat {
  inline std::vector<FILINFO> entries;
  inline int failAt=-1,closes=0;
  inline FRESULT open=FR_OK,close=FR_OK,stat=FR_OK;
  inline FATFS volume{1000002,64,512};
  inline DWORD freeCount=990000;
  inline FRESULT capacity=FR_OK;
}
inline FRESULT f_getfree(const char*,DWORD* freeClusters,FATFS** fs) {
  *fs=&testFat::volume;
  *freeClusters=testFat::freeCount;
  return testFat::capacity;
}
inline FRESULT f_opendir(FF_DIR* d,const char*) {
  d->cursor=0;
  return testFat::open;
}
inline FRESULT f_readdir(FF_DIR* d,FILINFO* out) {
  *out={};
  if(d->cursor==testFat::failAt)return FR_DISK_ERR;
  if(size_t(d->cursor)<testFat::entries.size())*out=testFat::entries[d->cursor++];
  return FR_OK;
}
inline FRESULT f_closedir(FF_DIR*) {
  ++testFat::closes;
  return testFat::close;
}
inline FRESULT f_stat(const char*,FILINFO* out) {
  if(testFat::stat==FR_OK)*out=testFat::entries.front();
  return testFat::stat;
}
