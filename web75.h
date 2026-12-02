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
 }).catch(e=>{document.getElementById('st').textContent='板子没响应';});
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
  char buf[320];
  snprintf(buf, sizeof(buf),
           "{\"page\":%d,\"name\":\"%s\",\"turn\":%u,\"rssi\":%d,\"ip\":\"%s\","
           "\"bright\":%u,\"free\":%u,\"ink\":%lu,\"pre\":%d,\"up\":%lu}",
           page, PAGE_NAMES[page], (unsigned)cfg.turn, (int)WiFi.RSSI(),
           WiFi.localIP().toString().c_str(), (unsigned)gLedBright,
           (unsigned)ESP.getFreeHeap(), (unsigned long)blackPixels(),
           gReadyPage, (unsigned long)(millis() / 1000));
  web.send(200, "application/json", buf);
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
