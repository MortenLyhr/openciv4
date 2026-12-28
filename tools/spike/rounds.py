# rounds.py <run> <players> <ms>: puts the times of the referee and the players together (rounds.sh; Times.h)
import re, sys
o, n, line = sys.argv[1], int(sys.argv[2]), sys.argv[3]
def times(f): return [(float(a), b.strip()) for a, b in re.findall(r'^T ([\d.]+) (.*)$', open(f, errors='replace').read(), re.M)]
med = lambda v: sorted(v)[len(v) // 2] if v else float('nan')
host = times(o + '/server.log'); ps = [times('%s/p%d.log' % (o, i + 1)) for i in range(n)]
turns = {int(b.split()[1]): a for a, b in host if b.startswith('turn ')}
rows, orders = [], []
for t in sorted(turns)[1:]:
	ends = [max([a for a, b in p if b == 'ends turn %d' % (t - 1)] or [0]) for p in ps]
	if 0 in ends: continue
	end = max(ends); got = [a for a, b in host if b.startswith('order') and b.endswith(' end') and a > end - 1 and a <= turns[t]]
	if not got: continue
	sent = {int(b.split()[2]): (a, b) for a, b in reversed(host) if b.startswith('view') and ' turn %d ' % t in b}
	ready, came = [], []
	for p in ps:
		taken = next((k for k, (a, b) in enumerate(p) if b.startswith('taken turn %d active 1' % t)), None)
		if taken is None: ready = None; break
		drawn = next((a for a, b in p[taken:] if b == 'drawn'), None)
		if drawn is None: ready = None; break
		c = max([a for a, b in p[:taken] if b.startswith('came')] or [0]); ready.append((drawn, c, p[taken][0], float(re.search(r'took ([\d.]+)', p[taken][1]).group(1)) + float(re.search(r'unpack ([\d.]+)', p[taken][1]).group(1))))
	if not ready or not sent: continue
	upd = [float(b.split()[1]) for a, b in host if b.startswith('update') and turns[t] <= a < max(x[0] for x in sent.values()) + 1]
	first, last = min(a for a, b in sent.values()), max(a for a, b in sent.values())
	making = sum(float(re.search(r'all ([\d.]+)', b).group(1)) for a, b in sent.values()); size = max(int(re.search(r'bytes (\d+)', b).group(1)) for a, b in sent.values())
	bill = dict(all=max(r[0] for r in ready) - end, to_host=got[0] - end, wait=0, turn=turns[t] - got[0], after_turn=first - turns[t], views=last - first, views_work=making, line=med([r[1] - last for r in ready]), take=med([r[3] for r in ready]), wait_take=med([r[2] - r[1] - r[3] for r in ready]), draw=med([r[0] - r[2] for r in ready]), KB=size / 1024.)
	first_ready = min(r[0] for r in ready) - end; bill['first'] = first_ready; rows.append((t, bill))
for p in ps:
	for k, (a, b) in enumerate(p):
		if b.startswith('gives') and not (k and p[k - 1][1].startswith('ends turn')):
			d = next((x for x, y in p[k:] if y == 'drawn'), None)
			if d: orders.append(d - a)
big = [float(b.split()[1]) for a, b in host if b.startswith('update')]
print('%s: %d players, line %s ms one way, %d rounds, turns %s..%s' % (o.split('/')[-1], n, line, len(rows), rows and rows[0][0], rows and rows[-1][0]))
if rows:
	for k in ('all', 'first', 'to_host', 'turn', 'after_turn', 'views', 'views_work', 'line', 'wait_take', 'take', 'draw', 'KB'): v = [r[k] for _, r in rows]; print('  %-11s median %8.1f  max %8.1f' % (k, med(v), max(v)))
print('  order to picture: median %.0f, max %.0f of %d; host\'s longest update %.0f ms' % (med(orders), max(orders or [0]), len(orders), max(big or [0])))
