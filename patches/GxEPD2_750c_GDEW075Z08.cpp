// Display Library for SPI e-paper panels from Dalian Good Display and boards from Waveshare.
// Requires HW SPI and Adafruit_GFX. Caution: the e-paper panels require 3.3V supply AND data lines!
//
// based on Demo Example from Good Display: http://www.e-paper-display.com/download_detail/downloadsId=808.html
// Panel: GDEW075Z08 : http://www.e-paper-display.com/products_detail/productId=457.html
// Controller: GD7965 : http://www.e-paper-display.com/download_detail/downloadsId=821.html
//
// Author: Jean-Marc Zingg
//
// Version: see library.properties
//
// Library: https://github.com/ZinggJM/GxEPD2

#include "GxEPD2_750c_GDEW075Z08.h"

GxEPD2_750c_GDEW075Z08::GxEPD2_750c_GDEW075Z08(int16_t cs, int16_t dc, int16_t rst, int16_t busy) :
  GxEPD2_EPD(cs, dc, rst, busy, LOW, 45000000, WIDTH, HEIGHT, panel, hasColor, hasPartialUpdate, hasFastPartialUpdate)
{
}

void GxEPD2_750c_GDEW075Z08::clearScreen(uint8_t value)
{
  clearScreen(value, 0xFF);
}

void GxEPD2_750c_GDEW075Z08::clearScreen(uint8_t black_value, uint8_t color_value)
{
  writeScreenBuffer(black_value, color_value);
  refresh(false);
}

void GxEPD2_750c_GDEW075Z08::writeScreenBuffer(uint8_t value)
{
  writeScreenBuffer(value, 0xFF);
}

void GxEPD2_750c_GDEW075Z08::writeScreenBuffer(uint8_t black_value, uint8_t color_value)
{
  if (!_init_display_done) _InitDisplay();
  _writeScreenBuffer(0x10, black_value); // set black/white
  _writeScreenBuffer(0x13, color_value); // set red/white
  _initial_write = false; // initial full screen buffer clean done
}

void GxEPD2_750c_GDEW075Z08::_writeScreenBuffer(uint8_t command, uint8_t value)
{
  //_writeCommand(0x91); // partial in
  _setPartialRamArea(0, 0, WIDTH, HEIGHT);
  _writeCommand(command);
  // Bulk transfer: 48 KB byte-by-byte SPI.transfer() was ~355 ms; writeBytes() is way faster.
  uint8_t chunk[256];
  memset(chunk, value, sizeof(chunk));
  uint32_t remaining = uint32_t(WIDTH) * uint32_t(HEIGHT) / 8;
  _startTransfer();
  while (remaining)
  {
    uint32_t n = remaining > sizeof(chunk) ? sizeof(chunk) : remaining;
    _pSPIx->writeBytes(chunk, n);
    remaining -= n;
  }
  _endTransfer();
  //_writeCommand(0x92); // partial out
}

void GxEPD2_750c_GDEW075Z08::writeImage(const uint8_t bitmap[], int16_t x, int16_t y, int16_t w, int16_t h, bool invert, bool mirror_y, bool pgm)
{
  _writeScreenBuffer(0x13, 0xFF); // set red/white
  _writeImage(0x10, bitmap, x, y, w, h, invert, mirror_y, pgm);
}

void GxEPD2_750c_GDEW075Z08::_writeImage(uint8_t command, const uint8_t bitmap[], int16_t x, int16_t y, int16_t w, int16_t h, bool invert, bool mirror_y, bool pgm)
{
  if (_initial_write) writeScreenBuffer(); // initial full screen buffer clean
  delay(1); // yield() to avoid WDT on ESP8266 and ESP32
  uint16_t wb = (w + 7) / 8; // width bytes, bitmaps are padded
  x -= x % 8; // byte boundary
  w = wb * 8; // byte boundary
  int16_t x1 = x < 0 ? 0 : x; // limit
  int16_t y1 = y < 0 ? 0 : y; // limit
  int16_t w1 = x + w < int16_t(WIDTH) ? w : int16_t(WIDTH) - x; // limit
  int16_t h1 = y + h < int16_t(HEIGHT) ? h : int16_t(HEIGHT) - y; // limit
  int16_t dx = x1 - x;
  int16_t dy = y1 - y;
  w1 -= dx;
  h1 -= dy;
  if ((w1 <= 0) || (h1 <= 0)) return;
  if (!_init_display_done) _InitDisplay();
  _writeCommand(0x91); // partial in
  _setPartialRamArea(x1, y1, w1, h1);
  _writeCommand(command);
  // Build one row in RAM, then push it with a single bulk writeBytes().
  uint8_t line[(WIDTH + 7) / 8];
  _startTransfer();
  for (int16_t i = 0; i < h1; i++)
  {
    for (int16_t j = 0; j < w1 / 8; j++)
    {
      uint8_t data = 0xFF;
      // use wb, h of bitmap for index!
      uint16_t idx = mirror_y ? j + dx / 8 + uint16_t((h - 1 - (i + dy))) * wb : j + dx / 8 + uint16_t(i + dy) * wb;
      if (pgm)
      {
#if defined(__AVR) || defined(ESP8266) || defined(ESP32)
        data = pgm_read_byte(&bitmap[idx]);
#else
        data = bitmap[idx];
#endif
      }
      else
      {
        data = bitmap[idx];
      }
      if (invert) data = ~data;
      line[j] = data;
    }
    if (w1 >= 8) _pSPIx->writeBytes(line, w1 / 8);
  }
  _endTransfer();
  _writeCommand(0x92); // partial out
  delay(1); // yield() to avoid WDT on ESP8266 and ESP32
}

