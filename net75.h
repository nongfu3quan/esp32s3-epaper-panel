// Network + data layer: WiFi join, NTP, and the same free endpoints the PC
// carousel used (open-meteo, Tencent quotes, Binance, Sina metals, chinanews
// RSS, aa1 time-tx).  No API keys anywhere.
#pragma once
#include <WiFi.h>
#include <HTTPClient.h>
#include <WiFiClientSecure.h>
#include <ArduinoJson.h>
#include <time.h>
#include "config75.h"

struct WxDay { int code; float hi, lo; int pp; };

struct WxData {
  bool ok = false;
  float temp, feels, rain;
  int hum, wind, pres, code, isDay, aqi;
  char sunrise[6] = "--:--", sunset[6] = "--:--";
  float uv;
  int pp0;
  WxDay day[7];
};

struct MktRow { char name[24]; char tag[10]; float price, chg, pct; int shown; };

// ---------------------------------------------------------------- liveness
// Every loop / network step bumps this; the watchdog task in the .ino reboots
// the board when it stops moving (blocked socket, stuck BUSY, dead task).
volatile uint32_t gBeat = 0;
static inline void beat() { gBeat++; }

// One total time budget per page: no matter how many endpoints a page calls,
// the whole round can never block longer than this.
static uint32_t gNetDeadline = 0;
static inline void netBudget(uint32_t ms) { gNetDeadline = millis() + ms; }
static inline int32_t netLeft()
{
  if (gNetDeadline == 0) return 0x7fffffff;
  return (int32_t)(gNetDeadline - millis());
}
static inline void netBudgetClear() { gNetDeadline = 0; }

// ---------------------------------------------------------------- http
static bool httpGet(const char* url, String& body, const char* referer = nullptr,
                    int timeout = 15000)
{
  int32_t left = netLeft();
  if (left < 1500) {                       // no budget left: give up instead of stalling
    Serial.println("net budget exhausted");
    return false;
  }
  if (left < timeout) timeout = (int)left;
  beat();

  WiFiClientSecure cli;
  cli.setInsecure();
  cli.setTimeout(timeout / 1000 > 0 ? timeout / 1000 : 1);
  HTTPClient http;
  http.setTimeout(timeout);
  http.setConnectTimeout(timeout);
  if (!http.begin(cli, url)) return false;
  http.addHeader("User-Agent", "Mozilla/5.0 (ESP32 ePaper)");
  if (referer) http.addHeader("Referer", referer);
  int code = http.GET();
  bool ok = (code == 200);
  if (ok) body = http.getString();
  http.end();
  beat();
  return ok;
}

// ---------------------------------------------------------------- wifi
bool wifiJoin(int secs)
{
  WiFi.mode(WIFI_STA);
  WiFi.setSleep(false);
  if (WiFi.status() == WL_CONNECTED) return true;
  WiFi.begin(cfg.ssid, cfg.pass);
  uint32_t t0 = millis();
  while (millis() - t0 < (uint32_t)secs * 1000) {
    if (WiFi.status() == WL_CONNECTED) {
      Serial.printf("WiFi ok %s\n", WiFi.localIP().toString().c_str());
      beat();
      return true;
    }
    beat();
    vTaskDelay(pdMS_TO_TICKS(250));
  }
  Serial.println("WiFi failed");
  return false;
}

bool clockSync()
{
  configTzTime("CST-8", "ntp.aliyun.com", "cn.pool.ntp.org");
  uint32_t t0 = millis();
  while (millis() - t0 < 20000) {
    time_t now = time(nullptr);
    if (now >= 1700000000) return true;
    beat();
    vTaskDelay(pdMS_TO_TICKS(500));
  }
  return false;
}

