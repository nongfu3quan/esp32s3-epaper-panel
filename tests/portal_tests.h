#pragma once
// The scheduler test has just persisted "guest". Exercise the same command
// consumer from inside the real captive portal, including millis() wrap.
static void portalTests()
{
  wifiStep=WifiStep::Idle;
  const int writes=saves,resets=reboots;
  auto submit=[](const char* password){
    assert(setupActive && WiFi.ap);
    assert(wifiClaim(WifiStep::Checking));
    assert(!wifiClaim(WifiStep::Switching) && !wifiClaim(WifiStep::Checking));
    WebCommand trial{Action::Wifi};
    strcpy(trial.text,"guest");
    strcpy(trial.extra,password);
    queue.push_back(trial);
  };
  for(uint32_t lag:{1400U,4200U,17000U}){
    nowMs=UINT32_MAX-1000;
    WiFi.lag=lag;
    const int before=addresses;
    gCmd={};
    setupRequested=true;
    atPortal=[&]{submit("example");};
    wifiPortalTick();
    assert(addresses==before+1 && address=="192.168.1.75");
    assert(uint32_t(millis()-opened)>=lag+15000);
    assert(!WiFi.ap && !setupActive && !gDrawing && !gLedPaused && WiFi.autoReconnect);
    assert(wifiStep==WifiStep::Idle && WiFi.status()==WL_CONNECTED && gCmd.redraw);
    assert(saves==writes && reboots==resets);
  }

  // Submit one second before expiry. The failure must stay observable to a
  // polling phone, and the phone must be able to submit again without reboot.
  WiFi.lag=1400;
  for(bool diskFailure:{false,true}){
    nowMs=UINT32_MAX-184000;
    setupRequested=true;
    saveOk=!diskFailure;
    unsigned trials=0;
    atPortal=[&]{
      if(!trials && uint32_t(millis()-opened)>=179000){
        submit(diskFailure?"different":"wrong-password");
        ++trials;
      }else if(trials==1 && uint32_t(millis()-wifiFailedAt)>=29000){
        assert(wifiStep==(diskFailure?WifiStep::Storage:WifiStep::Failed));
        assert(!strcmp(cfg.ssid,"guest") && !strcmp(cfg.pass,"example"));
        submit("example");
        ++trials;
      }
    };
    const int before=addresses;
    wifiPortalTick();
    assert(trials==2 && addresses==before+1 && reboots==resets);
    assert(saves==writes+int(diskFailure) && !WiFi.ap);
    saveOk=true;
  }

  // A short outage does not flash the panel. A long one gets a single window.
  atPortal={};
  wifiPortalTick(); // online
  const auto previous=WiFi.starts;
  WiFi.router=false;
  WiFi.disconnect(false,false,0);
  nowMs+=59999;
  wifiPortalTick();
  assert(WiFi.starts==previous);
  ++nowMs;
  wifiPortalTick();
  assert(WiFi.starts==previous+1 && uint32_t(millis()-opened)==180000);
  nowMs+=600000;
  wifiPortalTick();
  assert(WiFi.starts==previous+1 && !setupActive && !WiFi.ap);
  setupRequested=true;
  atPortal=[]{setupStop=true;};
  wifiPortalTick();
  assert(WiFi.starts==previous+2 && uint32_t(millis()-opened)<500);
  assert(!WiFi.ap && WiFi.autoReconnect && reboots==resets);
  atPortal={};
  std::cout<<"PASS: portal retry after late failure, unchanged Wi-Fi shows IP without write/reboot, timeout and stop\n";
}
