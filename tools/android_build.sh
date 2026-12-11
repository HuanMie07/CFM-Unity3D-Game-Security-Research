#!/bin/sh
set -eu

PROJECT_DIR=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
if [ -n "${ANDROID_SDK_ROOT:-}" ]; then
    SDK_DIR=$ANDROID_SDK_ROOT
elif [ -n "${ANDROID_HOME:-}" ]; then
    SDK_DIR=$ANDROID_HOME
elif [ -d "$HOME/Library/Android/sdk" ]; then
    SDK_DIR="$HOME/Library/Android/sdk"
else
    printf '%s\n' 'Set ANDROID_SDK_ROOT or ANDROID_HOME to the Android SDK directory.' >&2
    exit 2
fi

NDK_DIR=${ANDROID_NDK_HOME:-${ANDROID_NDK_ROOT:-"$SDK_DIR/ndk/27.3.13750724"}}
CMAKE_BIN=${CFM_CMAKE:-"$SDK_DIR/cmake/3.22.1/bin/cmake"}
NINJA_BIN=${CFM_NINJA:-"$SDK_DIR/cmake/3.22.1/bin/ninja"}
BUILD_DIR=${CFM_BUILD_DIR:-"$PROJECT_DIR/build/android-arm64"}
BUILD_TYPE=${CFM_BUILD_TYPE:-Release}

for executable in "$CMAKE_BIN" "$NINJA_BIN"; do
    if [ ! -x "$executable" ]; then
        printf 'Required tool is not executable: %s\n' "$executable" >&2
        exit 2
    fi
done
if [ ! -f "$NDK_DIR/build/cmake/android.toolchain.cmake" ]; then
    printf 'Missing NDK toolchain in: %s\n' "$NDK_DIR" >&2
    exit 2
fi

"$CMAKE_BIN" -S "$PROJECT_DIR" -B "$BUILD_DIR" -G Ninja \
    -DCMAKE_MAKE_PROGRAM="$NINJA_BIN" \
    -DCMAKE_TOOLCHAIN_FILE="$NDK_DIR/build/cmake/android.toolchain.cmake" \
    -DANDROID_ABI=arm64-v8a -DANDROID_PLATFORM=android-26 \
    -DANDROID_STL=c++_static -DCMAKE_BUILD_TYPE="$BUILD_TYPE" \
    -DCFM_BUILD_TESTS=OFF -DCFM_BUILD_OVERLAY=ON
"$CMAKE_BIN" --build "$BUILD_DIR" --parallel "${CFM_JOBS:-4}"
printf '\nBuilt native ARM64 executables:\n  %s\n  %s\n  %s\n' \
    "$BUILD_DIR/cfm_overlay" "$BUILD_DIR/reader_benchmark" "$BUILD_DIR/cover_probe"