// ---------------------------------------------------------------- weather
bool fetchWeather(WxData& w)
{
  char url[560];
  snprintf(url, sizeof(url),
           "https://api.open-meteo.com/v1/forecast?latitude=%.2f&longitude=%.2f"
           "&current=temperature_2m,apparent_temperature,relative_humidity_2m,precipitation,"
           "weather_code,surface_pressure,wind_speed_10m,is_day"
           "&daily=weather_code,temperature_2m_max,temperature_2m_min,"
           "precipitation_probability_max,sunrise,sunset,uv_index_max"
           "&timezone=auto&forecast_days=7", cfg.lat, cfg.lon);
  String body;
  if (!httpGet(url, body, nullptr, 20000)) { Serial.println("wx http fail"); return false; }

  JsonDocument doc;
  if (deserializeJson(doc, body) != DeserializationError::Ok) {
    Serial.println("wx json fail");
    return false;
  }
  if (doc["current"].isNull()) { Serial.println("wx current missing"); return false; }

  JsonObject c = doc["current"];
  w.temp  = c["temperature_2m"].as<float>();
  w.feels = c["apparent_temperature"].as<float>();
  w.hum   = c["relative_humidity_2m"].as<int>();
  w.wind  = (int)lroundf(c["wind_speed_10m"].as<float>());
  w.pres  = (int)lroundf(c["surface_pressure"].as<float>());
  w.code  = c["weather_code"].as<int>();
  w.isDay = c["is_day"].as<int>();
  w.rain  = c["precipitation"].as<float>();

  JsonObject d = doc["daily"];
  for (int i = 0; i < 7; i++) {
    w.day[i].code = d["weather_code"][i].as<int>();
    w.day[i].hi = d["temperature_2m_max"][i].as<float>();
    w.day[i].lo = d["temperature_2m_min"][i].as<float>();
    w.day[i].pp = d["precipitation_probability_max"][i].as<int>();
  }
  const char* sr = d["sunrise"][0].as<const char*>();
  const char* ss = d["sunset"][0].as<const char*>();
  if (strlen(sr) >= 16) snprintf(w.sunrise, sizeof(w.sunrise), "%s", sr + 11);
  if (strlen(ss) >= 16) snprintf(w.sunset, sizeof(w.sunset), "%s", ss + 11);
  w.uv = d["uv_index_max"][0].as<float>();
  w.pp0 = w.day[0].pp;

  // air quality (optional, never fatal)
  snprintf(url, sizeof(url),
           "https://air-quality-api.open-meteo.com/v1/air-quality?latitude=%.2f&longitude=%.2f"
           "&current=european_aqi&timezone=auto", cfg.lat, cfg.lon);
  w.aqi = -1;
  String ab;
  if (httpGet(url, ab, nullptr, 12000)) {
    JsonDocument a;
    if (!deserializeJson(a, ab)) w.aqi = a["current"]["european_aqi"].as<int>();
  }
  w.ok = true;
  return true;
}

// ---------------------------------------------------------------- market
static void tencentRows(const char* codes, MktRow* rows, int& n, const char* const* names)
{
  String body;
  if (!httpGet((String("https://qt.gtimg.cn/q=") + codes).c_str(), body, nullptr, 12000)) return;
  int from = 0;
  while (from < (int)body.length() && n < 8) {
    int eq = body.indexOf('=', from);
    if (eq < 0) break;
    int sc = body.indexOf(';', eq);
    if (sc < 0) sc = body.length();
    String val = body.substring(eq + 1, sc);
    val.replace("\"", "");
    // v_s_sh000001="1~上证指数~000001~3482.38~5.50~0.16~..."
    String tok[8];
    int idx = 0, pos = 0;
    while (idx < 8) {
      int sep = val.indexOf('~', pos);
      if (sep < 0) { tok[idx++] = val.substring(pos); break; }
      tok[idx++] = val.substring(pos, sep);
      pos = sep + 1;
    }
    if (idx >= 6 && tok[3].length()) {
      // tencent serves GBK names; use the fixed labels the PC page prints
      snprintf(rows[n].name, sizeof(rows[n].name), "%s",
               (names && names[n]) ? names[n] : tok[1].c_str());
      rows[n].price = tok[3].toFloat();
      rows[n].chg = tok[4].toFloat();
      rows[n].pct = tok[5].toFloat();
      rows[n].shown = 1;
      snprintf(rows[n].tag, sizeof(rows[n].tag), "指数");
      n++;
    }
    from = sc + 1;
  }
}

