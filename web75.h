// 板载网页控制台：WebServer 跑在 loopTask，控制指令只改标志位 / 邮箱，
// 实际动作（跳页、清缓存、抓帧、落盘、扫目录、重启）由 appTask 在安全点消费，
// 避免和排版、SPI、SD 打架。
#pragma once
#include <WebServer.h>

static WebServer web(80);

// ---------------------------------------------------------------- 快照
#define SHOT_BYTES (SCR_H * ROW_B)          // 480 * 100 = 48 KB
static uint8_t* gShotBuf = nullptr;         // PSRAM
static volatile bool gShotReq = false;      // Web 请求一次快照
static volatile bool gShotReady = false;    // appTask 已复制完
static volatile bool gQuoteClearReq = false;

// 网页改城市 / 倒计时的请求缓冲区（Web 只写这里，appTask 负责联网、落盘、重画）
// apply=1 才跳页刷新；apply=0 只存配置，不扰动屏幕
static volatile bool gCityReq = false, gCdReq = false;
static volatile bool gCityApply = false, gCdApply = false;
static char gCityBuf[40] = "";
static char gCdNameBuf[16] = "";
static char gCdDateBuf[11] = "";
static uint8_t gPayBuf = 15;

// WiFi 改配置：Web 写 cfg + 置位，appTask 落盘后重启
static volatile bool gWifiSaveReq = false;
// 轮播间隔：只改内存立刻生效，落盘交给 appTask（Web 线程不碰 SD），重启后不丢
static volatile bool gTurnSaveReq = false;

// 存储面板：目录扫描同样只能在 appTask 里做，结果放这块缓冲区
static volatile bool gFsReq = false, gFsReady = false, gLogClearReq = false;
static char gFsJson[1700] = "";
static uint64_t gSdTotal = 0, gSdUsed = 0;
static uint32_t gSdStatAt = 0;

// appTask 在帧循环的空隙里调用：把当前平面复制到 PSRAM
static void webShotTake()
{
  if (!gShotReq || !gShotBuf) return;
  gShotReq = false;
  memcpy(gShotBuf, planeBW, SHOT_BYTES);
  gShotReady = true;
}

