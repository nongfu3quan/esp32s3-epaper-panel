// SD card on the HW-203 breakout: dedicated SPI bus (HSPI/SPI3), 40 MHz,
// so the e-paper keeps FSPI/SPI2 to itself. Core patch: the 25 MHz clamp in
// SD's sd_diskio.cpp is raised to 50 MHz, otherwise SD.begin(..., 40000000)
// silently runs at 25 MHz.
#pragma once
#include <SD.h>
#include <SPI.h>
#include <esp_system.h>
#include <HTTPClient.h>

#define SD_CS    21
#define SD_SCK   47
#define SD_MOSI  48
#define SD_MISO  14
#define SD_FREQ  40000000UL
#define SD_FONT  "/fonts/all.bin"
#define SD_FONT_TMP "/fonts/all.new"   // 先写临时文件，完成后再改名：中断不会毁掉在用的字库
#define SD_FONT_URL "http://192.168.10.164:8000/all.bin"
#define SD_LOG   "/boot.log"
#define SD_LOG1  "/boot.log.1"
#define SD_LOG_MAX  (256UL * 1024UL)   // rotate at 256 KB, two generations = 512 KB cap

SPIClass sdSPI(HSPI);
bool sdOk = false;
File fontFile;               // /fonts/all.bin, kept open for glyph reads
static uint8_t sdBuf[4096];

static const char* sdResetName()
{
  switch (esp_reset_reason()) {
    case ESP_RST_POWERON:  return "poweron";
    case ESP_RST_SW:       return "sw";
    case ESP_RST_PANIC:    return "panic";
    case ESP_RST_INT_WDT:  return "int_wdt";
    case ESP_RST_TASK_WDT: return "task_wdt";
    case ESP_RST_WDT:      return "wdt";
    case ESP_RST_BROWNOUT: return "brownout";
    case ESP_RST_DEEPSLEEP:return "deepsleep";
    default:               return "other";
  }
}

// Two-file ring: /boot.log grows to 256 KB, then replaces the previous
// /boot.log.1. Worst case on card is 512 KB, ~20 days at 22 KB/day.
static void sdRotate()
{
  if (!SD.exists(SD_LOG)) return;
  File f = SD.open(SD_LOG, FILE_READ);
  if (!f) return;
  size_t sz = f.size();
  f.close();
  if (sz < SD_LOG_MAX) return;
  SD.remove(SD_LOG1);
  bool ok = SD.rename(SD_LOG, SD_LOG1);
  Serial.printf("sd: rotate %lu KB -> boot.log.1 %s\n", (unsigned long)(sz / 1024),
                ok ? "ok" : "FAIL");
}

static bool sdWriteLine(const char* path, const char* s)
{
  if (!sdOk) return false;
  static uint8_t tick = 0;
  if (++tick >= 16) { tick = 0; sdRotate(); }
  File f = SD.open(path, FILE_APPEND);
  if (!f) return false;
  f.print(s);
  f.close();
  return true;
}

bool sdBoot()
{
  // SD's diskio never configures the bus, the pins have to be bound first.
  sdSPI.begin(SD_SCK, SD_MISO, SD_MOSI, SD_CS);
  for (int i = 0; i < 4 && !sdOk; i++) {
    sdOk = SD.begin(SD_CS, sdSPI, SD_FREQ);
    if (!sdOk) { delay(150); sdSPI.begin(SD_SCK, SD_MISO, SD_MOSI, SD_CS); }
  }
  if (!sdOk) { Serial.println("sd: mount failed at 40 MHz"); return false; }

  uint64_t mb = SD.cardSize() / (1024ULL * 1024ULL);
  Serial.printf("sd: ok %llu MB %lu MHz\n", mb, (unsigned long)(SD_FREQ / 1000000));

  fontFile = SD.open(SD_FONT, FILE_READ);
  if (fontFile) Serial.printf("sd: fonts %lu KB\n", (unsigned long)(fontFile.size() / 1024));
  else Serial.println("sd: /fonts/all.bin missing -- text will not draw");
  return true;
}

