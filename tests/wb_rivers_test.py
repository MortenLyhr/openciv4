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

# The map, north at the top: '~' ocean, 'h' hills, 'm' peak, '.' flat land.
ROWS = [
	"......~~",
	"......~~",
	"..h...~~",
	".mh.....",
	"......~~",
	"........"]
H, W = len(ROWS), len(ROWS[0])


class Plot(object):
	def __init__(self, x, y):
		self.x, self.y = x, y
		self.t = ROWS[H - 1 - y][x]
		self.n = self.w = False
		self.ns = self.we = C.NO_CARDINALDIRECTION
	def isNone(self): return False
	def isWater(self): return self.t == '~'
	def getPlotType(self): return {'~': 3, 'h': 1, 'm': 0}.get(self.t, 2)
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


def drag(t, points, right=False, steps=12):
	"""The button held from the first point along the others, a frame every 1/steps of the way."""
	t.frame(points[0][0], points[0][1], not right, right)
	for (ax, ay), (bx, by) in zip(points, points[1:]):
		for i in range(1, steps + 1):
			t.frame(ax + (bx - ax) * i / float(steps), ay + (by - ay) * i / float(steps), not right, right)
	t.frame(points[-1][0], points[-1][1], False, False)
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

print('%d failed' % len(fails))
sys.exit(1 if fails else 0)
