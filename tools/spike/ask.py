# ask.py <port> <mark> : a trade table with things on it that are not on offer (every city number, resource and civic): what the referee says of them (ASK=ask chat.sh)
import struct, sys, time
from link import Player, i32, text
players = [Player(int(sys.argv[1]), sys.argv[2]) for i in range(3)]; time.sleep(3)
CITIES, RESOURCES, WAR, CIVIC = 11, 10, 13, 15
def side(items): return i32(len(items)) + b''.join(i32(t, d, 0, 0) for t, d in items)
def table(b):
	at = [1]
	def n():
		v = struct.unpack_from('<i', b, at[0])[0]; at[0] += 4; return v
	lists = [[(n(), n(), n(), n())[:2] for i in range(n())] for side in range(2)]; [n() for i in range(4)]; facts = {}
	for i in range(n()):
		key = (n(), n(), n()); number, denial = n(), n(); facts[key] = (number, denial, ''.join(chr(n()) for c in range(n())))
	return lists, facts
odd = [(CITIES, 8192 * (k + 1) + i) for k in range(12) for i in range(8)] + [(RESOURCES, i) for i in range(30)] + [(WAR, i) for i in range(18)] + [(CIVIC, i) for i in range(25)]
bad = pairs = number = 0
def words(what, leader, ours, theirs): return bytes([what]) + i32(leader) + side(ours) + side(theirs)
for p in players:
	for leader in range(18):
		if leader == p.seat: continue
		number += 1; plain = p.ask(number, words(2, leader, [], []))
		if not plain: continue
		lists, facts = table(plain); extra = {}; pairs += 1
		for i in range(0, len(odd), 20):
			number += 1; said = p.ask(number, words(2, leader, [], odd[i:i + 20]))
			if said: extra.update({k: v for k, v in table(said)[1].items() if k not in facts})
		agreed = []
		for o in odd[:60]:
			number += 1; b = p.ask(number, words(3, leader, [], [o]))
			if b and len(b) >= 5 and struct.unpack_from('<i', b, 1)[0]: agreed.append(o)
		bad += len(extra) + len(agreed); print('seat', p.seat, 'leader', leader, 'their list', len(lists[1]), 'facts', len(facts), 'told besides:', len(extra), list(extra.items())[:4], 'agreed to:', agreed[:4])
print(pairs, 'pairs,', bad, 'things told that are not on the table'); sys.exit(bad > 0 or not pairs)