void GxEPD2_750c_GDEW075Z08::writeImageToPrevious(const uint8_t bitmap[], int16_t x, int16_t y, int16_t w, int16_t h, bool invert, bool mirror_y, bool pgm)
{
  _writeImage(0x13, bitmap, x, y, w, h, invert, mirror_y, pgm);
}

void GxEPD2_750c_GDEW075Z08::writeImageToCurrent(const uint8_t bitmap[], int16_t x, int16_t y, int16_t w, int16_t h, bool invert, bool mirror_y, bool pgm)
{
  _writeImage(0x10, bitmap, x, y, w, h, invert, mirror_y, pgm);
}

void GxEPD2_750c_GDEW075Z08::writeImagePart(const uint8_t bitmap[], int16_t x_part, int16_t y_part, int16_t w_bitmap, int16_t h_bitmap,
    int16_t x, int16_t y, int16_t w, int16_t h, bool invert, bool mirror_y, bool pgm)
{
  _writeImagePart(0x10, bitmap, x_part, y_part, w_bitmap, h_bitmap, x, y, w, h, invert, mirror_y, pgm);
}

void GxEPD2_750c_GDEW075Z08::_writeImagePart(uint8_t command, const uint8_t bitmap[], int16_t x_part, int16_t y_part, int16_t w_bitmap, int16_t h_bitmap,
    int16_t x, int16_t y, int16_t w, int16_t h, bool invert, bool mirror_y, bool pgm)
{
  if (_initial_write) writeScreenBuffer(); // initial full screen buffer clean
  delay(1); // yield() to avoid WDT on ESP8266 and ESP32
  if ((w_bitmap < 0) || (h_bitmap < 0) || (w < 0) || (h < 0)) return;
  if ((x_part < 0) || (x_part >= w_bitmap)) return;
  if ((y_part < 0) || (y_part >= h_bitmap)) return;
  uint16_t wb_bitmap = (w_bitmap + 7) / 8; // width bytes, bitmaps are padded
  x_part -= x_part % 8; // byte boundary
  w = w_bitmap - x_part < w ? w_bitmap - x_part : w; // limit
  h = h_bitmap - y_part < h ? h_bitmap - y_part : h; // limit
  x -= x % 8; // byte boundary
  w = 8 * ((w + 7) / 8); // byte boundary, bitmaps are padded
  int16_t x1 = x < 0 ? 0 : x; // limit
  int16_t y1 = y < 0 ? 0 : y; // limit
  int16_t w1 = x + w < int16_t(WIDTH) ? w : int16_t(WIDTH) - x; // limit
  int16_t h1 = y + h < int16_t(HEIGHT) ? h : int16_t(HEIGHT) - y; // limit
  int16_t dx = x1 - x;
  int16_t dy = y1 - y;
  w1 -= dx;
  h1 -= dy;
  if ((w1 <= 0) || (h1 <= 0)) return;
  if (!_init_display_done) _InitDisplay();
  _writeCommand(0x91); // partial in
  _setPartialRamArea(x1, y1, w1, h1);
  _writeCommand(command);
  // Row buffer + bulk writeBytes() (see _writeImage).
  uint8_t line[(WIDTH + 7) / 8];
  _startTransfer();
  for (int16_t i = 0; i < h1; i++)
  {
    for (int16_t j = 0; j < w1 / 8; j++)
    {
      uint8_t data;
      // use wb_bitmap, h_bitmap of bitmap for index!
      uint32_t idx = mirror_y ? x_part / 8 + j + dx / 8 + uint32_t((h_bitmap - 1 - (y_part + i + dy))) * wb_bitmap : x_part / 8 + j + dx / 8 + uint32_t(y_part + i + dy) * wb_bitmap;
      if (pgm)
      {
#if defined(__AVR) || defined(ESP8266) || defined(ESP32)
        data = pgm_read_byte(&bitmap[idx]);
#else
        data = bitmap[idx];
#endif
      }
      else
      {
        data = bitmap[idx];
      }
      if (invert) data = ~data;
      line[j] = data;
    }
    if (w1 >= 8) _pSPIx->writeBytes(line, w1 / 8);
  }
  _endTransfer();
  _writeCommand(0x92); // partial out
  delay(1); // yield() to avoid WDT on ESP8266 and ESP32
}

void GxEPD2_750c_GDEW075Z08::writeImage(const uint8_t* black, const uint8_t* color, int16_t x, int16_t y, int16_t w, int16_t h, bool invert, bool mirror_y, bool pgm)
{
  if (black) _writeImage(0x10, black, x, y, w, h, invert, mirror_y, pgm);
  if (color) _writeImage(0x13, color, x, y, w, h, invert, mirror_y, pgm);
}

