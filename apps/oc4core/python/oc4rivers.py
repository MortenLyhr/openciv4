## openciv4: the WorldBuilder's river tool, edge by edge.
##
## The original's tool (CvWorldBuilderScreen.placeObject with the river, the last item of the
## route list) takes clicks on plots: a plot to start, then one of the eight around it, and each
## click lays the south or east edges of both plots (placeRiverN ... placeRiverSE), so that a
## bend leaves bits of river on the plots beside it; a right click takes away both edges of one
## plot. Here, while that item is chosen, the mouse is on the edges themselves: held down, the
## left button puts a river on each edge it passes over, the right one takes them away. A click
## does one edge. The edge under the mouse shows first, with the way it would flow. Ctrl+Z takes
## back the last stroke (or click), Ctrl+Y or Ctrl+Shift+Z does it again.
##
## What is stored is what the game stores (CvPlot's setWOfRiver, setNOfRiver and their
## directions), so a map made with it is a map of the original's: its WorldBuilder save is the
## same file. The rules are the game core's own, as its map maker keeps them
## (CvMapGenerator::doRiver, CvPlot::hasCoastAtSECorner): a river runs only between two land
## plots, ends where its corner touches water, and does not split. A stroke's new river flows
## one way as a whole: to the sea it touches, else so that the river stays whole (into a river it
## meets, on from a mouth, up from a source), else to a lake it touches, else downhill (the map
## maker's own heights), else the way it was dragged. Drawn across a river, each side of it flows
## into that river. A click on a river turns it round: the
## river through that edge, from where it starts to where it ends, up the longer branch where two
## meet, so that a join stays a join and no river flows two ways. Over a river, its mark shows what
## a click would make. (A click with Shift, Ctrl or Alt that does not move is the WorldBuilder's
## own, its menu, as in the original; it lays and turns nothing.)
##
## Coordinates: the game's, y to the north. A corner (X, Y) is the plot (X - 1, Y)'s south-east
## corner. An edge is ('v', X, y), the line x = X from (X, y) to (X, y + 1), the east edge of plot
## (X - 1, y) (its isWOfRiver, flowing north or south), or ('h', x, Y), the line y = Y from (x, Y)
## to (x + 1, Y), the south edge of plot (x, Y) (its isNOfRiver, flowing east or west). +1 is
## north for 'v' and east for 'h'.

import CvPythonExtensions as _cpe


_NEAR = 0.3      # (plots) how near an edge the pointer must be, held down, to take it
_MIDDLE = 0.2    # held down, the pointer takes an edge only away from its ends (crossing a corner takes none)
_CLICK = 0.45    # a click takes the nearest edge within this
_STEP = 0.15     # the pointer's way between two frames is looked at this often
_STILL = 0.1     # held down, the pointer is still where it was pressed until this far from it (a click's shake)

_RIVER = (0.35, 0.75, 1.0)
_BUILD = (0.1, 0.83, 1.0)
_TAKE = (1.0, 0.3, 0.24)
_NO = (0.85, 0.85, 0.85)
_PROBLEM = (1.0, 0.44, 0.35)


class _Map(object):
	"""The game's map through its Python API (a stand-in in the tests)."""

	def __init__(self):
		m = _cpe.CyMap()
		self.m, self.w, self.h = m, m.getGridWidth(), m.getGridHeight()
		self.wrapX, self.wrapY = m.isWrapX(), m.isWrapY()

	def plot(self, x, y):
		if self.wrapX:
			x %= self.w
		if self.wrapY:
			y %= self.h
		if x < 0 or y < 0 or x >= self.w or y >= self.h:
			return None
		p = self.m.plot(x, y)
		return None if p is None or p.isNone() else p


_K = {}  # the game's numbers, looked up the first time (this module is read before the game's are there)


def _k(name):
	if not _K:
		P, C = _cpe.PlotTypes, _cpe.CardinalDirectionTypes
		_K.update(peak=int(P.PLOT_PEAK), hills=int(P.PLOT_HILLS), N=C.CARDINALDIRECTION_NORTH, S=C.CARDINALDIRECTION_SOUTH,
			E=C.CARDINALDIRECTION_EAST, W=C.CARDINALDIRECTION_WEST, none=C.NO_CARDINALDIRECTION)
	return _K[name]


