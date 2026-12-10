#!/usr/bin/env bash
set -euo pipefail
source /home/user/android-mod-env.sh
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
BUILD_DIR="$(mktemp -d /tmp/evenbetter-build.XXXXXX)"
trap 'rm -rf "$BUILD_DIR"' EXIT
STL="${EVENBETTER_STL:-c++_static}"
OUTPUT="${EVENBETTER_OUTPUT:-$ROOT/libevenbetter.so}"
cmake -S "$ROOT" -B "$BUILD_DIR" -G Ninja \
    "-DCMAKE_TOOLCHAIN_FILE=$ANDROID_NDK_HOME/build/cmake/android.toolchain.cmake" \
    "-DCMAKE_MAKE_PROGRAM=$(command -v ninja)" \
    -DANDROID_ABI=arm64-v8a \
    -DANDROID_PLATFORM=android-28 \
    "-DANDROID_STL=$STL" \
    -DCMAKE_BUILD_TYPE=Release
cmake --build "$BUILD_DIR" -j "$(nproc)"
mkdir -p "$(dirname "$OUTPUT")"
install -m 755 "$BUILD_DIR/libevenbetter.so" "$OUTPUT"
printf 'Built %s\n' "$OUTPUT"
