// Host-only fixtures. Run the actual functions extracted by test.ps1 without peripherals.
#include <algorithm>
#include <atomic>
#include <cassert>
#include <cmath>
#include <ctime>
#include <cstring>
#include <iostream>
#include <sstream>
#include <string>
#include <ArduinoJson.h>
#include "control75.h"
using std::min;
using std::max;
using std::isfinite;
using String = std::string;

static uint32_t ticks = 100;
static uint32_t millis() { return ticks; }
static void beat() {}
struct { void printf(const char*, ...) {} void println(const char*) {} } Serial;
static String fixture;
static bool httpGet(const char*,String& result,const char*,int) { result=fixture; return true; }
static bool httpJson(const char*,JsonDocument& doc) { return !deserializeJson(doc,fixture.c_str()); }
static bool httpJsonF(const char* url,JsonDocument& doc,JsonDocument&) { return httpJson(url,doc); }

#include "market.inc"

static String candles(int n,bool spaced=false) {
  std::ostringstream json;
  json<<(spaced?R"({"code":"0","data" : [ )":R"({"code":"0","data":[)");
  for(int i=0;i<n;i++){
    if(i)json<<',';
    json<<R"([")"<<1700000000000LL-i*300000<<R"(",")"<<999-i<<R"(",")"<<1001-i
        <<R"(",")"<<998-i<<R"(",")"<<1000-i<<R"(","1","2","3","1"])";
  }
  return json.str()+"]}";
}
static void marketTest(){
  struct tm now{};
  now.tm_wday=2; now.tm_hour=10;
  MktTile tiles[6]{};
  for(bool spaced:{false,true}){
    fixture=candles(288,spaced);
    assert(marketTilesRefresh(tiles,6,now)==1);
    auto& btc=tiles[5];
    assert(btc.n==288 && btc.price==1000 && btc.pts[287]==1000 && btc.pts[0]==713);
    assert(btc.prev==712 && btc.lo==711 && btc.hi==1001 && !btc.stale);
  }
  // Live API returned code, data, msg. Also accept msg before the candles.
  auto live=candles(288);
  live.pop_back();
  live+=R"(,"msg":""})";
  fixture=live;
  assert(marketTilesRefresh(tiles,6,now)==1 && !tiles[5].stale && tiles[5].n==288);
  auto msgFirst=candles(288);
  msgFirst.insert(1,R"("msg":"",)");
  fixture=msgFirst;
  assert(marketTilesRefresh(tiles,6,now)==1 && !tiles[5].stale);
  auto error=live;
  error.replace(error.find(R"("0")"),3,R"("1")");
  auto gap=live;
  gap.replace(gap.find("1700000000000"),13,"1700000000010");
  for(auto broken:{error,gap,live.substr(0,live.size()-1),candles(1),candles(288).substr(0,1000),candles(288)+"junk"}){
    fixture=broken;
    assert(!marketTilesRefresh(tiles,6,now));
    assert(tiles[5].price==1000 && tiles[5].stale);
  }
  auto& t=tiles[0];
  t.price=101;t.n=2;t.pts[0]=100;t.pts[1]=101;
  fixture=R"({"data":{"sh000001":{"data":{"data":["0930 200","0931 201"]},"qt":{"sh000001":[]}}}})";
  assert(!marketTilesRefresh(tiles,1,now) && t.price==101 && t.pts[1]==101 && t.stale);
  now.tm_hour=21; ticks+=1800001;
  t.kn=30;t.isK=true;
  fixture=R"({"data":{"sh000001":{"day":[["date","111","112","113","110"]]}}})";
  assert(!marketTilesRefresh(tiles,1,now) && t.kn==30 && t.price==101);
  fixture=R"({"data":{"sh000001":{"day":[["a",91,92,93,90],["b",95,96,97,94],["c",99,100,101,98]]}}})";
  assert(marketTilesRefresh(tiles,1,now)==1 && t.kn==3 && t.price==100 && !t.stale);
  ticks+=1800001;
  fixture.replace(fixture.find("100"),3,"null");
  assert(!marketTilesRefresh(tiles,1,now) && t.kn==3 && t.price==100 && t.stale);
  std::cout<<"PASS: newest OKX candle, short/invalid data, atomic index line & K updates, recovery\n";
}

