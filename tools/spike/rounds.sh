#!/bin/bash
# (VACANT=0: seat 0 is the AI's) rounds.sh <run> <seconds> <players> <ms one way on the line> [save]: how long a round takes, from the last player's End Turn to each player's picture of the new turn,
# and an order until it is seen. A referee and offscreen players here, each player over a line with a delay (line.py). RATE=<Mbit/s towards a player>
. tools/spike/env.sh; O=$R/$1; SEC=$2; N=$3; MS=$4; rm -rf $O; mkdir -p $O; PORT=${PORT:-2520}; export OC4_TIMES=1 OC4_SPIKE_DIR=$W/tools/spike OC4_SAVE_SHOWN=1
[ -n "$5" ] && { cp "$5" $O/game.CivBeyondSwordSave; START="--load $5"; } || START="--map Continents --size ${SIZE:-SMALL} --seed 7"
mkfifo $O/in; OC4_DOCUMENTS=$O/server OC --secret --serve $PORT $O/game.CivBeyondSwordSave --humans $((N + ${VACANT:+1}+0)) --away 5 50 $START < $O/in > $O/server.log 2>&1 & S=$!
exec 9> $O/in; for i in $(seq 200); do grep -aq 'server: ready' $O/server.log && break; kill -0 $S || break; sleep .3; done
[ -n "$VACANT" ] && echo "vacant $VACANT" >&9
python3 tools/spike/line.py $((PORT + 1)) $PORT $MS $RATE & L=$!; sleep .4
for i in $(seq $N); do OC4_DOCUMENTS=$O/p$i OC4_MP_CHECK_SCRIPT=$W/tools/spike/rounder.py OC --play --view-size 640x400 --view-seconds $SEC ${VACANT:+--seat $((VACANT + i))} --join 127.0.0.1:$((PORT + 1)) > $O/p$i.log 2>&1 & P="$P $!"; done
wait $P; exec 9>&-; for i in $(seq 40); do kill -0 $S 2>/dev/null || break; sleep .3; done; kill $S $L 2>/dev/null; python3 tools/spike/rounds.py $O $N $MS
