#!/bin/bash
# alike.sh <another build's folder> <save> [players]: do that build and this one make the same views, byte for byte?
. tools/spike/env.sh; N=$(basename $2 .CivBeyondSwordSave); O=$R/alike-$N; mkdir -p $O; THIS=$B
one() { B=$1; export DYLD_LIBRARY_PATH=$B/gamecore; OC4_DOCUMENTS=$O/docs-$3-$4 OC4_SPIKE_VIEW="$4:$O/$3-$4" OC --load $2 --exec-first tools/spike/nothing.py > $O/$3-$4.log 2>&1; }
for p in ${3:-1 2}; do one $1 $2 old $p & one $THIS $2 new $p & wait; [ -s $O/old-$p ] && cmp $O/old-$p $O/new-$p && echo "$N player $p: alike, $(stat -f %z $O/new-$p) bytes"; grep -ah "ms making\|view of" $O/old-$p.log $O/new-$p.log | cut -c1-160; done
