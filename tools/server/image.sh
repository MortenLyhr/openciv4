#!/bin/bash
# image.sh <out folder> <oc4server> <folder with oc4core for Linux> <the browser version's bin> [<mods folder>]: stages what the Dockerfile
# copies. Only what is ours or a mod's goes in; anything that looks like the game's own files stops it.
set -euo pipefail
HERE="$(cd "$(dirname "$0")" && pwd)"; OUT=$1
rm -rf "$OUT"; mkdir -p "$OUT/mods"
cp "$HERE/Dockerfile" "$HERE/compose.yaml" "$OUT/"; cp "$2" "$OUT/server"; rsync -a "$3/" "$OUT/game/"
rsync -a --include /openciv4.html --include /openciv4.js --include /openciv4.wasm --include /openciv4.data --include '/*.js' --include '/mod/***' --include '/packs/***' --exclude '*' "$4/" "$OUT/web/"
rm -f "$OUT"/web/oc4core.* "$OUT"/web/mod/oc4core.*
if [ -z "${ART:-}" ]; then # (art packs only with ART=1: they are others' work, named and asked first)
	rm -f "$OUT"/web/packs/art*.pack
	python3 -I -c 'import json, sys; p = sys.argv[1]; d = json.load(open(p)); d.pop("art", None); json.dump(d, open(p, "w"))' "$OUT/web/packs/packs.json"
fi
[ -n "${5:-}" ] && rsync -a --exclude '*.dylib' --exclude '*.dll' --exclude '*.pyc' "$5/" "$OUT/mods/"
if find "$OUT" -path '*Beyond the Sword/Assets*' -o -iname '*.fpk' -o -iname '*.exe' -o -iname '*.dll' | grep .; then echo "these are not ours to hand out" >&2; exit 1; fi
du -sh "$OUT"
