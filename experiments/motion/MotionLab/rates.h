// R30H FRS=15, unchanged voltage. Probe only neutral masks.
static int pulseFor(int fps,uint32_t one,uint32_t nine) {
  if(nine<=one) return 1;
  for(int ticks=9;ticks>1;--ticks) {
    uint32_t estimate=one+(nine-one)*(ticks-1)/8;
    if(estimate+6000<=1000000u/fps) return ticks;
  }
  return 1;
}

static uint32_t probeRate(int ticks) {
  memset(oldBits,0,plane);memset(newBits,0,plane);
  beginBW(true,1,false,ticks);
  uint32_t start=micros();
  upload(true);
  uint32_t edge=trigger();
  ready(800);
  uint32_t end=micros();
  if(end-edge<8000) failed=true;
  endBW();
  return end-start;
}

static void runRates(uint8_t *buf,const uint32_t *offsets,int count,
                     uint8_t *lo,uint8_t *hi,uint8_t *frame,uint8_t *raw) {
  if(failed || !speed(20)) {failed=true;return;}
  uint32_t one=probeRate(1);
  if(failed) return;
  uint32_t nine=probeRate(9);
  Serial.printf("PROBE one=%lu nine=%lu\n",(unsigned long)one,(unsigned long)nine);
  for(int fps=8;fps<=10 && !failed;fps++) {
    int ticks=pulseFor(fps,one,nine);
    beginBW(true,1,false,ticks);
    memset(lo,0,2*plane);
    const int target=count*fps/24;
    auto prepare=[&](int number) {
      int index=number*24/fps;
      size_t pos=offsets[index];
      if(!unpackReel(buf,offsets[index+1],pos,raw)) {failed=true;return;}
      scaleReel(raw,frame);
      // One to three bars at the left identify the requested rate.
      for(int j=0;j<fps-7;++j) for(int y=24+32*j;y<40+32*j;y++)
        memset(frame+100*y+2,255,5);
      filmPlan(frame,lo,hi);
    };
    prepare(0);
    Serial.printf("RATE %d ticks=%d target=%d\n",fps,ticks,target);
    uint32_t start=micros(),busy=0,tx=0,peak=0;
    int late=0,shown=0;
    for(int n=0;n<target && !failed;n++) {
      uint32_t t=micros();
      upload(true);
      tx+=micros()-t;
      uint32_t edge=trigger();
      if(n+1<target) prepare(n+1);
      ready(800);
      uint32_t end=micros();
      if(failed || end-edge<8000) {failed=true;break;}
      busy+=end-edge;
      if(end-t>peak) peak=end-t;
      shown++;
      uint32_t due=start+uint32_t(shown)*1000000u/fps;
      if(int32_t(end-due)>0) late++;
      while(int32_t(due-micros())>0) delay(1);
    }
    uint32_t elapsed=micros()-start;
    Serial.printf("MEASURE fps=%d frames=%d late=%d us=%lu busy=%lu tx=%lu peak=%lu\n",
      fps,shown,late,(unsigned long)elapsed,(unsigned long)busy,(unsigned long)tx,(unsigned long)peak);
    for(int n=0;n<4 && !failed;n++) {
      filmPlan(nullptr,lo,hi);upload(true);trigger();ready(800);
    }
    endBW();
    delay(600);
  }
}
