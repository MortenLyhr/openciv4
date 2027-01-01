# -*- coding: utf-8 -*-
"""python/oc4rivers.py, with Python 2.7: the WorldBuilder's river tool on a made-up map, through
stand-ins for the game's CyMap and CyPlot (their river flags and directions as CvPlot keeps them)."""
import imp
import sys

sys.path.insert(0, sys.argv[1])


class Enum(object):
	def __init__(self, **values):
		self.__dict__.update(values)


cpe = imp.new_module('CvPythonExtensions')
cpe.PlotTypes = Enum(PLOT_PEAK=0, PLOT_HILLS=1, PLOT_LAND=2, PLOT_OCEAN=3)
cpe.CardinalDirectionTypes = Enum(NO_CARDINALDIRECTION=-1, CARDINALDIRECTION_NORTH=0, CARDINALDIRECTION_EAST=1,
	CARDINALDIRECTION_SOUTH=2, CARDINALDIRECTION_WEST=3)
C = cpe.CardinalDirectionTypes

# The map, north at the top: '~' ocean, 'o' a lake, 'h' hills, 'm' peak, '.' flat land.
ROWS = [
	"......~~",
	"......~~",
	"h.....~~",
	"mh......",
	"o.....~~",
	"........"]
H, W = len(ROWS), len(ROWS[0])


class Plot(object):
	def __init__(self, x, y):
		self.x, self.y = x, y
		self.t = ROWS[H - 1 - y][x]
		self.n = self.w = False
		self.ns = self.we = C.NO_CARDINALDIRECTION
	def isNone(self): return False
	def isWater(self): return self.t in '~o'
	def isLake(self): return self.t == 'o'
	def getPlotType(self): return {'~': 3, 'o': 3, 'h': 1, 'm': 0}.get(self.t, 2)
	def isWOfRiver(self): return self.w
	def isNOfRiver(self): return self.n
	def getRiverNSDirection(self): return self.ns
	def getRiverWEDirection(self): return self.we
	def setWOfRiver(self, b, d): self.w, self.ns = b, d
	def setNOfRiver(self, b, d): self.n, self.we = b, d


class Map(object):
	def __init__(self): self.p = dict(((x, y), Plot(x, y)) for x in range(W) for y in range(H))
	def getGridWidth(self): return W
	def getGridHeight(self): return H
	def isWrapX(self): return False
	def isWrapY(self): return False
	def plot(self, x, y): return self.p.get((x, y))


THE_MAP = [Map()]
cpe.CyMap = lambda: THE_MAP[0]
sys.modules['CvPythonExtensions'] = cpe

import oc4rivers

fails = []


def check(what, ok):
	if not ok:
		fails.append(what)
	print('%s %s' % ('ok  ' if ok else 'FAIL', what))


def fresh():
	THE_MAP[0] = Map()
	return oc4rivers.Tool(oc4rivers.Rivers(oc4rivers._Map()))


def drag(t, points, right=False, steps=12, shift=False):
	"""The button held from the first point along the others, a frame every 1/steps of the way."""
	t.frame(points[0][0], points[0][1], not right, right, shift)
	for (ax, ay), (bx, by) in zip(points, points[1:]):
		for i in range(1, steps + 1):
			t.frame(ax + (bx - ax) * i / float(steps), ay + (by - ay) * i / float(steps), not right, right, shift)
	t.frame(points[-1][0], points[-1][1], False, False, shift)
	t.click(points[-1][0], points[-1][1], right)   # (the window's click on release: not one more edge)


def p(x, y): return THE_MAP[0].plot(x, y)


# 1. A drag down the line x = 3 from y = 5 to y = 2: three edges, plot (2, y)'s east edges, flowing south.
t = fresh()
drag(t, [(3.0, 4.9), (3.0, 2.1)])
check('a drag lays the edges it passes, on the plots west of the line', [p(2, y).w for y in (4, 3, 2)] == [True] * 3)
check('they flow the way it was dragged (south)', [p(2, y).ns for y in (4, 3, 2)] == [C.CARDINALDIRECTION_SOUTH] * 3)
check('and nothing else', sum(q.w + q.n for q in THE_MAP[0].p.values()) == 3)

