// loopTask 运行 WebServer。跨任务命令按值排队，配置、网络请求和推屏由 appTask 执行。
// 缩略图、文件列表和上传持 SD 锁，发送响应前放锁。
#pragma once
#include <WebServer.h>
#include <MD5Builder.h>
#include <memory>
#include <freertos/queue.h>
#include <atomic>

static WebServer web(80);

enum class Action : uint8_t { City, Countdown, Wifi, Turn, FrameInterval, Fix, Cast,
                              Pages, Jump, Refresh, ClearQuote, Market, Deleted };
struct WebCommand {
  Action action;
  int value = 0;
  bool apply = false;
  char text[64] = "";
  char extra[64] = "";
  uint16_t turn = 0;    // 可选的轮播停留秒数，与顺序一起生效
};
static QueueHandle_t webCommands;
static std::atomic<bool> webApplying{false};
static std::atomic<int> webSaveState{0};   // -1 落盘失败，-2 地名查询失败，1 已落盘
static portMUX_TYPE stateMux = portMUX_INITIALIZER_UNLOCKED;
static Cfg publishedCfg;
static char publishedImage[sizeof(Cfg::imgFix)] = "";
static uint64_t gSdTotal = 0, gSdUsed = 0;
static uint32_t gSdStatAt = 0;

static void webPublishCfg()
{
  portENTER_CRITICAL(&stateMux);
  publishedCfg = cfg;
  portEXIT_CRITICAL(&stateMux);
}

static Cfg webReadCfg(char* current = nullptr)
{
  portENTER_CRITICAL(&stateMux);
  Cfg snapshot = publishedCfg;
  if (current) memcpy(current, publishedImage, sizeof(publishedImage));
  portEXIT_CRITICAL(&stateMux);
  return snapshot;
}

static bool enqueueCommand(const WebCommand& cmd, const char* message)
{
  if (!webCommands || xQueueSend(webCommands, &cmd, 0) != pdTRUE) {
    web.send(503, "text/plain; charset=utf-8", "设备忙，命令未提交");
    return false;
  }
  web.send(200, "text/plain; charset=utf-8", message);
  return true;
}

static void sendJson(const JsonDocument& doc)
{
  String result;
  size_t n = measureJson(doc);
  if (doc.overflowed() || !result.reserve(n) || serializeJson(doc, result) != n) {
    web.send(503, "application/json", "{\"error\":\"no memory\"}");
    return;
  }
  web.sendHeader("Cache-Control", "no-store");
  web.send(200, "application/json", result);
}

// 浏览器直接解压静态资源。修改 web/ 后用 node tools/pack-web.mjs 生成。
#include "web_assets.h"

// ---------------------------------------------------------------- 只发布已经推完的画面
static constexpr int PREV_W = 400, PREV_H = 240;
static constexpr size_t SNAP_MAX = BMP_HDR + PREV_W * PREV_H;
static uint8_t* gShotFile = nullptr;    // 最新完整 BMP
static uint8_t* gShotSend = nullptr;    // 网络传输私有副本
static SemaphoreHandle_t shotLock;
static size_t shotSize = 0;
static std::atomic<uint32_t> shotRevision{0};

static size_t encodePhoto(uint8_t* f)
{
  bmpHeader(f, PREV_W, PREV_H, PREV_W * PREV_H);
  for (int y = 0; y < PREV_H; ++y) {
    uint8_t* row = f + BMP_HDR + size_t(PREV_H - 1 - y) * PREV_W;
    const uint8_t* src = gImgLv + size_t(y * 2) * IMG_W;
    for (int x = 0; x < PREV_W; ++x) row[x] = imgReflect(src[x * 2]);
  }
  return SNAP_MAX;
}

static size_t encodeMono(uint8_t* f)
{
  const uint32_t rowB = ROW_B;                    // 100
  const uint32_t imgBytes = rowB * SCR_H;         // 48000
  const uint32_t fileSize = 62 + imgBytes;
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
    memcpy(f + 62 + (size_t)(SCR_H - 1 - y) * rowB, planeBW + (size_t)y * rowB, rowB);

  return fileSize;
}

static void webShotPublish(bool photo)
{
  char current[sizeof(publishedImage)] = "";
  if (photo) snprintf(current, sizeof(current), "%s", gImgLast.c_str());
  portENTER_CRITICAL(&stateMux);
  memcpy(publishedImage, current, sizeof(current));
  portEXIT_CRITICAL(&stateMux);
  if (!shotLock || !gShotFile || xSemaphoreTake(shotLock, pdMS_TO_TICKS(200)) != pdTRUE) return;
  shotSize = photo ? encodePhoto(gShotFile) : encodeMono(gShotFile);
  ++shotRevision;
  xSemaphoreGive(shotLock);
}

static void handleShot()
{
  if (!gShotSend) gShotSend = (uint8_t*)heap_caps_malloc(SNAP_MAX, MALLOC_CAP_SPIRAM);
  if (!shotLock || !gShotSend || xSemaphoreTake(shotLock, pdMS_TO_TICKS(200)) != pdTRUE) {
    web.send(503, "text/plain", "preview unavailable"); return;
  }
  size_t size = shotSize;
  if (size) memcpy(gShotSend, gShotFile, size);
  xSemaphoreGive(shotLock);
  if (!size) { web.send(503, "text/plain", "no frame yet"); return; }
  web.sendHeader("Cache-Control", "no-store");
  web.setContentLength(size);
  web.send(200, "image/bmp", "");
  web.sendContent((const char*)gShotSend, size);
}

