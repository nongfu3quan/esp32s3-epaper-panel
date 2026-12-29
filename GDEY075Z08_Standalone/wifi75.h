#pragma once
#include <WiFi.h>
#include <atomic>
#include "config75.h"

// Only appTask controls the radio. loopTask can queue one trial and observe it.
enum class WifiStep : uint8_t { Idle, Checking, Failed, Storage, Connected, Switching };
static std::atomic<WifiStep> wifiStep{WifiStep::Idle};
static std::atomic<bool> setupActive{false};
static bool setupRequested = false, setupStop = false;
static uint32_t wifiFailedAt = 0;  // appTask only

// Reserve the radio before either queuing credentials or changing AP mode.
// A request accepted at the timeout boundary must still be processed.
static bool wifiClaim(WifiStep target)
{
  auto from = wifiStep.load();
  if (from != WifiStep::Idle && from != WifiStep::Failed && from != WifiStep::Storage)
    return false;
  return wifiStep.compare_exchange_strong(from, target);
}

static bool wifiConfigured()
{
  return cfg.ssid[0] && (strcmp(cfg.ssid, "YOUR_SSID") || strcmp(cfg.pass, "YOUR_PASSWORD"));
}

static void wifiKick()
{
  WiFi.persistent(false);  // The SD config is authoritative, even after a failed trial.
  WiFi.mode(WIFI_STA);
  WiFi.setSleep(false);
  WiFi.setAutoReconnect(true);
  if (wifiConfigured()) WiFi.begin(cfg.ssid, cfg.pass);
}

static bool wifiWait(unsigned secs)
{
  const uint32_t start = millis();
  do {
    beat();
    if (WiFi.status() == WL_CONNECTED && WiFi.localIP() != IPAddress()) {
      Serial.printf("WiFi ok %s\n", WiFi.localIP().toString().c_str());
      return true;
    }
    delay(200);
  } while (uint32_t(millis() - start) < secs * 1000U);
  return false;
}

static bool wifiJoin(unsigned secs)
{
  if (WiFi.status() == WL_CONNECTED) return true;
  if (!wifiConfigured() || setupActive) return false;
  WiFi.begin(cfg.ssid, cfg.pass);
  return wifiWait(secs);
}

static void wifiRestore(WifiStep failure)
{
  WiFi.disconnect(false, false, 1000);
  if (!setupActive && wifiConfigured()) WiFi.begin(cfg.ssid, cfg.pass);
  WiFi.setAutoReconnect(!setupActive);
  wifiFailedAt = millis();
  wifiStep = failure;
}

static bool wifiTry(const char* ssid, const char* pass)
{
  if (!strcmp(cfg.ssid, ssid) && !strcmp(cfg.pass, pass) &&
      WiFi.status() == WL_CONNECTED && WiFi.localIP() != IPAddress() && WiFi.SSID() == ssid)
    return true;
  // Do not accept a stale GOT_IP event or a reconnect to the previous network.
  WiFi.setAutoReconnect(false);
  const bool stopped = WiFi.disconnect(false, false, 1500);
  if (stopped || WiFi.status() != WL_CONNECTED) {
    WiFi.begin(ssid, pass);
    if (wifiWait(18) && WiFi.SSID() == ssid) return true;
  }
  wifiRestore(WifiStep::Failed);
  return false;
}
