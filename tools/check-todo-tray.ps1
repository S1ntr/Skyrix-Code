# Checks the to-do list's automatic folding headless (offscreen, no window): runs
# tests/qml/tst_todotray.qml with Qt's qml tool against the built QML module. The module's C++
# types (the icon rasterizer) are replaced by an empty stand-in, the rest is the real QML.
# Usage: tools\check-todo-tray.ps1 [-Build dev]
param([string]$Build = "dev")
$root = Split-Path -Parent $PSScriptRoot
$qtBin = "C:\Qt\6.8.3\msvc2022_64\bin"
$work = Join-Path $root "build\qmltest"
$module = Join-Path $work "Skyrix"
if (Test-Path $module) { Remove-Item -Recurse -Force $module -Confirm:$false }
New-Item -ItemType Directory -Force $work | Out-Null
Copy-Item -Recurse (Join-Path $root "build\$Build\Skyrix") $module
# Files from disk instead of the app's resources, and the stand-in for SvgIcon.
$qmldir = Join-Path $module "qmldir"
(Get-Content $qmldir | Where-Object { $_ -notmatch '^prefer ' }) + "SvgIcon 1.0 SvgIconStub.qml" |
    Set-Content -Encoding ascii $qmldir
"import QtQuick`nItem { property url source; property color color }" |
    Set-Content -Encoding ascii (Join-Path $module "SvgIconStub.qml")
$env:PATH = "$qtBin;$env:PATH"
$env:QT_QPA_PLATFORM = "offscreen"
$env:QT_FORCE_STDERR_LOGGING = "1"
$out = & (Join-Path $qtBin "qml.exe") -I $work (Join-Path $root "tests\qml\tst_todotray.qml") 2>&1 |
    ForEach-Object { "$_" } | Where-Object { $_ -notmatch 'QFontDatabase|Note that Qt no longer|createPlatformOpenGLContext' }
$out
if ($LASTEXITCODE -ne 0 -or -not ($out -match 'ALL PASSED')) { "to-do tray: FAILED"; exit 1 }
"to-do tray: passed"
