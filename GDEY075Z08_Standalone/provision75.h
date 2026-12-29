#pragma once
#include <DNSServer.h>
#include <esp_random.h>
#include <qrcode.h>

// Printed only on the glass. Never publish an access key to /api/shot or logs.
// The QR code and the essential ASCII fields work without the SD font files.
static void setupField(int x, int y, const char* s, int scale = 5)
{
  static const char chars[] = "0123456789-.INKWEFYP";
  static const uint8_t rows[][7] = {
    {14,17,19,21,25,17,14},{4,12,4,4,4,4,14},{14,17,1,2,4,8,31},
    {30,1,1,14,1,1,30},{2,6,10,18,31,2,2},{31,16,16,30,1,1,30},
    {6,8,16,30,17,17,14},{31,1,2,4,8,8,8},{14,17,17,14,17,17,14},
    {14,17,17,15,1,2,12},{0,0,0,31,0,0,0},{0,0,0,0,0,6,6},
    {14,4,4,4,4,4,14},{17,25,25,21,19,19,17},{17,18,20,24,20,18,17},
    {17,17,17,21,21,21,10},{31,16,16,30,16,16,31},{31,16,16,30,16,16,16},
    {17,17,10,4,4,4,4},{30,17,17,30,16,16,16}
  };
  for (; *s; ++s, x += scale * 6) {
    const char* p = strchr(chars, *s);
    if (!p) continue;
    for (int row = 0; row < 7; ++row)
      for (int col = 0; col < 5; ++col)
        if (rows[p - chars][row] & (16 >> col))
          fillRect(x + col * scale, y + row * scale, scale, scale, CB);
  }
}

static void setupQr(esp_qrcode_handle_t qr)
{
  const int n = esp_qrcode_get_size(qr);
  const int scale = 324 / (n + 8);
  const int half = n * scale / 2;
  for (int y = 0; y < n; ++y)
    for (int x = 0; x < n; ++x)
      if (esp_qrcode_get_module(qr, x, y))
        fillRect(603 - half + scale * x, 222 - half + scale * y, scale, scale, CB);
}

static void setupCard(const char* name, const char* key)
{
  gLedPaused = true;
  panelWipeWhite();
  beat();
  if (ftReady()) {
    drawText(44, 32, "扫码连接墨屏热点", F30B, CB);
    drawText(44, 106, "热点名称", F20, CB);
    drawText(44, 206, "临时密码", F20, CB);
    drawText(44, 306, "连接后在浏览器打开", F20, CB);
    drawText(44, 421, "选择 2.4 GHz 网络完成配网。热点开放 3 分钟，超时后继续离线显示。", F20, CB);
  } else {
    setupField(44, 106, "WIFI", 3);
    setupField(44, 206, "KEY", 3);
    setupField(44, 306, "IP", 3);
  }
  setupField(44, 149, name);
  setupField(44, 249, key);
  setupField(44, 349, WiFi.softAPIP().toString().c_str());
  hLine(44, 756, 397, CB);
  char code[80];
  snprintf(code, sizeof(code), "WIFI:T:WPA;S:%s;P:%s;;", name, key);
  esp_qrcode_config_t qr{setupQr, 5, ESP_QRCODE_ECC_MED};
  if (esp_qrcode_generate(&qr, code) != ESP_OK) Serial.println("setup: use manual key");
  panelShowBW();
  gLedPaused = false;
  beat();
}

static void wifiShowAddress(bool restart)
{
  // The browser may be on a different network after the switch.
  gDrawing = true;
  gLedPaused = true;
  panelWipeWhite();
  const String ip = WiFi.localIP().toString();
  if (ftReady()) {
    drawText(400, 134, "配网成功", F30B, CB, 1);
    drawText(400, 284, "连接同一网络后，用浏览器打开上面的网址", F22, CB, 1);
    drawText(400, 324, restart ? "墨屏稍后将自动重启" : "墨屏稍后将恢复显示", F20, CB, 1);
  }
  setupField(400 - 18 * ip.length(), 211, ip.c_str(), 6);
  panelShowBW();
  beat();
  delay(15000);
  gLedPaused = false;
}

// Offer setup once per outage. Avoid flashing the display for a brief router
// restart, and return to offline operation even if nobody is there to pair.
static void wifiPortalTick()
{
  static uint32_t lastOnline = 0;
  static bool offered = false, retryAp = false;
  const bool manual = setupRequested;
  if (!manual) {
    if (WiFi.status() == WL_CONNECTED) {
      lastOnline = millis();
      offered = false;
      return;
    }
    if (offered || ((wifiConfigured() || retryAp) && uint32_t(millis() - lastOnline) < 60000U)) return;
  }
  if (!wifiClaim(WifiStep::Switching)) return;
  setupRequested = setupStop = false;
  WiFi.setAutoReconnect(false);
  WiFi.disconnect(false, false, 1000);
  char name[16], key[13];
  snprintf(name, sizeof(name), "INK-%04u", (unsigned)((ESP.getEfuseMac() >> 32) % 10000));
  esp_fill_random(key, sizeof(key) - 1);
  for (size_t i = 0; i < sizeof(key) - 1; ++i) key[i] = '0' + uint8_t(key[i]) % 10;
  key[sizeof(key) - 1] = 0;
  setupActive = true;
  if (WiFi.softAP(name, key, 1, 0, 2)) {
    wifiStep = WifiStep::Idle;
    offered = true;
    retryAp = false;
    DNSServer dns;
    const bool captive = dns.start(53, "*", WiFi.softAPIP());
    Serial.printf("setup: AP ready %s dns=%d\n", WiFi.softAPIP().toString().c_str(), captive);
    dropPrefetch();
    gDrawing = true;
    setupCard(name, key);
    const uint32_t start = millis();
    uint32_t retry = start;
    for (;;) {
      beat();
      pollSerial();
      webApplyPending();
      const auto step = wifiStep.load();
      if (step == WifiStep::Connected) {
        // Existing credentials connected. No SD write or reboot is required.
        wifiShowAddress(false);
        break;
      }
      const uint32_t now = millis();
      // Let a late failure reach the phone and give the user time to retry.
      const bool grace = (step == WifiStep::Failed || step == WifiStep::Storage) &&
                         uint32_t(now - wifiFailedAt) < 30000U;
      const bool expire = !grace && (uint32_t(now - start) >= 180000U || WiFi.status() == WL_CONNECTED);
      if ((setupStop || expire) && wifiClaim(WifiStep::Switching)) break;
      if (!manual && !grace && wifiConfigured() && !WiFi.softAPgetStationNum() &&
          step != WifiStep::Checking && uint32_t(now - retry) >= 30000U) {
        retry = now;
        WiFi.begin(cfg.ssid, cfg.pass);
      }
      delay(100);
    }
    dns.stop();
    gDrawing = false;
    if (!gCmd.pending()) {
      if (modeFrame() && gImgLast.length()) gCmd.askJump(PAGE_COUNT, gImgLast.c_str());
      else gCmd.askRedraw();
    }
  } else {
    retryAp = true;
    Serial.println("setup: AP unavailable");
    lastOnline = millis();
  }
  WiFi.enableAP(false);
  setupActive = false;
  WiFi.setAutoReconnect(true);
  if (WiFi.status() != WL_CONNECTED && wifiConfigured()) WiFi.begin(cfg.ssid, cfg.pass);
  wifiStep = WifiStep::Idle;
  Serial.println("setup: AP stopped");
  beat();
}
