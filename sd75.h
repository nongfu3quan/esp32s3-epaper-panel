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
#define SD_LOG   "/boot.log"
#define SD_LOG1  "/boot.log.1"
#define SD_LOG_MAX  (256UL * 1024UL)   // rotate at 256 KB, two generations = 512 KB cap

SPIClass sdSPI(HSPI);
bool sdOk = false;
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

  return true;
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


