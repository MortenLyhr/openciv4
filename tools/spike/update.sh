#!/bin/bash
# update.sh <run>: a hidden game updated to a newer version and put back, with the referee's page hosting (update.mjs), in this Mac's hidden Edge; nothing leaves the Mac.
# OLD=<page>: the version before; TREE=<worktree>: whose build, with another rules' mark, becomes the next version (NEXT). AGAIN=1: the pages of the last run.
# The ports are the run's own; the server lane is for the Mac's sake.
[ -n "$ONLY" ] || { ONLY=1 exec bash "$HOME/Civ4-Native/tools/hex/lane.sh" server referee env ONLY=1 bash "$0" "$@"; }
. tools/spike/env.sh; O=$R/$1; T=$H/tools/mp/server-tests; K=$R/update-pages; TREE=${TREE:-$H/src/oc4-final} OLD=${OLD:-$H/testgames/hetzner/page-0.10.0-final}; export NEXT=${NEXT:-0.11.0} WHO=referee OC4_ON=mac; unset ONLY
TEST=x; . $T/versions-ports.sh; LISTEN=127.0.0.1:$DOOR; PORTS_DIR=$(mktemp -d); export PORTS_DIR LISTEN
if [ -z "$AGAIN" ]; then
	rm -rf $K; mkdir -p $K/build; cp -Rc $OLD $K/old; cp -Rc $TREE/build/web-server/bin $K/build/bin; cp -R $TREE/build/web-server/generated $K/build/generated; cp -R $TREE/tools/server $K/tools
	node - $K <<'J' || exit 1
const fs=require('fs'),K=process.argv[2],h=K+'/build/generated/RulesMark.h',mark=/"(\w+)"/.exec(fs.readFileSync(h,'utf8'))[1],other='f'.repeat(16); fs.writeFileSync(h,fs.readFileSync(h,'utf8').replace(mark,other));
for(const f of ['openciv4.wasm','mod/openciv4.wasm']){const p=K+'/build/bin/'+f,b=fs.readFileSync(p);let n=0;for(let i=b.indexOf(mark);i>=0;i=b.indexOf(mark,i))b.write(other,i),++n;if(!n)throw new Error('no mark in '+f);fs.writeFileSync(p,b);}
J
	node $K/tools/releases.mjs $K/build/bin $NEXT || exit 1
	node $K/tools/page.mjs $K/build/bin $K/new --before $K/old http://localhost:$DOOR || exit 1
fi
for p in old new; do echo "[\"http://localhost:$DOOR\"]" > $K/$p/servers.json; done
rm -rf $O; mkdir -p $O; ( cd $TREE/apps/oc4server && $H/tools/mp/go/bin/go build -o $O/oc4server . ) || exit 1
node $T/versions-site.mjs 8730 $K/old $K/new > $O/site.log 2>&1 & S=$!; bash $T/versions-serve.sh $O & S="$S $!"
trap 'kill $S 2> /dev/null' EXIT; trap 'exit 1' TERM INT
for i in $(seq 60); do [ -e $O/up ] && [ -s $PORTS_DIR/8730 ] && break; sleep .5; done
export RULES="MAP localhost:8730 127.0.0.1:$(cat $PORTS_DIR/8730)"
node tools/spike/update.mjs $O > $O/run.log 2>&1; E=$?; cat $O/run.log; exit $E
