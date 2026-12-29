[CmdletBinding()]
param(
    [string]$ArduinoJson = (Join-Path $HOME 'Documents/Arduino/libraries/ArduinoJson/src')
)
$ErrorActionPreference = 'Stop'
Push-Location -LiteralPath $PSScriptRoot
try {
    & node tools/pack-web.mjs --check
    if ($LASTEXITCODE -ne 0) { throw 'Stale or invalid compressed console.' }
    if (-not (Test-Path -LiteralPath (Join-Path $ArduinoJson 'ArduinoJson.h'))) {
        throw 'ArduinoJson 7 headers missing. Specify their src directory with -ArduinoJson.'
    }
    New-Item -ItemType Directory -Force -Path '.test' | Out-Null
    & g++ -std=c++17 -O2 -Wall -Wextra -Werror -pedantic -finput-charset=UTF-8 "-I$ArduinoJson" -Itests/fake -IGDEY075Z08_Standalone tests/core.cpp -o .test/core.exe
    if ($LASTEXITCODE -ne 0) { throw 'Host compilation failed.' }
    & ./.test/core.exe
    if ($LASTEXITCODE -ne 0) { throw 'Firmware tests failed.' }
    # Exercise the firmware functions themselves with fake time and peripherals, without maintaining a second scheduler.
    $ino = [IO.File]::ReadAllText((Join-Path $PSScriptRoot 'GDEY075Z08_Standalone/GDEY075Z08_Standalone.ino'))
    $web = [IO.File]::ReadAllText((Join-Path $PSScriptRoot 'GDEY075Z08_Standalone/web75.h'))
    $sd = [IO.File]::ReadAllText((Join-Path $PSScriptRoot 'GDEY075Z08_Standalone/sd75.h'))
    $textReader = [regex]::Match($sd, '(?ms)^static bool sdReadText\(.*?^}').Value
    $thumbCache = [regex]::Match($web, '(?ms)^static constexpr int THC_N .*?(?=^static void handleThumb\()').Value
    if (-not $textReader -or -not $thumbCache) { throw 'Missing SD read or cache functions.' }
    Set-Content -LiteralPath '.test/sdpaths.inc' -Encoding UTF8 -Value @($textReader, $thumbCache)
    & g++ -std=c++17 -O2 -Wall -Wextra -Werror -pedantic -finput-charset=UTF-8 -Itests/fake -IGDEY075Z08_Standalone -I.test tests/sdpaths.cpp -o .test/sdpaths.exe
    if ($LASTEXITCODE -ne 0) { throw 'SD read and cache test compilation failed.' }
    & ./.test/sdpaths.exe
    if ($LASTEXITCODE -ne 0) { throw 'SD read or cache tests failed.' }
    $commands = [regex]::Match($web, '(?ms)^enum class Action .*?^};').Value
    if (-not $commands) { throw 'Missing WebCommand definition.' }
    $dispatch = foreach ($name in 'webApplyPending','imgDue','frameHold','holdImage','stayInfoPage','appLoop') {
        $pattern = '(?ms)^static (?:void|bool) ' + $name + '\([^\r\n]*\)\s*\{.*?^}'
        $body = [regex]::Match(($ino + "`n" + $web), $pattern).Value
        if (-not $body) { throw "Missing scheduler function: $name" }
        $body
    }
    Set-Content -LiteralPath '.test/commands.inc' -Encoding UTF8 -Value $commands
    Set-Content -LiteralPath '.test/scheduler.inc' -Encoding UTF8 -Value $dispatch
    # Test the real connection and timeout paths against a fake radio and clock.
    $wifi = [IO.File]::ReadAllText((Join-Path $PSScriptRoot 'GDEY075Z08_Standalone/wifi75.h'))
    $portal = [IO.File]::ReadAllText((Join-Path $PSScriptRoot 'GDEY075Z08_Standalone/provision75.h'))
    Set-Content -LiteralPath '.test/wifi.inc' -Encoding UTF8 -Value $wifi.Substring($wifi.IndexOf('enum class WifiStep'))
    Set-Content -LiteralPath '.test/portal.inc' -Encoding UTF8 -Value $portal.Substring($portal.IndexOf('static void wifiShowAddress('))
    & g++ -std=c++20 -O2 -Wall -Wextra -Werror -pedantic -finput-charset=UTF-8 -IGDEY075Z08_Standalone -I.test tests/schedule.cpp -o .test/schedule.exe
    if ($LASTEXITCODE -ne 0) { throw 'Scheduler compilation failed.' }
    & ./.test/schedule.exe
    if ($LASTEXITCODE -ne 0) { throw 'Scheduler tests failed.' }
    # Exercise market parsing and failure recovery against deterministic, offline data.
    $net = [IO.File]::ReadAllText((Join-Path $PSScriptRoot 'GDEY075Z08_Standalone/net75.h'))
    $ft = [IO.File]::ReadAllText((Join-Path $PSScriptRoot 'GDEY075Z08_Standalone/ft75.cpp'))
    $http = [regex]::Match($net, '(?ms)^static uint32_t gNetDeadline.*?^static bool httpGet\(.*?^}').Value
    if (-not $http) { throw 'Missing network budget or HTTP request function.' }
    Set-Content -LiteralPath '.test/http.inc' -Encoding UTF8 -Value $http
    $market = $net.Substring($net.IndexOf('enum { TS_IDX'))
    $font = [regex]::Match($ft, '(?ms)^bool ftReady\(\).*?^bool ftInit\(\).*?^}').Value
    $svc = [regex]::Match($ino, '(?ms)^static inline void svcTick\(\).*?^}').Value
    if (-not $font -or -not $svc) { throw 'Missing font or app service functions.' }
    Set-Content -LiteralPath '.test/market.inc' -Encoding UTF8 -Value $market
    Set-Content -LiteralPath '.test/font.inc' -Encoding UTF8 -Value $font
    Set-Content -LiteralPath '.test/svc.inc' -Encoding UTF8 -Value $svc
    & g++ -std=c++17 -O2 -Wall -Wextra -Werror -pedantic -finput-charset=UTF-8 "-I$ArduinoJson" -IGDEY075Z08_Standalone -I.test tests/repair.cpp -o .test/repair.exe
    if ($LASTEXITCODE -ne 0) { throw 'Recovery test compilation failed.' }
    & ./.test/repair.exe
    if ($LASTEXITCODE -ne 0) { throw 'Recovery tests failed.' }
    & g++ -std=c++17 -O2 -Wall -Wextra -Werror -pedantic -finput-charset=UTF-8 -IGDEY075Z08_Standalone tests/calendar.cpp -o .test/calendar.exe
    if ($LASTEXITCODE -ne 0) { throw 'Calendar compilation failed.' }
    & node tests/assets.mjs
    if ($LASTEXITCODE -ne 0) { throw 'Asset verification failed.' }
    & node tests/console.mjs
    if ($LASTEXITCODE -ne 0) { throw 'Console tests failed.' }
    & node tests/check-sd.mjs
    if ($LASTEXITCODE -ne 0) { throw 'Read-only SD check tests failed.' }
}
finally { Pop-Location }
