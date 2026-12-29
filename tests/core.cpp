// Host regression tests, C++17 + ArduinoJson 7. No device, network or SD access.
#include <algorithm>
#include <array>
#include <cassert>
#include <chrono>
#include <iostream>
#include <map>
#include <random>
#include <string>
#include <vector>
#include <fstream>
#include "serial75.h"
#include "config_json75.h"
#include "imgcodec.h"
#include "levels75.h"
#include "lru75.h"
#include "replace75.h"
#include "sdlist75.h"
#include "sdread75.h"

static void sdReadTests() {
  testFat::data={5,6,7,8,9};
  uint8_t dst[3]{};
  {
    SdReadFile f;
    testFat::open=FR_DISK_ERR;
    assert(!f.open("/test") && !f && !f.seek(0) && !f.read(dst,1) && !f.size());
    testFat::open=FR_OK;
    assert(f.open("/test") && f.size()==5);
    assert(f.seek(0) && f.read(dst,2) && dst[0]==5 && dst[1]==6);
    assert(f.seek(2) && f.read(dst,3) && dst[2]==9 && testFat::seeks==0);
    assert(!f.seek(6) && !f.read(dst,1) && testFat::seeks==0);
    testFat::clipped=true;
    assert(!f.seek(3));
    testFat::clipped=false;
    testFat::shortRead=true;
    assert(f.seek(1) && !f.read(dst,3));
    testFat::shortRead=false;
    testFat::failRead=true;
    assert(f.seek(1) && !f.read(dst,2));
    testFat::failRead=false;
    assert(f.open("/test") && testFat::fileCloses==1 && f.read(dst,3) && dst[2]==7);
    f.close();
    f.close();
    assert(!f && testFat::fileCloses==2 && f.open("/test"));
  }
  assert(testFat::fileCloses==3);
  std::cout<<"PASS: direct FatFs reads, no redundant seeks, clipped seeks, short reads, reopen and close\n";
}

static void readSpanTests() {
  std::array<uint8_t,3*32768+77> buf{};
  const uint32_t start = 1078;
  unsigned calls = 0;
  auto read = [&](uint32_t off, uint8_t* dst, uint32_t len, unsigned retry) {
    ++calls;
    assert(len <= 32768 && dst == buf.data() + off - start);
    if (off == start + 32768 && retry < 2) {
      memset(dst, 0xFF, len / 2);
      return false;
    }
    memset(dst, 1, len);
    return true;
  };
  auto never = [] { return false; };
  assert(bmpReadSpan(start,buf.data(),buf.size(),read,never));
  assert(calls==6 && std::all_of(buf.begin(),buf.end(),[](auto v){return v==1;}));
  calls=0;
  assert(!bmpReadSpan(start,buf.data(),buf.size(),read,[&]{return calls>=2;}));
  assert(calls==2);
  calls=0;
  auto fail=[&](auto offset,auto,auto,unsigned t) {
    assert(offset==start && calls==t);
    ++calls;
    return false;
  };
  assert(!bmpReadSpan(start,buf.data(),buf.size(),fail,never));
  assert(calls==3);
  assert(!bmpReadSpan(start,buf.data(),buf.size(),read,never,0));
  assert(!bmpReadSpan(UINT32_MAX-1,buf.data(),5,read,never));
  calls=0;
  auto slow=[&](auto,auto,auto len,auto) { ++calls; return len<=4096; };
  assert(bmpReadSpan(0,buf.data(),12800,slow,never,4096) && calls==4);
  std::cout<<"PASS: bounded image reads, partial overwrite, retries, deadline and tail\n";
}

