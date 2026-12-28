#!/bin/bash
# chat.sh <save>: who is sent what somebody says in a hidden game: to all, to their team, to one player; with each for themselves, and with two of three in one team (ARENA)
. tools/spike/env.sh; O=$R/chat; rm -rf $O; mkdir -p $O; MARK=$(sed -n 's/.*"\([^"]*\)".*/\1/p' $(find ${MARKS:-$W/build/macos} -name RulesMark.h | head -1) | head -1)
cat > $O/team.py <<'P'
from CvPythonExtensions import *
gc = CyGlobalContext()
if gc.getPlayer(1).getTeam() != gc.getPlayer(2).getTeam():
	gc.getTeam(gc.getPlayer(1).getTeam()).meet(gc.getPlayer(2).getTeam(), False); gc.getTeam(gc.getPlayer(1).getTeam()).addTeam(gc.getPlayer(2).getTeam())
P
one() {
	mkfifo $O/in$1; OC4_MP_CHECK_SCRIPT=$2 OC4_DOCUMENTS=$O/server$1 OC --secret --serve $3 $O/game$1 --humans 3 --away 5 50 --load $SAVE < $O/in$1 > $O/server$1.log 2>&1 & S=$!
	exec 9> $O/in$1; for i in $(seq 100); do grep -aq 'server: ready' $O/server$1.log && break; sleep .3; done
	python3 tools/spike/${ASK:-chat}.py $3 "$MARK" $1; echo "exit $?"; exec 9>&-; wait $S
}
SAVE=$1; [ -n "$ASK" ] && { one $2 $W/tools/spike/nothing.py 2582; exit; } # (ASK=ask chat.sh <save> <leader>: ask.py instead)
one alone $W/tools/spike/nothing.py 2580; one team $O/team.py 2581