# 2. An L: down x = 4 from y = 4.8 to the corner (4, 2), then east to (5.9, 2). Crossing the corner
# takes no edge across it.
t = fresh()
drag(t, [(4.0, 4.8), (4.0, 2.0), (5.9, 2.0)])
check('a bend: the edges along both lines', p(3, 4).w and p(3, 3).w and p(3, 2).w and p(4, 2).n and p(5, 2).n)
check('a bend leaves no bits on the plots beside it', sum(q.w + q.n for q in THE_MAP[0].p.values()) == 5)
check('flowing on round the bend (south, then east)', p(3, 2).ns == C.CARDINALDIRECTION_SOUTH and p(4, 2).we == C.CARDINALDIRECTION_EAST and p(5, 2).we == C.CARDINALDIRECTION_EAST)
check('it ends where its corner touches the sea: no problems', t.r.problems() == [])

# 3. Beside water: the line x = 6 at y = 4 and 5 has the ocean east of it.
t = fresh()
drag(t, [(6.0, 5.5), (6.0, 4.2)])
check('no river beside water', not p(5, 5).w and not p(5, 4).w)

# 4. A river built onto another flows into it, whichever way it is drawn.
t = fresh()
drag(t, [(3.0, 4.9), (3.0, 2.1)])     # x = 3, flowing south
drag(t, [(0.2, 3.0), (2.9, 3.0)])     # y = 3 from the west to the river: flows east, into it
check('a branch drawn towards a river flows into it', p(0, 3).we == C.CARDINALDIRECTION_EAST and p(2, 3).we == C.CARDINALDIRECTION_EAST)
THE_MAP[0].p[(0, 3)].n = THE_MAP[0].p[(1, 3)].n = THE_MAP[0].p[(2, 3)].n = False
drag(t, [(2.9, 3.0), (2.5, 3.0)])     # one edge drawn away from the river: still flows into it
check('drawn away from a river, still into it', p(2, 3).we == C.CARDINALDIRECTION_EAST)

# 5. The right button held takes away what it passes, and only that.
t = fresh()
drag(t, [(3.0, 4.9), (3.0, 2.1)])
drag(t, [(3.0, 3.9), (3.0, 3.1)], right=True)
check('the right button takes away one stretch', p(2, 4).w and not p(2, 3).w and p(2, 2).w)

# 6. A click (no frame saw it held) does one edge; a right click takes it away.
t = fresh()
t.click(1.5, 1.05, False)
check('a click lays the nearest edge', p(1, 1).n and sum(q.w + q.n for q in THE_MAP[0].p.values()) == 1)
t.click(1.5, 0.95, True)
check('a right click takes it away', not p(1, 1).n)

# 7. As the game's map maker stores a river going north from plot P's south-east corner
# (CvMapGenerator::doRiver: P.setWOfRiver(true, NORTH)).
t = fresh()
drag(t, [(3.0, 0.2), (3.0, 0.9)])
check('north from (2, 0)\'s south-east corner is (2, 0).setWOfRiver(true, NORTH)', p(2, 0).w and p(2, 0).ns == C.CARDINALDIRECTION_NORTH)

# 8. Problems: an end on land, a split.
t = fresh()
r = t.r
r.set(('v', 2, 1), 1)
check('a river ending on land is found', ('end', (2, 2)) in r.problems())
r.set(('h', 2, 1), 1)
r.set(('h', 1, 1), -1)
check('a river splitting is found', ('split', (2, 1)) in r.problems())

# 9. The marks: every river with its arrow; the edge under the mouse.
t = fresh()
drag(t, [(3.0, 4.9), (3.0, 2.1)])
t.frame(3.0, 1.5, False, False)
version, lines, rings, hover = t.marks()
check('the marks hold the three edges, with arrows', len(lines) == 3 and all(l[9] for l in lines))
check('the edge under the mouse shows what a click would build', len(hover) == 1 and hover[0][10])

