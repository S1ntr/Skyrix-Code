# Dev loop: builds, starts the app, and on every saved change in src/, design/, skills/
# or CMakeLists.txt closes it, rebuilds and starts it again. Ctrl+C ends the loop.
# Usage: tools\dev-watch.ps1 [-Demo]   (-Demo: separate demo.db with sample data)
param([switch]$Demo)
$root = Split-Path -Parent $PSScriptRoot
Set-Location $root
$env:PATH = "C:\Qt\6.8.3\msvc2022_64\bin;$env:PATH"
$exe = Join-Path $root "build\dev\SkyrixCode.exe"
$appArgs = @()
if ($Demo) { $appArgs = @("--settings-file", ('"' + (Join-Path $root "build\dev\dev-watch.ini") + '"'), "--demo-usage") }
$watched = @("src", "design", "skills", "tests") | ForEach-Object { Join-Path $root $_ }

function Get-Stamp {
    $files = Get-ChildItem -Path $watched -Recurse -File -ErrorAction SilentlyContinue
    $files += Get-Item (Join-Path $root "CMakeLists.txt")
    ($files | Measure-Object -Property LastWriteTimeUtc -Maximum).Maximum.Ticks.ToString() + ":" + $files.Count
}
function Start-App {
    # Start-Process refuses an empty argument list.
    if ($appArgs.Count -gt 0) { Start-Process $exe -ArgumentList $appArgs } else { Start-Process $exe }
}
function Stop-App {
    Get-Process SkyrixCode -ErrorAction SilentlyContinue | Stop-Process -Force
    try { Wait-Process -Name SkyrixCode -Timeout 15 -ErrorAction Stop } catch {}
}
function Build-App([bool]$configure) {
    if ($configure) { cmd /c "tools\win-dev.cmd cmake --preset local" | Select-Object -Last 2 }
    cmd /c "tools\win-dev.cmd cmake --build --preset local 2>&1" | Where-Object { $_ -match "error|FAILED|^\[\d+/\d+\] Linking" }
    return $LASTEXITCODE -eq 0
}

$stamp = Get-Stamp
$count = $stamp.Split(":")[1]
Write-Host "Building..." -ForegroundColor Cyan
if (Build-App $false) { Start-App } else { Write-Host "Build failed, waiting for a change." -ForegroundColor Red }
Write-Host "Watching for changes (Ctrl+C to stop)." -ForegroundColor Cyan

while ($true) {
    Start-Sleep -Milliseconds 800
    $now = Get-Stamp
    if ($now -eq $stamp) { continue }
    # Wait until saving settles (editors and agents write several files).
    do { Start-Sleep -Milliseconds 600; $settled = Get-Stamp; $again = $settled -ne $now; $now = $settled } while ($again)
    $stamp = $now
    $newCount = $now.Split(":")[1]
    $configure = $newCount -ne $count # files added or removed: CMake must see them
    $count = $newCount
    Write-Host "$(Get-Date -Format HH:mm:ss) change, rebuilding..." -ForegroundColor Cyan
    Stop-App
    if (Build-App $configure) {
        Start-App
        Write-Host "Started." -ForegroundColor Green
    } else {
        Write-Host "Build failed, waiting for a change." -ForegroundColor Red
    }
}
