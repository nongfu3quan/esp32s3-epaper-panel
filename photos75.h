// Photo page: stream a 1-bit 800x480 BMP straight out of /photos/ into the frame.
// No decoder, no extra RAM: one 100-byte row at a time, bottom-up like BMP wants.
#pragma once
#include "gfx75.h"
#include <FS.h>
#include <SD.h>

#define PHOTO_DIR "/photos"
#define PHOTO_MAX 48

static char photoNames[PHOTO_MAX][32];
static int  photoN = 0;
static int  photoSel = 0;
static char photoLast[32] = "";

static bool isBmpName(const char* n)
{
  int len = strlen(n);
  if (len < 4) return false;
  const char* e = n + len - 4;
  return (e[0] == '.' && (e[1] == 'b' || e[1] == 'B') &&
          (e[2] == 'm' || e[2] == 'M') && (e[3] == 'p' || e[3] == 'P'));
}

static void photoScan()
{
  photoN = 0;
  File d = SD.open(PHOTO_DIR);
  if (!d) return;
  while (photoN < PHOTO_MAX) {
    File f = d.openNextFile();
    if (!f) break;
    const char* n = f.name();
    // some cores return the full path, some the bare name
    const char* slash = strrchr(n, '/');
    const char* base = slash ? slash + 1 : n;
    if (!f.isDirectory() && isBmpName(base)) {
      strncpy(photoNames[photoN], base, 31);
      photoNames[photoN][31] = 0;
      photoN++;
    }
    f.close();
  }
  d.close();
}

static void photoMsg(const char* a, const char* b)
{
  canvasClear(CW);
  drawText(400, 200, a, F34, CB, 1);
  if (b && *b) drawText(400, 252, b, F22, CB, 1);
}

// returns false when the file is missing or not a plain 800x480 1-bit BMP
static bool photoBlit(const char* name)
{
  char path[64];
  snprintf(path, sizeof(path), "%s/%s", PHOTO_DIR, name);
  File f = SD.open(path);
  if (!f) return false;

  uint8_t hdr[64];
  if (f.read(hdr, 54) != 54) { f.close(); return false; }
  uint32_t dataOff;
  int32_t  w, hRaw;
  uint16_t bpp;
  int32_t  comp;
  memcpy(&dataOff, hdr + 10, 4);
  memcpy(&w,       hdr + 18, 4);
  memcpy(&hRaw,    hdr + 22, 4);
  memcpy(&bpp,     hdr + 28, 2);
  memcpy(&comp,    hdr + 30, 4);

  if (bpp != 1 || comp != 0 || w != SCR_W || (hRaw != SCR_H && hRaw != -SCR_H)) {
    f.close();
    char info[48];
    snprintf(info, sizeof(info), "%dx%d %dbpp 需 800x480 1bit", (int)w, (int)abs(hRaw), (int)bpp);
    photoMsg(name, info);
    return true;                       // we did draw something
  }

  // palette[0]: if it is a light colour the bit sense is flipped
  bool invert = false;
  if (dataOff >= 58 && (dataOff - 54) >= 4) {
    uint8_t pal[4] = {0, 0, 0, 0};
    if (f.read(pal, 4) == 4) invert = (pal[0] + pal[1] + pal[2]) > 384;
  }

  const bool topDown = (hRaw < 0);
  static uint8_t row[ROW_B];
  for (int y = 0; y < SCR_H; y++) {
    int src = topDown ? y : (SCR_H - 1 - y);
    if (!f.seek(dataOff + (uint32_t)src * ROW_B)) { f.close(); return false; }
    if (f.read(row, ROW_B) != ROW_B) { f.close(); return false; }
    uint8_t* dst = planeBW + (size_t)y * ROW_B;
    if (!invert) memcpy(dst, row, ROW_B);
    else for (int i = 0; i < ROW_B; i++) dst[i] = (uint8_t)~row[i];
  }
  f.close();
  return true;
}

void pagePhoto(Env& e)
{
  (void)e;
  if (!sdOk) { photoMsg("SD 卡没挂上", "看图页需要 /photos"); return; }
  photoScan();
  if (photoN == 0) { photoMsg("没有图片", "把 800x480 的 1bit BMP 放进 /photos"); return; }

  int guard = 0;
  while (guard++ < photoN) {
    const char* name = photoNames[photoSel % photoN];
    photoSel++;
    if (photoBlit(name)) { strncpy(photoLast, name, 31); Serial.printf("photo: %s\n", photoLast); return; }
    Serial.printf("photo: skip %s\n", name);
  }
  photoMsg("图片都读不了", "检查 BMP 是否为 1bit 800x480");
}
