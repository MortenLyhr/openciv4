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
## plots, ends where its corner touches water, and does not split. Flow is not chosen by hand:
## a new river flows the way it is dragged; one built onto a river flows so that the river stays
## whole (into it, or on from its mouth, or up from its source); else downhill.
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

	def height(self, c):
		X, Y = c
		s = n = 0
		for x, y in ((X - 1, Y - 1), (X, Y - 1), (X - 1, Y), (X, Y)):
			p = self.map.plot(x, y)
			if p is None:
				continue
			n += 1
			if not p.isWater():
				t = int(p.getPlotType())
				s += 4 if t == _k('peak') else 2.5 if t == _k('hills') else 1
		return float(s) / n if n else 0.0

	def guess(self, e, drag=0):
		"""The way a new river edge flows: the way that keeps the river whole (no split, no two
		rivers meeting head on where there is no water), then the way it was dragged, then downhill
		and to the water."""
		a, b = self.ends(e)

		def cost(p, q, d):
			fp, fq = self.flow(p), self.flow(q)
			c = 0
			if fp[1] >= 1:
				c += 20
			if fq[0] >= 1 and fq[1] == 0 and not self.wet(q) and not self.border(q):
				c += 8
			if drag and drag == d:
				c -= 6
			hp, hq = self.height(p), self.height(q)
			c += (hq > hp) - (hq < hp)
			if self.wet(q):
				c -= 1
			if self.wet(p):
				c += 2
			return c
		return 1 if cost(a, b, 1) <= cost(b, a, -1) else -1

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
		else:
			if self.r.get(e) is None:
				return
			self.r.set(e, None)
		s['n'] += 1
		s.setdefault('did', []).append((e, before, self.r.raw(e)))
		self.changed()

	def _keep(self):
		"""The stroke just ended, one step of undo."""
		did = self.stroke.get('did') if self.stroke else None
		if did:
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

	def frame(self, fx, fy, left, right):
		"""Each frame: the point under the mouse in plots (fx < 0: off the map), the buttons held."""
		self.ended = False
		on = fx >= 0
		p = (fx, fy) if on else None
		if self.stroke and not (left if self.stroke['add'] else right):
			self._end()
		if not self.stroke and on and (left or right) and not (left and right):
			self.stroke = {'add': bool(left), 'drag': 0, 'pending': None, 'n': 0}
			e, d, along = self.r.under(fx, fy)
			if e is not None and d < _CLICK:
				# (a new edge waits for the first move, which says the way it flows)
				if left:
					self.stroke['pending'] = e
				else:
					self._paint(e)
			self.last = p
		elif self.stroke and on and self.last:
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
		if self.stroke['pending'] is not None:
			self._paint(self.stroke['pending'])
		self._keep()
		self.stroke = None
		self.ended = True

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
				if taking or self.stroke is None:
					hover.append(_line(self.r, e, had or 1, _TAKE if taking else (1, 1, 1), 1.0, 5, bool(had), False))
			elif not taking:
				if self.r.ok(e):
					hover.append(_line(self.r, e, self.r.guess(e, self.stroke['drag'] if self.stroke else 0), _BUILD, 1.0, 5, True, True))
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


def frame(fx, fy, left, right):
	t = tool()
	# (the script's own held buttons stay down, so that its mouseOverPlot places nothing)
	try:
		import CvScreensInterface
		wb = CvScreensInterface.worldBuilderScreen
		wb.m_bLeftMouseDown = wb.m_bRightMouseDown = False
	except Exception:
		pass
	t.frame(fx, fy, left, right)


def click(fx, fy, right):
	tool().click(fx, fy, right)


def marks():
	return tool().marks()


def refresh():
	"""Every so often while it is chosen: the map read again (the other tools may have put water
	where a river was)."""
	tool().changed()