bool fetchMarket(MktRow* rows, int& n)
{
  n = 0;
  static const char* const idxNames[3] = {"上证指数", "深证成指", "沪深300"};
  tencentRows("s_sh000001,s_sz399001,s_sh000300", rows, n, idxNames);

  // crypto: Binance, OKX as fallback
  const char* syms[2] = {"BTCUSDT", "ETHUSDT"};
  const char* cn[2] = {"比特币", "以太坊"};
  for (int i = 0; i < 2; i++) {
    String body;
    bool got = httpGet((String("https://api.binance.com/api/v3/ticker/24hr?symbol=") + syms[i]).c_str(),
                       body, nullptr, 12000);
    float last = 0, chg = 0, pct = 0;
    if (got) {
      JsonDocument doc;
      if (!deserializeJson(doc, body)) {
        // Binance sends every value as a quoted string, so parse them explicitly
        last = doc["lastPrice"].as<float>();
        chg = doc["priceChange"].as<float>();
        pct = doc["priceChangePercent"].as<float>();
      }
    }
    if (last <= 0) {
      String inst = String(i ? "ETH-USDT" : "BTC-USDT");
      if (httpGet((String("https://www.okx.com/api/v5/market/ticker?instId=") + inst).c_str(), body, nullptr, 12000)) {
        JsonDocument doc;
        if (!deserializeJson(doc, body)) {
          JsonObject t = doc["data"][0];
          last = t["last"].as<float>();
          float op = t["open24h"].as<float>();
          chg = last - op;
          pct = op > 0 ? chg / op * 100.0f : 0;
        }
      }
    }
    if (last > 0 && n < 8) {
      snprintf(rows[n].name, sizeof(rows[n].name), "%s", cn[i]);
      snprintf(rows[n].tag, sizeof(rows[n].tag), "USD");
      rows[n].price = last; rows[n].chg = chg; rows[n].pct = pct; rows[n].shown = 1;
      n++;
    }
  }

  // metals: Sina external futures, needs the finance referer
  String body;
  if (httpGet("https://hq.sinajs.cn/list=hf_XAU,hf_XAG", body, "https://finance.sina.com.cn/", 12000)) {
    const char* keys[2] = {"hf_XAU", "hf_XAG"};
    const char* nm[2] = {"黄金", "白银"};
    for (int i = 0; i < 2; i++) {
      int p = body.indexOf(keys[i]);
      if (p < 0 || n >= 8) continue;
      int eq = body.indexOf('=', p);
      int sc = body.indexOf(';', eq);
      String val = body.substring(eq + 1, sc < 0 ? body.length() : sc);
      val.replace("\"", "");
      float f0 = 0, f7 = 0;
      int idx = 0, pos = 0;
      while (idx <= 7) {
        int sep = val.indexOf(',', pos);
        if (sep < 0) break;
        String tok = val.substring(pos, sep);
        if (idx == 0) f0 = tok.toFloat();
        if (idx == 7) f7 = tok.toFloat();
        pos = sep + 1;
        idx++;
      }
      if (f0 > 0 && f7 > 0 && n < 8) {
        snprintf(rows[n].name, sizeof(rows[n].name), "%s", nm[i]);
        snprintf(rows[n].tag, sizeof(rows[n].tag), "USD/oz");
        rows[n].price = f0;
        rows[n].chg = f0 - f7;
        rows[n].pct = (f0 - f7) / f7 * 100.0f;
        rows[n].shown = 1;
        n++;
      }
    }
  }
  return n > 0;
}

// ---------------------------------------------------------------- news
struct NewsRow { char title[96]; char hm[6]; };

