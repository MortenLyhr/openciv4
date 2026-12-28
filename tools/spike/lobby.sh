#!/bin/bash
# lobby.sh <run> [case]: a hidden game through the real lobby: server, page and referee on this Mac (nothing leaves it), two players in Edge on the PN50 (lobby.mjs).
# PAGEDIR=<folder>: another page (page.mjs), for one of an earlier version
# First a place on the PC, then this Mac's server lane, and that only if it is free at once: nobody waits for one of the two while holding the other. What cannot
# be had is given back, and it begins again. pc.mjs takes the place by itself, so ours is given back right before; if somebody else got it, that is seen and the same.
pc() { WHO=referee "$HOME/Civ4-Native/testgames/shots/pn50/pn50.sh" "$@" 2> /dev/null | tr -d '\r'; }
if [ -z "$ONLY" ]; then
	export ONLY=$(mktemp -d); trap '[ -f $ONLY/place ] && pc unslot $(cat $ONLY/place) > /dev/null; [ -n "$L" ] && kill $L 2> /dev/null; rm -rf $ONLY' EXIT; trap 'exit 143' INT TERM
	while :; do
		rm -f $ONLY/*; until N=$(pc slot "browser tests" 20 | sed -n 's/^place \([12]\).*/\1/p'); [ -n "$N" ]; do sleep 20; done; echo $N > $ONLY/place
		bash "$HOME/Civ4-Native/tools/hex/lane.sh" server referee bash "$0" "$@" & L=$!
		sleep 8; [ -f $ONLY/lane ] || { touch $ONLY/gone; kill $L; wait $L; L=; pc unslot $N > /dev/null; rm -f $ONLY/place; sleep 30; continue; }
		wait $L; E=$?; L=; [ $E = 75 ] || exit $E; echo "somebody else got the PC: again"; sleep 20
	done
fi
[ -f $ONLY/gone ] && exit 75; touch $ONLY/lane
. tools/spike/env.sh; O=$R/$1; T=$H/tools/mp/server-tests; export CIV WHO=referee; rm -rf $O; mkdir -p $O
PORTS_DIR=$(mktemp -d); export PORTS_DIR # (the page on any free port)
node $T/static.mjs ${PAGEDIR:-$W/build/page} 8730 & K="$!"; node $T/standin.mjs & K="$K $!"
$W/build/server-test/oc4server --data $O/data --listen 127.0.0.1:8733 --steam-at http://localhost:8731/openid/login --discord-at http://localhost:8731 --pages http://localhost:8730 > $O/server.log 2>&1 & K="$K $!"
for i in $(seq 40); do curl -s -o /dev/null http://127.0.0.1:8733/api/v1/me && break; sleep .3; done
pc unslot $(cat $ONLY/place) > /dev/null; rm -f $ONLY/place
node tools/spike/lobby.mjs $O $(cat $O/data/setup-key) ${2:-hidden} > $O/run.log 2>&1 & M=$!
while kill -0 $M 2> /dev/null; do grep -q "^the PC is taken" $O/run.log && { kill $M $K; exit 75; }; sleep 1; done
wait $M; E=$?; cat $O/run.log; kill $K; exit $E
