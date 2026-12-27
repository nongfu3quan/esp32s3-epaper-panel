// Exercise the production text reader and thumbnail cache with a bounded PSRAM pool.
#include <algorithm>
#include <cctype>
#include <cassert>
#include <cstdint>
#include <cstdlib>
#include <iostream>
#include <string>
#include <atomic>
#include <map>
#include <vector>
#include "sdread75.h"
struct String : std::string {
  using std::string::string;
  String(std::string s): std::string(s){}
  bool reserve(unsigned n) {std::string::reserve(n);return true;}
  bool concat(const uint8_t* s,unsigned n){ append(reinterpret_cast<const char*>(s),n); return true; }
  bool equalsIgnoreCase(const String& b) const {
    return size()==b.size() && std::equal(begin(),end(),b.begin(),[](unsigned char a,unsigned char c){return std::tolower(a)==std::tolower(c);});
  }
};
constexpr int MALLOC_CAP_SPIRAM=1,MALLOC_CAP_8BIT=2;
constexpr size_t UP_CAP=4096+800*480*3;
static std::atomic<bool> gThumbReset{false};
static std::map<void*,size_t> mem;
static size_t available=0;
static size_t heap_caps_get_free_size(int) {return available;}
static void* heap_caps_malloc(size_t n, int) {
  if(n>available)return nullptr;
  void* p=std::malloc(n);
  assert(p&&mem.count(p)==0);
  mem[p]=n;
  available-=n;
  return p;
}
static void heap_caps_free(void* p){
  assert(mem.count(p));
  available+=mem.at(p);
  mem.erase(p);
  std::free(p);
}
#include "sdpaths.inc"

int main() {
  for (size_t n: {0,1,1023,1024,1025,16400}) {
    testFat::data.assign(n,'a');
    if(n>1024){testFat::data[1023]=0xc2; testFat::data[1024]=0x80;}
    String out;
    assert(sdReadText("text",out,n)&&out.size()==n);
    if(n){
      assert(!memcmp(out.data(),testFat::data.data(),n));
      out.clear();
      assert(!sdReadText("text",out,n-1));
      testFat::shortRead=true;
      assert(!sdReadText("text",out,n));
      testFat::shortRead=false;
      testFat::data.back()=0;
      assert(!sdReadText("text",out,n));
    }
  }
  std::cout<<"PASS text boundaries, split UTF-8, oversize, short read, embedded NUL\n";
  constexpr size_t bytes=16438;
  std::vector<uint8_t> img(bytes,7);
  auto name=[](int i){return String("img"+std::to_string(i)+".bmp");};
  auto put=[&](int i){img[0]=i%251;thCachePut(name(i),img.data(),bytes);};
  put(1);assert(!gThCapacity);
  available=5*1024*1024;
  for(int i=0;i<76;i++)put(i);
  for(int i=0;i<76;i++){int hit=thCacheFind(name(i));assert(hit>=0&&gThCache[hit][0]==i);}
  std::cout<<"PASS 76/76 repeated hits in 5 MiB test pool\n";
  thCacheDrop("IMG73.BMP");
  assert(thCacheFind(name(73))<0);
  put(73);assert(gThCapacity==76);
  for(int i=76;i<120;i++)put(i);
  assert(gThCapacity==96&&thCacheFind(name(23))<0&&thCacheFind(name(24))>=0);
  void* a=allocPhotoBuffer(UP_CAP);
  void* b=allocPhotoBuffer(UP_CAP);
  assert(a&&b&&gThCapacity==96);
  heap_caps_free(a);heap_caps_free(b);
  size_t pressure=available-1000;
  void* fragment=heap_caps_malloc(pressure,1);
  void* photo=allocPhotoBuffer(UP_CAP);assert(photo&&gThCapacity>0&&gThCapacity<96);
  heap_caps_free(photo);
  heap_caps_free(fragment);
  assert(thCacheFind(name(95))<0);
  gThumbReset=true;assert(thCacheFind(name(24))<0);
  for(int i=0;i<160;i++)put(i);
  assert(gThCapacity==96);
  assert(!allocPhotoBuffer(9*1024*1024)&&gThCapacity==0&&mem.empty());
  assert(available==5*1024*1024);
  available=2*UP_CAP+256*1024+3*bytes;
  for(int i=0;i<300;i++)put(i);
  assert(gThCapacity==3&&thCacheFind(name(299))>=0&&thCacheFind(name(296))<0);
  assert(!allocPhotoBuffer(9*1024*1024)&&mem.empty());
  std::cout<<"PASS adaptive thumbnail cache, pressure, release, grow, wrap, invalidation, no leak\n";
}
