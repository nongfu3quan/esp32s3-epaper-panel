// GDEY075Z08 7.5" tri-colour panel, ESP32-S3. Seven information pages
// with prefetch and a separate 20-pass grayscale photo frame.
#include <atomic>
#include <WiFi.h>
#include <time.h>
#include <esp_partition.h>

#include "config75.h"
#include "gfx75.h"
#include "panel75.h"
#include "net75.h"
#include "lunar.h"
#include "fest_solar.h"
#include "pages75.h"
#include "sd75.h"
#include "img75.h"
#include "bootmsg.h"
#include "led75.h"

static const int PAGE_COUNT = 8;
static const int PAGE_ALM = 6;          // 黄历页（接口盒子当日万年历）
static const int PAGE_IMG = 7;          // 最后一页 = SD 图片页（20 档灰）
static const uint32_t WEATHER_TTL = 600000;
static const char* PAGE_NAMES[PAGE_COUNT] = {"weather", "calendar", "market", "countdown", "daily", "global", "almanac", "image"};

static WxData wx;
static AlmData alm;
static MktTile mktTiles[6];
static int tileN = 6;
static NewsRow news[9];
static int newsN = 0;
static const char* newsSrc = "暂无来源";
static String quote, quoteSrc;
static uint32_t lastWx = 0;
static bool wxFresh = false;        // 本次开机是否联网抓到过（false = 屏上是卡上快照）
static uint32_t wxFailAt = 0;
static int page = 0;
// 屏上此刻真正是哪一页。page 在预渲染时会被临时改成下一页（整页画进 planeAlt 用），
// 网页读 page 会看到几秒钟的假页号，所以对外只报这个。
static std::atomic<int> gPageVis{0};
static std::atomic<bool> gFlushing{false}, gDrawing{false};
static CmdQ gCmd;   // appTask 独占，网页只投递消息
static void webPublishCfg();
static uint32_t inkOf(const uint8_t* p);
static void webShotPublish(bool photo);
static inline void dropPrefetch();          // 定义在后面（预渲染那一节），串口/网页都要能作废旧帧

// Clock window the PC refreshed every minute: x 656..784, y 0..58.
static const int CLK_X = 656, CLK_Y = 0, CLK_W = 128, CLK_H = 58;

// ---------------------------------------------------------------- watchdog
// A blocked TLS socket or a never-deasserting BUSY can freeze the loop forever;
// gBeat stops moving then, and this task restarts the board instead of leaving
// a dead screen. 90 s covers the worst normal case (25 s tri-colour flush +
// 28 s network budget).
static const uint32_t WD_STALL_SECS = 90;
static void wdTask(void*)
{
  uint32_t last = 0, stall = 0;
  for (;;) {
    vTaskDelay(pdMS_TO_TICKS(2000));
    uint32_t current = gBeat.load(std::memory_order_relaxed);
    if (current != last) { last = current; stall = 0; }
    else {
      stall += 2;
      if (stall >= WD_STALL_SECS) {
        Serial.printf("WATCHDOG: loop stalled %lus, restarting\n", (unsigned long)stall);
        Serial.flush();
        delay(20);
        esp_restart();
      }
    }
  }
}

static uint32_t blackPixels()
{
  return inkOf(planeBW);
}

// 首屏文字是烤进固件的一张小位图（bootmsg.h，微软雅黑 30 px），
// 不经过 SD 也不经过 FreeType：卡没插、字库没开，这句“正在连接网络”照样出。
static void bootMsg(int cx, int topY)
{
  int x0 = cx - BOOT_MSG_W / 2;
  for (int r = 0; r < BOOT_MSG_H; r++)
    for (int cb = 0; cb < BOOT_MSG_RB; cb++) {
      uint8_t v = pgm_read_byte(&BOOT_MSG_BM[r * BOOT_MSG_RB + cb]);
      if (!v) continue;
      for (int b = 0; b < 8; b++)
        if (v & (0x80 >> b)) {
          int xx = cb * 8 + b;
          if (xx < BOOT_MSG_W) setPx(x0 + xx, topY + r, CB);
        }
    }
}