static void directoryTests() {
  uint64_t total=0,used=0;
  assert(sdReadSpace(total,used) && total==32768000000ULL && used==327680000);
  testFat::capacity=FR_DISK_ERR;
  assert(!sdReadSpace(total,used));
  testFat::capacity=FR_OK;
  testFat::freeCount=1000001;
  assert(!sdReadSpace(total,used) && total==32768000000ULL && used==327680000);
  testFat::freeCount=0;
  assert(sdReadSpace(total,used) && total==used);
  testFat::freeCount=1000000;
  assert(sdReadSpace(total,used) && !used);
  std::cout<<"PASS: 64-bit SD capacity, invalid and failed snapshots, full and empty card\n";
  testFat::entries={{"a.bmp",385078,0},{"folder",1024,AM_DIR},{"b.bmp",4300000000ULL,0}};
  std::vector<std::string> names;
  uint64_t size=0;
  auto scan=[&] {
    names.clear();size=0;
    return sdWalkDir("/img",[&](const char* name,uint64_t bytes){
      size+=bytes;names.emplace_back(name);
    });
  };
  for(int i=0;i<=3;i++) {
    testFat::failAt=i;
    assert(!scan()&&testFat::closes==i+1);
  }
  testFat::failAt=-1;
  testFat::close=FR_DISK_ERR;assert(!scan());
  testFat::close=FR_OK;assert(scan());
  assert((names==std::vector<std::string>{"a.bmp","b.bmp"})&&size==4300385078ULL);
  testFat::open=FR_NO_PATH;assert(scan()&&names.empty());
  testFat::open=FR_DISK_ERR;assert(!scan()&&testFat::closes==6);
  bool exists=false;
  assert(sdFileInfo("a.bmp",exists,size)&&exists&&size==385078);
  testFat::stat=FR_NO_FILE;assert(sdFileInfo("new.bmp",exists,size)&&!exists&&!size);
  testFat::stat=FR_DISK_ERR;assert(!sdFileInfo("a.bmp",exists,size));
  std::cout<<"PASS: directory completion, truncated and failed SD reads, size and existence checks\n";
}

static void galleryIndexTests() {
  testFat::open=FR_OK;
  testFat::stat=FR_OK;
  testFat::entries={{"config.json",42,0},{"folder.bmp",100,AM_DIR}};
  auto addPhoto=[](int i){
    FILINFO photo{};
    snprintf(photo.fname,sizeof(photo.fname),"%03d.bmp",i);
    photo.fsize=385078;
    testFat::entries.push_back(photo);
  };
  for(int i=0;i<45;++i)addPhoto(i);
  GalleryIndex index;
  std::vector<GalleryIndex::Entry> backing(GalleryIndex::Capacity);
  index.entries=backing.data();
  std::vector<std::string> page;
  auto read=[&](int offset,uint32_t t,bool fresh=false){
    page.clear();
    return index.readPage("/img",offset,t,fresh,[&](const char* n,uint64_t bytes){
      page.emplace_back(n);assert(bytes==385078);
    });
  };
  assert(read(0,0xFFFFFF00)&&page.size()==40&&page.back()=="039.bmp");
  assert(index.count==45&&index.bytes==45ULL*385078);
  const int reads=testFat::closes;
  testFat::failAt=4;
  assert(read(40,100)&&page.size()==5&&page.front()=="040.bmp"&&page.back()=="044.bmp");
  assert(read(45,101)&&page.empty()&&testFat::closes==reads);
  assert(!read(0,102,true)&&index.count<0);
  assert(!read(40,103)); // an interrupted refresh cannot be used for continuation
  testFat::failAt=-1;
  assert(read(0,104)&&index.count==45);
  addPhoto(45);
  assert(read(40,105)&&page.size()==5);
  index.changed();
  assert(index.revision.load()==1);
  assert(read(40,106)&&page.size()==6&&index.count==46);
  testFat::entries.pop_back();
  assert(read(40,106+GalleryIndex::LifetimeMs)&&page.size()==5);
  for(int i=45;i<GalleryIndex::Capacity+3;++i)addPhoto(i);
  index.changed();
  assert(read(GalleryIndex::Capacity,40000)&&page.size()==3);
  assert(index.count==GalleryIndex::Capacity+3);
  assert(read(40,40001)&&page.size()==40&&page.front()=="040.bmp");
  index.entries=nullptr;
  assert(read(GalleryIndex::Capacity,40002)&&page.size()==3);
  testFat::entries.clear();
  assert(read(0,40003)&&page.empty()&&index.count==0&&index.bytes==0);
  std::cout<<"PASS: 40 + 5 pages, cached read, invalidation, wrap, expiry, incomplete scan and large/uncached fallback\n";
}