# 10. Undo: Ctrl+Z takes back the last stroke whole, Ctrl+Y does it again; a click is a stroke too.
t = fresh()
drag(t, [(3.0, 4.9), (3.0, 2.1)])
drag(t, [(3.0, 3.9), (3.0, 3.1)], right=True)
t.click(1.5, 1.05, False)
check('undo takes back the click', t.undo() and not p(1, 1).n and p(2, 4).w and not p(2, 3).w)
check('undo takes back the removal', t.undo() and p(2, 3).w and p(2, 3).ns == C.CARDINALDIRECTION_SOUTH)
check('undo takes back the whole drawn stroke', t.undo() and sum(q.w + q.n for q in THE_MAP[0].p.values()) == 0)
check('nothing more to undo', not t.undo())
check('redo does the stroke again, with its flow', t.undo(True) and [p(2, y).ns for y in (4, 3, 2)] == [C.CARDINALDIRECTION_SOUTH] * 3)
drag(t, [(4.0, 4.8), (4.0, 4.2)])
check('a new stroke forgets what was undone', not t.undo(True))
q = p(0, 0); q.w, q.ns = True, C.NO_CARDINALDIRECTION
t.click(1.0, 0.5, True)
check('...taken away', not q.w)
t.undo()
check('...and back, with no way', q.w and q.ns == C.NO_CARDINALDIRECTION)

# 11. A map wrapping east to west: the edge between the last column and the first.
class WrapMap(Map):
	def isWrapX(self): return True
THE_MAP[0] = WrapMap()
t = oc4rivers.Tool(oc4rivers.Rivers(oc4rivers._Map()))
drag(t, [(0.0, 0.9), (0.0, 0.1)])     # (rows y = 0 and 2 are land at the east end; y = 1 has the sea in the east)
check('on a wrapping map the line x = 0 is the east edge of the last column', p(W - 1, 0).w)
check('...flowing north, to the sea across the wrap at its north end', p(W - 1, 0).ns == C.CARDINALDIRECTION_NORTH)
drag(t, [(W - 0.0, 2.9), (W - 0.0, 2.1)])
check('and x = width is the same line', p(W - 1, 2).w)
drag(t, [(0.0, 1.9), (0.0, 1.1)])
check('across the wrap, beside the sea is still refused', not p(W - 1, 1).w)
t.click(0.5, 0.0, False)
check('the south edge... on the map\'s south border is no edge (no plot below)', not p(0, 0).n)
e, d, along = t.r.under(0.02, 4.5)
check('the edge under a point by x = 0 is (v, 0, 4)', e == ('v', 0, 4))
check('a corner on the wrapping line is no map edge', not t.r.border((0, 3)))

# 12. The whole stroke flows one way, to the water before the way it was drawn: along y = 2 from
# the sea (corner (6, 2) touches it) westwards: it flows east, to the sea.
t = fresh()
drag(t, [(5.9, 2.0), (3.1, 2.0)])
check('drawn away from the sea, it flows to the sea', [p(x, 2).we for x in (3, 4, 5)] == [C.CARDINALDIRECTION_EAST] * 3)
check('...ending there with no problems', t.r.problems() == [])

# 13. Shift held while drawing changes nothing (the flow is the tool's; a click on a river turns it).
t = fresh()
drag(t, [(5.9, 2.0), (3.1, 2.0)], shift=True)
check('Shift held while drawing: the same flow', [p(x, 2).we for x in (3, 4, 5)] == [C.CARDINALDIRECTION_EAST] * 3)
t = fresh()
t.frame(4.5, 2.02, True, False, True)
t.frame(4.5, 2.02, False, False, True)
check('Shift and a click that does not move: no river (the WorldBuilder\'s menu)', sum(q.w + q.n for q in THE_MAP[0].p.values()) == 0)
t = fresh()
t.frame(4.5, 2.02, False, False, False)
plain = t.marks()[3][0]
t.frame(4.5, 2.02, False, False, True)
turned = t.marks()[3][0]
check('Shift held over an edge: the same mark', plain[:4] == turned[:4])