// Random byte fetch from /fonts/all.bin, one glyph at a time.
// A single bad read used to poison the handle for the rest of the run: every
// later glyph came back empty and the page lost most of its text.  On the first
// failure the handle is dropped and reopened (and the card re-mounted if that
// still fails), then the same read is retried once.
// ---------------------------------------------------------------------------
// glyph cache: every bitmap pulled off the card is kept in PSRAM, so a page
// drawn a second time costs no SD traffic at all.  Bounded by a byte pool plus
// an offset table; on overflow the whole cache is dropped and refilled (worst
// case we are back to one SD read per glyph, which is the old behaviour).
// ---------------------------------------------------------------------------
static uint8_t*  gPool = nullptr;
static uint32_t  gPoolUsed = 0;
static const uint32_t GPOOL_BYTES = 3UL * 1024UL * 1024UL;

struct GEnt { uint32_t off; uint32_t pos; uint16_t len; };
static GEnt*    gEnt = nullptr;
static uint16_t gEntN = 0;
static const uint16_t GENT_MAX = 3072;
uint32_t gCacheHits = 0, gCacheMiss = 0;

static void gCacheInit()
{
  if (gPool && gEnt) return;
  gPool = (uint8_t*)ps_malloc(GPOOL_BYTES);
  gEnt  = (GEnt*)ps_malloc(sizeof(GEnt) * GENT_MAX);
  if (!gPool || !gEnt) {
    if (gPool) { free(gPool); gPool = nullptr; }
    if (gEnt)  { free(gEnt);  gEnt  = nullptr; }
    Serial.println("sd: glyph cache off (ps_malloc failed)");
  }
}

static void gCacheReset() { gPoolUsed = 0; gEntN = 0; }

static bool gCacheGet(uint32_t off, uint8_t* dst, uint32_t len)
{
  if (!gPool || !len) return false;
  for (uint16_t i = 0; i < gEntN; i++)
    if (gEnt[i].off == off && gEnt[i].len == len) {
      memcpy(dst, gPool + gEnt[i].pos, len);
      gCacheHits++;
      return true;
    }
  gCacheMiss++;
  return false;
}

static void gCachePut(uint32_t off, const uint8_t* src, uint32_t len)
{
  if (!gPool || !len || len > 8192) return;
  if (gEntN >= GENT_MAX || gPoolUsed + len > GPOOL_BYTES) gCacheReset();
  gEnt[gEntN].off = off;
  gEnt[gEntN].len = (uint16_t)len;
  gEnt[gEntN].pos = gPoolUsed;
  memcpy(gPool + gPoolUsed, src, len);
  gPoolUsed += len;
  gEntN++;
}

uint32_t gFontFails = 0;
static uint8_t gConsecFails = 0;
uint32_t gReadCalls = 0, gReadRetries = 0, gReadUs = 0;
uint32_t gBlkHits = 0, gBlkMiss = 0;

// --- 4 KB block cache --------------------------------------------------------
// The cost of a read here is not the 512..4096 bytes on the wire, it is the
// f_lseek: FatFs walks the cluster chain on a backwards jump, so every call costs
// ~40 ms no matter how few bytes it wants.  Reading 4 KB at a time therefore buys
// 8x the glyphs for the same command cost on dense pages, and costs nothing extra
// on sparse ones (one command either way).
static const uint16_t BLK_SZ = 4096;
static const uint16_t BLK_N  = 128;                  // 512 KB in PSRAM
static uint8_t*  gBlk = nullptr;
static uint32_t* gBlkKey = nullptr;
static uint16_t* gBlkGot = nullptr;
static uint16_t  gBlkNext = 0;

static void blkInit()
{
  if (gBlk && gBlkKey && gBlkGot) return;
  gBlk    = (uint8_t*)ps_malloc((size_t)BLK_N * BLK_SZ);
  gBlkKey = (uint32_t*)ps_malloc(sizeof(uint32_t) * BLK_N);
  gBlkGot = (uint16_t*)ps_malloc(sizeof(uint16_t) * BLK_N);
  if (!gBlk || !gBlkKey || !gBlkGot) {
    if (gBlk) { free(gBlk); gBlk = nullptr; }
    if (gBlkKey) { free(gBlkKey); gBlkKey = nullptr; }
    if (gBlkGot) { free(gBlkGot); gBlkGot = nullptr; }
    return;
  }
  for (uint16_t i = 0; i < BLK_N; i++) { gBlkKey[i] = 0xFFFFFFFFu; gBlkGot[i] = 0; }
}

