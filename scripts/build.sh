#!/usr/bin/env bash
# Configure, build and test Apron Dispatch (Linux, macOS, or an MSYS2 UCRT64 shell).
#
#   scripts/build.sh                 Release build + unit tests
#   scripts/build.sh --debug         Debug build
#   scripts/build.sh --no-tests      skip the unit tests
#   scripts/build.sh --package       also create dist/ApronDispatch-<version>-<os>.tar.gz: on Linux an AppImage
#                                    with Qt inside, and the X-Plane plugin (lin_x64); elsewhere cmake --install
#   scripts/build.sh --version-suffix S  added to the version, for example -ci.12 or -beta.1
#   scripts/build.sh --build-dir DIR use another build directory (default: build)
#   scripts/build.sh --plugin-dev    X-Plane plugin with its developer-only tools (never with --package)
#
# Requirements: CMake >= 3.21, Ninja, a C++20 compiler, Qt >= 6.7 (Core, Gui, Widgets, PrintSupport,
# Network, Test), OpenJPEG 2 (libopenjp2-7-dev, brew openjpeg). Pass -DCMAKE_PREFIX_PATH=/path/to/Qt via CMAKE_ARGS when Qt is not found.
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
CONFIG=Release
BUILD_DIR="$ROOT/build"
RUN_TESTS=1
PACKAGE=0
PLUGIN_DEV=OFF
VERSION_SUFFIX=""

while [[ $# -gt 0 ]]; do
    case "$1" in
        --debug) CONFIG=Debug ;;
        --no-tests) RUN_TESTS=0 ;;
        --package) PACKAGE=1 ;;
        --build-dir) BUILD_DIR="$2"; shift ;;
        --plugin-dev) PLUGIN_DEV=ON ;;
        --version-suffix) VERSION_SUFFIX="$2"; shift ;;
        -h|--help) sed -n '2,15p' "$0"; exit 0 ;;
        *) echo "Unknown option: $1" >&2; exit 2 ;;
    esac
    shift
done

if [[ $PACKAGE -eq 1 && $PLUGIN_DEV == ON ]]; then
    echo "--plugin-dev builds the X-Plane plugin with its developer-only tools; it is never packaged." >&2
    exit 2
fi

echo "==> Configure ($CONFIG)"
# shellcheck disable=SC2086
cmake -S "$ROOT" -B "$BUILD_DIR" -G Ninja -DCMAKE_BUILD_TYPE="$CONFIG" -DAPRON_PLUGIN_DEV="$PLUGIN_DEV" \
    -DAPRON_VERSION_SUFFIX="$VERSION_SUFFIX" ${CMAKE_ARGS:-}

echo "==> Build"
cmake --build "$BUILD_DIR" --parallel

if [[ $RUN_TESTS -eq 1 ]]; then
    echo "==> Unit tests"
    QT_QPA_PLATFORM=offscreen ctest --test-dir "$BUILD_DIR" --output-on-failure
fi

# linuxdeploy and its Qt plugin, downloaded once into the build directory. They run without FUSE.
linuxdeploy_tools() {
    local tools="$BUILD_DIR/linuxdeploy" base="https://github.com/linuxdeploy"
    mkdir -p "$tools"
    for tool in linuxdeploy/linuxdeploy-x86_64.AppImage linuxdeploy-plugin-qt/linuxdeploy-plugin-qt-x86_64.AppImage; do
        local file="$tools/${tool#*/}"
        if [[ ! -x "$file" ]]; then
            echo "==> Download ${tool#*/}" >&2
            curl -fsSL --retry 3 -o "$file" "$base/${tool%%/*}/releases/download/continuous/${tool#*/}"
            chmod +x "$file"
        fi
    done
    echo "$tools"
}

if [[ $PACKAGE -eq 1 ]]; then
    VERSION="$(sed -n 's/^project(ApronDispatch VERSION \([0-9.]*\).*/\1/p' "$ROOT/CMakeLists.txt")$VERSION_SUFFIX"
    OS="$(uname -s | tr '[:upper:]' '[:lower:]')"
    if [[ $OS == linux ]]; then
        ARCH="$(uname -m)"
        NAME="ApronDispatch-$VERSION-linux-$ARCH"
        STAGE="$ROOT/dist/$NAME"
        APPDIR="$BUILD_DIR/AppDir"
        rm -rf "$STAGE" "$APPDIR"
        echo "==> Install to $APPDIR"
        cmake --install "$BUILD_DIR" --prefix "$APPDIR/usr"

        echo "==> AppImage (Qt inside)"
        TOOLS="$(linuxdeploy_tools)"
        QMAKE="${QMAKE:-$(command -v qmake6 || command -v qmake)}"
        mkdir -p "$STAGE"
        (
            cd "$STAGE"
            export APPIMAGE_EXTRACT_AND_RUN=1 QMAKE LDAI_OUTPUT="ApronDispatch-$VERSION-$ARCH.AppImage"
            export EXTRA_PLATFORM_PLUGINS="libqoffscreen.so" PATH="$TOOLS:$PATH"
            "$TOOLS/linuxdeploy-x86_64.AppImage" --appdir "$APPDIR" \
                --desktop-file "$ROOT/resources/apron-dispatch.desktop" \
                --icon-file "$ROOT/resources/apron-dispatch.png" \
                --plugin qt --output appimage
        )
        APPIMAGE="$STAGE/ApronDispatch-$VERSION-$ARCH.AppImage"
        [[ -x "$APPIMAGE" ]] || { echo "The AppImage was not made." >&2; exit 1; }

        echo "==> Start the AppImage"
        APPIMAGE_EXTRACT_AND_RUN=1 QT_QPA_PLATFORM=offscreen "$APPIMAGE" --version

        PLUGIN="$BUILD_DIR/Resources/plugins/ApronDispatch"
        if [[ -f "$PLUGIN/lin_x64/ApronDispatch.xpl" ]]; then
            if grep -q -- '-dev' "$PLUGIN/version.txt"; then
                echo "The X-Plane plugin in $PLUGIN is a dev build; it is never packaged." >&2
                exit 1
            fi
            mkdir -p "$STAGE/Resources/plugins/ApronDispatch/lin_x64"
            cp "$PLUGIN/version.txt" "$STAGE/Resources/plugins/ApronDispatch/"
            cp "$PLUGIN/lin_x64/ApronDispatch.xpl" "$STAGE/Resources/plugins/ApronDispatch/lin_x64/"
        fi
        cp "$ROOT/LICENSE" "$STAGE/"
        cp -r "$ROOT/licenses" "$STAGE/"
    else
        NAME="ApronDispatch-$VERSION-$OS"
        STAGE="$ROOT/dist/$NAME"
        rm -rf "$STAGE"
        echo "==> Install to $STAGE"
        cmake --install "$BUILD_DIR" --prefix "$STAGE"
    fi
    cp "$ROOT/README.md" "$STAGE/"
    [[ -f "$ROOT/CHANGELOG.md" ]] && cp "$ROOT/CHANGELOG.md" "$STAGE/"
    tar -C "$ROOT/dist" -czf "$ROOT/dist/$NAME.tar.gz" "$NAME"
    echo "==> Package: $ROOT/dist/$NAME.tar.gz"
fi
