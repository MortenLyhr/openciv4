#!/usr/bin/env python3
"""A stand-in for one end of a multiplayer game, for tests of links that go at a bad moment.

  ghost.py player HOST:PORT [--slow S] [--stay S]
      joins, waits S seconds before reading anything (a slow download: the host's send stands
      still meanwhile), takes the game, stays S seconds reading what comes, and leaves.
  ghost.py host PORT SAVE --seat N --humans A,B
      lets one player in, sends the game with that seat and those humans, and leaves at once.

Prints what it did, with the time of each step. It knows the link's messages only: a length,
a kind, the rest (Net.cpp)."""
import argparse
import socket
import struct
import sys
import time

HELLO, WELCOME, PING = 1, 2, 6


def say(text):
	print(f"{time.time():.2f} {text}", flush=True)


def send(s, kind, payload=b""):
	s.sendall(struct.pack("<IB", len(payload) + 1, kind) + payload)


def receive(s):
	def some(n):
		got = b""
		while len(got) < n:
			part = s.recv(min(n - len(got), 1 << 16))
			if not part:
				raise EOFError
			got += part
		return got
	size, = struct.unpack("<I", some(4))
	all_ = some(size)
	return all_[0], all_[1:]


def player(o):
	name, port = o.where.rsplit(":", 1)
	s = socket.socket()
	if o.slow:  # (little room on this side, so that the host's send has to wait for the reading)
		s.setsockopt(socket.SOL_SOCKET, socket.SO_RCVBUF, 4096)
	s.connect((name, int(port)))
	send(s, HELLO)
	say("joined")
	time.sleep(o.slow)
	while True:
		kind, payload = receive(s)
		if kind == WELCOME:
			break
	say(f"got the game, seat {struct.unpack('<I', payload[:4])[0]}, {len(payload)} bytes")
	s.settimeout(0.2)
	end = time.time() + o.stay
	while time.time() < end:
		try:
			receive(s)
		except socket.timeout:
			pass
		except (EOFError, OSError):
			say("the host closed the link")
			return
	s.close()
	say("left")


def host(o):
	l = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
	l.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
	l.bind(("127.0.0.1", int(o.where)))
	l.listen(1)
	say("listening")
	s, _ = l.accept()
	kind, _ = receive(s)
	if kind != HELLO:
		sys.exit("not a player")
	humans = [int(h) for h in o.humans.split(",")]
	save = open(o.save, "rb").read()
	send(s, WELCOME, struct.pack(f"<II{len(humans)}II", o.seat, len(humans), *humans, len(save)) + save)
	say("sent the game")
	s.close()
	l.close()
	say("left")


def main():
	p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
	p.add_argument("what", choices=("player", "host"))
	p.add_argument("where")
	p.add_argument("save", nargs="?")
	p.add_argument("--slow", type=float, default=0)
	p.add_argument("--stay", type=float, default=0)
	p.add_argument("--seat", type=int, default=1)
	p.add_argument("--humans", default="0,1")
	o = p.parse_args()
	(player if o.what == "player" else host)(o)


if __name__ == "__main__":
	main()