# 14. A lake and the sea: along y = 1 from the sea (corner (6, 1)) to the lake (plot (0, 1)), drawn
# towards the lake: it flows out of the lake, to the sea.
t = fresh()
drag(t, [(5.9, 1.0), (1.1, 1.0)])
check('between a lake and the sea, to the sea', [p(x, 1).we for x in range(1, 6)] == [C.CARDINALDIRECTION_EAST] * 5)
t = fresh()
drag(t, [(1.2, 2.0), (1.8, 2.0)])     # one edge, drawn east from the lake's corner (1, 2)
check('one edge by a lake flows into it', p(1, 2).n and p(1, 2).we == C.CARDINALDIRECTION_WEST)

# 15. Downhill: x = 2 from (2, 5) to (2, 3), whose corner touches the hills (1, 2); drawn down
# towards the hills, it flows away from them, north.
t = fresh()
drag(t, [(2.0, 4.9), (2.0, 3.1)])
check('it flows down from the hills', p(1, 3).ns == C.CARDINALDIRECTION_NORTH and p(1, 4).ns == C.CARDINALDIRECTION_NORTH)

# 16. A click on a river turns it round: the river through it, from where it starts to where it
# ends, up the longer branch where two meet, so that a join stays a join.
S, N, E_, W_ = C.CARDINALDIRECTION_SOUTH, C.CARDINALDIRECTION_NORTH, C.CARDINALDIRECTION_EAST, C.CARDINALDIRECTION_WEST
def press(t, x, y, shift=False, mods=False):
	t.frame(x, y, True, False, shift, mods)
	t.frame(x + 0.01, y, True, False, shift, mods)    # (a hand's shake on the same edge)
	t.frame(x + 0.01, y, False, False, shift, mods)
	t.click(x, y, False)
def count(): return sum(q.w + q.n for q in THE_MAP[0].p.values())
t = fresh()
drag(t, [(3.0, 4.9), (3.0, 2.1)])     # x = 3, flowing south
press(t, 3.0, 3.5)
check('a click on a river turns all of it', [p(2, y).ns for y in (4, 3, 2)] == [N] * 3 and count() == 3)
check('...one step of undo', t.undo() and [p(2, y).ns for y in (4, 3, 2)] == [S] * 3)
check('...and redo', t.undo(True) and [p(2, y).ns for y in (4, 3, 2)] == [N] * 3)
t.undo()
t.click(3.0, 2.5, False)
check('a click no frame saw turns it too', [p(2, y).ns for y in (4, 3, 2)] == [N] * 3)
t.undo()
def joined():
	t = fresh()
	drag(t, [(3.0, 4.9), (3.0, 2.1)])     # x = 3 south: (3, 5) to (3, 2)
	drag(t, [(0.2, 4.0), (2.9, 4.0)])     # y = 4 east into it at (3, 4): three edges, the longer branch
	return t
t = joined()
check('(the join: the branch flows into the river)', [p(x, 4).we for x in (0, 1, 2)] == [E_] * 3 and t.r.flow((3, 4)) == (2, 1))
press(t, 3.0, 2.5)                     # below the join
check('below a join: it goes up the longer branch', [p(x, 4).we for x in (0, 1, 2)] == [W_] * 3 and p(2, 2).ns == N and p(2, 3).ns == N)
check('...the shorter branch is left as it was, and the join stays a join', p(2, 4).ns == S and t.r.flow((3, 4)) == (2, 1))
check('...no split, no water both ways', [w for w in t.r.problems() if w[0] == 'split'] == [])
t = joined()
press(t, 1.5, 4.0)                     # on the branch
check('on a branch: the branch and the river below the join', [p(x, 4).we for x in (0, 1, 2)] == [W_] * 3 and p(2, 3).ns == N and p(2, 2).ns == N and p(2, 4).ns == S)
check('...a join still', t.r.flow((3, 4)) == (2, 1))
t = joined()
press(t, 3.0, 4.5)                     # the short arm above the join
check('on the shorter arm: it and the river below', p(2, 4).ns == N and p(2, 3).ns == N and p(2, 2).ns == N and [p(x, 4).we for x in (0, 1, 2)] == [E_] * 3)
check('...a join still', t.r.flow((3, 4)) == (2, 1))
t = fresh()
drag(t, [(3.0, 4.9), (3.0, 2.1)])
for x in (0, 1, 2):
	t.r.set(('h', x, 4), -1)              # out of the river, west: a split at (3, 4)