static void configTests() {
  for (int mask = 0; mask < 256; ++mask) {
    Cfg c;
    c.pageMask = mask;
    cfgSetSequence(c, "6,bad,4,4,1,,5,2,7,3,0");
    cfgSanitize(c);
    unsigned seen = 0;
    int page = firstEnabled(c);
    for (int i = 0; i < c.pSeqN; ++i) {
      assert(page == c.pSeq[i] && page >= 0 && page < 6 && !(seen & (1 << page)));
      seen |= 1 << page;
      bool wrap = false;
      page = nextEnabled(c, page, &wrap);
      assert(wrap == (i + 1 == c.pSeqN && c.pSeqN > 1));
    }
    unsigned normalized = (mask & 63) | ((mask & 64) ? 2 : 0);
    assert(page == firstEnabled(c) && seen == (normalized ? normalized : 63));
    assert(c.pageMask == seen);
    assert(nextEnabled(c, 7, nullptr) == firstEnabled(c));
  }
  for (uint32_t seconds : {30U, 600U, 65535U, 65536U, 86400U}) {
    for (uint32_t start : {0U, 1234U, 0xFFFFFFF0U, 0x80000000U}) {
      uint32_t end = start + seconds * 1000U;
      assert(!frameDue(start, start, seconds));
      assert(remainingSeconds(start,start,seconds)==seconds);
      assert(remainingSeconds(start+999U,start,seconds)==seconds);
      assert(remainingSeconds(start+1000U,start,seconds)==seconds-1);
      assert(remainingSeconds(end-1,start,seconds)==1);
      assert(remainingSeconds(end,start,seconds)==0);
      assert(remainingSeconds(end+1000U,start,seconds)==0);
      assert(!frameDue(end-1, start, seconds));
      assert(frameDue(end, start, seconds));
      assert(frameDue(end+1, start, seconds));
    }
    Cfg c, parsed;
    c.imgEvery = seconds;
    c.mode = MODE_FRAME;
    c.pageMask = 0x52;
    cfgSetSequence(c, "4,6,1");
    strcpy(c.imgFix, "01_1234567890123456789012345678.bmp");
    strcpy(c.cdDate, "2028-02-29");
    strcpy(c.cdName, "活动");
    strcpy(c.ssid, "a\"b\\c &<>");
    JsonDocument doc, out;
    configEncode(c, doc);
    std::string json;
    serializeJson(doc, json);
    assert(!deserializeJson(out, json));
    configDecode(out, parsed);
    assert(parsed.imgEvery == seconds && parsed.mode == MODE_FRAME);
    assert(!strcmp(c.ssid, parsed.ssid) && !strcmp(c.imgFix, parsed.imgFix));
    assert(!strcmp(c.cdName, parsed.cdName) && !strcmp(c.cdDate, parsed.cdDate));
    assert(parsed.pSeqN == 2 && parsed.pSeq[0] == 4 && parsed.pSeq[1] == 1);
    assert(parsed.pageMask == 0x12);
  }
  Cfg c;
  JsonDocument old;
  assert(!deserializeJson(old, R"({"img_on":1,"page_mask":5,"img_every":-1,"payday":100,"cd_date":"2026-02-29","img_fix":"../a.bmp"})"));
  configDecode(old, c);
  assert(c.pageMask == 7 && c.mode == MODE_FRAME && c.imgEvery == 30 && c.payday == 28);
  assert(!*c.cdDate && !*c.imgFix);
  JsonDocument legacy;
  assert(!deserializeJson(legacy, R"({"pmask_v2":1,"page_mask":117,"p_seq":"0,6,2,4,5"})"));
  Cfg migrated;
  configDecode(legacy, migrated);
  const uint8_t order[] = {0,1,2,4,5};
  assert(migrated.pageMask==55 && migrated.pSeqN==5 && !memcmp(migrated.pSeq,order,5));
  migrated.pageMask=0x4b;
  cfgSetSequence(migrated, "3,6,0,1");
  assert(migrated.pSeqN==3 && migrated.pSeq[0]==3 && migrated.pSeq[1]==1 && migrated.pSeq[2]==0);
  CmdQ cmd;
  cmd.askJump(7); assert(cmd.jump==2);
  cmd.askJump(8); assert(cmd.jump==8);
  assert(frameInterval(200000) == 86400);
  assert(validCountdown("2024-02-29") && validCountdown("") && validCountdown("2100-02-28"));
  for (const char* bad : {"2026-02-29","2100-02-29","2026-1-15","2026-04-31","2026-13-01","2026-01-0x"})
    assert(!validCountdown(bad));
  int y, m, d;
  nextPayday(2026, 1, 29, 1, y, m, d); // 2 月 1 日为周日
  assert(y == 2026 && m == 1 && d == 30);
  nextPayday(2026, 1, 31, 1, y, m, d);
  assert(y == 2026 && m == 2 && d == 27);
  nextPayday(2027, 12, 31, 1, y, m, d); // 2028 年 1 月 1 日为周六
  assert(y == 2027 && m == 12 && d == 31);
  for(int year=2024;year<=2035;++year) for(int month=1;month<=12;month++) {
    for(int day=1;day<=daysInMonth(year,month);++day) for(int pay=1;pay<=28;++pay) {
      nextPayday(year,month,day,pay,y,m,d);
      int delta=daysFromCivil(y,m,d)-daysFromCivil(year,month,day);
      assert(delta >= 0 && delta <= 32 && weekdayOf(y,m,d)>=1 && weekdayOf(y,m,d)<=5);
    }
  }
  CmdQ q;
  q.askJump(8, "once.bmp");
  assert(q.pending() && !strcmp(q.once,"once.bmp") && !*c.imgFix);
  q.askJump(1);
  assert(q.jump == 1 && !*q.once);
  assert(validBmpName("华灯'晚.BMP") && validBmpName("a b.bmp"));
  for (const char* bad : {"../a.bmp","a/b.bmp","a\\b.bmp",".bmp","a.jpg","Foo.bmp.part","a\nb.bmp"})
    assert(!validBmpName(bad));
  const char* p = "A中🎵";
  assert(cpDecode(p) == 65 && cpDecode(p) == 0x4E2D && cpDecode(p) == 0x1F3B5 && !cpDecode(p));
  for (const char* bad : {"\xF0", "\xE1", "\xF0\x80", "\xF0\x81\x81", "\xC0\xAF", "\xED\xA0\x80", "\xF4\x90\x80\x80"})
    assert(!cpDecode(bad));
  std::cout << "PASS: configuration round-trip, 256 masks, timers, UTF-8, dates and filenames\n";
}