class Rivers(object):
	"""The river edges of a map, read and set through its plots."""

	def __init__(self, m):
		self.map = m

	# ---- the edges ----
	def norm(self, e):
		k, a, b = e
		if self.map.wrapX:
			a %= self.map.w
		if self.map.wrapY:
			b %= self.map.h
		return (k, a, b)

	def sides(self, e):
		"""The two plots beside an edge (None off the map)."""
		k, a, b = e
		if k == 'v':
			return self.map.plot(a - 1, b), self.map.plot(a, b)
		return self.map.plot(a, b - 1), self.map.plot(a, b)

	def holder(self, e):
		"""The plot that stores an edge."""
		k, a, b = e
		return self.map.plot(a - 1, b) if k == 'v' else self.map.plot(a, b)

	def ok(self, e):
		"""Whether a river may run there: land on both sides (CvMapGenerator::doRiver lays none by water)."""
		p, q = self.sides(e)
		return p is not None and q is not None and not p.isWater() and not q.isWater()

	def get(self, e):
		"""+1 or -1 (north / east is +1), 0 a river of no way, None none."""
		p = self.holder(e)
		if p is None:
			return None
		if e[0] == 'v':
			if not p.isWOfRiver():
				return None
			d = int(p.getRiverNSDirection())
			return 1 if d == int(_k('N')) else -1 if d == int(_k('S')) else 0
		if not p.isNOfRiver():
			return None
		d = int(p.getRiverWEDirection())
		return 1 if d == int(_k('E')) else -1 if d == int(_k('W')) else 0

	def raw(self, e):
		"""What the plot holds for the edge, as it is: (flag, direction)."""
		p = self.holder(e)
		if p is None:
			return None
		if e[0] == 'v':
			return (bool(p.isWOfRiver()), p.getRiverNSDirection())
		return (bool(p.isNOfRiver()), p.getRiverWEDirection())

	def put(self, e, raw):
		"""Back as raw() had it."""
		p = self.holder(e)
		if p is None or raw is None:
			return
		if e[0] == 'v':
			p.setWOfRiver(raw[0], raw[1])
		else:
			p.setNOfRiver(raw[0], raw[1])

	def set(self, e, d):
		"""d +1 / -1, or None to take it away."""
		p = self.holder(e)
		if p is None:
			return
		if e[0] == 'v':
			p.setWOfRiver(d is not None, _k('none') if d is None else _k('N') if d > 0 else _k('S'))
		else:
			p.setNOfRiver(d is not None, _k('none') if d is None else _k('E') if d > 0 else _k('W'))

	def ends(self, e):
		k, a, b = e
		return ((a, b), (a, b + 1)) if k == 'v' else ((a, b), (a + 1, b))

	def at(self, c):
		"""The edges at a corner, each with the way it leaves the corner (+1 / -1)."""
		X, Y = c
		return ((self.norm(('v', X, Y)), 1), (self.norm(('v', X, Y - 1)), -1), (self.norm(('h', X, Y)), 1), (self.norm(('h', X - 1, Y)), -1))

	def flow(self, c):
		"""How many river edges flow into the corner, and out of it."""
		i = o = 0
		for e, s in self.at(c):
			d = self.get(e)
			if d is None or d == 0:
				continue
			if d == s:
				o += 1
			else:
				i += 1
		return i, o

	def wet(self, c):
		"""The corner touches water (CvPlot::hasCoastAtSECorner of the plot west of it)."""
		X, Y = c
		for x, y in ((X - 1, Y - 1), (X, Y - 1), (X - 1, Y), (X, Y)):
			p = self.map.plot(x, y)
			if p is not None and p.isWater():
				return True
		return False

	def border(self, c):
		X, Y = c
		return (not self.map.wrapX and (X <= 0 or X >= self.map.w)) or (not self.map.wrapY and (Y <= 0 or Y >= self.map.h))

	def corner(self, c):
		X, Y = c
		if self.map.wrapX:
			X %= self.map.w
		if self.map.wrapY:
			Y %= self.map.h
		return (X, Y)

	def _flow(self, c, mine):
		"""flow(c), the edges in mine left out."""
		i = o = 0
		for e, s in self.at(c):
			if e in mine:
				continue
			d = self.get(e)
			if d is None or d == 0:
				continue
			if d == s:
				o += 1
			else:
				i += 1
		return i, o

	def ocean(self, c):
		"""The corner touches water that is not a lake (CvPlot::isLake: an area of water no bigger
		than LAKE_MAX_AREA_SIZE plots)."""
		X, Y = c
		for x, y in ((X - 1, Y - 1), (X, Y - 1), (X - 1, Y), (X, Y)):
			p = self.map.plot(x, y)
			if p is not None and p.isWater() and not p.isLake():
				return True
		return False

	def height(self, c):
		"""How high a corner is, on the map maker's scale (CvMapGenerator::getRiverValueAtPlot:
		(NUM_PLOT_TYPES - the plot type) * 20, so a peak 80, hills 60, flat land 40, water 20), the
		mean of the plots round it."""
		X, Y = c
		s = n = 0
		for x, y in ((X - 1, Y - 1), (X, Y - 1), (X - 1, Y), (X, Y)):
			p = self.map.plot(x, y)
			if p is not None:
				s += (4 - int(p.getPlotType())) * 20
				n += 1
		return float(s) / n if n else 0.0

	def orient(self, a, b, mine=(), drag=0):
		"""Which way a new stretch of river between the corners a and b flows: +1 from a to b, -1
		from b to a. mine: its own edges (not counted as river there already). The first that says:
		1. to the sea, the end touching water that is not a lake (the map maker's river ends at the
		first water it touches, CvPlot::hasCoastAtSECorner), even when the other end meets a river
		(the user's choice, 2027-01-01: then that river splits there, which is marked);
		2. it stays one river: into a river it meets, on from where one ends, up from where one
		starts, never a split (as the map maker's, which stops where it meets another river);
		3. to the water: the end touching a lake;
		4. downhill (the map maker's river goes to its lowest neighbour each step);
		5. the way it was drawn (drag: +1 from a to b)."""
		def good(c, mouth):
			if self.wet(c):
				return 0
			i, o = self._flow(c, mine)
			if mouth:
				return 1 if o else -1 if i else 0
			return -1 if o else 1 if i else 0
		oa, ob = self.ocean(a), self.ocean(b)
		if oa != ob:
			return 1 if ob else -1
		s1, s2 = good(b, True) + good(a, False), good(a, True) + good(b, False)
		if s1 != s2:
			return 1 if s1 > s2 else -1
		wa, wb = self.wet(a), self.wet(b)
		if wa != wb:
			return 1 if wb else -1
		ha, hb = self.height(a), self.height(b)
		if ha != hb:
			return 1 if ha > hb else -1
		return 1 if drag >= 0 else -1

	def guess(self, e, drag=0):
		"""The way one new edge would flow (+1 / -1), as orient has it."""
		a, b = self.ends(e)
		return self.orient(self.corner(a), self.corner(b), (e,), drag)

	def _next(self, c, down, seen):
		"""The river edges at corner c that lead on from it: down, those flowing out of it; up, those
		flowing into it (the edges in seen left out). Each (edge, its other corner)."""
		out = []
		for e, s in self.at(c):
			if e in seen:
				continue
			d = self.get(e)
			if d is None or d == 0:
				continue
			if (d == s) == down:
				p, q = self.ends(e)
				p, q = self.corner(p), self.corner(q)
				out.append((e, q if p == c else p))
		return out

	def _long(self, c, down, seen, n=0):
		"""How many edges the longest way on from c is (down or up the river)."""
		if n > 400:
			return 0
		best = 0
		for e, o in self._next(c, down, seen):
			best = max(best, 1 + self._long(o, down, seen | set([e]), n + 1))
		return best

	def reach(self, e):
		"""The river a click on edge e turns round: from e down to where it ends and up to where it
		starts, the longer branch where two meet (the one met first, if as long; going down, where
		one splits, the same). Going up, it stops where the river splits, so that a branch flowing out
		of a river comes to flow into it. [] if e has no river with a way."""
		d = self.get(e)
		if d is None or d == 0:
			return []
		a, b = self.ends(e)
		a, b = self.corner(a), self.corner(b)
		frm, to = (a, b) if d > 0 else (b, a)
		path, seen = [e], set([e])
		for c, down in ((to, True), (frm, False)):
			while True:
				nx = self._next(c, down, seen)
				# (up to a split: there it stops, and the split is a join)
				if not nx or (not down and self._next(c, True, seen)):
					break
				if len(nx) > 1:
					nx = sorted(nx, key=lambda x: -self._long(x[1], down, seen | set([x[0]])))
				e2, c = nx[0]
				path.append(e2)
				seen.add(e2)
		return path

	# ---- where the pointer is ----
	def under(self, fx, fy):
		"""The edge nearest the point (in plots), how far from it, and how far along it (0 to 1)."""
		X, y = int(round(fx)), _floor(fy)
		x, Y = _floor(fx), int(round(fy))
		v, h = self.norm(('v', X, y)), self.norm(('h', x, Y))
		dv, dh = abs(fx - X), abs(fy - Y)
		hasV, hasH = None not in self.sides(v), None not in self.sides(h)
		if hasV and (not hasH or dv <= dh):
			return v, dv, fy - y
		if hasH:
			return h, dh, fx - x
		return None, 9, 0

	# ---- all of them ----
	def all(self):
		out = []
		for y in range(self.map.h):
			for x in range(self.map.w):
				p = self.map.plot(x, y)
				if p is None:
					continue
				if p.isWOfRiver():
					e = self.norm(('v', x + 1, y))
					out.append((e, self.get(e)))
				if p.isNOfRiver():
					e = ('h', x, y)
					out.append((e, self.get(e)))
		return out

	def problems(self, edges=None):
		"""What the game's map maker would never make: (what, corner or edge). Beside water: an edge
		with water on a side; a split: a corner two edges flow out of; an end on land: a corner a
		river flows into and none out of, away from water and the map's edge."""
		out, seen = [], set()
		for e, d in (edges if edges is not None else self.all()):
			if not self.ok(e):
				out.append(('water', e))
			for c in self.ends(e):
				c = self.norm(('c',) + c)[1:]
				if c in seen:
					continue
				seen.add(c)
				i, o = self.flow(c)
				if o >= 2:
					out.append(('split', c))
				elif i >= 1 and o == 0 and not self.wet(c) and not self.border(c):
					out.append(('end', c))
		return out


