#pragma once
#include <ArduinoJson.h>
#include "control75.h"
#include "utf8_75.h"

// 纯配置编解码，与 SD 读写分离。
static inline void configDecode(const JsonDocument& doc, Cfg& cfg)
{
  if (doc["ssid"].is<const char*>()) snprintf(cfg.ssid, sizeof(cfg.ssid), "%s", doc["ssid"].as<const char*>());
  if (doc["pass"].is<const char*>()) snprintf(cfg.pass, sizeof(cfg.pass), "%s", doc["pass"].as<const char*>());
  if (doc["city"].is<const char*>()) snprintf(cfg.city, sizeof(cfg.city), "%s", doc["city"].as<const char*>());
  if (doc["lat"].is<float>() && doc["lon"].is<float>()) {
    float lat = doc["lat"].as<float>(), lon = doc["lon"].as<float>();
    if (lat >= -90 && lat <= 90 && lon >= -180 && lon <= 180) { cfg.lat = lat; cfg.lon = lon; }
  }
  if (doc["turn"].is<int>()) {
    int t = doc["turn"].as<int>();
    cfg.turn = t < 10 ? 10 : t > 65535 ? 65535 : t;
  }
  // 新版只写 mode；老文件里的 info_on / img_on 照旧认（img_on=1 即相框）
  if (!doc["mode"].isNull()) cfg.mode = doc["mode"].as<int>() == MODE_FRAME ? MODE_FRAME : MODE_INFO;
  else if (!doc["img_on"].isNull()) cfg.mode = doc["img_on"].as<bool>() ? MODE_FRAME : MODE_INFO;
  else if (!doc["info_on"].isNull()) cfg.mode = doc["info_on"].as<bool>() ? MODE_INFO : MODE_FRAME;
  if (!doc["img_every"].isNull()) cfg.imgEvery = frameInterval(doc["img_every"].as<int64_t>());
  if (!doc["page_mask"].isNull()) {
    int m = (int)doc["page_mask"] & 0x7F;
    // 老配置文件没有第 7 页（黄历）：升级时默认替用户打开，不然页面上看不到它
    if (doc["pmask_v2"].isNull()) m |= 0x40;
    cfg.pageMask = (uint8_t)m;
  }
  if (doc["p_seq"].is<const char*>()) cfgSetSequence(cfg, doc["p_seq"].as<const char*>());
  if (doc["apihz_id"].is<const char*>()) snprintf(cfg.apihz_id, sizeof(cfg.apihz_id), "%s", doc["apihz_id"].as<const char*>());
  if (doc["apihz_key"].is<const char*>()) snprintf(cfg.apihz_key, sizeof(cfg.apihz_key), "%s", doc["apihz_key"].as<const char*>());
  if (!doc["payday"].isNull()) {
    int pay = doc["payday"].as<int>();
    cfg.payday = pay < 1 ? 1 : pay > 28 ? 28 : pay;
  }
  if (doc["cd_name"].is<const char*>()) snprintf(cfg.cdName, sizeof(cfg.cdName), "%s", doc["cd_name"].as<const char*>());
  const char* date = doc["cd_date"] | "";
  if (validCountdown(date)) snprintf(cfg.cdDate, sizeof(cfg.cdDate), "%s", date);
  const char* fix = doc["img_fix"] | "";
  if (validBmpName(fix)) snprintf(cfg.imgFix, sizeof(cfg.imgFix), "%s", fix);
  utf8FixTail(cfg.city);
  utf8FixTail(cfg.cdName);
  cfgSanitize(cfg);
}

static inline void configEncode(const Cfg& cfg, JsonDocument& doc)
{
  doc["ssid"]   = cfg.ssid;
  doc["pass"]   = cfg.pass;
  doc["city"]   = cfg.city;
  doc["lat"]    = cfg.lat;
  doc["lon"]    = cfg.lon;
  doc["turn"]   = cfg.turn;
  doc["mode"]     = cfg.mode;
  doc["info_on"]  = (cfg.mode == MODE_INFO);    // 老固件 / 老脚本仍认这两个
  doc["img_on"]   = (cfg.mode == MODE_FRAME);
  doc["img_every"] = cfg.imgEvery;
  doc["page_mask"] = (uint8_t)(cfg.pageMask & 0x7F);
  doc["pmask_v2"] = 1;
  {
    char sb[24] = ""; int k = 0;
    for (int i = 0; i < cfg.pSeqN && k < (int)sizeof(sb) - 3; i++)
      k += snprintf(sb + k, sizeof(sb) - k, i ? ",%u" : "%u", (unsigned)cfg.pSeq[i]);
    doc["p_seq"] = sb;
    doc["pseq_v1"] = 1;
  }
  doc["payday"] = cfg.payday;
  doc["cd_name"] = cfg.cdName;
  doc["cd_date"] = cfg.cdDate;
  doc["img_fix"] = cfg.imgFix;
  if (cfg.apihz_id[0]) { doc["apihz_id"] = cfg.apihz_id; doc["apihz_key"] = cfg.apihz_key; }
}