void GxEPD2_750c_GDEW075Z08::writeImagePart(const uint8_t* black, const uint8_t* color, int16_t x_part, int16_t y_part, int16_t w_bitmap, int16_t h_bitmap,
    int16_t x, int16_t y, int16_t w, int16_t h, bool invert, bool mirror_y, bool pgm)
{
  if (black) _writeImagePart(0x10, black, x_part, y_part, w_bitmap, h_bitmap, x, y, w, h, invert, mirror_y, pgm);
  if (color) _writeImagePart(0x13, color, x_part, y_part, w_bitmap, h_bitmap, x, y, w, h, invert, mirror_y, pgm);
}

void GxEPD2_750c_GDEW075Z08::writeImagePartToPrevious(const uint8_t bitmap[], int16_t x_part, int16_t y_part, int16_t w_bitmap, int16_t h_bitmap,
    int16_t x, int16_t y, int16_t w, int16_t h, bool invert, bool mirror_y, bool pgm)
{
  _writeImagePart(0x13, bitmap, x_part, y_part, w_bitmap, h_bitmap, x, y, w, h, invert, mirror_y, pgm);
}

void GxEPD2_750c_GDEW075Z08::writeImagePartToCurrent(const uint8_t bitmap[], int16_t x_part, int16_t y_part, int16_t w_bitmap, int16_t h_bitmap,
    int16_t x, int16_t y, int16_t w, int16_t h, bool invert, bool mirror_y, bool pgm)
{
  _writeImagePart(0x10, bitmap, x_part, y_part, w_bitmap, h_bitmap, x, y, w, h, invert, mirror_y, pgm);
}

void GxEPD2_750c_GDEW075Z08::writeNative(const uint8_t* data1, const uint8_t* data2, int16_t x, int16_t y, int16_t w, int16_t h, bool invert, bool mirror_y, bool pgm)
{
  if (data1)
  {
    writeImage(data1, x, y, w, h, invert, mirror_y, pgm);
  }
}

void GxEPD2_750c_GDEW075Z08::drawImage(const uint8_t bitmap[], int16_t x, int16_t y, int16_t w, int16_t h, bool invert, bool mirror_y, bool pgm)
{
  writeImage(bitmap, x, y, w, h, invert, mirror_y, pgm);
  refresh(x, y, w, h);
}

void GxEPD2_750c_GDEW075Z08::drawImagePart(const uint8_t bitmap[], int16_t x_part, int16_t y_part, int16_t w_bitmap, int16_t h_bitmap,
    int16_t x, int16_t y, int16_t w, int16_t h, bool invert, bool mirror_y, bool pgm)
{
  writeImagePart(bitmap, x_part, y_part, w_bitmap, h_bitmap, x, y, w, h, invert, mirror_y, pgm);
  refresh(x, y, w, h);
}

void GxEPD2_750c_GDEW075Z08::drawImage(const uint8_t* black, const uint8_t* color, int16_t x, int16_t y, int16_t w, int16_t h, bool invert, bool mirror_y, bool pgm)
{
  writeImage(black, color, x, y, w, h, invert, mirror_y, pgm);
  refresh(x, y, w, h);
}

void GxEPD2_750c_GDEW075Z08::drawImagePart(const uint8_t* black, const uint8_t* color, int16_t x_part, int16_t y_part, int16_t w_bitmap, int16_t h_bitmap,
    int16_t x, int16_t y, int16_t w, int16_t h, bool invert, bool mirror_y, bool pgm)
{
  writeImagePart(black, color, x_part, y_part, w_bitmap, h_bitmap, x, y, w, h, invert, mirror_y, pgm);
  refresh(x, y, w, h);
}

void GxEPD2_750c_GDEW075Z08::drawNative(const uint8_t* data1, const uint8_t* data2, int16_t x, int16_t y, int16_t w, int16_t h, bool invert, bool mirror_y, bool pgm)
{
  writeNative(data1, data2, x, y, w, h, invert, mirror_y, pgm);
  refresh(x, y, w, h);
}

void GxEPD2_750c_GDEW075Z08::refresh(bool partial_update_mode)
{
  if (partial_update_mode) refresh(0, 0, WIDTH, HEIGHT);
  else _Update_Full();
}

void GxEPD2_750c_GDEW075Z08::refresh(int16_t x, int16_t y, int16_t w, int16_t h)
{
  // intersection with screen
  int16_t w1 = x < 0 ? w + x : w; // reduce
  int16_t h1 = y < 0 ? h + y : h; // reduce
  int16_t x1 = x < 0 ? 0 : x; // limit
  int16_t y1 = y < 0 ? 0 : y; // limit
  w1 = x1 + w1 < int16_t(WIDTH) ? w1 : int16_t(WIDTH) - x1; // limit
  h1 = y1 + h1 < int16_t(HEIGHT) ? h1 : int16_t(HEIGHT) - y1; // limit
  if ((w1 <= 0) || (h1 <= 0)) return;
  // make x1, w1 multiple of 8
  w1 += x1 % 8;
  if (w1 % 8 > 0) w1 += 8 - w1 % 8;
  x1 -= x1 % 8;
  if (usePartialUpdate) _writeCommand(0x91); // partial in
  _setPartialRamArea(x1, y1, w1, h1);
  _Update_Part();
  if (usePartialUpdate) _writeCommand(0x92); // partial out
}

void GxEPD2_750c_GDEW075Z08::powerOff()
{
  _PowerOff();
}