static void splash()
{
  canvasClear(CW);
  bootMsg(400, 200);
  Serial.printf("splash ink=%lu %dx%d\n", (unsigned long)blackPixels(), BOOT_MSG_W, BOOT_MSG_H);
  panelShowBW();
}

static void pollSerial()
{
  while (Serial.available()) {
    int c = Serial.read();
    if (c == 'n' || c == 'N') gCmd.askRedraw();
    else if (c == 'p') {                      // p<n>: jump to page n for a frame dump
      int v = Serial.parseInt();
      if (v >= 1 && v <= PAGE_COUNT) gCmd.askJump(v);
    }
    else if (c == 'R' || c == 'r') {          // 恢复出厂：配置只在卡上，删了它重启
      bool ok = cfgFactoryReset();
      Serial.printf("factory reset: %s, restarting\n", ok ? "ok" : "fail");
      delay(200);
      ESP.restart();
    }
    else if (c == 'B' || c == 'b') sdDumpLog();        // print /boot.log and .1
    else if (c == 'M' || c == 'm') {                    // toggle "always live" for the market tiles
      gForceLive = !gForceLive;
      Serial.printf("forceLive=%d\n", (int)gForceLive);
    }
    else if (c == 'K' || c == 'k') sdFillLog();        // force a log rotation
    else if (c == 'Q' || c == 'q') {                   // 清金句缓存；下次进金句页重新取（不在串口线程里拉网）
      clearQuoteCache();
      dropPrefetch();
      Serial.println("quote: cache cleared");
    }
    else if (c == 'L') {                              // L<r>,<g>,<b>: 手动定色，例如 L255,0,0
      int r = Serial.parseInt(), g = Serial.parseInt(), b = Serial.parseInt();
      ledManualColor((uint8_t)constrain(r, 0, 255), (uint8_t)constrain(g, 0, 255), (uint8_t)constrain(b, 0, 255));
      Serial.printf("led=%d,%d,%d (manual)\n", r, g, b);
    }
    else if (c == 'l') {                              // l: 交回状态灯（在线色轮/断网红）
      ledAutoReq();
      Serial.println("led=status");
    }
    else if (c == 'G') {                              // G<n>: 彩虹渐变 n 秒（默认 6），20 fps
      int s = Serial.parseInt();
      if (s <= 0 || s > 60) s = 6;
      Serial.printf("led: rainbow %ds\n", s);
      ledRainbow((uint16_t)(s * 1000));
      Serial.println("led: rainbow done");
    }
    else if (c == 'V') {                              // V<n>: 临时改灯的总亮度 0..255（默认 55）
      int v = Serial.parseInt();
      if (v >= 0 && v <= 255) { gLedBright = (uint8_t)v; gLedRefreshReq = true; Serial.printf("led bright=%d\n", v); }
    }
    else if (c == 'T') {                              // T<n>: 临时改翻页间隔（秒），不落盘
      int v = Serial.parseInt();
      if (v > 0 && v <= 65535) { cfg.turn = v; webPublishCfg(); gCmd.askRedraw(); Serial.printf("turn=%u\n", (unsigned)cfg.turn); }
    }
  }
}

// 两次联网尝试（各 6 s 上限）；都失败就退到卡上上次成功的快照，别把首屏拖成 30 s。
// 返回 true 表示拿到的是联网新数据，false 表示只有旧快照（下一次进天气页还要再试）。
static bool fetchWeatherRetry()
{
  for (int i = 0; i < 2; i++) {
    if (fetchWeather(wx)) {
      wxCachePut(wx);
      return true;
    }
    Serial.printf("weather retry %d\n", i + 1);
  }
  if (!wx.ok) wxCacheGet(wx);
  Serial.println("wx: fallback to cached snapshot");
  return false;
}