struct FakeFs {
  std::map<std::string,std::string> files;
  bool shortWrite=false, failRename=false, failRollback=false, flushFail=false;
  struct File {
    FakeFs& fs;
    std::string path;
    operator bool() const {return true;}
    size_t write(const uint8_t* p, size_t n) {
      if (fs.shortWrite && n) --n;
      fs.files[path].assign((const char*)p,n);
      return n;
    }
    void flush() {}
    void close() {}
    size_t size() { return fs.files[path].size(); }
    bool getWriteError() const { return fs.flushFail; }
  };
  bool exists(const char* path) const {return files.count(path);}
  bool remove(const char* path) {return files.erase(path);}
  File open(const char* path, const char*) {files[path]="";return {*this,path};}
  bool rename(const char* from, const char* to) {
    if (!exists(from) || exists(to)) return false;
    if (failRename && !strcmp(from,"tmp")) return false;
    if (failRollback && !strcmp(from,"bak")) return false;
    files[to]=files[from];
    return remove(from);
  }
};
static void writeTests() {
  FakeFs fs;
  auto save=[&] {return replaceFile(fs, "cfg","tmp","bak",(const uint8_t*)"new",3);};
  fs.files["cfg"]="old";
  fs.shortWrite=true;
  assert(!save() && fs.files["cfg"]=="old" && !fs.exists("tmp"));
  fs.shortWrite=false; fs.flushFail=true;
  assert(!save() && fs.files["cfg"]=="old");
  fs.flushFail=false; fs.failRename=true;
  assert(!save() && fs.files["cfg"]=="old" && !fs.exists("tmp"));
  fs.failRollback=true;
  assert(!save() && !fs.exists("cfg") && fs.files["bak"]=="old");
  fs.failRollback=false;
  assert(restoreBackup(fs,"cfg","bak") && fs.files["cfg"]=="old");
  fs.failRename=false;
  assert(save() && fs.files["cfg"]=="new" && fs.files.size()==1);
  std::cout << "PASS: interrupted write, flush, rename, rollback and startup recovery\n";
}

