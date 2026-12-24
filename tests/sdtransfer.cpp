// Exercise the actual streaming and commit code with a single in-memory temporary file.
// Inject the paired disk error + invalid handle seen during Wi-Fi uploads on the board.
#include <algorithm>
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <memory>
#include <string>
#include <vector>
#include "sdpath75.h"
#include "imgcodec.h"

namespace card {
using String = std::string;
using UINT = unsigned;
using BYTE = uint8_t;
enum FRESULT { FR_OK, FR_DISK_ERR, FR_INVALID_OBJECT, FR_NO_FILE };
enum { FA_READ = 1, FA_WRITE = 2, FA_OPEN_EXISTING = 0, IMG_W = 800, IMG_H = 480 };
struct FIL { size_t pos = 0; bool invalid = false; BYTE mode = 0; };
struct FILINFO { size_t fsize; };
struct SdGuard { bool held=true; explicit SdGuard(unsigned=0) {} };
struct { void printf(const char*,...) {} } Serial;
static bool sdOk=true;
static uint32_t gSdMountId=0;
static uint32_t millis(){return 0;}
static void delay(unsigned){}
static bool fresh(){return true;}
static int result(FRESULT r){return r==FR_OK?200:503;}
static void invalidate(const String&){}
static uint32_t esp_crc32_le(uint32_t crc,const uint8_t* p,size_t n){
  crc=~crc;
  while(n--){
    crc^=*p++;
    for(int i=0;i<8;++i)crc=(crc>>1)^((crc&1)?0xedb88320u:0u);
  }
  return ~crc;
}

struct Disk {
  std::vector<uint8_t> data;
  unsigned writes=0,failedClose=0,readRetries=0;
  bool failOnce=false,failAll=false,shortRead=false,corrupt=false,exists=false;
  bool published=false,removed=false,silentOnce=false;
} disk;
static FRESULT f_open(FIL* f,const char* name,BYTE mode){
  assert(String(name)=="/temp");
  *f={};f->mode=mode;
  return FR_OK;
}
static FRESULT f_close(FIL* f){
  if(f->invalid){++disk.failedClose;return FR_INVALID_OBJECT;}
  return FR_OK;
}
static size_t f_size(FIL*){return disk.data.size();}
static size_t f_tell(FIL* f){return f->pos;}
static FRESULT f_lseek(FIL* f,size_t pos){
  if(pos>disk.data.size())disk.data.resize(pos,0x55);
  f->pos=pos;
  return FR_OK;
}
static FRESULT f_sync(FIL*){return FR_OK;}
static FRESULT f_stat(const char*,FILINFO* info){info->fsize=disk.data.size();return FR_OK;}
static FRESULT f_write(FIL* f,const uint8_t* src,UINT n,UINT* written){
  assert((f->mode&FA_WRITE) && !f->invalid && f->pos+n<=disk.data.size());
  ++disk.writes;
  if(disk.failAll||(disk.failOnce&&f->pos==212992)){
    disk.failOnce=false;
    // Simulate an interrupted multi-sector write with an uncertain end offset.
    *written=std::min(17u,n);
    std::fill_n(disk.data.data()+f->pos,*written,0xab);
    f->pos+=*written;
    f->invalid=true;
    return FR_DISK_ERR;
  }
  std::copy_n(src,n,disk.data.data()+f->pos);
  if(disk.silentOnce&&f->pos==16384){
    disk.data[f->pos]^=1;
    disk.silentOnce=false;
  }
  f->pos+=n;*written=n;return FR_OK;
}
static FRESULT f_read(FIL* f,uint8_t* dst,UINT n,UINT* read){
  assert((f->mode&FA_READ) && !f->invalid && f->pos+n<=disk.data.size());
  if(disk.shortRead && f->pos==4096){
    disk.shortRead=false;++disk.readRetries;n/=2;
  }
  std::copy_n(disk.data.data()+f->pos,n,dst);
  if(disk.corrupt && n && f->mode==FA_READ)dst[0]^=1;
  f->pos+=n;*read=n;return FR_OK;
}
static int checkDestination(const String&,bool){return disk.exists?409:200;}
static FRESULT f_rename(const char* temp,const char*){
  assert(String(temp)=="/temp"&&!disk.exists);
  disk.published=true;
  return FR_OK;
}
static FRESULT f_unlink(const char* p){
  assert(String(p)=="/temp"&&!disk.published);
  disk.removed=true;return FR_OK;
}
#include "sdtransfer.inc"

static int send(const std::vector<uint8_t>& bytes,bool bmp=false,size_t missing=0){
  Upload up;
  up.dest=bmp?"/img/new.bmp":"/new.bin";
  up.temp="/temp";
  up.total=bytes.size()+missing;
  assert(up.open(up.temp,FA_READ|FA_WRITE)==200);
  up.owned=true;
  for(size_t at=0;at<bytes.size();){
    const size_t take=std::min<size_t>(1459,bytes.size()-at);
    const int status=up.append(bytes.data()+at,take);
    if(status!=200)return status;
    at+=take;
  }
  return up.commit();
}

static void check(){
  std::vector<uint8_t> data(1024*1024+7);
  for(size_t i=0;i<data.size();++i)data[i]=uint8_t(i*59);
  disk={};disk.failOnce=disk.shortRead=disk.silentOnce=true;
  assert(send(data)==200 && disk.published && !disk.removed && disk.data==data);
  assert(disk.failedClose==1 && disk.readRetries==1 && !disk.silentOnce);
  disk={};disk.failAll=true;
  assert(send(data)==500 && disk.writes<=4 && !disk.published && disk.removed);
  disk={};disk.corrupt=true;
  assert(send(data)==502 && !disk.published && disk.removed);
  disk={};disk.exists=true;
  assert(send(data)==409 && !disk.published && disk.removed);
  disk={};
  assert(send(data,false,1)==400 && !disk.published && disk.removed);
  disk={};
  assert(send({})==200 && disk.data.empty() && disk.published);
  disk={};
  assert(send(data,true)==422 && !disk.published && disk.removed);
  disk={};data.resize(BMP_HDR+IMG_W*IMG_H);
  bmpHeader(data.data(),IMG_W,IMG_H,IMG_W*IMG_H);
  assert(send(data,true)==200 && disk.published && disk.data==data);
}
} // namespace card

int main(){
  card::check();
  puts("PASS: interrupted and silently damaged writes, invalid handles, short reads, CRC, conflicts, empty files and BMP validation");
}