// Only the clock box is re-rendered, then pushed as a partial refresh (1.5-2 s).
// The wipe must stop above the header rule (now at y = HDR_RULE), otherwise every
// minute tick erases a 128 px gap in the line; the rule is re-struck as a guard.
static const int HDR_RULE = 50;
static int gClockMin = -1;                  // 屏上时钟现在是哪一分钟（-1 = 未知）

static void paintClock(const struct tm& t)
{
  int wipeH = HDR_RULE - CLK_Y;               // 0..49, rule row untouched
  fillRect(CLK_X, CLK_Y - gDy, CLK_W, wipeH, CW);
  char buf[12];
  snprintf(buf, sizeof(buf), "%02d:%02d", t.tm_hour, t.tm_min);
  drawText(784, 2 - gDy, buf, F48B, CB, 2);
  hLine(CLK_X, 784, HDR_RULE - gDy, CB, 1);   // re-strike the missing piece

  gClockMin = t.tm_hour * 60 + t.tm_min;
}

static void clockTick(const struct tm& t)
{
  gLedPaused = true;
  paintClock(t);
  panelShowClock(CLK_X, CLK_Y, CLK_W, CLK_H);
  gLedPaused = false;
  webShotPublish(false);
}

static void drawPage(Env& e)
{
  switch (page) {
    case 0: pageWeather(e); break;
    case 1: pageCalendar(e); break;
    case 2: pageMarket(e); break;
    case 3: pageCountdown(e); break;
    case 4: pageDaily(e); break;
    case 5: pageGlobal(e); break;
    case PAGE_ALM: pageAlmanac(e); break;
    case PAGE_IMG: break;          // 图片页自己推屏（清场+20 遍），不走这块平面
  }
}

// 只预热时钟数字和重复使用的页眉。其余字符由下一页预渲染时按需加载，
// 避免开机一次性读取两千多个字形，阻塞控制台请求。
static void prewarmGlyphs()
{
  gLedPaused = true;
  textWidth("0123456789:", F48B);
  textWidth("0123456789/ 星期一二三四五六日农历年月初十廿", F30B);
  gLedPaused = false;
}

// 真正的预渲染：屏幕还停在页 N 的时候，就把页 N+1 的数据拉好、整页画进 planeAlt。
// 翻页那一刻只剩“白闪 + 拷平面 + 推屏”，不再联网、不再排版、不再取字。
// -1 = 没有可用帧。任何“数据变了”的地方都必须把它打回 -1，否则会拿旧帧顶上。
static int gReadyPage = -1;   // planeAlt 里现成是哪一页
static uint32_t gReadyAt = 0;
static struct tm gReadyTime = {};
static const uint32_t PRE_TTL = 900000; // 预渲染帧最多用 15 分钟
static const int PRE_LEAD = 60;         // 翻页前多少秒开始烤下一页

static inline void dropPrefetch() { gReadyPage = -1; }

static int firstPage() { return firstEnabled(cfg); }
static int pageAfter(int p) { return nextEnabled(cfg, p, nullptr); }

// ---------------------------------------------------------------- 图片页（独立模式）
// 相框模式按 cfg.imgEvery 换图；信息轮播只在你点播一张时才出图。
static std::atomic<uint32_t> gInfoAt{0};
static std::atomic<uint32_t> gImgAt{0};              // 上一次出图（或开机）的时刻
static const uint32_t IMG_HOLD = 15000;  // 信息模式点播一张图后停多久再回轮播

static bool imgDue()
{
  return modeFrame() && frameDue(millis(), gImgAt, cfg.imgEvery);
}