static void webDiskStats()
{
  SdGuard guard(250);
  if (!guard.held || !sdOk) return;
  uint64_t total, used;
  if (!sdReadSpace(total, used)) return;
  portENTER_CRITICAL(&stateMux);
  gSdTotal = total;
  gSdUsed = used;
  portEXIT_CRITICAL(&stateMux);
}

static void handleState()
{
  char current[sizeof(publishedImage)];
  const Cfg c = webReadCfg(current);
  char seq[CFG_PAGES * 2] = "";
  size_t pos = 0;
  for (int i = 0; i < c.pSeqN; ++i) {
    if (i) seq[pos++] = ',';
    seq[pos++] = '0' + c.pSeq[i];
  }
  portENTER_CRITICAL(&stateMux);
  const uint64_t total = gSdTotal, used = gSdUsed;
  portEXIT_CRITICAL(&stateMux);
  JsonDocument doc;
  const int visible = gPageVis.load();
  const bool drawing = gDrawing.load();
  const bool frame = c.mode == MODE_FRAME;
  const uint32_t start = frame || visible == PAGE_IMG ? gImgAt.load() : gInfoAt.load();
  const uint32_t hold = frame ? c.imgEvery : visible == PAGE_IMG ? IMG_HOLD / 1000U : c.turn;
  doc["page"] = visible;
  doc["left"] = drawing ? 0U : remainingSeconds(millis(), start, hold);
  doc["stage"] = drawing ? (int)gPhotoStep.load() : 0;
  doc["nlv"] = IMG_NLV;
  doc["firmware"] = ESP.getSketchMD5();  // Arduino caches the running app's file ID
  doc["live"] = gForceLive.load();
  char color[16] = "auto";
  if (gLedManual) snprintf(color, sizeof(color), "%u,%u,%u", gLedR, gLedG, gLedB);
  doc["led"] = color;
  doc["turn"] = c.turn;
  doc["rssi"] = WiFi.RSSI();
  doc["ip"] = WiFi.localIP().toString();
  doc["bright"] = gLedBright;
  doc["free"] = ESP.getFreeHeap();
  doc["up"] = millis() / 1000;
  doc["city"] = c.city;
  doc["pay"] = c.payday;
  doc["cdn"] = c.cdName;
  doc["cdd"] = c.cdDate;
  doc["ssid"] = c.ssid;
  doc["fix"] = c.imgFix;
  doc["cur"] = current;
  doc["mode"] = c.mode;
  doc["ieve"] = c.imgEvery;
  doc["pm"] = c.pageMask;
  doc["seq"] = seq;
  doc["fl"] = (int)gFlushing.load();
  doc["busy"] = drawing;
  doc["pending"] = webApplying.load() || (webCommands && uxQueueMessagesWaiting(webCommands));
  doc["save"] = webSaveState.load();
  doc["rev"] = shotRevision.load();
  doc["gver"] = gGallery.revision.load();
  doc["sdt"] = total;
  doc["sdu"] = used;
  sendJson(doc);
}

// ---------------------------------------------------------------- 天气 / 倒计时
// 天气位置：只填城市名，经纬度由 open-meteo geocoding 解析
static void handleCity()
{
  String s = web.hasArg("name") ? web.arg("name") : String("");
  s.trim();
  if (!s.length() || s.length() >= sizeof(Cfg::city)) {
    web.send(400, "text/plain", "city name 1..39 bytes"); return;
  }
  WebCommand cmd{Action::City};
  s.toCharArray(cmd.text, sizeof(cmd.text));
  cmd.apply = !web.hasArg("apply") || web.arg("apply").toInt() != 0;
  enqueueCommand(cmd, "已提交，正在查询经纬度");
}

static void handleCd()
{
  int pay = web.hasArg("pay") ? web.arg("pay").toInt() : webReadCfg().payday;
  if (pay < 1 || pay > 28) { web.send(400, "text/plain", "pay 1..28"); return; }
  String nm = web.arg("name"), dt = web.arg("date");
  nm.trim();
  dt.trim();
  if (nm.length() >= sizeof(Cfg::cdName)) { web.send(400, "text/plain", "name too long"); return; }
  if (!validCountdown(dt.c_str())) { web.send(400, "text/plain", "invalid date (YYYY-MM-DD)"); return; }
  WebCommand cmd{Action::Countdown, pay};
  nm.toCharArray(cmd.text, sizeof(cmd.text));
  dt.toCharArray(cmd.extra, sizeof(cmd.extra));
  cmd.apply = !web.hasArg("apply") || web.arg("apply").toInt() != 0;
  enqueueCommand(cmd, "倒计时已提交");
}

// ---------------------------------------------------------------- 存储面板
static void sendSdRetry()
{
  web.sendHeader("Cache-Control", "no-store");
  web.send(202, "application/json", "{\"items\":null,\"retry\":\"sd\"}");
}

