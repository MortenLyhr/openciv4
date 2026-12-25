#!/usr/bin/env python3
"""A player who does not play fair, to try a host with: joins a game on this computer, keeps up with
its frames, and sends orders no honest program would, and reports and pieces of the game nobody asked for. The host must
leave each out and play on.

    tools/mp/rogue.py PORT SECONDS MARK [MOD]   (a host started with --host PORT --humans 2, or more;
                                                 MARK: of its build/Release/generated/RulesMark.h)

Without MARK it says what an older program would, and has to be refused (exit 3).
Exit 0: the host was still making frames at the end, and none of the orders came back in one."""
import socket, struct, sys, time

port, seconds = int(sys.argv[1]), float(sys.argv[2]) if len(sys.argv) > 2 else 20
s = socket.create_connection(('127.0.0.1', port), 10)
s.settimeout(90)


def send(kind, payload=b''):
    s.sendall(struct.pack('<IB', len(payload) + 1, kind) + payload)


def recv(n):
    b = b''
    while len(b) < n:
        part = s.recv(n - len(b))
        if not part:
            raise EOFError('the host closed the link')
        b += part
    return b


def message():
    size = struct.unpack('<I', recv(4))[0]
    b = recv(size)
    return b[0], b[1:]


def i32(*values):
    return struct.pack('<%di' % len(values), *values)


def text(t):
    return i32(len(t)) + t.encode()


# (what an honest program says of itself: the host's own rules' mark, RulesMark.h of its build)
if len(sys.argv) > 3:
    hello = i32(-1, 0x4F433409) + text(sys.argv[3]) + text(sys.argv[4] if len(sys.argv) > 4 else '') + text('') * 5 + i32(0, 0, 0, 0) + i32(0, 0) + text('')  # (no mod's files; no key, no game, none played before; hosts nowhere)
else:
    hello = i32(-1)
send(1, hello)
while True:
    kind, b = message()
    if kind == 2:
        break
    if kind == 8:
        print('refused at the door:', b.decode('utf-8', 'replace'))
        sys.exit(3)
seat = struct.unpack_from('<i', b)[0]
print('seat', seat, 'the game', len(b), 'bytes')

# (at the door, as a host would: "the game goes on here", with a key that is none of its players')
with socket.create_connection((s.getpeername()[0], s.getpeername()[1])) as other:
    invite = i32(0x4F433409, 0, 99, seat, 1, 2)
    other.sendall(struct.pack('<IB', len(invite) + 1, 17) + invite)
    other.settimeout(10)
    try:
        if other.recv(1):
            print('FAILED: the host answered an invitation with a wrong key')
            sys.exit(1)
    except socket.timeout:
        print('FAILED: the host kept the link of an invitation with a wrong key')
        sys.exit(1)
    except ConnectionError:
        pass

