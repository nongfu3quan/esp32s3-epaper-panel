// Run the actual app loop and command consumer with a monotonic fake clock.
// test.ps1 extracts the production functions; peripheral calls below are spies.
#include <atomic>
#include <cassert>
#include <cstring>
#include <ctime>
#include <deque>
#include <functional>
#include <iostream>
#include <string>
#include <vector>
#include "control75.h"
#include "utf8_75.h"
#include "commands.inc"

static Cfg cfg;
static CmdQ gCmd;
constexpr int PAGE_IMG=CFG_PAGES, PAGE_COUNT=CFG_PAGES+1, PRE_LEAD=60;
constexpr uint32_t IMG_HOLD=15000;
static uint32_t nowMs=0,gImgAt=0,gInfoAt=0,gSdStatAt=0,lastWx=0,wxFailAt=0;
static int page=0,gPageVis=0,gClockMin=0;
static bool webApplying=false,gForceLive=false,wxFresh=false,gDrawing=false,gLedPaused=false;
static int webSaveState=0,saves=0,reboots=0,flushes=0,wipes=0,delays=0;
static bool saveOk=true;
static std::vector<std::string> photos;
static std::vector<int> screens;
static std::function<void()> atTick,atPhoto,atPrefetch;
static std::deque<WebCommand> queue;
static auto webCommands=&queue;
static unsigned uxQueueMessagesWaiting(auto q){return q->size();}
constexpr int pdTRUE=1,WL_CONNECTED=1;
static bool xQueueReceive(auto q, WebCommand* c,int){
  if(q->empty())return false;
  *c=q->front();q->pop_front();return true;
}
struct String:std::string {
  using std::string::string;
  bool equalsIgnoreCase(const char* other)const{
    return size()==strlen(other)&&std::equal(begin(),end(),other,[](char a,char b){return tolower((uint8_t)a)==tolower((uint8_t)b);});
  }
};

struct {void println(const char*){} void printf(const char*,...){} } Serial;
static uint32_t millis(){return nowMs;}
static void delay(uint32_t t){nowMs+=t;assert(++delays<2000000);}
static bool modeInfo(){return cfg.mode==MODE_INFO;}
static bool modeFrame(){return cfg.mode==MODE_FRAME;}
static int firstPage(){return firstEnabled(cfg);}
static bool cfgSaveSd(){++saves;return saveOk;}
static bool geocodeCity(const char*,float&,float&){return false;}
static void webDiskStats(){} static void webPublishCfg(){}
static void beat(){} static void clearQuoteCache(){}
#include "fake/radio.h"
#include "wifi.inc"
static void wifiShowAddress(bool);
static void dropPrefetch(){}
static bool validClock(const struct tm& t) { return t.tm_year >= 123; }
struct WxData {} wx;
static int alm,mktTiles,tileN,news,newsN,newsSrc,quote,quoteSrc;
static const char* PAGE_NAMES[PAGE_COUNT]={};
static uint32_t gFtSdReads,gFtGlyphLoads;
struct Env {WxData* wx;int* alm;int tiles,tileN,news,newsN,newsSrc,quote,quoteSrc;struct tm now;};
static void webApplyPending();
static void svcTick(){if(atTick)atTick();webApplyPending();}
static void showImageOnce(const char* name){
  photos.push_back(*name?name:cfg.imgFix);
  if(atPhoto)atPhoto();
  nowMs+=45000;
  gPageVis=PAGE_IMG;
  gImgAt=nowMs;
}
static void fullFlush(const char*){++flushes;}
static bool usePrefetched(bool){return false;}
static void enterPage(Env&){} static void drawPage(Env&){}
static void wipeWhite(){++wipes;}
static void paintClock(const struct tm&){} static void clockTick(const struct tm&){}
static uint32_t displayed=0;
static void quoteCacheFlush(){} static void webShotPublish(bool){
  assert(gInfoAt==displayed && remainingSeconds(nowMs,gInfoAt,cfg.turn)==cfg.turn);
}
static void panelShowBW(){nowMs+=2000;displayed=nowMs;screens.push_back(page);}
static uint32_t blackPixels(){return 0;}
static void sdLogPage(const char*,uint32_t,uint32_t){
  assert(!gDrawing && gInfoAt==displayed);
  nowMs+=1250;
  assert(remainingSeconds(nowMs,gInfoAt,cfg.turn)==uint32_t(cfg.turn-1));
}
static void ledPulseWhite(int){} static void prewarmGlyphs(){}
static void prefetchPage(Env&){if(atPrefetch)atPrefetch();}
static bool hadClock=false, timeSynced=false;
static void simulatedLocalTime(const time_t*,tm* t){*t={};if(timeSynced)t->tm_year=126;}
#define localtime_r simulatedLocalTime
#include "scheduler.inc"
#undef localtime_r
#include "portal.inc"
#include "portal_tests.h"

