#!/bin/sh
# Stages a Linux build in one folder for packing (an AppImage): the engine, the game core, Python 2.7
# (its library and its standard library) and FFmpeg's libraries, found beside the engine ($ORIGIN).
# The system's own libraries (glibc, X11/Wayland, Vulkan's loader, sound) are the player's.
#
#   tools/package/make-linux-dir.sh <build dir> <out dir> <python 2.7 prefix> [ffmpeg dir]
set -eu
ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
BUILD="$(cd "$1" && pwd)"
OUT="$2"
PY="$3"
FFMPEG="${4:-}"
DIR="$OUT/OpenCiv4"

for f in oc4core oc4start; do
	[ -x "$BUILD/bin/$f" ] || { echo "build it first: $BUILD/bin/$f" >&2; exit 1; }
done
rm -rf "$DIR"
mkdir -p "$DIR/python/lib"
cp "$BUILD/bin/oc4core" "$BUILD/bin/oc4start" "$DIR/"
if [ -x "$BUILD/bin/oc4link" ]; then
	cp "$BUILD/bin/oc4link" "$BUILD/bin/oc4link-LICENSES.txt" "$DIR/"
else
	echo "no oc4link in $BUILD/bin: it is downloaded by who wants it (OC4_LINK_URL), or left out"
fi
cp "$BUILD"/gamecore/libCvGameCoreDLL-*.so "$DIR/"
[ -f "$OUT/mods.ini" ] && cp "$OUT/mods.ini" "$DIR/"

rsync -a --exclude test --exclude tests --exclude lib-tk --exclude idlelib --exclude lib2to3 --exclude ensurepip \
	--exclude site-packages --exclude bsddb --exclude config --exclude '*.pyc' --exclude 'wininst-*.exe' --exclude '*.pyo' \
	"$PY/lib/python2.7" "$DIR/python/lib/"
rm -f "$DIR"/python/lib/python2.7/lib-dynload/_tkinter*.so "$DIR"/python/lib/python2.7/lib-dynload/_testcapi*.so
cp "$PY/lib/python2.7/LICENSE.txt" "$DIR/python/LICENSE.txt"
if [ -n "$FFMPEG" ]; then
	cp "$FFMPEG/LICENSE.txt" "$DIR/FFmpeg-LICENSE.txt" 2>/dev/null || true
fi

# (once each, writable: pyenv's libpython2.7 is read-only, and patchelf changes the copies below)
bring() { [ -e "$DIR/$(basename "$1")" ] || { cp -L "$1" "$DIR/" && chmod u+w "$DIR/$(basename "$1")"; }; }

# Every library the engine and the game core load from the build machine's own folders (Python's,
# FFmpeg's) beside them; then each looks beside itself first.
LIBPATH="$PY/lib${FFMPEG:+:$FFMPEG/lib}"
for f in "$DIR/oc4core" "$DIR"/libCvGameCoreDLL-*.so; do
	LD_LIBRARY_PATH="$LIBPATH" ldd "$f" | awk '/=> \// { print $3 }' | while read -r lib; do
		case "$lib" in
			"$PY"/*|"${FFMPEG:-/nonexistent}"/*) bring "$lib" ;;
		esac
	done
done
# Python's own modules: what they load from Python's prefix (pyenv's OpenSSL for _hashlib) too
for f in "$DIR"/python/lib/python2.7/lib-dynload/*.so; do
	LD_LIBRARY_PATH="$LIBPATH" ldd "$f" | awk '/=> \// { print $3 }' | while read -r lib; do
		case "$lib" in
			"$PY"/*) bring "$lib" ;;
		esac
	done
	chmod u+w "$f"
	patchelf --set-rpath '$ORIGIN/../../../..' "$f"
done
for f in "$DIR/oc4core" "$DIR"/*.so*; do
	patchelf --set-rpath '$ORIGIN' "$f"
done
if LD_LIBRARY_PATH= ldd "$DIR/oc4core" | grep "not found"; then
	echo "the engine still misses libraries" >&2
	exit 1
fi

# The icon, from the Windows one (vpk's AppImage needs a PNG)
python3 "$ROOT/tools/package/ico_to_png.py" "$ROOT/apps/oc4core/openciv4.ico" "$OUT/openciv4.png"
du -sh "$DIR"
