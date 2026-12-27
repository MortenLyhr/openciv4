#!/bin/bash
# told.sh <run>: what each player of a run of live.sh was told, in all
. tools/spike/env.sh; for f in $R/$1/p*.log; do echo "$(basename $f): $(grep -a '  told:' $f | sed 's/(\([0-9]*\) of the log)/\1 logged/' | tr -d ',' | awk '{for(i=2;i<=NF;i+=2)if($i~/^[0-9]+$/){n[$(i+1)]+=$i}} END{for(k in n)printf "%s %d, ",k,n[k]}')"; done
grep -ahE "Traceback|rror|Segm|signal" $R/$1/*.log | sort | uniq -c | sort -rn | head -8
