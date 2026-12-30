// Included within namespace lab. Input: 1..120 packed 800x480 frames in PSRAM.
// Parallel two-bit counters track the commanded drive, eight pixels per byte.
static void filmPlan(const uint8_t *image,uint8_t *lo,uint8_t *hi,bool two=false) {
  for(int i=0;i<plane;i++) {
    const uint8_t a=lo[i], b=hi[i], wanted=image?image[i]:0;
    // From zero, stop at binary 10 in the faster dark mode to shorten reversals.
    const uint8_t black=wanted & ~(two?b:(a & b));
    const uint8_t whitePulse=~wanted & (a | b);
    oldBits[i]=whitePulse;
    newBits[i]=black;
    hi[i]=b ^ ((black & a) | (whitePulse & ~a));
    lo[i]=a ^ (black | whitePulse);
  }
}

static void playFilm(int fps) {
  Serial.printf("%s 2000000\n",fps==4?"DARK4":fps==3?"DARK":"VIDEO");
  Serial.flush();
  Serial.updateBaudRate(2000000);
  Serial.setTimeout(6000);
  int count=Serial.readStringUntil('\n').toInt();
  if(count<1 || count>fps*24) {Serial.println("FAIL length");return;}
  size_t len=size_t(count)*plane;
  uint8_t *movie=(uint8_t*)ps_malloc(len+2*plane);
  if(!movie) {Serial.println("FAIL memory");return;}
  uint8_t *lo=movie+len,*hi=lo+plane;
  memset(lo,0,2*plane);
  Serial.println("SEND");
  uint32_t hash=2166136261u;
  for(size_t off=0;off<len;) {
    size_t n=len-off>4096?4096:len-off;
    if(Serial.readBytes(movie+off,n)!=n) {Serial.println("FAIL transfer");free(movie);return;}
    for(size_t j=0;j<n;j++) hash=(hash^movie[off+j])*16777619u;
    off+=n;
    Serial.write('K');
  }
  Serial.printf("CHECK %08lx\n",(unsigned long)hash);
  if(Serial.readStringUntil('\n')!="PLAY") {free(movie);return;}
  Serial.println("CLEAR");
  white();
  if(failed || !speed(20)) {Serial.println("FAIL init");free(movie);return;}
  Serial.printf("START %d\n",count);
  beginBW(true,fps==5?1:5);
  filmPlan(movie,lo,hi,fps==4);
  const uint32_t period=1000000u/fps, start=micros();
  uint32_t busy=0,tx=0,late=0,longest=0;
  int shown=0;
  for(int frame=0;frame<count && !failed;frame++) {
    uint32_t t=micros();
    upload(true);
    tx+=micros()-t;
    uint32_t edge=trigger();
    if(frame+1<count) filmPlan(movie+(frame+1)*plane,lo,hi,fps==4);
    ready(800);
    uint32_t wait=micros()-edge;
    if(failed || wait<8000) {failed=true;break;}
    busy+=wait;
    if(wait>longest) longest=wait;
    shown++;
    uint32_t due=start+shown*period;
    if(int32_t(micros()-due)>0) ++late;
    while(int32_t(due-micros())>0) delay(1);
  }
  uint32_t elapsed=micros()-start;
  // Cancel at most three outstanding drives, then send a neutral frame.
  for(int n=0;n<4 && !failed;n++) {
    filmPlan(nullptr,lo,hi);upload(true);trigger();ready(800);
  }
  endBW();
  free(movie);
  Serial.printf("RESULT frames=%d us=%lu late=%lu busy=%lu peak=%lu tx=%lu\n",
    shown,(unsigned long)elapsed,(unsigned long)late,(unsigned long)busy,
    (unsigned long)longest,(unsigned long)tx);
  if(!failed && speed(10)) white();
  else failed=true;
  Serial.println(failed?"FAIL panel":"VIDEO DONE");
}
