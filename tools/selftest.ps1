# Dev helper: run the app headless with --selftest or --screenshot, print QML log.
# Usage: tools\selftest.ps1 [-Shot out.png] [-Size 1400x900] [-Theme light]
param([string]$Shot = "", [string]$Size = "", [string]$Theme = "", [string]$Open = "")
$root = Split-Path -Parent $PSScriptRoot
$bin = Join-Path $root "build\dev"
$env:PATH = "C:\Qt\6.8.3\msvc2022_64\bin;$env:PATH"
$env:QT_FORCE_STDERR_LOGGING = "1"
if (-not $Shot) { $env:QT_QPA_PLATFORM = "offscreen" } else { Remove-Item Env:QT_QPA_PLATFORM -ErrorAction SilentlyContinue }
$args = @("--settings-file", (Join-Path $bin "selftest-layout.ini"))
if ($Shot) { $args += @("--screenshot", $Shot) } else { $args += "--selftest" }
if ($Size) { $args += @("--size", $Size) }
if ($Theme) { $args += @("--theme", $Theme) }
if ($Open) { $args += @("--open", $Open) }
$err = Join-Path $bin "selftest.err"
$p = Start-Process (Join-Path $bin "SkyrixCode.exe") -ArgumentList $args -RedirectStandardError $err -Wait -PassThru -NoNewWindow
Get-Content $err
"exit=$($p.ExitCode)"
