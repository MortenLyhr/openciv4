#!/bin/bash
# image.sh <out folder> <folder with server-amd64 and server-arm64> <the browser version's bin>: stages what the Dockerfile copies. Only what is ours or a mod's goes in; anything that looks like the game's own files stops it.
set -euo pipefail
HERE="$(cd "$(dirname "$0")" && pwd)"; OUT=$1
rm -rf "$OUT"; mkdir -p "$OUT/data"
cp "$HERE/Dockerfile" "$HERE/compose.yaml" "$2"/server-{amd64,arm64} "$OUT/"
rsync -a --include /openciv4.html --include /openciv4.js --include /openciv4.wasm --include /openciv4.data --include '/*.js' --include '/mod/***' --include '/packs/***' --exclude '*' "$3/" "$OUT/web/"
rm -f "$OUT"/web/oc4core* "$OUT"/web/mod/oc4core*
node "$HERE/art.mjs" "$OUT/web/packs"
if find "$OUT" -path '*Beyond the Sword/Assets*' -o -iname '*.fpk' -o -iname '*.exe' -o -iname '*.dll' | grep .; then echo "these are not ours to hand out" >&2; exit 1; fi
node "$HERE/pack.mjs" "$OUT/web"
du -sh "$OUT"