static int parseRss(const String& xml, NewsRow* out, int maxN, bool dropChannel)
{
  int n = 0, from = 0;
  bool first = true;
  while (n < maxN) {
    int a = xml.indexOf("<item>", from);
    if (a < 0) break;
    int b = xml.indexOf("</item>", a);
    if (b < 0) break;
    String it = xml.substring(a, b);
    int t0 = it.indexOf("<title>");
    int t1 = it.indexOf("</title>", t0);
    String title = (t0 >= 0 && t1 > t0) ? it.substring(t0 + 7, t1) : "";
    title.replace("<![CDATA[", "");
    title.replace("]]>", "");
    title.trim();
    int p0 = it.indexOf("<pubDate>");
    int p1 = it.indexOf("</pubDate>", p0);
    String pd = (p0 >= 0 && p1 > p0) ? it.substring(p0 + 9, p1) : "";
    if (title.length()) {
      int hh = pd.indexOf(':');
      if (hh > 0 && pd.length() > hh + 6 && dropChannel) {
        // "Wed, 26 Nov 2026 17:42:00 +0800" -> 17:42
        snprintf(out[n].hm, sizeof(out[n].hm), "%s", pd.substring(hh - 2, hh + 3).c_str());
      } else out[n].hm[0] = 0;
      snprintf(out[n].title, sizeof(out[n].title), "%s", title.c_str());
      n++;
    }
    (void)first;
    from = b + 7;
  }
  return n;
}

bool fetchNews(NewsRow* rows, int& n, const char*& src)
{
  String body;
  if (httpGet("https://www.chinanews.com.cn/rss/world.xml", body, nullptr, 15000)) {
    n = parseRss(body, rows, 9, true);
    src = "中新网国际";
    if (n > 0) return true;
  }
  if (httpGet("https://feeds.bbci.co.uk/zhongwen/simp/rss.xml", body, nullptr, 15000)) {
    n = parseRss(body, rows, 9, true);
    src = "BBC 中文";
    return n > 0;
  }
  n = 0;
  src = "暂无来源";
  return false;
}

// ---------------------------------------------------------------- daily quote
// Primary source is 今日诗词 (a random couplet, changes every request); the old
// aa1 time-slot line and a tiny local set stay as fallbacks so the page never
// comes up empty.  One poem is kept per wall-clock hour: the page is redrawn on
// every carousel lap, and swapping the verse each lap looked like flicker.
static const char* LOCAL_QUOTES[] = {
  "慢慢来，比较快。",
  "把每一天过成自己想要的样子。",
  "不慌不忙，是成年人最好的状态。",
  "与其抱怨，不如把手里的活干好。",
  "心静了，路就宽了。",
};

// Set by the .ino to quoteDrawable(): fetched verse is only accepted when the
// baked fonts can draw every one of its characters.
bool (*gQuoteOk)(const char*) = nullptr;

// Defined in sd75.h: /sd/quotes/<slot>.txt picks a sentence by time of day.
int quoteSlot(int hour);
bool sdQuote(int slot, String& out);

bool fetchQuote(String& out)
{
  String body;
  struct tm tmv;
  time_t nowSec = time(nullptr);
  localtime_r(&nowSec, &tmv);
  int slot = quoteSlot(tmv.tm_hour);
  static int qSlot = -1;
  if (qSlot == slot && out.length()) return true;

  if (sdQuote(slot, out)) {
    qSlot = slot;
    Serial.printf("quote[sd] %s\n", out.c_str());
    return true;
  }

  bool got = false;
  for (int attempt = 0; attempt < 3 && !got; attempt++) {
    if (!httpGet("https://v2.jinrishici.com/one.json", body, nullptr, 9000)) break;
    JsonDocument doc;
    if (deserializeJson(doc, body)) continue;
    const char* c = doc["data"]["content"] | (const char*)"";
    if (!c || !*c || strlen(c) >= 160) continue;
    if (gQuoteOk && !gQuoteOk(c)) {
      Serial.printf("quote: reject (missing glyph) %s\n", c);
      continue;
    }
    out = c;
    got = true;
  }
  if (!got && httpGet("https://v.api.aa1.cn/api/time-tx/index.php", body, nullptr, 8000)) {
    JsonDocument doc;
    if (!deserializeJson(doc, body)) {
      const char* q = doc["nxyj"] | (const char*)"";
      if (q && *q && strlen(q) < 200) { out = q; got = true; }
    }
  }
  if (!got) out = LOCAL_QUOTES[random(0, 5)];
  qSlot = slot;
  Serial.printf("quote[%s] %s\n", got ? "net" : "local", out.c_str());
  return got;
}






