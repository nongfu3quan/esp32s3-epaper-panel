// ESP32-S3 / UC8179 motion experiment. No SD, NVS, or network access.
#include <Arduino.h>
#include <driver/spi_master.h>
#include <esp_heap_caps.h>
#include "clip.h"

namespace lab {
constexpr int CS=10, DC=9, RST=8, BUSY=18, SCK=12, MOSI=11;
constexpr int plane=48000, width=240, height=144, stride=width/8;
static spi_device_handle_t spi;
static uint8_t *oldBits, *newBits;
static uint8_t level[height][width], goal[height][width];
static bool failed;
static unsigned clockMHz;

static bool speed(unsigned mhz) {
  if (clockMHz==mhz) return true;
  if (spi && spi_bus_remove_device(spi)!=ESP_OK) return false;
  spi_device_interface_config_t cfg{};
  cfg.clock_speed_hz=mhz*1000000;
  cfg.spics_io_num=-1;
  cfg.queue_size=1;
  spi=nullptr;
  if (spi_bus_add_device(SPI2_HOST,&cfg,&spi)!=ESP_OK) return false;
  clockMHz=mhz;
  return true;
}

static void sendBlock(const uint8_t *p, int n) {
  spi_transaction_t tx{};
  tx.length=n*8;
  if (n<=4) {
    tx.flags=SPI_TRANS_USE_TXDATA;
    memcpy(tx.tx_data,p,n);
  } else tx.tx_buffer=p;
  if (spi_device_polling_transmit(spi,&tx)!=ESP_OK) failed=true;
}

// Keep CS asserted across DMA transfers. The controller transaction counter
// cannot describe a 48,000-byte plane in one transfer on this ESP32-S3.
constexpr int chunk=4000;
static void sendBytes(const uint8_t *p,int n) {
  while(n>0 && !failed) {
    int count=n>chunk ? chunk : n;
    sendBlock(p,count);
    p+=count;
    n-=count;
  }
}

static void cmd(uint8_t op,const uint8_t *data=nullptr,int n=0) {
  if (failed) return;
  digitalWrite(CS,LOW);
  digitalWrite(DC,LOW);
  sendBytes(&op,1);
  if (n && !failed) {
    digitalWrite(DC,HIGH);
    sendBytes(data,n);
  }
  digitalWrite(CS,HIGH);
}

static void reg(uint8_t op,uint8_t v) {cmd(op,&v,1);}
static void ready(unsigned limit=2000) {
  const uint32_t start=millis();
  while (!failed && !digitalRead(BUSY)) {
    if (millis()-start>=limit) failed=true;
    delay(1);
  }
}
static void resetPanel() {
  digitalWrite(RST,LOW); delay(10);
  digitalWrite(RST,HIGH); delay(10);
  ready();
}
static void power(uint8_t op) {cmd(op); delay(2); ready();}
static void off() {
  if (!failed) power(0x02);
  if (failed) {
    digitalWrite(CS,HIGH);
    digitalWrite(RST,LOW);
  }
}

// A refresh must assert BUSY and release it. A disconnected panel cannot
// count as a fast frame. The buffers are free as soon as SPI has returned.
static uint32_t trigger() {
  uint32_t start=micros();
  cmd(0x12);
  while (!failed && digitalRead(BUSY)) {
    if (micros()-start>15000) failed=true;
  }
  return start;
}
static void white() {
  resetPanel();
  const uint8_t pwr[]={7,7,63,63},boost[]={0x17,0x17,0x28,0x17};
  const uint8_t size[]={3,32,1,224},cdi[]={0x11,7};
  cmd(1,pwr,4); cmd(6,boost,4); power(4);
  reg(0,0x0f);cmd(0x61,size,4);reg(0x15,0);cmd(0x50,cdi,2);reg(0x60,0x22);
  memset(oldBits,255,plane); memset(newBits,0,plane);
  cmd(0x10,oldBits,plane);cmd(0x13,newBits,plane);
  trigger(); ready(45000);
  off();
}
static void window(bool full) {
  const uint8_t all[]={0,0,3,31,0,0,1,223,1};
  const uint8_t box[]={1,24,2,7,0,168,1,55,1}; // 280..519, 168..311
  cmd(0x90,full?all:box,9);
}

static void beginBW(bool full,int phases,bool quickClock=false,int rateTicks=0) {
  resetPanel();
  if(quickClock) reg(0x30,0x06); // same panel clock as the prior near-white test
  cmd(0x91);window(full);
  const uint8_t pwr[]={7,7,63,63},cdi[]={0x10,7};
  reg(0,0x3f);cmd(1,pwr,4);reg(0x82,0x28);cmd(0x50,cdi,2);
  if(rateTicks) reg(0x30,0x0f);
  for(int k=0;k<6;++k) {
    uint8_t lut[42]={};
    if(k<5) {
      // 10 = white drive, 01 = black drive. 00 and 11 are neutral.
      const uint8_t v=k==2?0x20:k==3?0x40:0;
      if(rateTicks || phases==5) {
        // Longer symmetric drive for low-contrast video, unchanged voltage.
        lut[0]=k==2?0x80:v;
        lut[1]=rateTicks?rateTicks:5;
        lut[5]=1;
      } else if(phases==0) {
        const uint8_t standard[]={v,3,5,0,0,2, v,5,5,0,0,1,
                                  0,5,5,0,0,1, v,5,5,0,0,3};
        memcpy(lut,standard,sizeof standard);
      } else {
        lut[0]=(phases==1 && k==2)?0x80:v;
        lut[1]=phases==1?1:2;
        lut[2]=phases==1?0:2;
        lut[5]=1;
      }
    }
    cmd(0x20+k,lut,42);
  }
  power(4);
}
static void endBW() {cmd(0x92);off();}
static void upload(bool full) {
  int bytes=full?plane:stride*height;
  window(full);cmd(0x10,oldBits,bytes);cmd(0x13,newBits,bytes);window(full);
}

// Strong white background and a reference digit outside the moving area.
static void label(int digit,bool margin=false) {
  static const uint8_t segs[]={63,6,91,79,102,109,125,7,127,111};
  static const int rect[][4]={{10,0,50,9},{50,10,59,44},{50,47,59,81},
    {10,82,50,91},{1,47,10,81},{1,10,10,44},{10,41,50,50}};
  memset(newBits,0,plane);
  for(int place=0;place<=(digit>=10);++place) {
    int value=place?digit/10:digit%10;
    for(int j=0;j<7;j++) if(segs[value]&(1<<j)) {
      auto &r=rect[j];
      for(int y=r[1];y<r[3];y++) for(int x=r[0];x<r[2];x++) {
        int px=margin?x+10:digit==11?x/4+21-place*18:x+72-place*66;
        int py=digit==11?226+y/4:y+192;
        newBits[py*100+px/8]|=0x80>>(px%8);
      }
    }
  }
  for(int i=0;i<plane;i++) oldBits[i]=~newBits[i];
  beginBW(true,0);upload(true);trigger();ready(4000);endBW();
}

struct Test {
  int id, mhz, phases, budget, hold;
  bool full;
};
static const Test cases[]={
  {1,10,4,0,1,false}, // previous F protocol, forced black and white
  {2,10,4,1,1,false}, // differential, same waveform
  {3,10,1,1,1,false}, // single pulse
  {4,10,1,4,1,false}, // bounded repeated drive
  {5,10,1,4,1,true},
  {6,20,1,4,1,true},
  {7,20,1,4,1,false},
  {8,20,1,4,3,false}, // hold each source frame for 3 scans
  {9,20,1,4,1,false},
  {10,20,1,4,1,true},
  {11,20,1,4,1,true}  // 3x3 repeated motion spanning 720x432
};

// Track the algebraic sum of black (+1) and white (-1) pulses. A change
// of direction unwinds prior pulses rather than refilling the entire budget.
// This tracks commands, not optical density or measured panel charge.
static int plan(const Test &t,int frame) {
  memset(goal,0,sizeof goal);
  if(frame>=0) for(int i=offsets[frame];i<offsets[frame+1];++i) {
    const auto &run=spans[i];
    memset(&goal[run[0]][run[1]],1,run[2]-run[1]);
  }
  int active=0;
  if(t.full) {memset(oldBits,0,plane);memset(newBits,0,plane);}
  for(int y=0;y<height;y++) {
    int pos=t.full?(168+y)*100+35:y*stride;
    for(int x=0;x<width;x+=8) {
      uint8_t black=0,whiteMask=0;
      for(int i=0;i<8;i++) {
        uint8_t &v=level[y][x+i];
        const bool dark=goal[y][x+i];
        if(dark && (!t.budget || v<t.budget)) {
          black|=0x80>>i;
          if(t.budget) ++v;
          ++active;
        } else if(!dark && (!t.budget || v)) {
          whiteMask|=0x80>>i;
          if(t.budget) --v;
          ++active;
        }
      }
      oldBits[pos]=whiteMask; newBits[pos]=black;
      ++pos;
    }
  }
  if(t.id==11) {
    // Mirror the same pulse history into nine independent regions.
    for(int dy=-height;dy<=height;dy+=height)
      for(int dx=-stride;dx<=stride;dx+=stride) {
        if(!dx && !dy) continue;
        for(int y=0;y<height;y++) {
          const int src=(168+y)*100+35, dst=src+100*dy+dx;
          memcpy(oldBits+dst,oldBits+src,stride);
          memcpy(newBits+dst,newBits+src,stride);
        }
      }
    active*=9;
  }
  return active;
}
static void run(const Test &t) {
  constexpr int frames=23;
  if(!speed(10)) {failed=true;return;}
  label(t.id);
  if(failed || !speed(t.mhz)) {failed=true;return;}
  Serial.printf("PLAY %d MHz=%d full=%d budget=%d hold=%d\n",t.id,t.mhz,t.full,t.budget,t.hold);
  memset(level,0,sizeof level);
  const int scans=frames*t.hold;
  uint32_t busy=0,tx=0,prep=0,peak=0,pixels=0;
  const uint32_t start=micros();
  beginBW(t.full,t.phases,t.id>=9);
  auto prepare=[&](int index){
    const int f=index/t.hold;
    const uint32_t b=micros();
    pixels+=plan(t,f<12?f:22-f);
    prep+=micros()-b;
  };
  prepare(0);
  for(int i=0;i<scans && !failed;i++) {
    const uint32_t b=micros();
    upload(t.full);
    tx+=micros()-b;
    const uint32_t scan=trigger();
    if(i+1<scans) prepare(i+1);
    ready(900);
    const uint32_t dt=micros()-scan;
    if(dt<8000 || micros()-start>14000000) failed=true;
    busy+=dt;
    if(dt>peak) peak=dt;
  }
  const uint32_t elapsed=micros()-start;
  // Unwind the remaining pulses, then scan an all-neutral mask and power off.
  if(t.budget && !failed) {
    for(int i=0;i<=t.budget && !failed;i++) {
      int pending=plan(t,-1);
      upload(t.full);trigger();ready(900);
      if(!pending) break;
      if(i==t.budget) failed=true;
    }
  }
  endBW();
  if(!failed) Serial.printf("RESULT id=%d frames=%d scans=%d us=%lu tx=%lu busy=%lu peak=%lu prepare=%lu pixels=%lu\n",
    t.id,frames,scans,(unsigned long)elapsed,(unsigned long)tx,(unsigned long)busy,
    (unsigned long)peak,(unsigned long)prep,(unsigned long)pixels);
}

static bool init() {
  pinMode(CS,OUTPUT);digitalWrite(CS,HIGH);
  pinMode(DC,OUTPUT);digitalWrite(DC,HIGH);
  pinMode(RST,OUTPUT);digitalWrite(RST,HIGH);
  pinMode(BUSY,INPUT);
  spi_bus_config_t cfg{};
  cfg.mosi_io_num=MOSI;cfg.miso_io_num=-1;cfg.sclk_io_num=SCK;
  cfg.quadwp_io_num=-1;cfg.quadhd_io_num=-1;
  cfg.max_transfer_sz=chunk;
  oldBits=(uint8_t*)heap_caps_malloc(plane,MALLOC_CAP_DMA|MALLOC_CAP_INTERNAL);
  newBits=(uint8_t*)heap_caps_malloc(plane,MALLOC_CAP_DMA|MALLOC_CAP_INTERNAL);
  return oldBits && newBits && spi_bus_initialize(SPI2_HOST,&cfg,SPI_DMA_CH_AUTO)==ESP_OK && speed(10);
}
#include "film.h"
#include "reel.h"
} // namespace lab

