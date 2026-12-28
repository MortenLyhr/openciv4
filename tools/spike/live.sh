#!/bin/bash
# (VACANT=0: seat 0 is the AI's; LOOK=1: the host shows the game too, and it is checked that looking changes nothing: OC4_CHECK_LOOK) live.sh <run> <seconds> [players] [serve options]: a referee's host that alone plays the game, and offscreen players who are shown their part
. tools/spike/env.sh; O=$R/$1; SEC=$2; N=${3:-2}; shift 3; rm -rf $O; mkdir -p $O; [ -n "$FROM" ] && cp "$FROM" $O/game.CivBeyondSwordSave; [ "$HIDE" = 0 ] || SECRET=--secret; export OC4_SPIKE_DIR=$W/tools/spike OC4_SAVE_SHOWN=1 OC4_CHECK_VIEWS=1; PORT=${PORT:-2497}
START="$*"; [ -n "$FROM" ] && START="--load $FROM"; [ -z "$START" ] && START="--map Continents --size SMALL --seed 7"
[ -n "$OC4_PLAY_HARD" ] && export OC4_PLAY_NO_ARENA=1 OC4_ARENA_FROM=$W/tools/mp/play.py ARENA=$W/tools/spike/arena.py
mkfifo $O/in; [ -n "$ADVICE" ] && export OC4_ADVICE=$O/server.advice; OC4_CHECK_LOOK=${LOOK:+${CHECKS-1}} OC4_LOOK_SCRIPT=$LOOKSCRIPT OC4_SHOT_EVERY=${LOOK:+10} OC4_MP_CHECK_SCRIPT=${ARENA:-$W/tools/spike/nothing.py} OC4_DOCUMENTS=$O/server OC ${LOOK:+--play --view-size 1280x800 --view-seconds $((SEC + 60)) --screenshot $O/watch.png ${LOOKKEYS:+--keys $LOOKKEYS}} $SECRET --serve $PORT $O/game.CivBeyondSwordSave --humans $((N + ${VACANT:+1}+0)) --away 5 50 $START < $O/in > $O/server.log 2>&1 & S=$!
exec 9> $O/in
until grep -aq 'server: ready' $O/server.log || ! kill -0 $S 2>/dev/null; do sleep .3; done
[ -n "$VACANT" ] && echo "vacant $VACANT" >&9 # (that seat is the AI's; the players sit after it)
[ -n "$OC4_PLAY_HARD" ] && KEYS="--keys $(head -c 20000 /dev/zero | tr '\0' .)" # (a key that does nothing: each window is answered with its first button)
for i in $(seq $N); do
	[ -n "$ADVICE" ] && export OC4_ADVICE=$O/p$i.advice
	OC4_INFO_TRUE= OC4_DOCUMENTS=$O/p$i OC4_MP_CHECK_SCRIPT=$W/${PLAY:-tools/mp/play.py} OC4_PLAY_LOG2=$O/p$i.orders OC4_PLAY_FACTS=$O/p$i.facts OC4_PLAY_SEED=$i OC4_PLAY_BREAK=-1 \
	OC --play $KEYS --view-size 1280x800 --view-seconds $SEC --screenshot $O/p$i.png ${SAVES:+--save $O/p$i.CivBeyondSwordSave} ${VACANT:+--seat $((VACANT + i))} --join 127.0.0.1:$PORT > $O/p$i.log 2>&1 & P="$P $!"
done
wait $P; exec 9>&-; wait $S; echo "server exit $?"
for f in $O/server.log $O/p*.log; do echo "== $f"; grep -aE 'rror|Traceback|Segm|signal|broke|refused|healed|apart|not the same|crash|does not match|player view:|has left|watching|POKE|linked|seat [0-9]* left' $f | sort | uniq -c | sort -rn | head -5; done
grep -a server-status $O/server.log | tail -1 | cut -c1-300; ls -la $O | awk '{print $5,$9}' | grep -v '^64'
python3 - $O <<'P'
import re,sys,glob
o=sys.argv[1]; med=lambda v:(sorted(v)[len(v)//2],max(v)) if v else None
t=open(o+'/server.log',errors='replace').read(); v=re.findall(r'view (\d+) to seat (\d+), turn (\d+): (\d+) bytes, change (\d+), ([\d.]+) ms \(([\d.]+)',t)
print('host: views',len(v),'change bytes median/max',med([int(x[4]) for x in v]),'sum',sum(int(x[4]) for x in v),'ms median/max',med([float(x[5]) for x in v]))
for f in sorted(glob.glob(o+'/p*.log')):
	s=re.findall(r'shown (\d+) views at frame \d+, turn (\d+): (\d+) bytes came, ([\d.]+) ms to unpack, ([\d.]+) ms to take',open(f,errors='replace').read())
	print(f[-6:],'shown',len(s),'last turn',s[-1][1] if s else None,'unpack ms',med([float(x[3]) for x in s]),'take ms',med([float(x[4]) for x in s]))
P