// ---------------------------------------------------------------- market tiles
// Six-cell market board: 上证 / 深证 / 沪深300 / 黄金(COMEX) / 白银(COMEX) / 比特币(OKX).
// A-share indexes are live only inside the two sessions; COMEX works on weekdays;
// BTC never closes.  When an instrument is closed the cell shows its 30-day K
// instead of the intraday line.
enum { TS_IDX = 0, TS_OKX = 1, TS_YF = 2 };
enum { TF_ASHARE = 0, TF_FUT = 1, TF_24X7 = 2 };

struct MktTile {
  char name[20];                        // 4 个汉字 = 12 B，留足余量
  float prev, price, hi, lo, pct;
  float pts[288];                       // 分时
  float ko[30], kh[30], kl[30], kc[30]; // 30 日 K
  int n, kn;
  uint8_t dec, family;
  bool isK;
  uint32_t gotMs;
};

struct TileSpec { uint8_t src, family, dec; const char* code; };

// Yahoo 的 GC=F / SI=F 是 COMEX 主力连续；URL 里 = 必须转义
static const TileSpec TILE_SPEC[6] = {
  {TS_IDX, TF_ASHARE, 2, "sh000001"},
  {TS_IDX, TF_ASHARE, 2, "sz399001"},
  {TS_IDX, TF_ASHARE, 2, "sh000300"},
  {TS_YF,  TF_FUT,    2, "GC%3DF"},
  {TS_YF,  TF_FUT,    2, "SI%3DF"},
  {TS_OKX, TF_24X7,   0, "BTC-USDT"},
};
static const char* TILE_NAMES[6] = {"上证指数", "深证成指", "沪深300", "黄金", "白银", "比特币"};

static bool gForceLive = false;      // 串口 'm' 打开：忽略交易时段，全部走实时数据（自测用）

static bool tileOpen(uint8_t family, const struct tm& now)
{
  if (gForceLive) return true;
  if (family == TF_24X7) return true;
  if (now.tm_wday == 0 || now.tm_wday == 6) return false;
  if (family == TF_FUT) return true;                 // COMEX 工作日近似全天
  int hm = now.tm_hour * 60 + now.tm_min;
  return (hm >= 570 && hm <= 690) || (hm >= 780 && hm <= 900);   // 9:30-11:30 / 13:00-15:00
}

static void tileFinishK(MktTile& t)
{
  t.isK = true;
  t.n = 0;
  t.prev = t.kc[t.kn - 2];
  t.price = t.kc[t.kn - 1];
  t.hi = t.kh[t.kn - 1];
  t.lo = t.kl[t.kn - 1];
  t.pct = t.prev > 0 ? (t.price - t.prev) / t.prev * 100.0f : 0;
}

// ---------------------------------------------------------------- tencent index
static bool tileIdxMinute(MktTile& t, const char* code)
{
  String body;
  if (!httpGet((String("https://web.ifzq.gtimg.cn/appstock/app/minute/query?code=") + code).c_str(),
               body, nullptr, 12000)) return false;
  JsonDocument doc;
  if (deserializeJson(doc, body)) return false;
  JsonVariant d = doc["data"][code];
  if (d.isNull()) return false;

  t.n = 0;
  for (JsonVariant v : d["data"]["data"].as<JsonArray>()) {
    const char* s = v.as<const char*>();
    if (!s) continue;
    const char* sp = strchr(s, ' ');
    if (!sp) continue;
    if (t.n < 288) t.pts[t.n++] = atof(sp + 1);
  }
  JsonArray q = d["qt"][code].as<JsonArray>();
  if (t.n < 2 || q.size() < 35) return false;
  t.prev = q[4].as<float>();
  t.price = q[3].as<float>();
  t.hi = q[33].as<float>();
  t.lo = q[34].as<float>();
  t.pct = q[32].as<float>();
  t.isK = false; t.kn = 0;
  return t.prev > 0;
}

