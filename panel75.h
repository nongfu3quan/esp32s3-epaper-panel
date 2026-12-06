// Panel plumbing: same direct 800x480 driver and the same refresh recipe the PC
// carousel used — K1/W2 white wipe, then K1/W1 page draw (b/w fast), plus one
// tri-colour full flush (OTP waveform, ~25 s) at round boundaries.
#pragma once
#include <SPI.h>
#include <GxEPD2_750c_GDEW075Z08.h>

static const int PIN_CS = 10, PIN_DC = 9, PIN_RST = 8, PIN_BUSY = 18;
static const int PIN_SCK = 12, PIN_MOSI = 11, PIN_MISO = 13;

static GxEPD2_750c_GDEW075Z08 epd(PIN_CS, PIN_DC, PIN_RST, PIN_BUSY);

void panelBegin()
{
  SPI.end();
  SPI.begin(PIN_SCK, PIN_MISO, PIN_MOSI, -1);
  epd.init(0, true, 10, false);     // 10 ms reset pulse: 2 ms was below what UC8179 wants
  epd.setBwFrames(1);
  epd.setBwFramesWhite(1);
}

static void bwRefresh(bool whiteWipe)
{
  epd.setBwFrames(1);
  epd.setBwFramesWhite(whiteWipe ? 2 : 1);
  epd.writeImageToCurrent(planeBW, 0, 0, SCR_W, SCR_H, false);
  epd.refresh_bw(0, 0, SCR_W, SCR_H);
  // keep the controller's "previous" plane in sync; writing current a second time
  // here just pushed another 48 KB over SPI for nothing
  epd.writeImageToPrevious(planeBW, 0, 0, SCR_W, SCR_H, false);
}

// Full tri-colour refresh: wipes ghosting, ~25 s, and seeds the previous plane.
void panelShowColor()
{
  epd.setBwFrames(1);
  epd.setBwFramesWhite(1);
  epd.writeImage(planeBW, planeRD, 0, 0, SCR_W, SCR_H, false);
  epd.refresh(false);
  epd.writeImageToPrevious(planeBW, 0, 0, SCR_W, SCR_H, false);
  epd.powerOff();
}

// Erase the glass to paper white with the strong white phase (K1/W2).
void panelWipeWhite()
{
  canvasClear(CW);
  bwRefresh(true);
}

// On-board "temperature": this panel's FPC has NO SDO pin (spec p8: only
// SCL/SDA for SPI, TSCL/TSDA are for an EXTERNAL sensor), so 0x40 temperature
// read over SPI returns nothing usable. Fall back to the ESP32-S3 internal
// sensor (MCU junction temp, sits well above ambient).
// Field calibration: bare die read 38 C while the room was 20 C (idle, stable),
// so a fixed -18 offset brings the reading back to ambient. Load changes shift
// it by a few degrees; edit kOffsetC to re-calibrate.
static const int kOffsetC = -18;

int panelTempC(uint8_t* rawOut = nullptr)
{
  float t = temperatureRead();
  int r = (int)lroundf(t);
  if (rawOut) *rawOut = (uint8_t)(r < 0 ? 0 : (r > 255 ? 255 : r));
  r += kOffsetC;
  if (r < -20 || r > 90) return -99;
  return r;
}


// Draw the freshly rendered page (K1/W1).
void panelShowBW()
{
  bwRefresh(false);
}

// Only the clock box, ~1.5-2 s.
void panelShowClock(int x, int y, int w, int h)
{
  static uint8_t sub[128 * 64];              // 128 x 64 = one clock box, 8 KB
  size_t stride = (size_t)(w / 8);
  if (stride * (size_t)h > sizeof(sub)) return;
  for (int r = 0; r < h; r++)
    memcpy(sub + r * stride, planeBW + (size_t)(y + r) * ROW_B + x / 8, stride);
  epd.writeImagePartToCurrent(sub, 0, 0, w, h, x, y, w, h, false);
  epd.refresh_bw(x, y, w, h);
  epd.writeImagePartToPrevious(sub, 0, 0, w, h, x, y, w, h, false);
}