static void showImageOnce(const char* once)
{
  gPhotoStep = 1;
  gDrawing = true;
  gLedPaused = true;                     // 推图期间灯不动
  uint32_t t0 = millis();
  bool ok = imgPageShow(once);
  if (!ok) {
    gPhotoStep = 2;
    canvasClear(CW); panelShowColor(); beat();
    gPhotoStep = 0;
    imgFallbackPage();
  }
  uint32_t dt = millis() - t0;
  gImgAt = millis();                     // 以最后一轮推屏完成为准，写日志不延长停留
  gLedPaused = false;
  gPageVis = PAGE_IMG;                   // 屏上就是这张图了
  if (!ok) gImgLast = "";
  webShotPublish(ok);
  gPhotoStep = 0;
  gDrawing = false;
  uint32_t ink = ok ? SCR_W * SCR_H - inkOf(gImgAll) : blackPixels();
  Serial.printf("page=image ok=%d total=%lums ink=%lu\n", (int)ok, (unsigned long)dt, (unsigned long)ink);
  sdLogPage("image", dt, ink);
  ledPulseWhite(120);
  beat();
}

#include "web75.h"   // 网页控制台（放在 page / gReadyPage 之后，才能看到它们）

// 每次等待都让串口、配置和 SD 请求得到处理。
static inline void svcTick()
{
  beat();                // 喂看门狗
  pollSerial();
  webApplyPending();
  static uint32_t lastRetry = 0;
  if (WiFi.status() != WL_CONNECTED && uint32_t(millis() - lastRetry) >= 30000U) {
    lastRetry = millis();
    WiFi.reconnect();
  }
}

// 不把相框等待藏在无期限的内层循环里。每一拍都按最新的间隔判断是否该换图。
static void frameHold()
{
  while (modeFrame() && !gCmd.pending() && !imgDue()) {
    delay(100);
    svcTick();
  }
}

// 三色整屏全刷（~26 s）：所有“要把上一模式的残影擦干净”的地方都走这一条，
// 别再各抄一遍 canvasClear + panelShowColor + 灯暂停 + 计时。
static void fullFlush(const char* why)
{
  gLedPaused = true;
  canvasClear(CW);
  uint32_t t0 = millis();
  gFlushing = true;
  panelShowColor();
  gFlushing = false;
  gLedPaused = false;
  Serial.printf("flush: %s %lums\n", why, (unsigned long)(millis() - t0));
  beat();
}

// 出图后停一会儿让人看（IMG_HOLD），期间网页请求立刻响应。
// 返回 true 表示“该回 appLoop 重新分派了”（跳页 / 重画 / 切模式）。
static bool holdImage()
{
  const uint32_t start = gImgAt;
  while (modeInfo() && !gCmd.pending() && millis() - start < IMG_HOLD) {
    delay(100);
    svcTick();
  }
  return gCmd.pending() || modeFrame();
}

static uint32_t inkOf(const uint8_t* p)
{
  uint32_t n = 0;
  for (size_t i = 0; i < PLANE_BYTES; i++) n += 8 - __builtin_popcount((unsigned)p[i]);
  return n;
}

static bool usePrefetched(bool clean)
{
  if (gReadyPage != page) return false;
  if (millis() - gReadyAt > PRE_TTL) return false;
  time_t tt = time(nullptr);
  struct tm now;
  localtime_r(&tt, &now);
  if (now.tm_year != gReadyTime.tm_year || now.tm_yday != gReadyTime.tm_yday) return false;
  if (!clean) wipeWhite();
  memcpy(planeBW, planeAlt, PLANE_BYTES);    // 预渲染好的那张直接搬上来
  Serial.printf("page=%s from prefetch age=%lus\n", PAGE_NAMES[page],
                (unsigned long)((millis() - gReadyAt) / 1000));
  return true;
}

static void prefetchPage(Env& src)
{
  if (!allocAltPlane()) { Serial.println("prefetch off: no psram plane"); gReadyPage = -1; return; }
  Env e = src;
  int saved = page;
  int nxt = pageAfter(saved);
  uint32_t t0 = millis();
  page = nxt;
  enterPage(e);                                  // 网络（天气 / 六格 / 新闻）在这一步先花掉
  e.newsN = newsN;
  e.newsSrc = newsSrc;
  e.quote = quote; e.quoteSrc = quoteSrc;
  gLedPaused = true;                             // 只有排版读字库这一段要停灯，联网那段让它继续跑
  gPlane = planeAlt;
  canvasClear(CW);
  drawPage(e);
  gPlane = planeBW;
  gLedPaused = false;
  gReadyTime = e.now;
  page = saved;
  gReadyPage = nxt;
  gReadyAt = millis();
  Serial.printf("prefetch %s %lums ink=%lu\n", PAGE_NAMES[nxt],
                (unsigned long)(millis() - t0), (unsigned long)inkOf(planeAlt));
}