static bool tileIdxDaily(MktTile& t, const char* code)
{
  String body;
  if (!httpGet((String("https://web.ifzq.gtimg.cn/appstock/app/fqkline/get?param=") + code +
                ",day,,,30,qfq").c_str(), body, nullptr, 12000)) return false;
  JsonDocument doc;
  if (deserializeJson(doc, body)) return false;
  JsonArray arr = doc["data"][code]["day"].as<JsonArray>();
  if (arr.isNull()) arr = doc["data"][code]["qfqday"].as<JsonArray>();
  if (arr.isNull()) return false;

  t.kn = 0;
  for (JsonVariant v : arr) {
    JsonArray r = v.as<JsonArray>();
    if (r.size() < 5 || t.kn >= 30) continue;
    t.ko[t.kn] = r[1].as<float>();
    t.kc[t.kn] = r[2].as<float>();
    t.kh[t.kn] = r[3].as<float>();
    t.kl[t.kn] = r[4].as<float>();
    t.kn++;
  }
  if (t.kn < 3) return false;
  tileFinishK(t);
  return true;
}

// ---------------------------------------------------------------- okx
// 手工扫描 [[...],[...]]：OKX 一次给 240 根 5m 线约 34 KB，建 JSON 树太占内存
static bool tileOkx(MktTile& t, const char* inst, bool daily)
{
  String url = String("https://www.okx.com/api/v5/market/candles?instId=") + inst +
               (daily ? "&bar=1D&limit=30" : "&bar=5m&limit=240");
  String body;
  if (!httpGet(url.c_str(), body, nullptr, 15000)) return false;

  int p = body.indexOf("\"data\":[");
  if (p < 0) return false;
  p += 8;
  int cnt = 0, lim = daily ? 30 : 240;
  static float co[288], ch[288], cl[288], cc[288];      // 静态，避免 1.6 KB 栈数组
  while (cnt < lim) {
    int a = body.indexOf('[', (cnt == 0) ? p + 1 : p);
    if (a < 0) break;
    int b = body.indexOf(']', a);
    if (b < 0) break;
    String seg = body.substring(a + 1, b);
    float v[5];
    int k = 0, from = 0;
    while (k < 5) {
      int q1 = seg.indexOf('"', from);
      if (q1 < 0) break;
      int q2 = seg.indexOf('"', q1 + 1);
      if (q2 < 0) break;
      if (k >= 1) v[k] = seg.substring(q1 + 1, q2).toFloat();
      k++; from = q2 + 1;
    }
    if (k >= 5) { co[cnt] = v[1]; ch[cnt] = v[2]; cl[cnt] = v[3]; cc[cnt] = v[4]; cnt++; }
    p = b + 1;
  }
  if (cnt < 3) return false;

  t.n = 0; t.kn = 0;
  if (daily) {
    for (int i = cnt - 1; i >= 0 && t.kn < 30; i--) {
      t.ko[t.kn] = co[i]; t.kh[t.kn] = ch[i]; t.kl[t.kn] = cl[i]; t.kc[t.kn] = cc[i];
      t.kn++;
    }
    tileFinishK(t);
  } else {
    for (int i = cnt - 1; i >= 0; i--) t.pts[t.n++] = cc[i];   // 最新在前 -> 正序
    t.prev = co[cnt - 1];                                      // 24 小时前那根开盘
    t.price = cc[0];
    t.hi = ch[0]; t.lo = cl[0];
    for (int i = 0; i < cnt; i++) {
      if (ch[i] > t.hi) t.hi = ch[i];
      if (cl[i] < t.lo) t.lo = cl[i];
    }
    t.pct = t.prev > 0 ? (t.price - t.prev) / t.prev * 100.0f : 0;
    t.isK = false;
  }
  return true;
}

