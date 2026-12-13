[CmdletBinding()]
param(
    [ValidateRange(1, 32)] [int]$Jobs = 5,
    [switch]$ExportOnly
)
$ErrorActionPreference = 'Stop'
$sketch = 'GDEY075Z08_Standalone'
$board = 'esp32:esp32:esp32s3:FlashSize=16M,PSRAM=opi,PartitionScheme=custom14'
$build = Join-Path $PSScriptRoot '.build'
$source = Join-Path $PSScriptRoot $sketch
$dest = Join-Path $PSScriptRoot 'firmware'
Push-Location -LiteralPath $PSScriptRoot
try {
    if ($ExportOnly) { & node tools/pack-web.mjs --check }
    else { & node tools/pack-web.mjs }
    if ($LASTEXITCODE -ne 0) { throw 'Console asset verification failed.' }
    if (-not $ExportOnly) {
        & arduino-cli compile --fqbn $board --build-path $build --jobs $Jobs --warnings default $source
        if ($LASTEXITCODE -ne 0) { throw 'ESP32-S3 build failed. Check the custom board and library requirements.' }
    }
    # Verify that the artifact really came from this source tree, including Arduino's generated #line prefix.
    $opts = Get-Content -LiteralPath (Join-Path $build 'build.options.json') -Raw | ConvertFrom-Json
    if ($opts.fqbn -ne $board -or $opts.sketchLocation -ne $source) { throw 'Unexpected board or source in build cache.' }
    $file = "$sketch.ino.bin"
    $app = Join-Path $build $file
    $meta = Get-Item -LiteralPath $app
    if ($meta.Length -le 0 -or $meta.Length -gt 0xE00000) { throw 'Invalid app size.' }
    $builtSource = Join-Path $build 'sketch'
    foreach ($item in Get-ChildItem -File -LiteralPath $source) {
        if ($item.Extension -notin '.h','.ino','.cpp') { continue }
        $builtName = $item.Name
        $skip = 1
        if ($item.Extension -eq '.ino') { $builtName += '.cpp.merged'; $skip = 2 }
        $original = [IO.File]::ReadAllText($item.FullName).Replace("`r",'').TrimEnd()
        $copy = [IO.File]::ReadAllLines((Join-Path $builtSource $builtName))
        $body = [string]::Join("`n", $copy[$skip..($copy.Length-1)]).TrimEnd()
        if ($original -cne $body) { throw "Stale compiled source: $builtName" }
    }
    if ((Test-Path -LiteralPath (Join-Path $builtSource 'secret75.h')) -ne (Test-Path -LiteralPath (Join-Path $source 'secret75.h'))) {
        throw 'Stale secret header in build directory.'
    }
    if ((Get-FileHash -LiteralPath (Join-Path $source 'partitions.csv')).Hash -ne (Get-FileHash -LiteralPath (Join-Path $build 'partitions.csv')).Hash) {
        throw 'Unexpected partition table.'
    }
    if (Test-Path -LiteralPath (Join-Path $source 'secret75.h')) {
        Write-Warning 'This build uses a local secret header. Keep artifacts private.'
    }
    New-Item -ItemType Directory -Force -Path $dest | Out-Null
    Copy-Item -LiteralPath $app -Destination $dest -Force
    $digest = (Get-FileHash -LiteralPath (Join-Path $dest $file) -Algorithm SHA256).Hash.ToLowerInvariant()
    if ($digest -ne (Get-FileHash -LiteralPath $app -Algorithm SHA256).Hash) { throw 'Artifact copy failed.' }
    Set-Content -LiteralPath (Join-Path $dest 'SHA256SUMS') -Value "$digest  $file" -Encoding Ascii
    Write-Output "Verified application ($($meta.Length) bytes), SHA256 $digest"
    Write-Output (Join-Path $dest $file)
}
finally { Pop-Location }
