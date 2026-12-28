# chat.py <port> <mark> <alone|team>: three players' links to a referee's host, and what each is sent of what they say (chat.sh)
import sys, time
from link import Player, i32, text
port, mark, case = int(sys.argv[1]), sys.argv[2], sys.argv[3]
players = sorted([Player(port, mark) for i in range(3)], key=lambda p: p.seat); time.sleep(4)
seats = [p.seat for p in players]
for p in players:
	p.send(15, i32(p.seat, -2) + text('all %d' % p.seat)); p.send(15, i32(p.seat, -3) + text('team %d' % p.seat)); p.send(15, i32(p.seat, seats[0]) + text('one %d' % p.seat)); p.send(15, i32(p.seat, -9) + text('odd %d' % p.seat))
time.sleep(3)
bad = 0
mates = lambda a, b: a == b or case == 'team' and {a, b} == {1, 2}
for p in players:
	want = sorted([(q, -2, 'all %d' % q) for q in seats] + [(q, -3, 'team %d' % q) for q in seats if mates(p.seat, q)] + [(q, seats[0], 'one %d' % q) for q in seats if p.seat in (q, seats[0])] + [(p.seat, -9, 'odd %d' % p.seat)])
	ok = sorted(h for h in p.heard if h != 'gone') == want; bad += not ok
	print(case, 'seat', p.seat, 'frames', p.frames, 'heard', len(p.heard), 'as it should' if ok else 'WRONG: %s, wanted %s' % (p.heard, want))
sys.exit(bad)
