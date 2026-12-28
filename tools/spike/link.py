# A player's bare link to a referee's host, for the tests that say or ask what no honest program would (chat.py, ask.py)
import socket, struct, sys, threading, time
i32 = lambda *v: struct.pack('<%di' % len(v), *v)
text = lambda t: i32(len(t)) + t.encode()
class Player:
	def __init__(self, port, mark):
		self.s = socket.create_connection(('127.0.0.1', port), 10); self.s.settimeout(60); self.heard = []; self.answers = {}; self.frames = 0; self.lock = threading.Lock()
		self.send(1, i32(-1, 0x4F433409) + text(mark) + text('') + text('') * 5 + i32(0, 0, 0, 0) + i32(0, 0) + text(''))
		while True:
			kind, b = self.message()
			if kind == 2: break
			if kind == 8: sys.exit('refused: ' + b.decode('utf-8', 'replace'))
		self.seat = struct.unpack_from('<i', b)[0]; self.send(12); threading.Thread(target=self.listen, daemon=True).start()
	def send(self, kind, b=b''):
		with self.lock: self.s.sendall(struct.pack('<IB', len(b) + 1, kind) + b)
	def ask(self, number, words):
		self.send(22, i32(number) + words); end = time.time() + 10
		while number not in self.answers and time.time() < end: time.sleep(.05)
		return self.answers.get(number)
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
				elif kind == 23: self.answers[struct.unpack_from('<i', b)[0]] = b[4:]
		except (EOFError, OSError): self.heard.append('gone')
