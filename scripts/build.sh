#!/usr/bin/env bash
# Configure, build and test Apron Dispatch (Linux, macOS, or an MSYS2 MinGW64 shell).
#
#   scripts/build.sh                 Release build + unit tests
#   scripts/build.sh --debug         Debug build
#   scripts/build.sh --no-tests      skip the unit tests
#   scripts/build.sh --package       also create dist/ApronDispatch-<version>-<os>.tar.gz (cmake --install)
#   scripts/build.sh --build-dir DIR use another build directory (default: build)
#
# Requirements: CMake >= 3.21, Ninja, a C++20 compiler, Qt >= 6.7 (Core, Gui, Widgets, PrintSupport,
# Network, Test), OpenJPEG 2 (libopenjp2-7-dev, brew openjpeg). Pass -DCMAKE_PREFIX_PATH=/path/to/Qt via CMAKE_ARGS when Qt is not found.
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
CONFIG=Release
BUILD_DIR="$ROOT/build"
RUN_TESTS=1
PACKAGE=0

while [[ $# -gt 0 ]]; do
    case "$1" in
        --debug) CONFIG=Debug ;;
        --no-tests) RUN_TESTS=0 ;;
        --package) PACKAGE=1 ;;
        --build-dir) BUILD_DIR="$2"; shift ;;
        -h|--help) sed -n '2,12p' "$0"; exit 0 ;;
        *) echo "Unknown option: $1" >&2; exit 2 ;;
    esac
    shift
done

echo "==> Configure ($CONFIG)"
# shellcheck disable=SC2086
cmake -S "$ROOT" -B "$BUILD_DIR" -G Ninja -DCMAKE_BUILD_TYPE="$CONFIG" ${CMAKE_ARGS:-}

echo "==> Build"
cmake --build "$BUILD_DIR" --parallel

if [[ $RUN_TESTS -eq 1 ]]; then
    echo "==> Unit tests"
    QT_QPA_PLATFORM=offscreen ctest --test-dir "$BUILD_DIR" --output-on-failure
fi

if [[ $PACKAGE -eq 1 ]]; then
    VERSION="$(sed -n 's/^project(ApronDispatch VERSION \([0-9.]*\).*/\1/p' "$ROOT/CMakeLists.txt")"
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