// one block off the card, with the retry / reopen / remount ladder
static bool blkReadRaw(uint32_t b, uint8_t* dst, uint16_t* got)
{
  uint32_t off = b * BLK_SZ;
  uint32_t us0 = micros();
  gReadCalls++;
  for (int i = 0; i < 3; i++) {
    if (!fontFile && !(fontFile = SD.open(SD_FONT, FILE_READ))) { delay(5); continue; }
    if (fontFile.seek(off)) {
      uint32_t avail = (fontFile.size() > off) ? (uint32_t)(fontFile.size() - off) : 0;
      uint32_t want = (avail > BLK_SZ) ? BLK_SZ : avail;
      size_t gotn = fontFile.read(dst, want);
      if (gotn == want && want > 0) {
        *got = (uint16_t)want;
        gConsecFails = 0; gReadUs += micros() - us0; return true;
      }
    }
    gReadRetries++;
    if (fontFile) fontFile.close();
    delay(5);
  }
  gFontFails++;
  if (++gConsecFails >= 3) {
    Serial.printf("sd: %lu block reads lost -> remount\n", (unsigned long)gConsecFails);
    sdBoot();
    gConsecFails = 0;
  }
  bool ok = false;
  if (!fontFile && !(fontFile = SD.open(SD_FONT, FILE_READ))) ok = false;
  else if (fontFile.seek(off)) {
    uint32_t avail = (fontFile.size() > off) ? (uint32_t)(fontFile.size() - off) : 0;
    uint32_t want = (avail > BLK_SZ) ? BLK_SZ : avail;
    size_t gotn = fontFile.read(dst, want);
    if (gotn == want && want > 0) { *got = (uint16_t)want; ok = true; }
  }
  gReadUs += micros() - us0;
  return ok;
}

static uint8_t* blkGet(uint32_t b, uint16_t* got)
{
  if (!gBlk) return nullptr;
  for (uint16_t i = 0; i < BLK_N; i++)
    if (gBlkKey[i] == b) { gBlkHits++; *got = gBlkGot[i]; return gBlk + (size_t)i * BLK_SZ; }
  uint16_t slot = gBlkNext;
  gBlkNext = (gBlkNext + 1) % BLK_N;
  uint8_t* p = gBlk + (size_t)slot * BLK_SZ;
  uint16_t g = 0;
  if (!blkReadRaw(b, p, &g)) { gBlkKey[slot] = 0xFFFFFFFFu; gBlkGot[slot] = 0; return nullptr; }
  gBlkKey[slot] = b;
  gBlkGot[slot] = g;
  gBlkMiss++;
  *got = g;
  return p;
}

// copy [off, off+len) through the block cache
static bool fontReadSD(uint32_t off, uint8_t* dst, uint32_t len)
{
  if (!sdOk || !len) return false;
  blkInit();
  if (!gBlk) return false;
  uint32_t us0 = micros();
  uint32_t b = off / BLK_SZ, pos = off % BLK_SZ, left = len;
  while (left) {
    uint16_t got = 0;
    uint8_t* src = blkGet(b, &got);
    if (!src) { gReadUs += micros() - us0; return false; }
    uint32_t n = (uint32_t)BLK_SZ - pos;
    if (n > left) n = left;
    if (pos + n > got) { gReadUs += micros() - us0; return false; }   // ran off EOF
    memcpy(dst, src + pos, n);
    dst += n; left -= n; b++; pos = 0;
  }
  gReadUs += micros() - us0;
  return true;
}

// cached front end: PSRAM hit first, card only on a miss
bool fontRead(uint32_t off, uint8_t* dst, uint32_t len)
{
  if (!sdOk) return false;
  gCacheInit();
  if (gCacheGet(off, dst, len)) return true;
  if (fontReadSD(off, dst, len)) { gCachePut(off, dst, len); return true; }
  return false;
}

// ---------------------------------------------------------------------------
// /sd/quotes/<slot>.txt -- one line per sentence, chosen by time of day so the
// page says something that fits the hour instead of a random verse.
// ---------------------------------------------------------------------------
static const char* QT_FILE[6] = {
  "/quotes/morning.txt", "/quotes/forenoon.txt", "/quotes/noon.txt",
  "/quotes/afternoon.txt", "/quotes/evening.txt", "/quotes/night.txt"
};

