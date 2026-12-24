// img75.h — SD 图片页：从 /img 里随机取一张 800x480 BMP，用 86 级（85 轮）满幅单帧脉冲累积推上屏。
// 三色 OTP 全刷清场，随后 85 轮 × 1 帧，VDH 0x3F；各行按实测表选档。
//
// SD 卡目录约定：/img/xxx.bmp，800x480，8 位灰度或 24 位真彩（PC 端 make_sdimg.py 负责转换）
#pragma once
#include <SD.h>
#include "gfx75.h"
#include "panel75.h"
#include "imgcodec.h"
#include "control75.h"
#include "sdguard75.h"
#include "sdlist75.h"

#define IMG_DIR "/img"
#define IMG_W SCR_W
#define IMG_H SCR_H

#include "levels75.h"

static uint8_t* gImgLv  = nullptr;   // 384000 字节：每像素的级号 0..IMG_NLV
static uint8_t* gImgAll = nullptr;   // 48000 字节：最终要上墨的全部像素（new 平面，恒定）
static uint8_t* gImgOld = nullptr;   // 48000 字节：本轮不再驱动的有墨像素
// 网页只读进度，0 空闲，1 读图，2 清屏，3..87 对应灰阶第 1..85 轮。
static std::atomic<uint8_t> gPhotoStep{0};
static GalleryIndex gGallery;
static uint32_t gSdMountId = 0; // 仅在卡锁内访问，重挂后不再触碰上一卷的文件句柄
// Only the web task owns thumbnail names and buffers. A remount requests invalidation.
static std::atomic<bool> gThumbReset{false};
static String   gImgLast;            // 上一轮出过哪张，避免连着重复
// 固定哪张是配置项（cfg.imgFix，落盘），这里不再存一份内存副本：
// 原来 gImgForce 和它说的是同一件事，重启后内存那份就丢，网页还显示“已固定”。