// ---------------------------------------------------------------- yahoo (COMEX)
static bool tileYfMinute(MktTile& t, const char* sym)
{
  String url = String("https://query1.finance.yahoo.com/v8/finance/chart/") + sym + "?range=1d&interval=5m";
  String body;
  if (!httpGet(url.c_str(), body, nullptr, 15000)) return false;

  JsonDocument doc, f;
  JsonObject fr = f.to<JsonObject>();
  fr["chart"]["result"][0]["meta"]["regularMarketPrice"] = true;
  fr["chart"]["result"][0]["meta"]["chartPreviousClose"] = true;
  fr["chart"]["result"][0]["indicators"]["quote"][0]["close"] = true;
  fr["chart"]["result"][0]["indicators"]["quote"][0]["high"] = true;
  fr["chart"]["result"][0]["indicators"]["quote"][0]["low"] = true;
  if (deserializeJson(doc, body, DeserializationOption::Filter(f))) return false;

  JsonObject r = doc["chart"]["result"][0];
  JsonObject q = r["indicators"]["quote"][0];
  if (q.isNull()) return false;

  t.n = 0;
  for (JsonVariant v : q["close"].as<JsonArray>())
    if (!v.isNull() && t.n < 288) t.pts[t.n++] = v.as<float>();
  if (t.n < 2) return false;

  t.prev = r["meta"]["chartPreviousClose"].as<float>();
  t.price = r["meta"]["regularMarketPrice"].as<float>();
  if (t.price <= 0) t.price = t.pts[t.n - 1];
  t.hi = t.pts[0]; t.lo = t.pts[0];
  for (JsonVariant v : q["high"].as<JsonArray>()) {
    if (v.isNull()) continue;
    float x = v.as<float>();
    if (x > t.hi) t.hi = x;
  }
  for (JsonVariant v : q["low"].as<JsonArray>()) {
    if (v.isNull()) continue;
    float x = v.as<float>();
    if (x < t.lo) t.lo = x;
  }
  if (t.prev <= 0) t.prev = t.pts[0];
  t.pct = (t.price - t.prev) / t.prev * 100.0f;
  t.isK = false; t.kn = 0;
  return true;
}

static bool tileYfDaily(MktTile& t, const char* sym)
{
  String url = String("https://query1.finance.yahoo.com/v8/finance/chart/") + sym + "?range=3mo&interval=1d";
  String body;
  if (!httpGet(url.c_str(), body, nullptr, 15000)) return false;

  JsonDocument doc, f;
  JsonObject fr = f.to<JsonObject>();
  fr["chart"]["result"][0]["indicators"]["quote"][0]["open"] = true;
  fr["chart"]["result"][0]["indicators"]["quote"][0]["high"] = true;
  fr["chart"]["result"][0]["indicators"]["quote"][0]["low"] = true;
  fr["chart"]["result"][0]["indicators"]["quote"][0]["close"] = true;
  if (deserializeJson(doc, body, DeserializationOption::Filter(f))) return false;

  JsonObject q = doc["chart"]["result"][0]["indicators"]["quote"][0];
  if (q.isNull()) return false;
  JsonArray ao = q["open"].as<JsonArray>(), ah = q["high"].as<JsonArray>();
  JsonArray al = q["low"].as<JsonArray>(),  ac = q["close"].as<JsonArray>();

  int total = min(min(ao.size(), ah.size()), min(al.size(), ac.size()));
  float o[70], h[70], l[70], c[70];
  int got = 0;
  for (int i = 0; i < total && got < 70; i++) {
    if (ao[i].isNull() || ah[i].isNull() || al[i].isNull() || ac[i].isNull()) continue;
    o[got] = ao[i].as<float>(); h[got] = ah[i].as<float>();
    l[got] = al[i].as<float>(); c[got] = ac[i].as<float>();
    got++;
  }
  if (got < 3) return false;

  int from = got > 30 ? got - 30 : 0;
  t.kn = 0;
  for (int i = from; i < got; i++) {
    t.ko[t.kn] = o[i]; t.kh[t.kn] = h[i]; t.kl[t.kn] = l[i]; t.kc[t.kn] = c[i];
    t.kn++;
  }
  if (t.kn < 3) return false;
  tileFinishK(t);
  return true;
}

// ---------------------------------------------------------------- refresh
static int marketTilesRefresh(MktTile* tiles, int n, const struct tm& now)
{
  int done = 0;
  for (int i = 0; i < n; i++) {
    const TileSpec& sp = TILE_SPEC[i];
    MktTile& t = tiles[i];
    snprintf(t.name, sizeof(t.name), "%s", TILE_NAMES[i]);
    t.dec = sp.dec;
    t.family = sp.family;

    bool live = tileOpen(sp.family, now);
    if (!live && t.isK && t.kn > 2 && millis() - t.gotMs < 1800000UL) { done++; continue; }

    bool got = false;
    if (sp.src == TS_IDX) got = live ? tileIdxMinute(t, sp.code) : tileIdxDaily(t, sp.code);
    else if (sp.src == TS_OKX) got = tileOkx(t, sp.code, !live);
    else got = live ? tileYfMinute(t, sp.code) : tileYfDaily(t, sp.code);

    Serial.printf("tile %s %s %s n=%d\n", t.name, live ? "line" : "K",
                  got ? "ok" : "fail", live ? t.n : t.kn);
    if (got) { t.gotMs = millis(); done++; }
    beat();
  }
  return done;
}

