#!/bin/bash
# release.sh: puts a new version of the server in place of the one that runs, on the machine itself, and puts the one before back by
# itself if the new one is no good. It lies beside compose.yaml and .env (docs/server-releases-plan.md). Games that are being played stand
# still for a few seconds and go on: their pages are told of the update and link again by themselves.
#
#   release.sh release <version> [image.tgz]   the image (docker save | gzip; default image.tgz here) has to say that it is <version>
#   release.sh back [--with-data]              the version before again, by hand
#   release.sh status                          what runs, and what is kept
#
# It ends with one line "RESULT ...", and with 0: the wanted version runs and is well. 1: it was no good, the one before runs again and is
# well. 2: neither is so: somebody has to look. Nothing of the server's log is printed, here or in a failure: the log has the setup link.
#
# What it checks before it says a version is well, for at most WAIT seconds (30): the server says so itself (--healthy; that within 10
# seconds), it says the wanted version at /api on this machine, and, with ADDRESS in .env, the same from outside. ALSO in .env (addresses with a space
# between): other pages on this machine that answered 200 before the update have to do so after it.
# The list of accounts and games is copied aside while the server is stopped, and put back with the version before: a newer server may
# have changed its form. The saves are files that a server only adds to: they stay as they are.
set -uo pipefail
cd "$(dirname "$0")" || exit 2
say() { echo "$(date -u +%H:%M:%S) $*"; }
env_of() { [ -f .env ] && sed -n "s/^$1=//p" .env | tail -1 | sed -e 's/^"\(.*\)"$/\1/' -e "s/^'\(.*\)'\$/\1/"; }
IMAGE=$(env_of IMAGE); IMAGE=${IMAGE:-openciv4-server}; case $IMAGE in *:*) ;; *) IMAGE=$IMAGE:latest;; esac
NAME=${IMAGE%:*}; PORT=$(env_of PORT); PORT=${PORT:-8710}; ADDRESS=$(env_of ADDRESS); ALSO=$(env_of ALSO); WAIT=${WAIT:-30}; MOST=${MOST:-100}
dc() { docker compose "$@"; }
tool() { docker run --rm --network none -v "$VOLUME:/data" "$@" 2>&1; } # (the server's own program, for its one-off jobs)
has() { docker image inspect "$1" > /dev/null 2>&1; }
id_of() { docker image inspect -f '{{.Id}}' "$1" 2>/dev/null; }
says() { curl -s -m 4 "$1/api" 2>/dev/null | sed -n 's/.*"server":"\([^"]*\)".*/\1/p'; }
runs() { local v; v=$(says "http://127.0.0.1:$PORT"); echo "${v:-none}"; }
code() { curl -s -m 8 -o /dev/null -w '%{http_code}' "$1" 2>/dev/null; }

# well <version> <seconds>: waits until the server that runs is well and says <version> ("" = any), also from outside
well() {
	local want=$1 until=$(( $(date +%s) + $2 )) soon=$(( $(date +%s) + ($2 < 10 ? $2 : 10) )) why
	while :; do
		why=""
		if ! dc exec -T server /opt/openciv4/server --healthy > /dev/null 2>&1; then why="the server does not say that it is well"
			[ "$(date +%s)" -ge "$soon" ] && { say "No good: $why."; return 1; } # (a server that starts is well in a second or two)
		elif [ -n "$want" ] && [ "$(runs)" != "$want" ]; then why="it says version $(runs), not $want"
		elif [ -n "$ADDRESS" ] && [ "$(code "$ADDRESS/api/v1/me")" != 200 ]; then why="$ADDRESS does not answer from outside"
		elif [ -n "$ADDRESS" ] && [ -n "$want" ] && [ "$(says "$ADDRESS")" != "$want" ]; then why="$ADDRESS does not say version $want"
		else for a in $OTHERS; do [ "$(code "$a")" = 200 ] || why="$a does not answer any more"; done; fi
		[ -z "$why" ] && return 0
		[ "$(date +%s)" -ge "$until" ] && { say "No good: $why."; return 1; }
		sleep 1
	done
}
stop() { dc stop -t 12 server > /dev/null 2>&1; } # (the server tells the pages, finishes the saves that are arriving and writes down who hosts)
start() { dc up -d --no-deps server > "$TMP/up" 2>&1 || { say "The server could not be started: $(tail -1 "$TMP/up")"; return 1; }; }
# put_back <image that goes> <with the data: 1>: the version before in place again
put_back() {
	stop
	if [ "$2" = 1 ]; then
		if tool "$NAME:before" --data /data --put-data-back > "$TMP/back" || tool "$1" --data /data --put-data-back > "$TMP/back"; then say "The list of accounts and games is as it was at the update again."
		else say "The list of accounts and games could not be put back: $(tail -1 "$TMP/back")"; fi
	fi
	docker tag "$1" "$NAME:failed" 2>/dev/null; docker tag "$NAME:before" "$IMAGE" || return 1
	start || return 1
	well "" "$WAIT"
}
result() { say "RESULT $1"; exit "$2"; }

