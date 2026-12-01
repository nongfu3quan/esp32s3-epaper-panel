// Runtime settings, same shape as the 4.2" build: NVS-backed, seeded with the
// values the board ships with so a reflash keeps working on the same LAN.
#pragma once
#include <Preferences.h>
#include <SD.h>
#include <ArduinoJson.h>

#if __has_include("secret75.h")
#include "secret75.h"      // 本机私钥，不进仓库；没有就当没配
#endif
#ifndef APIHZ_ID
#define APIHZ_ID  ""
#define APIHZ_KEY ""
#endif

struct Cfg {
  char  ssid[33] = "YOUR_SSID";
  char  pass[64] = "YOUR_PASSWORD";
  char  city[40] = "秦皇岛";
  float lat = 39.94f;
  float lon = 119.60f;
  uint16_t turn = 180;              // seconds per page
  char  apihz_id[16]  = APIHZ_ID;   // apihz.cn 用户 ID / KEY，空 = 不联网取句
  char  apihz_key[40] = APIHZ_KEY;
};

Cfg cfg;
Preferences prefs;

static void cfgCopy(char* dst, size_t n, const char* key)
{
  String v = prefs.getString(key, String(dst));
  snprintf(dst, n, "%s", v.c_str());
}

void cfgLoad()
{
  prefs.begin("epdcfg", false);
  cfgCopy(cfg.ssid, sizeof(cfg.ssid), "ssid");
  cfgCopy(cfg.pass, sizeof(cfg.pass), "pass");
  cfgCopy(cfg.city, sizeof(cfg.city), "city");
  cfg.lat  = prefs.getFloat("lat",  cfg.lat);
  cfg.lon  = prefs.getFloat("lon",  cfg.lon);
  cfg.turn = prefs.getUShort("turn", cfg.turn);
  if (cfg.turn < 10) cfg.turn = 10;
}

// /sd/config.json wins over NVS: it can be edited on a PC without a rebuild.
static void cfgFromSd()
{
  if (!SD.exists("/config.json")) return;
  File f = SD.open("/config.json", FILE_READ);
  if (!f) return;
  String txt;
  while (f.available()) txt += (char)f.read();
  f.close();

  JsonDocument doc;
  if (deserializeJson(doc, txt) != DeserializationError::Ok) {
    Serial.println("cfg: /config.json parse FAIL, keeping NVS");
    return;
  }
  if (doc["ssid"].is<const char*>()) snprintf(cfg.ssid, sizeof(cfg.ssid), "%s", doc["ssid"].as<const char*>());
  if (doc["pass"].is<const char*>()) snprintf(cfg.pass, sizeof(cfg.pass), "%s", doc["pass"].as<const char*>());
  if (doc["city"].is<const char*>()) snprintf(cfg.city, sizeof(cfg.city), "%s", doc["city"].as<const char*>());
  if (!doc["lat"].isNull()) cfg.lat = doc["lat"].as<float>();
  if (!doc["lon"].isNull()) cfg.lon = doc["lon"].as<float>();
  if (!doc["turn"].isNull()) cfg.turn = doc["turn"].as<uint16_t>();
  if (doc["apihz_id"].is<const char*>()) snprintf(cfg.apihz_id, sizeof(cfg.apihz_id), "%s", doc["apihz_id"].as<const char*>());
  if (doc["apihz_key"].is<const char*>()) snprintf(cfg.apihz_key, sizeof(cfg.apihz_key), "%s", doc["apihz_key"].as<const char*>());
  if (cfg.turn < 10) cfg.turn = 10;
  Serial.printf("cfg: /config.json applied ssid=%s city=%s turn=%u apihz=%s\n",
                cfg.ssid, cfg.city, (unsigned)cfg.turn, cfg.apihz_id[0] ? "on" : "off");
}