// White b/w flush first, so every page starts from clean paper like the PC did.
static void wipeWhite()
{
  panelWipeWhite();
}

static void enterPage(Env& e)
{
  time_t tt = time(nullptr);
  localtime_r(&tt, &e.now);
  netBudget(page == 2 ? 40000 : 28000);   // 六格要打 6 个接口，市场页给 40 s
  beat();

  if (page == 0) {
    // 开机读的是卡上快照（wxFresh 还是 false）：第一次进天气页必须联网刷一遍；
    // 刷失败就用快照出图，10 分钟内不再重试，免得每次翻到天气页都卡 12 s。
    bool need = !wxFresh || millis() - lastWx > WEATHER_TTL;
    if (need && (wxFailAt == 0 || uint32_t(millis() - wxFailAt) > WEATHER_TTL)) {
      if (WiFi.status() != WL_CONNECTED) wifiJoin(10);
      if (fetchWeatherRetry()) { wxFresh = true; lastWx = millis(); }
      else wxFailAt = millis();
    }
    e.wx = &wx;
  }
  if (page == PAGE_ALM) {
    // 当天先看 SD 缓存（/alm.txt），没有才打接口盒子；一天只联一次
    almEnsure(alm, e.now);
  }
  if (page == 2) {
    if (WiFi.status() != WL_CONNECTED) wifiJoin(10);
    marketTilesRefresh(mktTiles, tileN, e.now);      // 六格：分时 / 30 日 K
  }
  if (page == 4) {
    if (WiFi.status() != WL_CONNECTED) wifiJoin(10);
    fetchQuote(quote, &quoteSrc);
  }
  if (page == 5) {
    if (WiFi.status() != WL_CONNECTED) wifiJoin(10);
    fetchNews(news, newsN, newsSrc);
  }
  netBudgetClear();
  beat();
}