template <int N, int Buckets>
static void cacheTest() {
  LruIndex<N, Buckets> index;
  std::vector<unsigned> order;
  std::array<unsigned,N> actual{};
  std::mt19937 rng(75);
  for(int i=0;i<50000;i++) {
    if (i%19001==0) {index.clear();order.clear();}
    unsigned key=rng()%(N*2);
    int id=index.find(key);
    auto iter=std::find(order.begin(),order.end(),key);
    assert((id>=0)==(iter!=order.end()));
    if(id<0) {
      id=index.insertMiss(key);
      assert(id>=0 && id<N);
      if(order.size()==N) {assert(actual[id]==order.back());order.pop_back();}
      actual[id]=key;
    } else {assert(actual[id]==key);order.erase(iter);}
    order.insert(order.begin(),key);
  }
}
static void cacheBenchmark() {
  cacheTest<1,1>(); cacheTest<11,1>(); cacheTest<384,512>(); cacheTest<3000,4096>();
  std::cout << "PASS: 200000 reference LRU operations with collisions, eviction and reset\n";
  constexpr unsigned count=3000, requests=100000;
  LruIndex<count,4096> index;
  std::array<uint32_t,count> keys{};
  std::mt19937 rng(75);
  for(unsigned i=0; i<count; ++i) {
    keys[i]=((0x4e00U+i)<<8)|44;
    assert(index.insertMiss(keys[i])==int(i));
  }
  std::vector<uint32_t> trace(requests);
  for(auto& k:trace) k=keys[rng()%count];
  using Clock=std::chrono::steady_clock;
  uint64_t expected=0,actual=0;
  auto t0=Clock::now();
  for(auto key:trace) {
    auto it=std::find(keys.begin(),keys.end(),key);
    expected+=it-keys.begin();
  }
  auto t1=Clock::now();
  for(auto key:trace) actual+=index.find(key);
  auto t2=Clock::now();
  assert(actual==expected);
  using us=std::chrono::microseconds;
  std::cout<<"Host benchmark (100000 hits, 3000 packed keys): linear "
           <<std::chrono::duration_cast<us>(t1-t0).count()<<" us, indexed "
           <<std::chrono::duration_cast<us>(t2-t1).count()<<" us\n";
}

