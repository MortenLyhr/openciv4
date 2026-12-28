# places.py <view a> <view b>: what differs between two views, by part (each with its .places beside it)
import sys, zlib, struct
def load(f):
	d = open(f, 'rb').read(); at = 4; n = struct.unpack_from('<i', d, at)[0]; at += 4 + n + 28
	n = struct.unpack_from('<i', d, at)[0]; at += 4; init = d[at:at + n]; at += n + 4; z = b''
	while True:
		n = struct.unpack_from('<i', d, at)[0]; at += 4
		if n == 0: break
		z += d[at:at + n]; at += n
	data = zlib.decompressobj().decompress(z)
	marks = [(0, 'game')] + [(int(l.split(' ', 1)[0]), l.split(' ', 1)[1].strip()) for l in open(f.rsplit('.', 1)[0] + '.places')]
	parts = {n: data[a:(marks[i + 1][0] if i + 1 < len(marks) else len(data))] for i, (a, n) in enumerate(marks)}
	parts['init core'] = init; return parts
if __name__ == '__main__':
	a, b = load(sys.argv[1]), load(sys.argv[2])
	pos = lambda k: ' '.join(k.split()[:2])
	A, B = {pos(k): (k, v) for k, v in a.items()}, {pos(k): (k, v) for k, v in b.items()}
	out = []
	for k in A:
		if A[k][1] != B[k][1] or A[k][0] != B[k][0]:
			x, y = A[k][1], B[k][1]; at = [i for i in range(min(len(x), len(y))) if x[i] != y[i]]
			out.append('%s%s: %d bytes differ, first at %s, sizes %d %d' % (A[k][0], '' if A[k][0] == B[k][0] else ' -> ' + B[k][0], len(at), at[:6], len(x), len(y)))
	print('\n'.join(out[:14]), '\n(%d parts)' % len(out))
