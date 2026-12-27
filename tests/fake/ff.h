#pragma once
// Only the filesystem calls made by sdlist75.h and sdread75.h. Placed on the host test
// include path, never on Arduino's. A failed read also clears fname.
#include <cstdint>
#include <cstring>
#include <vector>

enum FRESULT {FR_OK, FR_NO_PATH, FR_NO_FILE, FR_DISK_ERR};
struct FILINFO { char fname[64]; uint64_t fsize; int fattrib; };
struct FF_DIR { int cursor; };
using UINT = unsigned;
struct FIL { uint32_t pos; };
constexpr int FA_READ=1;
#define FF_MIN_SS 512
#define FF_MAX_SS 4096
using DWORD = uint32_t;
struct FATFS { DWORD n_fatent; uint16_t csize,ssize; };
constexpr int AM_DIR=16;
namespace testFat {
  inline std::vector<FILINFO> entries;
  inline int failAt=-1,closes=0;
  inline int fileCloses=0,seeks=0;
  inline std::vector<uint8_t> data;
  inline bool clipped=false,shortRead=false,failRead=false;
  inline FRESULT open=FR_OK,close=FR_OK,stat=FR_OK;
  inline FATFS volume{1000002,64,512};
  inline DWORD freeCount=990000;
  inline FRESULT capacity=FR_OK;
}
inline FRESULT f_open(FIL* f,const char*,int flags) {
  f->pos=0;
  return flags==FA_READ ? testFat::open : FR_DISK_ERR;
}
inline FRESULT f_close(FIL*) { ++testFat::fileCloses; return FR_OK; }
inline uint32_t f_tell(FIL* f) { return f->pos; }
inline uint32_t f_size(FIL*) { return testFat::data.size(); }
inline FRESULT f_lseek(FIL* f,uint32_t off) {
  ++testFat::seeks;
  f->pos=testFat::clipped ? 0 : off;
  return FR_OK;
}
inline FRESULT f_read(FIL* f,void* dst,UINT n,UINT* got) {
  if (f->pos>f_size(f)) return FR_DISK_ERR;
  *got=n>f_size(f)-f->pos ? f_size(f)-f->pos : n;
  if(testFat::shortRead)*got/=2;
  std::memcpy(dst,testFat::data.data()+f->pos,*got);
  f->pos+=*got;
  return testFat::failRead ? FR_DISK_ERR : FR_OK;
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
