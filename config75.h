// Runtime settings. /config.json on the card is the only place they live:
// 以前这里还从 NVS 读一份（cfgLoad 里的 8 行 prefs.get*），但全工程除了串口 'R' 的
// prefs.clear() 之外没有任何一处写 NVS——那一份读到的是旧固件残留值，会静默盖掉
// 编译默认值，属于纯死路，已删。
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

// 恢复出厂：删掉卡上的配置，重启后回到编译默认值（原来这条走 prefs.clear()，
// 但 NVS 已经不是配置来源了，清了也不生效）
static bool cfgFactoryReset()
{
  SdGuard guard;
  if (!guard.held) return false;
  for (const char* path : {"/config.tmp", "/config.bak", "/config.json"})
    if (SD.exists(path) && !SD.remove(path)) return false;
  return true;
}
