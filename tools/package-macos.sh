#!/usr/bin/env bash
# Builds the macOS disk image: a Release build, its Qt frameworks (macdeployqt), a .dmg.
# Output: build/release/SkyrixCode-<version>.dmg (unsigned by choice: right-click → Open
# the first time). Needs Qt (QTDIR or qmake on PATH) and the Xcode command line tools.
set -euo pipefail
root="$(cd "$(dirname "$0")/.." && pwd)"
build="$root/build/release"
jobs="${JOBS:-4}"

version="$(sed -nE 's/^project\(SkyrixCode VERSION ([0-9.]+).*/\1/p' "$root/CMakeLists.txt")"
[ -n "${SKYRIX_VERSION_SUFFIX:-}" ] && version="$version-$SKYRIX_VERSION_SUFFIX"

qtbin="${QTDIR:+$QTDIR/bin}"
[ -z "$qtbin" ] && qtbin="$(dirname "$(command -v qmake6 || command -v qmake)")"

cmake -S "$root" -B "$build" -G Ninja -DCMAKE_BUILD_TYPE=Release \
      -DCMAKE_PREFIX_PATH="$(dirname "$qtbin")" -DSKYRIX_VERSION_SUFFIX="${SKYRIX_VERSION_SUFFIX:-}" -DCMAKE_OSX_DEPLOYMENT_TARGET=12.0
cmake --build "$build" -j "$jobs" --target skyrix_code

app="$build/SkyrixCode.app"
"$qtbin/macdeployqt" "$app" -qmldir="$root/src/ui/qml" -always-overwrite
dmg="$build/SkyrixCode-$version.dmg"
rm -f "$dmg"
hdiutil create -volname "Skyrix Code" -srcfolder "$app" -ov -format UDZO "$dmg"
echo "Disk image: $dmg"
