# Dev mode: build, run, and on every save in src/ design/ assets/ rebuild + restart the app.
# Usage (PowerShell, from repo root):  .\tools\dev.ps1      Stop: Ctrl+C
$root = Split-Path -Parent $PSScriptRoot
Set-Location $root
$env:PATH = "C:\Qt\6.8.3\msvc2022_64\bin;$env:PATH"
$exe = Join-Path $root "build\dev\SkyrixCode.exe"
$app = $null

function Invoke-DevBuild {
    Write-Host "`n[dev] building..." -ForegroundColor Cyan
    cmd /c "tools\win-dev.cmd cmake --build --preset local" | Select-String -Pattern "error|FAILED|warning C" | ForEach-Object { $_.Line }
    return $LASTEXITCODE -eq 0
}
function Restart-DevApp {
    if ($script:app -and -not $script:app.HasExited) { $script:app.Kill(); $script:app.WaitForExit() }
    $script:app = Start-Process $exe -PassThru
    Write-Host "[dev] running (pid $($script:app.Id)) - edit files, app restarts on save" -ForegroundColor Green
}

if (-not (Test-Path "build\dev\build.ninja")) { cmd /c "tools\win-dev.cmd cmake --preset local" }
if (Invoke-DevBuild) { Restart-DevApp } else { Write-Host "[dev] build failed" -ForegroundColor Red }

$watchers = foreach ($dir in "src", "design", "assets") {
    $w = New-Object IO.FileSystemWatcher (Join-Path $root $dir), "*.*"
    $w.IncludeSubdirectories = $true
    $w.EnableRaisingEvents = $true
    $w
}
try {
    while ($true) {
        $changed = $false
        foreach ($w in $watchers) { if ($w.WaitForChanged([IO.WatcherChangeTypes]::All, 200).TimedOut -eq $false) { $changed = $true } }
        if ($changed) {
            Start-Sleep -Milliseconds 300   # debounce editor multi-writes
            if (Invoke-DevBuild) { Restart-DevApp } else { Write-Host "[dev] build failed, keeping old app" -ForegroundColor Red }
        }
    }
} finally {
    if ($app -and -not $app.HasExited) { $app.Kill() }
    $watchers | ForEach-Object { $_.Dispose() }
}