void setup() {
  Serial.setRxBufferSize(8192);
  Serial.begin(115200);
  if(!lab::init()) {Serial.println("FAIL init");return;}
  Serial.println("MOTION READY");
  Serial.setTimeout(300);
  // Explicit arming prevents a reboot loop from stressing the panel.
  bool extra=false;
  for (;;) {
    if(Serial.available()) {
      String s=Serial.readStringUntil('\n');
      s.trim();
      if(s=="REEL" || s=="RATES" || s=="PEAK" || s=="NATIVE" ||
         (s.length()==5 && s.startsWith("PEAK") && s[4]>='1' && s[4]<='4')) {
        lab::playReel(s);return;
      }
      if(s=="VIDEO" || s=="DARK" || s=="DARK4") {
        lab::playFilm(s=="DARK4"?4:s=="DARK"?3:5);
        return;
      }
      extra=(s=="EXTRA");
      if(extra || s=="RUN") break;
    }
    delay(25);
  }
  Serial.println("WHITE");
  lab::white();
  for(const auto &t:lab::cases) {
    if(lab::failed) break;
    if((t.id>=9)!=extra) continue;
    lab::run(t);
    delay(800);
  }
  if(!lab::failed && lab::speed(10)) lab::white();
  else lab::failed=true;
  Serial.println(lab::failed?"FAIL panel":"MOTION DONE");
}
void loop(){delay(500);}
