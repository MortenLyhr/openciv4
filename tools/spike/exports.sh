#!/bin/bash
# exports.sh: what the hidden game's sources call of the game core that its headers do not export (Windows would not link it)
. tools/spike/env.sh; G=gamecore/CvGameCoreDLL
for o in Asked Diplomacy Told PlayerView GameSession Interface Utility; do
	f=$(find $B -name "$o.cpp.o" | head -1); nm -u "$f" | c++filt | sed -n 's/^_*\(Cv[A-Za-z]*\)::\([A-Za-z_]*\)(.*/\1 \2/p' | sort -u | while read -r c m; do
		h=$(grep -lE "^class (DllExport )?$c\b[^;]*$" $G/*.h | head -1); [ -n "$h" ] || continue
		grep -qE "^class DllExport $c\b" "$h" && continue
		grep -E "[^A-Za-z_]$m\(" "$h" | grep -qE "DllExport|virtual" || { [ "$m" = "$c" ] || echo "$o: $c::$m"; }
	done
done
