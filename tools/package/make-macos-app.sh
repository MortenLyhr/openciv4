#!/bin/sh
# Packs a macOS build as OpenCiv4.app: the engine, the game core, Python 2.7 (its library and its
# standard library) and FFmpeg's libraries inside the bundle, nothing loaded from Homebrew or the
# build machine. SDL3 is linked into the engine. No game or mod assets: the player has Beyond the
# Sword. The bundle is signed ad hoc only (see README, "Releases").
#
#   tools/package/make-macos-app.sh <build dir> <out dir> <version> [python 2.7 prefix]
set -eu
ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
BUILD="$(cd "$1" && pwd)"
OUT="$2"
VERSION="$3"
PY="${4:-$HOME/.pyenv/versions/2.7.18}"
TITLE="${TITLE:-OpenCiv4}"  # (another name and identifier: a program of its own beside OpenCiv4)
BUNDLE_ID="${BUNDLE_ID:-org.openciv4.OpenCiv4}"
APP="$OUT/$TITLE.app"
BIN="$APP/Contents/MacOS"
RES="$APP/Contents/Resources"  # (only code in MacOS: codesign wants the rest here)

for f in oc4core oc4start; do
	[ -x "$BUILD/bin/$f" ] || { echo "build it first: $BUILD/bin/$f" >&2; exit 1; }
done
rm -rf "$APP"
mkdir -p "$BIN" "$RES"

cp "$BUILD/bin/oc4core" "$BUILD/bin/oc4start" "$BIN/"
if [ -x "$BUILD/bin/oc4link" ]; then
	cp "$BUILD/bin/oc4link" "$BIN/"
	cp "$BUILD/bin/oc4link-LICENSES.txt" "$RES/"
else
	echo "no oc4link in $BUILD/bin: it is downloaded by who wants it (OC4_LINK_URL), or left out"
fi
cp "$BUILD"/gamecore/libCvGameCoreDLL-*.dylib "$BIN/"
[ -f "$OUT/mods.ini" ] && cp "$OUT/mods.ini" "$RES/"

# Python's standard library (the engine finds it in Resources/python), without tests and Tk
mkdir -p "$RES/python/lib"
rsync -a --exclude test --exclude tests --exclude lib-tk --exclude idlelib --exclude lib2to3 --exclude ensurepip \
	--exclude site-packages --exclude bsddb --exclude config --exclude '*.pyc' --exclude 'wininst-*.exe' --exclude '*.pyo' \
	"$PY/lib/python2.7" "$RES/python/lib/"
rm -f "$RES"/python/lib/python2.7/lib-dynload/_tkinter.so "$RES"/python/lib/python2.7/lib-dynload/_ctypes_test.so \
	"$RES"/python/lib/python2.7/lib-dynload/_testcapi.so
cp "$PY/lib/python2.7/LICENSE.txt" "$RES/python/LICENSE.txt"
# FFmpeg's licence (LGPL), when the workflow gives it: its libraries come in with the engine below
[ -n "${FFMPEG_LICENSE:-}" ] && cp "$FFMPEG_LICENSE" "$RES/FFmpeg-LICENSE.txt"

# Every library from outside the system into the bundle (Python, FFmpeg, their own), signed ad hoc
python3 "$ROOT/tools/package/bundle_macos.py" "$APP/Contents" "$PY/lib"

# The icon, from the Windows one
ICONSET="$OUT/openciv4.iconset"
rm -rf "$ICONSET" && mkdir -p "$ICONSET"
sips -s format png "$ROOT/apps/oc4core/openciv4.ico" --out "$OUT/openciv4.png" >/dev/null
for s in 16 32 128 256; do
	sips -z $s $s "$OUT/openciv4.png" --out "$ICONSET/icon_${s}x${s}.png" >/dev/null
done
iconutil -c icns "$ICONSET" -o "$RES/openciv4.icns"
rm -rf "$ICONSET"

# The oldest macOS the app says it runs on: the one the engine was built for (the workflow sets
# MACOSX_DEPLOYMENT_TARGET; a build without it is for the building Mac's own macOS)
MINOS="$(otool -l "$BIN/oc4core" | awk '$1 == "minos" { print $2; exit }')"
[ -n "$MINOS" ] || { echo "no minimum macOS version in $BIN/oc4core" >&2; exit 1; }

# The app starts the starter, which shows nothing itself, hence LSUIElement; the game it starts locked in
# puts itself in the Dock (SDL does that).
cat > "$APP/Contents/Info.plist" <<EOF
<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0">
<dict>
	<key>CFBundleExecutable</key><string>oc4start</string>
	<key>CFBundleIdentifier</key><string>$BUNDLE_ID</string>
	<key>CFBundleName</key><string>$TITLE</string>
	<key>CFBundleDisplayName</key><string>$TITLE</string>
	<key>CFBundleIconFile</key><string>openciv4</string>
	<key>CFBundlePackageType</key><string>APPL</string>
	<key>CFBundleShortVersionString</key><string>$VERSION</string>
	<key>CFBundleVersion</key><string>$VERSION</string>
	<key>LSMinimumSystemVersion</key><string>$MINOS</string>
	<key>LSApplicationCategoryType</key><string>public.app-category.strategy-games</string>
	<key>NSHighResolutionCapable</key><true/>
	<key>LSUIElement</key><true/>
</dict>
</plist>
EOF
codesign --force --sign - "$APP"
echo "$APP: $(du -sh "$APP" | cut -f1), for macOS $MINOS and later"