int quoteSlot(int hour)
{
  if (hour >= 5 && hour < 9) return 0;
  if (hour < 12) return 1;
  if (hour < 14) return 2;
  if (hour < 17) return 3;
  if (hour < 21) return 4;
  return 5;
}

bool sdQuote(int slot, String& out)
{
  if (!sdOk || slot < 0 || slot > 5) return false;
  File f = SD.open(QT_FILE[slot], FILE_READ);
  if (!f) return false;
  String all;
  all.reserve(4096);
  while (f.available()) all += (char)f.read();
  f.close();
  if (!all.length()) return false;

  const char* p = all.c_str();
  int n = 0;
  for (const char* q = p; *q; q++) if (*q == '\n') n++;
  if (!n) return false;

  struct tm now;
  time_t tt = time(nullptr);
  localtime_r(&tt, &now);
  int seed = (now.tm_yday * 7 + slot * 3) % n;
  for (int k = 0; k < 4; k++) {
    int idx = (seed + k) % n;
    int line = 0;
    const char* s = p;
    while (line < idx) {
      s = strchr(s, '\n');
      if (!s) break;
      s++; line++;
    }
    if (!s) break;
    const char* e = strchr(s, '\n');
    if (!e) e = s + strlen(s);
    String one = String(s).substring(0, e - s);
    one.trim();
    if (!one.length()) continue;
    if (gQuoteOk && !gQuoteOk(one.c_str())) continue;
    out = one;
    return true;
  }
  return false;
}

// 'U': generic file load over serial, "<path> <bytes>\n" then 512-byte chunks.
void sdUploadFile()
{
  if (!sdOk) { Serial.println("sd: upload -- card not mounted"); return; }
  Serial.println("UPL");
  while (!Serial.available()) delay(20);
  String head = Serial.readStringUntil('\n');
  char path[64] = {0};
  unsigned long bytes = 0;
  if (sscanf(head.c_str(), "%63s %lu", path, &bytes) != 2 || !bytes) {
    Serial.println("sd: upload -- bad header");
    return;
  }
  if (fontFile && strstr(path, "/fonts/")) fontFile.close();
  char dir[64]; strcpy(dir, path);      // /quotes/noon.txt -> create /quotes first
  char* sl = strrchr(dir, '/');
  if (sl && sl != dir) { *sl = 0; SD.mkdir(dir); }
  File f = SD.open(path, FILE_WRITE);
  if (!f) { Serial.printf("sd: upload -- cannot open %s\n", path); return; }
  Serial.printf("sd: upload %s %lu bytes\n", path, bytes);

  uint32_t got = 0, t0 = millis(), mark = t0;
  int stall = 0;
  while (got < bytes) {
    size_t n = Serial.readBytes(sdBuf, 512);
    if (n == 0) { if (++stall > 120) break; delay(5); continue; }
    stall = 0;
    f.write(sdBuf, n);
    got += n;
    beat();
    Serial.write('.');
    if (millis() - mark > 5000) {
      mark = millis();
      Serial.printf("\nsd: %lu/%lu KB\n", (unsigned long)(got / 1024), bytes / 1024);
    }
  }
  f.close();
  Serial.printf("\nsd: upload done %lu/%lu bytes in %lu ms\n", (unsigned long)got, bytes,
                (unsigned long)(millis() - t0));
}

