// 黄历页（第 7 页）：接口盒子 cn.apihz.cn/api/time/getday.php 的当日万年历。
// 只取页面要用的字段，落一份按日的文本缓存到 SD（/alm.txt），当天不再联网。
#pragma once
#include <math.h>
#include <string.h>
#include "gfx75.h"
#include "net75.h"

struct AlmData {
  bool ok = false;
  int  y = 0, m = 0, d = 0;
  char nyue[20]    = "";     // 十一月
  char nri[12]     = "";     // 初五
  char gz[72]      = "";     // 丙午年 庚子月 辛酉日
  char jieqi[48]   = "";     // 大雪 第7天 · 距冬至9天
  char zhishen[40] = "";     // 明堂（黄道）
  char jianchu[16] = "";     // 收日
  char chong[40]   = "";     // 冲兔（乙卯）煞东
  char wuxing[20]  = "";     // 石榴木
  char xiu[28]     = "";     // 房宿（吉）
  char shengxiao[40] = "";   // 鸡日 · 射手座
  char pengzu[72]  = "";     // 辛不合酱主人不尝　酉不宴客醉坐颠狂
  char yi[200]     = "";     // 空格分隔的词条
  char ji[200]     = "";
  char jishen[96]  = "";
  char xiongsha[96] = "";
};

#define ALM_DIR    "/alm"
// 缓存放在根目录：早先写 /alm/day.txt 时 SD.mkdir 偶发不生效，整页第二天就得重新联网
#define ALM_CACHE  "/alm.txt"

// 接口里宜/忌是 '|' 分隔，页面按空格排版
static void almJoin(const char* src, char* dst, size_t n)
{
  size_t k = 0;
  for (const char* p = src; *p && k + 1 < n; p++) dst[k++] = (*p == '|') ? ' ' : *p;
  dst[k] = 0;
  utf8FixTail(dst);
}

// 把 “大雪 · 第 7 天 · 距冬至 9 天” 拼出来：jieqimsg 形如
//   大雪 第7天 （距下一个节气“冬至”，还有9天）
static void almJieqi(JsonDocument& doc, AlmData& A)
{
  const char* cn   = doc["jieqi"] | "";
  const char* days = doc["JIEQIDAYS"] | "";
  const char* msg  = doc["jieqimsg"] | "";
  char nb[16] = "", nd[12] = "";
  const char* q1 = strstr(msg, "节气“");
  if (q1) {
    q1 += 9;                                   // "节气“" 是 3+3+3 字节
    const char* q2 = strstr(q1, "”，还有");
    if (q2) {
      size_t len = (size_t)(q2 - q1);
      if (len > sizeof(nb) - 1) len = sizeof(nb) - 1;
      memcpy(nb, q1, len);
      nb[len] = 0;
      snprintf(nd, sizeof(nd), "%d", atoi(q2 + 12));   // "”，还有" = 4 字 × 3 字节
    }
  }
  if (nb[0]) snprintf(A.jieqi, sizeof(A.jieqi), "%s 第%s天 · 距%s%s天", cn, days, nb, nd);
  else       snprintf(A.jieqi, sizeof(A.jieqi), "%s 第%s天", cn, days);
}

static bool almParse(JsonDocument& doc, AlmData& A)
{
  if ((doc["code"] | 0) != 200) return false;
  A.y = atoi(doc["ynian"] | "0");
  A.m = atoi(doc["yyue"]  | "0");
  A.d = atoi(doc["yri"]   | "0");
  copyUtf8(A.nyue, sizeof(A.nyue), doc["nyue"] | "");
  copyUtf8(A.nri,  sizeof(A.nri),  doc["nri"]  | "");
  snprintf(A.gz, sizeof(A.gz), "%s年 %s月 %s日",
           (const char*)(doc["ganzhinian"] | ""), (const char*)(doc["ganzhiyue"] | ""),
           (const char*)(doc["ganzhiri"] | ""));
  snprintf(A.zhishen, sizeof(A.zhishen), "%s（%s）",
           (const char*)(doc["DAYTIANSHEN"] | ""), (const char*)(doc["DAYTIANSHENTYPE"] | ""));
  snprintf(A.jianchu, sizeof(A.jianchu), "%s日", (const char*)(doc["ZHIXING"] | ""));
  copyUtf8(A.chong, sizeof(A.chong), doc["xiangchong"] | "");
  copyUtf8(A.wuxing, sizeof(A.wuxing), doc["riwuxing"] | "");
  snprintf(A.xiu, sizeof(A.xiu), "%s宿（%s）",
           (const char*)(doc["XIU"] | ""), (const char*)(doc["XIULUCK"] | ""));
  snprintf(A.shengxiao, sizeof(A.shengxiao), "%s日 · %s",
           (const char*)(doc["DAYSHENGXIAO"] | ""), (const char*)(doc["xingzuo"] | ""));
  snprintf(A.pengzu, sizeof(A.pengzu), "%s　%s",
           (const char*)(doc["PENGZUGAN"] | ""), (const char*)(doc["PENGZUZHI"] | ""));
  almJoin(doc["yi"] | "", A.yi, sizeof(A.yi));
  almJoin(doc["ji"] | "", A.ji, sizeof(A.ji));
  almJoin(doc["DAYJISHEN"] | "", A.jishen, sizeof(A.jishen));
  almJoin(doc["DAYXIONGSHA"] | "", A.xiongsha, sizeof(A.xiongsha));
  almJieqi(doc, A);
  A.ok = true;
  return true;
}

