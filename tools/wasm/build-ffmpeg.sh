#!/bin/sh
# Builds FFmpeg's libraries for the browser version, from its unpacked source: static, LGPL, and only what the game's movies
# need (the options of tools/package/build-ffmpeg-macos.sh). Emscripten's emcc must be on the path.
#
#   tools/wasm/build-ffmpeg.sh <ffmpeg source> <prefix>      (then -DOC4_FFMPEG_DIR=<prefix>)
set -eu
SOURCE="$(cd "$1" && pwd)"; mkdir -p "$2"; PREFIX="$(cd "$2" && pwd)"
WORK="$(mktemp -d)"
cd "$WORK"
"$SOURCE/configure" --prefix="$PREFIX" --enable-cross-compile --target-os=none --arch=wasm32 --disable-asm \
	--cc=emcc --cxx=em++ --ar=emar --ranlib=emranlib --nm=emnm --disable-stripping \
	--extra-cflags="-O3 -pthread" --disable-pthreads \
	--enable-static --disable-shared --disable-programs --disable-doc --disable-network --disable-autodetect --disable-everything \
	--disable-avdevice --disable-avfilter \
	--enable-decoder=bink,binkaudio_dct,binkaudio_rdft --enable-demuxer=bink --enable-protocol=file \
	--enable-swscale --enable-swresample
make -j8
make install
cp "$SOURCE/COPYING.LGPLv2.1" "$PREFIX/LICENSE.txt"
rm -rf "$WORK"
