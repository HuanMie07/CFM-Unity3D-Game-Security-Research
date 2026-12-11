#!/bin/sh
# Diagnostic-only build. It is intentionally absent from product CMake/install.
set -eu
project_dir=$(CDPATH= cd -- "$(dirname -- "$0")/../.." && pwd)
compiler=/Users/lxk/Library/Android/sdk/ndk/27.3.13750724/toolchains/llvm/prebuilt/darwin-x86_64/bin/aarch64-linux-android26-clang++
cd "$project_dir"
"$compiler" -std=c++17 -O2 -Wall -Wextra -static-libstdc++ -DIMGUI_IMPL_OPENGL_ES3 \
    -I include -I third_party/imgui -I third_party/native_surface \
    docs/evidence/visual_check.cpp src/reader.cpp src/live_reader.cpp src/core.cpp \
    src/gyro.cpp src/collision.cpp src/platform/android_surface.cpp \
    build/new-android/libcfm_imgui_gl.a build/new-android/libcfm_imgui.a \
    -landroid -llog -ldl -lEGL -lGLESv3 -pthread -latomic -lm -o /tmp/cfm-visual-check