// 网页 HTML：单文件多页签，切 tab 纯前端
static const char WEB_HTML[] PROGMEM = R"html(<!doctype html><html lang="zh"><head>
<meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1">
<title>墨水屏控制</title><style>
*{box-sizing:border-box}
body{font:15px/1.5 -apple-system,BlinkMacSystemFont,"Segoe UI",Roboto,"Noto Sans SC",sans-serif;margin:0;padding:14px 14px 34px;background:#f3f3f0;color:#1d1d1f}
h1{font-size:18px;margin:0 0 12px}
.tabs{display:flex;gap:6px;overflow-x:auto;padding-bottom:4px;margin-bottom:12px;-webkit-overflow-scrolling:touch}
.tabs button{flex:0 0 auto;border:1px solid #dcdcd6;background:#fff;border-radius:999px;padding:7px 14px;font-size:14px;color:#444}
.tabs button.on{background:#1d1d1f;border-color:#1d1d1f;color:#fff}
.card{background:#fff;border-radius:14px;padding:14px;margin-bottom:12px;box-shadow:0 1px 2px rgba(0,0,0,.06)}
.card h2{font-size:15px;margin:0 0 10px;color:#333;font-weight:600}
.grid{display:grid;grid-template-columns:repeat(2,1fr);gap:8px}
.kv{background:#f7f7f5;border-radius:10px;padding:8px 10px;min-width:0}
.kv i{display:block;font-size:12px;color:#8a8a85;font-style:normal;margin-bottom:2px}
.kv b{font-size:14px;font-weight:600;word-break:break-all}
#shot{width:100%;display:block;border:1px solid #e2e2dd;border-radius:10px;background:#fff}
.btnrow{display:flex;gap:8px;flex-wrap:wrap;margin-top:10px}
button{font-family:inherit}
.btn{border:1px solid #d8d8d2;background:#fafaf7;border-radius:10px;padding:9px 12px;font-size:14px;color:#222}
.btn.primary{background:#1d1d1f;border-color:#1d1d1f;color:#fff}
.btn:active{transform:scale(.98)}
label{display:block;font-size:13px;color:#666;margin:10px 0 4px}
input[type=text],input[type=number],input[type=date],input[type=password]{width:100%;padding:10px;border:1px solid #dcdcd6;border-radius:10px;font-size:15px;background:#fff;color:#222}
input[type=range]{width:100%;margin-top:4px}
.hint{font-size:12px;color:#8a8a85;margin-top:8px;line-height:1.5}
#msg{position:fixed;left:50%;bottom:18px;transform:translateX(-50%);background:#1d1d1f;color:#fff;padding:9px 14px;border-radius:10px;font-size:13px;opacity:0;transition:.25s;pointer-events:none;max-width:88vw}
#msg.on{opacity:1}
.pgs{display:grid;grid-template-columns:repeat(3,1fr);gap:8px;margin-top:10px}
.pgs button{border:1px solid #d8d8d2;background:#fafaf7;border-radius:10px;padding:10px 6px;font-size:14px;color:#222}
.pgs button.on{background:#1d1d1f;border-color:#1d1d1f;color:#fff}
.net{display:flex;justify-content:space-between;align-items:center;gap:8px;padding:10px 0;border-bottom:1px solid #f0f0ec}
.net:last-child{border:0}
.bar{height:9px;border-radius:6px;background:#ececea;overflow:hidden}
.bar>s{display:block;height:100%;background:#1d1d1f;text-decoration:none}
.small{font-size:12px;color:#888}
table{width:100%;border-collapse:collapse;font-size:13px}
td{padding:8px 0;border-bottom:1px solid #f2f2ee}
td:last-child{text-align:right;color:#666;white-space:nowrap}
.chip{display:inline-block;width:30px;height:30px;border-radius:8px;border:1px solid #ddd;margin-right:8px;vertical-align:middle}
</style></head><body>
<h1>7.5″ 墨水屏 · 控制台</h1>
<div class="tabs" id="tabs">
 <button data-k="st" class="on" onclick="tabTo('st')">状态</button>
 <button data-k="wx" onclick="tabTo('wx')">天气</button>
 <button data-k="cd" onclick="tabTo('cd')">倒计时</button>
 <button data-k="scr" onclick="tabTo('scr')">屏幕</button>
 <button data-k="led" onclick="tabTo('led')">灯效</button>
 <button data-k="fs" onclick="tabTo('fs')">存储</button>
</div>

<div id="p-st">
 <div class="card"><h2>设备状态</h2><div class="grid" id="cards"></div></div>
 <div class="card"><h2>屏幕实时预览<span class="small" style="float:right">10 秒自动刷新</span></h2>
  <img id="shot" src="/api/shot?t=0" alt="屏幕快照">
  <div class="pgs" id="pgs"></div>
 </div>
 <div class="card"><h2>WiFi 配网</h2>
  <div class="small" id="wifist">—</div>
  <div class="btnrow"><button class="btn" onclick="scan()">扫描附近 WiFi</button></div>
  <div id="nets"></div>
  <label>SSID</label><input type="text" id="ssid" placeholder="WiFi 名称">
  <label>密码</label><input type="password" id="pw" placeholder="开放网络留空">
  <div class="btnrow"><button class="btn primary" onclick="wifi()">保存并重启连接</button></div>
  <div class="hint">只支持 2.4G。保存后板子会重启；新配置连不上的话，只能拔卡改 /config.json（串口不受影响）。</div>
 </div>
</div>

<div id="p-wx" style="display:none">
 <div class="card"><h2>天气位置</h2>
  <label>城市名（中文）</label>
  <input type="text" id="city" placeholder="如 秦皇岛 / 唐山">
  <div class="btnrow">
   <button class="btn" onclick="setCity(0)">只保存</button>
   <button class="btn primary" onclick="setCity(1)">保存并刷新天气</button>
  </div>
  <div class="hint">经纬度由 open-meteo geocoding 解析后写进 /config.json。“只保存”不动屏幕，下次进天气页才生效。</div>
 </div>
</div>

<div id="p-cd" style="display:none">
 <div class="card"><h2>倒计时</h2>
  <label>发薪日（每月 1–28 号，遇周末提前）</label>
  <input type="number" id="pay" min="1" max="28">
  <label>自定义倒计时名称（≤5 汉字，留空用「元旦」）</label>
  <input type="text" id="cdn" maxlength="5" placeholder="如 年假">
  <label>自定义倒计时日期（留空用「元旦」）</label>
  <input type="date" id="cdd">
  <div class="btnrow">
   <button class="btn" onclick="setCd(0)">只保存</button>
   <button class="btn primary" onclick="setCd(1)">保存并跳到倒计时页</button>
  </div>
  <div class="hint">“只保存”不重画，避免改一半就把屏刷一遍。</div>
 </div>
</div>

<div id="p-scr" style="display:none">
 <div class="card"><h2>轮播与页面</h2>
  <label>翻页间隔 <span id="turnv"></span> 秒</label>
  <input type="range" id="turn" min="30" max="900" step="10">
  <div class="pgs" id="pgs2"></div>
  <div class="btnrow">
   <button class="btn" onclick="act('/api/refresh','重画当前页')">重画当前页</button>
   <button class="btn" onclick="act('/api/quote/clear','金句缓存已清')">清金句缓存</button>
   <button class="btn" onclick="act('/api/market?live=1','行情改为实时')">行情实时</button>
   <button class="btn" onclick="act('/api/market?live=0','行情回到缓存')">行情缓存</button>
   <button class="btn" onclick="shot()">立即抓帧</button>
  </div>
 </div>
</div>

<div id="p-led" style="display:none">
 <div class="card"><h2>板载灯</h2>
  <label>亮度 <span id="brightv"></span></label>
  <input type="range" id="bright" min="0" max="255" step="5">
  <label>固定颜色</label>
  <div class="btnrow" id="colors"></div>
  <div class="btnrow"><button class="btn primary" onclick="act('/api/led?color=auto','灯回到自动状态')">回到自动状态</button></div>
  <div class="hint">自动状态下：连网蓝、在线色轮循环、断网红、每推完一页白闪 120 ms。</div>
 </div>
</div>

<div id="p-fs" style="display:none">
 <div class="card"><h2>SD 卡<span class="small" style="float:right" onclick="fsLoad()">刷新</span></h2>
  <div class="bar"><s id="fbar" style="width:0"></s></div>
  <div class="small" id="flab" style="margin:8px 0 12px">读取中…</div>
  <table id="fst"></table>
  <div class="btnrow"><button class="btn" onclick="logClear()">清空日志</button></div>
  <div class="hint">只读视图，只有 /boot.log 允许清空（两代一起删）。</div>
 </div>
</div>

<div id="msg"></div>
<script>
var PAGES=['天气','日历','行情','倒计时','金句','热点'];
var COLORS=[['255,0,0','红'],['0,255,0','绿'],['0,0,255','蓝'],['255,120,0','橙'],['150,0,255','紫'],['255,255,255','白']];
var tab='st';
function q(s){return document.querySelector(s)}
function toast(t){var m=q('#msg');m.textContent=t;m.classList.add('on');clearTimeout(window._tt);window._tt=setTimeout(function(){m.classList.remove('on')},2600)}
function act(u,t){fetch(u).then(function(r){return r.text()}).then(function(x){toast(t||x);setTimeout(poll,800)}).catch(function(e){toast('失败 '+e)})}
function tabTo(k){
 tab=k;var i,bs=q('#tabs').children;
 for(i=0;i<bs.length;i++)bs[i].className=(bs[i].getAttribute('data-k')===k?'on':'');
 ['st','wx','cd','scr','led','fs'].forEach(function(x){q('#p-'+x).style.display=(x===k?'block':'none')});
 if(k==='st')shot();
 if(k==='fs')fsLoad();
}
function shot(){q('#shot').src='/api/shot?t='+Date.now()}
function card(k,v){return '<div class="kv"><i>'+k+'</i><b>'+v+'</b></div>'}
function fmtUp(s){var h=Math.floor(s/3600),m=Math.floor(s%3600/60);return (h?h+' 小时 ':'')+m+' 分 '+(s%60)+' 秒'}
function gb(b){return (b/1073741824).toFixed(1)+' GB'}
function buildPages(){
 ['pgs','pgs2'].forEach(function(id){
  var box=q('#'+id);if(box.childElementCount)return;
  PAGES.forEach(function(n,i){var b=document.createElement('button');b.setAttribute('data-n',i);b.textContent=n;
   b.onclick=function(){act('/api/page?n='+(i+1),'跳到 '+n)};box.appendChild(b)});
 });
 var cb=q('#colors');
 COLORS.forEach(function(c){var b=document.createElement('button');b.className='btn';b.textContent=c[1];
  b.onclick=function(){act('/api/led?color='+c[0],'灯：'+c[1])};cb.appendChild(b)});
}
function poll(){
 fetch('/api/state').then(function(r){return r.json()}).then(function(s){
  render(s);
 }).catch(function(){q('#cards').innerHTML='<div class="kv"><i>连接</i><b>板子没响应</b></div>'});
}
function render(s){
 q('#cards').innerHTML=
  card('当前页',PAGES[s.page]+'　'+(s.page+1)+'/6')+
  card('网络',s.ssid+' · '+s.rssi+' dBm')+
  card('IP',s.ip)+
  card('翻页间隔',s.turn+' 秒')+
  card('已运行',fmtUp(s.up))+
  card('空闲内存',Math.round(s.free/1024)+' KB')+
  card('天气位置',s.city||'—')+
  card('发薪日',s.pay+' 号')+
  card('自定义倒计时',s.cdn?(s.cdn+'　'+(s.cdd||'')):'元旦（未设置）')+
  card('SD 已用',gb(s.sdu)+' / '+gb(s.sdt));
 q('#wifist').textContent='当前 SSID：'+s.ssid+'　信号 '+s.rssi+' dBm';
 var bs=document.querySelectorAll('.pgs button');
 for(var i=0;i<bs.length;i++)bs[i].className=(+bs[i].getAttribute('data-n')===s.page?'on':'');
 var t=q('#turn'),b=q('#bright');
 if(document.activeElement!==t){t.value=s.turn;q('#turnv').textContent=s.turn;}
 if(document.activeElement!==b){b.value=s.bright;q('#brightv').textContent=s.bright;}
 if(document.activeElement!==q('#city'))q('#city').value=s.city||'';
 if(document.activeElement!==q('#pay'))q('#pay').value=s.pay||15;
 if(document.activeElement!==q('#cdn'))q('#cdn').value=s.cdn||'';
 if(document.activeElement!==q('#cdd'))q('#cdd').value=s.cdd||'';
}
function setCity(apply){
 var c=q('#city').value.trim();
 if(!c){toast('城市不能为空');return}
 act('/api/city?name='+encodeURIComponent(c)+'&apply='+(apply?1:0),apply?'正在解析经纬度并刷新天气':'已保存（未刷新屏幕）');
}
function setCd(apply){
 var p=q('#pay').value||15;
 fetch('/api/cd?pay='+encodeURIComponent(p)+'&name='+encodeURIComponent(q('#cdn').value.trim())+
  '&date='+encodeURIComponent(q('#cdd').value||'')+'&apply='+(apply?1:0))
  .then(function(r){return r.text()}).then(function(x){toast(x);setTimeout(poll,800)})
  .catch(function(e){toast('失败 '+e)});
}
function scan(){
 toast('扫描中，约 3 秒…');
 fetch('/api/wifi/scan').then(function(r){return r.json()}).then(function(a){
  if(!a.length){q('#nets').innerHTML='<div class="small" style="padding:8px 0">没扫到，确认是 2.4G 热点</div>';return}
  var h='';a.forEach(function(n){
   h+='<div class="net"><span>'+n.ssid+'</span><span class="small">'+n.rssi+' dBm'+(n.enc?' · 加密':' · 开放')+
      ' <button class="btn" style="padding:4px 9px;font-size:12px">选</button></span></div>';
  });
  q('#nets').innerHTML=h;
  [].forEach.call(q('#nets').querySelectorAll('.net'),function(row){
   row.querySelector('button').onclick=function(){q('#ssid').value=row.querySelector('span').textContent;toast('已填入 SSID')};
  });
  toast('扫到 '+a.length+' 个');
 }).catch(function(){toast('扫描失败')});
}
function wifi(){
 var s=q('#ssid').value.trim(),p=q('#pw').value;
 if(!s){toast('先填 SSID');return}
 if(!confirm('要重启并连接 '+s+' 吗？连不上只能拔 SD 卡改配置'))return;
 fetch('/api/wifi/connect?ssid='+encodeURIComponent(s)+'&pass='+encodeURIComponent(p))
  .then(function(r){return r.text()}).then(function(x){toast(x)}).catch(function(e){toast('失败 '+e)});
}
function sz(b){if(b>1073741824)return (b/1073741824).toFixed(1)+' GB';if(b>1048576)return (b/1048576).toFixed(1)+' MB';if(b>1024)return (b/1024).toFixed(1)+' KB';return b+' B'}
function fsLoad(){
 q('#fst').innerHTML='';
 q('#flab').textContent='读取中…';
 fetch('/api/fs').then(function(r){return r.json()}).then(function(o){
  if(!o.items){q('#flab').textContent='板子忙，稍后再试';return}
  var pct=o.total?(o.used/o.total*100):0;
  q('#fbar').style.width=pct.toFixed(1)+'%';
  q('#flab').textContent='已用 '+sz(o.used)+' / 共 '+sz(o.total)+'（'+pct.toFixed(1)+'%）';
  var h='';o.items.forEach(function(it){
   h+='<tr><td>'+it.n+(it.c?' <span class="small">'+it.c+' 个</span>':'')+'</td><td>'+sz(it.s)+'</td></tr>';
  });
  q('#fst').innerHTML=h;
 }).catch(function(){q('#flab').textContent='读取失败'});
}
function logClear(){
 if(!confirm('清空 /boot.log 和 /boot.log.1？'))return;
 fetch('/api/log/clear').then(function(r){return r.text()}).then(function(x){toast(x);setTimeout(fsLoad,1200)}).catch(function(e){toast('失败 '+e)});
}
q('#turn').oninput=function(){q('#turnv').textContent=this.value};
q('#turn').onchange=function(){act('/api/turn?sec='+this.value,'翻页间隔 '+this.value+' 秒')};
q('#bright').oninput=function(){q('#brightv').textContent=this.value};
q('#bright').onchange=function(){act('/api/led?bright='+this.value,'亮度 '+this.value)};
buildPages();poll();
setInterval(poll,3000);
setInterval(function(){if(tab==='st')shot()},10000);
</script></body></html>)html";

// ---------------------------------------------------------------- BMP 输出
// 800x480 1bpp，底行在前；planeBW 里 1=白、0=黑，调色板 index0 黑 / index1 白。
// 拼成一整块再发：原来 480 次 sendContent（每行一次），现在一次 48 KB。
static uint8_t* gShotFile = nullptr;             // 62 B 头 + 48 KB 像素，PSRAM

static void handleShot()
{
  if (!gShotBuf) { web.send(503, "text/plain", "no psram buffer"); return; }
  gShotReady = false;
  gShotReq = true;
  uint32_t t0 = millis();
  // 等 appTask 复制平面；这期间把灯继续跑起来，别让网页点一下灯就僵住
  while (!gShotReady && millis() - t0 < 7000) { ledTick(); delay(20); }
  // 超时也照发：gShotBuf 里是上一次的快照，宁可给旧帧也别让网页显示破图
  if (!gShotReady) Serial.println("web: shot stale (appTask busy)");

  if (!gShotFile) {
    gShotFile = (uint8_t*)heap_caps_malloc(SHOT_BYTES + 62, MALLOC_CAP_SPIRAM);
    if (!gShotFile) { web.send(507, "text/plain", "no psram file buffer"); return; }
  }

  const uint32_t rowB = ROW_B;                    // 100
  const uint32_t imgBytes = rowB * SCR_H;         // 48000
  const uint32_t fileSize = 62 + imgBytes;
  uint8_t* f = gShotFile;
  memset(f, 0, 62);
  f[0] = 'B'; f[1] = 'M';
  auto put32 = [](uint8_t* p, uint32_t v) { p[0] = v & 0xFF; p[1] = (v >> 8) & 0xFF; p[2] = (v >> 16) & 0xFF; p[3] = (v >> 24) & 0xFF; };
  auto put16 = [](uint8_t* p, uint16_t v) { p[0] = v & 0xFF; p[1] = (v >> 8) & 0xFF; };
  put32(f + 2, fileSize);
  put32(f + 10, 62);                              // 像素数据偏移
  put32(f + 14, 40);                              // BITMAPINFOHEADER
  put32(f + 18, SCR_W);                           // 宽
  put32(f + 22, SCR_H);                           // 高（正数=底行在前）
  put16(f + 26, 1);                               // planes
  put16(f + 28, 1);                               // bpp
  put32(f + 34, imgBytes);
  put32(f + 38, 2835); put32(f + 42, 2835);       // 72 dpi
  put32(f + 46, 2);                               // 调色板 2 色
  f[54] = 0; f[55] = 0; f[56] = 0; f[57] = 0;                    // 黑
  f[58] = 255; f[59] = 255; f[60] = 255; f[61] = 0;              // 白

  for (int y = 0; y < SCR_H; y++)                 // 平面第 y 行 -> 文件倒数第 y 行
    memcpy(f + 62 + (size_t)(SCR_H - 1 - y) * rowB, gShotBuf + (size_t)y * rowB, rowB);

  web.setContentLength(fileSize);
  web.send(200, "image/bmp", "");
  web.sendContent((const char*)f, fileSize);
  gShotReady = false;
}

// ---------------------------------------------------------------- 状态
// 城市名、倒计时名都是用户手输的，里面一个引号就能把整条 JSON 弄坏
static void jsonEsc(const char* src, char* dst, size_t n)
{
  size_t o = 0;
  if (!src || n == 0) { if (n) dst[0] = 0; return; }
  for (const char* p = src; *p && o + 7 < n; p++) {
    unsigned char c = (unsigned char)*p;
    if (c == '"' || c == '\\') { dst[o++] = '\\'; dst[o++] = (char)c; }
    else if (c == '\n') { dst[o++] = '\\'; dst[o++] = 'n'; }
    else if (c == '\r') { dst[o++] = '\\'; dst[o++] = 'r'; }
    else if (c == '\t') { dst[o++] = '\\'; dst[o++] = 't'; }
    else if (c < 0x20) { o += (size_t)snprintf(dst + o, n - o, "\\u%04x", c); }
    else dst[o++] = (char)c;
  }
  dst[o] = 0;
}

static void handleState()
{
  char cCity[64], cName[32], cSsid[48];
  jsonEsc(cfg.city, cCity, sizeof(cCity));
  jsonEsc(cfg.cdName, cName, sizeof(cName));
  jsonEsc(cfg.ssid, cSsid, sizeof(cSsid));
  char buf[640];
  snprintf(buf, sizeof(buf),
           "{\"page\":%d,\"name\":\"%s\",\"turn\":%u,\"rssi\":%d,\"ip\":\"%s\","
           "\"bright\":%u,\"free\":%u,\"ink\":%lu,\"pre\":%d,\"up\":%lu,"
           "\"city\":\"%s\",\"pay\":%u,\"cdn\":\"%s\",\"cdd\":\"%s\",\"lat\":%.3f,\"lon\":%.3f,"
           "\"ssid\":\"%s\",\"sdt\":%llu,\"sdu\":%llu}",
           page, PAGE_NAMES[page], (unsigned)cfg.turn, (int)WiFi.RSSI(),
           WiFi.localIP().toString().c_str(), (unsigned)gLedBright,
           (unsigned)ESP.getFreeHeap(), (unsigned long)blackPixels(),
           (int)gReadyPage, (unsigned long)(millis() / 1000),
           cCity, (unsigned)cfg.payday, cName, cfg.cdDate, cfg.lat, cfg.lon,
           cSsid, (unsigned long long)gSdTotal, (unsigned long long)gSdUsed);
  web.send(200, "application/json", buf);
}

// ---------------------------------------------------------------- 天气 / 倒计时
// 天气位置：只填城市名，经纬度由 open-meteo geocoding 解析
static void handleCity()
{
  String s = web.hasArg("name") ? web.arg("name") : String("");
  s.trim();
  if (s.length() == 0 || s.length() >= sizeof(gCityBuf)) {
    web.send(400, "text/plain", "city name 1..39 bytes");
    return;
  }
  snprintf(gCityBuf, sizeof(gCityBuf), "%s", s.c_str());
  gCityApply = web.hasArg("apply") ? (web.arg("apply").toInt() != 0) : true;
  gCityReq = true;
  web.send(200, "text/plain", gCityApply ? "已提交：解析经纬度并刷新天气页"
                                         : "已保存：下次进天气页生效");
}

// 倒计时：发薪日（1..28）+ 自定义事件（名称可选，日期 YYYY-MM-DD 可空=用元旦）
static void handleCd()
{
  int pay = web.hasArg("pay") ? web.arg("pay").toInt() : (int)cfg.payday;
  if (pay < 1 || pay > 28) { web.send(400, "text/plain", "pay 1..28"); return; }

  String nm = web.hasArg("name") ? web.arg("name") : String("");
  nm.trim();
  if (nm.length() >= sizeof(gCdNameBuf)) { web.send(400, "text/plain", "name too long (<=15 bytes)"); return; }

  String dt = web.hasArg("date") ? web.arg("date") : String("");
  dt.trim();
  if (dt.length() > 0) {
    int y = 0, m = 0, d = 0;
    if (sscanf(dt.c_str(), "%d-%d-%d", &y, &m, &d) != 3 || y < 2020 || y > 2100 ||
        m < 1 || m > 12 || d < 1 || d > 31) {
      web.send(400, "text/plain", "date must be YYYY-MM-DD");
      return;
    }
  }
  if (dt.length() >= sizeof(gCdDateBuf)) { web.send(400, "text/plain", "date too long"); return; }

  snprintf(gCdNameBuf, sizeof(gCdNameBuf), "%s", nm.c_str());
  snprintf(gCdDateBuf, sizeof(gCdDateBuf), "%.10s", dt.c_str());   // 缓冲只有 11 B：YYYY-MM-DD + NUL
  gPayBuf = (uint8_t)pay;
  gCdApply = web.hasArg("apply") ? (web.arg("apply").toInt() != 0) : true;
  gCdReq = true;
  web.send(200, "text/plain", gCdApply ? "已保存：跳到倒计时页" : "已保存：未重画屏幕");
}

// ---------------------------------------------------------------- 存储面板
static uint32_t fsFileSize(const char* p)
{
  if (!SD.exists(p)) return 0;
  File f = SD.open(p, FILE_READ);
  if (!f) return 0;
  uint32_t s = (uint32_t)f.size();
  f.close();
  return s;
}

static uint32_t fsDirSum(const char* dir, int* cnt)
{
  File d = SD.open(dir);
  if (!d || !d.isDirectory()) { if (d) d.close(); return 0; }
  uint32_t sum = 0; int n = 0;
  File e = d.openNextFile();
  while (e) {
    if (!e.isDirectory()) { sum += (uint32_t)e.size(); n++; }
    e.close();
    e = d.openNextFile();
  }
  d.close();
  if (cnt) *cnt = n;
  return sum;
}

// 只在 appTask 里跑：扫目录期间没人碰 SD
static void webFsPrepare()
{
  gFsReq = false;
  gSdTotal = SD.totalBytes();
  gSdUsed  = SD.usedBytes();
  gSdStatAt = millis();

  int fn = 0, qn = 0;
  uint32_t fonts = fsDirSum("/fonts", &fn);
  uint32_t quotes = fsDirSum("/quotes", &qn);
  uint32_t cfgSz = fsFileSize("/config.json");
  uint32_t cache = fsFileSize("/quotes/cache.txt");
  uint32_t logSz = fsFileSize("/boot.log") + fsFileSize("/boot.log.1");

  char t0[24], t1[24];
  snprintf(t0, sizeof(t0), "%llu", (unsigned long long)gSdTotal);
  snprintf(t1, sizeof(t1), "%llu", (unsigned long long)gSdUsed);
  String o = "{\"total\":" + String(t0) + ",\"used\":" + String(t1) + ",\"items\":[";
  o += "{\"n\":\"/config.json\",\"s\":" + String((unsigned long)cfgSz) + "},";
  o += "{\"n\":\"/fonts\",\"s\":" + String((unsigned long)fonts) + ",\"c\":" + String(fn) + "},";
  o += "{\"n\":\"/quotes\",\"s\":" + String((unsigned long)quotes) + ",\"c\":" + String(qn) + "},";
  o += "{\"n\":\"/quotes/cache.txt\",\"s\":" + String((unsigned long)cache) + "},";
  o += "{\"n\":\"/boot.log\",\"s\":" + String((unsigned long)logSz) + "}";
  o += "]}";
  snprintf(gFsJson, sizeof(gFsJson), "%s", o.c_str());
  gFsReady = true;
  Serial.printf("web: fs total=%llu used=%llu fonts=%lu(%d) quotes=%lu(%d)\n",
                (unsigned long long)gSdTotal, (unsigned long long)gSdUsed,
                (unsigned long)fonts, fn, (unsigned long)quotes, qn);
}

static void handleFs()
{
  gFsReady = false;
  gFsReq = true;
  uint32_t t0 = millis();
  while (!gFsReady && millis() - t0 < 6000) { ledTick(); delay(10); }   // 等 appTask，灯照跑
  if (!gFsReady) { web.send(202, "application/json", "{\"items\":null}"); return; }
  web.send(200, "application/json", gFsJson);
}

// 删卡上的文件只能在 appTask 里做：这里置位并等它回话
static void handleLogClear()
{
  gLogClearReq = true;
  uint32_t t0 = millis();
  while (gLogClearReq && millis() - t0 < 4000) { ledTick(); delay(10); }
  web.send(200, "text/plain", gLogClearReq ? "设备忙，稍后再试" : "日志已清空");
}

// ---------------------------------------------------------------- WiFi
static void handleWifiScan()
{
  int n = WiFi.scanNetworks(false, true);      // 同步扫，约 3 s；loopTask 卡这一会儿无妨
  if (n < 0) n = 0;
  String o = "[";
  int cnt = 0;
  for (int i = 0; i < n && cnt < 25; i++) {
    String ss = WiFi.SSID(i);
    if (ss.length() == 0) continue;
    String safe;
    for (size_t k = 0; k < ss.length(); k++) {
      char c = ss[k];
      if (c == '"' || c == '\\') continue;
      safe += c;
    }
    if (safe.length() == 0) continue;
    if (cnt) o += ",";
    o += "{\"ssid\":\"" + safe + "\",\"rssi\":" + String(WiFi.RSSI(i)) +
         ",\"enc\":" + String(WiFi.encryptionType(i) == WIFI_AUTH_OPEN ? 0 : 1) + "}";
    cnt++;
  }
  o += "]";
  WiFi.scanDelete();
  web.send(200, "application/json", o);
}

static void handleWifiConnect()
{
  String s = web.hasArg("ssid") ? web.arg("ssid") : String("");
  String p = web.hasArg("pass") ? web.arg("pass") : String("");
  s.trim();
  if (s.length() == 0 || s.length() >= sizeof(cfg.ssid)) { web.send(400, "text/plain", "ssid 1..32 bytes"); return; }
  if (p.length() >= sizeof(cfg.pass)) { web.send(400, "text/plain", "pass too long"); return; }
  if (s == String(cfg.ssid) && p == String(cfg.pass)) { web.send(200, "text/plain", "配置没变，不重启"); return; }

  snprintf(cfg.ssid, sizeof(cfg.ssid), "%s", s.c_str());
  snprintf(cfg.pass, sizeof(cfg.pass), "%s", p.c_str());
  gWifiSaveReq = true;                          // 落盘 + 重启交给 appTask
  web.send(200, "text/plain", "已保存：" + s + "，设备正在重启，约 15 秒后重新访问");
}

// ---------------------------------------------------------------- appTask 侧落地
// appTask 在每帧开头调用：解析城市、回写 config.json、跳页刷新
static void webApplyPending()
{
  if (millis() - gSdStatAt > 10000) {           // SD 用量定期刷新，省得每个网页请求都碰卡
    gSdStatAt = millis();
    gSdTotal = SD.totalBytes();
    gSdUsed  = SD.usedBytes();
  }

  if (gFsReq) webFsPrepare();
  if (gLogClearReq) { gLogClearReq = false; sdClearLog(); }
  if (gTurnSaveReq) { gTurnSaveReq = false; cfgSaveSd(); }

  if (gCityReq) {
    gCityReq = false;
    float lat = cfg.lat, lon = cfg.lon;
    if (WiFi.status() != WL_CONNECTED) wifiJoin(10);
    if (geocodeCity(gCityBuf, lat, lon)) {
      snprintf(cfg.city, sizeof(cfg.city), "%s", gCityBuf);
      cfg.lat = lat;
      cfg.lon = lon;
      lastWx = 0;                       // 强制下次进天气页重新拉
      wxFresh = false;                  // lastWx=0 在开机 10 分钟内骗不过 TTL，这个才稳
      wxFailAt = 0;                     // 上一次失败也别拦住这次
      bool ok = cfgSaveSd();
      dropPrefetch();                   // 天气页内容变了，旧预渲染帧不能再顶上来
      if (gCityApply) {
        page = 0;                       // 直接跳到天气页看结果
        skipWait = true;
      }
      Serial.printf("web: city=%s lat=%.2f lon=%.2f saved=%d apply=%d\n",
                    cfg.city, lat, lon, (int)ok, (int)gCityApply);
    } else {
      Serial.println("web: geocode FAIL, city unchanged");
    }
  }
  if (gCdReq) {
    gCdReq = false;
    cfg.payday = gPayBuf;
    snprintf(cfg.cdName, sizeof(cfg.cdName), "%s", gCdNameBuf);
    snprintf(cfg.cdDate, sizeof(cfg.cdDate), "%s", gCdDateBuf);
    bool ok = cfgSaveSd();
    dropPrefetch();                     // 倒计时页内容变了
    if (gCdApply) {                     // 只保存就不动屏，避免改一半就把屏刷一遍
      page = 3;
      skipWait = true;
    }
    Serial.printf("web: payday=%u cd=%s %s saved=%d apply=%d\n",
                  (unsigned)cfg.payday, cfg.cdName, cfg.cdDate, (int)ok, (int)gCdApply);
  }
  if (gWifiSaveReq) {
    gWifiSaveReq = false;
    bool ok = cfgSaveSd();
    Serial.printf("web: wifi ssid=%s saved=%d, restarting\n", cfg.ssid, (int)ok);
    delay(1200);                        // 让 HTTP 响应先发出去，appTask 卡住不影响 loopTask
    ESP.restart();
  }
}

static void handlePage()
{
  int n = web.hasArg("n") ? web.arg("n").toInt() : 0;
  if (n < 1 || n > PAGE_COUNT) { web.send(400, "text/plain", "n must be 1..6"); return; }
  page = n - 1;
  skipWait = true;
  char buf[40];
  snprintf(buf, sizeof(buf), "jump -> %s", PAGE_NAMES[page]);
  web.send(200, "text/plain", buf);
}

static void handleTurn()
{
  int s = web.hasArg("sec") ? web.arg("sec").toInt() : 0;
  if (s < 30 || s > 3600) { web.send(400, "text/plain", "sec must be 30..3600"); return; }
  cfg.turn = s;
  gTurnSaveReq = true;                  // appTask 里写进 /config.json，重启不丢
  char buf[48];
  snprintf(buf, sizeof(buf), "turn=%d s (saved)", s);
  web.send(200, "text/plain", buf);
}

static void handleRefresh()
{
  dropPrefetch();                       // 不留旧帧，否则"刷新"会拿预渲染的旧内容顶上去
  wxFresh = false;                      // 天气也真刷一遍，不是拿 10 分钟内的旧值重画
  wxFailAt = 0;
  skipWait = true;
  web.send(200, "text/plain", "redraw");
}

static void handleMarket()
{
  bool live = web.hasArg("live") ? (web.arg("live").toInt() != 0) : !gForceLive;
  gForceLive = live;
  web.send(200, "text/plain", live ? "行情：实时" : "行情：缓存");
}

static void handleQuoteClear()
{
  gQuoteClearReq = true;          // 真正的删文件留给 appTask，别在 Web 线程动 SD
  web.send(200, "text/plain", "金句缓存清空中");
}

static void handleLed()
{
  if (web.hasArg("bright")) {
    int v = web.arg("bright").toInt();
    if (v < 0 || v > 255) { web.send(400, "text/plain", "bright 0..255"); return; }
    gLedBright = (uint8_t)v;      // ledTick 下一拍就用新值
    gLedRefreshReq = true;
    char buf[32];
    snprintf(buf, sizeof(buf), "bright=%d", v);
    web.send(200, "text/plain", buf);
    return;
  }
  String c = web.hasArg("color") ? web.arg("color") : String("");
  if (c == "auto") { ledAutoReq(); web.send(200, "text/plain", "灯：自动"); return; }
  int r = 0, g = 0, b = 0;
  if (sscanf(c.c_str(), "%d,%d,%d", &r, &g, &b) == 3) {
    ledManualColor((uint8_t)constrain(r, 0, 255), (uint8_t)constrain(g, 0, 255), (uint8_t)constrain(b, 0, 255));
    web.send(200, "text/plain", "灯：固定色");
    return;
  }
  web.send(400, "text/plain", "use color=r,g,b or color=auto");
}

static void handleRoot()
{
  web.send_P(200, "text/html", WEB_HTML);
}

static void webBegin()
{
  if (!gShotBuf) gShotBuf = (uint8_t*)heap_caps_malloc(SHOT_BYTES, MALLOC_CAP_SPIRAM);
  if (gShotBuf) memset(gShotBuf, 0xFF, SHOT_BYTES);   // 首帧没抓到时先给一张白纸
  gSdTotal = SD.totalBytes();
  gSdUsed  = SD.usedBytes();
  gSdStatAt = millis();
  web.on("/", handleRoot);
  web.on("/api/state", handleState);
  web.on("/api/shot", handleShot);
  web.on("/api/page", handlePage);
  web.on("/api/refresh", handleRefresh);
  web.on("/api/turn", handleTurn);
  web.on("/api/market", handleMarket);
  web.on("/api/quote/clear", handleQuoteClear);
  web.on("/api/led", handleLed);
  web.on("/api/city", handleCity);
  web.on("/api/cd", handleCd);
  web.on("/api/wifi/scan", handleWifiScan);
  web.on("/api/wifi/connect", handleWifiConnect);
  web.on("/api/fs", handleFs);
  web.on("/api/log/clear", handleLogClear);
  web.onNotFound([]() { web.send(404, "text/plain", "404"); });
  web.begin();
  Serial.printf("web: http://%s/ shot=%s heap=%u\n",
                WiFi.localIP().toString().c_str(),
                gShotBuf ? "psram ok" : "FAIL",
                (unsigned)ESP.getFreeHeap());
}

static void webTick()
{
  web.handleClient();
}
