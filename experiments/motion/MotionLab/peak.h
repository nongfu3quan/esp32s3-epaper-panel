// Unpaced tests. Column bounds are in bytes, end coordinates exclusive.
struct InkBox {
  int x,y,right,bottom;
  int bytes() const {return (right-x)*(bottom-y);}
  void windowBytes(uint8_t *p) const {
    int x0=x*8, x1=right*8-1, y1=bottom-1;
    p[0]=x0>>8;p[1]=x0;p[2]=x1>>8;p[3]=x1;
    p[4]=y>>8;p[5]=y;p[6]=y1>>8;p[7]=y1;p[8]=0;
  }
  void pack(uint8_t *p) const {
    int n=right-x;
    for(int i=y;i<bottom;i++)
      memmove(p+(i-y)*n,p+100*i+x,n);
  }
};

// Include outstanding pulses on static pixels as well as changed input.
static InkBox prepareBox() {
  int left=100,right=0,top=480,bottom=0;
  for(int y=0;y<480;y++) {
    int first=100,last=-1;
    for(int x=10;x<90;x++) {
      int i=y*100+x;
      if(oldBits[i] | newBits[i]) {
        if(first==100) first=x;
        last=x;
      }
    }
    if(last<0) continue;
    if(first<left) left=first;
    if(last+1>right) right=last+1;
    if(top==480) top=y;
    bottom=y+1;
  }
  if(!right) return {0,0,0,0};
  if(right-left==1) {if(right<90) right++;else left--;}
  if(bottom-top==1) {if(bottom<480) bottom++;else top--;}
  InkBox box={left,top,right,bottom};
  box.pack(oldBits);
  box.pack(newBits);
  return box;
}

// Count pulses at source resolution. Scale both binary masks identically.
// Fixed pixels receive at most 14..16 drive ticks, then remain neutral.
static void planPeak(const uint8_t *image,uint8_t *levels,int limit,
                     uint8_t *whiteMask,uint8_t *blackMask,bool small) {
  for(int i=0;i<3456;i++) {
    uint8_t w=0,b=0,want=image?image[i]:0;
    for(int bit=0;bit<8;bit++) {
      uint8_t mask=128>>bit;
      uint8_t &v=levels[8*i+bit];
      if(want&mask) {
        if(v<limit) {++v;b|=mask;}
      } else if(v) {--v;w|=mask;}
    }
    whiteMask[i]=w;
    blackMask[i]=b;
  }
  if(small) {
    memset(oldBits,0,plane);memset(newBits,0,plane);
    for(int y=0;y<144;y++) {
      int row=(168+y)*100+38;
      memcpy(oldBits+row,whiteMask+24*y,24);
      memcpy(newBits+row,blackMask+24*y,24);
    }
  } else {
    scaleReel(whiteMask,oldBits);
    scaleReel(blackMask,newBits);
  }
}

static void pushBox(const InkBox &box) {
  uint8_t w[9];
  box.windowBytes(w);
  cmd(0x90,w,9);
  cmd(0x10,oldBits,box.bytes());
  cmd(0x13,newBits,box.bytes());
  cmd(0x90,w,9);
}

static void runPeak(uint8_t *buf,const uint32_t *offsets,int count,
                    uint8_t *levels,uint8_t *whiteMask,uint8_t *blackMask,uint8_t *raw,
                    bool small,int selected) {
  constexpr int lengths[]={4,3,2,5}, limits[]={4,5,7,3};
  for(int test=1;test<=4 && !failed;test++) {
    if(selected && test!=selected) continue;
    const int ticks=lengths[test-1], limit=limits[test-1];
    if(!speed(10)) {failed=true;return;}
    label(test,true);
    if(failed || !speed(20)) {failed=true;return;}
    memset(levels,0,192*144);
    beginBW(true,1,false,ticks);
    // Seed both RAMs as white. 00 is neutral, including the margin.
    memset(oldBits,0,plane); memset(newBits,0,plane);
    upload(true);trigger();ready(800);
    if(failed) {endBW();return;}
    Serial.printf("PASS %d width=%d ticks=%d limit=%d\n",test,small?192:640,ticks,limit);
    auto prepare=[&](int n)->InkBox {
      size_t pos=offsets[n];
      if(!unpackReel(buf,offsets[n+1],pos,raw)) {failed=true;return {0,0,0,0};}
      planPeak(raw,levels,limit,whiteMask,blackMask,small);
      return prepareBox();
    };
    uint32_t shortest=UINT32_MAX,longest=0,tx=0,bytes=0,prep=0;
    int shown=0,over24=0;
    const uint32_t start=micros();
    uint32_t last=start;
    InkBox box=prepare(0);
    for(int n=0;n<count && !failed;n++) {
      uint32_t t=micros();
      bool active=box.bytes()>0;
      if(active) {
        bytes+=box.bytes()*2;
        pushBox(box);
        tx+=micros()-t;
      }
      uint32_t edge=active?trigger():0;
      uint32_t p=micros();
      if(n+1<count && !failed) box=prepare(n+1);
      prep+=micros()-p;
      if(!active) continue;
      ready(800);
      uint32_t end=micros();
      if(failed || end-edge<8000) {failed=true;break;}
      uint32_t step=end-last;
      last=end;
      if(step<shortest) shortest=step;
      if(step>longest) longest=step;
      if(step>41666) over24++;
      shown++;
    }
    uint32_t elapsed=micros()-start;
    Serial.printf("PEAK id=%d input=%d frames=%d us=%lu min=%lu max=%lu over24=%d tx=%lu prep=%lu bytes=%lu\n",
      test,count,shown,(unsigned long)elapsed,(unsigned long)(shown?shortest:0),
      (unsigned long)longest,over24,(unsigned long)tx,(unsigned long)prep,(unsigned long)bytes);
    // Return to white and send a neutral frame before switching modes.
    for(int i=0;i<=limit && !failed;i++) {
      planPeak(nullptr,levels,limit,whiteMask,blackMask,small);
      upload(true);
      trigger();ready(800);
    }
    endBW();
    delay(400);
  }
}
