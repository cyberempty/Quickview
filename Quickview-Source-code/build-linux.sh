#!/bin/sh
# Builds a portable Quickview for Linux (FFmpeg linked inside). Result: build-linux/Quickview
# Needs: cmake, git, a C++17 compiler, meson, ninja, pkg-config, nasm and the development packages
# for X11 and/or Wayland and for ALSA, PulseAudio or PipeWire.
set -e
cd "$(dirname "$0")"
sh build-ffmpeg.sh
PKG_CONFIG_PATH= PKG_CONFIG_LIBDIR="$PWD/ff/native/lib/pkgconfig:$(pkg-config --variable pc_path pkg-config)" \
    cmake -S . -B build-linux -DQUICKVIEW_STATIC_FFMPEG=ON
cmake --build build-linux -j"$(getconf _NPROCESSORS_ONLN)"
ctest --test-dir build-linux