WHAT=${1:-}; TMP=$(mktemp -d) || exit 2; trap 'rm -rf "$TMP"; rmdir release.lock 2>/dev/null' EXIT
if [ "$WHAT" = status ]; then
	trap 'rm -rf "$TMP"' EXIT
	echo "runs: version $(runs), $(dc exec -T server /opt/openciv4/server --healthy > /dev/null 2>&1 && echo well || echo NOT WELL)"
	[ -n "$ADDRESS" ] && echo "from outside: $ADDRESS says version $(v=$(says "$ADDRESS"); echo "${v:-nothing}")"
	for t in "$IMAGE" "$NAME:before" "$NAME:failed"; do has "$t" && echo "$t: $(docker run --rm --network none "$t" --version 2>/dev/null | head -1 | grep . || echo "a version that does not say which"), made $(docker image inspect -f '{{.Created}}' "$t" | cut -c1-16)"; done
	[ -d release.lock ] && echo "An update is being made right now (or one was broken off: then remove the folder release.lock)."
	exit 0
fi
[ "$WHAT" = release ] || [ "$WHAT" = back ] || { sed -n '2,9p' "$0" | cut -c3-; exit 2; }
# (one at a time)
mkdir release.lock 2>/dev/null || { trap 'rm -rf "$TMP"' EXIT; say "Another update is being made (the folder release.lock is there). Nothing done."; result "nothing done: $(runs) runs" 2; }
VOLUME=$(docker inspect -f '{{range .Mounts}}{{if eq .Destination "/data"}}{{.Name}}{{end}}{{end}}' "$(dc ps -aq server 2>/dev/null | head -1)" 2>/dev/null)
OTHERS=""; for a in $ALSO; do [ "$(code "$a")" = 200 ] && OTHERS="$OTHERS $a" || say "$a does not answer now, before anything is done: it is not looked at."; done
WAS=$(runs)

if [ "$WHAT" = back ]; then
	has "$NAME:before" || { say "No version before this one is kept."; result "nothing done: $WAS runs" 2; }
	[ "$(id_of "$NAME:before")" = "$(id_of "$IMAGE")" ] && { say "The version before is the one that runs."; result "nothing done: $WAS runs" 2; }
	[ -n "$VOLUME" ] || { say "No server is set up here yet."; result "nothing done" 2; }
	docker tag "$IMAGE" "$NAME:going"; WITH=0; [ "${2:-}" = --with-data ] && WITH=1
	say "Version $WAS goes, the one before comes back$([ $WITH = 1 ] && echo ", with the list of accounts and games as it was at the update")."
	if put_back "$NAME:going" $WITH; then docker rmi "$NAME:going" > /dev/null 2>&1; result "back: $(runs) runs" 0; fi
	docker rmi "$NAME:going" > /dev/null 2>&1
	[ $WITH = 0 ] && say "The version before may not be able to read what the newer one wrote. \"release.sh back --with-data\" also puts the list of accounts and games back as it was at the update: accounts and games made since are lost then, saves are not."
	result "down: the version before is not well either" 2
fi