// 'L': stream /fonts/all.bin in over USB serial. The AP isolates clients, so
// WiFi is out; the link switches to 921600 for the body and back afterwards.
void fontLoadSerial()
{
  if (!sdOk) { Serial.println("sd: load -- card not mounted"); return; }
  if (fontFile) fontFile.close();
  SD.mkdir("/fonts");
  SD.remove(SD_FONT_TMP);
  File f = SD.open(SD_FONT_TMP, FILE_WRITE);
  if (!f) { Serial.println("sd: load -- open target FAIL"); return; }

  Serial.println("SDR");                       // host: send "<bytes>\n"
  uint32_t total = 0;
  while (!Serial.available()) delay(20);
  total = Serial.parseInt();
  if (total == 0) { f.close(); return; }

  // 115200 tops out at 11 KB/s and a per-chunk ack costs more than it saves,
  // so both ends move to 921600 for the body and come back afterwards.
  Serial.println("sd: baud 2000000");
  delay(200);
  Serial.end();
  Serial.setRxBufferSize(8192);      // 4 KB ack window needs head room while the card stalls
  Serial.begin(2000000);
  delay(200);
  Serial.printf("sd: load %lu bytes at 2000000\n", (unsigned long)total);

  uint32_t got = 0, t0 = millis(), mark = t0, since = 0;
  int stall = 0;
  while (got < total) {
    // 1 KB chunk, a '.' ack every 4 KB: the ack window throttles the host, and the
    // 8 KB UART buffer absorbs a stalled sector erase without dropping bytes.
    uint32_t need = total - got; if (need > 1024) need = 1024;
    size_t n = 0; uint32_t w0 = millis();
    while (n < need && millis() - w0 < 1500) {
      size_t r = Serial.readBytes(sdBuf + n, need - n);
      n += r;
      if (!r) delay(1);
    }
    if (n == 0) { if (++stall > 40) break; delay(5); continue; }
    stall = 0;
    f.write(sdBuf, n);
    got += n;
    since += n;
    beat();                      // a 11 MB load takes minutes; keep the wd quiet
    if (since >= 4096) { since = 0; Serial.write('.'); }
  }
  f.close();

  delay(300);
  Serial.end();
  Serial.begin(115200);
  delay(200);
  Serial.printf("sd: loaded %lu/%lu KB\n", (unsigned long)(got / 1024),
                (unsigned long)(total / 1024));
  bool ok = (got == total);
  if (ok) {
    if (SD.exists(SD_FONT)) SD.remove(SD_FONT);   // 旧文件删除后立刻改名，中途断电也能留住旧字库
    SD.rename(SD_FONT_TMP, SD_FONT);
  } else {
    SD.remove(SD_FONT_TMP);
  }
  Serial.printf("sd: commit %s\n", ok ? "ok" : "FAIL");
  File chk = SD.open(SD_FONT, FILE_READ);
  if (chk) { Serial.printf("sd: on card %lu KB\n", (unsigned long)(chk.size() / 1024)); chk.close(); }
  fontFile = SD.open(SD_FONT, FILE_READ);
  Serial.printf("sd: font handle %s\n", fontFile ? "open" : "NULL");
}

// 'P': the board listens on :8080 and the PC pushes /fonts/all.bin into it.
// Inbound to the PC is blocked by its firewall, outbound is not.
void fontPush()
{
  if (!sdOk) { Serial.println("sd: push -- card not mounted"); return; }
  if (WiFi.status() != WL_CONNECTED && !wifiJoin(10)) { Serial.println("sd: push -- no wifi"); return; }

  WiFiServer srv(8080);
  srv.begin();
  Serial.printf("sd: push server on %s:8080 -- waiting 120 s\n", WiFi.localIP().toString().c_str());

  WiFiClient cl;
  uint32_t t0 = millis();
  while (millis() - t0 < 120000) {
    cl = srv.accept();
    if (cl) break;
    delay(50);
  }
  if (!cl) { Serial.println("sd: push -- no client"); return; }
  Serial.println("sd: push -- client in");

  if (fontFile) fontFile.close();
  SD.mkdir("/fonts");
  SD.remove(SD_FONT_TMP);
  File f = SD.open(SD_FONT_TMP, FILE_WRITE);
  if (!f) { Serial.println("sd: push -- open target FAIL"); cl.stop(); return; }

  uint32_t got = 0, mark = millis();
  int stall = 0;
  while (true) {
    int n = cl.read(sdBuf, sizeof(sdBuf));
    if (n > 0) {
      f.write(sdBuf, n);
      got += n;
      stall = 0;
    } else {
      if (!cl.connected() || ++stall > 40) break;
      delay(20);
      continue;
    }
    if (millis() - mark > 3000) {
      mark = millis();
      Serial.printf("sd: %lu KB %lu KB/s\n", (unsigned long)(got / 1024),
                    (unsigned long)((got / 1024) * 1000 / max(1UL, millis() - t0)));
    }
    if (millis() - t0 > 300000) { Serial.println("sd: push timeout"); break; }
  }
  f.close();
  cl.stop();
  srv.end();
  Serial.printf("sd: pushed %lu KB in %lu ms\n", (unsigned long)(got / 1024),
                (unsigned long)(millis() - t0));
  File chk = SD.open(SD_FONT_TMP, FILE_READ);
  uint32_t gotSize = chk ? chk.size() : 0;
  if (chk) chk.close();
  bool ok = gotSize >= 1024 && got == gotSize;
  if (ok) {                                 // 大小对得上才顶替旧字库
    if (SD.exists(SD_FONT)) SD.remove(SD_FONT);
    SD.rename(SD_FONT_TMP, SD_FONT);
  }
  Serial.printf("sd: commit %s (%lu KB)\n", ok ? "ok" : "FAIL", (unsigned long)(gotSize / 1024));
  fontFile = SD.open(SD_FONT, FILE_READ);
  Serial.printf("sd: font handle %s\n", fontFile ? "open" : "NULL");
}