static void handleFs()
{
  SdGuard guard(500);
  if (!guard.held || !sdOk) { sendSdRetry(); return; }
  JsonDocument doc;
  uint64_t total, used;
  if (!sdReadSpace(total, used)) {
    guard.release();
    sendSdRetry();
    return;
  }
  doc["total"] = total;
  doc["used"] = used;
  JsonArray items = doc["items"].to<JsonArray>();
  auto add = [&](const char* name, uint64_t size, int count = 0) {
    JsonObject item = items.add<JsonObject>();
    item["n"] = name;
    item["s"] = size;
    if (count) item["c"] = count;
  };
  bool complete = true;
  auto fileSize = [&](const char* path) {
    bool exists;
    uint64_t bytes = 0;
    if (complete && !sdFileInfo(path, exists, bytes)) complete = false;
    return bytes;
  };
  add("/config.json", fileSize("/config.json"));
  for (const char* path : {"/fonts", "/quotes", IMG_DIR}) {
    int count = 0;
    uint64_t bytes = 0;
    if (!complete) break;
    complete = sdWalkDir(path, [&](const char*, uint64_t size) {
      bytes += size;
      ++count;
    });
    add(path, bytes, count);
  }
  add("/quotes/cache.txt", fileSize("/quotes/cache.txt"));
  uint64_t logs = fileSize(SD_LOG);
  add(SD_LOG, logs + fileSize(SD_LOG1));
  guard.release();
  if (complete) sendJson(doc);
  else sendSdRetry();
}

static void handleLogClear()
{
  SdGuard guard(500);
  if (!guard.held || !sdOk) { web.send(503, "text/plain", "SD busy"); return; }
  sdClearLog();
  bool ok = !SD.exists(SD_LOG) && !SD.exists(SD_LOG1);
  guard.release();
  web.send(ok ? 200 : 500, "text/plain; charset=utf-8", ok ? "日志已清空" : "日志清理失败");
}

// 收包时不持卡锁，只按 Content-Length 临时申请 PSRAM，8 位和 24 位均能完整容纳。
static constexpr size_t UP_CAP = 4096 + (size_t)IMG_W * IMG_H * 3;
static String gUpName;
static size_t gUpGot = 0, gUpWant = 0;
static uint8_t* gUpBuf = nullptr;
static int gUpStatus = 400;

static String upSafeName(const String& raw)
{
  String n;
  int dot = raw.lastIndexOf('.');
  String base = (dot > 0) ? raw.substring(0, dot) : raw;
  for (size_t i = 0; i < base.length() && n.length() < 28; i++) {
    char c = base[i];
    if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
        c == '_' || c == '-') n += c;
  }
  if (!n.length()) n = "img";
  return n + ".bmp";
}

static void thCacheDrop(const String& nm);
static uint8_t* allocPhotoBuffer(size_t n);

// 编辑读取卡上的完整 BMP。缩略图已经降采样并套过屏幕校准，不可作为编辑源。
using PhotoBuffer = std::unique_ptr<uint8_t, decltype(&heap_caps_free)>;
static int readStoredBmp(const String& path, PhotoBuffer& bytes, size_t& size)
{
  // 调用者在读取、核对版本和替换期间持有同一把卡锁。
  bool exists;
  uint64_t length;
  if (!sdOk || !sdFileInfo(path.c_str(), exists, length)) return 503;
  if (!exists) return 404;
  if (length < 54 || length > UP_CAP) return 422;
  size = (size_t)length;
  bytes.reset(allocPhotoBuffer(size));
  if (!bytes) return 507;
  SdReadFile f;
  const uint32_t start = millis();
  auto read = [&](uint32_t off, uint8_t* dst, uint32_t n, unsigned retry) {
    if (retry) { f.close(); delay(12); }
    return (f || f.open(path.c_str())) && f.seek(off) && f.read(dst, n);
  };
  auto expired = [&]() { return uint32_t(millis() - start) >= 10000U; };
  if (!bmpReadSpan(0, bytes.get(), size, read, expired, sdBlockBytes(sdKHz))) return 503;
  return bmpParse(bytes.get(), size, IMG_W, IMG_H).ok ? 200 : 422;
}

// ETag 仅用于识别同名文件的内容变化，不依赖 FAT 时间戳或开机后从零开始的序号。
static String photoTag(const uint8_t* data, size_t size)
{
  MD5Builder digest;
  digest.begin();
  digest.add(data, size);
  digest.calculate();
  return String("\"") + digest.toString() + "\"";
}

static void handlePhoto()
{
  const String name = web.arg("name");
  if (!imgIsBmp(name)) { web.send(400, "text/plain", "bad name"); return; }
  PhotoBuffer data(nullptr, heap_caps_free);
  size_t size = 0;
  SdGuard guard(500);
  int status = guard.held ? readStoredBmp(String(IMG_DIR) + "/" + name, data, size) : 503;
  guard.release();
  if (status != 200) { web.send(status, "text/plain", "photo unavailable"); return; }
  web.sendHeader("Cache-Control", "no-store");
  web.sendHeader("ETag", photoTag(data.get(), size));
  web.setContentLength(size);
  web.send(200, "image/bmp", "");
  web.sendContent((const char*)data.get(), size);
}