VERSION=${2:-}; FILE=${3:-image.tgz}
[ -n "$VERSION" ] || { say "Which version? release.sh release <version>"; result "nothing done: $WAS runs" 2; }
[ -f "$FILE" ] || { say "There is no $FILE."; result "nothing done: $WAS runs" 2; }
[ "$(( $(wc -c < "$FILE") >> 20 ))" -lt "$MOST" ] || { say "$FILE is over $MOST MB: that is not the server."; result "nothing done: $WAS runs" 2; }
# The new image, looked at before anything is stopped: one that is not the wanted version never gets to run.
# (what the file names itself, read before Docker takes it: a file with another name in it, or with several, would put itself in the
# place of another image on this machine)
TAGS=$(gzip -dc "$FILE" 2>/dev/null | tar -xOf - manifest.json 2>/dev/null | grep -o '"RepoTags":\[[^]]*\]' | tr -d ' ')
[ "$TAGS" = "\"RepoTags\":[\"$IMAGE\"]" ] || { say "$FILE is not one image named $IMAGE."; result "nothing done: $WAS runs" 2; }
HAD=$(id_of "$IMAGE"); [ -n "$HAD" ] && docker tag "$IMAGE" "$NAME:had"
undo() { if [ -n "$HAD" ]; then docker tag "$NAME:had" "$IMAGE"; docker rmi "$NAME:had" > /dev/null 2>&1; fi; }
LOADED=$(gzip -dc "$FILE" 2>/dev/null | docker load -q 2>&1 | sed -n 's/^Loaded image: //p')
[ "$LOADED" = "$IMAGE" ] || { say "$FILE could not be loaded as the image $IMAGE."; undo; result "nothing done: $WAS runs" 2; }
IS=$(docker run --rm --network none "$IMAGE" --version 2>/dev/null | head -1)
[ "$IS" = "$VERSION" ] || { say "The image says that it is version \"$IS\", not $VERSION."; undo; result "nothing done: $WAS runs" 2; }
[ -n "$HAD" ] && [ "$(id_of "$IMAGE")" = "$HAD" ] && [ "$WAS" = "$VERSION" ] && { docker rmi "$NAME:had" > /dev/null 2>&1; say "Version $VERSION runs already."; result "live: $VERSION runs" 0; }
if [ -z "$VOLUME" ] || [ -z "$HAD" ]; then # (the first time on a machine: nothing to keep, nothing to go back to)
	[ -n "$HAD" ] && docker rmi "$NAME:had" > /dev/null 2>&1
	say "No server ran here before: version $VERSION is started."
	start && well "$VERSION" "$WAIT" && result "live: $VERSION runs" 0
	result "down: version $VERSION does not run well, and there is none before it" 2
fi
docker tag "$NAME:had" "$NAME:before"; docker rmi "$NAME:had" > /dev/null 2>&1

say "Version $WAS stops, version $VERSION starts. Games stand still meanwhile."
FROM=$(date +%s); stop
if ! tool "$IMAGE" --data /data --keep-data > "$TMP/keep"; then
	say "The list of accounts and games could not be copied aside ($(tail -1 "$TMP/keep")): the update is not made."
	docker tag "$IMAGE" "$NAME:failed"; docker tag "$NAME:before" "$IMAGE"; start && well "" "$WAIT" && result "back: $(runs) runs, nothing was changed" 1
	result "down: version $WAS does not come up again" 2
fi
if start && well "$VERSION" "$WAIT"; then
	say "Version $VERSION is well, $(( $(date +%s) - FROM )) s after the one before stopped. The one before is kept (release.sh back)."
	docker rmi "$NAME:failed" > /dev/null 2>&1
	result "live: $VERSION runs" 0
fi
say "Version $VERSION is taken away again and the one before put back."
docker tag "$IMAGE" "$NAME:going"
if put_back "$NAME:going" 1; then docker rmi "$NAME:going" > /dev/null 2>&1; say "The image that was no good is kept as $NAME:failed."; result "back: $(runs) runs again, $(( $(date +%s) - FROM )) s after it stopped" 1; fi
docker rmi "$NAME:going" > /dev/null 2>&1
result "down: neither version $VERSION nor the one before runs well" 2