// 'F': pull /fonts/all.bin off the PC over a raw socket (the card is inside the
// device, so HTTP over WiFi is the only way to get 11 MB onto it).
void fontFetch()
{
  if (!sdOk) { Serial.println("sd: fetch -- card not mounted"); return; }
  if (WiFi.status() != WL_CONNECTED && !wifiJoin(10)) { Serial.println("sd: fetch -- no wifi"); return; }

  if (fontFile) fontFile.close();
  Serial.printf("sd: fetch start %s\n", SD_FONT_URL);
  uint32_t t0 = millis();

  WiFiClient cl;
  cl.setTimeout(10000);
  if (!cl.connect("192.168.10.164", 8000, 8000)) { Serial.println("sd: fetch -- connect FAIL"); return; }
  cl.print("GET /all.bin HTTP/1.0\r\nHost: 192.168.10.164\r\nConnection: close\r\n\r\n");

  // header block ends with an empty line
  int guard = 0;
  while (cl.connected() && guard++ < 400) {
    String line = cl.readStringUntil('\n');
    if (line.length() == 0 || line == "\r\n" || line == "\r") break;
  }
  Serial.printf("sd: fetch headers after %lu ms\n", (unsigned long)(millis() - t0));

  SD.mkdir("/fonts");
  SD.remove(SD_FONT_TMP);
  File f = SD.open(SD_FONT_TMP, FILE_WRITE);
  if (!f) { Serial.println("sd: fetch -- open target FAIL"); return; }

  uint32_t got = 0, mark = millis();
  int stall = 0;
  while (true) {
    int n = cl.read(sdBuf, sizeof(sdBuf));
    if (n > 0) {
      f.write(sdBuf, n);
      got += n;
      stall = 0;
    } else {
      if (!cl.connected() || ++stall > 60) break;
      delay(20);
      continue;
    }
    if (millis() - mark > 3000) {
      mark = millis();
      Serial.printf("sd: %lu KB %lu KB/s\n", (unsigned long)(got / 1024),
                    (unsigned long)((got / 1024) * 1000 / max(1UL, millis() - t0)));
    }
    if (millis() - t0 > 240000) { Serial.println("sd: fetch timeout"); break; }
  }
  f.close();
  cl.stop();
  Serial.printf("sd: wrote %lu KB in %lu ms\n", (unsigned long)(got / 1024),
                (unsigned long)(millis() - t0));
  File chk = SD.open(SD_FONT_TMP, FILE_READ);
  uint32_t gotSize = chk ? chk.size() : 0;
  if (chk) chk.close();
  bool ok = gotSize >= 1024 && got == gotSize;
  if (ok) {
    if (SD.exists(SD_FONT)) SD.remove(SD_FONT);
    SD.rename(SD_FONT_TMP, SD_FONT);
  }
  Serial.printf("sd: commit %s (%lu KB)\n", ok ? "ok" : "FAIL", (unsigned long)(gotSize / 1024));
  fontFile = SD.open(SD_FONT, FILE_READ);      // take effect without a reboot
  Serial.printf("sd: font handle %s\n", fontFile ? "open" : "NULL");
}

