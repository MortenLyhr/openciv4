#!/bin/bash
# lobby.sh <run> [case]: a hidden game through the real lobby: server, page and referee on this Mac (nothing leaves it), two players in Edge on the PN50 (lobby.mjs).
# PAGEDIR=<folder>: another page (page.mjs), for one of an earlier version
# (first a place on the PC that nobody else is next for, with nothing held here meanwhile: others need the lane to finish theirs. With the lane, one look
# more: when somebody took the PC while this waited for the lane, it gives the lane back and begins again, or each would wait for the other)
taken() { local S; S=$(WHO=referee $HOME/Civ4-Native/testgames/shots/pn50/pn50.sh status); ! grep -q 'place . *: free' <<< "$S" || grep '^next turn' <<< "$S" | grep -vqE 'next turn: *(referee|none|free|$)' || ! grep -q 'lock: free' <<< "$S"; }
if [ -z "$ONLY" ]; then
	while :; do
		while taken; do sleep 20; done
		ONLY=1 bash "$HOME/Civ4-Native/tools/hex/lane.sh" server referee bash "$0" "$@"; E=$?; [ $E = 75 ] || exit $E
	done
fi
taken && exit 75
. tools/spike/env.sh; O=$R/$1; T=$H/tools/mp/server-tests; export CIV WHO=referee; rm -rf $O; mkdir -p $O
PORTS_DIR=$(mktemp -d); export PORTS_DIR # (the page on any free port)
node $T/static.mjs ${PAGEDIR:-$W/build/page} 8730 & K="$!"; node $T/standin.mjs & K="$K $!"
$W/build/server-test/oc4server --data $O/data --listen 127.0.0.1:8733 --steam-at http://localhost:8731/openid/login --discord-at http://localhost:8731 --pages http://localhost:8730 > $O/server.log 2>&1 & K="$K $!"
for i in $(seq 40); do curl -s -o /dev/null http://127.0.0.1:8733/api/v1/me && break; sleep .3; done
node tools/spike/lobby.mjs $O $(cat $O/data/setup-key) ${2:-hidden}; E=$?; kill $K; exit $E
