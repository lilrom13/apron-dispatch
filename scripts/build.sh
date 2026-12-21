#!/usr/bin/env bash
# Configure, build and test Apron Dispatch (Linux, macOS, or an MSYS2 UCRT64 shell).
#
#   scripts/build.sh                 Release build + unit tests
#   scripts/build.sh --debug         Debug build
#   scripts/build.sh --no-tests      skip the unit tests
#   scripts/build.sh --package       also create dist/ApronDispatch-<version>-<os>.tar.gz (cmake --install)
#   scripts/build.sh --appimage      also create dist/ApronDispatch-<version>-x86_64.AppImage (Linux, see package-appimage.sh)
#   scripts/build.sh --version-suffix -beta.4   version label for pre-releases
#   scripts/build.sh --build-dir DIR use another build directory (default: build)
#   scripts/build.sh --plugin-dev    X-Plane plugin with its developer-only tools (never packaged)
#
# Requirements: CMake >= 3.21, Ninja, a C++20 compiler, Qt >= 6.7 (Core, Gui, Widgets, PrintSupport,
# Network, Test), OpenJPEG 2 (libopenjp2-7-dev, brew openjpeg). Pass -DCMAKE_PREFIX_PATH=/path/to/Qt via CMAKE_ARGS when Qt is not found.
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
CONFIG=Release
BUILD_DIR="$ROOT/build"
RUN_TESTS=1
PACKAGE=0
APPIMAGE=0
VERSION_SUFFIX=
PLUGIN_DEV=OFF

while [[ $# -gt 0 ]]; do
    case "$1" in
        --debug) CONFIG=Debug ;;
        --no-tests) RUN_TESTS=0 ;;
        --package) PACKAGE=1 ;;
        --appimage) APPIMAGE=1 ;;
        --version-suffix) VERSION_SUFFIX="$2"; shift ;;
        --build-dir) BUILD_DIR="$2"; shift ;;
        --plugin-dev) PLUGIN_DEV=ON ;;
        -h|--help) sed -n '2,14p' "$0"; exit 0 ;;
        *) echo "Unknown option: $1" >&2; exit 2 ;;
    esac
    shift
done

if [[ $((PACKAGE + APPIMAGE)) -gt 0 && $PLUGIN_DEV == ON ]]; then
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

VERSION="$(sed -n 's/^project(ApronDispatch VERSION \([0-9.]*\).*/\1/p' "$ROOT/CMakeLists.txt")$VERSION_SUFFIX"
if [[ $PACKAGE -eq 1 ]]; then
    OS="$(uname -s | tr '[:upper:]' '[:lower:]')"
    NAME="ApronDispatch-$VERSION-$OS"
    STAGE="$ROOT/dist/$NAME"
    rm -rf "$STAGE"
    echo "==> Install to $STAGE"
    cmake --install "$BUILD_DIR" --prefix "$STAGE"
    cp "$ROOT/README.md" "$STAGE/"
    [[ -f "$ROOT/CHANGELOG.md" ]] && cp "$ROOT/CHANGELOG.md" "$STAGE/"
    tar -C "$ROOT/dist" -czf "$ROOT/dist/$NAME.tar.gz" "$NAME"
    echo "==> Package: $ROOT/dist/$NAME.tar.gz"
fi

if [[ $APPIMAGE -eq 1 ]]; then
    "$ROOT/scripts/package-appimage.sh" "$BUILD_DIR" "$VERSION"
fi