void GxEPD2_750c_GDEW075Z08::hibernate()
{
  _PowerOff();
  if (_rst >= 0)
  {
    _writeCommand(0x07); // deep sleep
    _writeData(0xA5);    // check code
    _hibernating = true;
    _init_display_done = false;
  }
}

void GxEPD2_750c_GDEW075Z08::_setPartialRamArea(uint16_t x, uint16_t y, uint16_t w, uint16_t h)
{
  uint16_t xe = (x + w - 1) | 0x0007; // byte boundary inclusive (last byte)
  uint16_t ye = y + h - 1;
  x &= 0xFFF8; // byte boundary
  xe |= 0x0007; // byte boundary
  _writeCommand(0x90); // partial window
  _writeData(x / 256);
  _writeData(x % 256);
  _writeData(xe / 256);
  _writeData(xe % 256);
  _writeData(y / 256);
  _writeData(y % 256);
  _writeData(ye / 256);
  _writeData(ye % 256);
  _writeData(0x00);
}

void GxEPD2_750c_GDEW075Z08::_PowerOn()
{
  if (!_power_is_on)
  {
    _writeCommand(0x04);
    _waitWhileBusy("_PowerOn", power_on_time);
  }
  _power_is_on = true;
}

void GxEPD2_750c_GDEW075Z08::_PowerOff()
{
  if (_power_is_on)
  {
    _writeCommand(0x02); // power off
    _waitWhileBusy("_PowerOff", power_off_time);
    _power_is_on = false;
  }
}

void GxEPD2_750c_GDEW075Z08::_InitDisplay()
{
  if (_hibernating) _reset();
  _writeCommand(0x01); // POWER SETTING
  _writeData (0x07);
  _writeData (0x07);   // VGH=20V,VGL=-20V
  _writeData (0x3f);   // VDH=15V
  _writeData (0x3f);   // VDL=-15V
  _writeCommand(0x00); // PANEL SETTING
  _writeData(0x0f);    // KW: 3f, KWR: 2f, BWROTP: 0f, BWOTP: 1f
  _writeCommand(0x61);      // resolution setting
  _writeData (WIDTH / 256); // source 800
  _writeData (WIDTH % 256);
  _writeData (HEIGHT / 256); // gate 480
  _writeData (HEIGHT % 256);
  _writeCommand(0x15);
  _writeData(0x00);
  _writeCommand(0x50); // VCOM AND DATA INTERVAL SETTING
  _writeData(0x13);    // 0xFF white for black, 0xFF white for red
  _writeData(0x07);
  _writeCommand(0x60); // TCON SETTING
  _writeData(0x22);
  _init_display_done = true;
}

void GxEPD2_750c_GDEW075Z08::_Update_Full()
{
  _writeCommand(0x00); // PANEL SETTING
  _writeData(0x0f);    // KW: 3f, KWR: 2F, BWROTP: 0f, BWOTP: 1f
  _writeCommand(0x50); // VCOM AND DATA INTERVAL SETTING
  _writeData(0x13);    // 0xFF white for black, 0xFF white for red
  _writeData(0x07);
  _PowerOn();
  _writeCommand(0x12); //display refresh
  _waitWhileBusy("_Update_Full", full_refresh_time);
  _PowerOff();
}

void GxEPD2_750c_GDEW075Z08::_Update_Part()
{
  _writeCommand(0x00); // PANEL SETTING
  _writeData(0x0f);    // KW: 3f, KWR: 2F, BWROTP: 0f, BWOTP: 1f
  _writeCommand(0x50); // VCOM AND DATA INTERVAL SETTING
  _writeData(0x13);    // 0xFF white for black, 0xFF white for red
  _writeData(0x07);
  _PowerOn();
  _writeCommand(0x12); //display refresh
  _waitWhileBusy("_Update_Part", partial_refresh_time);
  _PowerOff();
}

#define T_BW 40
#define T_WB 40
const unsigned char GxEPD2_750c_GDEW075Z08::lut_20_LUTC_partial[] PROGMEM =
{
  //0x00, T_BW, T_WB, 0, 0, 1,
  // from GxEPD2_750c_GDEY075Z08: GDEY075Z08 OTP
  0x0, 0x3, 0x5, 0x0, 0x0, 0x2,
  0x0, 0x5, 0x5, 0x0, 0x0, 0x1,
  0x0, 0x5, 0x5, 0x0, 0x0, 0x1,
  0x0, 0x5, 0x5, 0x0, 0x0, 0x3,
  0x0, 0x0, 0x0, 0x0, 0x0, 0x0,
  0x0, 0x0, 0x0, 0x0, 0x0, 0x0,
  0x0, 0x0, 0x0, 0x0, 0x0, 0x0,
};

const unsigned char GxEPD2_750c_GDEW075Z08::lut_21_LUTWW_partial[] PROGMEM =
{ // 10 w
  //0x00, T_BW, T_WB, 0, 0, 1,
  // from GxEPD2_750c_GDEY075Z08: GDEY075Z08 OTP
  0x0, 0x3, 0x5, 0x0, 0x0, 0x2,
  0x0, 0x5, 0x5, 0x0, 0x0, 0x1,
  0x0, 0x5, 0x5, 0x0, 0x0, 0x1,
  0x0, 0x5, 0x5, 0x0, 0x0, 0x3,
  0x0, 0x0, 0x0, 0x0, 0x0, 0x0,
  0x0, 0x0, 0x0, 0x0, 0x0, 0x0,
  0x0, 0x0, 0x0, 0x0, 0x0, 0x0,
};

