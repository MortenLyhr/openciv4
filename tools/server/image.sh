#!/bin/bash
# image.sh <out folder> <folder with server-amd64 and server-arm64>: stages what the Dockerfile copies: the server and an empty data folder. No game, no mods.
set -euo pipefail
HERE="$(cd "$(dirname "$0")" && pwd)"; OUT=$1
rm -rf "$OUT"; mkdir -p "$OUT/data"
cp "$HERE/Dockerfile" "$HERE/compose.yaml" "$2"/server-{amd64,arm64} "$OUT/"
du -sh "$OUT"