// ---------------------------------------------------------------- 内存
static bool imgAlloc()
{
  if (gImgLv) return true;
  // 三块缓冲区同生共死，一次申请，失败时不留下半初始化的指针。
  const size_t pixels = (size_t)IMG_W * IMG_H;
  gImgLv = (uint8_t*)heap_caps_malloc(pixels + 2 * PLANE_BYTES, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  if (!gImgLv) { Serial.println("img: psram alloc FAIL"); return false; }
  gImgAll = gImgLv + pixels;
  gImgOld = gImgAll + PLANE_BYTES;
  return true;
}

// ---------------------------------------------------------------- 挑图
// 读卡偶发失败（读字形时被打断、目录没枚举出来）时重挂一次 SD，别直接出提示页
static bool imgRemount()
{
  SdGuard guard;
  if (!guard.held) return false;
  Serial.println("SD remount");
  sdLogClose();
  ftCloseSd();
  ++gSdMountId;
  gGallery.changed();
  gThumbReset = true;
  SD.end();
  sdOk = false;
  delay(120);
  return sdBoot();
}

static bool imgIsBmp(const String& n)
{
  return n.length() == strlen(n.c_str()) && validBmpName(n.c_str());
}

// 蓄水池抽样。一次遍历，等概率选择可用的其它图片，只有一张时才重复。
// 跳过本轮读坏的文件，无需再次抽取同一坏文件。
static String imgPick(const String* bad = nullptr, int nbad = 0)
{
  SdGuard guard;
  if (!guard.held || !sdOk) return String();
  uint32_t count = 0;
  String pick, previous;
  const bool complete = sdWalkDir(IMG_DIR, [&](const char* name, uint64_t) {
    if (!validBmpName(name)) return;
    for (int j = 0; j < nbad; ++j) if (bad[j] == name) return;
    if (gImgLast == name) { previous = name; return; }
    if (esp_random() % ++count == 0) pick = name;
  });
  if (!complete) return String();
  return count ? pick : previous;
}

// ---------------------------------------------------------------- 读图 + 量化
// 只在同任务持有卡锁时复用缓冲。网页与上屏各自有读卡预算，
// 卡忙时先返回让浏览器重试，避免一次 HTTP 请求把排版拦住几十秒。
static constexpr int IMG_CH_ROWS = 16;
static uint8_t* gImgChunk = nullptr;

static bool imgDecodeFile(const String& path, uint8_t* dst, int step,
                          bool* unavailable = nullptr)
{
  const bool preview = step > 1;
  if (unavailable) *unavailable = true;
  SdGuard guard(preview ? 450 : 20000);
  if (!guard.held || !sdOk) return false;
  const uint32_t start = millis();
  // A single stalled SD transaction can take ~3 s even at 12.5 MHz. Keep
  // the short lock wait, but leave time for the bounded block retry.
  uint32_t limit = preview ? 4200U : 15000U;
  unsigned retries = 0;
  auto expired = [&]() { return uint32_t(millis() - start) >= limit; };
  File f;
  auto read = [&](uint32_t off, uint8_t* buf, uint32_t n, unsigned retry) {
    if (retry) { ++retries; f.close(); delay(12); }
    if (!f) f = SD.open(path, FILE_READ);
    if (!f || expired()) return false;
    if (f.position() != off && !f.seek(off)) return false;
    return !expired() && f.read(buf, n) == n;
  };
  auto readAt = [&](uint32_t off, uint8_t* buf, uint32_t n) {
    const bool ok = bmpReadSpan(off, buf, n, read, expired);
    if (!ok) Serial.printf("img: read failed offset=%lu elapsed=%lums retries=%u deadline=%d\n",
                           (unsigned long)off, (unsigned long)(millis() - start), retries, (int)expired());
    if (unavailable) *unavailable = !ok;
    if (ok && !preview) beat();
    return ok;
  };
  uint8_t hdr[54];
  if (!readAt(0, hdr, sizeof(hdr))) return false;
  BmpInfo bi = bmpParse(hdr, f.size(), IMG_W, IMG_H);
  if (!bi.ok) return false;
  if (preview) {
    // 允许较低档位和 24 位照片完成传输，同时留出响应下一次状态查询的机会。
    const uint32_t allowance = limit + 12U * bi.rowB * IMG_H / sdKHz;
    limit = allowance < 10000U ? allowance : 10000U;
  }
  constexpr size_t cap = (size_t)IMG_W * 3 * IMG_CH_ROWS;
  if (!gImgChunk) gImgChunk = (uint8_t*)heap_caps_malloc(cap, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  const bool decoded = bmpDecode(bi, readAt, gImgChunk, bi.rowB * IMG_CH_ROWS, dst, step);
  if (decoded && (retries || millis() - start > 1750U))
    Serial.printf("img: decoded step=%d in %lums retries=%u\n", step, (unsigned long)(millis() - start), retries);
  return decoded;
}

static bool imgLoad(const String& path)
{
  if (!imgDecodeFile(path, gImgLv, 1)) return false;
  // 逐行带实测响应选档（levels75.h IMG_ROW_F）：同一档在屏顶偏黑、屏底偏白，整屏一张阈值表对不上。
  uint8_t map[256];
  for (int y = 0; y < IMG_H; ++y) {
    imgRowMap(y, map);
    uint8_t* row = gImgLv + (size_t)y * IMG_W;
    for (int x = 0; x < IMG_W; ++x) row[x] = map[row[x]];
  }
  return true;
}

// ---------------------------------------------------------------- 推一遍
// 单相位 LUT：只有 0x23(WK) 组的 (0,1) 真正驱动，电压 0x40 = VSH1，TP = 本遍帧数
static void imgPass(uint8_t tp, const uint8_t* oldP, const uint8_t* newP)
{
  static uint8_t lut[252];
  memset(lut, 0, sizeof(lut));
  size_t o = (size_t)3 * 42;            // 第 3 组 = 0x23 WK
  lut[o + 0] = 0x40;
  lut[o + 1] = tp;
  lut[o + 5] = 1;
  epd.setBwFrames(1);
  epd.setBwFramesWhite(1);
  // VDH = 0x3F（满幅强脉冲）：85 轮共 86 级，台阶 ~2.5 灰；中间调不偏红
  epd.setCustomBwLut(lut, 0x07, 0x07, 0x3F, 0x3F, 0x28);
  epd.refresh_kw(0x3F, 0x10, -1, 0, -1, false, oldP, newP);
  epd.clearCustomLut();
}

// ---------------------------------------------------------------- 整页
// 返回 true 表示已经出了一张图；false 表示卡上没图（调用方自己画提示页）
bool imgPageShow(const char* once)
{
  if (!imgAlloc()) return false;
  // 点播只影响这一张。固定文件暂时不存在时使用随机图，不改动保存的设置。
  const char* choice = once && *once ? once : cfg.imgFix;
  String nm;
  if (validBmpName(choice)) {
    SdGuard guard;
    if (!guard.held) return false;
    String path = String(IMG_DIR) + "/" + choice;
    if (SD.exists(path)) nm = choice;
    else if (once && *once) return false;
  }
  bool forced = nm.length() > 0;
  if (!forced) {
    nm = imgPick();
    if (!nm.length()) {
      SdGuard guard;
      if (!guard.held) return false;
      // 空目录并不表示卡掉线，不要使已经打开的字体文件失效。
      if (!SD.exists(IMG_DIR) && !SD.exists("/fonts")) imgRemount();
      nm = imgPick();
    }
    if (!nm.length()) return false;
  }

  uint32_t t0 = millis();
  uint32_t tLoad = 0;
  {
    String bad[6]; int nbad = 0;
    bool ok = false;
    for (int t = 0; t < 5 && !ok; t++) {
      if (!nm.length()) break;
      String path = String(IMG_DIR) + "/" + nm;
      ok = imgLoad(path);
      if (ok) break;
      if (t == 1 || t == 3) { imgRemount(); delay(150); }
      if (forced) continue;
      if (nbad < 6) bad[nbad++] = nm;
      String alternate = imgPick(bad, nbad);
      if (alternate.length()) nm = alternate; // 只有一张图时仍可重试
    }
    if (!ok) { Serial.println("img: give up, fallback page"); return false; }
    tLoad = millis() - t0;
  }
  gImgLast = nm;                          // 屏上就是这张：网页的 cur / 随机去重都靠它
  beat();

  gPhotoStep = 2;
  // 全刷清场：三色 OTP 波形 ~26 s，把上一张的深墨彻底擦掉
  canvasClear(CW);
  panelShowColor();
  beat();
  uint32_t tClear = millis() - t0 - tLoad;

  // IMG_NLV 轮单帧累积小脉冲（85 轮）。首轮 old=0，此后只把本轮退出的级号并入 old。
  bmpInitPlanes(gImgLv, PLANE_BYTES, IMG_NLV, gImgAll, gImgOld);
  uint32_t tDrive0 = millis();
  for (int r = 1; r <= IMG_NLV; ++r) {
    if (r > 1) bmpDropLevel(gImgLv, PLANE_BYTES, IMG_NLV - r + 1, gImgOld);
    gPhotoStep = 2 + r;
    imgPass(IMG_ROUNDS[r - 1], gImgOld, gImgAll);
    beat();
  }
  uint32_t tDrive = millis() - tDrive0;

  Serial.printf("img: %s load=%lums clear=%lums drive=%lums total=%lums\n",
                nm.c_str(), (unsigned long)tLoad, (unsigned long)tClear,
                (unsigned long)tDrive, (unsigned long)(millis() - t0));
  return true;
}

// 卡上没图时的兜底页（普通黑白页，走原来的 bw 刷新）
void imgFallbackPage()
{
  canvasClear(CW);
  drawText(400, 190, "SD /img  no BMP", F30, CB, 1);
  drawText(400, 250, "800x480  8/24bit", F22, CB, 1);
  panelShowBW();
}