int main(){
  cfg.mode=MODE_INFO;
  gImgAt=UINT32_MAX-2500;
  nowMs=gImgAt+1300; // simulated log time after the photo was published
  assert(!holdImage() && nowMs-gImgAt==IMG_HOLD);
  cfg.mode=MODE_FRAME;
  cfg.imgEvery=86400;
  strcpy(cfg.imgFix,"fixed.bmp");
  nowMs=UINT32_MAX-60000;
  appLoop();
  assert(photos.size()==1 && photos.back()=="fixed.bmp" && nowMs-gImgAt==86400000U);
  // Reprogram the period while in frameHold, immediately after the next photo.
  bool posted=false;
  atTick=[&]{
    if(!posted && nowMs-gImgAt==500U){posted=true;queue.push_back({Action::FrameInterval,30});}
  };
  appLoop();
  assert(posted && photos.size()==2 && cfg.imgEvery==30 && nowMs-gImgAt==30000U && saves==1);
  atTick={};
  queue.push_back({Action::Jump,8,false,"once.bmp"});
  appLoop();
  assert(photos.size()==3 && photos.back()=="once.bmp" && saves==1);
  appLoop();
  assert(photos.back()=="fixed.bmp");
  queue.push_back({Action::Cast,MODE_FRAME,true});
  appLoop();
  assert(photos.back()=="0" && !strcmp(cfg.imgFix,"fixed.bmp"));
  // While a photo is being pushed, the web side can enqueue a change to the information carousel.
  atPhoto=[]{
    queue.push_back({Action::Pages,0x4A,false,"6,3,1","",350});
    queue.push_back({Action::Cast,MODE_INFO});
  };
  appLoop();
  assert(modeInfo() && saves==2 && cfg.turn==350 && gCmd.jump==2 && photos.size()==6);
  atPhoto={};
  cfg.turn=10;
  appLoop();
  assert(screens.back()==1 && flushes==1 && wipes==0 && photos.size()==6);
  assert(nowMs-displayed==10000 && gInfoAt==displayed);
  appLoop();
  assert(screens.back()==3 && flushes==1 && wipes==1);
  assert(nowMs-displayed==10000 && gInfoAt==displayed);
  appLoop();
  assert(screens.back()==1 && flushes==2 && wipes==1);
  queue.push_back({Action::Pages,2,false,"1"});
  appLoop();appLoop();
  assert(screens.back()==1 && flushes==2);
  atPrefetch=[]{queue.push_back({Action::Jump,4});};
  appLoop();
  assert(gCmd.jump==4);
  atPrefetch={};
  appLoop();
  assert(screens.back()==3);
  queue.push_back({Action::Jump,8,false,"info.bmp"});
  appLoop();
  assert(photos.size()==7 && photos.back()=="info.bmp" && screens.back()==1 && modeInfo());
  queue.push_back({Action::Deleted,0,false,"FIXED.BMP"});
  webApplyPending();
  assert(!*cfg.imgFix);
  // The first weather frame already includes an SNTP result received in flight.
  // A cached or undated frame still needs the normal recovery redraw.
  auto weatherFrame=[](bool live,bool synced) {
    wxFresh=live;timeSynced=synced;hadClock=false;
    queue.push_back({Action::Jump,1});
    appLoop();
    assert(screens.back()==0 && hadClock==(live && synced));
  };
  weatherFrame(false,true);
  weatherFrame(true,false);
  weatherFrame(true,true);
  const int savedBeforeTrial=saves;
  wifiKick();
  assert(!wifiConfigured() && !WiFi.begins);
  queue.push_back({Action::Wifi,0,false,"missing","wrong-password"});
  webApplyPending();
  assert(saves==savedBeforeTrial && !reboots && WiFi.autoReconnect && wifiStep==WifiStep::Failed);
  assert(!strcmp(cfg.ssid,"YOUR_SSID") && !strcmp(cfg.pass,"YOUR_PASSWORD"));
  saveOk=false;
  queue.push_back({Action::Wifi,0,false,"guest","example"});
  webApplyPending();
  assert(!reboots && webSaveState==-1 && !strcmp(cfg.ssid,"YOUR_SSID"));
  assert(WiFi.autoReconnect && wifiStep==WifiStep::Storage && !strcmp(cfg.pass,"YOUR_PASSWORD"));
  saveOk=true;
  queue.push_back({Action::Wifi,0,false,"guest","example"});
  webApplyPending();
  assert(wifiStep==WifiStep::Connected && addresses==1 && address=="192.168.1.75");
  assert(reboots==1 && webSaveState==1 && !strcmp(cfg.ssid,"guest"));
  portalTests();
  std::cout<<"PASS: production scheduler, 24-hour wait through wrap, interval reset, temporary photo, queued mode switch, ordered pages, prefetch and Wi-Fi rollback\n";
}