static void appTask(void*);
static void ftBootTask(void*);
static std::atomic<bool> ftBootDone{false};
void setup()
{
  Serial.begin(115200);
  delay(200);
  Serial.println("\nGDEY075Z08 standalone 800x480");
  if (!allocPlanes()) { Serial.println("FATAL: no PSRAM for framebuffer"); delay(5000); ESP.restart(); return; }
  gPlane = planeBW;
  sdBoot();                       // HW-203 on HSPI，频率见 sd75.h
  ftSetPutPixel(setPx);           // FreeType 的落点就是画布
  // CFF 解析吃栈，ftInit 单独开一个大栈任务跑完再继续（loopTask 只有 8 KB）
  if (xTaskCreatePinnedToCore(ftBootTask, "ftinit", 40960, nullptr, 1, nullptr, 1) != pdPASS) {
    Serial.println("FATAL: cannot create ftinit"); delay(5000); ESP.restart(); return;
  }
  while (!ftBootDone) delay(10);
  cfgLoad();                      // 唯一来源：卡上的 /config.json（没有就用编译默认值）
  gQuoteOk = quoteDrawable;       // reject verse whose glyphs aren't baked
  if (xTaskCreatePinnedToCore(wdTask, "wd", 3072, nullptr, 1, nullptr, 0) != pdPASS)
    Serial.println("wd: task creation failed");
  beat();

  const esp_partition_t* ap = esp_partition_find_first(ESP_PARTITION_TYPE_APP,
                                                      ESP_PARTITION_SUBTYPE_ANY, NULL);
  if (ap) Serial.printf("app %u / %u B\n", (unsigned)ESP.getSketchSize(), (unsigned)ap->size);

  panelBegin();
  canvasClear(CW);
  // 相框的第一张图本身要三色全刷，省去前面的重复全刷和联网提示。
  if (modeInfo()) {
    panelShowColor();
    splash();
  }

  ledConnecting();                  // 蓝：正在连 WiFi
  WiFi.setAutoReconnect(true);
  if (!wifiJoin(modeFrame() ? 5 : 25) && modeInfo()) {
    ledRaw(26, 0, 0);
    canvasClear(CW);
    drawText(400, 170, "WiFi 连接失败", F30, CB, 1);
    drawText(400, 230, "请检查热点名与密码", F22, CB, 1);
    panelShowBW();
    // stay here and keep retrying; sending 'R' over USB clears the stored config
    // (feed the watchdog while waiting, otherwise it reboots us every 90 s and
    //  every reboot re-flushes the panel)
    while (true) {
      for (int i = 0; i < 30; i++) { delay(1000); beat(); pollSerial(); }
      if (wifiJoin(15)) break;
      beat();
    }
  }
  // 相框不需要时间和网络，离线也能启动，联网后 SNTP 自动对时。
  if (modeFrame()) configTzTime("CST-8", "ntp.aliyun.com", "cn.pool.ntp.org");
  else clockSync();
  // 在无线电运行、尚未启动网页服务和渲染任务时复验卡速。
  // 卡上如果有日志和字体句柄，由 imgRemount 统一关闭后再重新挂载。
  if (sdOk && !sdProbe(sdKHz)) {
    sdModeIndex = (sdModeIndex + 1) % (sizeof(sdModes) / sizeof(sdModes[0]));
    imgRemount();
  }
  sdBootLog();                    // dated boot record, needs the RTC
  if (modeInfo() && wxCacheGet(wx)) Serial.println("wx: boot cache loaded");   // 断网也能先出天气页
  ledStatus();                    // 联网正常：色轮循环
  webBegin();                     // 网页控制台上线

  lastWx = 0;
  page = firstPage();
  if (xTaskCreatePinnedToCore(appTask, "apploop", 40960, nullptr, 1, nullptr, 1) != pdPASS) {
    Serial.println("FATAL: cannot create appTask"); delay(5000); ESP.restart();
  }
}

