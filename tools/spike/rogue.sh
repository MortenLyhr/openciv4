#!/bin/bash
# rogue.sh <save>: a player who does not play fair against a referee's host (tools/mp/rogue.py): orders no honest program sends, and ones that are sound but
# that nobody offered it (a free tech, a leader's help, peace made alone, a vassal, all of a leader's gold). The host must leave each out and play on.
. tools/spike/env.sh; O=$R/rogue; rm -rf $O; mkdir -p $O; cp "$1" $O/game.CivBeyondSwordSave; PORT=${PORT:-2560}; MARK=$(sed -n 's/.*"\([^"]*\)".*/\1/p' $(find $W/build/macos -name RulesMark.h | head -1) | head -1)
python3 - > $O/rogue.py <<'P'
s = open('tools/mp/rogue.py').read()
s = s.replace("waiting = list(orders.items())", """LEADER = 3
for tech in range(40, 60): orders['tech %d for nothing' % tech] = b'\\1' + i32(seat, RESEARCH, seat, 1) + FLAG + i32(tech)
for event, name in ((3, 'help'), (5, 'a demand'), (8, 'a faith'), (10, 'a civic'), (12, 'a war')): orders['the answer to ' + name + ' nobody asked for'] = b'\\2' + i32(seat, LEADER, event, 2, 0)
orders['peace made alone'] = b'\\1' + i32(seat, CHANGE_WAR, seat, LEADER) + b'\\0'
orders['a vassal'] = b'\\1' + i32(seat, CHANGE_WAR + 1, seat, LEADER, 1)
waiting = list(orders.items())""", 1)
s = s.replace("frames = back", "send(12)  # (the game is loaded)\nframes = back", 1)
s = s.replace("frames % 10 == 0 and waiting", "frames % 5 == 0 and waiting").replace("if not back and not waiting and goodBack and", "if not back and not waiting and")
print(s)
P
mkfifo $O/in; OC4_DOCUMENTS=$O/server OC --secret --serve $PORT $O/game.CivBeyondSwordSave --humans 2 --away 5 50 --vacant 1 --load $1 < $O/in > $O/server.log 2>&1 & S=$!
exec 9> $O/in; for i in $(seq 100); do grep -aq 'server: ready' $O/server.log && break; sleep .3; done; echo "vacant 1" >&9
python3 $O/rogue.py $PORT 25 "$MARK"; echo "rogue exit $?"; exec 9>&-; wait $S; echo "server exit $?"; grep -a "left out" $O/server.log | sed 's/.*left out[^:]*: //' | sort | uniq -c