const unsigned char GxEPD2_750c_GDEW075Z08::lut_22_LUTKW_partial[] PROGMEM =
{ // 10 w
  //0x80, T_BW, T_WB, 0, 0, 1,
  // from GxEPD2_750c_GDEY075Z08: GDEY075Z08 OTP
  0x20, 0x3, 0x5, 0x0, 0x0, 0x2,
  0x20, 0x5, 0x5, 0x0, 0x0, 0x1,
  0x0, 0x5, 0x5, 0x0, 0x0, 0x1,
  0x20, 0x5, 0x5, 0x0, 0x0, 0x3,
  0x0, 0x0, 0x0, 0x0, 0x0, 0x0,
  0x0, 0x0, 0x0, 0x0, 0x0, 0x0,
  0x0, 0x0, 0x0, 0x0, 0x0, 0x0,
};

const unsigned char GxEPD2_750c_GDEW075Z08::lut_23_LUTWK_partial[] PROGMEM =
{ // 01 b
  //0x40, T_BW, T_WB, 0, 0, 1,
  // from GxEPD2_750c_GDEY075Z08: GDEY075Z08 OTP
  0x40, 0x3, 0x5, 0x0, 0x0, 0x2,
  0x40, 0x5, 0x5, 0x0, 0x0, 0x1,
  0x0, 0x5, 0x5, 0x0, 0x0, 0x1,
  0x40, 0x5, 0x5, 0x0, 0x0, 0x3,
  0x0, 0x0, 0x0, 0x0, 0x0, 0x0,
  0x0, 0x0, 0x0, 0x0, 0x0, 0x0,
  0x0, 0x0, 0x0, 0x0, 0x0, 0x0,
};

const unsigned char GxEPD2_750c_GDEW075Z08::lut_24_LUTKK_partial[] PROGMEM =
{ // 01 b
  //0x00, T_BW, T_WB, 0, 0, 1,
  // from GxEPD2_750c_GDEY075Z08: GDEY075Z08 OTP
  0x0, 0x3, 0x5, 0x0, 0x0, 0x2,
  0x0, 0x5, 0x5, 0x0, 0x0, 0x1,
  0x0, 0x5, 0x5, 0x0, 0x0, 0x1,
  0x0, 0x5, 0x5, 0x0, 0x0, 0x3,
  0x0, 0x0, 0x0, 0x0, 0x0, 0x0,
  0x0, 0x0, 0x0, 0x0, 0x0, 0x0,
  0x0, 0x0, 0x0, 0x0, 0x0, 0x0,
};

const unsigned char GxEPD2_750c_GDEW075Z08::lut_25_LUTBD_partial[] PROGMEM =
{
  //0x00, T_BW, T_WB, 0, 0, 1,
};

void GxEPD2_750c_GDEW075Z08::refresh_bw(int16_t x, int16_t y, int16_t w, int16_t h)
{
  x -= x % 8; // byte boundary
  w -= w % 8; // byte boundary
  int16_t x1 = x < 0 ? 0 : x; // limit
  int16_t y1 = y < 0 ? 0 : y; // limit
  int16_t w1 = x + w < int16_t(WIDTH) ? w : int16_t(WIDTH) - x; // limit
  int16_t h1 = y + h < int16_t(HEIGHT) ? h : int16_t(HEIGHT) - y; // limit
  w1 -= x1 - x;
  h1 -= y1 - y;
  _writeCommand(0x00); // panel setting
  _writeData(0x3f);    // partial update LUT from registers
  if (_lutCustom)
  {
    _writeCommand(0x01); // power setting
    _writeData(_pw[0]);
    _writeData(_pw[1]);
    _writeData(_pw[2]);
    _writeData(_pw[3]);
  }
  _writeCommand(0x82); // vcom_DC setting
  _writeData (_lutCustom ? _vcomC : 0x2F);
  _writeCommand(0x50); // VCOM AND DATA INTERVAL SETTING
  _writeData(0x10);
  _writeData(0x07);
  _writeBwLut(0x20, lut_20_LUTC_partial, sizeof(lut_20_LUTC_partial));
  _writeBwLut(0x21, lut_21_LUTWW_partial, sizeof(lut_21_LUTWW_partial));
  _writeBwLut(0x22, lut_22_LUTKW_partial, sizeof(lut_22_LUTKW_partial));
  _writeBwLut(0x23, lut_23_LUTWK_partial, sizeof(lut_23_LUTWK_partial));
  _writeBwLut(0x24, lut_24_LUTKK_partial, sizeof(lut_24_LUTKK_partial));
  _writeBwLut(0x25, lut_25_LUTBD_partial, sizeof(lut_25_LUTBD_partial));
  _PowerOn();
  _writeCommand(0x91); // partial in
  _setPartialRamArea(x1, y1, w1, h1);
  _writeCommand(0x12); //display refresh
  _waitWhileBusy("refresh_bw", full_refresh_time);
  _writeCommand(0x92); // partial out
  _PowerOff();         // 帧后必须断电：否则下一帧写图像/LUT 时高压仍在，偶发 BUSY 不释放
}