static bool almFetch(AlmData& A)
{
  if (!cfg.apihz_id[0] || !cfg.apihz_key[0]) return false;
  char url[240];
  snprintf(url, sizeof(url), "https://cn.apihz.cn/api/time/getday.php?id=%s&key=%s",
           cfg.apihz_id, cfg.apihz_key);
  JsonDocument doc;
  if (!httpJson(url, doc, 15000)) { Serial.println("alm: http fail"); return false; }
  if (!almParse(doc, A))          { Serial.println("alm: code!=200"); return false; }
  Serial.printf("alm: %d-%d-%d %s %s yi=%u ji=%u\n", A.y, A.m, A.d, A.nri, A.jieqi,
                (unsigned)strlen(A.yi), (unsigned)strlen(A.ji));
  return true;
}

// ---------------------------------------------------------------- SD 缓存（只在 appTask 里调）
static bool almSave(const AlmData& A)
{
  SdGuard guard;
  if (!guard.held) return false;
  char head[24];
  snprintf(head, sizeof(head), "%d %d %d", A.y, A.m, A.d);
  String content;
  if (!content.reserve(sizeof(A) + 64)) return false;
  content += head; content += '\n';
  const char* v[15] = {A.nyue, A.nri, A.gz, A.jieqi, A.zhishen, A.jianchu, A.chong,
                       A.wuxing, A.xiu, A.shengxiao, A.pengzu, A.yi, A.ji,
                       A.jishen, A.xiongsha};
  for (int i = 0; i < 15; i++) { content += v[i]; content += '\n'; }
  return replaceFile(SD, ALM_CACHE, "/alm.tmp", "/alm.bak",
                     (const uint8_t*)content.c_str(), content.length());
}

static bool almLoad(AlmData& A, int y, int m, int d)
{
  SdGuard guard;
  if (!guard.held || !restoreBackup(SD, ALM_CACHE, "/alm.bak")) return false;
  File f = SD.open(ALM_CACHE, FILE_READ);
  if (!f || f.size() > 4096) return false;
  int fy = 0, fm = 0, fd = 0;
  String head = f.readStringUntil('\n');
  if (sscanf(head.c_str(), "%d %d %d", &fy, &fm, &fd) != 3) { f.close(); return false; }
  if (fy != y || fm != m || fd != d) { f.close(); return false; }   // 不是今天的，作废
  A.y = fy; A.m = fm; A.d = fd;
  char* dst[14] = {A.nyue, A.nri, A.gz, A.jieqi, A.zhishen, A.jianchu, A.chong,
                   A.wuxing, A.xiu, A.shengxiao, A.pengzu, A.yi, A.ji,
                   nullptr};
  size_t cap[14] = {sizeof(A.nyue), sizeof(A.nri), sizeof(A.gz), sizeof(A.jieqi), sizeof(A.zhishen),
                    sizeof(A.jianchu), sizeof(A.chong), sizeof(A.wuxing), sizeof(A.xiu),
                    sizeof(A.shengxiao), sizeof(A.pengzu), sizeof(A.yi), sizeof(A.ji), 0};
  for (int i = 0; dst[i]; i++) {
    if (!f.available()) return false;
    String ln = f.readStringUntil('\n');
    ln.trim();
    snprintf(dst[i], cap[i], "%s", ln.c_str());
  }
  A.jishen[0] = 0; A.xiongsha[0] = 0;
  if (!f.available()) return false;
  String jl = f.readStringUntil('\n'); jl.trim();
  if (!f.available()) return false;
  String xl = f.readStringUntil('\n'); xl.trim();
  snprintf(A.jishen, sizeof(A.jishen), "%s", jl.c_str());
  snprintf(A.xiongsha, sizeof(A.xiongsha), "%s", xl.c_str());
  f.close();
  A.ok = true;
  Serial.printf("alm: cache hit %d-%d-%d\n", y, m, d);
  return true;
}

// 当天数据（先 SD 后联网）；失败保留旧数据但标成不可用由调用方提示
static bool almEnsure(AlmData& A, const struct tm& t)
{
  int y = t.tm_year + 1900, m = t.tm_mon + 1, d = t.tm_mday;
  if (A.ok && A.y == y && A.m == m && A.d == d) return true;
  if (almLoad(A, y, m, d)) return true;
  if (WiFi.status() != WL_CONNECTED) wifiJoin(10);
  if (!almFetch(A)) { A.ok = false; return false; }
  almSave(A);
  return true;
}