// Written after clockSync() so the line carries a real date.
void sdBootLog()
{
  if (!sdOk) return;
  char line[128];
  time_t tt = time(nullptr);
  struct tm now;
  localtime_r(&tt, &now);
  if (now.tm_year > 100)
    snprintf(line, sizeof(line), "%04d-%02d-%02d %02d:%02d boot reset=%s app=%u\n",
             now.tm_year + 1900, now.tm_mon + 1, now.tm_mday, now.tm_hour, now.tm_min,
             sdResetName(), (unsigned)ESP.getSketchSize());
  else
    snprintf(line, sizeof(line), "%lus uptime boot reset=%s app=%u\n",
             (unsigned long)(millis() / 1000), sdResetName(), (unsigned)ESP.getSketchSize());
  Serial.printf("sd: log %s\n", sdWriteLine(SD_LOG, line) ? "ok" : "FAIL");
}

// 1 MB write, then 1 MB read in 4 KB and 32 KB blocks; reports KB/s.
void sdBench()
{
  if (!sdOk) { Serial.println("sd: not mounted"); return; }

  const int total = 1024 * 1024;
  File f = SD.open("/bench.bin", FILE_WRITE);
  if (!f) { Serial.println("sd: bench open FAIL"); return; }
  for (size_t i = 0; i < sizeof(sdBuf); i++) sdBuf[i] = (uint8_t)(i * 7);
  uint32_t t0 = millis();
  for (int off = 0; off < total; off += sizeof(sdBuf)) f.write(sdBuf, sizeof(sdBuf));
  f.close();
  uint32_t ms = millis() - t0;
  Serial.printf("sd: write %d KB in %lu ms = %lu KB/s\n", total / 1024, (unsigned long)ms,
                (unsigned long)(ms ? (uint64_t)(total / 1024) * 1000 / ms : 0));

  for (int chunk = 4096; chunk <= 32768; chunk *= 2) {
    f = SD.open("/bench.bin", FILE_READ);
    if (!f) { Serial.println("sd: bench read FAIL"); return; }
    uint32_t good = 0;
    t0 = millis();
    while (true) {
      size_t n = f.read(sdBuf, chunk <= (int)sizeof(sdBuf) ? chunk : sizeof(sdBuf));
      if (!n) break;
      good += n;
    }
    f.close();
    uint32_t ms2 = millis() - t0;
    Serial.printf("sd: read %lu KB chunk=%d in %lu ms = %lu KB/s\n",
                  (unsigned long)(good / 1024), chunk, (unsigned long)ms2,
                  (unsigned long)(ms2 ? (uint64_t)(good / 1024) * 1000 / ms2 : 0));
  }
}

void sdLogPage(const char* name, uint32_t pushMs, uint32_t ink)
{
  char line[96];
  snprintf(line, sizeof(line), "%lus page %s push=%lums ink=%lu\n",
           (unsigned long)(millis() / 1000), name, (unsigned long)pushMs, (unsigned long)ink);
  sdWriteLine(SD_LOG, line);
}

void sdDumpLog()
{
  if (!sdOk) { Serial.println("sd: not mounted"); return; }
  for (int g = 0; g < 2; g++) {
    const char* p = g == 0 ? SD_LOG1 : SD_LOG;
    File f = SD.open(p, FILE_READ);
    if (!f) { Serial.printf("sd: %s missing\n", p); continue; }
    Serial.printf("--- %s (%lu KB) ---\n", p, (unsigned long)(f.size() / 1024));
    while (f.available()) Serial.write(f.read());
    f.close();
  }
  Serial.println("--- end ---");
}

// 'K': push the log past the rotation point, then report both generations.
void sdFillLog()
{
  if (!sdOk) { Serial.println("sd: not mounted"); return; }
  uint32_t t0 = millis();
  for (int i = 0; i < 4200; i++) {
    char line[80];
    snprintf(line, sizeof(line), "filler %05d %lus aaaaaaaaaaaaaaaaaaaaaaaaaaaaaa\n", i,
             (unsigned long)(millis() / 1000));
    sdWriteLine(SD_LOG, line);
  }
  Serial.printf("sd: filler done in %lu ms\n", (unsigned long)(millis() - t0));
  for (int g = 0; g < 2; g++) {
    const char* p = g == 0 ? SD_LOG1 : SD_LOG;
    File f = SD.open(p, FILE_READ);
    if (!f) { Serial.printf("sd: %s missing\n", p); continue; }
    Serial.printf("sd: %s = %lu KB\n", p, (unsigned long)(f.size() / 1024));
    f.close();
  }
}


