#!/bin/bash
# lobby.sh <run> [case]: a hidden game through the real lobby: server, page and referee on this Mac (nothing leaves it), two players in Edge on the PN50 (lobby.mjs).
# PAGEDIR=<folder>: another page (page.mjs), for one of an earlier version
. tools/spike/env.sh; O=$R/$1; T=$H/tools/mp/server-tests; export CIV WHO=referee; rm -rf $O; mkdir -p $O
while lsof -nP -iTCP:8730 -iTCP:8731 -iTCP:8733 -sTCP:LISTEN >/dev/null || ! WHO=referee $H/testgames/shots/pn50/pn50.sh status | grep -q 'lock: free'; do sleep 10; done # (another session's test)
node $T/static.mjs ${PAGEDIR:-$W/build/page} 8730 & K="$!"; node $T/standin.mjs & K="$K $!"
$W/build/server-test/oc4server --data $O/data --listen 127.0.0.1:8733 --steam-at http://localhost:8731/openid/login --discord-at http://localhost:8731 --pages http://localhost:8730 > $O/server.log 2>&1 & K="$K $!"
for i in $(seq 40); do curl -s -o /dev/null http://127.0.0.1:8733/api/v1/me && break; sleep .3; done
node tools/spike/lobby.mjs $O $(cat $O/data/setup-key) ${2:-hidden}; E=$?; kill $K; exit $E