constexpr int W=800,H=480,P=W*H;
using Buffer=std::vector<uint8_t>;
static void put32(Buffer& b,size_t i,uint32_t v){for(int j=0;j<4;j++)b.at(i+j)=uint8_t(v>>(8*j));}
static void imageTests() {
  std::mt19937 rng(75);
  Buffer indices(P),target(P);
  for(auto& c:indices)c=uint8_t(rng());
  for(int i=0;i<P;++i) {
    uint8_t v=indices[i];
    target[i]=bmpLuma(v,255-v,uint8_t(v*3));
  }
  uint8_t levels[256];
  std::ofstream reference(".test/preview.bin",std::ios::binary);
  assert(reference);
  for (int y=0;y<H;y++) {
    imgRowMap(y,levels);
    assert(std::is_sorted(levels,levels+256) && levels[255]<=IMG_NLV);
    uint8_t preview[256];
    for(int i=0;i<256;i++)preview[i]=uint8_t(i);
    imgPreviewRow(y,preview,256);
    for(int i=0;i<256;i++)assert(preview[i]==imgReflect(levels[i]));
    reference.write(reinterpret_cast<const char*>(preview),sizeof(preview));
  }
  assert(reference);
  std::cout<<"PASS: 122880 row/gray pairs reproduce panel snapshot levels\n";
  for (int bpp : {8,24}) for (bool topDown : {true,false}) {
    int off=bpp==8?BMP_HDR:54;
    int bytes=bpp/8;
    Buffer file(off+P*bytes);
    bmpHeader(file.data(),W,H,P);
    put32(file,2,file.size());
    put32(file,10,off);
    put32(file,22,topDown?-H:H);
    file[28]=bpp;
    put32(file,34,P*bytes);
    put32(file,46,bpp==8?256:0);
    auto paint=[](uint8_t* p,uint8_t v){p[0]=v;p[1]=255-v;p[2]=uint8_t(v*3);};
    if(bpp==8)for(int k=0;k<256;k++)paint(file.data()+54+k*4,k);
    for(int y=0;y<H;y++)for(int x=0;x<W;x++){
      auto p=file.data()+off+((topDown?y:H-1-y)*W+x)*bytes;
      if(bpp==8)*p=indices[y*W+x];else paint(p,indices[y*W+x]);
    }
    auto info=bmpParse(file.data(),file.size(),W,H,true);
    assert(info.ok && info.off==unsigned(off) && info.bpp==bpp);
    assert(!bmpParse(file.data(),file.size()-1,W,H).ok);
    assert(!bmpParse(file.data(),file.size()+1,W,H,true).ok);
    assert(!bmpParse(file.data(),12,W,H).ok);
    for (auto pos:{0,2,10,14,18,22,26,28,30,31,32,33}) {
      Buffer bad=file;
      bad[pos]^=2;
      assert(!bmpParse(bad.data(),bad.size(),W,H,true).ok);
    }
    Buffer bad=file;
    put32(bad,10,UINT32_MAX-10);
    assert(!bmpParse(bad.data(),bad.size(),W,H,true).ok);
    int calls=0;
    size_t transferred=0;
    auto readAt=[&](uint32_t offset,uint8_t* dst,uint32_t n){
      ++calls;
      transferred+=n;
      assert(size_t(offset)+n<=file.size());memcpy(dst,file.data()+offset,n);return true;
    };
    for(int step:{1,2,5}) for (uint32_t cap:{std::max(1024U,info.rowB),32768U}) {
      calls=0;
      transferred=0;
      Buffer scratch(cap),out(P/(step*step));
      assert(bmpDecode(info,readAt,scratch.data(),scratch.size(),out.data(),step));
      const int chunk=int(cap/info.rowB);
      bool sparse=step==5 || (step==2 && bpp==24);
      assert(calls==(bpp==8)+(sparse ? H/step : (H+chunk-1)/chunk));
      if(sparse) {
        assert(transferred < file.size()*(step==5?0.36:0.66));
        if (cap==32768U && topDown)
          std::cout<<"BMP "<<bpp<<" bpp step "<<step<<": "<<transferred<<" of "<<file.size()<<" bytes incl palette, excluding header\n";
      }
      for(int y=0;y<H;y+=step)for(int x=0;x<W;x+=step)
        assert(out.at((y/step)*(W/step)+x/step)==target[y*W+x]);
      auto fail=[](uint32_t,uint8_t*,uint32_t){return false;};
      assert(!bmpDecode(info,fail,scratch.data(),scratch.size(),out.data(),step));
    }
  }
  // Padded rows, minimal buffer, exact gray palette and an out-of-range index
  // on an unsampled row and column. An invalid palette index must still fail.
  {
    constexpr int w=10,h=10,row=12;
    Buffer file(BMP_HDR+row*h),scratch(1024),out(w*h);
    bmpHeader(file.data(),w,h,row*h);
    for(int y=0;y<h;y++) for(int x=0;x<w;x++) file[BMP_HDR+row*y+x]=uint8_t(y*w+x);
    auto readAt=[&](uint32_t off,uint8_t* dst,uint32_t n) {
      assert(size_t(off)+n<=file.size() && n<=scratch.size());
      memcpy(dst,file.data()+off,n);
      return true;
    };
    for(bool top:{true,false}) {
      put32(file,22,top?-h:h);
      put32(file,46,256);
      auto info=bmpParse(file.data(),file.size(),w,h,true);
      for(int step:{1,2,5}) {
        assert(bmpDecode(info,readAt,scratch.data(),scratch.size(),out.data(),step));
        for(int y=0;y<h;y+=step) for(int x=0;x<w;x+=step)
          assert(out[(y/step)*(w/step)+x/step]==(top?y:h-1-y)*w+x);
      }
      put32(file,46,100);
      info=bmpParse(file.data(),file.size(),w,h,true);
      assert(bmpDecode(info,readAt,scratch.data(),scratch.size(),out.data(),5));
      file[BMP_HDR+row+1]=100;
      assert(!bmpDecode(info,readAt,scratch.data(),scratch.size(),out.data(),5));
      file[BMP_HDR+row+1]=11;
    }
  }
  std::cout << "PASS: 8/24-bit BMP, color palette, both orientations, thumbnail parity, bad headers and short reads\n";
  Buffer all(P/8),old(P/8),lv(P);
  int frames=0;
  for(auto n:IMG_ROUNDS)frames+=n;
  assert(IMG_NLV==85 && frames==85);
  for (int k=0;k<4;++k) {
    for(int i=0;i<P;i++)lv[i]=k==0?0:k==1?IMG_NLV:k==2?i%(IMG_NLV+1):levels[target[i]];
    bmpInitPlanes(lv.data(),P/8,IMG_NLV,all.data(),old.data());
    for(int r=1;r<=IMG_NLV;r++){
      if(r>1)bmpDropLevel(lv.data(),P/8,IMG_NLV-r+1,old.data());
      for(int i=0;i<P;i++){
        int mask=128>>(i%8);
        bool ink=lv[i]<IMG_NLV, push=lv[i]<=IMG_NLV-r;
        assert(bool(all[i/8]&mask)==ink);
        assert(bool(old[i/8]&mask)==(ink&&!push));
      }
    }
  }
  std::cout << "PASS: 4 full-size images x "<<IMG_NLV<<" passes, both bit planes checked per pixel ("<<frames<<" pulse frames)\n";
}

