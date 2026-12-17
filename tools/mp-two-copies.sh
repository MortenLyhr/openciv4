#!/usr/bin/env bash
# Two copies of the game on this computer play a multiplayer game against each other, offscreen,
# by themselves (tools/mp/play.py: each for its own player, its orders sent as the interface's),
# and every check's sync checksum is compared, with the facts behind it (gold, cities, units).
#
#   tools/mp-two-copies.sh --civ4 <Civ4> [--turns 15] [--seed 7] [--map Continents] [--size SMALL]
#                          [--port N, else a free one] [--seconds 3600] [--build <folder>] [--out <folder>]
#                          [--break TURN] (the counter-test: the copy who joins is changed from then on)
#                          [--hard] (war between the two, trades, popups answered, the mouse on the move)
#                          [--state] (each check's whole game state too: large)
#
# Exit 0: in sync to the last turn; 1: apart; 2: the test itself did not get that far.
set -uo pipefail
root=$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)
civ4="${CIV4:-}" turns=15 seed=7 map=Continents size=SMALL port= seconds=3600 build="$root/build/Release" out="" brk=-1 state=0 hard=0
while [[ $# -gt 0 ]]; do
	case "$1" in
		--civ4) civ4="$2"; shift ;; --turns) turns="$2"; shift ;; --seed) seed="$2"; shift ;;
		--map) map="$2"; shift ;; --size) size="$2"; shift ;; --port) port="$2"; shift ;;
		--seconds) seconds="$2"; shift ;; --build) build="$2"; shift ;; --out) out="$2"; shift ;;
		--break) brk="$2"; shift ;; --state) state=1 ;; --hard) hard=1 ;;
		*) sed -n '2,14p' "$0"; exit 2 ;;
	esac
	shift
done
[[ -n "$civ4" ]] || { echo "--civ4 or CIV4: the game's folder" >&2; exit 2; }
# (a free port: one used a moment ago stays taken for a while)
port="${port:-$(python3 -c 'import socket; s = socket.socket(); s.bind(("", 0)); print(s.getsockname()[1])')}"
out="${out:-$root/build/mp-test/$(date +%Y%m%d-%H%M%S)}"
mkdir -p "$out"/{host,join}/docs "$out"/{host,join}/state
export DYLD_LIBRARY_PATH="$build/gamecore" OC4_MP_CHECK_SCRIPT="$root/tools/mp/play.py"
exe="$build/bin/oc4core"

OC4_DOCUMENTS="$out/host/docs" "$exe" --civ4 "$civ4" --map "$map" --size "$size" --seed "$seed" --save "$out/start.CivBeyondSwordSave" >"$out/start.log" 2>&1
[[ -s "$out/start.CivBeyondSwordSave" ]] || { echo "no game to start from: $out/start.log" >&2; exit 2; }

copy() { # host|join seed break, then the game's options
	local side=$1 s=$2 b=$3; shift 3
	[[ $state == 1 ]] && export OC4_MP_STATE_DIR="$out/$side/state"
	# (hard: '.' keys that only wait, so that the window answers each popup with its first button)
	[[ $hard == 1 ]] && { export OC4_PLAY_HARD=1 OC4_MP_MOUSE=$s; set -- "$@" --keys "$(printf '.%.0s' {1..20000})"; }
	OC4_DOCUMENTS="$out/$side/docs" OC4_MP_LOG="$out/$side/mp.log" OC4_PLAY_LOG2="$out/$side/orders.txt" OC4_PLAY_FACTS="$out/$side/facts.txt" OC4_PLAY_SEED=$s OC4_PLAY_BREAK=$b \
		exec "$exe" --civ4 "$civ4" --play --view-size 640x400 --view-seconds "$seconds" --screenshot "$out/$side/shot.png" "$@" >"$out/$side/game.log" 2>&1
}
# (each copy in a process group of its own (set -m), and the whole group ended: when the games part, the
# game starts itself again as a new program, which the first one's number does not reach)
host= join=
endCopies() { local p; for p in $host $join; do kill -KILL -- "-$p" 2>/dev/null; done; }
trap endCopies EXIT
set -m
copy host $((seed * 2)) -1 --load "$out/start.CivBeyondSwordSave" --host "$port" --humans 2 </dev/null & host=$!
copy join $((seed * 2 + 1)) "$brk" --join "127.0.0.1:$port" </dev/null & join=$!
set +m

turnOf() { tail -1 "$out/$1/mp.log" 2>/dev/null | sed -n 's/.* turn \([0-9]*\) .*/\1/p' | tail -1; } # (tail may give two lines of a file that grows)
while kill -0 $host 2>/dev/null && kill -0 $join 2>/dev/null; do
	h=$(turnOf host) j=$(turnOf join)
	[[ ${h:-0} -ge $turns && ${j:-0} -ge $turns ]] && break
	sleep 2
done
# (a plain TERM is not heard offscreen)
endCopies; wait $host $join 2>/dev/null; trap - EXIT
python3 "$root/tools/mp/compare.py" "$out" "$turns"
