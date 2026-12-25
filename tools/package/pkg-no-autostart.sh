#!/bin/sh
# Takes the game's start out of the macOS installer that vpk makes: Velopack's postinstall script
# ends with `open OpenCiv4.app`, and a program started by the installer's script is what macOS
# reports to the player as running "in the background" (seen 2026-12-13 after installing beta.2).
# The script's cache cleanup is kept. The feed files name the .pkg but carry no checksum of it,
# and the .pkg is not signed, so it can be repacked after vpk.
#
#   tools/package/pkg-no-autostart.sh <OpenCiv4-osx-...-Setup.pkg>
set -eu
PKG="$1"
WORK="$(mktemp -d)"
pkgutil --expand "$PKG" "$WORK/x"
found=0
for script in "$WORK"/x/*.pkg/Scripts/postinstall; do
	[ -f "$script" ] || continue
	grep -v 'open "\$2/' "$script" > "$script.new"
	if cmp -s "$script" "$script.new"; then echo "no start line in $script" >&2; exit 1; fi
	cat "$script.new" > "$script"
	rm "$script.new"
	found=1
done
[ "$found" = 1 ] || { echo "no postinstall script in $PKG" >&2; exit 1; }
rm -f "$PKG"
pkgutil --flatten "$WORK/x" "$PKG"
rm -rf "$WORK"
echo "$PKG: the installer no longer starts the game"
