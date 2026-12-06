# Dev helper: run the app headless with --selftest or --screenshot, print QML log.
# Usage: tools\selftest.ps1 [-Shot out.png] [-Size 1400x900] [-Theme light] [-Open session:s-tokens] [-Demo]
# -Script "click 900,120; rclick 900,160; key Ctrl+A": input events sent to the window before the shot (src/ui/DevInput.h).
# -Lang cs: the UI in that language for this run.
# -Demo: separate demo.db with sample usage, projects, sessions and messages.
# Screenshots render offscreen too: no window pops up and nothing takes the user's focus.
# -Visible: a real window instead (WebEngine pages, native drag).
param([string]$Shot = "", [string]$Size = "", [string]$Theme = "", [string]$Open = "", [switch]$Demo, [int]$Delay = 0, [string]$Script = "", [switch]$Visible, [string]$Lang = "", [string]$Build = "dev")
$root = Split-Path -Parent $PSScriptRoot
$bin = Join-Path $root ("build\" + $Build) # -Build agent: a copy that builds while the app runs
$env:PATH = "C:\Qt\6.8.3\msvc2022_64\bin;$env:PATH"
$env:QT_FORCE_STDERR_LOGGING = "1"
if (-not $Visible) { $env:QT_QPA_PLATFORM = "offscreen" } else { Remove-Item Env:QT_QPA_PLATFORM -ErrorAction SilentlyContinue }
$args = @("--settings-file", (Join-Path $bin "selftest-layout.ini"))
if ($Shot) { $args += @("--screenshot", $Shot) } else { $args += "--selftest" }
if ($Size) { $args += @("--size", $Size) }
if ($Theme) { $args += @("--theme", $Theme) }
if ($Lang) { $args += @("--lang", $Lang) }
if ($Open) { $args += @("--open", $Open) }
if ($Demo) { $args += "--demo-usage" }
if ($Script) { $args += @("--input", $Script) }
if ($Delay -gt 0) { $args += @("--shot-delay", "$Delay") }
$err = Join-Path $bin "selftest.err"
# Start-Process joins arguments with spaces: quote the ones that contain a space.
$quoted = $args | ForEach-Object { if ($_ -match '\s') { '"' + $_ + '"' } else { $_ } }
$p = Start-Process (Join-Path $bin "SkyrixCode.exe") -ArgumentList $quoted -RedirectStandardError $err -PassThru -NoNewWindow
$null = $p.Handle # without an early handle ExitCode stays empty
# A run that does not end by itself is a failure, never a stuck shell.
if (-not $p.WaitForExit(60000)) { Stop-Process -Id $p.Id -Force; "selftest: timed out" }
Get-Content $err
"exit=$($p.ExitCode)"