def _floor(v):
	i = int(v)
	return i - 1 if v < 0 and i != v else i


class Tool(object):
	"""The mouse on the map while the river is chosen (frame, click), and what it shows (marks)."""

	def __init__(self, rivers, history=None):
		self.r = rivers
		# the strokes done and undone, each [(edge, before, after)]: Ctrl+Z, Ctrl+Y (kept while the WorldBuilder is up)
		self.history = history if history is not None else {'done': [], 'undone': []}
		self.last = None      # the pointer's point the frame before
		self.stroke = None    # a button held: {'add', 'drag', 'pending', 'n'}
		self.ended = False    # a stroke ended this frame (its click is not one of its own)
		self.hover = None     # the edge under the pointer
		self.shift = False    # Shift held: a click is the WorldBuilder's own (its menu)
		self.mods = False     # Ctrl or Alt held: a click is the WorldBuilder's own
		self.turnMark = None  # (hover, version, the edges a click would turn)
		self.version = 0      # of the marks of all rivers
		self.edges = None
		self.problems = None

	def changed(self):
		self.edges = self.problems = None
		self.version += 1

	def _paint(self, e):
		s = self.stroke
		before = self.r.raw(e)
		if s['add']:
			if self.r.get(e) is not None or not self.r.ok(e):
				return
			self.r.set(e, self.r.guess(e, s['drag']))
			s.setdefault('added', []).append(e)
			s.setdefault('dragOf', {})[e] = s['drag']
		else:
			if self.r.get(e) is None:
				return
			self.r.set(e, None)
		s['n'] += 1
		s.setdefault('did', []).append([e, before, self.r.raw(e)])
		if s['add']:
			self._orient()
		self.changed()

	def _orient(self):
		"""The stroke's new river decided as a whole: each stretch of it with two ends flows one way,
		as Rivers.orient says for its ends. A stroke that forks or closes
		keeps each edge's own way."""
		s = self.stroke
		r = self.r
		added = [e for e in s.get('added', ()) if r.get(e) is not None]
		if not added:
			return
		order = dict((e, i) for i, e in enumerate(added))
		at = {}
		for e in added:
			for c in r.ends(e):
				at.setdefault(r.corner(c), []).append(e)
		seen = set()
		for first in added:
			if first in seen:
				continue
			# (the stretch: the edges joined to it through corners)
			part, todo = set(), [first]
			while todo:
				e = todo.pop()
				if e in part:
					continue
				part.add(e)
				for c in r.ends(e):
					todo.extend(at[r.corner(c)])
			seen |= part
			corners = {}
			for e in part:
				for c in r.ends(e):
					c = r.corner(c)
					corners[c] = corners.get(c, 0) + 1
			ends = [c for c, n in corners.items() if n == 1]
			if max(corners.values()) > 2 or len(ends) != 2:
				continue
			ends.sort()
			a, b = ends
			# (walked from a to b: each edge with the corner it is left from)
			walk, c, prev = [], a, None
			while c != b:
				e = [x for x in at[c] if x in part and x != prev][0]
				walk.append((e, c))
				p, q = r.ends(e)
				c = r.corner(q) if r.corner(p) == c else r.corner(p)
				prev = e
			if len(walk) == 1:
				e = walk[0][0]
				d0 = s['dragOf'].get(e, 0)
				drag = d0 if r.corner(r.ends(e)[0]) == a else -d0
			else:
				drag = 1 if order[walk[0][0]] < order[walk[-1][0]] else -1
			# (cut where it meets a river already there: each piece flows as its own ends say, so a
			# stroke drawn across a river flows into it from both sides)
			pieces, cur = [], []
			for i, (e, frm) in enumerate(walk):
				if cur and any(x not in part and r.get(x) is not None for x, _ in r.at(frm)):
					pieces.append(cur)
					cur = []
				cur.append((e, frm))
			pieces.append(cur)
			for piece in pieces:
				pa = piece[0][1]
				p, q = r.ends(piece[-1][0])
				p, q = r.corner(p), r.corner(q)
				pb = q if p == piece[-1][1] else p
				d = r.orient(pa, pb, part, drag)
				for e, frm in piece:
					way = 1 if r.corner(r.ends(e)[0]) == frm else -1
					if d < 0:
						way = -way
					if r.get(e) != way:
						r.set(e, way)

	def _keep(self):
		"""The stroke just ended, one step of undo."""
		did = self.stroke.get('did') if self.stroke else None
		if did:
			for step in did:     # (as the stroke left them: _orient may have turned its edges)
				step[2] = self.r.raw(step[0])
			h = self.history
			h['done'].append(did)
			del h['done'][:-100]
			h['undone'] = []

	def undo(self, again=False):
		"""Ctrl+Z: the last stroke taken back (again: Ctrl+Y, the last one undone done again).
		Whether there was one."""
		if self.stroke:
			self._end()
		h = self.history
		src, dst = (h['undone'], h['done']) if again else (h['done'], h['undone'])
		if not src:
			return False
		did = src.pop()
		for e, before, after in (did if again else reversed(did)):
			self.r.put(e, after if again else before)
		dst.append(did)
		self.changed()
		return True

	def frame(self, fx, fy, left, right, shift=False, mods=False):
		"""Each frame: the point under the mouse in plots (fx < 0: off the map), the buttons held,
		Shift, Ctrl or Alt held (a click is the script's)."""
		self.ended = False
		self.mods = bool(mods)
		self.shift = bool(shift)
		on = fx >= 0
		p = (fx, fy) if on else None
		if self.stroke and not (left if self.stroke['add'] else right):
			self._end()
		if not self.stroke and on and (left or right) and not (left and right):
			self.stroke = {'add': bool(left), 'drag': 0, 'pending': None, 'n': 0}
			e, d, along = self.r.under(fx, fy)
			if e is not None and d < _CLICK:
				# (a new edge waits for the first move, which says the way it flows; a river there
				# is turned round if the button comes up with no other edge passed)
				if left:
					self.stroke['pending'] = e
					if self.r.get(e):
						self.stroke['turn'] = e
				else:
					self._paint(e)
			self.last = p
		elif self.stroke and on and self.last and not self.stroke.get('moved') and \
				((fx - self.last[0]) ** 2 + (fy - self.last[1]) ** 2) ** 0.5 < _STILL:
			p = self.last   # (still where it was pressed: a click so far)
		elif self.stroke and on and self.last:
			self.stroke['moved'] = True
			ax, ay = self.last
			dist = ((fx - ax) ** 2 + (fy - ay) ** 2) ** 0.5
			if dist > 3:
				ax, ay = fx, fy   # (a jump: the camera moved under the mouse, or it left the map)
			n = max(1, int(dist / _STEP) + 1)
			for i in range(1, n + 1):
				qx, qy = ax + (fx - ax) * i / n, ay + (fy - ay) * i / n
				e, d, along = self.r.under(qx, qy)
				if e is None or d >= _NEAR or along < _MIDDLE or along > 1 - _MIDDLE:
					continue
				if e != self.stroke.get('turn'):
					self.stroke['turn'] = None
				mv = (fy - ay) if e[0] == 'v' else (fx - ax)
				if abs(mv) > 0.02:
					self.stroke['drag'] = 1 if mv > 0 else -1
				pend = self.stroke['pending']
				if pend is not None and self.stroke['drag']:
					self.stroke['pending'] = None
					if pend != e:
						drag = self.stroke['drag']
						self.stroke['drag'] = drag if pend[0] == e[0] else 0
						self._paint(pend)
						self.stroke['drag'] = drag
				self._paint(e)
		self.last = p
		e, d, along = self.r.under(fx, fy) if on else (None, 9, 0)
		self.hover = e if e is not None and d < _CLICK else None

	def _end(self):
		s = self.stroke
		# (Shift, Ctrl or Alt and a click that never moved: the WorldBuilder's own click, its menu; no river)
		still = not s['n']
		menu = (self.shift or self.mods) and still
		if s['pending'] is not None and not menu:
			self._paint(s['pending'])
		if s.get('turn') and still and not menu:
			self._turn(s['turn'])
		self._keep()
		self.stroke = None
		self.ended = True

	def _turn(self, e):
		"""A click on a river: the river through it the other way (Rivers.reach), one step of undo."""
		s = self.stroke
		for x in self.r.reach(e):
			before = self.r.raw(x)
			self.r.set(x, -self.r.get(x))
			s.setdefault('did', []).append([x, before, self.r.raw(x)])
			s['n'] += 1
		self.changed()

	def click(self, fx, fy, right):
		"""A click no frame saw held (quicker than a frame, or a scripted one): one edge."""
		if self.ended:
			self.ended = False
			return
		if fx < 0:
			return
		e, d, along = self.r.under(fx, fy)
		if e is None or d >= _CLICK:
			return
		self.stroke = {'add': not right, 'drag': 0, 'pending': None, 'n': 0}
		if not right and self.r.get(e):
			self._turn(e)
		else:
			self._paint(e)
		self._keep()
		self.stroke = None

	def marks(self):
		"""(version, the lines and rings of all rivers and their problems, the lines of the edge
		under the mouse); a line (x0, y0, x1, y1, r, g, b, alpha, width, arrow, dashed), from where
		it flows, a ring (x, y, radius, r, g, b, alpha, width)."""
		if self.edges is None:
			self.edges = self.r.all()
			self.problems = self.r.problems(self.edges)
		lines, rings = [], []
		for e, d in self.edges:
			lines.append(_line(self.r, e, d or 1, _RIVER, 0.9, 2.5, bool(d), False))
		for what, at in self.problems:
			if what == 'water':
				lines.append(_line(self.r, at, 1, _PROBLEM, 0.95, 4, False, True))
			else:
				rings.append((float(at[0]), float(at[1]), 0.22) + _PROBLEM + (0.95, 3.0))
		hover = []
		e = self.hover
		if e is not None:
			had = self.r.get(e)
			taking = self.stroke is not None and not self.stroke['add']
			if had is not None:
				if taking:
					hover.append(_line(self.r, e, had or 1, _TAKE, 1.0, 5, bool(had), False))
				elif self.stroke is None and had and not self.shift and not self.mods:
					# (what a click would make: the river through it, the other way)
					if self.turnMark is None or self.turnMark[:2] != (e, self.version):
						self.turnMark = (e, self.version, self.r.reach(e))
					for x in self.turnMark[2]:
						hover.append(_line(self.r, x, -self.r.get(x), (1, 1, 1), 1.0, 5 if x == e else 3.5, True, False))
				elif self.stroke is None:
					hover.append(_line(self.r, e, had or 1, (1, 1, 1), 1.0, 5, bool(had), False))
			elif not taking:
				if self.r.ok(e):
					d = self.r.guess(e, self.stroke['drag'] if self.stroke else 0)
					hover.append(_line(self.r, e, d, _BUILD, 1.0, 5, True, True))
				else:
					hover.append(_line(self.r, e, 1, _NO, 0.8, 3, False, True))
					hover.extend(_cross(self.r, e))
		return self.version, lines, rings, hover


