# chat.py <port> <mark> <alone|team>: three players' links to a referee's host, and what each is sent of what they say (chat.sh)
import socket, struct, sys, threading, time
port, mark, case = int(sys.argv[1]), sys.argv[2], sys.argv[3]
i32 = lambda *v: struct.pack('<%di' % len(v), *v)
text = lambda t: i32(len(t)) + t.encode()
class Player:
	def __init__(self):
		self.s = socket.create_connection(('127.0.0.1', port), 10); self.s.settimeout(60); self.heard = []; self.frames = 0; self.lock = threading.Lock()
		self.send(1, i32(-1, 0x4F433409) + text(mark) + text('') + text('') * 5 + i32(0, 0, 0, 0) + i32(0, 0) + text(''))
		while True:
			kind, b = self.message()
			if kind == 2: break
			if kind == 8: sys.exit('refused: ' + b.decode('utf-8', 'replace'))
		self.seat = struct.unpack_from('<i', b)[0]; self.send(12); threading.Thread(target=self.listen, daemon=True).start()
	def send(self, kind, b=b''):
		with self.lock: self.s.sendall(struct.pack('<IB', len(b) + 1, kind) + b)
	def recv(self, n):
		b = b''
		while len(b) < n:
			p = self.s.recv(n - len(b))
			if not p: raise EOFError
			b += p
		return b
	def message(self):
		b = self.recv(struct.unpack('<I', self.recv(4))[0]); return b[0], b[1:]
	def listen(self):
		try:
			while True:
				kind, b = self.message()
				if kind == 4: # (a frame: said to be done with)
					self.frames += 1; self.send(5, b[:4] + i32(0, 0, 0))
				elif kind == 15:
					a, to, n = struct.unpack_from('<3i', b); self.heard.append((a, to, b[12:12 + n].decode()))
		except (EOFError, OSError): self.heard.append('gone')
KINDS = None
players = sorted([Player() for i in range(3)], key=lambda p: p.seat); time.sleep(4)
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
