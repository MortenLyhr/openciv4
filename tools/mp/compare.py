# For tools/mp-two-copies.sh: the two sides' checks, by frame. compare.py <out folder> <turns>
import collections, re, sys

out, turns = sys.argv[1], int(sys.argv[2])
checks, last, errors, compared = {}, {}, 0, 0
for side in "host", "join":
	checks[side], last[side] = {}, 0
	try:
		lines = open(f"{out}/{side}/mp.log").read().splitlines()
	except OSError:
		lines = []
	for line in lines:
		if m := re.match(r"frame (\d+) turn (\d+) slice (\d+)(?: checksum ([0-9A-F]{8}))?", line):
			last[side] = int(m[2])
			if m[4]:
				checks[side][int(m[1])] = (int(m[2]), int(m[3]), m[4])
				if n := re.search(r"(\d+) checks in sync", line):
					compared = int(n[1])
	try:
		text = open(f"{out}/{side}/orders.txt").read()
	except OSError:
		text = ""
	errors += text.count("ERROR")
	words = collections.Counter(w for l in text.splitlines() if l.startswith("turn ") for w in l.split(": ", 1)[1].split())
	print(f"{side}: turn {last[side]}, {len(checks[side])} checks, orders {dict(words)}")
facts = {}
for side in "host", "join":
	try:
		facts[side] = dict(l.split(": ", 1) for l in open(f"{out}/{side}/facts.txt").read().splitlines() if ": " in l)
	except OSError:
		facts[side] = {}
seen = [k for k in facts["host"] if k in facts["join"]]
parted = [k for k in seen if facts["host"][k] != facts["join"][k]]
print(f"facts: {len(seen)} on both sides, {len(parted)} differ")
if parted:
	a, b = (facts[s][parted[0]].split("; ") for s in ("host", "join"))
	print(f"  first at {parted[0]}:")
	for x, y in [(x, y) for x, y in zip(a, b) if x != y][:4]:
		print(f"    host {x}\n    join {y}")
both = sorted(checks["host"].keys() & checks["join"].keys())
apart = [f for f in both if checks["host"][f] != checks["join"][f]]
print(f"{len(both)} checks on both sides, {len(set(checks['host'][f][2] for f in both))} different checksums among them; script errors: {errors}; {out}")
# What the game itself found: the host's comparisons (the last check's answer may still be on its way).
parts = collections.Counter(checks["host"][f][1] % 4 for f in both)
print(f"parts of the checksum met: {dict(sorted(parts.items()))}; the host itself compared {compared} in sync")
try:
	told = [l.strip() for l in open(f"{out}/host/game.log", errors="replace") if "is out of sync" in l]
except OSError:
	told = []
print(f"the host says: {told[0] if told else 'nothing out of sync'}")
if (apart or parted) and not told:
	print("MISSED: the two are apart and the host did not notice")
if apart:
	f = apart[0]
	print(f"APART at frame {f}: host {checks['host'][f]}, join {checks['join'][f]} (turn, slice, checksum); {len(apart)} of {len(both)} differ")
	sys.exit(1)
if parted:
	print("APART in the facts, though every checksum is the same")
	sys.exit(1)
if errors or not seen or min(last.values()) < turns:
	print(f"NOT DONE: turn {turns} not reached on both sides, or the script failed")
	sys.exit(2)
if told or compared < len(both) - 1 or len(parts) < 4:
	print("THE GAME'S OWN CHECK IS WRONG: a false report, comparisons skipped, or parts never met")
	sys.exit(1)
print(f"IN SYNC to turn {turns}")