static int storeUpload()
{
  if (!gUpBuf || gUpGot != gUpWant || !bmpParse(gUpBuf, gUpGot, IMG_W, IMG_H, true).ok) return 400;
  SdGuard guard(3000);
  if (!guard.held) return 503;
  String path = String(IMG_DIR) + "/" + gUpName;
  if (web.uri() == "/api/photo") {
    // RAW 回调中没有查询参数。保留原文件名（含中文、空格、大小写），不可经 upSafeName 改名。
    const String expected = web.header("If-Match");
    if (expected.length() != 34 || !imgIsBmp(gUpName) || web.header("X-Create-Only") == "1") return 400;
    PhotoBuffer current(nullptr, heap_caps_free);
    size_t size = 0;
    const int status = readStoredBmp(path, current, size);
    if (status != 200) return status;
    if (photoTag(current.get(), size) != expected) return 412;
  } else if (!sdOk || (!SD.exists(IMG_DIR) && !SD.mkdir(IMG_DIR))) return 507;
  // 新网页默认只创建。沿用旧接口的工具仍可显式上传同名替换。
  if (web.header("X-Create-Only") == "1") {
    bool exists;
    uint64_t size;
    if (!sdFileInfo(path.c_str(), exists, size)) return 503;
    if (exists) return 409;
    // 断电后可能只有旧照片的备份，不能在恢复旧文件后又用新照片覆盖它。
    if (!sdFileInfo((path + ".bak").c_str(), exists, size)) return 503;
    if (exists) return 409;
  }
  bool ok = replaceFile(SD, path.c_str(), (path + ".part").c_str(), (path + ".bak").c_str(),
                        gUpBuf, gUpGot);
  gGallery.changed();
  if (!ok) return 507;
  thCacheDrop(gUpName);
  return 200;
}

static void handlePutData()
{
  if (!web.hasRaw()) return;
  HTTPRaw& r = web.raw();
  if (r.status == RAW_START) {
    heap_caps_free(gUpBuf);
    gUpBuf = nullptr;
    gUpGot = 0;
    gUpWant = web.clientContentLength();
    gUpStatus = 400;
    web.client().setTimeout(3000);
    const String name = web.header("X-Name");
    gUpName = web.uri() == "/api/photo" ? WebServer::urlDecode(name) : upSafeName(name);
    if (!imgIsBmp(gUpName)) return;
    if (gUpWant > UP_CAP) { gUpStatus = 413; return; }
    if (gUpWant < (size_t)IMG_W * IMG_H + 54) return;
    gUpBuf = allocPhotoBuffer(gUpWant);
    if (!gUpBuf) gUpStatus = 507;
  } else if (r.status == RAW_WRITE) {
    if (!gUpBuf) return;
    if (r.currentSize > gUpWant - gUpGot) {
      heap_caps_free(gUpBuf);
      gUpBuf = nullptr;
      gUpStatus = 413;
      return;
    }
    memcpy(gUpBuf + gUpGot, r.buf, r.currentSize);
    gUpGot += r.currentSize;
  } else {
    if (r.status == RAW_END && gUpBuf) gUpStatus = storeUpload();
    heap_caps_free(gUpBuf);
    gUpBuf = nullptr;
  }
}

static void handlePutDone()
{
  int status = gUpStatus;
  gUpStatus = 400;
  if (status == 200) web.send(200, "text/plain", "ok " + gUpName + " " + String(gUpGot) + " bytes");
  else web.send(status, "text/plain", status == 412 ? "photo changed" :
                status == 404 ? "photo removed" : status == 422 ? "invalid source" :
                status == 507 ? "PSRAM or SD write failed" :
                status == 503 ? "SD busy" : status == 409 ? "file exists" : "need 800x480 8/24bit uncompressed BMP");
}

