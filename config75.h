// Runtime settings are read only from /config.json on the SD card.
#pragma once
#include <SD.h>
#include <ArduinoJson.h>

#if __has_include("secret75.h")
#include "secret75.h"      // 本机私钥，不进仓库；没有就当没配
#endif
#include "config_json75.h"
#include "sdguard75.h"
#include "replace75.h"

Cfg cfg;

static inline bool modeFrame() { return cfg.mode == MODE_FRAME; }
static inline bool modeInfo()  { return cfg.mode != MODE_FRAME; }

// /config.json 是唯一来源：PC 上直接改，不用重新编译
static void cfgLoad()
{
  SdGuard guard;
  if (!guard.held) return;
  restoreBackup(SD, "/config.json", "/config.bak");
  JsonDocument doc;
  bool loaded = false;
  for (const char* path : {"/config.json", "/config.bak"}) {
    // 卡忙时别因为一次空读而放弃已保存的网络配置。
    for (int attempt = 0; attempt < 3; ++attempt) {
      if (attempt) delay(80);
      File f = SD.open(path, FILE_READ);
      if (!f) continue;
      size_t size = f.size();
      // 手工编辑的文件可能有缩进，正常配置不到 1 KB。限定读取量，避免意外耗尽堆。
      if (size && size <= 8192 && !deserializeJson(doc, f) && doc.is<JsonObject>()) {
        loaded = true;
        break;
      }
      if (attempt == 2) Serial.printf("cfg: cannot parse %s\n", path);
    }
    if (loaded) break;
  }
  if (!loaded) { cfgSanitize(cfg); return; }
  configDecode(doc, cfg);
  Serial.printf("cfg: /config.json applied ssid=%s city=%s turn=%u mode=%u fix=%s\n",
                cfg.ssid, cfg.city, (unsigned)cfg.turn, (unsigned)cfg.mode,
                cfg.imgFix[0] ? cfg.imgFix : "-");
}

// 回写 /config.json（只在 appTask 里调用，别在 Web 线程动 SD）
// 先写 /config.tmp 再改名，写到一半掉电也不会把原配置弄丢
static bool cfgSaveSd()
{
  SdGuard guard;
  if (!guard.held) return false;
  JsonDocument doc;
  configEncode(cfg, doc);
  if (doc.overflowed()) return false;
  String s;
  size_t n = measureJson(doc);
  if (!s.reserve(n) || serializeJson(doc, s) != n || s.length() != n) return false;
  return replaceFile(SD, "/config.json", "/config.tmp", "/config.bak",
                     (const uint8_t*)s.c_str(), n);
}

// Called only after explicit serial confirmation.
static bool cfgFactoryReset()
{
  SdGuard guard;
  if (!guard.held) return false;
  for (const char* path : {"/config.tmp", "/config.bak", "/config.json"})
    if (SD.exists(path) && !SD.remove(path)) return false;
  return true;
}
