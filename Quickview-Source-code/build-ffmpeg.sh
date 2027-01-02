#!/bin/sh
# Builds static FFmpeg (LGPL, decoders only) and dav1d.
# Needs git, meson, ninja, pkg-config, make and (on Intel/AMD) nasm.
#   sh build-ffmpeg.sh            for this computer (Linux or macOS), into ff/native
#   sh build-ffmpeg.sh windows    for Windows with mingw-w64, into ff/win
set -e
mkdir -p ff
cd ff
if [ "$1" = windows ]; then
    P=$PWD/win
    cat > cross.txt <<'EOF'
[binaries]
c = 'x86_64-w64-mingw32-gcc-posix'
ar = 'x86_64-w64-mingw32-ar'
strip = 'x86_64-w64-mingw32-strip'
windres = 'x86_64-w64-mingw32-windres'
[host_machine]
system = 'windows'
cpu_family = 'x86_64'
cpu = 'x86_64'
endian = 'little'
EOF
    MESON="--cross-file ../cross.txt"
    TARGET="--arch=x86_64 --target-os=mingw32 --cross-prefix=x86_64-w64-mingw32- --cc=x86_64-w64-mingw32-gcc-posix --enable-w32threads"
    BUILD=build-win
else
    P=$PWD/native
    MESON=""
    TARGET="--enable-pic --enable-pthreads"
    BUILD=build-native
fi
[ -d dav1d ] || git clone --depth 1 -b 1.5.1 https://github.com/videolan/dav1d.git
[ -d ffmpeg ] || git clone --depth 1 -b n7.1.1 https://github.com/FFmpeg/FFmpeg.git ffmpeg
(cd dav1d && meson setup $BUILD $MESON --prefix "$P" --libdir lib --buildtype release \
    --default-library static -Denable_tools=false -Denable_tests=false && ninja -C $BUILD install)
mkdir -p ffmpeg/$BUILD
(cd ffmpeg/$BUILD && PKG_CONFIG_LIBDIR="$P/lib/pkgconfig" ../configure --prefix="$P" $TARGET \
    --pkg-config=pkg-config --pkg-config-flags=--static --enable-static --disable-shared --disable-autodetect \
    --enable-libdav1d --disable-programs --disable-doc --disable-network --disable-encoders --disable-muxers \
    --disable-avdevice --disable-avfilter --disable-postproc &&
    make -j"$(getconf _NPROCESSORS_ONLN)" && make install)
echo "Done. Libraries are in $P"
