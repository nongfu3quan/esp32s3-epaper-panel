from pathlib import Path
import subprocess
import tempfile

root = Path(__file__).resolve().parent
source = (root / 'MotionLab/MotionLab.ino').read_text(encoding='utf-8')
dma = source[source.index("constexpr int chunk="):source.index("static void cmd(")]
part=source[source.index('struct Test {'):source.index('static void run(')]
film = (root / 'MotionLab/film.h').read_text(encoding='utf-8')
film = film[film.index('static void filmPlan('):film.index('static void playFilm(')]
reel = (root / 'MotionLab/reel.h').read_text(encoding='utf-8')
reel = reel[:reel.index('#include "rates.h"')]
rates = (root / 'MotionLab/rates.h').read_text(encoding='utf-8')
reel += rates[:rates.index('static uint32_t probeRate(')]
peak = (root / 'MotionLab/peak.h').read_text(encoding='utf-8')
reel += peak[:peak.index('static void pushBox(')]
src="""#include <cassert>
#include <cstring>
#include <cstdint>
#include <cstdio>
#include <vector>
#include "MotionLab/clip.h"
constexpr int plane=48000,width=240,height=144,stride=30;
static uint8_t level[height][width],goal[height][width];
static uint8_t oldBits[plane],newBits[plane];
static bool failed;
static std::vector<uint8_t> sent;
static void sendBlock(const uint8_t *p,int n) {
  assert(n>0 && n<=4092);
  sent.insert(sent.end(),p,p+n);
}
"""+dma+part+film+reel+r"""
int main(){
 static uint8_t srcBox[plane];
 for(int test=0;test<30;test++) {
   memset(oldBits,0,plane);memset(newBits,0,plane);
   memset(srcBox,0,plane);
   if(test==1 || test==3 || test==5) {
     int corner=test==1?10:test==3?47989:21256;
     srcBox[corner]=255;
   }
   if(test>=7) for(int y=0;y<480;y++)
     for(int x=10;x<90;x++) if((y*100+x+test)%127==0)srcBox[y*100+x]=uint8_t(y+test);
   for(int i=0;i<plane;i++) {
     oldBits[i]=srcBox[i]&85;newBits[i]=srcBox[i]&170;
   }
   InkBox box=prepareBox();
   if(box.bytes()) {
     assert(box.right<=90 && box.x>=10 && box.y>=0 && box.bottom<=480);
     assert(box.right-box.x>=2 && box.bottom-box.y>=2);
     uint8_t w[9];box.windowBytes(w);
     assert(w[0]*256+w[1]==8*box.x && w[2]*256+w[3]==8*box.right-1);
     assert(w[4]*256+w[5]==box.y && w[6]*256+w[7]==box.bottom-1 && !w[8]);
   } else assert(test==0 || test==2 || test==4 || test==6);
   int j=0;
   for(int i=0;i<plane;i++) {
     if(i%100>=box.x && i%100<box.right && i/100>=box.y && i/100<box.bottom) {
       assert(newBits[j]==(srcBox[i]&170) && oldBits[j]==(srcBox[i]&85));
       j++;
     } else assert(!srcBox[i]);
   }
   assert(j==box.bytes());
 }
 puts("PASS changed windows, edge alignment and packed planes");
 assert(pulseFor(8,30000,30000)==1);
 for(int fps=8;fps<=10;fps++){
   for(int one=65000;one<160000;one+=1000) {
     int ticks=pulseFor(fps,one,one+40000);
     assert(ticks>=1 && ticks<=9);
     assert(ticks==1 || one+(ticks-1)*5000+6000<=1000000/fps);
     assert(ticks==9 || one+ticks*5000+6000>1000000/fps);
   }
 }
 puts("PASS rate budgets");
 static uint8_t raw[3456],canvas[plane];
 static uint8_t counters[192*144],whiteMask[3456],blackMask[3456];
 for(int limit: {3,4,5,7})for(bool small: {false,true}){
   memset(counters,0,sizeof counters);
   for(int step=0;step<2*limit+2;step++){
     memset(raw,255,sizeof raw);
     bool ink=step<=limit;
     planPeak(ink?raw:nullptr,counters,limit,whiteMask,blackMask,small);
     int expected=ink?(step<limit?step+1:limit):(step<2*limit?2*limit-step:0);
     for(auto c:counters)assert(c==expected);
     for(int i=0;i<plane;i++){
       int x=i%100,y=i/100;
       bool inside=small?(x>=38 && x<62 && y>=168 && y<312):(x>=10 && x<90);
       assert(oldBits[i]==(inside && !ink && step<=2*limit?255:0));
       assert(newBits[i]==(inside && step<limit?255:0));
     }
   }
 }
 // Irregular target changes must cancel earlier pulses before neutral.
 for(int limit: {3,4,5,7}){
   int net[8]={};
   for(int t=0;t<72;t++) {
     uint8_t target=t<64?uint8_t(t*53+7):0;
     memset(raw,target,sizeof raw);
     planPeak(raw,counters,limit,whiteMask,blackMask,false);
     for(int j=0;j<8;j++){
       int mask=128>>j;
       int goal=(target&mask)?limit:0;
       int delta=(goal>net[j])-(goal<net[j]);
       assert(bool(blackMask[0]&mask)==(delta>0));
       assert(bool(whiteMask[0]&mask)==(delta<0));
       net[j]+=delta;
       assert(counters[j]==net[j]);
       if(t==71)assert(!net[j] && !delta);
     }
   }
 }
 puts("PASS peak drive limits, reversals, saturation and neutral cleanup");
 std::vector<uint8_t> packed;
 for(int i=0;i<3456;i++){
   raw[i]=uint8_t(i);
   packed.push_back(raw[i]);
   if(!raw[i] || raw[i]==255)packed.push_back(0);
 }
 size_t pos=0;
 uint8_t out[3456];
 assert(unpackReel(packed.data(),packed.size(),pos,out));
 assert(pos==packed.size() && !memcmp(raw,out,sizeof raw));
 pos=0;
 assert(!unpackReel(packed.data(),packed.size()-1,pos,out));
 std::vector<uint8_t> overflow(28,255);
 pos=0;
 assert(!unpackReel(overflow.data(),overflow.size(),pos,out));
 scaleReel(raw,canvas);
 for(int y=0;y<480;y++)for(int x=0;x<800;x++){
   int u=(x-80)*3/10;
   bool ink=x>=80 && x<720 && (raw[y*3/10*24+u/8]&(128>>(u%8)));
   assert(ink==bool(canvas[y*100+x/8]&(128>>(x%8))));
 }
 assert(reelSlot(41666)==0 && reelSlot(41667)==1 && reelSlot(225000000)==5400);
 puts("PASS reel decode, bounds, scale and 24 Hz clock");
 static uint8_t lo[plane],hi[plane],image[plane],oldL[plane],oldH[plane];
 for (int i=0;i<plane;i++) {lo[i]=uint8_t(i);hi[i]=uint8_t(i>>8);}
 for(int limit: {3,2}) {
 if(limit==2) {memset(lo,0,plane);memset(hi,0,plane);}
 for(int t=0;t<12;t++) {
   for(int i=0;i<plane;i++) image[i]=uint8_t(i*37+t*11);
   memcpy(oldL,lo,plane); memcpy(oldH,hi,plane);
   filmPlan(t<8?image:nullptr,lo,hi,limit==2);
   for(int i=0;i<plane;i++)for(int mask=1;mask<256;mask<<=1){
     int a=!!(oldL[i]&mask)+2*!!(oldH[i]&mask);
     int b=!!(lo[i]&mask)+2*!!(hi[i]&mask);
     int target=t<8 && (image[i]&mask)?limit:0;
     assert(!!(newBits[i]&mask)==(a<target));
     assert(!!(oldBits[i]&mask)==(a>target));
     assert(b==a+(a<target)-(a>target));
     if(t==11)assert(!b && !oldBits[i] && !newBits[i]);
   }
 }
 }
 puts("PASS film masks and neutral cleanup (2 and 3 steps)");
 for(int size: {1,9,42,3999,4000,4001,4320,48000}) {
   std::vector<uint8_t> src(size);
   for(int i=0;i<size;i++) src[i]=uint8_t(i);
   sent.clear();
   sendBytes(src.data(),size);
   assert(src==sent);
 }
 puts("PASS DMA sizes and ordering");
 for(auto &t:cases){
   memset(level,0,sizeof level);
   int net[height][width]={};
   for(int i=0;i<23*t.hold+t.budget+1;i++){
     int step=i/t.hold;
     int active=plan(t,step>=23?-1:step<12?step:22-step);
     int sum=0;
     for(int j=0;j<(t.full?plane:stride*height);j++){
       assert(!(oldBits[j]&newBits[j]));
       sum+=__builtin_popcount(oldBits[j]|newBits[j]);
     }
     assert(sum==active);
     if(t.id==11) {
       for(int y=0;y<height;y++) for(int x=0;x<stride;x++) {
         int pos=(168+y)*100+35+x;
         for(int j=-1;j<=1;j++) for(int k=-1;k<=1;k++) {
           int dst=pos+j*100*height+k*stride;
           assert(oldBits[pos]==oldBits[dst] && newBits[pos]==newBits[dst]);
         }
       }
     }
     for(int y=0;y<height;y++)for(int x=0;x<width;x++){
       int j=t.full?(168+y)*100+35+x/8:y*stride+x/8;
       int bit=128>>(x%8);
       int b=!!(newBits[j]&bit),w=!!(oldBits[j]&bit);
       if(t.budget){
         int target=goal[y][x]?t.budget:0;
         assert(b==(net[y][x]<target));
         assert(w==(net[y][x]>target));
         net[y][x]+=b-w;
         assert(net[y][x]==level[y][x] && net[y][x]>=0 && net[y][x]<=t.budget);
       }else assert(b==goal[y][x] && w==!b);
     }
     if(t.budget && i==23*t.hold+t.budget)assert(!active);
   }
   printf("PASS plan %d\n",t.id);
 }
}
"""
with tempfile.TemporaryDirectory() as tmp:
    cpp = Path(tmp) / 'plancheck.cpp'
    exe = Path(tmp) / 'plancheck.exe'
    cpp.write_text(src, encoding='utf-8')
    subprocess.run(['g++', '-std=c++17', '-Wall', '-Werror', '-O2', '-I', str(root),
                    str(cpp), '-o', str(exe)], check=True)
    subprocess.run([str(exe)], check=True)
