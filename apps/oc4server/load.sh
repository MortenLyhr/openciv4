#!/bin/bash
# load.sh <processors> <most games at once> [OC4_LOAD_GAMES=50 ...]: load_test.go against this server in a container as compose.yaml limits it,
# on this computer only. OC4_LOAD_GAMES, _SECONDS, _SAVE (bytes), _TURN_LEAST and _TURN_MOST (seconds), _PEOPLE (in the lobby), _LISTED (games in the
# list), _ONE_HOUSE=1 (all those people from one address). GO=<the go program> if it is not in the path, IMAGE=<a server's image to put it into>.
set -euo pipefail
cd "$(dirname "$0")"; CPUS=$1; MOST=$2; shift 2; T=$(mktemp -d); IMAGE=${IMAGE:-openciv4-server:arm64}
clean() { docker rm -fv oc4-load-server oc4-load-client; docker network rm oc4-load; } > /dev/null 2>&1
trap 'clean || true; rm -rf "$T"' EXIT; clean || true
export CGO_ENABLED=0; ARCH=$(docker image inspect -f '{{.Architecture}}' "$IMAGE"); mkdir "$T/data"
OC4_LOAD_DATA="$T/data" "${GO:-go}" test -run '^TestLoadData$' -count=1 . > /dev/null
GOOS=linux GOARCH=$ARCH "${GO:-go}" build -trimpath -ldflags "-s -w" -o "$T/server" .
GOOS=linux GOARCH=$ARCH "${GO:-go}" test -c -o "$T/load.test" .
docker network create oc4-load > /dev/null
docker create --name oc4-load-server --network oc4-load --user 0 --init --cpus "$CPUS" -m 512m --memory-swap 512m --pids-limit 256 -e GOMEMLIMIT=400MiB \
	-v "$T/server:/opt/openciv4/server:ro" "$IMAGE" --behind-cloudflare --most "$MOST" --disk 5 > /dev/null
docker cp -q "$T/data/." oc4-load-server:/data
docker start oc4-load-server > /dev/null; sleep 2
WORDS=(); for word in "$@"; do WORDS+=(-e "$word"); done
echo "$CPUS processors, at most $MOST games, $*; this computer:$(uptime | sed 's/.*averages*//')"
docker run --rm --name oc4-load-client --network oc4-load --user 0 --cgroupns host -v /sys/fs/cgroup:/cg:ro -v "$T/load.test:/load.test:ro" -e OC4_LOAD=http://oc4-load-server:8710 \
	-e OC4_LOAD_CGROUP="/cg/docker/$(docker inspect -f '{{.Id}}' oc4-load-server)" ${WORDS[@]+"${WORDS[@]}"} --entrypoint /load.test "$IMAGE" -test.run '^TestLoad$' -test.v -test.timeout 10m