namespace fontTest {
struct SdGuard { bool held=true; };
static bool gOk=false,gGrayRender=false,gBold=false,gRetryPending=false;
static uint32_t gFailedAt=0;
static void *memAlloc=nullptr,*memFree=nullptr,*memRealloc=nullptr;
static struct { void *user,*alloc,*free,*realloc; } gMem;
struct Slot { struct {int pixel_mode;}bitmap; };
struct Face {Slot* glyph;};
static Face* gFace[2]; static void* gLib=nullptr;
static const char* gFontPath[2]{};
static int libs=0,attempts=0;
static bool mounted=false;
static int FT_New_Library(void*,void** lib){*lib=&libs;++libs;return 0;}
static void FT_Done_Library(void*){--libs;}
static void FT_Add_Default_Modules(void*){}
static int FT_Set_Pixel_Sizes(Face*,int,int){return 0;}
static int FT_Get_Char_Index(Face*,int){return 1;}
static int FT_Load_Glyph(Face*,int,int){return 0;}
static int heap_caps_get_free_size(int){return 0;}
constexpr int FT_LOAD_TARGET_MONO=1,FT_LOAD_NO_HINTING=2,FT_LOAD_RENDER=4,FT_PIXEL_MODE_MONO=1,MALLOC_CAP_SPIRAM=2;
static const char*kFontB[]={"bold"},*kFontR[]={"regular"};
static void ftCloseSd(){gRetryPending=false;}
static bool openFace(int id,const char*const*,int){
  ++attempts;
  static Slot slot{{1}};
  static Face face{&slot};
  if(!id&&!mounted)return false;
  gFace[id]=&face;
  return true;
}
#include "font.inc"
void run(){
  ticks=UINT32_MAX-100;
  assert(!ftInit() && !libs && !gFace[1]);
  ticks+=29999;
  assert(!ftInit() && attempts==2);
  ++ticks;
  assert(!ftInit() && attempts==4 && !libs);
  mounted=true;ftCloseSd();
  assert(ftInit() && ftReady() && gBold && libs==1 && attempts==6);
  assert(ftInit() && attempts==6);
  std::cout<<"PASS: font startup failure, cleanup, retry throttle across wrap, remount recovery\n";
}
}

namespace networkTest {
constexpr int WL_CONNECTED=1;
static bool online=true;
static int handshake,stream,tcp,requests;
static struct {int status(){return online?WL_CONNECTED:0;}} WiFi;
static struct {unsigned getFreeHeap(){return 0;}} ESP;
struct WiFiClientSecure {
  void setInsecure(){}
  void setHandshakeTimeout(unsigned long seconds){handshake=int(seconds);}
  void lastError(char*,size_t){}
};
struct HTTPClient {
  void setTimeout(int ms){stream=ms;}
  void setConnectTimeout(int ms){tcp=ms;}
  bool begin(WiFiClientSecure&,const char*){return true;}
  void addHeader(const char*,const char*){}
  int GET(){++requests;return 200;}
  String getString(){return "ok";}
  void end(){}
};
#include "http.inc"
void run(){
  String body;
  ticks=UINT32_MAX-2000;
  netBudget(9000);
  assert(httpGet("forecast",body,nullptr,6000) && body=="ok");
  assert(handshake==6 && stream==6000 && tcp==6000);
  ticks+=4000;
  assert(httpGet("air",body,nullptr,3000));
  assert(handshake==3 && stream==3000 && tcp==3000);
  ticks+=3500;
  assert(httpGet("last",body));
  assert(handshake==1 && stream==1500 && tcp==1500);
  ++ticks;
  assert(!httpGet("exhausted",body) && requests==3);
  netBudgetClear();
  online=false;
  assert(!httpGet("offline",body) && requests==3);
  std::cout<<"PASS: TLS seconds, TCP/read milliseconds, page budget across wrap and offline skip\n";
}
}

namespace offlineTest {
static bool online=false,ready=true,wasOnline=false,hadClock=false;
static int reconnects=0,redraws=0,drops=0,caches=0;
constexpr int WL_CONNECTED=1,PAGE_IMG=7;
static struct {int status(){return online?1:0;} void reconnect(){++reconnects;}} WiFi;
static struct {int cachedYmd=0;} wx;
using WxData=decltype(wx);
static struct {void askRedraw(){++redraws;}}gCmd;
static uint32_t wxFailAt=1;
static int gPageVis=0;
static bool frame=false;
static bool modeInfo(){return !frame;}
static void wifiPortalTick(){} static bool wifiConfigured(){return true;}
static void pollSerial(){} static void webApplyPending(){}
static void dropPrefetch(){++drops;}
static void wxCacheGet(WxData&){++caches;}
static bool ftReady(){return ready;}
static bool ftInit(){return ready=true;}
static time_t stamp=0;
static constexpr time_t CLOCK_MIN_TIME=1700000000;
static time_t time(std::nullptr_t){return stamp;}
#include "svc.inc"
void run(){
  ticks=5000;svcTick();
  assert(!reconnects && !redraws);
  ticks=30000;svcTick();svcTick();
  assert(reconnects==1 && !redraws);
  online=true;wx.cachedYmd=20261217;stamp=CLOCK_MIN_TIME+1;svcTick();svcTick();
  assert(redraws==1 && drops==1 && caches==1 && !wxFailAt);
  ready=false;svcTick();svcTick();
  assert(redraws==2 && ready);
  frame=true;online=false;svcTick();online=true;svcTick();
  assert(redraws==2);
  std::cout<<"PASS: offline background reconnect, time sync, font redraw and frame hold\n";
}
}

int main(){
  marketTest();
  fontTest::run();
  networkTest::run();
  offlineTest::run();
}