// ---------------------------------------------------------------------------
// 三色 OTP 波形 + 局部窗口。顺序严格照厂商 refresh_bw 的做法：
// PSR -> CDI -> PowerOn -> PTIN(0x91) -> PTL(0x90) -> DRF(0x12) -> PTOUT(0x92) -> POF
// （驱动的 refresh(x,y,w,h) 是在 PTIN 之后才写 PSR，可能把窗口状态冲掉）
// 现在的 refresh(x,y,w,h) 走 _Update_Part()，PSR/PON 在 0x91 之后；这里改到之前。
// ---------------------------------------------------------------------------
void GxEPD2_750c_GDEW075Z08::refresh_3c_partial(int16_t x, int16_t y, int16_t w, int16_t h)
{
  int16_t x1 = x < 0 ? 0 : x;
  int16_t y1 = y < 0 ? 0 : y;
  int16_t w1 = x1 + w > int16_t(WIDTH) ? int16_t(WIDTH) - x1 : w;
  int16_t h1 = y1 + h > int16_t(HEIGHT) ? int16_t(HEIGHT) - y1 : h;
  if ((w1 <= 0) || (h1 <= 0)) return;

  _writeCommand(0x00); _writeData(0x0f);   // BWROTP：黑白红 + 出厂 OTP 波形
  _writeCommand(0x50); _writeData(0x13); _writeData(0x07);

  _PowerOn();
  _writeCommand(0x91);                     // partial in：必须先于 PSR 之后的窗口设置
  _setPartialRamArea(x1, y1, w1, h1);
  _writeCommand(0x12);                     // DRF
  _waitWhileBusy("refresh_3c_partial", full_refresh_time * 2);
  _writeCommand(0x92);                     // partial out
  _PowerOff();
}

uint8_t GxEPD2_750c_GDEW075Z08::_bwMul = 1;
uint8_t GxEPD2_750c_GDEW075Z08::_bwMulW = 1;
uint8_t GxEPD2_750c_GDEW075Z08::_bwTab[6] = {1, 1, 1, 1, 1, 1};

void GxEPD2_750c_GDEW075Z08::setBwFramesWhite(uint8_t mul)
{
  _bwMulW = (mul == 0) ? 1 : mul;
}

void GxEPD2_750c_GDEW075Z08::setBwTab(uint8_t idx, uint8_t mul)
{
  if (idx < 6) _bwTab[idx] = (mul == 0) ? 1 : mul;
}

void GxEPD2_750c_GDEW075Z08::setBwFrames(uint8_t mul)
{
  _bwMul = (mul == 0) ? 1 : mul;
}

void GxEPD2_750c_GDEW075Z08::setCustomBwLut(const uint8_t* lut, uint8_t vgh, uint8_t vgl, uint8_t vdh, uint8_t vdl, uint8_t vcom)
{
  for (uint16_t i = 0; i < 252; i++) _lutRam[i] = lut[i];
  _pw[0] = vgh; _pw[1] = vgl; _pw[2] = vdh; _pw[3] = vdl;
  _vcomC = vcom;
  _lutCustom = true;
}

void GxEPD2_750c_GDEW075Z08::clearCustomLut()
{
  _lutCustom = false;
}

void GxEPD2_750c_GDEW075Z08::_writeBwLut(uint8_t command, const unsigned char* lut, uint8_t size)
{
  _writeCommand(command);
  uint8_t tabIdx = (uint8_t)((command >= 0x20 && command <= 0x25) ? (command - 0x20) : 0);
  for (uint8_t i = 0; i < 7; i++)
  {
    for (uint8_t j = 0; j < 6; j++)
    {
      uint8_t v = 0;
      uint8_t idx = (uint8_t)(i * 6 + j);
      if (_lutCustom)
      {
        v = _lutRam[(uint16_t)tabIdx * 42 + idx];
      }
      else if (idx < size)
      {
        v = pgm_read_byte(&lut[idx]);
      }
      if (j == 5)
      {
        uint16_t calc = (uint16_t)v * _bwMul * ((command == 0x22) ? _bwMulW : 1) * _bwTab[tabIdx];
        v = (calc > 63) ? 63 : (uint8_t)calc;
      }
      _writeData(v);
    }
  }
}

void GxEPD2_750c_GDEW075Z08::refresh_bw_full(uint8_t setting)
{
  _writeCommand(0x00); // panel setting
  _writeData(setting);
  if (_lutCustom)      // REG=1 时寄存器里的表和电压才会生效（F2/F3 档）
  {
    _writeCommand(0x01);
    _writeData(_pw[0]); _writeData(_pw[1]); _writeData(_pw[2]); _writeData(_pw[3]);
    _writeCommand(0x82); _writeData(_vcomC);
    _writeBwLut(0x20, NULL, 0); _writeBwLut(0x21, NULL, 0); _writeBwLut(0x22, NULL, 0);
    _writeBwLut(0x23, NULL, 0); _writeBwLut(0x24, NULL, 0); _writeBwLut(0x25, NULL, 0);
  }
  _writeCommand(0x50);
  _writeData(0x13);
  _writeData(0x07);
  _PowerOn();
  _writeCommand(0x12);
  _waitWhileBusy("refresh_bw_full", full_refresh_time);
  _PowerOff();
}

