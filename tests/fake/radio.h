#pragma once
// Only hardware is faked. The connection, command and portal functions are
// compiled from the firmware by test.ps1 and run against the scheduler clock.
struct IPAddress {
  int active=0;
  bool operator!=(IPAddress other)const{return active!=other.active;}
  String toString()const{return active==2?"192.168.4.1":"192.168.1.75";}
};
static constexpr int WIFI_STA=1;
struct FakeRadio {
  String ssid;
  bool autoReconnect=true, reachable=false, ap=false, router=true, apOk=true;
  unsigned starts=0, begins=0, clients=1;
  uint32_t since=0, lag=1400;
  void persistent(bool on){assert(!on);}
  void mode(int m){assert(m==WIFI_STA);}
  void setSleep(bool){}
  void setAutoReconnect(bool on){autoReconnect=on;}
  void begin(const char* name,const char* pass){
    ++begins;
    ssid=name;
    since=millis();
    reachable=router && strcmp(pass,"wrong-password")!=0;
  }
  int status()const{return reachable && uint32_t(millis()-since)>=lag?WL_CONNECTED:0;}
  IPAddress localIP()const{return {status()};}
  String SSID()const{return ssid;}
  bool disconnect(bool,bool,int){reachable=false;return true;}
  bool softAP(const char*,const char*,int,int,int){++starts;ap=apOk;return ap;}
  IPAddress softAPIP()const{return {2};}
  unsigned softAPgetStationNum()const{return clients;}
  void enableAP(bool on){ap=on;}
} WiFi;
struct {
  void restart(){++reboots;}
  uint64_t getEfuseMac(){return 0;}
} ESP;
struct DNSServer {
  bool start(int port,const char*,IPAddress){return port==53;}
  void stop(){}
};
static void esp_fill_random(char* p,size_t n){memset(p,1,n);}
static std::function<void()> atPortal;
static void pollSerial(){if(atPortal)atPortal();}
static uint32_t opened=0;
static int addresses=0;
static String address,gImgLast;
static void setupCard(const char* name,const char* key){
  assert(!strncmp(name,"INK-",4) && strlen(key)==12);
  opened=millis();
}
static void panelWipeWhite(){}
static bool ftReady(){return false;}
static constexpr int F30B=0,F22=0,F20=0,CB=0;
static void drawText(int,int,const char*,int,int,int){}
static void setupField(int,int,const char* ip,int){++addresses;address=ip;}
