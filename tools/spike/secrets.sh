#!/bin/bash
# secrets.sh <save>: does a change of something secret change what player 0 is given? (secrets.py), four at a time
. tools/spike/env.sh; N=$(basename $1 .CivBeyondSwordSave)-${ME:-0}; O=$R/secrets-$N$CASE; export CASE; mkdir -p $O
one() { f="$O/${1// /-}"; OC4_SPIKE_PLACES="$f.places" SECRET="$1" OC4_DOCUMENTS="$f.docs" ME=${ME:-0} OC4_SPIKE_VIEW="${ME:-0}:$f.Save" OC --load $2 --exec-first tools/spike/secrets.py > "$f.log" 2>&1; }
[ -n "$CASE" ] && KINDS=("none" gold research plans damage terrain roads moved "seen unit") || KINDS=("none" dice gold research plans attitude espionage damage terrain hills roads farms culture moved bonus grown founded "found by" razed "privateer 0" "privateer 1" "seen gold" "seen terrain" "seen unit")
i=0; for k in "${KINDS[@]}"; do one "$k" $1 & i=$((i+1)); [ $((i%4)) = 0 ] && wait; done; wait
want=$(grep -ao 'mark [0-9a-f]*' $O/none.log)
for k in "${KINDS[@]}"; do f="$O/${k// /-}"; got=$(grep -ao 'mark [0-9a-f]*' $f.log); [ -n "$got" ] && { [ "$got" = "$want" ] && r=same || r=CHANGED; } || r=FAILED; echo "$r  $(grep -a '^SECRET' $f.log || grep -a 'rror' $f.log | head -2)"; done
# (whose privateer it is: the two alike, though not like the first)
[ -n "$CASE" ] || cmp "$O/privateer-0.Save" "$O/privateer-1.Save" && echo "privateers: checked"
# (each view as a game: it loads, and what there is in it; audit.py)
[ -n "$CASE" ] && { grep -a "^CASE" $O/none.log; ME=${ME:-0} OC4_DOCUMENTS=$O/none.docs OC --load $O/none.Save --exec-first tools/spike/audit.py 2>&1 | grep -aE "^AUDIT|rror|Segm|signal" | head -6; }