// ---------------------------------------------------------------------------
// KW 模式四态刷新（按 GDEY075Z08 规格书条款）
//   psr   PSR(0x00)：KW + 寄存器 LUT = 0x3F（p19）
//   cdi   CDI(0x50) 第一字节：BDZ(5)/BDV[1:0](4:3)/N2OCP(2)/DDX[1:0](1:0)（p29-30）
//   kwopt KWOPT(0x2B) 第一字节：ATRED(1)/NORED(0)（p27）
//   kwe   KWE[9:0]：每 bit 使能一个 state，bit0=state-1（p27）
//   vdhr  VDHR 电压码（PWR 第 5 字节，文档默认 0x03=3.0V）
//   invert true = 数据 1 表示白（GxEPD2 平面约定）
// 平面：0x10 = OLD，0x13 = NEW（KW 模式，p22/p23）
// ---------------------------------------------------------------------------
void GxEPD2_750c_GDEW075Z08::refresh_kw(uint8_t psr, uint8_t cdi, int16_t kwopt, uint16_t kwe, int16_t vdhr, bool invert,
                                        const uint8_t* planeOld, const uint8_t* planeNew)
{
  writeImageToCurrent(planeOld, 0, 0, WIDTH, HEIGHT, invert);   // 0x10 = OLD
  writeImageToPrevious(planeNew, 0, 0, WIDTH, HEIGHT, invert);  // 0x13 = NEW

  bool saved = _lutCustom;
  // 不强制寄存器表：_lutCustom=false 时走驱动内置 PROGMEM 表（用于诊断“表内容 vs 命令流”）

  _writeCommand(0x00); _writeData(psr);
  _writeCommand(0x01);               // PWR：vdhr>=0 时发 5 字节，否则 4 字节（对齐老代码）
  _writeData(_pw[0]); _writeData(_pw[1]); _writeData(_pw[2]); _writeData(_pw[3]);
  if (vdhr >= 0) _writeData((uint8_t)vdhr);
  _writeCommand(0x82); _writeData(_vcomC);
  if (kwopt >= 0)                    // KWOPT 可选：<0 表示不下发（对齐文档默认 0x00）
  {
    _writeCommand(0x2B);
    _writeData((uint8_t)kwopt);
    _writeData((uint8_t)((kwe >> 8) & 0x03));
    _writeData((uint8_t)(kwe & 0xFF));
  }
  _writeCommand(0x50); _writeData(cdi); _writeData(0x07);
  _writeBwLut(0x20, NULL, 0);
  _writeBwLut(0x21, NULL, 0);
  _writeBwLut(0x22, NULL, 0);
  _writeBwLut(0x23, NULL, 0);
  _writeBwLut(0x24, NULL, 0);
  _writeBwLut(0x25, NULL, 0);

  _PowerOn();
  _writeCommand(0x91);                          // partial in（与 refresh_bw 对齐）
  _setPartialRamArea(0, 0, WIDTH, HEIGHT);
  _writeCommand(0x12);
  _waitWhileBusy("refresh_kw", full_refresh_time);
  _writeCommand(0x92);                          // partial out
  _PowerOff();
  _lutCustom = saved;
}

// ---------------------------------------------------------------------------
// 4 灰阶波形：取自 GxEPD2_4G / GDEW075T7（GxEPD2_750_T7.cpp），
// 行格式 (l0<<6)|(l1<<4)|(l2<<2)|l3, t0, t1, t2, t3, r
// 电平：00=GND 01=VDH 10=VDL 11=VDHR
// T1=10, T2=20, R2=2 (原库用 R2=1，这里取 2 减少残影)
// 状态由 (0x10 DTM1 位, 0x13 DTM2 位) 决定：
//   (0,0)=白 0x21  (1,0)=深灰 0x22  (0,1)=浅灰 0x23  (1,1)=黑 0x24
// ---------------------------------------------------------------------------
#define G4T1 10
#define G4T2 20
#define G4R2 2
#define G4T31 20
#define G4T32 10
#define G4Z6 0, 0, 0, 0, 0, 0

static const unsigned char l4_20_vcom[] PROGMEM = {
  0x00, G4T1, 0, 0, 0, 1,
  0x60, G4T2, G4T2, 0, 0, G4R2,
  0x00, G4T31, 0, 0, 0, 1,
  0x00, 19, 10, 1, 0, 1,
};
static const unsigned char l4_21_white[] PROGMEM = {
  0x40, G4T1, 0, 0, 0, 1,
  0x90, G4T2, G4T2, 0, 0, G4R2,
  0x10, G4T31, G4T32, 0, 0, 1,
  0xA0, 19, 1, 0, 0, 1,
};
static const unsigned char l4_22_dgrey[] PROGMEM = {
  0x40, G4T1, 0, 0, 0, 1,
  0x90, G4T2, G4T2, 0, 0, G4R2,
  0x00, G4T31, G4T32, 0, 0, 1,
  0x99, 12, 1, 3, 4, 1,
};
static const unsigned char l4_23_lgrey[] PROGMEM = {
  0x40, G4T1, 0, 0, 0, 1,
  0x90, G4T2, G4T2, 0, 0, G4R2,
  0x00, G4T31, G4T32, 0, 0, 1,
  0x99, 11, 4, 4, 1, 1,
};
static const unsigned char l4_24_black[] PROGMEM = {
  0x80, G4T1, 0, 0, 0, 1,
  0x90, G4T2, G4T2, 0, 0, G4R2,
  0x08, G4T31, G4T32, 0, 0, 1,
  0x50, 19, 1, 0, 0, 1,
};
static const unsigned char l4_25_bd[] PROGMEM = {
  0x40, G4T1, 0, 0, 0, 1,
  0x90, G4T2, G4T2, 0, 0, G4R2,
  0x10, G4T31, G4T32, 0, 0, 1,
  0xA0, 19, 1, 0, 0, 1,
};