def _line(r, e, d, color, alpha, width, arrow, dashed):
	(ax, ay), (bx, by) = r.ends(e)
	if d < 0:
		ax, ay, bx, by = bx, by, ax, ay
	return (float(ax), float(ay), float(bx), float(by)) + tuple(color) + (alpha, float(width), arrow, dashed)


def _cross(r, e):
	"""An X over an edge no river may run on."""
	(ax, ay), (bx, by) = r.ends(e)
	mx, my, s = (ax + bx) / 2.0, (ay + by) / 2.0, 0.12
	return [(mx - s, my - s, mx + s, my + s) + _TAKE + (0.9, 3.0, False, False), (mx - s, my + s, mx + s, my - s) + _TAKE + (0.9, 3.0, False, False)]


# ---- the WorldBuilder ----
_tool = [None]
_history = {'done': [], 'undone': []}


def chosen():
	"""Whether the WorldBuilder's river is the item chosen (CvWorldBuilderScreen's terrain tab,
	its route list, the item after the last route). A WorldBuilder of another make (a mod's)
	that has none of these keeps its own way."""
	try:
		import CvScreensInterface
		wb = CvScreensInterface.worldBuilderScreen
		if not wb.m_bNormalMap or wb.m_bUnitEdit or wb.m_bCityEdit or wb.m_bReveal or wb.m_bDiplomacy or wb.m_bLandmark:
			return False
		if _cpe.CyInterface().isInAdvancedStart():
			return False
		tab = wb.m_normalMapTabCtrl.getActiveTab()
		return tab == wb.m_iTerrainTabID and wb.m_iNormalMapCurrentList[tab] == wb.m_iRouteListID and \
			wb.m_iNormalMapCurrentIndexes[tab] == _cpe.CyGlobalContext().getNumRouteInfos()
	except Exception:
		return False