// ---------------------------------------------------------------- 黄历 (almanac)
// cn.apihz.cn 的当日黄历，一天拉一次：干支日、建除、值神、星宿、冲煞、宜、忌。
struct Almanac {
  bool ok = false;
  int32_t stamp = 0;            // 日期戳 yyyymmdd
  char gz[10];                  // 己酉
  char zhi[8];                  // 开
  char shen[10];                // 白虎
  char xiu[6];                  // 觜
  char luck[6];                 // 凶
  char chong[16];               // 冲兔 煞东
  char yi[220];
  char ji[110];
};

// "a|b|c" -> "a b c"
static void almFlat(char* dst, size_t n, const char* src, char sep)
{
  size_t k = 0;
  bool pend = false;
  for (const char* p = src; *p && k + 1 < n; ++p) {
    if (*p == sep) { pend = (k > 0); continue; }
    if (pend) { if (k + 2 <= n) dst[k++] = ' '; pend = false; }
    dst[k++] = *p;
  }
  dst[k] = 0;
}

static bool fetchAlmanac(Almanac& a, int y, int m, int d)
{
  char url[168];
  snprintf(url, sizeof(url),
           "https://cn.apihz.cn/api/time/getday.php?id=88888888&key=88888888&date=%04d-%02d-%02d",
           y, m, d);
  String body;
  if (!httpGet(url, body, nullptr, 12000)) return false;

  JsonDocument doc, f;
  JsonObject fr = f.to<JsonObject>();
  fr["DAYINGANZHIEXACT"] = true;
  fr["ZHIXING"] = true;
  fr["SHOU"] = true;
  fr["XIU"] = true;
  fr["XIULUCK"] = true;
  fr["xiangchong"] = true;
  fr["yi"] = true;
  fr["ji"] = true;
  if (deserializeJson(doc, body, DeserializationOption::Filter(f))) return false;
  if (!doc["code"].isNull() && doc["code"].as<int>() != 200) return false;

  const char* yi = doc["yi"] | "";
  if (!yi[0]) return false;

  snprintf(a.gz, sizeof(a.gz), "%s", (const char*)(doc["DAYINGANZHIEXACT"] | ""));
  snprintf(a.zhi, sizeof(a.zhi), "%s", (const char*)(doc["ZHIXING"] | ""));
  snprintf(a.shen, sizeof(a.shen), "%s", (const char*)(doc["SHOU"] | ""));
  snprintf(a.xiu, sizeof(a.xiu), "%s", (const char*)(doc["XIU"] | ""));
  snprintf(a.luck, sizeof(a.luck), "%s", (const char*)(doc["XIULUCK"] | ""));

  // "冲兔 （癸卯）煞东" -> "冲兔 煞东"
  const char* xc = doc["xiangchong"] | "";
  size_t L = strlen(xc);
  a.chong[0] = 0;
  if (L >= 13) {
    memcpy(a.chong, xc, 6);
    a.chong[6] = ' ';
    memcpy(a.chong + 7, xc + L - 6, 6);
    a.chong[13] = 0;
  }

  almFlat(a.yi, sizeof(a.yi), yi, '|');
  almFlat(a.ji, sizeof(a.ji), (const char*)(doc["ji"] | ""), '|');
  a.stamp = (int32_t)y * 10000 + m * 100 + d;
  a.ok = true;
  Serial.printf("almanac %04d-%02d-%02d %s %s %s yi=%uB\n", y, m, d, a.gz, a.zhi, a.chong,
                (unsigned)strlen(a.yi));
  return true;
}