# (GameMessageTypes: CvEnums.h)
TURN_COMPLETE, PUSH_MISSION, DO_COMMAND, PUSH_ORDER, DO_TASK, RESEARCH, CONVERT, CHANGE_WAR = 36, 38, 40, 41, 43, 44, 47, 67
CHOOSE_ELECTION, TASK_CHANGE_SPECIALIST = 69, 6  # (TaskTypes: CvEnums.h)
FLAG = b'\1'
BIG = 0x7FFFFFF0
orders = {
    "the host's research stopped": b'\1' + i32(0, RESEARCH, 0, 7) + FLAG + i32(-1),
    "the host's, under this seat": b'\1' + i32(seat, TURN_COMPLETE, 0),
    'a player who cannot be': b'\1' + i32(seat, TURN_COMPLETE, BIG),
    'the host made an AI player': b'\6' + i32(0),
    'itself made an AI player': b'\6' + i32(seat),
    'a tech off the list': b'\1' + i32(seat, RESEARCH, seat, 0) + FLAG + i32(BIG),
    'a tech off the list, discovered': b'\1' + i32(seat, RESEARCH, seat, 1) + FLAG + i32(5000),
    'a religion off the list': b'\1' + i32(seat, CONVERT, seat, 99999),
    'a war on nobody': b'\1' + i32(seat, CHANGE_WAR, seat, -7) + FLAG,
    'a move off the map': b'\1' + i32(seat, PUSH_MISSION, seat, 8192, 0, BIG, BIG, 0) + b'\0',
    'cut short': b'\1' + i32(seat, RESEARCH, seat),
    'too long': b'\1' + i32(seat, TURN_COMPLETE, seat) + b'x' * 400,
    'empty': b'',
    'of no kind': b'\x63' + i32(seat),
    'of no message': b'\1' + i32(seat, 9999, seat),
    'a deal with nobody': b'\3' + i32(seat, 4000, 0, 0),
    'a deal of a million things': b'\3' + i32(seat, 0, 1000000, 9, 1, 1, 0),
    'a talk with nobody': b'\2' + i32(seat, -5, 12, 3, 0),
    'a heal, the host\'s alone': b'\7' + i32(seat),
    'a vote chosen before the list': b'\1' + i32(seat, CHOOSE_ELECTION, seat, -2, 0),
    'a thousand million specialists': b'\1' + i32(seat, DO_TASK, seat, 8192, TASK_CHANGE_SPECIALIST, 0, 1000000000) + b'\0' * 4,
    'an option off the list': b'\5' + i32(seat, 123456, 1),
}
waiting = list(orders.items())
good = b'\1' + i32(seat, TURN_COMPLETE, seat)
frames = back = goodBack = serial = 0
start = last = time.time()
while time.time() - start < seconds:
    try:
        kind, b = message()
    except (EOFError, OSError) as e:
        print('FAILED: after', frames, 'frames:', e)
        sys.exit(1)
    if kind != 4:
        continue
    number, n = struct.unpack_from('<II', b)
    at = 8
    for _ in range(n):
        size = struct.unpack_from('<I', b, at)[0]
        order = b[at + 4:at + 4 + size]
        at += 4 + size + 8  # (and whose it was)
        goodBack += order == good
        if order in orders.values():
            back += 1
            print('FAILED: let through:', [k for k, v in orders.items() if v == order][0])
    frames += 1
    last = time.time()
    send(5, struct.pack('<IIII', number, 0, 0, 0))
    if frames in (15, 25, 35):  # (what differs, though nobody asked; a piece, which only the host sends; a check cut short)
        send(10, b'nobody asked for this report\n' * 2000)
        send(9, i32(number, 1, 4, BIG) + b'i' * 400)
        send(5, i32(BIG))
        send(14, i32(0))  # (votes against the host, nobody; a word in the host's name; "ready", though it plays; an order without its number)
        send(14, i32(-BIG))
        send(15, i32(0, -1) + text('I am the host'))
        send(15, i32(0, -1, BIG))
        send(12)
        for clock in (b'\2' + i32(0), b'\2' + i32(BIG), b'\1' + i32(1), b'\2', b'x' * 5, b'x' * 400):
            send(6, clock)  # (how long its answers took: nothing it says may harm; a pause cut short; the times of all, a host's to say)
        send(19, b'\1')
        send(20, i32(BIG, 0, 1, 1))
        send(3, b'\1')
        send(16, i32(99, 1, 0, 0, 0))  # (the players, and the order to join another host: only a host says these)
        send(17, i32(0x4F433409, 0, 99, seat, 1, 2))
        for words in ((0, BIG), (0, -5), (0, 0), (1, 1), (2, 1, 1), (10, 1), (11, 1), (12, 1, 0), (13, 0), (99, 1), (0,), ()):
            send(18, i32(*words))  # (who hosts: nobody there, the host itself; an answer without a vote; what only a host says; cut short)
    if frames % 10 == 0 and waiting:
        what, order = waiting.pop(0)
        serial += 1
        send(3, i32(serial) + order)
    elif not waiting and frames % 60 == 0:
        serial += 1
        send(3, i32(serial) + good)
print('%d orders sent, %d let through; %d honest ones came back; %d frames, the last %.1f s before the end' %
      (len(orders) - len(waiting), back, goodBack, frames, start + seconds - last))
sys.exit(0 if not back and not waiting and goodBack and start + seconds - last < 3 else 1)