void GxEPD2_750c_GDEW075Z08::refresh_gray4(const uint8_t* planeOld, const uint8_t* planeNew)
{
  _lutCustom = false;                 // 用 PROGMEM 里的 4 灰表
  _bwMul = 1; _bwMulW = 1;
  for (uint8_t i = 0; i < 6; i++) _bwTab[i] = 1;

  writeImageToCurrent(planeOld, 0, 0, WIDTH, HEIGHT, true);   // DTM1 = 0x10
  writeImageToPrevious(planeNew, 0, 0, WIDTH, HEIGHT, true);  // DTM2 = 0x13

  _writeCommand(0x00); _writeData(0x3F);            // 外部 LUT
  _writeCommand(0x01);                              // 电源（5 字节，含 VDHR）
  _writeData(0x17); _writeData(0x17); _writeData(0x3F); _writeData(0x3F); _writeData(0x11);
  _writeCommand(0x82); _writeData(0x2F);            // VCOM
  _writeCommand(0x50); _writeData(0x00); _writeData(0x07);

  _writeBwLut(0x20, l4_20_vcom, 42);
  _writeBwLut(0x21, l4_21_white, 42);
  _writeBwLut(0x22, l4_22_dgrey, 42);
  _writeBwLut(0x23, l4_23_lgrey, 42);
  _writeBwLut(0x24, l4_24_black, 42);
  _writeBwLut(0x25, l4_25_bd, 42);

  _PowerOn();
  _writeCommand(0x12);
  _waitWhileBusy("refresh_gray4", full_refresh_time);
  _PowerOff();
}




// ---------------------------------------------------------------------------
// 加权灰阶推进：一遍只推 frames 帧、不断电，多遍累积（照 10.2" BWR/SSD1677 的 8/4/2/1 思路）
// 表：0x21=(0,0) 不驱动；0x23=(0,1) 不驱动；0x22=(1,0)、0x24=(1,1) = A 通道 VDL 推 frames 帧
// ---------------------------------------------------------------------------
bool GxEPD2_750c_GDEW075Z08::_gsOn = false;

void GxEPD2_750c_GDEW075Z08::grayStep(const uint8_t* plane, uint8_t frames)
{
  if (frames == 0) frames = 1;
  _bwMul = 1; _bwMulW = 1;
  for (uint8_t i = 0; i < 6; i++) _bwTab[i] = 1;

  memset(_lutRam, 0, 252);
  uint8_t drive[2] = {2, 4};                 // 0x22、0x24
  for (uint8_t i = 0; i < 2; i++)
  {
    uint8_t off = drive[i] * 42;
    _lutRam[off + 0] = 0x80;                 // A = VDL（推黑）
    _lutRam[off + 1] = frames;               // TP
    _lutRam[off + 5] = 1;                    // RP
  }
  _lutCustom = true;

  writeImageToCurrent(plane, 0, 0, WIDTH, HEIGHT, true);
  writeImageToPrevious(plane, 0, 0, WIDTH, HEIGHT, true);

  _writeCommand(0x00); _writeData(0x3F);
  _writeCommand(0x01);
  _writeData(0x17); _writeData(0x17); _writeData(0x3F); _writeData(0x3F); _writeData(0x11);
  _writeCommand(0x82); _writeData(0x2F);
  _writeCommand(0x50); _writeData(0x00); _writeData(0x07);

  _writeBwLut(0x20, NULL, 0);
  _writeBwLut(0x21, NULL, 0);
  _writeBwLut(0x22, NULL, 0);
  _writeBwLut(0x23, NULL, 0);
  _writeBwLut(0x24, NULL, 0);
  _writeBwLut(0x25, NULL, 0);

  if (!_gsOn)
  {
    _PowerOn();
    _gsOn = true;
  }
  _writeCommand(0x12);
  _waitWhileBusy("gray step", full_refresh_time);
}

void GxEPD2_750c_GDEW075Z08::grayStepEnd()
{
  _PowerOff();
  _gsOn = false;
  _lutCustom = false;
}

void GxEPD2_750c_GDEW075Z08::setTempRegister(uint8_t t){
  _writeCommand(0x18); // temperature sensor control
  _writeData(0x48); // 用寄存器里的温度值，而不是片内传感器
  _writeCommand(0x1A); // temperature sensor write
  _writeData(t);
}


uint8_t GxEPD2_750c_GDEW075Z08::_lutRam[252] = {0};
bool GxEPD2_750c_GDEW075Z08::_lutCustom = false;
uint8_t GxEPD2_750c_GDEW075Z08::_pw[4] = {0x07, 0x07, 0x3F, 0x3F};
uint8_t GxEPD2_750c_GDEW075Z08::_vcomC = 0x2F;
