#!/bin/bash
# advice.sh <run>: what the advisers show at the players against the referee's own answers (advice.py), whichever seat each has
. tools/spike/env.sh; O=$R/$1; sort $O/server.advice > $O/true.advice
for f in $O/p*.advice; do me=$(cut -d' ' -f1 $f | head -1); echo "$(basename $f): player $me, $(grep -c . $f) lines"; diff <(grep "^$me " $O/true.advice) <(sort $f) | head -${2:-12}; done
