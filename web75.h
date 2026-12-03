// 板载网页控制台：WebServer 跑在 loopTask，控制指令只改标志位 / 邮箱，
// 实际动作（跳页、清缓存、抓帧）由 appTask 在安全点消费，避免和排版、SPI 打架。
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
static volatile bool gCityReq = false, gCdReq = false;
static char gCityBuf[40] = "";
static char gCdNameBuf[16] = "";
static char gCdDateBuf[11] = "";
static uint8_t gPayBuf = 15;

// appTask 在帧循环的空隙里调用：把当前平面复制到 PSRAM
static void webShotTake()
{
  if (!gShotReq || !gShotBuf) return;
  gShotReq = false;
  memcpy(gShotBuf, planeBW, SHOT_BYTES);
  gShotReady = true;
}

// ---------------------------------------------------------------- 页面 HTML
static const char WEB_HTML[] PROGMEM = R"html(<!doctype html><html lang="zh"><head>
<meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1">
<title>墨水屏控制</title><style>
body{font:15px/1.5 -apple-system,BlinkMacSystemFont,"Segoe UI",Roboto,"Noto Sans SC",sans-serif;margin:0;padding:16px;background:#f4f4f2;color:#222}
h1{font-size:19px;margin:0 0 10px}
.card{background:#fff;border-radius:12px;padding:12px;margin-bottom:12px;box-shadow:0 1px 3px rgba(0,0,0,.08)}
#st{display:grid;grid-template-columns:repeat(2,1fr);gap:4px 10px;font-size:13px;color:#555}
#st b{color:#111;font-weight:600}
#shot{width:100%;display:block;border:1px solid #ddd;border-radius:8px;background:#fff}
.rows{display:grid;grid-template-columns:repeat(3,1fr);gap:8px;margin-top:10px}
button{border:1px solid #d6d6d2;background:#fafafa;border-radius:9px;padding:9px 10px;font-size:14px;color:#222}
button.on{background:#222;color:#fff;border-color:#222}
button:active{transform:scale(.98)}
label{display:block;margin:10px 0 2px;font-size:13px;color:#555}
input[type=range]{width:100%}
.row2{display:grid;grid-template-columns:repeat(2,1fr);gap:8px;margin-top:10px}
#msg{font-size:12px;color:#888;min-height:16px}
</style></head><body>
<h1>7.5″ 墨水屏 · 网页控制</h1>
<div class="card"><div id="st">读取中…</div></div>
<div class="card"><img id="shot" src="/api/shot?t=0" alt="屏幕快照">
 <div class="rows" id="pages"></div>
 <div id="msg"></div></div>
<div class="card">
 <label>天气位置（城市名）</label>
 <div class="row2" style="grid-template-columns:2fr 1fr">
  <input id="city" placeholder="如 秦皇岛 / 唐山" style="padding:9px;border:1px solid #d6d6d2;border-radius:9px;font-size:14px">
  <button onclick="setCity()">保存并刷新</button>
 </div>
 <div style="font-size:12px;color:#888;margin-top:6px">填中文城市名即可，经纬度由 geocoding 解析，保存到 /config.json</div>
</div>
<div class="card">
 <label>倒计时 · 发薪日（每月几号）</label>
 <input type="number" id="pay" min="1" max="28" style="width:100%;padding:9px;border:1px solid #d6d6d2;border-radius:9px;font-size:14px">
 <label>自定义倒计时名称（留空则用「元旦」）</label>
 <input id="cdn" maxlength="5" placeholder="如 年假" style="width:100%;padding:9px;border:1px solid #d6d6d2;border-radius:9px;font-size:14px">
 <label>自定义倒计时日期（留空则用「元旦」）</label>
 <input type="date" id="cdd" style="width:100%;padding:9px;border:1px solid #d6d6d2;border-radius:9px;font-size:14px">
 <div class="rows" style="grid-template-columns:1fr">
  <button onclick="saveCd()">保存并重画</button>
 </div>
</div>
<div class="card">
 <label>翻页间隔 <span id="turnv"></span> 秒</label>
 <input type="range" id="turn" min="30" max="900" step="10">
 <label>指示灯亮度 <span id="brightv"></span></label>
 <input type="range" id="bright" min="0" max="255" step="5">
 <div class="row2">
  <button onclick="api('/api/refresh')">重画当前页</button>
  <button onclick="api('/api/quote/clear')">清金句缓存</button>
  <button onclick="api('/api/market?live=1')">强制实时行情</button>
  <button onclick="api('/api/market?live=0')">回到缓存行情</button>
  <button onclick="api('/api/led?color=auto')">灯回自动状态</button>
  <button onclick="api('/api/shot')">立即抓帧</button>
 </div>
</div>
<script>
var PAGES=['天气','日历','行情','倒计时','金句','热点'];
var cur=-1,lastState=null;
function api(u){return fetch(u).then(r=>r.text()).then(t=>{msg(t);load();}).catch(e=>msg('失败 '+e));}
function msg(t){document.getElementById('msg').textContent=t;}
function jump(n){api('/api/page?n='+(n+1));}
function buildPages(){
 var box=document.getElementById('pages');
 if(box.childElementCount===PAGES.length)return;
 PAGES.forEach(function(n,i){var b=document.createElement('button');b.textContent=n;b.onclick=function(){jump(i)};box.appendChild(b)});
}
function state(){
 fetch('/api/state').then(r=>r.json()).then(s=>{
  lastState=s;buildPages();
  document.getElementById('st').innerHTML=
   '<div>页面 <b>'+s.name+'</b> ('+(s.page+1)+'/6)</div>'+
   '<div>IP <b>'+s.ip+'</b></div>'+
   '<div>信号 <b>'+s.rssi+' dBm</b></div>'+
   '<div>已运行 <b>'+Math.floor(s.up/60)+' 分</b></div>'+
   '<div>翻页 <b>'+s.turn+' s</b></div>'+
   '<div>墨量 <b>'+s.ink+'</b></div>'+
   '<div>剩余堆 <b>'+Math.round(s.free/1024)+' KB</b></div>'+
   '<div>预渲染 <b>'+(s.pre>=0?PAGES[s.pre]:'—')+'</b></div>';
  var btns=document.querySelectorAll('#pages button');
  for(var i=0;i<btns.length;i++)btns[i].className=(i===s.page?'on':'');
  var t=document.getElementById('turn'),b=document.getElementById('bright');
  if(document.activeElement!==t){t.value=s.turn;document.getElementById('turnv').textContent=s.turn;}
  if(document.activeElement!==b){b.value=s.bright;document.getElementById('brightv').textContent=s.bright;}
  var ci=document.getElementById('city'),pp=document.getElementById('pay'),
      cn=document.getElementById('cdn'),cd=document.getElementById('cdd');
  if(document.activeElement!==ci)ci.value=s.city||'';
  if(document.activeElement!==pp)pp.value=s.pay||15;
  if(document.activeElement!==cn)cn.value=s.cdn||'';
  if(document.activeElement!==cd)cd.value=s.cdd||'';
 }).catch(e=>{document.getElementById('st').textContent='板子没响应';});
}
function setCity(){
 var c=document.getElementById('city').value.trim();
 if(!c){msg('城市不能为空');return;}
 api('/api/city?name='+encodeURIComponent(c));
}
function saveCd(){
 var pay=document.getElementById('pay').value||15;
 var nm=document.getElementById('cdn').value.trim();
 var dt=document.getElementById('cdd').value||'';
 api('/api/cd?pay='+encodeURIComponent(pay)+'&name='+encodeURIComponent(nm)+'&date='+encodeURIComponent(dt));
}
function load(){state();var img=document.getElementById('shot');img.src='/api/shot?t='+Date.now();}
document.getElementById('turn').onchange=function(){api('/api/turn?sec='+this.value)};
document.getElementById('turn').oninput=function(){document.getElementById('turnv').textContent=this.value};
document.getElementById('bright').onchange=function(){api('/api/led?bright='+this.value)};
document.getElementById('bright').oninput=function(){document.getElementById('brightv').textContent=this.value};
state();setInterval(state,3000);setInterval(function(){var t=Date.now();document.getElementById('shot').src='/api/shot?t='+t;},8000);
</script></body></html>)html";

// ---------------------------------------------------------------- BMP 输出
// 800x480 1bpp，底行在前；planeBW 里 1=白、0=黑，调色板 index0 黑 / index1 白
static void handleShot()
{
  if (!gShotBuf) { web.send(503, "text/plain", "no psram buffer"); return; }
  gShotReady = false;
  gShotReq = true;
  uint32_t t0 = millis();
  while (!gShotReady && millis() - t0 < 7000) delay(20);
  if (!gShotReady) { web.send(202, "text/plain", "busy, retry"); return; }

  const uint32_t rowB = ROW_B;                    // 100
  const uint32_t imgBytes = rowB * SCR_H;         // 48000
  const uint32_t fileSize = 62 + imgBytes;
  char hdr[62];
  memset(hdr, 0, sizeof(hdr));
  hdr[0] = 'B'; hdr[1] = 'M';
  auto put32 = [](char* p, uint32_t v) { p[0] = v & 0xFF; p[1] = (v >> 8) & 0xFF; p[2] = (v >> 16) & 0xFF; p[3] = (v >> 24) & 0xFF; };
  auto put16 = [](char* p, uint16_t v) { p[0] = v & 0xFF; p[1] = (v >> 8) & 0xFF; };
  put32(hdr + 2, fileSize);
  put32(hdr + 10, 62);                            // 像素数据偏移
  put32(hdr + 14, 40);                            // BITMAPINFOHEADER
  put32(hdr + 18, SCR_W);                         // 宽
  put32(hdr + 22, SCR_H);                         // 高（正数=底行在前）
  put16(hdr + 26, 1);                             // planes
  put16(hdr + 28, 1);                             // bpp
  put32(hdr + 34, imgBytes);
  put32(hdr + 38, 2835); put32(hdr + 42, 2835);   // 72 dpi
  put32(hdr + 46, 2);                             // 调色板 2 色
  hdr[54] = 0; hdr[55] = 0; hdr[56] = 0; hdr[57] = 0;              // 黑
  hdr[58] = (char)255; hdr[59] = (char)255; hdr[60] = (char)255; hdr[61] = 0; // 白

  web.setContentLength(fileSize);
  web.send(200, "image/bmp", "");
  web.sendContent(hdr, sizeof(hdr));
  for (int y = SCR_H - 1; y >= 0; y--)
    web.sendContent((const char*)(gShotBuf + (uint32_t)y * rowB), rowB);
  gShotReady = false;
}

// ---------------------------------------------------------------- 其它接口
static void handleState()
{
  char buf[480];
  snprintf(buf, sizeof(buf),
           "{\"page\":%d,\"name\":\"%s\",\"turn\":%u,\"rssi\":%d,\"ip\":\"%s\","
           "\"bright\":%u,\"free\":%u,\"ink\":%lu,\"pre\":%d,\"up\":%lu,"
           "\"city\":\"%s\",\"pay\":%u,\"cdn\":\"%s\",\"cdd\":\"%s\",\"lat\":%.3f,\"lon\":%.3f}",
           page, PAGE_NAMES[page], (unsigned)cfg.turn, (int)WiFi.RSSI(),
           WiFi.localIP().toString().c_str(), (unsigned)gLedBright,
           (unsigned)ESP.getFreeHeap(), (unsigned long)blackPixels(),
           gReadyPage, (unsigned long)(millis() / 1000),
           cfg.city, (unsigned)cfg.payday, cfg.cdName, cfg.cdDate, cfg.lat, cfg.lon);
  web.send(200, "application/json", buf);
}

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
  gCityReq = true;
  web.send(200, "text/plain", "城市已提交，正在解析经纬度并刷新天气");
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
  snprintf(gCdDateBuf, sizeof(gCdDateBuf), "%s", dt.c_str());
  gPayBuf = (uint8_t)pay;
  gCdReq = true;
  web.send(200, "text/plain", "倒计时已保存，正在重画");
}

// appTask 在每帧开头调用：解析城市、回写 config.json、跳页刷新
static void webApplyPending()
{
  if (gCityReq) {
    gCityReq = false;
    float lat = cfg.lat, lon = cfg.lon;
    if (WiFi.status() != WL_CONNECTED) wifiJoin(10);
    if (geocodeCity(gCityBuf, lat, lon)) {
      snprintf(cfg.city, sizeof(cfg.city), "%s", gCityBuf);
      cfg.lat = lat;
      cfg.lon = lon;
      lastWx = 0;                       // 强制下次进天气页重新拉
      bool ok = cfgSaveSd();
      page = 0;                         // 直接跳到天气页看结果
      skipWait = true;
      Serial.printf("web: city=%s lat=%.2f lon=%.2f saved=%d\n", cfg.city, lat, lon, (int)ok);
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
    skipWait = true;                    // 当前页重画（在倒计时页时立刻生效）
    Serial.printf("web: payday=%u cd=%s %s saved=%d\n", (unsigned)cfg.payday, cfg.cdName, cfg.cdDate, (int)ok);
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
  char buf[40];
  snprintf(buf, sizeof(buf), "turn=%d s", s);
  web.send(200, "text/plain", buf);
}

static void handleRefresh()
{
  skipWait = true;
  web.send(200, "text/plain", "redraw");
}

static void handleMarket()
{
  bool live = web.hasArg("live") ? (web.arg("live").toInt() != 0) : !gForceLive;
  gForceLive = live;
  web.send(200, "text/plain", live ? "market=live" : "market=cache");
}

static void handleQuoteClear()
{
  gQuoteClearReq = true;          // 真正的删文件留给 appTask，别在 Web 线程动 SD
  web.send(200, "text/plain", "quote cache will be cleared");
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
  if (c == "auto") { ledAutoReq(); web.send(200, "text/plain", "led=auto"); return; }
  int r = 0, g = 0, b = 0;
  if (sscanf(c.c_str(), "%d,%d,%d", &r, &g, &b) == 3) {
    ledManualColor((uint8_t)constrain(r, 0, 255), (uint8_t)constrain(g, 0, 255), (uint8_t)constrain(b, 0, 255));
    web.send(200, "text/plain", "led=manual rgb");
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