static void handleImgList()
{
  SdGuard guard(500);
  if (!guard.held || !sdOk) { sendSdRetry(); return; }
  int start = web.arg("start").toInt();
  if (start < 0) start = 0;
  char current[sizeof(publishedImage)];
  Cfg c = webReadCfg(current);
  JsonDocument doc;
  JsonArray items = doc["items"].to<JsonArray>();
  if (!gGallery.entries) {
    const size_t bytes = sizeof(GalleryIndex::Entry) * GalleryIndex::Capacity;
    gGallery.entries = (GalleryIndex::Entry*)heap_caps_malloc(bytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    gGallery.count = -1;
  }
  const bool fresh = start == 0 && web.arg("refresh") == "1";
  bool complete = gGallery.readPage(IMG_DIR, start, millis(), fresh, [&](const char* name, uint64_t size) {
    JsonObject it = items.add<JsonObject>();
    it["n"] = String(name);  // FILINFO 的缓冲区在下一次遍历时会被复用
    it["s"] = size;
  });
  const int n = gGallery.count;
  const uint64_t sum = gGallery.bytes;
  doc["gver"] = gGallery.revision.load();
  guard.release();
  if (!complete) { sendSdRetry(); return; }
  doc["n"] = n;
  doc["used"] = sum;
  doc["fix"] = c.imgFix;
  doc["cur"] = current;
  doc["mode"] = c.mode;
  doc["every"] = c.imgEvery;
  if (start + (int)items.size() < n) doc["next"] = start + (int)items.size();
  sendJson(doc);
}

// 超时只返回忙，绝不在稍后悄悄执行删除。固定项由 appTask 在同一队列中按顺序清理。
static void handleImgDel()
{
  String nm = web.arg("name");
  if (!imgIsBmp(nm)) { web.send(400, "text/plain", "bad name"); return; }
  if (!webCommands || !uxQueueSpacesAvailable(webCommands)) {
    web.send(503, "text/plain", "command queue full"); return;
  }
  SdGuard guard(1000);
  if (!guard.held) { web.send(503, "text/plain", "SD busy"); return; }
  String path = String(IMG_DIR) + "/" + nm;
  if (!SD.exists(path) || !SD.remove(path)) {
    guard.release();
    web.send(404, "text/plain; charset=utf-8", "未找到图片或删除失败"); return;
  }
  gGallery.changed();
  guard.release();
  thCacheDrop(nm);
  WebCommand cmd{Action::Deleted};
  nm.toCharArray(cmd.text, sizeof(cmd.text));
  enqueueCommand(cmd, "已删除");
}

static void handleFix()
{
  String name = web.arg("name");
  if (name == "0") name = "";
  if (name.length() && !imgIsBmp(name)) { web.send(400, "text/plain", "bad name"); return; }
  WebCommand cmd{Action::Fix};
  name.toCharArray(cmd.text, sizeof(cmd.text));
  enqueueCommand(cmd, name.length() ? "已提交固定图片" : "已提交随机播放");
}

static void handleCast()
{
  String mode = web.arg("mode");
  if (mode != "frame" && mode != "info") { web.send(400, "text/plain", "mode = info|frame"); return; }
  WebCommand cmd{Action::Cast, mode == "frame" ? MODE_FRAME : MODE_INFO};
  cmd.apply = web.arg("next") == "1";
  enqueueCommand(cmd, mode == "frame" ? "电子相框" : "信息轮播");
}

static void handlePages()
{
  int mask = web.arg("mask").toInt();
  if (mask < 1 || mask > 127) { web.send(400, "text/plain", "mask 1..127"); return; }
  WebCommand cmd{Action::Pages, mask};
  if (web.hasArg("turn")) {
    int seconds = web.arg("turn").toInt();
    if (seconds < 30 || seconds > 3600) { web.send(400, "text/plain", "sec 30..3600"); return; }
    cmd.turn = seconds;
  }
  web.arg("seq").toCharArray(cmd.text, sizeof(cmd.text));
  enqueueCommand(cmd, "轮播顺序已提交");
}

static void handleImgEvery()
{
  int sec = web.arg("sec").toInt();
  if (sec < 30 || sec > 86400) { web.send(400, "text/plain", "sec must be 30..86400"); return; }
  enqueueCommand({Action::FrameInterval, sec}, "换图间隔已提交");
}

// ---------------------------------------------------------------- 缩略图墙
// 160×96 和 400×240 预览均按采样点在原图中的行号分档。
#define TH_W 160
#define TH_H 96

// 按需增加缓存，最多 96 张。预留同时打开两张 24 位原图的空间给编辑和替换。
static constexpr int THC_N = 96;
static int gThCapacity = 0;
static uint8_t* gThCache[THC_N];
static String   gThCacheName[THC_N];
static uint8_t  gThCacheSlot = 0;

// PSRAM 有碎片时总空闲量未必能拼出连续大块。原图优先，按需释放尾部缩略图。
static uint8_t* allocPhotoBuffer(size_t n)
{
  for (;;) {
    uint8_t* p = (uint8_t*)heap_caps_malloc(n, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (p || !gThCapacity) return p;
    const int last = --gThCapacity;
    heap_caps_free(gThCache[last]);
    gThCache[last] = nullptr;
    gThCacheName[last] = "";
    if (gThCacheSlot >= gThCapacity) gThCacheSlot = 0;
  }
}

static int thCacheFind(const String& nm)
{
  if (gThumbReset.exchange(false)) {
    for (auto& name : gThCacheName) name = "";
    gThCacheSlot = 0;
  }
  for (int i = 0; i < gThCapacity; i++)
    if (gThCacheName[i].equalsIgnoreCase(nm)) return i;
  return -1;
}

static void thCacheDrop(const String& nm)
{
  int i = thCacheFind(nm);
  if (i >= 0) gThCacheName[i] = "";
}

static void thCachePut(const String& nm, const uint8_t* b, uint32_t n)
{
  int slot = 0;
  while (slot < gThCapacity && gThCacheName[slot].length()) ++slot;
  if (slot == gThCapacity) {
    constexpr uint32_t caps = MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT;
    if (slot < THC_N && heap_caps_get_free_size(caps) >= 2 * UP_CAP + 256 * 1024 + n) {
      gThCache[slot] = (uint8_t*)heap_caps_malloc(n, caps);
      if (gThCache[slot]) ++gThCapacity;
    }
    if (slot == gThCapacity) {
      if (!gThCapacity) return;
      slot = gThCacheSlot;
      gThCacheSlot = (slot + 1) % gThCapacity;
    }
  }
  memcpy(gThCache[slot], b, n);
  gThCacheName[slot] = nm;
}

static void handleThumb()
{
  String nm = web.arg("name");
  if (!imgIsBmp(nm)) { web.send(400, "text/plain", "bad name"); return; }

  web.sendHeader("Cache-Control", "no-store");
  const bool large = web.arg("large") == "1";
  const int w = large ? PREV_W : TH_W, h = large ? PREV_H : TH_H;
  const size_t tot = (size_t)w * h;
  const uint32_t tsz = BMP_HDR + tot;
  int hit = large ? -1 : thCacheFind(nm);
  if (hit >= 0) {                                // 命中：一条 16 KB，几十毫秒
    web.setContentLength(tsz);
    web.send(200, "image/bmp", "");
    web.sendContent((const char*)gThCache[hit], tsz);
    return;
  }

  // WebServer 逐个处理请求。复用它的发送缓冲，不触碰 appTask 发布的 gShotFile。
  static_assert(IMG_W == TH_W * 5 && IMG_H == TH_H * 5);
  static_assert(IMG_W == PREV_W * 2 && IMG_H == PREV_H * 2);
  if (!gShotSend) gShotSend = (uint8_t*)heap_caps_malloc(SNAP_MAX, MALLOC_CAP_SPIRAM);
  if (!gShotSend) { web.send(507, "text/plain", "no psram"); return; }
  uint8_t* g = gShotSend + BMP_HDR;
  const int step = large ? 2 : 5;
  bool unavailable = false;
  if (!imgDecodeFile(String(IMG_DIR) + "/" + nm, g, step, &unavailable)) {
    if (unavailable) {
      web.sendHeader("Retry-After", "1");
      web.send(503, "text/plain", "SD busy");
    } else web.send(400, "text/plain", "invalid BMP");
    return;
  }
  for (int y = 0; y < h; ++y) imgPreviewRow(y * step, g + (size_t)y * w, w);

  // 就地上下翻：BMP 正高度要求底行在前（g 是图上缘在前）
  for (int a = 0, z = h - 1; a < z; a++, z--) {
    uint8_t* pa = g + (size_t)a * w;
    uint8_t* pz = g + (size_t)z * w;
    for (int i = 0; i < w; i++) { uint8_t t = pa[i]; pa[i] = pz[i]; pz[i] = t; }
  }
  bmpHeader(gShotSend, w, h, tot);
  if (!large) thCachePut(nm, gShotSend, tsz);
  web.setContentLength(tsz);
  web.send(200, "image/bmp", "");
  web.sendContent((const char*)gShotSend, tsz);
}

// 档位反射率表 / 每轮帧数下发给网页：网页上传预览必须和板子用同一份，
static void handleRef()
{
  const float* ref = imgRefTable();
  String o;
  if (!o.reserve(6400)) { web.send(503, "text/plain", "memory busy"); return; }
  o = "{\"ref\":[";
  char f[16];
  for (int i = 0; i <= IMG_NLV; i++) {
    snprintf(f, sizeof(f), i ? ",%.4f" : "%.4f", ref[i]);
    o += f;
  }
  o += "],\"rounds\":[";
  for (int i = 0; i < IMG_NLV; i++) {
    snprintf(f, sizeof(f), i ? ",%u" : "%u", (unsigned)IMG_ROUNDS[i]);
    o += f;
  }
  o += "],\"shadow\":";
  snprintf(f, sizeof(f), "%.2f", (double)IMG_SHADOW);
  o += f;
  snprintf(f, sizeof(f), ",\"mode\":%d,\"pm\":", (int)IMG_MAP_MODE);
  o += f;
  o += IMG_MAP_MODE == 1 ? "1" : "0";
  // The upload editor expands these measured bands once, not once per frame.
  o += ",\"bands\":\"";
  const char* hex = "0123456789abcdef";
  for (const auto& row : IMG_ROW_F) for (uint8_t v : row) {
    o += hex[v >> 4]; o += hex[v & 15];
  }
  o += "\",\"black\":";
  o += (int)IMG_ROW_B;
  o += ",\"white\":";
  o += (int)IMG_ROW_W;
  o += ",\"gray\":[";
  for (int k = 0; k <= IMG_NLV; ++k) {
    if (k) o += ',';
    o += (int)imgReflect(k);
  }
  o += "]}";
  web.send(200, "application/json", o);
}

// ---------------------------------------------------------------- WiFi
static void handleWifiScan()
{
  if (wifiStep == WifiStep::Checking) { web.send(503); return; }
  int n = WiFi.scanNetworks(false, true, false, 170);
  JsonDocument doc;
  JsonArray results = doc.to<JsonArray>();
  for (int i = 0; i < n && results.size() < 25; ++i) {
    String ssid = WiFi.SSID(i);
    if (!ssid.length()) continue;
    JsonObject item = results.add<JsonObject>();
    item["ssid"] = ssid;
    item["rssi"] = WiFi.RSSI(i);
    item["enc"] = WiFi.encryptionType(i) == WIFI_AUTH_OPEN ? 0 : 1;
  }
  WiFi.scanDelete();
  sendJson(doc);
}

static void handleWifiConnect()
{
  if (setupActive && web.header("X-Ink-Setup") != "1") { web.send(403); return; }
  String ssid = web.arg("ssid"), pass = web.arg("pass");
  if (!ssid.length() || ssid.length() >= sizeof(Cfg::ssid) || pass.length() >= sizeof(Cfg::pass) ||
      ssid.length() != strlen(ssid.c_str()) || pass.length() != strlen(pass.c_str())) {
    web.send(400, "text/plain", "ssid 1..32 bytes, pass <=63 bytes"); return;
  }
  if (!wifiClaim(WifiStep::Checking)) { web.send(503); return; }
  WebCommand cmd{Action::Wifi};
  ssid.toCharArray(cmd.text, sizeof(cmd.text));
  pass.toCharArray(cmd.extra, sizeof(cmd.extra));
  if (!enqueueCommand(cmd, "正在试连，成功后保存")) wifiStep = WifiStep::Idle;
}

static void handleWifiStatus()
{
  JsonDocument doc;
  const auto step = wifiStep.load();
  const char* names[] = {"idle", "checking", "failed", "storage", "connected", "checking"};
  doc["step"] = names[unsigned(step)];
  if (step == WifiStep::Connected) doc["ip"] = WiFi.localIP().toString();
  sendJson(doc);
}

// 仅 appTask 修改 cfg、页面和时钟。批量处理时只写一次卡，I/O 期间新到的消息留到下一次。
static void webApplyPending()
{
  if (millis() - gSdStatAt > 30000U) {
    gSdStatAt = millis();
    webDiskStats();
  }
  if (!webCommands) return;
  unsigned count = uxQueueMessagesWaiting(webCommands);
  if (!count) return;
  webApplying = true;
  bool save = false, wifi = false, geoFailed = false;
  const Cfg before = cfg;
  WebCommand c{};
  while (count-- && xQueueReceive(webCommands, &c, 0) == pdTRUE) {
    switch (c.action) {
      case Action::City: {
        float lat = cfg.lat, lon = cfg.lon;
        if (WiFi.status() != WL_CONNECTED) wifiJoin(10);
        if (!geocodeCity(c.text, lat, lon)) { geoFailed = true; break; }
        copyUtf8(cfg.city, sizeof(cfg.city), c.text);
        cfg.lat = lat;
        cfg.lon = lon;
        wx = WxData{};
        lastWx = wxFailAt = 0;
        wxFresh = false;
        save = true;
        dropPrefetch();
        if (c.apply && modeInfo()) gCmd.askJump(1);
        break;
      }
      case Action::Countdown:
        cfg.payday = c.value;
        copyUtf8(cfg.cdName, sizeof(cfg.cdName), c.text);
        copyUtf8(cfg.cdDate, sizeof(cfg.cdDate), c.extra);
        save = true;
        dropPrefetch();
        if (c.apply && modeInfo()) gCmd.askJump(4);
        break;
      case Action::Wifi:
        if (!wifiTry(c.text, c.extra)) break;
        copyUtf8(cfg.ssid, sizeof(cfg.ssid), c.text);
        copyUtf8(cfg.pass, sizeof(cfg.pass), c.extra);
        wifi = strcmp(cfg.ssid, before.ssid) || strcmp(cfg.pass, before.pass);
        save |= wifi;
        if (!wifi) wifiStep = setupActive ? WifiStep::Connected : WifiStep::Idle;
        break;
      case Action::Turn:
        cfg.turn = c.value;
        save = true;
        break;
      case Action::FrameInterval:
        cfg.imgEvery = frameInterval(c.value);
        gImgAt = millis();
        save = true;
        break;
      case Action::Fix:
        copyUtf8(cfg.imgFix, sizeof(cfg.imgFix), c.text);
        save = true;
        break;
      case Action::Deleted:
        if (String(cfg.imgFix).equalsIgnoreCase(c.text)) {
          cfg.imgFix[0] = 0;
          save = true;
        }
        break;
      case Action::Cast:
        if (cfg.mode != c.value) {
          cfg.mode = c.value;
          gCmd.modeFlush = modeInfo();
          gCmd.askJump(modeInfo() ? firstPage() + 1 : PAGE_COUNT);
          save = true;
        }
        if (modeFrame() && c.apply) {
          // “立即换一张”只跳过这一次固定项，下一轮仍尊重用户选择。
          gCmd.askJump(PAGE_COUNT, "0");
        }
        break;
      case Action::Pages: {
        cfg.pageMask = c.value;
        if (c.turn) cfg.turn = c.turn;
        if (*c.text) cfgSetSequence(cfg, c.text);
        else cfgSeqFix(cfg);
        int selected = gCmd.jump ? gCmd.jump - 1 : page;
        if (modeInfo() && selected < PAGE_IMG && !(cfg.pageMask & (1U << selected)))
          gCmd.askJump(firstPage() + 1);
        dropPrefetch();
        save = true;
        break;
      }
      case Action::Jump:
        if (modeInfo() || c.value == PAGE_COUNT) gCmd.askJump(c.value, c.text);
        break;
      case Action::Refresh:
        wxFresh = false;
        wxFailAt = 0;
        gCmd.askRedraw();
        break;
      case Action::ClearQuote:
        clearQuoteCache();
        dropPrefetch();
        break;
      case Action::Market:
        gForceLive = c.value < 0 ? !gForceLive : (bool)c.value;
        dropPrefetch();
        break;
    }
    beat();
  }
  bool saved = !save || cfgSaveSd();
  if (!saved) {
    Serial.println("cfg: write failed, changes only in RAM");
    if (wifi) {
      memcpy(cfg.ssid, before.ssid, sizeof(cfg.ssid));
      memcpy(cfg.pass, before.pass, sizeof(cfg.pass));
      wifiRestore(WifiStep::Storage);
    }
  }
  if (save || geoFailed) webSaveState = !saved ? -1 : geoFailed ? -2 : 1;
  webPublishCfg();
  webApplying = false;
  if (wifi && saved) {
    wifiStep = WifiStep::Connected;
    wifiShowAddress(true);
    ESP.restart();
  }
}

static void handlePage()
{
  int n = web.arg("n").toInt();
  if (n < 1 || n > PAGE_COUNT) { web.send(400, "text/plain", "n out of range"); return; }
  String name = web.arg("img");
  if (name.length() && (n != PAGE_COUNT || (name != "0" && !imgIsBmp(name)))) {
    web.send(400, "text/plain", "bad image request"); return;
  }
  WebCommand cmd{Action::Jump, n};
  name.toCharArray(cmd.text, sizeof(cmd.text));
  enqueueCommand(cmd, "跳页已提交");
}

static void handleTurn()
{
  int s = web.arg("sec").toInt();
  if (s < 30 || s > 3600) { web.send(400, "text/plain", "sec must be 30..3600"); return; }
  enqueueCommand({Action::Turn, s}, "轮播间隔已提交");
}

static void handleRefresh()
{
  enqueueCommand({Action::Refresh}, "重画已提交");
}

static void handleMarket()
{
  bool specified = web.hasArg("live");
  int live = specified ? (web.arg("live").toInt() != 0) : -1;
  enqueueCommand({Action::Market, live}, "行情设置已提交");
}

static void handleQuoteClear()
{
  enqueueCommand({Action::ClearQuote}, "清理金句缓存已提交");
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
  web.sendHeader("Cache-Control", "no-store");
  web.sendHeader("Content-Encoding", "gzip");
  web.send_P(200, "text/html; charset=utf-8", (PGM_P)WEB_HTML_GZ, sizeof(WEB_HTML_GZ));
}

// Match hotspot traffic before registering any SD, photo or upload handlers.
// A post-parse middleware would be too late for the streaming upload callback.
class SetupRoute final : public RequestHandler {
public:
  bool canHandle(WebServer& server, HTTPMethod, const String&) override {
    return setupActive && server.client().localIP() == WiFi.softAPIP();
  }
  bool handle(WebServer& server, HTTPMethod method, const String& uri) override {
    if (method != HTTP_GET || uri.startsWith("/api/")) server.send(403);
    else if (uri == "/setup" && (server.hostHeader() == WiFi.softAPIP().toString() ||
                                 server.hostHeader() == WiFi.softAPIP().toString() + ":80")) handleRoot();
    else {
      server.sendHeader("Location", "http://" + WiFi.softAPIP().toString() + "/setup");
      server.sendHeader("Cache-Control", "no-store");
      server.send(302);
    }
    return true;
  }
};

static void webBegin()
{
  webCommands = xQueueCreate(12, sizeof(WebCommand));
  if (!webCommands) Serial.println("web: no command queue");
  webPublishCfg();
  shotLock = xSemaphoreCreateMutex();
  gShotFile = (uint8_t*)heap_caps_malloc(SNAP_MAX, MALLOC_CAP_SPIRAM);
  webDiskStats();
  gSdStatAt = millis();
  static const char* upKeys[] = {"X-Name", "X-Create-Only", "If-Match", "X-Ink-Setup"};
  web.collectHeaders(upKeys, sizeof(upKeys) / sizeof(upKeys[0]));
  web.on("/api/wifi/status", HTTP_GET, handleWifiStatus);
  web.on("/api/wifi/scan", HTTP_GET, handleWifiScan);
  web.on("/api/wifi/connect", HTTP_POST, handleWifiConnect);
  web.addHandler(new SetupRoute());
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
  web.on("/api/fs", handleFs);
  web.on("/api/img", handleImgList);
  web.on("/api/del", handleImgDel);
  web.on("/api/fix", handleFix);
  web.on("/api/cast", handleCast);
  web.on("/api/pages", handlePages);
  web.on("/api/imgevery", handleImgEvery);
  web.on("/api/thumb", handleThumb);
  web.on("/api/photo", HTTP_GET, handlePhoto);
  web.on("/api/photo", HTTP_POST, handlePutDone, handlePutData);
  web.on("/api/ref", handleRef);
  web.on("/api/put", HTTP_POST, handlePutDone, handlePutData);
  web.on("/api/log/clear", handleLogClear);
  web.onNotFound([]() { web.send(404, "text/plain", "404"); });
  web.begin();
  Serial.printf("web: http://%s/ shot=%s heap=%u\n",
                WiFi.localIP().toString().c_str(),
                gShotFile && shotLock ? "psram ok" : "FAIL",
                (unsigned)ESP.getFreeHeap());
}

static void webTick()
{
  web.handleClient();
}
