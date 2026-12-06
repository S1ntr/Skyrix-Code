# Runs the unit tests (ctest) headless, without a single window on the desktop.
# Usage: tools\test.ps1 [-Build dev|agent] [-R regex] [-Jobs 4]
# A test that cannot start (a missing DLL, a path Windows refuses to traverse) would otherwise
# show a modal "The application was unable to start correctly" box per test. The error mode
# set here is inherited by ctest and every test it starts: such a test just fails, in the log.
param([string]$Build = "dev", [string]$R = "", [int]$Jobs = 4)
$root = Split-Path -Parent $PSScriptRoot
Add-Type -Namespace Skyrix -Name ErrorMode -MemberDefinition @'
[DllImport("kernel32.dll")] public static extern uint SetErrorMode(uint mode);
'@
# SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX | SEM_NOOPENFILEERRORBOX
$null = [Skyrix.ErrorMode]::SetErrorMode(0x8003)
$env:QT_QPA_PLATFORM = "offscreen"
$env:QT_FORCE_STDERR_LOGGING = "1"
$env:PATH = "C:\Qt\6.8.3\msvc2022_64\bin;$env:PATH"
$ctestArgs = @("--test-dir", (Join-Path $root ("build\" + $Build)), "--output-on-failure", "-j", "$Jobs", "--timeout", "120")
if ($R) { $ctestArgs += @("-R", $R) }
& (Join-Path $root "tools\win-dev.cmd") ctest @ctestArgs
exit $LASTEXITCODE
