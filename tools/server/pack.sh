#!/bin/bash
# pack.sh <version> <image name> <out.tgz> [arm64|amd64]: the server as an image file that release.sh takes: built for Linux on the
# given processor (default arm64), saying <version> at /api and with --version. GO=<the go program> if it is not the one in the path.
set -euo pipefail
HERE="$(cd "$(dirname "$0")" && pwd)"; V=$1; NAME=$2; OUT=$3; ARCH=${4:-arm64}; T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
case $NAME in *:*) ;; *) NAME=$NAME:latest;; esac
for a in amd64 arm64; do (cd "$HERE/../../apps/oc4server" && CGO_ENABLED=0 GOOS=linux GOARCH=$a "${GO:-go}" build -trimpath -ldflags "-s -w -X main.version=$V" -o "$T/bin/server-$a" .); done
"$HERE/image.sh" "$T/stage" "$T/bin" > /dev/null
docker build -q --platform "linux/$ARCH" -t "$NAME" "$T/stage" > /dev/null
docker save "$NAME" | gzip > "$OUT"; echo "$OUT: $NAME, version $V, linux/$ARCH, $(( $(wc -c < "$OUT") >> 20 )) MB"