def tool():
	if _tool[0] is None:
		_tool[0] = Tool(Rivers(_Map()), _history)
		# (the original's own start plot, with its highlight, is not used)
		try:
			import CvScreensInterface
			wb = CvScreensInterface.worldBuilderScreen
			if wb.m_pRiverStartPlot != -1:
				wb.m_pRiverStartPlot = -1
				_cpe.CyEngine().clearColoredPlots(_cpe.PlotLandscapeLayers.PLOT_LANDSCAPE_LAYER_REVEALED_PLOTS)
		except Exception:
			pass
	return _tool[0]


def stop(closed=False):
	"""The river no longer chosen: the next time reads the map afresh (another tool may have changed
	it). The WorldBuilder closed: its strokes are forgotten too."""
	_tool[0] = None
	if closed:
		_history['done'], _history['undone'] = [], []


def undo(again=False):
	"""Ctrl+Z (again: Ctrl+Y or Ctrl+Shift+Z) while the river is chosen."""
	return tool().undo(again)


def frame(fx, fy, left, right, shift=False, mods=False):
	t = tool()
	# (the script's own held buttons stay down, so that its mouseOverPlot places nothing)
	try:
		import CvScreensInterface
		wb = CvScreensInterface.worldBuilderScreen
		wb.m_bLeftMouseDown = wb.m_bRightMouseDown = False
	except Exception:
		pass
	t.frame(fx, fy, left, right, shift, mods)


def click(fx, fy, right):
	tool().click(fx, fy, right)


def marks():
	return tool().marks()


def refresh():
	"""Every so often while it is chosen: the map read again (the other tools may have put water
	where a river was)."""
	tool().changed()
