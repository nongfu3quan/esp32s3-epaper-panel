// Independent 24 Hz source clock. Each completed update must pass BUSY.
static bool unpackReel(const uint8_t *buf,size_t len,size_t &pos,uint8_t *out) {
  int n=0;
  while(n<3456) {
    if(pos>=len) return false;
    uint8_t v=buf[pos++];
    int run=1;
    if(v==0 || v==255) {
      if(pos>=len) return false;
      run+=buf[pos++];
    }
    if(n+run>3456) return false;
    if(out) memset(out+n,v,run);
    n+=run;
  }
  return true;
}

static void scaleReel(const uint8_t *src,uint8_t *dst) {
  for(int y=0;y<480;y++) {
    uint8_t *row=dst+y*100;
    if(y && y*3/10==(y-1)*3/10) { memcpy(row,row-100,100); continue; }
    memset(row,0,100);
    const uint8_t *line=src+(y*3/10)*24;
    for(int x=0;x<640;x++) {
      int u=x*3/10;
      if(line[u/8] & (128>>(u%8))) row[10+x/8]|=128>>(x%8);
    }
  }
}

static uint32_t reelSlot(uint32_t us) {return uint64_t(us)*24/1000000;}
#include "rates.h"
#include "peak.h"
static void runReel(uint8_t *buf,size_t len,int count,const String &mode) {
  auto offsets=(uint32_t*)ps_malloc((count+1)*sizeof(uint32_t));
  uint8_t *lo=(uint8_t*)ps_calloc(3*plane+3456,1);
  if(!lo || !offsets) {free(lo);free(offsets);Serial.println("FAIL memory");return;}
  uint8_t *hi=lo+plane,*frame=hi+plane,*raw=frame+plane;
  size_t pos=0;
  int total=0;
  while(total<count) {
    offsets[total]=pos;
    if(!unpackReel(buf,len,pos,nullptr)) break;
    total++;
  }
  if(total!=count || pos!=len) {
    free(lo);free(offsets);Serial.println("FAIL format");return;
  }
  Serial.println("CLEAR");
  white();
  if(mode!="REEL") {
    offsets[count]=len;
    if(mode=="RATES") runRates(buf,offsets,count,lo,hi,frame,raw);
    else runPeak(buf,offsets,count,lo,hi,frame,raw,mode=="NATIVE",
                 mode.length()==5 ? mode[4]-'0' : 0);
    free(offsets);free(lo);
    if(!failed && speed(10)) white();
    else failed=true;
    if(failed) Serial.println("FAIL panel");
    else Serial.printf("%s DONE\n",mode.c_str());
    return;
  }
  if(!failed && speed(20)) beginBW(true,1);
  else failed=true;
  int shown=0,last=-1,late=0;
  uint32_t busy=0,tx=0,fastest=UINT32_MAX,slowest=0;
  Serial.printf("START %d\n",count);
  const uint32_t start=micros();
  while(!failed) {
    uint32_t t=micros();
    int index=reelSlot(t-start);
    if(index>=count) break;
    if(index==last) {delay(1);continue;}
    pos=offsets[index];
    if(!unpackReel(buf,len,pos,raw)) {failed=true;break;}
    scaleReel(raw,frame);
    filmPlan(frame,lo,hi);
    uint32_t send=micros();
    upload(true);
    tx+=micros()-send;
    uint32_t edge=trigger();
    ready(800);
    uint32_t end=micros();
    if(failed || end-edge<8000) {failed=true;break;}
    busy+=end-edge;
    if(end-t<fastest) fastest=end-t;
    if(end-t>slowest) slowest=end-t;
    if(reelSlot(end-start)>uint32_t(index)) late++;
    last=index;
    shown++;
    if(shown%120==0) Serial.printf("SCAN %d slot=%d us=%lu\n",shown,last,(unsigned long)(end-start));
    delay(1);
  }
  uint32_t elapsed=micros()-start;
  for(int n=0;n<4 && !failed;n++) {
    filmPlan(nullptr,lo,hi);upload(true);trigger();ready(800);
  }
  endBW();
  free(offsets);free(lo);
  Serial.printf("RESULT frames=%d slots=%d skipped=%d late=%d last=%d us=%lu busy=%lu tx=%lu min=%lu max=%lu\n",
    shown,count,count-shown,late,last,(unsigned long)elapsed,(unsigned long)busy,
    (unsigned long)tx,(unsigned long)fastest,(unsigned long)slowest);
  if(!failed && speed(10)) white();
  else failed=true;
  Serial.println(failed?"FAIL panel":"REEL DONE");
}

static void playReel(const String &mode) {
  Serial.printf("%s 2000000\n",mode.c_str());
  Serial.flush();
  Serial.updateBaudRate(2000000);
  Serial.setTimeout(6000);
  int count=Serial.readStringUntil('\n').toInt();
  int bytes=Serial.readStringUntil('\n').toInt();
  if(mode!="REEL" && (count<24 || count>576 || count%24)) {Serial.println("FAIL duration");return;}
  if(count<1 || count>5400 || bytes<1 || bytes>6800000) {Serial.println("FAIL size");return;}
  uint8_t *data=(uint8_t*)ps_malloc(bytes);
  if(!data) {Serial.println("FAIL memory");return;}
  Serial.println("SEND");
  uint32_t hash=2166136261u;
  for(int off=0;off<bytes;) {
    size_t n=bytes-off>4096?4096:bytes-off;
    if(Serial.readBytes(data+off,n)!=n) {free(data);Serial.println("FAIL transfer");return;}
    for(size_t i=0;i<n;i++) hash=(hash^data[off+i])*16777619u;
    Serial.write('K');
    off+=n;
  }
  Serial.printf("CHECK %08lx\n",(unsigned long)hash);
  if(Serial.readStringUntil('\n')=="PLAY") runReel(data,bytes,count,mode);
  free(data);
}
