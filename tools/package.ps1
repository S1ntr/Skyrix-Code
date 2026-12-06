# Builds the Windows installer: a Release build, its Qt files (windeployqt), then Inno Setup.
# Output: build\installer\SkyrixCode-<version>-setup.exe (unsigned by choice).
# Usage: powershell -File tools\package.ps1 [-Jobs 4] [-SkipBuild]
param([int]$Jobs = 4, [switch]$SkipBuild)
$ErrorActionPreference = "Stop"
$root = Split-Path -Parent $PSScriptRoot
# Not build\release: rc.exe (Windows SDK) fails on a resource line of one exact length, which
# the Vulkan shader tool's manifest path hits from this checkout ("missing '=' in EXSTYLE").
$build = Join-Path $root "build\installer"
$deploy = Join-Path $build "deploy"

# The version is the project's (CMakeLists.txt: project(SkyrixCode VERSION x.y.z)).
$cmakeLists = Get-Content (Join-Path $root "CMakeLists.txt") -Raw
if ($cmakeLists -notmatch 'project\(SkyrixCode VERSION ([0-9.]+)') { throw "No version in CMakeLists.txt" }
$version = $Matches[1]
if ($env:SKYRIX_VERSION_SUFFIX) { $version = "$version-$($env:SKYRIX_VERSION_SUFFIX)" } # e.g. beta.1

# Qt: the one CMakeUserPresets.json points at, else C:\Qt.
$qtBin = Get-ChildItem "C:\Qt" -Directory -ErrorAction SilentlyContinue |
    ForEach-Object { Join-Path $_.FullName "msvc2022_64\bin" } | Where-Object { Test-Path "$_\windeployqt.exe" } |
    Select-Object -Last 1
if (-not $qtBin) { throw "windeployqt not found under C:\Qt" }

if (-not $SkipBuild) {
    # Few jobs: a full parallel build can bring some machines down.
    & "$root\tools\win-dev.cmd" cmake --preset local -B $build -DCMAKE_BUILD_TYPE=Release "-DSKYRIX_VERSION_SUFFIX=$env:SKYRIX_VERSION_SUFFIX"
    if ($LASTEXITCODE) { throw "configure failed" }
    & "$root\tools\win-dev.cmd" cmake --build $build -j $Jobs --target skyrix_code
    if ($LASTEXITCODE) { throw "build failed" }
}

if (Test-Path $deploy) { Remove-Item -Recurse -Force $deploy }
New-Item -ItemType Directory -Force $deploy | Out-Null
Copy-Item (Join-Path $build "SkyrixCode.exe") $deploy
# Speech recognition: whisper, ggml and its backends (loaded at run time; Vulkan only when
# the machine has a driver for it).
Copy-Item (Join-Path $build "whisper.dll"), (Join-Path $build "ggml*.dll") $deploy
& "$qtBin\windeployqt.exe" --release --qmldir (Join-Path $root "src\ui\qml") --no-translations `
    --no-system-d3d-compiler --no-opengl-sw (Join-Path $deploy "SkyrixCode.exe")
if ($LASTEXITCODE) { throw "windeployqt failed" }
# The MSVC runtime, so a fresh Windows needs nothing else.
$redist = Get-ChildItem "${env:ProgramFiles(x86)}\Microsoft Visual Studio\*\BuildTools\VC\Redist\MSVC\*\x64\Microsoft.VC*.CRT" -Directory -ErrorAction SilentlyContinue |
    Select-Object -Last 1
if ($redist) { Copy-Item "$($redist.FullName)\*.dll" $deploy }
Copy-Item (Join-Path $root "LICENSE") $deploy

$iscc = @("$env:LOCALAPPDATA\Programs\Inno Setup 6\ISCC.exe", "${env:ProgramFiles(x86)}\Inno Setup 6\ISCC.exe",
          "$env:ProgramFiles\Inno Setup 6\ISCC.exe") | Where-Object { Test-Path $_ } | Select-Object -First 1
if (-not $iscc) { throw "Inno Setup 6 not found (free: winget install JRSoftware.InnoSetup)" }
& $iscc "/DAppVersion=$version" "/DSourceDir=$deploy" "/DOutputDir=$build" (Join-Path $root "tools\packaging\skyrix.iss")
if ($LASTEXITCODE) { throw "Inno Setup failed" }
Write-Host "Installer: $(Join-Path $build "SkyrixCode-$version-setup.exe")"