t.changed()
check('(a split)', t.r.flow((3, 4)) == (1, 2))
press(t, 1.5, 4.0)
check('a click on a branch out of a river turns only the branch: a join', [p(x, 4).we for x in (0, 1, 2)] == [E_] * 3 and p(2, 4).ns == S and t.r.flow((3, 4)) == (2, 1))
t = fresh()
drag(t, [(3.0, 4.9), (3.0, 2.1)])
drag(t, [(3.0, 3.5), (3.0, 1.2)])     # a drag that starts on the river and goes on past it
check('a drag that starts on a river turns nothing', [p(2, y).ns for y in (4, 3, 2)] == [S] * 3 and p(2, 1).w)
t = fresh()
drag(t, [(3.0, 4.9), (3.0, 2.1)])
drag(t, [(3.0, 3.6), (3.0, 3.4)], right=True)
check('the right button takes away, turns nothing', not p(2, 3).w and p(2, 4).ns == S and p(2, 2).ns == S)
t = fresh()
drag(t, [(3.0, 4.9), (3.0, 2.1)])
press(t, 3.0, 3.5, shift=True)
check('Shift and a click on a river: nothing (the menu)', [p(2, y).ns for y in (4, 3, 2)] == [S] * 3)
press(t, 3.0, 3.5, mods=True)
check('Ctrl or Alt and a click: nothing', [p(2, y).ns for y in (4, 3, 2)] == [S] * 3)
press(t, 1.5, 2.02, mods=True)
check('...and no new edge either', not p(1, 2).n)
t.frame(3.0, 3.5, False, False)
hv = t.marks()[3]
check('over a river, its mark shows the river a click would turn, the other way', len(hv) == 3 and all(h[9] for h in hv) and all(h[3] > h[1] for h in hv))
t.frame(3.0, 3.5, False, False, True)
check('...with Shift, only that edge as it is (a click is the menu)', len(t.marks()[3]) == 1 and t.marks()[3][0][1] > t.marks()[3][0][3])

# 17. Drawn across a river (x = 3, flowing south), from the lake's corner (1, 2) east to (5, 2):
# each side flows into the river, the lake's side out of the lake (the user's case, 2027-01-01).
def river3():
	t = fresh()
	for y in range(0, 6):
		p(2, y).setWOfRiver(True, C.CARDINALDIRECTION_SOUTH)
	return t
for pts, how in (([(1.1, 2.0), (4.9, 2.0)], 'east'), ([(4.9, 2.0), (1.1, 2.0)], 'west')):
	t = river3()
	drag(t, pts)
	E, Wd = C.CARDINALDIRECTION_EAST, C.CARDINALDIRECTION_WEST
	check('across a river, drawn %s: both sides flow into it' % how, [p(x, 2).we for x in range(1, 5)] == [E, E, Wd, Wd] and t.r.problems() == [])
# The sea before a river: from the river's side (corner (3, 2)) to the sea's corner (6, 2), drawn
# either way, it flows to the sea; the river splits there, which is marked.
for pts, how in (([(3.1, 2.0), (5.9, 2.0)], 'towards the sea'), ([(5.9, 2.0), (3.1, 2.0)], 'from the sea')):
	t = river3()
	drag(t, pts)
	check('between a river and the sea, drawn %s: to the sea, a split marked' % how, [p(x, 2).we for x in range(3, 6)] == [C.CARDINALDIRECTION_EAST] * 3 and ('split', (3, 2)) in t.r.problems())

print('%d failed' % len(fails))
sys.exit(1 if fails else 0)
