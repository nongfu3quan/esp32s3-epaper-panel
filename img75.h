// img75.h — SD 图片页：从 /img 里随机取一张 800x480 BMP，用 20 档累积小脉冲推上屏。
// 顺序和 PC 端 photo_gray20.py 一致：
//   三色 OTP 全刷清场 ~26 s（同时清残影）→ 20 轮短脉冲叠加，第 j 轮只在"至少要 j 档深"的像素上再推一遍。
// 每轮固定 2 帧（最后 3 轮 1 帧把黑端切细）；单次长脉冲会在档位交界留白线，累积小脉冲不会。
//
// SD 卡目录约定：/img/xxx.bmp，800x480，8 位灰度或 24 位真彩（PC 端 make_sdimg.py 负责转换）
#pragma once
#include <SD.h>
#include "gfx75.h"
#include "panel75.h"
#include "imgcodec.h"
#include "control75.h"
#include "sdguard75.h"

#define IMG_DIR "/img"
#define IMG_W SCR_W
#define IMG_H SCR_H

#include "levels75.h"

static uint8_t* gImgLv  = nullptr;   // 384000 字节：每像素的级号 0..20
static uint8_t* gImgAll = nullptr;   // 48000 字节：最终要上墨的全部像素（new 平面，恒定）
static uint8_t* gImgOld = nullptr;   // 48000 字节：本轮不再驱动的有墨像素
// 网页只读进度，0 空闲，1 读图，2 清屏，3..22 对应灰阶第 1..20 轮。
static std::atomic<uint8_t> gPhotoStep{0};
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
  SD.end();
  sdOk = false;
  delay(120);
  return sdBoot();
}

static bool imgIsBmp(const String& n)
{
  return n.length() == strlen(n.c_str()) && validBmpName(n.c_str());
}

static String imgBaseName(const String& p)
{
  int s = p.lastIndexOf('/');
  return (s < 0) ? p : p.substring(s + 1);
}

// 蓄水池抽样。一次遍历，等概率选择可用的其它图片，只有一张时才重复。
// 跳过本轮读坏的文件，无需再次抽取同一坏文件。
static String imgPick(const String* bad = nullptr, int nbad = 0)
{
  SdGuard guard;
  if (!guard.held) return String();
  File d = SD.open(IMG_DIR);
  if (!d || !d.isDirectory()) return String();
  uint32_t count = 0;
  String pick, previous;
  for (File f = d.openNextFile(); f; f = d.openNextFile()) {
    if (f.isDirectory()) continue;
    String nm = imgBaseName(f.name());
    f.close();
    if (!imgIsBmp(nm)) continue;
    bool skip = false;
    for (int j = 0; j < nbad; ++j) if (nm == bad[j]) { skip = true; break; }
    if (skip) continue;
    if (nm == gImgLast) { previous = nm; continue; }
    if (esp_random() % ++count == 0) pick = nm;
  }
  return count ? pick : previous;
}

// ---------------------------------------------------------------- 读图 + 量化
// 这张卡在 25 MHz 下偶发读错（同一文件这次读得出、下次整行丢），逐行 480 次小块读
// 等于给卡 480 次犯错机会，所以改成一次读 16 行：事务数从 480 降到 30，
// 每块读坏了原地 seek 回去重读，最多 3 次。open/读头也各给 3 次机会。
static const int IMG_CH_ROWS = 16;
static uint8_t* gImgChunk = nullptr;   // rowB(≤2400) × 16 的暂存块，PSRAM

static bool imgOpenRetry(const String& path, File& f)
{
  for (int t = 0; t < 4; t++) {
    f = SD.open(path, FILE_READ);
    if (f) return true;
    delay(30);
  }
  return false;
}

// 上屏与缩略图共用分块缓冲区，持卡锁到读完为止，计算和网络发送期间已释放。
static bool imgDecodeFile(const String& path, uint8_t* dst, int step, uint32_t (&hist)[256])
{
  SdGuard guard;
  if (!guard.held) return false;
  File f;
  if (!imgOpenRetry(path, f)) return false;
  auto readAt = [&](uint32_t off, uint8_t* buf, uint32_t n) {
    for (int t = 0; t < 3; ++t) {
      if ((f.position() == off || f.seek(off)) && f.read(buf, n) == n) return true;
      if (t == 1) {
        f.close();
        if (!imgOpenRetry(path, f)) return false;
      }
      delay(5);
    }
    return false;
  };
  uint8_t hdr[54];
  if (!readAt(0, hdr, sizeof(hdr))) return false;
  BmpInfo bi = bmpParse(hdr, f.size(), IMG_W, IMG_H);
  if (!bi.ok) return false;
  constexpr size_t cap = (size_t)IMG_W * 3 * IMG_CH_ROWS;
  if (!gImgChunk) gImgChunk = (uint8_t*)heap_caps_malloc(cap, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  return bmpDecode(bi, readAt, gImgChunk, bi.rowB * IMG_CH_ROWS, dst, step, hist);
}

static bool imgLoad(const String& path)
{
  uint32_t hist[256];
  if (!imgDecodeFile(path, gImgLv, 1, hist)) return false;
  uint8_t map[256];
  bmpLevelLut(hist, (uint32_t)IMG_W * IMG_H, IMG_REF, IMG_NLV, IMG_SHADOW, map);
  for (size_t i = 0; i < (size_t)IMG_W * IMG_H; ++i) gImgLv[i] = map[gImgLv[i]];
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

  // 保持原始 20 轮波形。首轮 old=0，此后只把本轮退出的级号并入 old。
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
