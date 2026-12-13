#!/bin/sh
# Builds the FFmpeg libraries the macOS release carries: shared, LGPL (no GPL or non-free parts),
# and only what the game's movies need (Bink video and audio, from files). Homebrew's FFmpeg is
# GPL and loads dozens of other libraries, so it is not shipped.
#
#   tools/package/build-ffmpeg-macos.sh <prefix>      (then -DOC4_FFMPEG_DIR=<prefix>)
set -eu
VERSION=8.1
PREFIX="$1"
WORK="$(mktemp -d)"
# The source, checked against FFmpeg's release signature (gpg: brew install gnupg). The signing key
# is the one ffmpeg.org publishes; FFMPEG_KEY_FINGERPRINT, when set, must match it.
curl -sSfL -o "$WORK/ffmpeg.tar.xz" "https://ffmpeg.org/releases/ffmpeg-$VERSION.tar.xz"
curl -sSfL -o "$WORK/ffmpeg.tar.xz.asc" "https://ffmpeg.org/releases/ffmpeg-$VERSION.tar.xz.asc"
curl -sSfL -o "$WORK/ffmpeg-devel.asc" "https://ffmpeg.org/ffmpeg-devel.asc"
export GNUPGHOME="$WORK/gnupg"
mkdir -m 700 "$GNUPGHOME"
gpg --batch --quiet --import "$WORK/ffmpeg-devel.asc"
if [ -n "${FFMPEG_KEY_FINGERPRINT:-}" ]; then
	gpg --batch --with-colons --fingerprint | grep -q "fpr:::::::::$FFMPEG_KEY_FINGERPRINT:" || { echo "FFmpeg's key is not $FFMPEG_KEY_FINGERPRINT" >&2; exit 1; }
fi
gpg --batch --verify "$WORK/ffmpeg.tar.xz.asc" "$WORK/ffmpeg.tar.xz"
tar -xJf "$WORK/ffmpeg.tar.xz" -C "$WORK"
cd "$WORK/ffmpeg-$VERSION"
./configure --prefix="$PREFIX" --enable-shared --disable-static --install-name-dir='@rpath' \
	--disable-programs --disable-doc --disable-network --disable-autodetect --disable-everything \
	--disable-avdevice --disable-avfilter \
	--enable-decoder=bink,binkaudio_dct,binkaudio_rdft --enable-demuxer=bink --enable-protocol=file \
	--enable-swscale --enable-swresample
make -j"$(sysctl -n hw.ncpu)"
make install
cp COPYING.LGPLv2.1 "$PREFIX/LICENSE.txt"
rm -rf "$WORK"
ls "$PREFIX/lib"