static void serialTests() {
  SerialCommands cmds;
  std::string actions;
  auto emit=[&](char op,int r,int g,int b){
    actions+=op;
    if(op=='L')assert(r==255&&g==3&&b==10);
    if(op=='p')assert(r==4);
  };
  auto send=[&](const char* text,uint32_t now){
    while(*text)cmds.feed(*text++,now,emit);
  };
  send("r\rR\nordinary report\nxxRESET\nCONFIRM RESET\n",0);
  send("123456789012345678901234567890123RESET\nCONFIRM RESET\n",1);
  assert(actions.empty());
  send("RESET\r\n",100);send("CONFIRM RESET\n",30100);
  send("RESET\nn\nCONFIRM RESET\n",30101);
  send("RESET\n",UINT32_MAX-10);send("CONFIRM RESET\r\n",20);
  send("CONFIRM RESET\nL255,3,10\nL0,0\nT65536\np4",21);
  cmds.idle(500,emit);
  assert(actions=="??n?!Lp");
  send("w\nw\r\nW\nX\nWIFI SETUP!\nWIFI SETUP",501);
  cmds.idle(1100,emit);
  assert(actions=="??n?!Lp");
  send("\nWIFI STOP\r\n",1101);
  assert(actions=="??n?!LpWX");
  std::cout<<"PASS: serial reset requires two complete commands, expires and cancels safely\n";
}

int main() {
  serialTests();
  configTests();
  writeTests();
  sdReadTests();
  readSpanTests();
  directoryTests();
  galleryIndexTests();
  imageTests();
  cacheBenchmark();
}
