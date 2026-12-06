#!/usr/bin/env bash
# Builds the Linux AppImage: a Release build installed into an AppDir, its Qt libraries
# (linuxdeploy + its Qt plugin, downloaded once into build/tools), an AppImage.
# Output: build/release/SkyrixCode-<version>-x86_64.AppImage. Needs Qt (QTDIR or qmake on PATH).
set -euo pipefail
root="$(cd "$(dirname "$0")/.." && pwd)"
build="$root/build/release"
tools="$root/build/tools"
jobs="${JOBS:-4}"

version="$(sed -nE 's/^project\(SkyrixCode VERSION ([0-9.]+).*/\1/p' "$root/CMakeLists.txt")"
[ -n "${SKYRIX_VERSION_SUFFIX:-}" ] && version="$version-$SKYRIX_VERSION_SUFFIX"

qtbin="${QTDIR:+$QTDIR/bin}"
[ -z "$qtbin" ] && qtbin="$(dirname "$(command -v qmake6 || command -v qmake)")"

cmake -S "$root" -B "$build" -G Ninja -DCMAKE_BUILD_TYPE=Release \
      -DCMAKE_PREFIX_PATH="$(dirname "$qtbin")" -DSKYRIX_VERSION_SUFFIX="${SKYRIX_VERSION_SUFFIX:-}" -DCMAKE_INSTALL_PREFIX=/usr
cmake --build "$build" -j "$jobs" --target skyrix_code

appdir="$build/AppDir"
rm -rf "$appdir"
install -Dm755 "$build/SkyrixCode" "$appdir/usr/bin/SkyrixCode"
install -Dm644 "$root/assets/icon/icon-256.png" "$appdir/usr/share/icons/hicolor/256x256/apps/skyrix-code.png"
install -d "$appdir/usr/share/applications"
cat > "$appdir/usr/share/applications/skyrix-code.desktop" <<EOF
[Desktop Entry]
Type=Application
Name=Skyrix Code
Comment=Native AI coding environment
Exec=SkyrixCode
Icon=skyrix-code
Categories=Development;IDE;
EOF

mkdir -p "$tools"
for t in linuxdeploy-x86_64.AppImage linuxdeploy-plugin-qt-x86_64.AppImage; do
  if [ ! -x "$tools/$t" ]; then
    repo="${t%%-x86_64.AppImage}"
    curl -fsSL -o "$tools/$t" "https://github.com/linuxdeploy/$repo/releases/download/continuous/$t"
    chmod +x "$tools/$t"
  fi
done

export QMAKE="$qtbin/qmake" QML_SOURCES_PATHS="$root/src/ui/qml" EXTRA_QT_MODULES="svg"
export LDAI_OUTPUT="$build/SkyrixCode-$version-x86_64.AppImage"
cd "$build"
"$tools/linuxdeploy-x86_64.AppImage" --appdir "$appdir" --plugin qt --output appimage \
    --desktop-file "$appdir/usr/share/applications/skyrix-code.desktop" \
    --icon-file "$appdir/usr/share/icons/hicolor/256x256/apps/skyrix-code.png"
echo "AppImage: $LDAI_OUTPUT"