static void appLoop()
{
  webApplyPending();
  const CmdQ request = gCmd;
  gCmd = CmdQ{};
  if (request.jump > 0 && request.jump <= PAGE_COUNT) page = request.jump - 1;
  if (request.pending()) dropPrefetch();

  if (modeFrame()) {
    if (gPageVis != PAGE_IMG || imgDue() || request.jump == PAGE_COUNT || request.redraw) {
      page = PAGE_IMG;
      showImageOnce(request.once);
    }
    frameHold();
    return;
  }
  if (page == PAGE_IMG) {
    showImageOnce(request.once);
    page = firstPage();
    dropPrefetch();
    if (holdImage()) return;
  }

  gDrawing = true;
  bool flushDone = request.modeFlush;
  if (flushDone) fullFlush("mode switch / wrap");

  Env e;
  e.wx = &wx;
  e.alm = &alm;
  e.tiles = mktTiles; e.tileN = tileN;
  e.news = news; e.newsN = newsN; e.newsSrc = newsSrc;
  e.quote = quote; e.quoteSrc = quoteSrc;

  bool pre = usePrefetched(flushDone);
  uint32_t tDraw = 0, tPush = 0;
  if (!pre) {
    uint32_t tNet = millis();
    enterPage(e);
    e.newsN = newsN;
    e.newsSrc = newsSrc;
    e.quote = quote; e.quoteSrc = quoteSrc;
    Serial.printf("page=%s net=%lums\n", PAGE_NAMES[page], (unsigned long)(millis() - tNet));
    if (!flushDone) wipeWhite();           // 刚全刷过就是干净纸，再白擦一遍纯属多花 10 s
  }

  uint32_t tDraw0 = millis();
  gLedPaused = true;                     // 排版读字 / 写卡 / 推屏期间灯不动，别让 RMT 打断 SPI
  // 推整页之前就让时钟对齐当前分钟，预渲染命中时不再额外做一次局刷。
  time_t stamp = time(nullptr);
  localtime_r(&stamp, &e.now);
  if (!pre) {
    drawPage(e);
    gClockMin = e.now.tm_hour * 60 + e.now.tm_min;
  } else paintClock(e.now);
  tDraw = millis() - tDraw0;
  quoteCacheFlush();                     // 金句缓存等画完再落盘，免得写卡打断字形读
  uint32_t t0 = millis();
  panelShowBW();
  // 在对外发布新画面前就启动计时。写日志和预热字形时画面已经可见，
  // 控制台与调度器必须共用这个时刻，不能短暂沿用上一页的计时。
  gInfoAt = millis();
  gPageVis = page;
  tPush = millis() - t0;
  webShotPublish(false);
  gDrawing = false;
  const uint32_t ink = blackPixels();
  static uint32_t lastSd = 0, lastGl = 0;
  Serial.printf("page=%s draw=%lums push=%lums ink=%lu pre=%d t=%lus sdread=+%lu glyph=+%lu\n", PAGE_NAMES[page],
                (unsigned long)tDraw, (unsigned long)tPush, (unsigned long)ink,
                (int)pre, (unsigned long)(millis() / 1000),
                (unsigned long)(gFtSdReads - lastSd), (unsigned long)(gFtGlyphLoads - lastGl));
  lastSd = gFtSdReads;
  lastGl = gFtGlyphLoads;
  sdLogPage(PAGE_NAMES[page], tPush, ink);
  beat();
  gLedPaused = false;

  ledPulseWhite(120);                   // 白闪一下表示这一页推完了
  beat();
  static bool gPreWarmed = false;
  if (!gPreWarmed && page == 0) {       // 首屏已上屏：趁这段空闲把常用字预热进字形缓存
    gPreWarmed = true;
    prewarmGlyphs();
    beat();
  }

  bool jumped = stayInfoPage(e);

  if (!jumped) {                 // a jump already selected the page to show next
    bool wrap = false;
    int nx = nextEnabled(cfg, page, &wrap);
    page = nx;                   // 不用 page++ 再兜底，避免页号越界
    if (wrap) gCmd.modeFlush = true; // 由下一轮统一全刷，省去紧随其后的白擦
  }
  beat();
}

// 信息页停 turn 秒：等的时候每秒补一次网、对齐整分钟刷时钟、翻页前 PRE_LEAD 烤下一页。
// 返回 true = 网页跳页了（下一页由 appLoop 按 gCmd 分派）。
static bool stayInfoPage(Env& e)
{
  const uint32_t tStay = gInfoAt;
  bool preDone = false;
  for (;;) {
    svcTick();
    if (gCmd.pending() || !modeInfo()) return true;
    const uint32_t stayMs = (uint32_t)cfg.turn * 1000U;
    uint32_t waited = millis() - tStay;
    if (waited >= stayMs) return false;
    time_t tt = time(nullptr);
    struct tm now;
    localtime_r(&tt, &now);
    if (now.tm_hour * 60 + now.tm_min != gClockMin) { clockTick(now); beat(); }
    if (!preDone && stayMs - waited <= PRE_LEAD * 1000U) {
      prefetchPage(e);
      preDone = true;
      continue;   // 预渲染期间的命令优先，先处理再决定是否翻页
    }
    delay(250);
  }
}

static void ftBootTask(void*)
{
  ftSetSdHooks(imgRemount, beat);
  ftInit();
  ftBootDone = true;
  vTaskDelete(nullptr);
}

// 渲染跑在自己的任务里：CFF 光栅化比 TrueType 吃栈，默认 8 KB 的 loopTask 会踩栈保护
static void appTask(void*)
{
  for (;;) appLoop();
}

void loop()
{
  webTick();                       // 网页请求处理，非阻塞
  ledTick();                       // 20 fps 驱动板载 WS2812，非阻塞
  vTaskDelay(pdMS_TO_TICKS(50));
}
