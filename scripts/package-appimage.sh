#!/usr/bin/env bash
# Make dist/ApronDispatch-<version>-x86_64.AppImage from a finished Release build, and test it.
# Called by scripts/build.sh --appimage.
#
#   scripts/package-appimage.sh <build folder> <version>
#
# The AppImage runs on distributions with the glibc of this one or newer, so releases are made on Ubuntu 22.04.
# Requirements: curl, and xvfb-run when there is no display. QMAKE=/path/to/qmake when it is not found.
set -euo pipefail

[[ $# -eq 2 ]] || { sed -n '2,8p' "$0"; exit 2; }
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
BUILD_DIR="$(cd "$1" && pwd)"
VERSION="$2"
[[ "$(uname -sm)" == "Linux x86_64" ]] || { echo "AppImages are made on Linux x86_64 only." >&2; exit 2; }

# The Qt of the build. Distributions keep qmake elsewhere, there the one on the PATH is the same Qt.
QT_CMAKE="$(sed -n 's/^Qt6_DIR:PATH=//p' "$BUILD_DIR/CMakeCache.txt")"
QMAKE="${QMAKE:-$(command -v "$QT_CMAKE/../../../bin/qmake" || command -v qmake6 || command -v qmake || true)}"
[[ -x "$QMAKE" ]] || { echo "qmake not found. Set QMAKE to the one of the Qt in use." >&2; exit 2; }
export QMAKE

# The tools, always in these versions. A download that is not the expected file stops the script.
TOOLS="$BUILD_DIR/appimage-tools"
mkdir -p "$TOOLS"
fetch() { # <file> <sha256> <address>
    if ! echo "$2  $TOOLS/$1" | sha256sum --check --status 2>/dev/null; then
        echo "==> Download $1"
        curl --fail --silent --show-error --location --retry 3 --output "$TOOLS/$1" "$3"
        echo "$2  $TOOLS/$1" | sha256sum --check --quiet
    fi
    chmod +x "$TOOLS/$1"
}
GITHUB=https://github.com
fetch linuxdeploy-x86_64.AppImage c20cd71e3a4e3b80c3483cef793cda3f4e990aca14014d23c544ca3ce1270b4d \
    $GITHUB/linuxdeploy/linuxdeploy/releases/download/1-alpha-20251107-1/linuxdeploy-x86_64.AppImage
fetch linuxdeploy-plugin-qt-x86_64.AppImage 15106be885c1c48a021198e7e1e9a48ce9d02a86dd0a1848f00bdbf3c1c92724 \
    $GITHUB/linuxdeploy/linuxdeploy-plugin-qt/releases/download/1-alpha-20250213-1/linuxdeploy-plugin-qt-x86_64.AppImage
fetch appimagetool-x86_64.AppImage ed4ce84f0d9caff66f50bcca6ff6f35aae54ce8135408b3fa33abfc3cb384eb0 \
    $GITHUB/AppImage/appimagetool/releases/download/1.9.1/appimagetool-x86_64.AppImage
fetch runtime-x86_64 2fca8b443c92510f1483a883f60061ad09b46b978b2631c807cd873a47ec260d \
    $GITHUB/AppImage/type2-runtime/releases/download/20251108/runtime-x86_64
fetch ICU-LICENSE.txt f3005e195ff74d8812cc1f182a1c446fab678d70a10e3dada497585befee5416 \
    https://raw.githubusercontent.com/unicode-org/icu/release-73-2/icu4c/LICENSE
export APPIMAGE_EXTRACT_AND_RUN=1 # the tools are AppImages too; this way they need no FUSE

APPDIR="$BUILD_DIR/AppDir"
rm -rf "$APPDIR"
echo "==> Install to $APPDIR"
cmake --install "$BUILD_DIR" --prefix "$APPDIR/usr" --strip
[[ -f "$APPDIR/usr/Resources/plugins/ApronDispatch/lin_x64/ApronDispatch.xpl" ]] ||
    { echo "The X-Plane plugin is missing; build with APRON_BUILD_PLUGIN=ON." >&2; exit 1; }
if grep -q -- -dev "$APPDIR/usr/Resources/plugins/ApronDispatch/version.txt"; then
    echo "The X-Plane plugin in $BUILD_DIR is a dev build; it is never packaged." >&2
    exit 1
fi

echo "==> Collect Qt and the other libraries"
# Qt needs libOpenGL, which linuxdeploy leaves to the system. Many have only libGL, so it goes in.
LIBOPENGL="$(/sbin/ldconfig -p | sed -n 's/^\s*libOpenGL\.so\.0 (.*x86-64.*) => //p' | head -n 1)"
[[ -n "$LIBOPENGL" ]] || { echo "libOpenGL.so.0 not found (Debian, Ubuntu: apt install libopengl0)." >&2; exit 1; }
NO_STRIP=1 LD_LIBRARY_PATH="$("$QMAKE" -query QT_INSTALL_LIBS)${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}" \
    "$TOOLS/linuxdeploy-x86_64.AppImage" --verbosity 2 --appdir "$APPDIR" --plugin qt --library "$LIBOPENGL" \
    --desktop-file "$APPDIR/usr/share/applications/apron-dispatch.desktop" \
    --icon-file "$APPDIR/usr/share/icons/hicolor/256x256/apps/apron-dispatch.png"

# The licence of every library in the package, from the Debian or Ubuntu package it belongs to. Only the Qt from the
# Qt installer, and the ICU that comes with it, belong to none.
if command -v dpkg-query >/dev/null; then
    echo "==> Collect licences of the libraries"
    LICENSES="$APPDIR/usr/share/apron-dispatch/licenses"
    QT_VERSION="$("$QMAKE" -query QT_VERSION)"
    cp -rL /usr/share/common-licenses "$LICENSES/common-licenses"
    {
        echo "Libraries in this package. The texts are in the folders next to this file; the ones they refer to in"
        echo "/usr/share/common-licenses are in common-licenses."
        echo
        for file in "$APPDIR"/usr/lib/*; do
            name="$(basename "$file")"
            owner="$(dpkg-query -S "*/$name" 2>/dev/null | head -n 1 | cut -d: -f1 || true)"
            if [[ -n "$owner" && -f "/usr/share/doc/$owner/copyright" ]]; then
                mkdir -p "$LICENSES/$owner"
                cp -L "/usr/share/doc/$owner/copyright" "$LICENSES/$owner/copyright"
                echo "$name: $owner $(dpkg-query -W -f '${Version}' "$owner" | head -n 1)"
            elif [[ "$name" == libQt6* ]]; then
                echo "$name: Qt $QT_VERSION, LGPL-3 (common-licenses/LGPL-3), source code: https://download.qt.io/archive/qt/"
            elif [[ "$name" == libicu*.so.73 ]]; then
                mkdir -p "$LICENSES/icu"
                cp "$TOOLS/ICU-LICENSE.txt" "$LICENSES/icu/LICENSE"
                echo "$name: ICU 73, comes with Qt (icu/LICENSE)"
            else
                echo "The licence of $name is unknown." >&2
                exit 1
            fi
        done
    } > "$LICENSES/LIBRARIES.txt"
else
    echo "No dpkg on this system: the licences of the libraries are not collected. Do not pass this AppImage on." >&2
fi

mkdir -p "$ROOT/dist"
APPIMAGE="$ROOT/dist/ApronDispatch-$VERSION-x86_64.AppImage"
rm -f "$APPIMAGE"
echo "==> Make $APPIMAGE"
ARCH=x86_64 "$TOOLS/appimagetool-x86_64.AppImage" --no-appstream --runtime-file "$TOOLS/runtime-x86_64" "$APPDIR" "$APPIMAGE"

# Start it, render every tab to PNG, exit. Without the Qt of this machine, to prove that it brings its own.
echo "==> Smoke test"
SMOKE="$(mktemp -d)"
trap 'rm -rf "$SMOKE"' EXIT
RUN=()
[[ -n "${DISPLAY:-}" ]] || RUN=(xvfb-run -a)
env -u LD_LIBRARY_PATH -u QT_PLUGIN_PATH -u QT_QPA_PLATFORM timeout 120 "${RUN[@]}" \
    "$APPIMAGE" --data-file "$SMOKE/data.json" --screenshots "$SMOKE/shots"
SHOTS="$(find "$SMOKE/shots" -name '*.png' | wc -l)"
[[ $SHOTS -ge 7 ]] || { echo "The AppImage rendered only $SHOTS tabs." >&2; exit 1; }
echo "==> AppImage: $APPIMAGE ($SHOTS tabs rendered)"
