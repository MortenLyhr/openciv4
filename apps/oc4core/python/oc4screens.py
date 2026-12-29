## openciv4: the engine's Python screens, CyGInterfaceScreen and CyInterface.
##
## In the original game Civ4BeyondSword.exe draws the screens the scripts describe through
## CyGInterfaceScreen (CvMainInterface.py, the advisors, the Civilopedia, ...). Here each
## screen keeps its widgets as the scripts set them (positions, attachments, texts, art, the
## widget type and data the DLL acts on) and gives the host a flat display list to draw
## whenever something changed; the host sends the input back through CvScreensInterface.
## CyInterface asks the host's interface (selection, dirty bits, city screen).
##
## Coordinates are screen pixels. setX / addX place a widget absolutely, setXAt / addXAt
## relative to the widget it is attached to, attachX into its parent's flow (top to bottom,
## or left to right in a horizontal panel). A widget shows when it and the widgets it is
## attached to are shown; scroll panels clip what they hold.
##
## Tables, list boxes, scroll panels and multi-line texts in a box of their own clip what they
## hold and scroll with the mouse wheel. A click on a pull down opens its list over the
## screens; a click on a row of a table or a list box selects it (Ctrl adds or takes one,
## Shift a range) and the script hears NOTIFY_LISTBOX_ITEM_SELECTED.

import re
import time
import oc4host
import CvPythonExtensions as _cpe

_FONT_LEFT, _FONT_RIGHT, _FONT_CENTER = 1 << 0, 1 << 1, 1 << 2
_SORT_UP, _SORT_DOWN = 1 << 8, 1 << 9  # (a header's flags: its table is sorted by it, up or down)
_markup = re.compile(u'<[^<>]*>')

_version = [1]          # bumped on every change the display list shows
_screens = {}           # python file id -> _Screen
_shownSeq = [0]         # screens shown so far: each one's shownAt
_resolution = [1024, 768]
_logged = set()
_citySelection = [()]   # the cities a table's rows selected last
_drop = [None, 0]       # the pull down whose list is open (file id, name), and how far that list is scrolled
_areas = []             # what scrolls under the mouse, back to front: (x0, y0, x1, y1, file id, name, step, down, sideways)
_bars = {}              # the scroll bars: (file id, name, part) -> (x0, y0, x1, y1, a line's step)
_windows = {}           # the windows that can be dragged: (file id, key) -> [rectangle, smallest size, what to call]
_dragged = [None]       # (the drag under way: rectangle at its start, where it was pressed)
_sliders = {}           # the sliders: (file id, name) -> (x0, y0, x1, y1)
_dropRects = {}         # where each pull down is: (file id, name) -> (x0, y0, x1, y1)
_editFocus = [None]     # the edit box typed into: (file id, name), or None


def _setToggle(i):
	"""A minimap toggle switched from a script (CyInterface's toggle...): as its control does."""
	t = list(oc4host.map_toggles())
	t[i] = not t[i]
	oc4host.set_map_toggles(*t)


def _changed():
	_version[0] += 1


def researchState():
	"""The active player's research as a string that changes when the tech advisor should be told
	(the tech researched, its progress, the rate, the queue's places, the techs known, the turn); ''
	with no active player."""
	gc = _cpe.CyGlobalContext()
	game = _cpe.CyGame()
	iPlayer = game.getActivePlayer()
	if iPlayer < 0:
		return ''
	player = gc.getPlayer(iPlayer)
	team = gc.getTeam(player.getTeam())
	current = player.getCurrentResearch()
	places = [team.isHasTech(i) and -1 or player.getQueuePosition(i) for i in range(gc.getNumTechInfos())]
	return repr((game.getGameTurn(), current, current >= 0 and team.getResearchProgress(current) or 0,
		player.calculateResearchRate(-1), places))


editTyped = [] # (called with an edit box after keys were typed into it: oc4options keeps its numbers)
beforeDisplay = [] # (called before the display list is made: oc4options lays its window out)


def _log(what):
	if what not in _logged:
		_logged.add(what)
		oc4host.unimplemented(what)


_links = __import__('re').compile(r'(?i)</?link[^>]*>')

def _text(value):
	if value is None:
		return u''
	if isinstance(value, unicode):
		return value
	if isinstance(value, str):
		try:
			return value.decode('utf-8')
		except UnicodeDecodeError:
			return value.decode('latin-1')
	return unicode(value)


def _style(enum, value):
	"""A style the scripts pass as a number: the name of its value (PANEL_STYLE_EMPTY), as the theme knows it."""
	try:
		return str(enum.values[int(value)])
	except (KeyError, ValueError, TypeError, AttributeError):
		return _str(value)


def _str(value):
	if value is None:
		return ''
	if isinstance(value, unicode):
		return value.encode('utf-8')
	return str(value)


def _int(value, default=-1):
	try:
		return int(value)
	except (TypeError, ValueError):
		return default


class _Widget(object):
	__slots__ = ('name', 'freshRow', 'reveal', 'kind', 'parent', 'mode', 'x', 'y', 'z', 'w', 'h', 'style', 'pstyle', 'text', 'help', 'tex', 'tex2',
		'wt', 'd1', 'd2', 'opt', 'flags', 'font', 'shown', 'enabled', 'state', 'hittest', 'seq',
		'vertical', 'scroll', 'corner', 'clipRect', 'children', 'sideways',
		'bars', 'lists', 'columns', 'rows', 'headers', 'iconw', 'iconh', 'items', 'selected', 'color', 'size', 'defw', 'defh', 'points',
		'offset', 'extent', 'picked', 'hoffset', 'hextent', 'cells', 'sort', 'inset', 'maxChars',
		'allowed', 'minimum', 'maximum', 'value', 'upright', 'fill', 'grow', 'grid', 'helpWidget',
		'selectable', 'rowHeight', 'hoverLight', 'labelFor', 'password', 'wrap', 'below', 'bar', 'own', 'view', 'tree', 'graph')

	def __init__(self, name, kind):
		self.name = name
		self.kind = kind
		self.hoverLight = False # (lit under the mouse, the World Builder palette's pictures)
		self.labelFor = None    # a check box's text: the box a click on it turns (setLabelFor)
		self.view = False      # scroll panels: what they hold seen inside their margin (addScrollPanel)
		self.own = False        # (one of the host's own windows' panels: drawn exactly where it is put)
		self.parent = None
		self.mode = 'abs'      # abs / rel (to the parent) / flow (in the parent's layout)
		self.tree = None       # a table's rows' own (height, indent, a group's box open or not), the trade table's
		self.wrap = True       # a list box's long lines wrapped, each row as tall as its text (the original's, seen on Windows: testgames/shots/pn50-menu-screens/sliders.png)
		self.rowHeight = 0     # a list box's rows, 0 for the usual
		self.x = self.y = self.w = self.h = 0
		self.z = 0.0
		self.style = ''
		self.pstyle = 0
		self.text = u''
		self.help = u''
		self.helpWidget = None  # (type, data1, data2): its help the game core's for these (oc4wb)
		self.tex = self.tex2 = ''
		self.wt, self.d1, self.d2, self.opt = -1, -1, -1, False
		self.flags = _FONT_LEFT
		self.font = 1
		self.shown = True
		self.enabled = True
		self.state = False
		self.hittest = 0
		self.seq = 0
		self.vertical = True
		self.sideways = True   # (a scrolling panel: also scrolls sideways (addScrollPanel); not one laid out top to bottom)
		self.scroll = False
		self.corner = False    # (its upright scroll bar ends above the lower one: the World Builder's edit window, seen on Windows)
		self.clipRect = None   # (x0, y0, x1, y1) on the screen: it drawn and clicked only there (oc4wb's partly shown tab)
		self.children = []
		self.maxChars = 0      # an edit box's: at most this many characters (0: any)
		self.allowed = None    # ... and only these (None: any)
		self.minimum, self.maximum, self.value, self.upright, self.fill = 0, 0, 0, False, '' # a slider's stops, where it is, its fill's side
		self.password = False
		self.bars = None       # stacked bars: [[percent, (r, g, b, a)], ...]
		self.lists = None      # multi lists: [[(texture, wt, d1, d2, option, disabledTexture), ...], ...]
		self.columns = None    # tables: [[header, width, right], ...]
		self.grid = False      # ... drawn with the theme's grid (bDrawGrid)
		self.reveal = False
		self.freshRow = False  # a table nothing was appended to yet: its first row is there
		self.rows = None       # tables: [{column: (text, icon, wt, d1, d2, justify)}, ...]
		self.headers = True
		self.iconw = self.iconh = 0
		self.items = None      # list boxes and pull downs: [(text, wt, d1, d2, justify), ...]
		self.selected = -1     # list boxes and pull downs: the item; tables: the row a Shift range starts from
		self.picked = frozenset()  # tables: the selected rows
		self.offset = 0        # scrolled by, in pixels
		self.extent = 0        # what it holds is as high, in pixels
		self.hoffset = 0       # scroll panels: scrolled sideways by
		self.hextent = 0       # scroll panels: what they hold is as wide
		self.color = None
		self.size = 0
		self.defw = self.defh = 0
		self.points = None     # lines
		self.cells = None      # tables: {(row, column): the name of the control attached there}
		self.sort = None       # tables that sort: (column, descending) the rows are shown by, or (-1, False)
		self.selectable = None   # enableSelect: a table's True, with no row selected the first shown has the selected look; a list box's False, none has it
		self.inset = 0         # scroll panels (addScrollPanel): where what is placed in them (attach...At) starts
		self.below = 0         # scroll panels: room under what they hold, when it overflows, no part of their page to the scroll bar
		self.bar = ''          # scroll panels: their scroll bar's look ('__narrow': a tool window's)
		self.grow = 0          # panels in a vertical panel's flow: higher by this, their share of its free height


class _Screen(object):
	def __init__(self, name, fileId):
		self.name = name
		self.id = fileId
		self.widgets = {}
		self.order = []        # roots, in creation order
		self.seq = 0
		self.shown = False
		self.main = False
		self.dims = None
		self.helpArea = None   # (x, y, width, minWidth, expandRight, expandDown, framed, floating)
		self.helpText = u''
		self.minimap = None
		self.mm = None         # its own minimap's layers (not the main interface's): see _Minimap
		self.covered = 0       # the place of the last widget made that is not a label (toTop)
		self.mmSeq = 0         # its own minimap's place among its widgets (initMinimap, bringMinimapToFront)
		self.hideLists = {}
		self.endTurn = None    # (text, shown)
		self.closeOnEscape = True
		self.shownAt = 0       # when it was last shown (_shownSeq): the newest is on top
		self.group = 0         # setScreenGroup: the Civilopedia's 1 (see _closeOthers)
		self.under = False     # (the opening menu: the Hall of Fame and the Civilopedia open over it)
		self.passInput = False # (showScreen's bPassInput: the map under it still takes clicks and keys)
		self.worldOff = False  # (enableWorldSounds(False): the map's sounds off while it is up)
		self.bgHidden = False  # (hide("Background"): the whole screen hidden, its widgets kept)

	def add(self, name, kind, parent=None, mode='abs'):
		name = _str(name)
		if not name:
			# (no name: a widget of its own each time, as the engine makes one; the civics screen's
			# headings, the foreign advisor's leader buttons)
			self.seq += 1
			name = '\x01%d' % self.seq
		# (made again under its name it comes after all the others, over them, and last in its panel, as
		# one made for the first time: seen in Wine for fourteen kinds of widget and for those
		# attached in a panel, testgames/shots/adv-select)
		self.remove(name)
		w = _Widget(name, kind)
		self.seq += 1
		w.seq = self.seq
		if kind not in ('label', 'text'):
			self.covered = self.seq
		parent = _str(parent) if parent else None
		if parent in (None, '', 'Background') or parent not in self.widgets:
			w.parent = None
			self.order.append(name)
			if mode == 'flow':
				mode = 'abs'
		else:
			w.parent = parent
			self.widgets[parent].children.append(name)
		w.mode = mode
		self.widgets[name] = w
		_changed()
		return w

	def toTop(self, w):
		"""A label set again comes over the others too; moved only when something else than a label
		was made since, as the main interface sets its labels again all the time."""
		if w.seq > self.covered:
			return
		among = self.widgets[w.parent].children if w.parent in self.widgets else self.order
		if w.name in among:
			among.remove(w.name)
			among.append(w.name)
		self.seq += 1
		w.seq = self.seq
		_changed()

	def remove(self, name):
		w = self.widgets.pop(name, None)
		if w is None:
			return
		for c in list(w.children):
			self.remove(c)
		if w.parent and w.parent in self.widgets:
			p = self.widgets[w.parent]
			if name in p.children:
				p.children.remove(name)
		elif name in self.order:
			self.order.remove(name)
		_changed()

	def get(self, name):
		return self.widgets.get(_str(name))


_mmVersion = [0]


class _Graph(object):
	"""A graph widget's layers: each its colour over all under its line, a later one over the ones before."""
	serial = 0

	def __init__(self):
		self.layers, self.order = {}, [] # layer -> [RGBA packed, {x: y}]
		self.labelX = self.labelY = u''
		self.range = (0.0, 1.0)
		self.stale, self.version, self.shown = False, 0, []

	def drawn(self):
		"""(version, [(RGBA, [(x, y) from 0 to 1])]): over the whole width, from the first x to the last. Drawn again only
		once two are there (seen in the original on Windows: a replay started over keeps the graph it had for its first turn)."""
		if self.stale:
			self.stale = False
			xs = set()
			for i in self.order:
				xs.update(self.layers[i][1])
			if len(xs) >= 2:
				x0, x1 = min(xs), max(xs)
				y0, y1 = self.range
				tall = (y1 - y0) or 1.0
				self.shown = [(self.layers[i][0], [((x - x0) / (x1 - x0), (y - y0) / tall) for x, y in sorted(self.layers[i][1].items())]) for i in self.order]
				_Graph.serial += 1
				self.version = _Graph.serial
		return self.version, self.shown


class _Minimap(object):
	"""A screen's own minimap (the military advisor's, the replay's): the owners' colours over
	the terrain that strong, the plots coloured ((x, y) -> RGBA packed, r lowest) and flashing
	((x, y) -> (RGBA, until or None)), a replay's map size (None: the game's)."""
	def __init__(self):
		self.mode = -1
		self.territory = 0.0
		self.colors = {}
		self.flash = {}
		self.size = None
		self.replay = None
		self.touch()

	def touch(self):
		_mmVersion[0] += 1
		self.version = _mmVersion[0]


def _packColor(iColor, fAlpha):
	"""A colour info and an opacity as RGBA8 in one number (r lowest); None for none."""
	if iColor < 0:
		return None
	try:
		c = _cpe.CyGlobalContext().getColorInfo(iColor).getColor()
	except Exception:
		return None
	a = int(max(0.0, min(1.0, c.a * float(fAlpha))) * 255)
	if a <= 0:
		return None
	return int(c.r * 255) | (int(c.g * 255) << 8) | (int(c.b * 255) << 16) | (a << 24)


def shownScreens():
	"""The screens shown over the main interface (their file ids): the ones the engine updates
	every frame."""
	return [s.id for s in _screens.values() if s.shown and not s.main]


def _minimapHidden():
	"""The main interface made small or put away (Ctrl+I, Alt+I): no minimap, as its panel, which
	CvMainInterface hides then (seen in the original on Windows)."""
	i = _cpe.CyInterface()
	show = i.getShowInterface()
	return show == _cpe.InterfaceVisibility.INTERFACE_HIDE_ALL or (show == _cpe.InterfaceVisibility.INTERFACE_HIDE and not i.isCityScreenUp())

def minimapOverlay(version):
	"""The shown screen's own minimap, when it changed since that version: (version, width,
	height, the game's map, territory, [(x, y, RGBA)], [(x, y, RGBA)], the whole map (a replay's), the replay);
	None if unchanged, () for none (sizes 0: the game's map)."""
	for s in sorted(_screens.values(), key=lambda s: (-s.shownAt, -s.id)):
		if s.shown and not s.main and s.minimap is not None and s.mm is not None:
			mm = s.mm
			if mm.version == version:
				return None
			m = _cpe.CyMap()
			same = mm.size is None or mm.size == (m.getGridWidth(), m.getGridHeight())
			w, h = (0, 0) if same else mm.size
			# (on the game's map, where the window shows them: a mod's viewport, AND2's, moves them)
			vx, vy = (lambda x: x), (lambda y: y)
			if same and hasattr(m, 'getViewportXFromMapX'):
				vx, vy = m.getViewportXFromMapX, m.getViewportYFromMapY
			return (mm.version, w, h, same, mm.territory, [(vx(x), vy(y), c) for (x, y), c in mm.colors.items()],
				[(vx(x), vy(y), f[0]) for (x, y), f in mm.flash.items()], mm.size is not None, mm.replay)
	return () if version != 0 else None


def _screenOf(fileId, name):
	s = _screens.get(fileId)
	if s is None:
		s = _screens[fileId] = _Screen(name, fileId)
	return s


def _set(w, attr, value):
	if getattr(w, attr) != value:
		setattr(w, attr, value)
		_changed()


_heads = {}   # a leaderhead widget's name -> [leader, the gesture last asked of it, how many have been]


def _headAction(s, name, action, leader=None):
	"""A gesture asked of a leader's head (LeaderheadAction): kept for the widget of that name,
	made again or not yet made, so the host sees each one once."""
	head = _heads.get(name)
	if head is None or (leader is not None and head[0] != leader):
		head = _heads[name] = [leader if leader is not None else -1, -1, 0]
	head[1], head[2] = action, head[2] + 1
	w = s.get(name) if s is not None else None
	if w is not None and w.kind == 'leaderhead':
		_set(w, 'text', u'%s %d %d' % ((w.text.split() or [u'-1'])[0], action, head[2]))


_LAUNCH_PAD = 'art/interface/screens/spaceship/launchpad.nif'
_LAUNCH_PAD_KFM = 'art/interface/screens/spaceship/launchpad.kfm'
_spaceship = {'project': -1, 'zoom': None, 'appear': set(), 'launched': False}
# Its parts: the KFM's event codes from their base (none at the base; a part's preview, its
# coming on and on: + 5, + 10, + 11, ten more each next one or each next kind), and their cameras.
_SPACESHIP_PARTS = {
	'PROJECT_SS_THRUSTERS': (2000, 'count', 1600), 'PROJECT_SS_ENGINE': (3000, 'count', 1300),
	'PROJECT_SS_COCKPIT': (4000, 'kind', 1100), 'PROJECT_SS_DOCKING_BAY': (5000, 'kind', 1200),
	'PROJECT_SS_LIFE_SUPPORT': (6000, 'kind', 1400), 'PROJECT_SS_STASIS_CHAMBER': (7000, 'kind', 1500),
	'PROJECT_SS_CASING': (8100, 'casing', 100),
}


def _spaceshipPart(iProject):
	try:
		t = _cpe.CyGlobalContext().getProjectInfo(_int(iProject)).getType()
	except Exception:
		return (None, None, None)
	return _SPACESHIP_PARTS.get(t, (None, None, None))


def _spaceshipLayers():
	"""The launch pad's clips for the active team's ship: "camera=...;code:mode;..."."""
	gc = _cpe.CyGlobalContext()
	team = gc.getTeam(_cpe.CyGame().getActiveTeam())
	out = ['camera=Spacecraft Camera']
	any_part = False
	for p in range(gc.getNumProjectInfos()):
		base, kind, camera = _spaceshipPart(p)
		if base is None:
			continue
		any_part = True
		count = team.getProjectCount(p)
		instances = range(5) if kind == 'casing' else [0]
		for n in instances:
			b = base + 100 * n if kind == 'casing' else base
			out.append('%d:e' % b)
		for n in range(count):
			art = team.getProjectArtType(p, n)
			pending = art < 0
			if pending:
				art = max(team.getProjectDefaultArtType(p), 0)
			if kind == 'count':
				first = base + 10 * n
			elif kind == 'casing':
				first = base + 100 * n + 10 * art
			else:
				first = base + 10 * art
			if pending:
				out.append('%d:l' % (first + 5))
			elif (p, n) in _spaceship['appear']:
				out.append('%d:o' % (first + 10))
			else:
				out.append('%d:e' % (first + 11))
	if not any_part:
		return ''
	# The camera's clip first: it has the parts' alphas too (at 0), which the parts' own clips
	# then set (the original plays it under them).
	zoom = _spaceship['zoom']
	if _spaceship['launched']:
		camera = ['1001:o']
		out += ['3031:l', '3041:l']
	elif zoom is not None:
		base, kind, code = _spaceshipPart(zoom)
		camera = []
		if code is not None:
			if kind == 'casing':
				code += 100 * max(team.getProjectCount(zoom) - 1, 0)
			camera = ['%d:o' % code]
	else:
		camera = ['1000:l']
	return ';'.join(out[:1] + camera + out[1:])


class CyGInterfaceScreen(object):
	"""The scripts' view of a screen; every instance of the same file id is the same screen."""

	def __init__(self, szName, iPythonFileID):
		self._s = _screenOf(_int(iPythonFileID, 0), _str(szName))

	def __getattr__(self, name):
		if name.startswith('__'):
			raise AttributeError(name)
		_log('CyGInterfaceScreen.' + name)
		return lambda *args, **kwargs: 0

	# ---------------------------------------------------------------- the screen

	def getXResolution(self):
		return _resolution[0]

	def getYResolution(self):
		return _resolution[1]

	def centerX(self, iX):
		return int(iX) + (_resolution[0] - 1024) / 2

	def centerY(self, iY):
		return int(iY) + (_resolution[1] - 768) / 2

	def setDimensions(self, iX, iY, iWidth, iHeight):
		if self._s.dims != (int(iX), int(iY), int(iWidth), int(iHeight)):
			self._s.dims = (int(iX), int(iY), int(iWidth), int(iHeight))
			_changed()

	def showScreen(self, bState=0, bPassInput=False):
		if not bPassInput and not self._s.main and not self._s.shown and oc4host.watch_moving():
			return # (openciv4: a page of the game's own, as the greatest civilizations', while the AI plays for the player: nobody is asked)
		self._s.passInput = bool(bPassInput)
		if not self._s.shown:
			_closeOthers(self._s)
			_shownSeq[0] += 1
			self._s.shownAt = _shownSeq[0]
			self._s.shown = True
			_changed()
			_screenMusic(self._s, True)

	def hideScreen(self):
		if self._s.shown:
			self._s.shown = False
			_forget(self._s)
			_changed()
			_screenMusic(self._s, False)
			self._s.worldOff = False
			self._s.bgHidden = False
			_worldSounds()
			oc4host.screen_closed(self._s.id)

	def isActive(self):
		return self._s.shown or self._s.main

	def setMainInterface(self, bMain):
		self._s.main = bool(bMain)
		_changed()

	def getPythonFileID(self):
		return self._s.id

	def getCurrentTime(self):
		return time.clock()

	def setCloseOnEscape(self, bCloseOnEscape):
		self._s.closeOnEscape = bool(bCloseOnEscape)

	def setForcedRedraw(self, b): pass
	def isRequiredForcedRedraw(self): return False
	def setRenderInterfaceOnly(self, b): pass
	def getRenderInterfaceOnly(self): return False
	def setScreenGroup(self, iGroup):
		self._s.group = _int(iGroup, 0)
	def getScreenGroup(self): return self._s.group
	# (the screen's sound as it is shown: the tech splash's quote)
	def setSound(self, szSound):
		if szSound:
			oc4host.audio_play(_str(szSound))
	def setSoundId(self, iSound): pass
	def showWindowBackground(self, bShow): pass
	def setPersistent(self, b): pass
	def isPersistent(self): return False
	def setAlwaysShown(self, b): pass
	def isAlwaysShown(self): return False
	def setDying(self, b): pass
	def setShowFor(self, iMilliseconds): pass
	def setExitText(self, *args): pass
	def enableWorldSounds(self, b):
		# (the screen's own wish, while it is up: CvWonderMovieScreen and CvTechSplashScreen
		# turn the map's sounds off; they come back as it closes)
		self._s.worldOff = not b
		_worldSounds()
	def setFocus(self, szName): pass
	def setActivation(self, szName, activation): pass
	def setToolTipAlignment(self, szName, eAlign): pass
	def setViewMin(self, *args): pass
	def markRenderTexturesDirty(self): pass
	# ---------------------------------------------------------------- the spaceship screen
	# The launch pad (art/interface/screens/spaceship/launchpad.nif) behind the screen's panel:
	# its KFM's clips as layers, each part by its count or kind (A, B, C), the camera's.

	def setSpaceShip(self, iProject):
		_spaceship['project'] = _int(iProject)
		_spaceship['zoom'] = None
		_spaceship['appear'] = set()
		_spaceship['launched'] = False
		self._spaceshipScene()

	def addSpaceShipWidgetGFC(self, szName, iX, iY, iWidth, iHeight, iProject, iArtType, eWidgetType=-1, iData1=-1, iData2=-1):
		# (a part's own picture in its panel: the launch pad shows them all)
		self._spaceshipScene()

	def spaceShipCanChangeType(self, iProject):
		team = _cpe.CyGlobalContext().getTeam(_cpe.CyGame().getActiveTeam())
		return _spaceshipPart(iProject)[1] in ('kind', 'casing') and team.getProjectCount(_int(iProject)) > 0

	def spaceShipChangeType(self, iProject):
		team = _cpe.CyGlobalContext().getTeam(_cpe.CyGame().getActiveTeam())
		team.setProjectDefaultArtType(_int(iProject), (max(team.getProjectDefaultArtType(_int(iProject)), 0) + 1) % 3)
		self._spaceshipScene()

	def spaceShipZoom(self, iProject):
		_spaceship['zoom'] = _int(iProject)
		self._spaceshipScene()

	def spaceShipFinalize(self):
		# The parts built given their kinds (the defaults chosen), shown as they come on.
		gc = _cpe.CyGlobalContext()
		team = gc.getTeam(_cpe.CyGame().getActiveTeam())
		for p in range(gc.getNumProjectInfos()):
			if not gc.getProjectInfo(p).isSpaceship():
				continue
			for n in range(team.getProjectCount(p)):
				if team.getProjectArtType(p, n) < 0:
					team.setProjectArtType(p, n, max(team.getProjectDefaultArtType(p), 0))
					_spaceship['appear'].add((p, n))
		_spaceship['project'] = -1
		self._spaceshipScene()

	def spaceShipLaunch(self):
		gc = _cpe.CyGlobalContext()
		victory = -1
		for p in range(gc.getNumProjectInfos()):
			if gc.getProjectInfo(p).isSpaceship():
				victory = gc.getProjectInfo(p).getVictoryPrereq()
		if victory >= 0:
			oc4host.spaceship_launch(victory)
		_spaceship['launched'] = True
		self._spaceshipScene()

	def _spaceshipScene(self):
		layers = _spaceshipLayers()
		if not layers:
			return
		w = self._image("model", "OC4SpaceShipScene", None, _LAUNCH_PAD, 0, 0, self.getXResolution(), self.getYResolution(), -1, -1, -1, 'abs')
		w.tex2 = _LAUNCH_PAD_KFM
		w.text = u'0 0 1 1||' + layers
		# (behind the screen's own widgets)
		if w.name in self._s.order:
			self._s.order.remove(w.name)
			self._s.order.insert(0, w.name)
		w.seq = 0

	# ---------------------------------------------------------------- showing, moving

	def show(self, szName):
		w = self._s.get(szName)
		if w is not None:
			_set(w, 'shown', True)
		elif _str(szName) == 'Background':
			_set(self._s, 'bgHidden', False)

	def hide(self, szName):
		w = self._s.get(szName)
		if w is not None:
			_set(w, 'shown', False)
		elif _str(szName) == 'Background':
			# (the screen's own background, which every widget is on: hidden, the screen draws
			# nothing until it is shown again. CvWonderMovieScreen hides it while the camera goes
			# to the city and shows it with the movie 1.5 s later; seen in Wine,
			# wine-films/fm-rl01-confucianism-hold36: no window until the movie, at 9.4 s)
			_set(self._s, 'bgHidden', True)

	def enable(self, szName, bEnable):
		w = self._s.get(szName)
		if w is not None:
			_set(w, 'enabled', bool(bEnable))

	def setState(self, szName, bState):
		w = self._s.get(szName)
		if w is not None:
			_set(w, 'state', bool(bState))

	def getCheckBoxState(self, szName):
		w = self._s.get(szName)
		return bool(w and w.state)

	def setStyle(self, szName, szStyle):
		w = self._s.get(szName)
		if w is not None:
			_set(w, 'style', _str(szStyle))

	def setLabelFor(self, szName, szCheckBox):
		"""OpenCiv4's own, as HTML's <label for>: a click on the text or label szName is a click
		on the check box szCheckBox of the same screen (its turn, its sound, its script's
		NOTIFY_CLICKED). The text keeps its own tool tip; the empty room beside it takes no click."""
		w = self._s.get(szName)
		if w is not None:
			_set(w, 'labelFor', _str(szCheckBox) or None)

	def setHitTest(self, szName, hitTest):
		w = self._s.get(szName)
		if w is not None:
			_set(w, 'hittest', _int(hitTest, 0))

	def moveItem(self, szName, fX, fY, fZ):
		w = self._s.get(szName)
		if szName == 'EndTurnText' or (w is None and _str(szName) == 'EndTurnText'):
			w = self._s.get('EndTurnText') or self._s.add('EndTurnText', 'endturn')
		if w is not None:
			if (w.x, w.y, w.z) != (int(fX), int(fY), float(fZ)):
				w.x, w.y, w.z = int(fX), int(fY), float(fZ)
				_changed()

	def _restack(self, szName, front):
		w = self._s.get(szName)
		if w is not None:
			self._s.seq += 1
			w.seq = self._s.seq if front else -self._s.seq
			_changed()

	def moveToFront(self, szName): self._restack(szName, True)
	def moveForward(self, szName): self._restack(szName, True)
	def moveToBack(self, szName): self._restack(szName, False)
	def moveBackward(self, szName): self._restack(szName, False)

	def deleteWidget(self, pszName):
		self._s.remove(_str(pszName))

	def registerHideList(self, szNames, iSize, iID):
		self._s.hideLists[int(iID)] = [_str(n) for n in list(szNames)[:int(iSize)]]

	def hideList(self, iID):
		for n in self._s.hideLists.get(int(iID), []):
			self.hide(n)

	# ---------------------------------------------------------------- panels

	def addPanel(self, szName, title, helpText, bVerticalLayout, bScrollable, iX, iY, iWidth, iHeight, eStyle):
		w = self._s.add(szName, 'panel')
		w.text, w.help, w.vertical, w.scroll = _text(title), _text(helpText), bool(bVerticalLayout), bool(bScrollable)
		w.x, w.y, w.w, w.h, w.pstyle = int(iX), int(iY), int(iWidth), int(iHeight), _style(_cpe.PanelStyles, eStyle)
		# (one laid out top to bottom scrolls only down: in the original the espionage advisor's
		# leader list shows no sideways scroll bar though its icons reach past the rows' right edge)
		w.sideways = not w.vertical

	def addOwnPanel(self, szName, *args):
		"""addPanel for the host's own windows, placed where their boxes are seen in the original."""
		self.addPanel(szName, *args)
		self._s.get(szName).own = True

	def addScrollPanel(self, szName, title, iX, iY, iWidth, iHeight, eStyle):
		w = self._s.add(szName, 'panel')
		w.text, w.scroll = _text(title), True
		# (drawn as nothing whatever its style: the engine's GScrollPanel is transparent,
		# GFC_CF_TRANSPARENT in Civ4Theme_ScrollPanel.thm; the tech advisor's techs lie on its
		# parchment, SCREEN_BG_OPAQUE under the panel, not on the external style's blue)
		w.x, w.y, w.w, w.h, w.pstyle = int(iX), int(iY), int(iWidth), int(iHeight), 'PANEL_STYLE_EMPTY'
		# (inside the theme's layout margin, GFC_Control_Layout's Size_OuterMargin of 8: the
		# WorldBuilder's load/save buttons, at 0 in their panel at 70, line up with its landmark and
		# erase buttons at 8 and 43; the city screen's resource names fit their columns)
		w.inset = 8
		w.view = True

	def attachPanel(self, szAttachTo, szName, title, helpText, bVerticalLayout, bScrollable, eStyle):
		w = self._s.add(szName, 'panel', szAttachTo, 'flow')
		w.text, w.help, w.vertical, w.scroll, w.pstyle = _text(title), _text(helpText), bool(bVerticalLayout), bool(bScrollable), _style(_cpe.PanelStyles, eStyle)

	def attachPanelAt(self, szAttachTo, szName, title, helpText, bVerticalLayout, bScrollable, eStyle, iX, iY, iWidth, iHeight,
			eWidgetType=-1, iData1=-1, iData2=-1):
		w = self._s.add(szName, 'panel', szAttachTo, 'rel')
		w.text, w.help, w.vertical, w.scroll, w.pstyle = _text(title), _text(helpText), bool(bVerticalLayout), bool(bScrollable), _style(_cpe.PanelStyles, eStyle)
		w.x, w.y, w.w, w.h = int(iX), int(iY), int(iWidth), int(iHeight)
		w.wt, w.d1, w.d2 = _int(eWidgetType), _int(iData1), _int(iData2)

	def setPanelSize(self, szName, iX, iY, iWidth, iHeight):
		w = self._s.get(szName)
		if w is not None and (w.x, w.y, w.w, w.h) != (int(iX), int(iY), int(iWidth), int(iHeight)):
			w.x, w.y, w.w, w.h = int(iX), int(iY), int(iWidth), int(iHeight)
			_changed()

	def setPanelColor(self, szName, iRed, iGreen, iBlue):
		w = self._s.get(szName)
		if w is not None:
			_set(w, 'color', (int(iRed) / 255.0, int(iGreen) / 255.0, int(iBlue) / 255.0, 1.0))

	def attachSeparator(self, szAttachTo, szName, bVertical, fLength=0):
		w = self._s.add(szName, 'separator', szAttachTo, 'flow')
		w.vertical, w.size = bool(bVertical), int(fLength)

	# ---------------------------------------------------------------- pictures and buttons

	def _image(self, kind, szName, szAttachTo, szTexture, iX, iY, iWidth, iHeight, eWidgetType, iData1, iData2, mode):
		w = self._s.add(szName, kind, szAttachTo, mode)
		w.tex = _str(szTexture)
		w.x, w.y, w.w, w.h = int(iX), int(iY), int(iWidth), int(iHeight)
		w.wt, w.d1, w.d2 = _int(eWidgetType), _int(iData1), _int(iData2)
		return w

	def addDDSGFC(self, szName, szTexture, iX, iY, iWidth, iHeight, eWidgetType=-1, iData1=-1, iData2=-1):
		self._image('image', szName, None, szTexture, iX, iY, iWidth, iHeight, eWidgetType, iData1, iData2, 'abs')

	def addDDSGFCAt(self, szName, szAttachTo, szTexture, iX, iY, iWidth, iHeight, eWidgetType=-1, iData1=-1, iData2=-1, bOption=False):
		self._image('image', szName, szAttachTo, szTexture, iX, iY, iWidth, iHeight, eWidgetType, iData1, iData2, 'rel').opt = bool(bOption)

	def changeDDSGFC(self, szName, szTexture):
		w = self._s.get(szName)
		if w is not None:
			_set(w, 'tex', _str(szTexture))

	def addDrawControl(self, szName, szTexture, iX, iY, iWidth, iHeight, eWidgetType=-1, iData1=-1, iData2=-1):
		self._image('image', szName, None, szTexture, iX, iY, iWidth, iHeight, eWidgetType, iData1, iData2, 'abs')

	def addDrawControlAt(self, szName, szAttachTo, szTexture, iX, iY, iWidth, iHeight, eWidgetType=-1, iData1=-1, iData2=-1):
		self._image('image', szName, szAttachTo, szTexture, iX, iY, iWidth, iHeight, eWidgetType, iData1, iData2, 'rel')

	def changeDrawControl(self, szName, szTexture):
		self.changeDDSGFC(szName, szTexture)

	def setImageButton(self, szName, szTexture, iX, iY, iWidth, iHeight, eWidgetType=-1, iData1=-1, iData2=-1):
		self._image('imagebutton', szName, None, szTexture, iX, iY, iWidth, iHeight, eWidgetType, iData1, iData2, 'abs')

	def setImageButtonAt(self, szName, szAttachTo, szTexture, iX, iY, iWidth, iHeight, eWidgetType=-1, iData1=-1, iData2=-1):
		self._image('imagebutton', szName, szAttachTo, szTexture, iX, iY, iWidth, iHeight, eWidgetType, iData1, iData2, 'rel')

	def changeImageButton(self, szName, szTexture):
		self.changeDDSGFC(szName, szTexture)

	def attachImageButton(self, szAttachTo, szName, szTexture, eSize, eWidgetType=-1, iData1=-1, iData2=-1, bOption=False):
		size = {0: 46, 1: 32, 2: 24, 3: 16}.get(_int(eSize, 1), 32)
		w = self._image('imagebutton', szName, szAttachTo, szTexture, 0, 0, size, size, eWidgetType, iData1, iData2, 'flow')
		w.opt = bool(bOption)
		# (BUTTON_SIZE_CUSTOM: its picture's own size, 64 for every button's the scripts give it,
		# no higher than its row: the foreign advisor's leaders and the Civilopedia's, seen in Wine)
		w.size = 0
		if _int(eSize, 1) == 4:
			w.size, w.w, w.h = -1, 64, 64

	def setButtonGFC(self, szName, szText, szTexture, iX, iY, iWidth, iHeight, eWidgetType=-1, iData1=-1, iData2=-1, eStyle=0):
		w = self._image('button', szName, None, szTexture, iX, iY, iWidth, iHeight, eWidgetType, iData1, iData2, 'abs')
		w.text, w.pstyle = _text(szText), _style(_cpe.ButtonStyles, eStyle)

	def attachButtonGFC(self, szAttachTo, szName, szText, eWidgetType=-1, iData1=-1, iData2=-1, eStyle=0):
		w = self._image('button', szName, szAttachTo, '', 0, 0, 0, 24, eWidgetType, iData1, iData2, 'flow')
		w.text, w.pstyle = _text(szText), _style(_cpe.ButtonStyles, eStyle)

	def addCheckBoxGFC(self, szName, szTexture, szHiliteTexture, iX, iY, iWidth, iHeight, eWidgetType=-1, iData1=-1, iData2=-1, eStyle=0):
		w = self._image('checkbox', szName, None, szTexture, iX, iY, iWidth, iHeight, eWidgetType, iData1, iData2, 'abs')
		w.tex2, w.pstyle = _str(szHiliteTexture), _style(_cpe.ButtonStyles, eStyle)

	def addCheckBoxGFCAt(self, szAttachTo, szName, szTexture, szHiliteTexture, iX, iY, iWidth, iHeight, eWidgetType=-1, iData1=-1, iData2=-1,
			eStyle=0, bOption=False):
		w = self._image('checkbox', szName, szAttachTo, szTexture, iX, iY, iWidth, iHeight, eWidgetType, iData1, iData2, 'rel')
		w.tex2, w.pstyle, w.opt = _str(szHiliteTexture), _style(_cpe.ButtonStyles, eStyle), bool(bOption)

	def attachCheckBoxGFC(self, szAttachTo, szName, szTexture, szHiliteTexture, iWidth, iHeight, eWidgetType=-1, iData1=-1, iData2=-1, eStyle=0):
		w = self._image('checkbox', szName, szAttachTo, szTexture, 0, 0, iWidth, iHeight, eWidgetType, iData1, iData2, 'flow')
		w.tex2, w.pstyle = _str(szHiliteTexture), _style(_cpe.ButtonStyles, eStyle)

	# 3D widgets (leaderheads, units, buildings, plots): their button art until there is a view.
	def _graphic(self, szName, szAttachTo, iX, iY, iWidth, iHeight, eWidgetType, iData1, iData2, tex=''):
		return self._image('graphic', szName, szAttachTo, tex, iX, iY, iWidth, iHeight, eWidgetType, iData1, iData2, 'rel' if szAttachTo else 'abs')

	def addLeaderheadGFC(self, szName, eLeader, eAttitude, iX, iY, iWidth, iHeight, eWidgetType=-1, iData1=-1, iData2=-1):
		"""A leader's head: the host draws the art's model in its scene, greeting, then resting in
		the idle of its attitude, and the gestures asked of it (text: "attitude action count")."""
		name, leader = _str(szName), _int(eLeader)
		head = _heads.get(name)
		if head is None or head[0] != leader:
			head = _heads[name] = [leader, -1, 0]
		w = self._image('leaderhead', szName, None, str(leader), iX, iY, iWidth, iHeight, eWidgetType, iData1, iData2, 'abs')
		w.text = u'%d %d %d' % (_int(eAttitude, -1), head[1], head[2])

	def performLeaderheadAction(self, szName, eAction):
		_headAction(self._s, _str(szName), _int(eAction, -1))

	def setLeaderheadMood(self, szName, eAttitude):
		w = self._s.get(_str(szName))
		if w is not None and w.kind == 'leaderhead':
			parts = w.text.split()
			_set(w, 'text', u'%d %s %s' % (_int(eAttitude, -1), parts[1], parts[2]))

	def _model(self, szName, art, button, iX, iY, iWidth, iHeight, eWidgetType, iData1, iData2, fXRot, fZRot, fScale, bAnimate, iOwner=-1, scene=''):
		"""A model on its own (the host draws the art's NIF, in its KFM's idle, turned so):
		text "xrot zrot scale animate owner|button" (the button where the model cannot be drawn;
		owner: the player whose colour it wears, -1 none). scene: "kind place", the landscape it
		stands in (u b i r: a unit, building, improvement, resource; l s a c: on land, at sea, in the
		air, on the coast): the Civilopedia's and the info screen's, not the main interface's portrait."""
		nif = kfm = ''
		try:
			nif = _str(art.getNIF())
			kfm = _str(art.getKFM())
		except Exception:
			pass
		if not nif:
			return self._graphic(szName, None, iX, iY, iWidth, iHeight, eWidgetType, iData1, iData2, button)
		w = self._image('model', szName, None, nif, iX, iY, iWidth, iHeight, eWidgetType, iData1, iData2, 'abs')
		w.tex2 = kfm
		if self._s.main or self._s.name == 'MainInterface':
			scene = '' # (the portrait by the minimap: on nothing, seen in Wine)
		elif scene:
			try:
				scene = scene + ' ' + _str(art.getTag())
			except Exception:
				scene = ''
		w.text = u'%g %g %g %d %d %s|%s' % (float(fXRot), float(fZRot), float(fScale), 1 if bAnimate else 0, _int(iOwner, -1), scene, _str(button))
		return w

	def _unitArt(self, iUnit, pUnit=None, iPlayer=-1):
		# A unit's art is its owner's era and art style; a unit type with no unit (the
		# Civilopedia) takes the active player's: seen on Windows, the Civilopedia's workboat is
		# the modern boat for a player in the Industrial era (CvUnitInfo::getArtInfo: late art past
		# half the eras) and the warrior Rome's Greco-Roman one.
		gc = _cpe.CyGlobalContext()
		info = gc.getUnitInfo(iUnit)
		era, style = -1, -1
		try:
			if pUnit is not None:
				iPlayer = pUnit.getOwner()
			if _int(iPlayer, -1) >= 0:
				owner = gc.getPlayer(_int(iPlayer))
				era = owner.getCurrentEra()
				style = oc4host.unit_art_style(owner.getCivilizationType())
		except Exception:
			pass
		try:
			return info.getArtInfo(0, era, style)
		except Exception:
			return None

	def addUnitGraphicGFC(self, szName, iUnit, iX, iY, iWidth, iHeight, eWidgetType=-1, iData1=-1, iData2=-1, fXRot=0, fZRot=0, fScale=1, bAnimate=True):
		if _int(iUnit) < 0:
			return self._graphic(szName, None, iX, iY, iWidth, iHeight, eWidgetType, iData1, iData2, '')
		button = _cpe.CyGlobalContext().getUnitInfo(_int(iUnit)).getButton()
		owner = -1
		try:
			owner = _cpe.CyGame().getActivePlayer()
		except Exception:
			pass
		domain = _int(_cpe.CyGlobalContext().getUnitInfo(_int(iUnit)).getDomainType())
		place = {int(_cpe.DomainTypes.DOMAIN_SEA): 's', int(_cpe.DomainTypes.DOMAIN_AIR): 'a'}.get(domain, 'l')
		self._model(szName, self._unitArt(_int(iUnit), None, owner), button, iX, iY, iWidth, iHeight, eWidgetType, iData1, iData2, fXRot, fZRot, fScale, bAnimate, owner,
			'u ' + place)

	def addSpecificUnitGraphicGFC(self, szName, pUnit, iX, iY, iWidth, iHeight, eWidgetType=-1, iData1=-1, iData2=-1, fXRot=0, fZRot=0, fScale=1, bAnimate=True):
		button, art = '', None
		try:
			button = pUnit.getButton()
			art = self._unitArt(pUnit.getUnitType(), pUnit)
		except Exception:
			pass
		# (the unit's owner's colour: seen in Wine, a Roman settler's portrait wears purple)
		owner = -1
		try:
			owner = pUnit.getOwner()
		except Exception:
			pass
		self._model(szName, art, button, iX, iY, iWidth, iHeight, eWidgetType, iData1, iData2, fXRot, fZRot, fScale, bAnimate, owner)

	def addBuildingGraphicGFC(self, szName, iBuilding, iX, iY, iWidth, iHeight, eWidgetType=-1, iData1=-1, iData2=-1, fXRot=0, fZRot=0, fScale=1, bAnimate=True):
		if _int(iBuilding) < 0:
			return self._graphic(szName, None, iX, iY, iWidth, iHeight, eWidgetType, iData1, iData2, '')
		info = _cpe.CyGlobalContext().getBuildingInfo(_int(iBuilding))
		art = None
		try:
			art = info.getArtInfo()
		except Exception:
			pass
		self._model(szName, art, info.getButton(), iX, iY, iWidth, iHeight, eWidgetType, iData1, iData2, fXRot, fZRot, fScale, bAnimate, -1,
			info.isWater() and 'b c' or 'b l')

	def addReligionMovieWidgetGFC(self, szName, szFile, iX, iY, iWidth, iHeight, eWidgetType=-1, iData1=-1, iData2=-1):
		"""A religion's founding "movie": a NIF scene with its own camera, played."""
		w = self._image('model', szName, None, _str(szFile), iX, iY, iWidth, iHeight, eWidgetType, iData1, iData2, 'abs')
		w.tex2 = ''
		w.text = u'0 0 1 1|'
		return w
	def addPlotGraphicGFC(self, szName, iX, iY, iWidth, iHeight, pPlot, iDistance, bOption=False, eWidgetType=-1, iData1=-1, iData2=-1):
		"""A live picture of the map around one plot (BUG's Info screen, F9: the top five cities):
		the host draws the map view looking at the plot from iDistance (the engine's units, 180 a
		plot) into the widget (text: "x y distance"). The bool's meaning is not known; it is kept."""
		x = y = -1
		try:
			x, y = int(pPlot.getX()), int(pPlot.getY())
		except Exception:
			pass
		if x < 0 or y < 0:
			return self._graphic(szName, None, iX, iY, iWidth, iHeight, eWidgetType, iData1, iData2, '')
		w = self._image('plot', szName, None, '', iX, iY, iWidth, iHeight, eWidgetType, iData1, iData2, 'abs')
		w.text = u'%d %d %d %d' % (x, y, _int(iDistance), 1 if bOption else 0)
		return w
	# (the models are the engine's; their buttons stand in for them, as for units and buildings)
	def addImprovementGraphicGFC(self, szName, iImprovement, iX, iY, iWidth, iHeight, eWidgetType=-1, iData1=-1, iData2=-1, fXRot=0, fZRot=0,
			fScale=1, bAnimate=True):
		if _int(iImprovement) < 0:
			return self._graphic(szName, None, iX, iY, iWidth, iHeight, eWidgetType, iData1, iData2, '')
		info = _cpe.CyGlobalContext().getImprovementInfo(_int(iImprovement))
		art = None
		try:
			art = _cpe.CyArtFileMgr().getImprovementArtInfo(info.getArtDefineTag())
		except Exception:
			pass
		self._model(szName, art, info.getButton(), iX, iY, iWidth, iHeight, eWidgetType, iData1, iData2, fXRot, fZRot, fScale, bAnimate, -1,
			info.isWater() and 'i s' or 'i l')

	def addBonusGraphicGFC(self, szName, iBonus, iX, iY, iWidth, iHeight, eWidgetType=-1, iData1=-1, iData2=-1, fXRot=0, fZRot=0, fScale=1,
			bAnimate=True):
		if _int(iBonus) < 0:
			return self._graphic(szName, None, iX, iY, iWidth, iHeight, eWidgetType, iData1, iData2, '')
		info = _cpe.CyGlobalContext().getBonusInfo(_int(iBonus))
		art = None
		try:
			art = info.getArtInfo()
		except Exception:
			pass
		# (one that can lie in any water is shown there: oil too, seen in Wine)
		gc = _cpe.CyGlobalContext()
		water = [t for t in range(gc.getNumTerrainInfos()) if info.isTerrain(t) and gc.getTerrainInfo(t).isWater()]
		self._model(szName, art, info.getButton(), iX, iY, iWidth, iHeight, eWidgetType, iData1, iData2, fXRot, fZRot, fScale, bAnimate, -1,
			water and 'r s' or 'r l')
	def addFlagWidgetGFC(self, szName, iX, iY, iWidth, iHeight, iOwner, eWidgetType=-1, iData1=-1, iData2=-1):
		"""A player's flag (the main interface's by the minimap): the host draws the flag model of
		the player's era waving, in the player's colours with the civilization's emblem (text:
		the player). Where it cannot, its civilization's flag picture, an emblem on a banner in
		the player's colour; a white flag's picture is the whole flag in its own colours (its
		alpha is no mask: "opaque:")."""
		w = self._s.add(szName, 'flag')
		w.x, w.y, w.w, w.h = int(iX), int(iY), int(iWidth), int(iHeight)
		w.wt, w.d1, w.d2 = _int(eWidgetType), _int(iData1), _int(iData2)
		w.text = u'%d' % _int(iOwner)
		try:
			gc = _cpe.CyGlobalContext()
			player = gc.getPlayer(int(iOwner))
			civ = gc.getCivilizationInfo(player.getCivilizationType())
			art = _cpe.CyArtFileMgr().getCivilizationArtInfo(civ.getArtDefineTag())
			w.tex = ('opaque:' if art is not None and art.isWhiteFlag() else '') + _str(civ.getFlagTexture())
			c = gc.getColorInfo(gc.getPlayerColorInfo(player.getPlayerColor()).getColorTypePrimary()).getColor()
			w.color = (c.r, c.g, c.b, 1.0)
		except Exception:
			pass
	def addModelGraphicGFC(self, *args): _log('CyGInterfaceScreen.addModelGraphicGFC')
	def playMovie(self, szFile, iX=0, iY=0, iWidth=0, iHeight=0, fZ=0):
		"""A movie (Bink): played by the host, over the whole screen without a size; the screen
		hears NOTIFY_MOVIE_DONE at its end. Where the host cannot play it, a wonder's own model in
		its place, turning."""
		f = _str(szFile).replace('/', '\\').lower()
		if not f:
			return
		if oc4host.movie_playable(f):
			sized = _int(iWidth) > 0 and _int(iHeight) > 0
			w = self._s.add('OC4Movie', 'movie', None, 'abs' if sized else 'full')
			if sized:
				w.x, w.y, w.w, w.h = int(iX), int(iY), int(iWidth), int(iHeight)
			w.tex = f
			return
		if _int(iWidth) <= 0:
			return
		gc = _cpe.CyGlobalContext()
		for b in range(gc.getNumBuildingInfos()):
			info = gc.getBuildingInfo(b)
			try:
				if _str(info.getMovie()).replace('/', '\\').lower() == f:
					self.addBuildingGraphicGFC('OC4MovieStandIn', b, iX, iY, iWidth, iHeight, -1, -1, -1, -20, 30, 1.0, True)
					return
			except Exception:
				pass

	# ---------------------------------------------------------------- texts

	def _label(self, kind, szName, szAttachTo, szText, uiFlags, fX, fY, fZ, eFont, eType, iData1, iData2, mode):
		w = self._s.get(szName)
		text, flags, font = _text(szText), _int(uiFlags, _FONT_LEFT), _int(eFont, 1)
		if kind == 'label':
			font = 1 # (in the theme's size 2 whatever font it names: each of the five tried in Wine)
		if w is not None and w.kind == kind and (w.parent or None) == (_str(szAttachTo) if szAttachTo and _str(szAttachTo) in self._s.widgets else None):
			# (the same label again, as updates do every frame: only what changed)
			new = (text, flags, int(fX), int(fY), float(fZ), font, _int(eType), _int(iData1), _int(iData2))
			if (w.text, w.flags, w.x, w.y, w.z, w.font, w.wt, w.d1, w.d2) != new:
				w.text, w.flags, w.x, w.y, w.z, w.font, w.wt, w.d1, w.d2 = new
				_changed()
			w.mode = mode if w.parent else 'abs'
			self._s.toTop(w)
			# (set again it is shown again: the interface hides its labels, then sets the ones it wants)
			if not w.shown:
				w.shown = True
				_changed()
			return w
		w = self._s.add(szName, kind, szAttachTo, mode)
		w.text, w.flags, w.font = text, flags, font
		w.x, w.y, w.z = int(fX), int(fY), float(fZ)
		w.wt, w.d1, w.d2 = _int(eType), _int(iData1), _int(iData2)
		return w

	def setLabel(self, szName, szAttachTo, szText, uiFlags, fX, fY, fZ, eFont=1, eType=-1, iData1=-1, iData2=-1):
		self._label('label', szName, szAttachTo, szText, uiFlags, fX, fY, fZ, eFont, eType, iData1, iData2, 'abs')

	def setLabelAt(self, szName, szAttachTo, szText, uiFlags, fX, fY, fZ, eFont=1, eType=-1, iData1=-1, iData2=-1):
		self._label('label', szName, szAttachTo, szText, uiFlags, fX, fY, fZ, eFont, eType, iData1, iData2, 'rel')

	def setText(self, szName, szAttachTo, szText, uiFlags, fX, fY, fZ, eFont=1, eType=-1, iData1=-1, iData2=-1):
		self._label('text', szName, szAttachTo, szText, uiFlags, fX, fY, fZ, eFont, eType, iData1, iData2, 'abs')

	def setTextAt(self, szName, szAttachTo, szText, uiFlags, fX, fY, fZ, eFont=1, eType=-1, iData1=-1, iData2=-1):
		# (in the theme's size 2 where its text names none, whatever font the call names: the foreign
		# advisor's GLANCE, its "None", seen in Wine)
		szText = _text(szText)
		if not szText.lstrip().lower().startswith(u'<font='):
			szText = u'<font=2>' + szText + u'</font>'
		self._label('text', szName, szAttachTo, szText, uiFlags, fX, fY, fZ, eFont, eType, iData1, iData2, 'rel')

	def setHelpLabel(self, szName, szAttachTo, szText, uiFlags, fX, fY, fZ, eFont, szHelpText):
		self._label('label', szName, szAttachTo, szText, uiFlags, fX, fY, fZ, eFont, -1, -1, -1, 'abs').help = _text(szHelpText)

	def modifyLabel(self, szName, szText, uiFlags):
		w = self._s.get(szName)
		if w is not None:
			_set(w, 'text', _text(szText))
			_set(w, 'flags', _int(uiFlags, w.flags))

	def modifyString(self, szName, szText, uiFlags):
		self.modifyLabel(szName, szText, uiFlags)

	def attachLabel(self, szAttachTo, szName, szText):
		w = self._s.add(szName, 'label', szAttachTo, 'flow')
		w.text = _text(szText)

	def attachTextGFC(self, szAttachTo, szName, text, eFont=1, eType=-1, iData1=-1, iData2=-1):
		w = self._s.add(szName, 'text', szAttachTo, 'flow')
		w.text, w.font, w.wt, w.d1, w.d2 = _text(text), _int(eFont, 1), _int(eType), _int(iData1), _int(iData2)

	# A multiline text is in the theme's normal font (Civ4Theme_Common.thm's .Normal: size 3, Sylfaen
	# 16), as a setText is; font 3 (the menus') draws and measures it so. Dawn of Man's body, for one,
	# is 16 px in the original.
	def addMultilineText(self, szName, szText, iX, iY, iWidth, iHeight, eType=-1, iData1=-1, iData2=-1, iJustify=_FONT_LEFT):
		w = self._s.add(szName, 'multiline')
		w.text, w.x, w.y, w.w, w.h = _text(szText), int(iX), int(iY), int(iWidth), int(iHeight)
		w.wt, w.d1, w.d2, w.flags, w.font = _int(eType), _int(iData1), _int(iData2), _int(iJustify, _FONT_LEFT), 3

	def attachMultilineText(self, szAttachTo, szName, szText, eType=-1, iData1=-1, iData2=-1, iJustify=_FONT_LEFT):
		w = self._s.add(szName, 'multiline', szAttachTo, 'flow')
		w.text, w.wt, w.d1, w.d2, w.flags, w.font = _text(szText), _int(eType), _int(iData1), _int(iData2), _int(iJustify, _FONT_LEFT), 3

	# The engine's own: the end of turn message ("EndTurnText") and the end turn button
	# ("EndTurnButton", its state "Red" or "Green").
	def _endTurn(self, szName):
		kind = 'endbutton' if _str(szName) == 'EndTurnButton' else 'endturn'
		w = self._s.get(szName) or self._s.add(szName, kind)
		if w.kind != kind:
			w.kind = kind
			_changed()
		return w

	def setEndTurnState(self, szName, szText):
		_set(self._endTurn(szName), 'text', _text(szText))

	def showEndTurn(self, szName):
		_set(self._endTurn(szName), 'shown', True)

	def hideEndTurn(self, szName):
		w = self._s.get(szName)
		if w is not None:
			_set(w, 'shown', False)

	def setHelpTextArea(self, fWidth, eFont, fX, fY, fZ, bFloating, szArtFile, bExpandRight, bExpandDown, uiFlags, iMinWidth):
		# (with art, the city screen's, it is framed; without, the main interface's, see-through;
		# floating, the city screen's, it goes beside the widget under the mouse, not at x, y)
		self._s.helpArea = (int(fX), int(fY), int(fWidth), int(iMinWidth), bool(bExpandRight), bool(bExpandDown), bool(szArtFile), bool(bFloating))

	def setHelpTextString(self, szString):
		self._s.helpText = _text(szString)
		_changed()

	# ---------------------------------------------------------------- bars

	def addStackedBarGFC(self, szName, iX, iY, iWidth, iHeight, iNumBars, eWidgetType=-1, iData1=-1, iData2=-1):
		w = self._s.add(szName, 'bar')
		w.x, w.y, w.w, w.h = int(iX), int(iY), int(iWidth), int(iHeight)
		w.bars = [[0.0, _NO_COLOUR] for _ in range(max(1, int(iNumBars)))]
		w.wt, w.d1, w.d2 = _int(eWidgetType), _int(iData1), _int(iData2)

	def addStackedBarGFCAt(self, szName, szAttachTo, iX, iY, iWidth, iHeight, iNumBars, eWidgetType=-1, iData1=-1, iData2=-1):
		w = self._s.add(szName, 'bar', szAttachTo, 'rel')
		w.x, w.y, w.w, w.h = int(iX), int(iY), int(iWidth), int(iHeight)
		w.bars = [[0.0, _NO_COLOUR] for _ in range(max(1, int(iNumBars)))]
		w.wt, w.d1, w.d2 = _int(eWidgetType), _int(iData1), _int(iData2)

	def _bar(self, szName, iBar):
		w = self._s.get(szName)
		if w is None or w.bars is None:
			return None
		while len(w.bars) <= int(iBar):
			w.bars.append([0.0, (0.5, 0.5, 0.5, 1.0)])
		return w.bars[int(iBar)]

	def setBarPercentage(self, szName, iBar, fPercent):
		b = self._bar(szName, iBar)
		if b is not None and b[0] != float(fPercent):
			b[0] = float(fPercent)
			_changed()

	def setStackedBarColorsRGB(self, szName, iBar, iRed, iGreen, iBlue, iAlpha=255):
		b = self._bar(szName, iBar)
		if b is not None:
			c = (int(iRed) / 255.0, int(iGreen) / 255.0, int(iBlue) / 255.0, int(iAlpha) / 255.0)
			if b[1] != c:
				b[1] = c
				_changed()

	def setStackedBarColorsAlpha(self, szName, iBar, eColor, fAlpha):
		b = self._bar(szName, iBar)
		if b is not None:
			c = _color(eColor, float(fAlpha))
			if b[1] != c:
				b[1] = c
				_changed()

	def setStackedBarColors(self, szName, iBar, eColor):
		self.setStackedBarColorsAlpha(szName, iBar, eColor, 1.0)

	# ---------------------------------------------------------------- multi lists (button grids)

	def addMultiListControlGFC(self, szName, helpText, iX, iY, iWidth, iHeight, numLists, defaultWidth, defaultHeight, eStyle=0):
		w = self._s.add(szName, 'multilist')
		w.help, w.x, w.y, w.w, w.h = _text(helpText), int(iX), int(iY), int(iWidth), int(iHeight)
		w.lists = [[] for _ in range(max(1, int(numLists)))]
		w.defw, w.defh, w.pstyle = int(defaultWidth), int(defaultHeight), _style(_cpe.TableStyles, eStyle)

	def addMultiListControlGFCAt(self, szName, szAttachTo, iX, iY, iWidth, iHeight, numLists, defaultWidth, defaultHeight, eStyle=0):
		w = self._s.add(szName, 'multilist', szAttachTo, 'rel')
		w.x, w.y, w.w, w.h = int(iX), int(iY), int(iWidth), int(iHeight)
		w.lists = [[] for _ in range(max(1, int(numLists)))]
		w.defw, w.defh, w.pstyle = int(defaultWidth), int(defaultHeight), _style(_cpe.TableStyles, eStyle)

	def attachMultiListControlGFC(self, szAttachTo, szName, helpText, numLists, defaultWidth, defaultHeight, eStyle=0):
		w = self._s.add(szName, 'multilist', szAttachTo, 'flow')
		w.help = _text(helpText)
		w.lists = [[] for _ in range(max(1, int(numLists)))]
		w.defw, w.defh, w.pstyle = int(defaultWidth), int(defaultHeight), _style(_cpe.TableStyles, eStyle)

	def appendMultiListButton(self, szAttachTo, szTexture, listId, eWidgetType=-1, iData1=-1, iData2=-1, bOption=False):
		w = self._s.get(szAttachTo)
		if w is None or w.lists is None:
			return
		while len(w.lists) <= int(listId):
			w.lists.append([])
		w.lists[int(listId)].append([_str(szTexture), _int(eWidgetType), _int(iData1), _int(iData2), bool(bOption), None, False])
		_changed()

	def clearMultiList(self, szName):
		w = self._s.get(szName)
		if w is not None and w.lists is not None and any(w.lists):
			w.lists = [[] for _ in w.lists]
			_changed()

	def disableMultiListButton(self, szName, iListId, iIndexId, szTexture):
		w = self._s.get(szName)
		try:
			w.lists[int(iListId)][int(iIndexId)][5] = _str(szTexture) or '-'
			_changed()
		except (AttributeError, IndexError, TypeError):
			pass

	def selectMultiList(self, szName, iListID):
		"""The list is scrolled so that its part iListID comes first (the city screen's units,
		buildings and wonders by its three tabs: seen in Wine, testgames/shots/adv-select)."""
		w = self._s.get(szName)
		if w is not None and w.lists is not None:
			w.selected, w.reveal = int(iListID), True
			_changed()

	def enableMultiListPulse(self, szName, bEnable, listId, iIndexId):
		"""The button glows on and off (the main interface's: the action recommended for the unit
		where it is, or where the held right button points)."""
		w = self._s.get(szName)
		try:
			b = w.lists[int(listId)][int(iIndexId)]
			if b[6] != bool(bEnable):
				b[6] = bool(bEnable)
				_changed()
		except (AttributeError, IndexError, TypeError):
			pass

	# ---------------------------------------------------------------- tables

	def addTableControlGFC(self, szName, numColumns, iX, iY, iWidth, iHeight, bIncludeHeaders, bDrawGrid, iconWidth, iconHeight, style=0):
		w = self._s.add(szName, 'table')
		w.x, w.y, w.w, w.h = int(iX), int(iY), int(iWidth), int(iHeight)
		w.columns = [[u'', 0, False] for _ in range(max(1, int(numColumns)))]
		# (it starts with a row, which the first appendTableRow gives: the column titles of the foreign
		# advisor's grids are written into it; printed from the original's Python)
		w.rows, w.freshRow = [{}], True
		w.headers, w.iconw, w.iconh, w.pstyle = bool(bIncludeHeaders), int(iconWidth), int(iconHeight), _style(_cpe.TableStyles, style)
		w.grid = bool(bDrawGrid)

	def addTableControlGFCWithHelp(self, szName, numColumns, iX, iY, iWidth, iHeight, bIncludeHeaders, bDrawGrid, iconWidth, iconHeight, style,
			szHelpText):
		self.addTableControlGFC(szName, numColumns, iX, iY, iWidth, iHeight, bIncludeHeaders, bDrawGrid, iconWidth, iconHeight, style)
		self._s.get(szName).help = _text(szHelpText)

	def attachTableControlGFC(self, szAttachTo, szName, numColumns, bIncludeHeaders, bDrawGrid, iconWidth, iconHeight, style=0):
		self.addTableControlGFC(szName, numColumns, 0, 0, 0, 0, bIncludeHeaders, bDrawGrid, iconWidth, iconHeight, style)
		w = self._s.widgets.pop(_str(szName))
		self._s.order.remove(w.name)
		v = self._s.add(szName, 'table', szAttachTo, 'flow')
		v.columns, v.rows, v.headers, v.iconw, v.iconh, v.pstyle = w.columns, w.rows, w.headers, w.iconw, w.iconh, w.pstyle
		v.freshRow = True

	def setTableColumnHeader(self, szName, iColumn, header, iWidth):
		w = self._s.get(szName)
		if w is not None and w.columns is not None:
			while len(w.columns) <= int(iColumn):
				w.columns.append([u'', 0, False])
			w.columns[int(iColumn)][0:2] = [_text(header), int(iWidth)]
			_changed()

	def setTableColumnRightJustify(self, szName, iCol):
		w = self._s.get(szName)
		if w is not None and w.columns is not None and int(iCol) < len(w.columns):
			w.columns[int(iCol)][2] = True

	def appendTableRow(self, szName):
		w = self._s.get(szName)
		if w is None or w.rows is None:
			return 0
		if w.freshRow and len(w.rows) == 1:
			w.freshRow = False
			return 0
		w.rows.append({})
		_changed()
		return len(w.rows) - 1

	def setTableNumRows(self, szName, numRows):
		w = self._s.get(szName)
		if w is not None and w.rows is not None:
			n = int(numRows)
			w.freshRow = False
			w.rows = w.rows[:n] + [{} for _ in range(max(0, n - len(w.rows)))]
			_changed()

	def getTableNumRows(self, szName):
		w = self._s.get(szName)
		return len(w.rows) if w is not None and w.rows is not None else 0

	def getTableNumColumns(self, szName):
		w = self._s.get(szName)
		return len(w.columns) if w is not None and w.columns is not None else 0

	def setTableText(self, szName, iColumn, iRow, text, szIcon='', eWidgetType=-1, iData1=-1, iData2=-1, iJustify=_FONT_LEFT):
		w = self._s.get(szName)
		# (a row the screen never added is left alone, as in the original: BUG's Info screen writes
		# "Religions Founded" into a fourth row of a three-row table, and the original doesn't show it)
		if w is None or w.rows is None or not 0 <= int(iRow) < len(w.rows):
			return
		w.rows[int(iRow)][int(iColumn)] = (_text(text), _str(szIcon), _int(eWidgetType), _int(iData1), _int(iData2), _int(iJustify, _FONT_LEFT))
		# (a cell written into a sorted table: it is not sorted any more, its header's arrow gone, as
		# in the original: its Domestic Advisor's rows are back in the cities' order after a build click)
		if w.sort is not None and w.sort[0] >= 0:
			w.sort = (-1, False)
		_changed()

	def setTableInt(self, szName, iColumn, iRow, text, szIcon='', eWidgetType=-1, iData1=-1, iData2=-1, iJustify=_FONT_LEFT):
		self.setTableText(szName, iColumn, iRow, text, szIcon, eWidgetType, iData1, iData2, iJustify)

	def setTableDate(self, szName, iColumn, iRow, text, szIcon='', eWidgetType=-1, iData1=-1, iData2=-1, iJustify=_FONT_LEFT):
		self.setTableText(szName, iColumn, iRow, text, szIcon, eWidgetType, iData1, iData2, iJustify)

	def getTableText(self, szName, iColumn, iRow):
		# (the cell's text without its markup, as the original gives it back: BUG's red "-1" is "-1")
		w = self._s.get(szName)
		try:
			return _markup.sub(u'', w.rows[int(iRow)][int(iColumn)][0])
		except (AttributeError, IndexError, KeyError, TypeError):
			return u''

	def attachControlToTableCell(self, szControl, szTable, iRow, iColumn):
		t, c = self._s.get(szTable), self._s.get(szControl)
		if t is not None and c is not None and t.rows is not None:
			if t.cells is None:
				t.cells = {}
			t.cells[(int(iRow), int(iColumn))] = c.name
			c.mode = 'cell'
			_changed()

	def setTableRowHeight(self, szName, iRow, iHeight): pass
	def enableSort(self, szName):
		w = self._s.get(szName)
		if w is not None and w.rows is not None and w.sort is None:
			w.sort = (-1, False)
			_changed()
	def enableSelect(self, szName, bSelect):
		w = self._s.get(szName)
		if w is not None and w.selectable != bool(bSelect):
			w.selectable = bool(bSelect)
			_changed()
	def enableGridlines(self, *args): pass

	def selectRow(self, szName, iRow, bSelected):
		w = self._s.get(szName)
		if w is None:
			return
		if w.rows is not None:
			picked = set(w.picked)
			if bSelected:
				picked.add(int(iRow))
				_set(w, 'selected', int(iRow)) # (the row a Shift click starts from: seen in Wine, the advisor drawn anew)
			else:
				picked.discard(int(iRow))
			_set(w, 'picked', frozenset(picked))
		else:
			_set(w, 'selected', int(iRow) if bSelected else -1)

	def isRowSelected(self, szName, iRow):
		w = self._s.get(szName)
		if w is None:
			return False
		return int(iRow) in w.picked if w.rows is not None else w.selected == int(iRow)

	# ---------------------------------------------------------------- list boxes, pull downs, edit boxes

	def addListBoxGFC(self, szName, helpText, iX, iY, iWidth, iHeight, eStyle=0):
		w = self._s.add(szName, 'listbox')
		w.help, w.x, w.y, w.w, w.h, w.items = _text(helpText), int(iX), int(iY), int(iWidth), int(iHeight), []
		w.pstyle = _style(_cpe.TableStyles, eStyle)

	def attachListBoxGFC(self, szAttachTo, szName, helpText, eStyle=0):
		w = self._s.add(szName, 'listbox', szAttachTo, 'flow')
		w.help, w.items = _text(helpText), []
		w.pstyle = _style(_cpe.TableStyles, eStyle)

	def appendListBoxString(self, szAttachTo, item, eType=-1, iData1=-1, iData2=-1, iJustify=_FONT_LEFT):
		w = self._s.get(szAttachTo)
		if w is not None and w.items is not None:
			w.items.append((_links.sub(u'', _text(item)), _int(eType), _int(iData1), _int(iData2), _int(iJustify, _FONT_LEFT)))
			_changed()

	appendListBoxStringNoUpdate = appendListBoxString

	def prependListBoxString(self, szAttachTo, item, eType=-1, iData1=-1, iData2=-1, iJustify=_FONT_LEFT):
		w = self._s.get(szAttachTo)
		if w is not None and w.items is not None:
			w.items.insert(0, (_links.sub(u'', _text(item)), _int(eType), _int(iData1), _int(iData2), _int(iJustify, _FONT_LEFT)))
			_changed()

	def setListBoxStringGFC(self, szName, iIndex, item, eType=-1, iData1=-1, iData2=-1, iJustify=_FONT_LEFT):
		w = self._s.get(szName)
		if w is not None and w.items is not None and 0 <= int(iIndex) < len(w.items):
			w.items[int(iIndex)] = (_links.sub(u'', _text(item)), _int(eType), _int(iData1), _int(iData2), _int(iJustify, _FONT_LEFT))
			_changed()

	def setSelectedListBoxStringGFC(self, szName, iIndex):
		w = self._s.get(szName)
		if w is not None:
			_set(w, 'selected', int(iIndex))
			w.reveal = True

	def clearListBoxGFC(self, szName):
		w = self._s.get(szName)
		if w is not None and w.items:
			w.items = []
			_changed()

	def updateListBox(self, szName): pass

	def addDropDownBoxGFC(self, szName, iX, iY, iWidth, eWidgetType=-1, iData1=-1, iData2=-1, eFontType=1):
		w = self._s.add(szName, 'dropdown')
		# (as high as the theme's combo box, GFC_Control_ComboBox's Default GSize(96,31) in
		# Civ4Theme_ComboBox.thm: the script gives no height; its stone shows 24 of it, as in Wine)
		w.x, w.y, w.w, w.h, w.items = int(iX), int(iY), int(iWidth), 31, []
		w.wt, w.d1, w.d2, w.font = _int(eWidgetType), _int(iData1), _int(iData2), _int(eFontType, 1)

	def attachDropDownBoxGFC(self, szAttachTo, szName, bEnabled=True):
		w = self._s.add(szName, 'dropdown', szAttachTo, 'flow')
		w.w, w.h, w.items = 150, 24, []

	def addPullDownString(self, szName, szString, iType, iData, bSelected):
		w = self._s.get(szName)
		if w is not None and w.items is not None:
			w.items.append((_text(szString), _int(iType), _int(iData), -1, 0))
			if bSelected or w.selected < 0:
				w.selected = len(w.items) - 1
			_changed()

	def getSelectedPullDownID(self, szName):
		w = self._s.get(szName)
		return w.selected if w is not None else -1

	def getPullDownData(self, szName, iIndex):
		w = self._s.get(szName)
		try:
			return w.items[int(iIndex)][2]
		except (AttributeError, IndexError, TypeError):
			return -1

	def getPullDownType(self, szName, iIndex):
		w = self._s.get(szName)
		try:
			return w.items[int(iIndex)][1]
		except (AttributeError, IndexError, TypeError):
			return -1

	def addEditBoxGFC(self, szName, iX, iY, iWidth, iHeight, eWidgetType=-1, iData1=-1, iData2=-1, eFont=1):
		w = self._s.add(szName, 'edit')
		w.x, w.y, w.w, w.h = int(iX), int(iY), int(iWidth), int(iHeight)

	def setEditBoxString(self, szName, szString):
		w = self._s.get(szName)
		if w is not None:
			_set(w, 'text', _text(szString))

	def getEditBoxString(self, szName):
		w = self._s.get(szName)
		return w.text if w is not None else u''

	def setEditBoxPassword(self, szName):
		w = self._s.get(szName)
		if w is not None and w.kind == 'edit':
			_set(w, 'password', True)

	def setEditBoxMaxCharCount(self, szName, iMaxCharCount=0, *args):
		w = self._s.get(szName)
		if w is not None:
			w.maxChars = max(0, _int(iMaxCharCount, 0))

	def setEditBoxCharacters(self, szName, szAllowed):
		"""openciv4's own: the characters typing puts in the edit box (u'0123456789': digits only)."""
		w = self._s.get(szName)
		if w is not None:
			w.allowed = _text(szAllowed) if szAllowed else None

	def setEditBoxTextColor(self, *args): pass

	def addSlider(self, szName, iX, iY, iWidth, iHeight, iDefault, iMin, iMax, eWidgetType=-1, iData1=-1, iData2=-1, bIsVertical=False, own=False):
		if not bIsVertical and not own:
			# (as high as its grip whatever the script asks for, its middle 14 down: seen in the original on Windows with
			# sliders 15 and 40 high, testgames/shots/pn50-menu-screens/sliders.png; own: the host's, as high as they say)
			iHeight = 28
		w = self._s.add(szName, 'slider')
		w.x, w.y, w.w, w.h, w.size = int(iX), int(iY), int(iWidth), int(iHeight), int(iDefault)
		w.minimum, w.maximum, w.value, w.upright, w.fill = int(iMin), int(iMax), int(iDefault), bool(bIsVertical), ''
		w.wt, w.d1, w.d2 = int(eWidgetType), int(iData1), int(iData2)

	def setSliderFill(self, szName, szFill):
		"""(openciv4's: the side of its grip the slider's fill is on, as the CF_SLIDER_FILL_UP /
		_DOWN control flags: 'up' the top or left, 'down' the bottom or right, '' none)"""
		w = self._s.get(szName)
		if w is not None:
			_set(w, 'fill', _str(szFill))

	# ---------------------------------------------------------------- graphs (the replay's score)

	def addGraphWidget(self, szName, szAttachTo, szFile, iX, iY, fZ, iWidth, iHeight, eWidgetType=-1, iData1=-1, iData2=-1):
		w = self._image('graph', szName, szAttachTo, szFile, iX, iY, iWidth, iHeight, eWidgetType, iData1, iData2, 'abs')
		w.graph = _Graph()

	def _graph(self, szName):
		w = self._s.get(szName)
		if w is None or w.kind != 'graph':
			return _Graph()
		w.graph.stale = True
		_changed()
		return w.graph

	def addGraphLayer(self, szName, iLayer, iColor):
		g = self._graph(szName)
		if _int(iLayer) not in g.layers:
			g.order.append(_int(iLayer))
		g.layers[_int(iLayer)] = [_packColor(_int(iColor), 1.0) or 0xFFFFFFFF, g.layers.get(_int(iLayer), [0, {}])[1]]

	def addGraphData(self, szName, fX, fY, iLayer):
		layer = self._graph(szName).layers.get(_int(iLayer))
		if layer is not None:
			layer[1][float(fX)] = float(fY)

	def clearGraphData(self, szName, iLayer):
		layer = self._graph(szName).layers.get(_int(iLayer))
		if layer is not None:
			layer[1] = {}

	def setGraphLabelX(self, szName, szLabel): self._graph(szName).labelX = _text(szLabel)
	def setGraphLabelY(self, szName, szLabel): self._graph(szName).labelY = _text(szLabel)
	def setGraphYDataRange(self, szName, fMin, fMax): self._graph(szName).range = (float(fMin), float(fMax))

	# ---------------------------------------------------------------- lines

	def addLineGFC(self, szDrawCtrlName, szName, iStartX, iStartY, iEndX, iEndY, eColor):
		# (a line's name is its draw control's own: the info screen removes its graph's lines by the
		# names its legend's have too, and those stay in Wine)
		w = self._s.add(_str(szDrawCtrlName) + '\x02' + _str(szName), 'line', szDrawCtrlName, 'rel')
		w.points = (int(iStartX), int(iStartY), int(iEndX), int(iEndY))
		w.color = _color(eColor, 1.0)

	def removeLineGFC(self, szDrawCtrlName, szName):
		self._s.remove(_str(szDrawCtrlName) + '\x02' + _str(szName))

	# ---------------------------------------------------------------- the minimap

	def initMinimap(self, iLeft, iRight, iTop, iBottom, fZ):
		r = (int(iLeft), int(iTop), int(iRight), int(iBottom))
		if self._s.minimap != r:
			self._s.minimap = r
			_changed()
		self._placeMinimap()

	def _placeMinimap(self):
		# (a screen's own minimap is drawn in its widgets' order, where it was made or brought to
		# the front: a widget made after it covers it, as the military advisor's SIT-REP panel does
		# in the original, which BUG never hides the DEPLOYMENT tab's map under)
		s = self._s
		if not s.main:
			s.seq += 1
			s.mmSeq = s.seq
			_changed()

	def _mm(self):
		if self._s.mm is None:
			self._s.mm = _Minimap()
		return self._s.mm

	def updateMinimapSection(self, *args): pass
	def updateMinimapVisibility(self): pass

	def updateMinimap(self, fDelta=0):
		# (flashes that have run their time go)
		mm = self._s.mm
		if mm is not None:
			now = time.clock()
			gone = [k for k, f in mm.flash.items() if f[1] is not None and f[1] <= now]
			for k in gone:
				del mm.flash[k]
			if gone:
				mm.touch()

	def updateMinimapColorFromMap(self, eMode, fAlpha):
		mm = self._mm()
		mm.territory = float(fAlpha)
		mm.touch()

	def setMinimapMode(self, eMode):
		self._mm().mode = _int(eMode)

	def setMinimapColor(self, eMode, iX, iY, iColor, fAlpha):
		mm = self._mm()
		key = (int(iX), int(iY))
		packed = _packColor(_int(iColor), fAlpha)
		if packed is None:
			if mm.colors.pop(key, None) is None:
				return
		else:
			mm.colors[key] = packed
		mm.touch()

	def setMinimapMap(self, replayInfo, iLeft, iRight, iTop, iBottom, fZ):
		"""The replay's: its map's size; its terrain is the game's when it is this game's map."""
		self.initMinimap(iLeft, iRight, iTop, iBottom, fZ)
		mm = self._mm()
		try:
			mm.size = (int(replayInfo.getMapWidth()), int(replayInfo.getMapHeight()))
			mm.replay = replayInfo
		except Exception:
			mm.size = mm.replay = None
		mm.touch()

	def setMinimapNoRender(self, *args): pass
	def setMinimapSectionOverride(self, *args): pass
	def bringMinimapToFront(self): self._placeMinimap()

	def minimapClearAllFlashingTiles(self):
		mm = self._s.mm
		if mm is not None and mm.flash:
			mm.flash.clear()
			mm.touch()

	def minimapFlashPlot(self, iX, iY, iColor, fSeconds):
		packed = _packColor(_int(iColor), 1.0)
		if packed is not None:
			mm = self._mm()
			mm.flash[(int(iX), int(iY))] = (packed, time.clock() + float(fSeconds) if fSeconds > 0 else None)
			mm.touch()
	def markMinimapTexturePlotDirty(self, *args): pass
	def renderMinimapWorldTexture(self): pass

	def updateAppropriateCitySelection(self, szName='', iNumRows=0, iColumn=1):
		"""The interface's selected cities become the cities of the table's selected rows (a row's
		city: its WIDGET_ZOOM_CITY cell, else the city named in that column), none with no row
		selected (seen in Wine: the advisor opened, or its last row taken out with Ctrl)."""
		w = self._s.get(szName)
		if w is None or w.rows is None:
			return
		game = _cpe.CyGame()
		player = _cpe.CyGlobalContext().getPlayer(game.getActivePlayer())
		zoom = int(_cpe.WidgetTypes.WIDGET_ZOOM_CITY)
		cities = []
		for row in sorted(w.picked):
			if row >= min(len(w.rows), int(iNumRows)):
				continue
			city = None
			for cell in w.rows[row].values():
				if cell[2] == zoom and cell[3] >= 0:
					city = _cpe.CyGlobalContext().getPlayer(cell[3]).getCity(cell[4])
					break
			if city is None or city.isNone():
				name = w.rows[row].get(int(iColumn), (u'',))[0]
				(loop, it) = player.firstCity(False)
				while loop is not None and not loop.isNone():
					if loop.getName() and loop.getName() in name:
						city = loop
						break
					(loop, it) = player.nextCity(it, False)
			if city is not None and not city.isNone():
				cities.append((city.getOwner(), city.getID()))
		if not cities:
			_citySelection[0] = ()
			oc4host.ui_clear_cities()
			return
		if tuple(cities) == _citySelection[0] and all(oc4host.ui_city_selected(o, i) for o, i in cities):
			return
		_citySelection[0] = tuple(cities)
		oc4host.ui_clear_cities()
		for owner, cid in cities:
			oc4host.ui_add_city(owner, cid, False)


def _color(eColor, fAlpha):
	try:
		c = _cpe.CyGlobalContext().getColorInfo(int(eColor)).getColor()
		return (c.r, c.g, c.b, c.a * fAlpha)
	except Exception:
		return (0.5, 0.5, 0.5, fAlpha)


# -------------------------------------------------------------------- the host's side

_TEXT_ROOM = 2    # round a text one clicks (setText): GFC_Control_LabelButton_Style's Size_BorderMargin
_NO_COLOUR = (0.0, 0.0, 0.0, 0.04) # (a stacked bar's part no colour was set for: hardly seen in Wine)
_TEXT_HEIGHT = {0: 22, 1: 18, 2: 16, 3: 18, 4: 18}  # by FontTypes (TITLE, GAME, SMALL, MENU, MENU_HIGHLIGHT)


class _Point(object):
	__slots__ = ('x', 'y')

	def __init__(self, x, y):
		self.x, self.y = x, y


_mouse = [0, 0]


def setMouse(x, y):
	_mouse[0], _mouse[1] = int(x), int(y)


def setResolution(w, h):
	if [w, h] != _resolution:
		_resolution[0], _resolution[1] = int(w), int(h)
		_changed()


def version():
	return _version[0]


_CELL_WRAP = 1 << 5 # (a cell's flag of the host's own: its text wrapped at its width, not cut)
_LIST_ROW = 20   # a step of the wheel in what scrolls by pixels
_LIST_GAP = 2    # between a multi list's buttons, across and down (the original's)
# A row of a pull down's open list, the room round its rows (ComboLook, src/render/Controls.h: the theme's
# measures, as in Wine; the list 1 under the box), and what a row has beside its text.
_DROP_ROW, _DROP_EDGE, _DROP_ROOM = 26, 6, 22
_DROP_ROWS = 8    # its most rows: longer ones scroll (the original's: lists of 5, 8, 9, 12 and 30 opened there)
_DROP_BAR = 18   # its scroll bar's width (the combo box's: a 7 wide rail in the middle)
_heights = {}    # (text, width, font) -> how high it is
_tableRows = {}  # a table style -> (least row height, room above, room below a cell's content, header height, its border's room: left, top, right, bottom), the theme's


def themeChanged():
	"""The interface's theme is another one now (Blue Marble's fonts and colours): what was measured with
	the one before is measured again."""
	for measured in (_heights, _widths, _tableRows, _layouts):
		measured.clear()
	_changed()


def _tableRow(style):
	row = _tableRows.get(style)
	if row is None:
		try:
			row = tuple(oc4host.ui_table_row(style))
		except Exception:
			row = (24, 2, 2, 22, 0, 0, 0, 0)
		_tableRows[style] = row
	return row


def _headerHeight(style, rowHeight):
	"""A table's header row: the theme's Size_Header (22), a row's height if the theme has none."""
	row = _tableRow(style)
	return int(row[3]) if len(row) > 3 and row[3] > 0 else rowHeight


def _rowHeight(style, size, least=0):
	"""A table's or list box's row: the style's cell height (GFC_Control_Size_ListItem, 24), or
	taller for a line of its text (font size: a table's 2, a list box's 3) and the room the style
	leaves above and below it (Size_CellContentMargin: BUG's Table_StandardCiv_Style 1 and 2, its
	military advisor's list 25 high), or for its pictures."""
	row = _tableRow(style)
	line = _textHeight(u'<font=%d>Ag</font>' % size, 4096)
	return int(max(row[0], least, line + row[1] + row[2]))


def _tableBorder(base, x, y, width, height, clip, style, w, out):
	"""The line round a table or list box (the theme's outer border, none for the Empty styles);
	returns the box inside it, where its headers and rows are."""
	left, top, right, bottom = [int(v) for v in (_tableRow(style) + (0,) * 8)[4:8]]
	if not (left or top or right or bottom) or width <= left + right:
		return x, y, width, height
	if height:
		out.append((base + (-198,), 'row', x, y, x + width, y + height, clip, style, u'', '', '', 0, 8, False, True, 0, None, -1, -1, -1, False, w.z, w.seq))
	return x + left, y + top, width - left - right, max(1, height - top - bottom) if height else 0


def _tableShade(base, x, y, width, height, clip, style, w, out):
	"""What the theme draws over the edges of a table's rows (its inner border: the shade under
	its headers)."""
	out.append((base + (-197,), 'row', x, y, x + width, y + height, clip, style, u'', '', '', 0, 16, False, True, 0, None, -1, -1, -1, False, w.z, w.seq))


def _tableInner(base, x, y, width, height, clip, style, w, out):
	"""A table's or list box's own background under its rows (the theme's Inner skin: the standard
	table's blue gradient; none for the Empty styles)."""
	out.append((base + (-199,), 'row', x, y, x + width, y + height, clip, style, u'', '', '', 0, 2, False, True, 0, None, -1, -1, -1, False,
		w.z, w.seq))


def _origin(s):
	"""Where a screen's corner is (setDimensions), kept on the display as the engine keeps its
	windows: BUG's finance advisor asks for 50 pixels above the middle of a 768 high screen."""
	if s.dims is None:
		return (0, 0)
	x, y, w, h = s.dims
	return (max(0, min(x, _resolution[0] - w)), max(0, min(y, _resolution[1] - h)))


def _screenClip(s):
	"""What of a screen is seen: its window's (the victory screen's panel is 6 wider than that, and
	ends at its edge in Wine); None: all."""
	if s.dims is None or s.dims[2] <= 0 or s.dims[3] <= 0:
		return None
	x, y = _origin(s)
	return (x, y, x + s.dims[2], y + s.dims[3])


def _clipTo(clip, rect):
	"""The part of a rectangle inside a clip (None: no clip)."""
	if clip is not None:
		rect = (max(rect[0], clip[0]), max(rect[1], clip[1]), min(rect[2], clip[2]), min(rect[3], clip[3]))
	return (rect[0], rect[1], max(rect[0], rect[2]), max(rect[1], rect[3]))


def _textHeight(text, width, font=1):
	"""How high a text is when it wraps at a width, in the font the host draws it in."""
	key = (text, int(width), int(font))
	h = _heights.get(key)
	if h is None:
		try:
			h = int(oc4host.ui_text_height(text, int(width), int(font)))
		except Exception:
			h = (text.count(u'\n') + 1 + len(text) * 7 / max(1, int(width))) * 16
		if len(_heights) > 2000:
			_heights.clear()
		_heights[key] = h
	return h


_BAR = 16   # a scroll bar's width
# (the narrow one's, SF_CtrlTheme_Civ4_Control_AltTable_Standard_Scroll_Style, is as wide, its pictures 5
# in from each side: Indent in Civ4Theme_Custom.thm, and 5 to 11 from the edge in Wine's Civilopedia)

# The scroll bars of the tables' styles (their HScroll and VScroll, Civ4Theme_Table.thm and
# Civ4Theme_Custom.thm): the standard table's own, with square ends; the city screen's narrow one;
# the others have the standard bar.
_TABLE_BARS = {'': '__table', 'Table_StandardCiv_Style': '__table', 'TABLE_STYLE_STANDARD': '__table', 'TABLE_STYLE_CITY': '__narrow', 'Table_City_Style': '__narrow',
	'Table_EmptyScroll_Style': '__narrow', 'Table_AltEmptyScroll_Style': '__narrow'}


def _barOf(w):
	"""A widget's scroll bar: its look, how wide it is, and how far in from its right edge."""
	if w.bar:
		return w.bar, _BAR, 0
	if w.kind == 'multilist':
		# (the city screen's production list, seen in Wine)
		return '__narrow', _BAR, 0
	if w.kind == 'multiline':
		# (SF_CtrlTheme_Civ4_Control_Edit_StaticEdit_Style's, Civ4Theme_Custom.thm)
		return '__narrow', _BAR, 0
	if w.kind in ('table', 'listbox'):
		look = _TABLE_BARS.get(w.style or w.pstyle, '')
		return look, _BAR, 0
	return '', _BAR, 0


_MULTILIST_ROOM = 12   # beside a multi list's buttons, for its bar
# A multiline text: the theme's static edit, its text 4 in from the sides and 1 from top and bottom
# (Size_ViewMargin, Civ4Theme_Edit.thm).
_EDIT_X, _EDIT_Y = 4, 1


def _besideBar(w, box, right, high):
	"""Where a table's or list box's rows show: not under its scroll bar, when it has one."""
	if not high or w.extent <= high or box is None:
		return box
	look, wide, edge = _barOf(w)
	return _clipTo(box, (box[0], box[1], right - wide - edge, box[3]))


def _scrolls(w, x0, y0, x1, y1, fileId, step, out, sideways=False):
	"""What a widget holds (w.extent high; w.hextent wide, when it scrolls sideways too) in its
	box: kept scrolled within it; where it is larger the wheel scrolls it there (Shift: sideways)
	and a scroll bar on its edge shows how far, as the engine's."""
	high, wide = y1 - y0, x1 - x0
	offset = max(0, min(w.offset, w.extent - high))
	hoffset = max(0, min(w.hoffset, w.hextent - wide)) if sideways else 0
	if (offset, hoffset) != (w.offset, w.hoffset):
		w.offset, w.hoffset = offset, hoffset
		_changed()
	down, across = w.extent > high > 0, sideways and w.hextent > wide > 0
	look, bar, edge = _barOf(w)
	if down or across:
		_areas.append((x0, y0, x1, y1, fileId, w.name, step, down, across))
	# (over what the widget holds: nearer than anything of its screen)
	if down:
		end = y1 - bar if across and w.corner else y1
		_bars[(fileId, w.name, -2)] = (x1 - edge - bar, y0, x1 - edge, end, step)
		out.append(((fileId, w.name, -2), 'scrollbar', x1 - edge - bar, y0, x1 - edge, end, None, look, u'', '', '', 0, 0, False, True, 0, None, -1, -1, -1, False,
			-1000.0, w.seq, float(offset) / (w.extent - w.below), float(high - w.below) / (w.extent - w.below)))
	if across:
		right = x1 - (edge + bar if down else 0)
		_bars[(fileId, w.name, -3)] = (x0, y1 - bar, right, y1, step)
		out.append(((fileId, w.name, -3), 'scrollbar', x0, y1 - bar, right, y1, None, look, u'', '', '', 0, 0, False, True, 0, None, -1, -1, -1, False,
			-1000.0, w.seq, float(hoffset) / w.hextent, float(wide) / w.hextent))


def _size(s, w):
	"""Width and height of a widget placed by the flow of its parent."""
	if w.mode == 'full':
		return _resolution[0], _resolution[1]
	if w.kind in ('label', 'text'):
		# (a text, setText, is in the theme's size 3 whatever font it names; a label in 2;
		# one of spaces as wide as they are: the foreign advisor's "   " before a leader)
		width = _textWidth(w.text, 3 if w.kind == 'text' else w.font)
		if not width and w.text and not w.text.strip():
			width = len(w.text) * _SPACE
		if w.mode == 'flow':
			# (its line, as high as its own letters: each size on one middle line in a row, Wine,
			# testgames/shots/adv-select/at.py)
			# (a symbol alone in a line as high as a letter's)
			return max(w.w, width), _textHeight(w.text if len(w.text) > 1 else w.text + u'X', 4096, 3 if w.kind == 'text' else 1)
		return max(w.w, width), _TEXT_HEIGHT.get(w.font, 18)
	if w.kind == 'multiline':
		# (one placed with a height, addMultilineText, is that high: a longer text scrolls in it)
		if w.mode != 'flow' and w.h > 0:
			return w.w, w.h
		lines = max(1, w.text.count(u'\n') + 1 + len(w.text) / 60)
		return w.w, max(w.h, lines * 16)
	if w.kind == 'separator':
		# (as long as it is given, across its parent's flow: a vertical one in a row of leaders)
		return (8, w.size or 8) if w.vertical else (w.size or 8, 8)
	if w.kind == 'panel' and w.mode == 'flow' and not w.h:
		# (what flows in it: one under the other, or side by side in a horizontal one; what is
		# placed in it, attachXAt, down to its lowest)
		held = [cw for cw in [s.widgets.get(c) for c in w.children] if cw is not None and cw.shown]
		heights = [_cell(cw, *_size(s, cw))[1] for cw in held if cw.mode == 'flow']
		height = (sum(heights) if w.vertical else max(heights + [0]))
		# (what is placed in it, attachXAt, doesn't make it higher: the foreign advisor's GLANCE
		# header, seen in Wine; one that holds only such goes down to its lowest)
		if not heights:
			for cw in held:
				height = max(height, cw.y + _size(s, cw)[1])
		margins = _margins(s, w)
		return w.w, height + margins[1] + margins[3] + (_title(w) or _untitled(w)) + w.grow
	if w.kind == 'button' and not w.w:
		return len(w.text) * 8 + 16, w.h or 24
	return w.w, w.h


_SPACE = 4    # a space's width in the theme's normal font
# A panel's title, over its box, in a strip this high: one through the middle of its border (the
# foreign advisor's) and one outside it (the Civilopedia's, 2 over and 4 under); seen in Wine.
_TITLE, _TITLE_OUTSIDE = 24, 28
# Around a button or a text attached to a row (the theme's Size_BorderMargin), and the least such a
# one takes (its Size_Default, 64 x 31: Civ4Theme_Button.thm).
_CELL, _CELL_PLAIN, _CELL_WIDTH, _CELL_HEIGHT = 2, 6, 64, 31


def _title(w):
	"""How much higher than its box a panel is for its title."""
	if w.kind != 'panel' or not w.text:
		return 0
	return _TITLE_OUTSIDE if _layout(w)[5] else _TITLE


_layouts = {}  # a panel's style -> its (room of an empty title, margins: left, top, right, bottom, dark title)


def _layout(w):
	style = w.style or w.pstyle
	layout = _layouts.get(style)
	if layout is None:
		try:
			layout = tuple(oc4host.ui_panel_layout(style))
		except Exception:
			layout = (2, 0, 0, 0, 0, False)
		_layouts[style] = layout
	return layout


def _margins(s, w):
	"""What a panel keeps free round what flows in it: its border's margins; half of them over and
	under a separator (the espionage advisor's rows: 30 long ones, 32 high, seen in Wine)."""
	left, top, right, bottom = _layout(w)[1:5]
	if [c for c in w.children if getattr(s.widgets.get(c), 'kind', '') == 'separator']:
		top, bottom = top / 2, bottom / 2
	return left, top, right, bottom


def _cell(w, width, height):
	"""The room a widget takes in the row or column it is attached to: a button's or a text's is
	its own and a margin round it, and at least the theme's button size."""
	if w.kind == 'checkbox' and not w.tex:
		return max(_CELL_WIDTH, width + 2 * _CELL_PLAIN), max(_CELL_HEIGHT, height + 2 * _CELL_PLAIN)
	if w.kind == 'checkbox':
		return max(_CELL_WIDTH, width + 2), max(_CELL_HEIGHT, height + 2)
	if w.kind in ('imagebutton', 'text'):
		return max(_CELL_WIDTH, width + 2 * _CELL), max(_CELL_HEIGHT, height + 2 * _CELL)
	return width, height


# How much higher than it is told a scroll panel is: the tech advisor's, 626 high at 64, has its
# bar end at 712, 8 over its bottom (seen in Wine; nothing in the scripts or the theme says why).
_SCROLL_PANEL_MORE = 30


def _untitled(w):
	"""How much lower than its place the box of a panel without a title is drawn: its title's line
	still goes through the middle of the empty title, which is as high as its inset (the theme's
	Flag_Title_Pos and TitleInsetMargin): 2 for most of the advisors' and the main interface's, 6
	for the victory screen's, none for a thick border, a title inside or no border; its bottom is
	where it is set. All seen in Wine."""
	if w.own or w.text:
		return 0
	return _layout(w)[0]


# The theme's grid of a table drawn with one (bDrawGrid): SF_CtrlTheme_Civ4_Control_Color's Grid,
# GColor(105, 97, 86, 128), one pixel at each column's right and each row's bottom, as the
# original's (BUG's Religion Advisor: Wine's rows (57, 80, 134) show (82, 89, 110) lines).
_GRID_COLOR = (105 / 255.0, 97 / 255.0, 86 / 255.0, 128 / 255.0)

def _gridLines(base, ri, x, cy, columns, rowHeight, clip, w, out):
	cx = x
	for ci, c in enumerate(columns):
		cx += c[1]
		if c[1] > 0:
			out.append((base + (-(0x1000000 | (ri << 8) | ci),), 'line', cx - 0.5, cy, cx - 0.5, cy + rowHeight, clip, '__grid', u'', '', '', 0, 0, False, True, 4,
				_GRID_COLOR, -1, -1, -1, False, w.z, w.seq))
	if cx > x:
		out.append((base + (-(0x2000000 | ri),), 'line', x, cy + rowHeight - 0.5, cx, cy + rowHeight - 0.5, clip, '__grid', u'', '', '', 0, 0, False, True, 4,
			_GRID_COLOR, -1, -1, -1, False, w.z, w.seq))


def _display_widget(s, w, ox, oy, clip, flow, out, cell=None):
	"""Adds a widget (and what is attached to it) to the display list; one attached to a
	table's cell only there (cell: that cell's corner)."""
	if not w.shown or (w.mode == 'cell') != (cell is not None):
		return
	if w.clipRect is not None:
		clip = _clipTo(clip, w.clipRect)
	whole = False
	if cell is not None:
		x, y = cell
	elif w.mode == 'abs':
		# (from the screen's corner)
		sx, sy = _origin(s)
		x, y = w.x + sx, w.y + sy
	elif w.mode == 'rel':
		x, y = ox + w.x, oy + w.y
		# (2 down in an empty panel of its own place, and cut where the panel ends: the main
		# interface's unit buttons, whose health bars show 3 of their 11; seen on Windows)
		owner = s.widgets.get(w.parent)
		if owner is not None and owner.kind == 'panel' and owner.mode == 'abs' and owner.pstyle == 'PANEL_STYLE_EMPTY' and not owner.scroll:
			clip = _clipTo(clip, (ox, oy, ox + owner.w, oy + owner.h))
			y += 2
			# (and its pictures at their full size, their outer 2 left out, 1 with the selection's frame)
			whole = True
			if w.kind == 'checkbox':
				edge = 1 if w.state else 2
				clip = _clipTo(clip, (x + edge, y + edge, x + w.w - edge, y + w.h - edge))
	elif w.mode == 'full':
		x, y = 0, 0
	else:
		x, y = flow[0], flow[1]
	width, height = _size(s, w)
	if w.mode == 'flow':
		# (one of no width of its own takes the rest of its parent's; a text then wraps there; a
		# label or text is as wide as it is)
		if w.kind == 'imagebutton' and w.size == -1 and len(flow) > 5 and flow[5] > 0:
			width = height = min(width, flow[5])
		if not width and w.kind not in ('label', 'text'):
			width = max(0, flow[3] - (x - flow[4]))
		if w.kind == 'multiline' and width:
			# (the rest of its panel, where it scrolls by itself: the Civilopedia's, seen in Wine)
			height = max(w.h, flow[6] - y) if flow[2] and len(flow) > 6 and flow[6] > y else max(w.h, _textHeight(w.text, width, w.font))
		# (one after the other with nothing between, each in the middle of its cell, and in a row in
		# the middle of its height; all seen in Wine: the foreign advisor's tabs, the Civilopedia)
		room, high = _cell(w, width, height)
		if not flow[2] and len(flow) > 5:
			high = max(high, flow[5])
			if w.kind == 'panel':
				height = high
		if w.kind not in ('imagebutton', 'checkbox', 'text', 'label'):
			high = height if flow[2] else high
		if w.kind == 'checkbox' and not w.tex:
			width, height = room, _cell(w, width, height)[1]
		if w.kind == 'label' and not flow[2] and flow[-1] == 'label':
			x -= 4 # (two labels side by side have nothing between: Wine, testgames/shots/adv-select)
		elif w.kind in ('imagebutton', 'text') and flow[2] and flow[3] > room:
			x += (flow[3] - room) / 2 # (in the middle of a vertical panel: the same)
		if w.kind == 'text':
			x += (room - width) & 1
		x, y = x + (room - width) / 2, y + (high - height - (2 if w.kind in ('text', 'label') else 0)) / 2
		if w.kind == 'checkbox' and not w.tex and int(high - height) & 1:
			y = int(y) + 1 # (the odd pixel over it: GLANCE's + in Wine)
		if flow[2]:
			flow[1] += high
		else:
			# (a label 4 before the next: the Civilopedia's "or" between two buttons, seen in Wine)
			gap = 4 if w.kind == 'label' and w.text.strip() else 0
			flow[0] = flow[0] + room + gap - (4 if w.kind == 'label' and flow[-1] == 'label' else 0)
			if len(flow) > 7:
				flow[7] = 'label' if gap else ''
	# (a text attached at a place in its parent, setTextAt, starts there whatever its justification:
	# AND2's civics screen puts its centred headings and strategy lines where their left is meant)
	if w.kind in ('label', 'text', 'endturn') and not (w.kind == 'text' and w.mode == 'rel'):
		if w.flags & _FONT_RIGHT:
			x -= width
		elif w.flags & _FONT_CENTER:
			x -= width / 2
	if w.mode == 'rel' and w.kind == 'text':
		# (its 2 round it, as below: the tech advisor's names, seen in Wine; a pixel up in a list's
		# row: the foreign advisor's GLANCE)
		owner = s.widgets.get(w.parent)
		x, y = x + _TEXT_ROOM, y + _TEXT_ROOM - (1 if owner is not None and owner.mode == 'flow' else 0)
	if w.mode == 'rel' and w.kind == 'label':
		# (a pixel up in a list's row, the espionage advisor's leaders; a pixel down on a panel of its
		# own place, the religion and corporation advisors' tables: both seen in Wine)
		owner = s.widgets.get(w.parent)
		y += -1 if owner is not None and owner.mode == 'flow' else 1
	if w.mode == 'rel' and w.kind in ('imagebutton', 'checkbox') and w.tex and width > 4 and height > 4 and not whole:
		# (its picture a pixel in from its sides: the espionage advisor's leaders and its + and -)
		x, y, width, height = x + 1, y + 1, width - 2, height - 2
	if w.mode == 'abs' and w.kind in ('label', 'text'):
		# (a label's line starts a pixel over its place, seen in Wine on every advisor; a text is the
		# theme's GFC_Control_LabelButton_Style, with 2 round it: in from the side it is set to)
		y -= 1
		if w.kind == 'text':
			y += _TEXT_ROOM
			if w.flags & _FONT_RIGHT:
				x -= _TEXT_ROOM
			elif not w.flags & _FONT_CENTER:
				x += _TEXT_ROOM
	base = (s.id, w.name)
	kind = w.kind
	if kind == 'multilist':
		bw, bh = max(1, w.defw), max(1, w.defh)
		# (the original's buttons are 2 apart, across and down: 48 wide, one every 50, measured in Wine)
		pw, ph = bw + _LIST_GAP, bh + _LIST_GAP
		for room in (0, _MULTILIST_ROOM):
			# (and beside its scroll bar once it has one: 18 of the city screen's buttons in a row, not 19)
			row = 0
			placed = []
			for listId, buttons in enumerate(w.lists or []):
				col = 0
				for index, b in enumerate(buttons):
					if width and col and col * pw + bw > width - room:
						col, row = 0, row + 1
					placed.append((listId, index, b, col * pw, row * ph))
					col += 1
				if buttons:
					row += 1
			if not height or row * ph - _LIST_GAP <= height:
				break
		box, top = clip, y
		if height:
			box = _clipTo(clip, (x, y, x + width, y + height))
			w.extent = row * ph
			if w.reveal:
				first = [p[4] for p in placed if p[0] == w.selected]
				if first:
					w.offset = max(0, min(first[0], w.extent - height))
				w.reveal = False
			# (a row a notch of the wheel)
			_scrolls(w, x, y, x + width, y + height, s.id, max(1, ph / 3), out)
			top = y - w.offset
		for listId, index, b, dx, dy in placed:
			bx, by = x + dx, top + dy
			if height and (by + bh <= y or by >= y + height):
				continue
			out.append((base + ((listId << 16) | index,), 'imagebutton', bx, by, bx + bw, by + bh, box, w.style, u'', b[5] if b[5] and b[5] != '-' else b[0],
				'', 1, 0, False, b[5] is None and w.enabled, 0, None, b[1], b[2], b[3], b[4], w.z, w.seq, b[6], True))
		return
	if kind == 'table':
		# (the theme's cell height, GFC_Control_Size_ListItem; taller for a table whose cells have pictures)
		pictures = [1 for row in w.rows for cell in row.values() if cell and cell[1]]
		style = w.style or w.pstyle
		rowHeight = _rowHeight(style, 2, w.iconh if pictures else 0)
		x, y, width, height = _tableBorder(base, x, y, width, height, clip, style, w, out)
		# (its rows scroll under its headers, in its box)
		box = _clipTo(clip, (x, y, x + width, y + height)) if height else clip
		headerHeight = _headerHeight(style, rowHeight) if w.headers else 0
		# (its background starts under its headers: the standard table's light top, 32 high, is there in Wine)
		_tableInner(base, x, y + headerHeight, width, height - headerHeight if height else len(w.rows) * rowHeight, box, style, w, out)
		top = y
		# (a table whose columns were never given a width: they share it, the Civilopedia's "Available
		# To"; beside columns with one, those without are not seen: BUG's religion advisor, whose
		# religions not yet founded have none, in Wine)
		columns = w.columns
		if width > 0 and not [c for c in columns if c[1] > 0]:
			columns = [[c[0], width / len(columns), c[2]] for c in columns]
		if w.headers:
			cx = x
			for ci, c in enumerate(columns):
				# (a table that sorts: each header a part of its own, -100 - column, that a click sorts by)
				sortFlags = 0
				if w.sort is not None and w.sort[0] == ci:
					sortFlags = _SORT_DOWN if w.sort[1] else _SORT_UP
				out.append((base + (-100 - ci if w.sort is not None else -1,), 'header', cx, top, cx + c[1], top + headerHeight, box, style, c[0], '', '', 2, (_FONT_RIGHT if c[2] else _FONT_LEFT) | sortFlags,
					False, True, 0, None, -1, -1, -1, False, w.z, w.seq))
				cx += c[1]
			if cx < x + width:
				# (the header's stone goes on to the table's end)
				out.append((base + (-99,), 'header', cx, top, x + width, top + headerHeight, box, style, u'', '', '', 2, _FONT_LEFT, False, True, 0, None, -1, -1, -1, False, w.z, w.seq))
			top += headerHeight
		body = _clipTo(box, (x, top, x + width, y + height)) if height else box
		w.extent = sum([t[0] for t in w.tree]) if w.tree else len(w.rows) * rowHeight
		_scrolls(w, x, top, x + width, y + height if height else top + w.extent, s.id, rowHeight, out)
		body = _besideBar(w, body, x + width, y + height - top if height else 0)
		cy = top - w.offset
		for ri, r in enumerate(w.rows):
			indent = 0
			if w.tree:
				rowHeight, indent, opened = w.tree[ri]
			if height and (cy + rowHeight <= top or cy >= y + height):
				cy += rowHeight
				continue
			# (the row's look under its cells: every other one the theme's Alt_, selected; as wide
			# as its columns, as in the original: BUG's domestic advisor's rows end with its last)
			# (a table one selects rows of has a current row, the last one clicked and the first before
			# that, always in the theme's Select, whether it is selected or not; the other selected
			# rows are in its fainter Multiselect: seen in Wine, the colours from Civ4Theme_Common.thm)
			current = w.selectable and ri == max(w.selected, 0)
			lit = current or ri in w.picked
			out.append((base + (-200 - ri,), 'row', x, cy, x + (sum(c[1] for c in columns) or width), cy + rowHeight, body, style, u'', '', '', 0, ri & 1 | (4 if lit and w.selectable and not current else 0) | (32 if w.selectable is False else 0), lit, True, 0, None,
				-1, -1, -1, False, w.z, w.seq))
			cx = x
			for ci, c in enumerate(columns):
				cell = r.get(ci)
				if cell is not None:
					flags = _FONT_RIGHT if c[2] else cell[5]
					out.append((base + ((ri << 8) | ci,), 'cell', cx + indent, cy, cx + c[1], cy + rowHeight, body, style, cell[0], cell[1], '', 2, flags | (64 if w.tree else 0) | (w.iconw or 24) << 8 | (w.iconh or 24) << 16,
						ri in w.picked, True, 0, None, cell[2], cell[3], cell[4], len(cell) > 6 and cell[6], w.z, w.seq))
				# (a control attached to the cell: there, scrolling with its row)
				control = s.widgets.get(w.cells.get((ri, ci))) if w.cells else None
				if control is not None:
					if control.kind == 'button':
						# (as big as its cell, whatever its own size: the victory screen's View button,
						# made 15 by 10, fills its 80 by 24 cell in Wine)
						control.w, control.h = c[1], rowHeight
					_display_widget(s, control, cx, cy, body, [cx, cy, True, c[1], cx], out, (cx, cy))
				cx += c[1]
			if w.tree and opened is not None:
				# (a group's box, 10 x 10, its part's column 128)
				top10 = cy + (rowHeight - 10) / 2
				out.append((base + ((ri << 8) | 128,), 'cell', x + 7, top10, x + 17, top10 + 10, body, '__treebox', u'', '', '', 2, 0,
					opened, True, 0, None, -1, -1, -1, False, w.z, w.seq))
			if w.grid:
				_gridLines(base, ri, x, cy, columns, rowHeight, body, w, out)
			cy += rowHeight
		if height:
			_tableShade(base, x, top, width, y + height - top, body, style, w, out)
		return
	if kind == 'listbox':
		box = _clipTo(clip, (x, y, x + width, y + height)) if height else clip
		items = w.items or []
		# (a list box's text is in the theme's normal font, size 3: a row of BUG's military
		# advisor's list is 25 high, a table's text size 2)
		style = w.style or w.pstyle
		x, y, width, height = _tableBorder(base, x, y, width, height, clip, style, w, out)
		box = _clipTo(clip, (x, y, x + width, y + height)) if height else clip
		rowHeight = w.rowHeight or _rowHeight(style, 3)  # (the host's own lists set theirs: oc4flyout)
		# (a row of larger letters taller by its line: the Civilopedia's "STRENGTH: 2" ones 30 in Wine)
		pad = _tableRow(style)
		pad = pad[1] + pad[2]
		heights = [max(rowHeight, _textHeight(item[0], 4096, 3) + pad) if u'<font=' in item[0] and not w.rowHeight else rowHeight for item in items]
		room = 0
		if w.wrap and width > 0 and not w.rowHeight:
			# (a row a line taller for each line its text wraps to, at the cell's width less its
			# room at the sides, 4 and 4)
			line = _textHeight(u'<font=3>Ag</font>', 4096)
			for room in (0, _barOf(w)[1]):
				# (and beside its scroll bar once it has one)
				heights = [max(rowHeight, _textHeight(item[0], width - room - 12, 3) + pad) if u'<font=' in item[0] else
					rowHeight + max(0, _textHeight(u'<font=3>' + item[0] + u'</font>', width - room - 12) - line) for item in items]
				if not height or sum(heights) <= height:
					break
		w.extent = sum(heights)
		if w.reveal and height and 0 <= w.selected < len(heights):
			# (the row a script selects is scrolled to: the last whole one at the bottom, the rows
			# still from the top: the Civilopedia's Lighthouse in Wine)
			above = sum(heights[:w.selected])
			if above < w.offset:
				w.offset = above
			else:
				first = 0
				while above + heights[w.selected] - w.offset > height and first < len(heights):
					first += 1
					w.offset = max(w.offset, sum(heights[:first]))
		w.reveal = False
		_tableInner(base, x, y, width, height or w.extent, box, style, w, out)
		_scrolls(w, x, y, x + width, y + height if height else y + w.extent, s.id, rowHeight, out)
		box = _besideBar(w, box, x + width, height)
		cy = y - w.offset
		# (its first row has the selected look until another is chosen, unless the script turned
		# selecting off; 32: then no look for a row under the mouse either: both seen in Wine,
		# testgames/shots/adv-select)
		for i, item in enumerate(items):
			rh = heights[i]
			if not height or (cy + rh > y and cy < y + height):
				out.append((base + (-200 - i,), 'row', x, cy, x + width, cy + rh, box, style, u'', '', '', 0, i & 1 | (32 if w.selectable is False else 0), i == max(w.selected, 0) and w.selectable is not False, True, 0, None,
					-1, -1, -1, False, w.z, w.seq))
				out.append((base + (i,), 'cell', x, cy, x + width - room, cy + rh, box, style, item[0], '', '', 3, item[4] | (_CELL_WRAP if w.wrap and not w.rowHeight else 0),
					w.selected == i, True, 0, None, item[1], item[2], item[3], False, w.z, w.seq))
			cy += rh
		return
	if kind == 'multiline' and width > 0 and height > 0:
		# (in a box of its own: clipped there, and it scrolls when it is longer)
		# (a line ends 5 to 7 from the right edge, beside its bar 16 to 17: from where Wine's Civilopedia
		# breaks the lines of the pages of Standard Ethanol, SDI and Babylon; 6 and 17 taken)
		room = max(20, width - 2 * _EDIT_X - 2)
		w.extent = _textHeight(w.text, room, w.font) + 2 * _EDIT_Y
		if w.extent > height:
			room = max(20, width - _EDIT_X - _BAR - 1)
			w.extent = _textHeight(w.text, room, w.font) + 2 * _EDIT_Y
		_scrolls(w, x, y, x + width, y + height, s.id, _LIST_ROW, out)
		out.append((base + (-1,), kind, x + _EDIT_X, y + _EDIT_Y - w.offset, x + _EDIT_X + room, y + height,
			_clipTo(clip, (x, y, x + width, y + height)),
			w.style if w.style else w.pstyle, w.text, w.tex, w.tex2, w.font, w.flags, w.state, w.enabled, w.hittest, w.color, w.wt, w.d1, w.d2, w.opt,
			w.z, w.seq))
		return
	if kind == 'dropdown':
		_dropRects[(s.id, w.name)] = (x, y, x + width, y + height)
		text = w.items[w.selected][0] if w.items and 0 <= w.selected < len(w.items) else u''
		out.append((base + (-1,), 'dropdown', x, y, x + width, y + height, clip, w.style, text, '', '', w.font, _FONT_LEFT, False, w.enabled,
			w.hittest, None, w.wt, w.d1, w.d2, w.opt, w.z, w.seq))
		return
	if kind == 'line':
		# (drawn on its draw control, addLineGFC's: in its place among the others, under what came
		# after it; the foreign advisor's relations run under the leaders' buttons, as the original)
		x0, y0, x1, y1 = w.points
		owner = s.widgets.get(w.parent) if w.parent else None
		z, seq = (owner.z, owner.seq + w.seq * 1e-7) if owner is not None else (w.z, w.seq)
		# (through the middle of its pixels, its first and its last whole: the info screen's legend)
		length = max(1.0, ((x1 - x0) ** 2 + (y1 - y0) ** 2) ** 0.5)
		dx, dy = 0.5 * (x1 - x0) / length, 0.5 * (y1 - y0) / length
		out.append((base + (-1,), 'line', ox + x0 + 0.5 - dx, oy + y0 + 0.5 - dy, ox + x1 + 0.5 + dx, oy + y1 + 0.5 + dy, clip, '', u'', '', '', 0, 0, False, True, 4, w.color, -1, -1, -1, False,
			z, seq))
		return
	if kind == 'graph':
		version, layers = w.graph.drawn()
		out.append((base + (-1,), 'graph', x, y, x + width, y + height, clip, '', w.graph.labelX, '', '', 1, 0, False, True, w.hittest, None, w.wt, w.d1, w.d2, w.opt,
			w.z, w.seq, version, layers, w.graph.labelY))
		return
	if kind == 'slider':
		# (the theme's slider: its grip as far along it as its stop; it follows the mouse, sliderTo)
		_sliders[(s.id, w.name)] = (x, y, x + width, y + height)
		span = max(1, w.maximum - w.minimum)
		at = float(max(w.minimum, min(w.maximum, w.value)) - w.minimum) / span
		out.append((base + (-1,), 'slider', x, y, x + width, y + height, clip, 'drag' if w.fill == 'drag' else ('v ' if w.upright else 'h ') + w.fill, u'', '', '', 0, 0, False,
			w.enabled, w.hittest, None, w.wt, w.d1, w.d2, w.opt, w.z, w.seq, at, 0.0))
		return
	if kind == 'bar':
		start = 0.0
		for i, (pct, color) in enumerate(w.bars):
			# stacked: each bar starts where the one before ended, and its percentage is a share of what the ones before left
			# empty, not of the whole bar: BTS's CvMainInterface.py gives the second part as e.g. rate / (cost - progress),
			# and BUG's GP bar as fRate / fThreshold / (1 - fFirst)
			length = max(0.0, min(1.0, pct)) * max(0.0, 1.0 - start)
			out.append((base + (i,), 'bar', x, y, x + width, y + height, clip, w.style, u'', '', '', 0, 0, False, True, w.hittest, color,
				w.wt, w.d1, w.d2, w.opt, w.z, w.seq + i * 0.001, start, length, i == len(w.bars) - 1))
			start += length
		return
	color = w.color
	flags = w.flags
	if kind == 'text' and w.mode == 'rel':
		flags = (flags & ~(_FONT_CENTER | _FONT_RIGHT)) | _FONT_LEFT
	text, focused = u'*' * len(w.text) if kind == 'edit' and w.password else w.text, False
	if kind == 'edit' and _editFocus[0] == (s.id, w.name):
		text = text + u'|' # (the caret: typed into)
		focused = True
	title = _title(w)
	if title:
		# (a panel's title over its box, at its left, in the theme's normal font: the foreign
		# advisor's "Surplus Resources", its ACTIVE tab's leaders' names; measured in the original
		# at 11 right of the box's edge, the box 28 down)
		if _layout(w)[5]:
			ty = y + 1
			out.append((base + (-2,), 'label', x + 1, ty, x + 1 + _textWidth(text, 3), ty + 18, clip, '__title', text, '', '', 0, _FONT_LEFT,
				False, True, 0, None, -1, -1, -1, False, w.z, w.seq))
		else:
			out.append((base + (-2,), 'text', x + 10, y + 1, x + 10 + _textWidth(text, 3), y + 1 + 18, clip, '', text, '', '', 1, _FONT_LEFT,
				False, True, 0, None, -1, -1, -1, False, w.z, w.seq))
		text = u''
	owner = s.widgets.get(w.parent) if w.parent else None
	if not (kind == 'panel' and w.mode == 'rel' and owner is not None and owner.mode == 'flow'):
		# (a panel placed in a row of a list (attachPanelAt in an attachPanel's) isn't seen and
		# takes no clicks: the espionage advisor's leader names' panels, made after the leaders'
		# buttons, show nothing in the original, and the buttons are clicked)
		out.append((base + (-1,), kind, x, y + (title + _untitled(w) if kind == 'panel' else 0), x + width, y + height, clip, w.style if w.style else w.pstyle, text, w.tex, w.tex2, w.font, flags,
			w.state or focused or (kind == 'dropdown' and _drop[0] == (s.id, w.name)), w.enabled, w.hittest, color, w.wt, w.d1, w.d2, w.opt, w.z, w.seq) +
			((False, False, True) if w.hoverLight and kind in ('imagebutton', 'checkbox') else ()))
	if w.children:
		inner, left, top = clip, x, y
		scrolls = kind == 'panel' and w.scroll and width > 0 and height > 0
		view = (x, y, x + width, y + height)
		if scrolls and w.view:
			view = (x + w.inset, y + w.inset, x + width - w.inset, y + height + _SCROLL_PANEL_MORE - w.inset)
		if scrolls:
			inner, left, top = _clipTo(clip, view), x - w.hoffset, y - w.offset
		first = len(out)
		margins, head = _margins(s, w), title or _untitled(w)
		held = [cw for cw in [s.widgets.get(c) for c in w.children] if cw is not None and cw.shown and cw.mode == 'flow']
		if kind == 'panel' and w.vertical:
			# (the panels in a vertical panel's flow share what is left of its height, as the
			# original lays them out: the foreign advisor's GLANCE, ACTIVE and INFO rows fill it)
			for cw in held:
				cw.grow = 0
			grow = [cw for cw in held if cw.kind == 'panel' and not cw.h]
			if grow and height > 0:
				# (evenly, in whole pixels, what is over with the first)
				free = height - head - margins[1] - margins[3] - sum([_cell(cw, *_size(s, cw))[1] for cw in held])
				if free > 0:
					for cw in grow:
						cw.grow = free / len(grow)
					grow[0].grow += free % len(grow)
		# (a row as high as its panel, inside its margins)
		childFlow = [left + margins[0], top + head + margins[1], w.vertical, max(0, width - margins[0] - margins[2]), left + margins[0],
			0 if w.vertical else max(0, height - head - margins[1] - margins[3]), y + height - margins[3] if height else 0, '']
		if w.mode == 'flow':
			left, top = left + margins[0], top + head
		for c in w.children:
			cw = s.widgets.get(c)
			if cw is not None:
				_display_widget(s, cw, left + w.inset, top + w.inset, inner, childFlow, out)
		if scrolls:
			held = [i for i in out[first:] if i[1] != 'scrollbar']
			# (the margin below and right of what it holds only once that overflows: a strip of
			# buttons as big as its panel, the WorldBuilder's load/save one, has no scroll bars)
			extent = max([i[5] for i in held] + [childFlow[1]]) - top
			hextent = max([i[4] for i in held] + [left]) - left
			if w.view:
				# (what it holds and the bars inside its margin: the tech advisor's bar runs from 8 in to 8 in)
				high, wide = view[3] - view[1], view[2] - view[0]
				extent, hextent = extent - w.inset, hextent - w.inset
				if hextent > wide and w.sideways:
					high -= _BAR
				w.extent = extent + (_BAR if hextent > wide and w.sideways and extent > high else 0)
				w.hextent = hextent
				_scrolls(w, view[0], view[1], view[2], view[3], s.id, _LIST_ROW, out, w.sideways)
				return
			w.extent = extent + (w.below or 4) if extent > height else extent
			w.hextent = hextent + 4 if hextent > width else hextent
			_scrolls(w, x, y, x + width, y + height, s.id, _LIST_ROW, out, w.sideways)


def dump(path):
	"""Writes every widget of the shown screens (name, kind, place, style, art) to a file."""
	f = open(path, 'w')
	for item in display():
		f.write('%s\t%s\t%s\t(%d,%d)-(%d,%d)\tstyle=%s\ttex=%s\ttext=%s\twidget=%d,%d,%d%s\n' % (item[0][0], item[0][1], item[1], item[2], item[3], item[4],
			item[5], item[7], item[9], _text(item[8]).encode('utf-8')[:60], item[17], item[18], item[19],
			'\tpulse' if item[1] == 'imagebutton' and len(item) > 23 and item[23] else ''))
	f.close()


def display():
	"""The display list: what the shown screens draw, back to front.

	Each item: ((file id, widget name, part), kind, x0, y0, x1, y1, clip, style, text, texture,
	texture2, font, flags, state, enabled, hit test, colour, widget type, data1, data2, option,
	z, order[, bar start, bar percent][, a multi list's button: pulse]).
	"""
	for f in beforeDisplay:
		try:
			f()
		except Exception:
			import traceback
			traceback.print_exc()
	out = []
	del _areas[:]
	_dropRects.clear()
	_bars.clear()
	_sliders.clear()
	# (the main interface first, then the screens in the order they were shown: the newest on top)
	for s in sorted(_screens.values(), key=lambda s: (not s.main, s.shownAt, s.id)):
		if not (s.main or s.shown) or s.bgHidden:
			continue
		items = []
		# (a screen's widgets are placed from its own corner, setDimensions: the 1024x768 screens
		# centred on a larger one)
		ox, oy = _origin(s)
		for name in s.order:
			w = s.widgets.get(name)
			if w is not None:
				_display_widget(s, w, ox, oy, _screenClip(s), [ox, oy, True, 0, 0], items)
		# (a screen's own minimap, the military advisor's, the replay's: among its widgets, in the
		# order it was placed (_placeMinimap), from the screen's corner as they are; a panel made
		# after it that covers it whole hides it and takes its clicks: BUG's SIT-REP and STRATEGIC
		# ADVANTAGES tabs lay their panel over the DEPLOYMENT tab's map, which they leave)
		if s.minimap is not None and not s.main and s.mm is not None:
			l, t, r, b = s.minimap
			l, t, r, b = l + ox, t + oy, r + ox, b + oy
			if not any(i[1] == 'panel' and i[22] > s.mmSeq and i[21] <= 0.0 and i[7] not in ('', 'PANEL_STYLE_EMPTY') and
					i[2] <= l and i[3] <= t and i[4] >= r and i[5] >= b for i in items):
				items.append(((s.id, '__minimap', -1), 'minimap', l, t, r, b, None, '__screenmap', u'', '', '', 0, 0, False, True, 0, None,
					-1, -1, -1, False, 0.0, s.mmSeq))
		# farther first (GFC's z: smaller is nearer), then in the order they came
		items.sort(key=lambda i: (-i[21], i[22]))
		out.extend(items)
		# (the minimap over the main interface, under the screens shown over it)
		if s.minimap is not None and s.main and not _minimapHidden():
			l, t, r, b = s.minimap
			out.append(((s.id, '__minimap', -1), 'minimap', l, t, r, b, None, '', u'', '', '', 0, 0, False, True, 0, None, -1, -1, -1, False, 0, 0))
	_dropList(out)
	return out


def _dropList(out):
	"""The open pull down's list, over everything: under the pull down (over it where the
	screen ends first), as wide as its widest item, scrolling when it is long."""
	key = _drop[0]
	s = _screens.get(key[0]) if key else None
	w = s.get(key[1]) if s is not None else None
	r = _dropRects.get(key) if key else None
	if w is None or r is None or not w.items or not (s.main or s.shown):
		_drop[0] = None
		return
	n = len(w.items)
	below, above = _resolution[1] - r[3] - 2 * _DROP_EDGE - 1, r[1] - 2 * _DROP_EDGE - 1
	rows = min(n, _DROP_ROWS, max(1, max(below, above) // _DROP_ROW))
	bar = _DROP_BAR if n > rows else 0
	width = r[2] - r[0]
	for item in w.items:
		width = max(width, _textWidth(item[0], 3) + _DROP_ROOM + 2 * _DROP_EDGE + bar)
	height = rows * _DROP_ROW + 2 * _DROP_EDGE
	# (right under the pull down, measured in Wine on the World Builder's brush)
	y0 = r[3] if below >= rows * _DROP_ROW or below >= above else r[1] - 1 - height
	x0 = max(0, min(r[0], _resolution[0] - width))
	top = y0 + _DROP_EDGE
	box = (x0 + _DROP_EDGE, top, x0 + width - _DROP_EDGE, top + rows * _DROP_ROW)
	_drop[1] = max(0, min(_drop[1], (n - rows) * _DROP_ROW))
	if n > rows:
		_areas.append(box + (-1, '', _DROP_ROW, True, False))
	out.append(((s.id, '__droplist', -1), 'panel', x0, y0, x0 + width, y0 + height, None, '__droplist', u'', '', '', 0, 0, False, True, 0, None,
		-1, -1, -1, False, 0, 0))
	cy = top - _drop[1]
	for i, item in enumerate(w.items):
		if cy + _DROP_ROW > top and cy < box[3]:
			out.append(((s.id, w.name, i), 'option', box[0], cy, box[2] - bar, cy + _DROP_ROW, box, '__option', item[0], '', '', 3, _FONT_LEFT,
				i == w.selected, True, 0, None, -1, -1, -1, False, 0, 0))
		cy += _DROP_ROW
	if bar:
		# (its scroll bar, the combo box's own: inside the list on its right, as the original's)
		whole = n * _DROP_ROW
		out.append(((s.id, w.name, -4), 'scrollbar', box[2] - bar, top, box[2], box[3], None, '__combo', u'', '', '', 0, 0, False, True, 0,
			None, -1, -1, -1, False, 0, 0, float(_drop[1]) / whole, float(rows * _DROP_ROW) / whole))


_widths = {}    # (text, font) -> how wide it is


def _textWidth(text, font=-1):
	"""How wide a text is in a widget's font (FontTypes; -1 the theme's size 2), as the host draws it."""
	key = (text, font)
	width = _widths.get(key)
	if width is None:
		width = int(oc4host.ui_text_width(text, font))
		if not oc4host.ui_text_measured():
			return width
		if len(_widths) > 4000:
			_widths.clear()
		_widths[key] = width
	return width


def wheel(x, y, delta, shift=False):
	"""The mouse wheel over something that scrolls scrolls it, three rows a notch (sideways with
	Shift, or when it only scrolls so); whether it did."""
	for (x0, y0, x1, y1, fileId, name, step, down, across) in reversed(_areas):
		if x0 <= x < x1 and y0 <= y < y1:
			by = -int(delta * 3 * step / 120)
			if fileId < 0:
				# (the open pull down's list: kept within it when it is shown again)
				_drop[1] = max(0, _drop[1] + by)
				_changed()
				return True
			s = _screens.get(fileId)
			w = s.get(name) if s is not None else None
			if w is not None:
				if across and (shift or not down):
					_set(w, 'hoffset', max(0, min(w.hextent - (x1 - x0), w.hoffset + by * 2)))
				else:
					_set(w, 'offset', max(0, min(w.extent - (y1 - y0), w.offset + by)))
			return True
	return False


def scrollTo(fileId, name, part, x, y):
	"""A click on a scroll bar: what it scrolls is moved so that the bar's grip is under the mouse."""
	r = _bars.get((int(fileId), _str(name), int(part)))
	s = _screens.get(int(fileId))
	w = s.get(name) if s is not None else None
	if r is None or w is None:
		return
	if int(part) == -2:
		high = r[3] - r[1]
		at = float(y - r[1]) / max(1, high)
		_set(w, 'offset', int(max(0, min(w.extent - high, at * w.extent - high / 2))))
	else:
		wide = r[2] - r[0]
		at = float(x - r[0]) / max(1, wide)
		_set(w, 'hoffset', int(max(0, min(w.hextent - wide, at * w.hextent - wide / 2))))


def sliderTo(fileId, name, x, y):
	"""A slider pressed or dragged: set to the stop nearest the mouse (its grip, 14 long, kept
	within it, as drawn); the stop when that is another one, else None."""
	r = _sliders.get((int(fileId), _str(name)))
	s = _screens.get(int(fileId))
	w = s.get(name) if s is not None else None
	if r is None or w is None or not w.enabled:
		return None
	start, length, at = (r[1], r[3] - r[1], y) if w.upright else (r[0], r[2] - r[0], x)
	f = float(at - start - 7) / max(1, length - 14)
	stop = w.minimum + int(round(max(0.0, min(1.0, f)) * (w.maximum - w.minimum)))
	if stop == w.value:
		return None
	_set(w, 'value', stop)
	return stop


# A window's title bar moves it, its corner grip and its four edges resize it (seen in Wine on
# BUG's options window, its left, right and bottom edges and its grip, which goes down to about
# 166 x 110 there). The names: OC4Drag, the sides it moves (m all: the bar), the window's key.
_EDGE, _GRIP_W, _GRIP_H = 4, 32, 12

def windowDrags(screen, key, x, y, w, h, bar, smallest, call):
	"""A window's parts to drag, over it: `call` hears its new rectangle, and draws it again."""
	_windows[(screen._s.id, key)] = [(x, y, w, h), smallest, call]
	parts = [('m', x, y, w, bar)]
	if smallest is not None:
		parts += [('t', x, y, w, _EDGE), ('l', x, y, _EDGE, h), ('r', x + w - _EDGE, y, _EDGE, h), ('b', x, y + h - _EDGE, w, _EDGE),
			('rb', x + w - _GRIP_W, y + h - _GRIP_H, _GRIP_W, _GRIP_H)]
	for sides, px, py, pw, ph in parts:
		name = 'OC4Drag_%s_%s' % (sides, key)
		screen.addSlider(name, px, py, pw, ph, 0, 0, 1, own=True)
		screen.setSliderFill(name, 'drag')


def windowDrag(fileId, name, x, y, held):
	"""A window's bar or edge pressed (not held) or dragged to a place."""
	sides, key = _str(name).split('_', 2)[1:]
	window = _windows.get((int(fileId), key))
	if window is None:
		return
	if not held:
		_dragged[0] = (window[0], int(x), int(y))
		return
	if _dragged[0] is None:
		return
	(x0, y0, w, h), px, py = _dragged[0]
	dx, dy = int(x) - px, int(y) - py
	if sides == 'm':
		x0, y0 = x0 + dx, y0 + dy
	else:
		least = window[1]
		if 'r' in sides:
			w = max(least[0], w + dx)
		if 'b' in sides:
			h = max(least[1], h + dy)
		if 'l' in sides:
			dx = min(dx, w - least[0])
			x0, w = x0 + dx, w - dx
		if 't' in sides:
			dy = min(dy, h - least[1])
			y0, h = y0 + dy, h - dy
	if (x0, y0, w, h) != window[0]:
		window[0] = (x0, y0, w, h)
		window[2]((x0, y0, w, h))


def scrollBar(fileId, name, part, to, step):
	"""A scroll bar held: what it scrolls is put where its grip was dragged (`to`, how far along,
	as a part of all it holds), or moved a line (`step` -1 back, 1 on: its arrows) or a page (-2,
	2: its shaft). Part -4 is the open pull down list's bar; any other closes that list."""
	fileId, name, part, to, step = int(fileId), _str(name), int(part), float(to), int(step)
	if part == -4:
		s = _screens.get(fileId)
		w = s.get(name) if s is not None else None
		r = [a for a in _areas if a[4] == -1]
		if w is None or _drop[0] != (fileId, name) or not r:
			return
		shown = r[0][3] - r[0][1]
		whole = len(w.items) * _DROP_ROW
		at = to * whole if to >= 0 else _drop[1] + (_DROP_ROW if abs(step) == 1 else shown) * (1 if step > 0 else -1)
		_drop[1] = int(max(0, min(whole - shown, round(at))))
		_changed()
		return
	closeDropdown()
	r = _bars.get((fileId, name, part))
	s = _screens.get(fileId)
	w = s.get(name) if s is not None else None
	if r is None or w is None:
		return
	if part == -2:
		key, shown, whole = 'offset', r[3] - r[1] - w.below, w.extent - w.below
	else:
		key, shown, whole = 'hoffset', r[2] - r[0], w.hextent
	if to >= 0:
		at = to * whole
	else:
		at = getattr(w, key) + (r[4] if abs(step) == 1 else shown) * (1 if step > 0 else -1)
	_set(w, key, int(max(0, min(whole - shown, round(at)))))


def openDropdown(fileId, name):
	"""A click on a pull down opens its list, or closes it when it is open."""
	key = (int(fileId), _str(name))
	_drop[0], _drop[1] = (None if _drop[0] == key else key), 0
	_changed()


def _focusedEdit():
	if _editFocus[0] is None:
		return None
	s = _screens.get(_editFocus[0][0])
	w = s.get(_editFocus[0][1]) if s is not None else None
	return w if w is not None and w.kind == 'edit' and w.enabled and s.shown else None


def focusEdit(fileId, name):
	"""A click on an edit box: the keys type into it (on anything else: into none)."""
	s = _screens.get(int(fileId))
	w = s.get(_str(name)) if s is not None else None
	key = (int(fileId), _str(name)) if w is not None and w.kind == 'edit' and w.enabled else None
	if key != _editFocus[0]:
		_editFocus[0] = key
		_changed()


def editFocused():
	"""Whether an edit box takes the keys."""
	return _focusedEdit() is not None


def typeIntoEdit(text):
	"""Typed while an edit box has the keys: characters go in, Backspace takes the last out,
	Enter or Esc ends the typing."""
	w = _focusedEdit()
	if w is None:
		_editFocus[0] = None
		return
	value = w.text
	for c in _text(text):
		if c == u'\b':
			value = value[:-1]
		elif c == u'\r' and w.name == 'TurnLogChatEdit':
			# (the Event Log's chat box: Return says the line, the box empty and still typed into, as
			# Wine's: testgames/shots/chatsend)
			_set(w, 'text', u'')
			_changed()
			try:
				import oc4turnlog
				oc4turnlog.send(value)
			except Exception:
				import traceback
				traceback.print_exc()
			return
		elif c in (u'\r', u'\x1b'):
			_editFocus[0] = None
			if c == u'\r' and w.name.startswith('OC4WB'):
				# (the World Builder's edit window: Enter tells the script, as the original's)
				_set(w, 'text', value)
				try:
					import oc4wb
					oc4wb.editDone(w.name, value)
				except Exception:
					import traceback
					traceback.print_exc()
				return
			break # (the rest of the keys are not the edit box's)
		elif c >= u' ' and (w.allowed is None or c in w.allowed) and (not w.maxChars or len(value) < w.maxChars):
			value += c
	_set(w, 'text', value)
	_changed()
	for f in editTyped:
		try:
			f(w)
		except Exception:
			import traceback
			traceback.print_exc()


def closeDropdown():
	"""Closes the open pull down's list; whether one was open."""
	if _drop[0] is None:
		return False
	_drop[0] = None
	_changed()
	return True


def chooseOption(fileId, name, index):
	"""An item of the open pull down's list chosen: the pull down shows it; whether there is one."""
	_drop[0] = None
	_changed()
	s = _screens.get(int(fileId))
	w = s.get(name) if s is not None else None
	if w is None or not w.items or not 0 <= int(index) < len(w.items):
		return False
	w.selected = int(index)
	return True


_number = __import__('re').compile(r'^\s*([-+]?[0-9][0-9,]*(\.[0-9]+)?)')
_markup = __import__('re').compile(r'<[^>]*>')


def _sortKey(cell):
	"""How a table's cell sorts: numbers by their value, before texts in their letters' order;
	an empty cell last."""
	if not cell:
		return (2, 0, u'')
	text = _markup.sub(u'', _text(cell[0])).strip()
	m = _number.match(text)
	if m:
		try:
			return (0, float(m.group(1).replace(u',', u'')), text.lower())
		except ValueError:
			pass
	return (1, 0, text.lower())


def sortBy(fileId, name, part):
	"""A click on a sorting table's header: its rows by that column, the other way round when
	they already were."""
	s = _screens.get(int(fileId))
	w = s.get(name) if s is not None else None
	if w is None or w.sort is None or int(part) > -100:
		return
	column = -100 - int(part)
	w.sort = (column, not w.sort[1]) if w.sort[0] == column else (column, False)
	# (the rows themselves change places, so the scripts' row numbers are the places shown; what is
	# selected stays by its place, and the current row goes along with its cells and is selected
	# there too: the original's, from its own isRowSelected and getTableText in Wine)
	order = range(len(w.rows))
	order.sort(key=lambda ri: _sortKey(w.rows[ri].get(column)), reverse=w.sort[1])
	w.rows = [w.rows[ri] for ri in order]
	if w.cells:
		w.cells = dict(((order.index(ri), ci), name) for (ri, ci), name in w.cells.items() if ri < len(order))
	if w.selectable and order:
		w.selected = order.index(min(max(w.selected, 0), len(order) - 1))
		w.picked = frozenset(w.picked | set([w.selected]))
	_changed()


def rowClicked(fileId, name, part, shift, ctrl):
	"""A click on a row of a table or a list box selects it (a table's: Ctrl adds or takes it; Shift,
	with or without Ctrl, gives the rows from the current one to it the current one's state, the
	others staying as they are: seen in Wine, testgames/shots/adv-select); the (row, column) the
	script hears of, or None."""
	s = _screens.get(int(fileId))
	w = s.get(name) if s is not None else None
	if w is None:
		return None
	part = int(part)
	if w.kind == 'table':
		row, column = part >> 8, part & 0xFF
		current = max(w.selected, 0)
		if shift:
			between = set(range(min(row, current), max(row, current) + 1))
			picked = w.picked | between if current in w.picked else w.picked - between
		elif ctrl:
			picked = w.picked ^ set([row])
		else:
			picked = set([row])
		w.selected = row
		_set(w, 'picked', frozenset(picked))
		return (row, column)
	if w.kind == 'listbox':
		_set(w, 'selected', part)
		return (part, 0)
	return None


def helpArea():
	"""(x, y, width, min width, expand right, expand down, framed) of the main interface's help, or None."""
	for s in _screens.values():
		if s.main and s.helpArea is not None:
			return s.helpArea
	return None


def tooltipPlace(fileId, name, x0, y0, x1, y1, mx, my, width):
	"""Where a widget's help goes when it is a tooltip, as the original's, or None (the help area, or
	beside a screen's widget): (x, y, max width, expand right, expand down, larger letters).
	A help text the script gave the control (addTableControlGFCWithHelp: BUG's espionage missions),
	a talk's trade lists and the World Builder's tool windows (oc4wb's OC4WB... widgets) come up
	under the mouse, its edge 49 px straight
	below where the mouse came to the widget (the tooltip's skin begins 1 px left and 2 over it), in the theme's normal letters (size 3) and not
	wrapped. The World Builder's buttons (the main interface and its help area are hidden there)
	have a small box beside them, on the side away from the screen's edge (the top right ones': 3 px
	left, 1 down, as drawn). Measured in Wine (BtS 3.19, BUG + BULL, 1600x900: testgames/shots/wine-adv-select/hv2,
	wine-diplo-trade/w03-w05, x04, wine-wb/hv-*; the mouse tool comes to a point from 6 px left
	and 3 above it, where the box then stays). The 49 px are from the game on Windows 11
	(testgames/shots/pn50-text2: two palettes, two trade items); Wine has 33."""
	s = _screens.get(fileId)
	w = s.get(name) if s is not None else None
	name = _str(name)
	if name in ('DiploTheirItems', 'DiploOurItems') or name.startswith('OC4WB') or (w is not None and w.help and w.kind in ('table', 'listbox', 'panel')):
		return (mx - 1, my + 47, 1600, True, True, True)
	if name.startswith('OptW'):
		# (an options window's box: the same, wrapped at Civ4Theme_ToolTip.thm's MaxWidth of 500;
		# seen on Windows 11, testgames/shots/pn50-tips)
		return (mx - 1, my + 47, 500, True, True, True)
	try:
		if not oc4host.ui_world_builder():
			return None
	except Exception:
		return None
	if (x0 + x1) / 2.0 > width / 2.0:
		return (x0 - 2, y0, 400, False, True, False)
	return (x1 + 2, y0, 400, True, True, False)


def widgetText(fileId, name, widget=-1, data1=-1, data2=-1, option=False):
	"""A widget's help: the help text the script gave it, else, for a widget type the game core
	has no help for (the World Builder's buttons), hostWidgetHelp's."""
	s = _screens.get(fileId)
	w = s.get(name) if s is not None else None
	text = w.help if w is not None else u''
	if not text and w is not None and getattr(w, 'helpWidget', None):
		# (the game core's help for another widget type than the widget's: the World Builder's
		# palette, its items a unit's, a building's, ... help)
		try:
			text = oc4host.widget_help(*w.helpWidget)
		except Exception:
			import traceback
			traceback.print_exc()
	if not text and widget >= 0:
		text = hostWidgetHelp(widget, data1, data2, option)
	return text


def hostWidgetHelp(widget, data1, data2, option=False):
	"""What the original shows for a widget the game core has no help for: the World Builder's
	own buttons (oc4wb, as seen in the running original under Wine), else the scripts' CvGameInterface.getWidgetHelp (BUG
	answers its own widget types there: the great people bar, the options button, its advisors')."""
	text = u''
	try:
		import oc4wb
		text = oc4wb.widgetHelp(widget, data1, data2)
		if not text:
			import CvGameInterface
			text = CvGameInterface.getWidgetHelp((int(widget), int(data1), int(data2), bool(option))) or u''
	except Exception:
		import traceback
		traceback.print_exc()
	return text


def toggle(fileId, name):
	"""A click on a checkbox turns it."""
	s = _screens.get(fileId)
	w = s.get(name) if s is not None else None
	if w is not None and w.kind == 'checkbox':
		w.state = not w.state
		_changed()


def labelsFor():
	"""The host: the texts that stand for a check box (setLabelFor), as ((file id, text's name), box's name)."""
	return [((s.id, w.name), w.labelFor) for s in _screens.values() if s.main or s.shown
		for w in s.widgets.values() if w.labelFor and w.shown]


def isChecked(fileId, name):
	"""The host: whether a checkbox is on (before the click on it turns it)."""
	s = _screens.get(fileId)
	w = s.get(name) if s is not None else None
	return bool(w is not None and w.kind == 'checkbox' and w.state)


def closeOnEscape(fileId):
	s = _screens.get(fileId)
	return s is not None and s.shown and not s.main and s.closeOnEscape


def _closeOthers(s):
	"""A screen of its own shown: the ones up before it close, as the original's do (seen in Wine,
	BUG + BULL: F5 over the Domestic Advisor leaves the Military Advisor alone up; F9 over Victory,
	F3 over Info, F4 over Religion, F2 over the Sevopedia the same). Not the main interface, nor a
	screen that lets the map's input through (the World Builder, BUG's dot map), nor the engine's
	talk (an advisor opened from an AI's talk goes over it, and the talk is there as it was when
	the advisor's EXIT closes it), nor a screen of a lower group than the new one's: the
	Civilopedia's (setScreenGroup 1) opens over the tech advisor, and Esc closes it back to it."""
	if s.main or s.id == _DIPLO or s.passInput:
		return
	for o in list(_screens.values()):
		if o is s or not o.shown or o.main or o.under or o.id == _DIPLO or o.passInput or o.group < s.group:
			continue
		hide(o.id)
		try:
			import CvScreensInterface
			CvScreensInterface.onClose((o.id,))
		except Exception:
			import traceback
			traceback.print_exc()


def topScreen():
	"""The shown screen on top (the newest shown, the main interface not counted): its file id,
	-1 none."""
	up = [s for s in _screens.values() if s.shown and not s.main]
	return max(up, key=lambda s: s.shownAt).id if up else -1


def escapeTop():
	"""The host: Esc (no talk up). The newest screen up that closes so closes (the Civilopedia over
	an advisor first); false if none does."""
	up = sorted([s for s in _screens.values() if s.shown and not s.main], key=lambda s: -s.shownAt)
	for s in up:
		if s.id == _DIPLO:
			return False
		if s.closeOnEscape:
			hide(s.id)
			import CvScreensInterface
			CvScreensInterface.onClose((s.id,))
			return True
	return False


def reset(fileId):
	"""Forgets a screen's widgets (before it is laid out again for another resolution)."""
	s = _screens.get(int(fileId))
	if s is not None:
		s.widgets, s.order, s.hideLists = {}, [], {}
		s.minimap, s.helpArea, s.endTurn = None, None, None
		_changed()


def hide(fileId):
	s = _screens.get(fileId)
	if s is not None and s.shown:
		s.shown = False
		_forget(s)
		_changed()
		_screenMusic(s, False)
		s.worldOff = False
		s.bgHidden = False
		_worldSounds()


def _worldSounds():
	"""The map's sounds (its soundscape and the sounds on it) off while a screen that asked so
	(enableWorldSounds(False)) is up, on again when none is: the original is silent under a
	religion's or a wonder's movie (seen in Wine, fm-rl01-confucianism: after the movie's sound
	nothing is heard until it closes)."""
	off = False
	for s in _screens.values():
		if s.shown and s.worldOff:
			off = True
	oc4host.world_sounds(not off)


def _screenMusic(s, shown):
	"""A screen with music of its own: the Dawn of Man plays our leader's diplomacy music (its
	peace theme for the era we are in, after its intro), as the original does, until it closes."""
	if s.name != 'CvDawnOfMan':
		return
	if not shown:
		oc4host.audio_talk_music(-1, -1)
		return
	try:
		gc = _cpe.CyGlobalContext()
		us = gc.getPlayer(_cpe.CyGame().getActivePlayer())
		leader = gc.getLeaderHeadInfo(us.getLeaderType())
		era = us.getCurrentEra()
		oc4host.audio_talk_music(leader.getDiploPeaceIntroMusicScriptIds(era), leader.getDiploPeaceMusicScriptIds(era))
	except Exception:
		# (the screen still shows; the error is printed, not hidden)
		import traceback
		traceback.print_exc()


def _forget(s):
	"""A screen closed (not the main interface): its widgets go with it, so that the next one
	shown under its id (another wonder's movie) starts empty rather than over the last."""
	if not s.main:
		s.widgets, s.order, s.hideLists = {}, [], {}
		s.minimap, s.helpArea, s.endTurn = None, None, None


def holdsInput():
	"""The host: whether a screen of its own is up that keeps the map's input (showScreen without
	bPassInput: a new tech's splash, an advisor): the map takes no clicks and the units no keys."""
	for s in _screens.values():
		if s.shown and not s.main and s.id != _DIPLO and not s.passInput:
			return True
	return False

def holdsMessages():
	"""The host: whether such a screen is up that new messages wait for too: not the Event Log's
	window, over which they come and go as ever (seen in Wine, wine-films/fm-ev01-eventlog)."""
	import oc4turnlog
	for s in _screens.values():
		if s.shown and not s.main and s.id not in (_DIPLO, oc4turnlog.TURN_LOG) and not s.passInput:
			return True
	return False

def spaceshipScreenUp():
	"""The host: whether the spaceship screen (the scripts' SPACE_SHIP_SCREEN) is shown."""
	try:
		import CvScreenEnums
		s = _screens.get(CvScreenEnums.SPACE_SHIP_SCREEN)
	except Exception:
		return False
	return bool(s and s.shown)


def endGame():
	"""The game is over (back to the main menu, another game in the same window): every screen it
	had up goes, the main interface too, with their widgets; the next game shows its own."""
	for s in list(_screens.values()):
		if s.shown:
			s.shown = False
			_screenMusic(s, False)
		s.worldOff = False
		s.widgets, s.order, s.hideLists = {}, [], {}
		s.minimap, s.mm, s.helpArea, s.endTurn = None, None, None, None
	_worldSounds()
	_drop[0], _drop[1] = None, 0
	_editFocus[0] = None
	_citySelection[0] = ()
	del _areas[:]
	_bars.clear()
	_dropRects.clear()
	_heads.clear()
	_spaceship.update({'project': -1, 'zoom': None, 'appear': set(), 'launched': False})
	_changed()


def onlyTurnLog():
	"""The host: whether the Event Log's window is up and no other screen of its own."""
	import oc4turnlog
	up = [s.id for s in _screens.values() if s.shown and not s.main and s.id != _DIPLO]
	return up == [oc4turnlog.TURN_LOG]


def modalUp():
	"""The host: whether a screen of its own is up over the map (an advisor, a wonder's movie). Not the
	debug mode's windows (oc4debug): the flag by the minimap stays beside them in the original."""
	import oc4options
	for s in _screens.values():
		if s.shown and not s.main and s.id != _DIPLO and not (s.id == oc4options.OPTIONS and s.passInput):
			return True
	return False


# -------------------------------------------------------------------- CyInterface

class CyAudioGame(object):
	"""The game's sounds by script: what plays is the engine's (nothing in a scripted run)."""

	def __getattr__(self, name):
		if name.startswith('__'):
			raise AttributeError(name)
		return lambda *args, **kwargs: 0

	def Play2DSound(self, szSound, *args):
		oc4host.audio_play(str(szSound))
		return 0

	def Play2DSoundWithId(self, iScriptId, *args):
		oc4host.audio_play_id(_int(iScriptId), 1)
		return 0

	def Play3DSound(self, szSound, *args):
		oc4host.audio_play(str(szSound))
		return 0

	def Play3DSoundWithId(self, iScriptId, *args):
		oc4host.audio_play_id(_int(iScriptId), 2)
		return 0


class CyInterface(object):
	"""The interface's state the scripts read: the host's (selection, dirty bits, city screen)."""

	def getMousePos(self): return _Point(_mouse[0], _mouse[1])

	def __getattr__(self, name):
		if name.startswith('__'):
			raise AttributeError(name)
		_log('CyInterface.' + name)
		return lambda *args, **kwargs: 0

	def isDirty(self, eDirty): return oc4host.ui_is_dirty(int(eDirty))
	def setDirty(self, eDirty, bDirty): oc4host.ui_set_dirty(int(eDirty), bool(bDirty))
	def makeInterfaceDirty(self): oc4host.ui_make_dirty()
	def getShowInterface(self): return _cpe.InterfaceVisibility(oc4host.ui_show_interface())
	def setShowInterface(self, eVisibility): oc4host.ui_set_show_interface(int(eVisibility))
	def isCityScreenUp(self): return oc4host.ui_city_screen_up()
	def isCitySelection(self): return oc4host.ui_city_selection()
	def isOneCitySelected(self): return oc4host.ui_city_selection()
	def isScreenUp(self, iEnumVal):
		s = _screens.get(int(iEnumVal))
		return bool(s and s.shown)

	def getHeadSelectedCity(self):
		owner, cid = oc4host.ui_head_city()
		if owner < 0:
			return None
		return _cpe.CyGlobalContext().getPlayer(owner).getCity(cid)

	def selectCity(self, pCity, bTestProduction=False):
		if pCity is None or pCity.isNone():
			oc4host.ui_clear_cities()
		else:
			oc4host.ui_select_city(pCity.getOwner(), pCity.getID(), bool(bTestProduction))

	def addSelectedCity(self, pCity, bToggle=False):
		if pCity is not None and not pCity.isNone():
			oc4host.ui_add_city(pCity.getOwner(), pCity.getID(), bool(bToggle))

	def clearSelectedCities(self): oc4host.ui_clear_cities()

	def isCitySelected(self, pCity):
		return pCity is not None and not pCity.isNone() and oc4host.ui_city_selected(pCity.getOwner(), pCity.getID())

	def getHeadSelectedUnit(self):
		owner, uid = oc4host.ui_head_unit()
		if owner < 0:
			return None
		return _cpe.CyGlobalContext().getPlayer(owner).getUnit(uid)

	def getSelectionUnit(self, iIndex=0):
		owner, uid = oc4host.ui_selection_unit(int(iIndex))
		if owner < 0:
			return None
		return _cpe.CyGlobalContext().getPlayer(owner).getUnit(uid)

	def getLengthSelectionList(self): return oc4host.ui_selection_length()
	def mirrorsSelectionGroup(self): return oc4host.ui_mirrors_selection_group()

	def getSelectionPlot(self):
		x, y = oc4host.ui_selection_plot()
		if x < 0:
			return None
		return _cpe.CyMap().plot(x, y)

	def selectUnit(self, pUnit, bClear, bToggle, bSound=False):
		oc4host.ui_select_unit(pUnit.getOwner(), pUnit.getID(), bool(bClear), bool(bToggle))

	def selectGroup(self, pUnit, bShift, bCtrl, bAlt):
		oc4host.ui_select_group(pUnit.getOwner(), pUnit.getID(), bool(bShift), bool(bCtrl), bool(bAlt))

	def clearSelectionList(self): oc4host.ui_clear_selection()

	def insertIntoSelectionList(self, pUnit, bClear, bToggle, bGroup, bSound=False):
		oc4host.ui_insert_selection(pUnit.getOwner(), pUnit.getID(), bool(bClear), bool(bToggle), bool(bGroup))

	def getInterfaceMode(self): return _cpe.InterfaceModeTypes(oc4host.ui_interface_mode())
	def setInterfaceMode(self, eMode): oc4host.ui_set_interface_mode(int(eMode))
	def canHandleAction(self, iAction, bTestVisible=False): return oc4host.ui_can_handle_action(int(iAction), bool(bTestVisible))
	def getActionsToShow(self): return tuple(oc4host.ui_actions_to_show())
	def shouldShowAction(self, iAction): return oc4host.ui_can_handle_action(int(iAction), True)
	def canCreateGroup(self): return oc4host.ui_can_create_group()
	def canDeleteGroup(self): return oc4host.ui_can_delete_group()
	def canSelectHeadUnit(self): return oc4host.ui_head_unit()[0] >= 0

	# the head selected city's production queue
	def getNumOrdersQueued(self): return oc4host.ui_orders()
	def getOrderNodeType(self, iNode): return _cpe.OrderTypes(oc4host.ui_order(int(iNode))[0])
	def getOrderNodeData1(self, iNode): return oc4host.ui_order(int(iNode))[1]
	def getOrderNodeData2(self, iNode): return oc4host.ui_order(int(iNode))[2]
	def getOrderNodeSave(self, iNode): return oc4host.ui_order(int(iNode))[3]

	# the units on the selection's plot (the plot list along the bottom)
	def cacheInterfacePlotUnits(self, pPlot):
		self.__class__._plotUnits = []
		if pPlot is None or pPlot.isNone():
			return
		team = _cpe.CyGame().getActiveTeam()
		for i in range(pPlot.getNumUnits()):
			u = pPlot.getUnit(i)
			if not u.isNone() and not u.isInvisible(team, False):
				self.__class__._plotUnits.append(u)

	def getNumCachedInterfacePlotUnits(self): return len(getattr(self.__class__, '_plotUnits', []))

	def getCachedInterfacePlotUnit(self, iIndex):
		units = getattr(self.__class__, '_plotUnits', [])
		return units[iIndex] if 0 <= iIndex < len(units) else None

	def getNumVisibleUnits(self):
		plot = self.getSelectionPlot()
		if plot is None or plot.isNone():
			return 0
		team = _cpe.CyGame().getActiveTeam()
		return len([i for i in range(plot.getNumUnits()) if not plot.getUnit(i).isInvisible(team, False)])

	def getInterfacePlotUnit(self, pPlot, iIndex):
		"""The plot's iIndex-th unit of those the player sees, None after the last (Afterworld's, Charlemagne's and Defense's plot list goes by it)."""
		if pPlot is None or pPlot.isNone():
			return None
		team = _cpe.CyGame().getActiveTeam()
		for i in range(pPlot.getNumUnits()):
			u = pPlot.getUnit(i)
			if not u.isNone() and not u.isInvisible(team, False):
				if iIndex == 0:
					return u
				iIndex -= 1
		return None

	def getPlotListColumn(self): return oc4host.ui_plot_list_column()

	# The plot list's rows fill from the bottom: the buttons before the first one used (the
	# host's, which the DLL's clicks on it go by).
	def getPlotListOffset(self): return oc4host.ui_plot_list_offset()

	def getCityTabSelectionRow(self): return oc4host.ui_city_tab()
	def setCityTabSelectionRow(self, eIndex): oc4host.ui_set_city_tab(int(eIndex))

	def getHelpString(self): return oc4host.ui_help_string()
	# (the original measures untagged text at the size setText draws it, whatever its FontTypes:
	# the theme's size 3, as <font=3>; Wine's "The Apostolic Palace" is 139, its <font=2> 121)
	def determineWidth(self, szBuffer): return _textWidth(_text(szBuffer), 3)

	def getEndTurnState(self): return _cpe.EndTurnButtonStates(oc4host.ui_end_turn_state())
	def shouldDisplayEndTurn(self): return oc4host.ui_end_turn_message()
	# (the original hides the button while the other civilizations move)
	# (watching the AI it stays, and plays one turn: oc4watch)
	def shouldDisplayEndTurnButton(self): return oc4host.ui_turn_active() or (oc4host.watch_state()[0] and oc4host.referee_state() is None)
	def shouldDisplayWaitingOthers(self): return not oc4host.ui_turn_active() and not oc4host.watch_state()[0] # (watching the AI: nobody waits)
	def shouldDisplayWaitingYou(self): return netWaitsForMe[0]
	def shouldDisplayReturn(self): return False
	def shouldDisplayFlag(self): return oc4host.ui_display_flag() and not self.isFocused()
	def shouldDisplayUnitModel(self): return oc4host.ui_display_unit_model() and oc4host.ui_head_unit()[0] >= 0 and not oc4host.ui_city_screen_up()
	def shouldShowSelectionButtons(self): return True
	def shouldShowResearchButtons(self): return oc4host.ui_should_show_research()
	def shouldShowChangeResearchButton(self): return False
	def shouldShowYieldVisibleButton(self): return False
	def shouldFlash(self, iPlayer): return False
	def isFlashingPlayer(self, iPlayer): return False
	def isFlashing(self): return False
	def checkFlashUpdate(self): return False
	def checkFlashReset(self, ePlayer): pass

	def isScoresVisible(self): return bool(oc4host.map_toggles()[3])
	def isScoresMinimized(self): return False
	def toggleScoresMinimized(self): pass
	def toggleScoresVisible(self): _setToggle(3)
	def isOOSVisible(self): return False
	def isNetStatsVisible(self): return False
	def isYieldVisibleMode(self): return bool(oc4host.map_toggles()[2])
	def toggleYieldVisibleMode(self): _setToggle(2)
	def toggleBareMapMode(self): _setToggle(1)
	def isFocused(self): return oc4host.ui_focused()
	def isFocusedWidget(self): return False
	def isInAdvancedStart(self): return bool(oc4host.ui_in_advanced_start())
	def isInMainMenu(self): return False
	def isUnitFocus(self): return False
	def isLeftMouseDown(self): return bool(oc4host.ui_mouse_buttons()[0])
	def isRightMouseDown(self): return bool(oc4host.ui_mouse_buttons()[1])
	def getMouseOverPlot(self):
		x, y = oc4host.ui_mouse_plot()
		return _cpe.CyMap().plot(x, y)
	def countEntities(self, iI): return 0
	def noTechSplash(self): return oc4host.ui_no_tech_splash()
	def shiftKey(self): return oc4host.ui_key(0)
	def ctrlKey(self): return oc4host.ui_key(1)
	def altKey(self): return oc4host.ui_key(2)
	def lookAtCityOffset(self, iCity): oc4host.ui_look_at_city(int(iCity))
	def lookAtCityBuilding(self, iCity, iBuilding):
		oc4host.ui_look_at_city_building(int(iCity))
		# (and a beam of light over the city, as the original shows it: seen in Wine, this call
		# alone puts a bright column over the city that fades by 0.9 s, as EFFECT_CREATION_BIG_FAST
		# does played there by itself (wine-films/rl-beam2/fm-rlfx-apart-hold50, at 2.2 s and at
		# 26.2 s); the religion movie's (wine-films/fm-rl01-confucianism-hold36, 7.6 to 8.4 s).
		# Which effect the original plays is inferred from those films, not documented)
		try:
			gc = _cpe.CyGlobalContext()
			city = gc.getPlayer(gc.getGame().getActivePlayer()).getCity(int(iCity))
			effect = gc.getInfoTypeForString('EFFECT_CREATION_BIG_FAST')
			if not city.isNone() and effect >= 0:
				CyEngine().triggerEffect(effect, city.plot().getPoint(), 0.0)
		except Exception:
			import traceback
			traceback.print_exc()

	def addMessage(self, iPlayer, bForce, iLength, szString, szSound='', eType=0, szIcon='', eFlashColor=-1, iFlashX=-1, iFlashY=-1,
			bShowOffScreenArrows=False, bShowOnScreenArrows=False):
		oc4host.ui_add_message(_int(iPlayer), bool(bForce), _int(iLength), _text(szString), _str(szSound), _int(eType, 0), _str(szIcon),
			_int(eFlashColor), _int(iFlashX), _int(iFlashY), bool(bShowOffScreenArrows), bool(bShowOnScreenArrows))

	def addImmediateMessage(self, szString, szSound=''):
		oc4host.ui_add_message(-1, True, -1, _text(szString), _str(szSound), int(_cpe.InterfaceMessageTypes.MESSAGE_TYPE_DISPLAY_ONLY), '', -1, -1, -1,
			False, False)

	def addCombatMessage(self, iPlayer, szString):
		oc4host.ui_add_combat_message(_int(iPlayer), _text(szString))
	def addQuestMessage(self, *args): pass
	def playGeneralSound(self, szSound, *args): oc4host.audio_play(str(szSound))
	def playAdvisorSound(self, szSound, *args): oc4host.audio_play(str(szSound))
	def playGeneralSoundByID(self, iScriptId, *args): oc4host.audio_play_id(_int(iScriptId), 1)

	def playGeneralSoundAtPlot(self, szSound, pPlot, *args):
		if pPlot is None or pPlot.isNone():
			oc4host.audio_play(str(szSound))
		else:
			oc4host.audio_play_at(str(szSound), pPlot.getX(), pPlot.getY())
	def stopAdvisorSound(self): pass
	def stop2DSound(self): pass
	def DoSoundtrack(self, *args): return True
	def setSoundSelectionReady(self, *args): pass
	def setBusy(self, *args): pass
	def setPausedPopups(self, *args): pass
	def setWorldBuilder(self, bOn): oc4host.ui_set_world_builder(bool(bOn))
	def exitingToMainMenu(self, *args): pass
	def doPing(self, *args): pass
	def startTimer(self): pass
	def endTimer(self, *args): pass


def _globeUp():
	try:
		return bool(oc4host.globe_up())
	except Exception:
		return False


class _GlobeLayer(object):
	"""CyGlobeLayer: one of the game core's layers (CvGlobeLayerData)."""

	def __init__(self, index, data):
		self._i = index
		self._type, self._name, self._help, self._style, self._options, self._globe = data

	def getName(self): return self._name
	def getButtonHelpTag(self): return self._help
	def getButtonStyle(self): return self._style
	def getNumOptions(self): return self._options
	def isGlobeviewRequired(self): return self._globe
	def getType(self): return self._type
	def getID(self): return self._i
	def getOptionName(self, iOption):
		try:
			return oc4host.globe_option_name(self._type, _int(iOption))
		except Exception:
			return u''
	def getCurrentOption(self):
		try:
			layer, option = oc4host.globe_layer()
			return option if layer == self._i else 0
		except Exception:
			return 0


class CyGlobeLayerManager(object):
	"""The globe view's layers, as the game core lists them, and the one shown."""

	def __getattr__(self, name):
		if name.startswith('__'):
			raise AttributeError(name)
		_log('CyGlobeLayerManager.' + name)
		return lambda *args, **kwargs: 0

	def _layers(self):
		try:
			return oc4host.globe_layers()
		except Exception:
			return []
	def getNumLayers(self): return len(self._layers())
	def getLayer(self, i):
		layers = self._layers()
		i = _int(i)
		return _GlobeLayer(i, layers[i]) if 0 <= i < len(layers) else None
	def getCurrentLayerID(self):
		try:
			return oc4host.globe_layer()[0]
		except Exception:
			return -1
	def getCurrentLayer(self):
		return self.getLayer(self.getCurrentLayerID())
	def getCurrentLayerName(self):
		layer = self.getCurrentLayer()
		return layer.getName() if layer is not None else ''
	def getLayerID(self, name):
		for i, l in enumerate(self._layers()):
			if l[1] == _str(name):
				return i
		return -1
	def isGlobeviewUp(self): return _globeUp()


_engineFlags = {'billboards': True, 'flags': True, 'cursor': True}


class CyEngine(object):
	"""The map's engine as the scripts see it: no globe view, the display toggles they set
	(kept, not yet drawn), the plots they colour and the signs they place still to come."""

	def __getattr__(self, name):
		if name.startswith('__'):
			raise AttributeError(name)
		_log('CyEngine.' + name)
		return lambda *args, **kwargs: 0

	def isGlobeviewUp(self): return _globeUp()
	# an effect set off at a point (CyPlot.getPoint): the window shows it
	def triggerEffect(self, iEffect, point, fRotation=0.0):
		try:
			oc4host.engine_effect(_int(iEffect), float(point.x), float(point.y), float(point.z), float(fRotation))
		except AttributeError:
			pass
	def setDirty(self, *args): pass
	def getCityBillboardVisibility(self): return _engineFlags['billboards']
	def setCityBillboardVisibility(self, b): _engineFlags['billboards'] = bool(b)
	def getUnitFlagVisibility(self): return _engineFlags['flags']
	def setUnitFlagVisibility(self, b): _engineFlags['flags'] = bool(b)
	def getSelectionCursorVisibility(self): return _engineFlags['cursor']
	def setSelectionCursorVisibility(self, b): _engineFlags['cursor'] = bool(b)
	# the plots it marks (oc4host keeps them, the window draws them): coloured, outlined
	# (the Mac engine's has no style, addColoredPlot(iX, iY, color, eLayer): BUG calls it so where
	# sys.platform is darwin, for its dot map's dots, which on Windows it draws as
	# PLOT_STYLE_DOT_TARGET, its default icon: so drawn here too, as the Wine game shows them)
	def addColoredPlot(self, iX, iY, color, ePlotStyle, eLayer=None):
		if eLayer is None:
			ePlotStyle, eLayer = _cpe.PlotStyles.PLOT_STYLE_DOT_TARGET, ePlotStyle
		oc4host.engine_mark(_int(iX), _int(iY), float(color.r), float(color.g), float(color.b), float(color.a), _int(eLayer, 0), False,
			_int(ePlotStyle, -1))

	# (the Alt forms: a colour by its name, at the alpha given, which stands in for the colour's own,
	# as the original's: BUG's dot map draws a city not yet given a colour in COLOR_CLEAR, white of
	# alpha 0, at alpha 1, and the Wine game shows it white, full)
	def addColoredPlotAlt(self, iX, iY, ePlotStyle, eLayer, szColor, fAlpha):
		c = _namedColor(szColor)
		if c is not None:
			oc4host.engine_mark(_int(iX), _int(iY), c[0], c[1], c[2], float(fAlpha), _int(eLayer, 0), False, _int(ePlotStyle, -1))

	def clearColoredPlots(self, eLayer): oc4host.engine_clear(_int(eLayer, -1), False)

	def fillAreaBorderPlot(self, iX, iY, color, eLayer):
		oc4host.engine_mark(_int(iX), _int(iY), float(color.r), float(color.g), float(color.b), float(color.a), _int(eLayer, 0), True)

	def fillAreaBorderPlotAlt(self, iX, iY, eLayer, szColor, fAlpha):
		c = _namedColor(szColor)
		if c is not None:
			oc4host.engine_mark(_int(iX), _int(iY), c[0], c[1], c[2], float(fAlpha), _int(eLayer, 0), True)

	def clearAreaBorderPlots(self, eLayer): oc4host.engine_clear(_int(eLayer, -1), True)

	# the signs (a player's caption on a plot) and landmarks (everyone's)
	def addSign(self, pPlot, iPlayer, szCaption): oc4host.engine_sign(pPlot.getX(), pPlot.getY(), _int(iPlayer), _text(szCaption))
	def removeSign(self, pPlot, iPlayer): oc4host.engine_unsign(pPlot.getX(), pPlot.getY(), _int(iPlayer), False)
	def addLandmark(self, pPlot, szCaption): oc4host.engine_sign(pPlot.getX(), pPlot.getY(), -1, _text(szCaption))
	def addLandmarkPopup(self, pPlot): pass
	def removeLandmark(self, pPlot): oc4host.engine_unsign(pPlot.getX(), pPlot.getY(), -1, True)
	def getNumSigns(self): return len(oc4host.engine_signs())

	def getSignByIndex(self, i):
		signs = oc4host.engine_signs()
		return _Sign(*signs[int(i)]) if 0 <= int(i) < len(signs) else None


def _namedColor(szColor):
	"""A colour info by its type ("COLOR_RED") as (r, g, b, a); None for none."""
	gc = _cpe.CyGlobalContext()
	i = gc.getInfoTypeForString(_str(szColor))
	if i < 0:
		return None
	c = gc.getColorInfo(i).getColor()
	return (float(c.r), float(c.g), float(c.b), float(c.a))


class _Sign(object):
	"""A sign as CyEngine.getSignByIndex gives it."""
	def __init__(self, x, y, player, caption):
		self._x, self._y, self._player, self._caption = x, y, player, caption

	def getPlot(self): return _cpe.CyMap().plot(self._x, self._y)
	def getPlayerType(self): return self._player
	def getCaption(self): return self._caption


def _lookAtPoint(point):
	try:
		oc4host.camera_look_at(float(point.x), float(point.y))
	except Exception:
		pass


class CyCamera(object):
	"""The map's camera: the scripts' looks at a point, a plot or a unit move it there; its
	angles as the game's default view has them."""

	def __getattr__(self, name):
		if name.startswith('__'):
			raise AttributeError(name)
		_log('CyCamera.' + name)
		return lambda *args, **kwargs: 0

	def LookAt(self, point, *args): _lookAtPoint(point)
	def JustLookAt(self, point): _lookAtPoint(point)
	def SimpleLookAt(self, point, *args): _lookAtPoint(point)
	def JustLookAtPlot(self, plot): _lookAtPoint(plot.getPoint())
	def LookAtUnit(self, unit): _lookAtPoint(unit.plot().getPoint())
	def GetZoom(self): return 1.0
	def SetZoom(self, f): pass
	def GetBaseTurn(self): return oc4host.camera_base_turn()
	def SetBaseTurn(self, f): oc4host.camera_set_base_turn(float(f))
	def MoveBaseTurnLeft(self, f=45.0): oc4host.camera_move_base_turn(-float(f))
	def MoveBaseTurnRight(self, f=45.0): oc4host.camera_move_base_turn(float(f))
	def GetBasePitch(self): return oc4host.camera_base_pitch()
	def SetBasePitch(self, f): oc4host.camera_set_base_pitch(float(f))


for _name in ('CyGInterfaceScreen', 'CyInterface', 'CyGlobeLayerManager', 'CyAudioGame', 'CyEngine', 'CyCamera'):
	setattr(_cpe, _name, globals()[_name])

# Profile options the interface asks every frame.
def setTurnTimer(mainId, text):
	"""The turn timer's time left over the main interface, as the original engine draws it: under
	the top bar's middle (none: without the timer)."""
	screen = CyGInterfaceScreen('MainInterface', int(mainId))
	if not text:
		if screen._s.get('OC4TurnTimer') is not None:
			screen.deleteWidget('OC4TurnTimer')
		return
	label = u'<font=3>' + _text(text) + u'</font>'
	w = screen._s.get('OC4TurnTimer')
	if w is not None and getattr(w, 'text', None) == label:
		return
	screen.setLabel('OC4TurnTimer', 'Background', label, 1 << 2, screen.getXResolution() / 2, 52, -0.3, _cpe.FontTypes.GAME_FONT,
		_cpe.WidgetTypes.WIDGET_GENERAL, -1, -1)


# A multiplayer game paused by a player (-1: not): what the interface says of it ("Game Paused by ...") comes from here.
# The game core has a place of its own for that, but it is the game's state, which every save has: a save made in a
# pause would come up paused.
netPaused = [-1]
# ... and whether everyone but this player has ended the turn.
netWaitsForMe = [False]
_cpe.CyGame.isPaused = lambda self: netPaused[0] >= 0
_cpe.CyGame.getPausePlayer = lambda self: netPaused[0]

_cpe.CyUserProfile.isClockOn = lambda self: False
_cpe.CyUserProfile.wasClockJustTurnedOn = lambda self: False
_cpe.CyUserProfile.setClockJustTurnedOn = lambda self, b: None
_cpe.CyUserProfile.getGraphicOption = lambda self, i: False
# (the map's toggles by the minimap, as they are: oc4options keeps them in the profile)
_cpe.CyUserProfile.getGrid = lambda self: bool(oc4host.map_toggles()[0])
_cpe.CyUserProfile.getMap = lambda self: bool(oc4host.map_toggles()[1])
_cpe.CyUserProfile.getYields = lambda self: bool(oc4host.map_toggles()[2])
_cpe.CyUserProfile.getScores = lambda self: bool(oc4host.map_toggles()[3])


_clockText = [lambda: unicode(time.strftime('%H:%M'))] # (oc4options': the user's time format, the alarm's *)


def getClockText():
	"""The time of day for the interface's clock (the engine's, in CvPythonExtensions)."""
	return _clockText[0]()


_cpe.getClockText = getClockText

# The screen's size, as the scripts place their popups by it.
_cpe.CyUserProfile.getResolution = lambda self: 0
_cpe.CyUserProfile.getResolutionString = lambda self, i: '%dx%d' % (_resolution[0], _resolution[1])


# ---------------------------------------------------------------- popups

# The items as the host has them, and what a radio item is one of.
_P_TEXT, _P_BUTTON, _P_RADIO, _P_CHECK, _P_SEPARATOR, _P_IMAGE, _P_EDIT = range(7)
_C_RADIO, _C_PULLDOWN, _C_LISTBOX = range(3)
_SPIN_GROUPS = 10000  # a spin box is an edit box for its number, in these groups

_popups = {}  # number: a launched popup, until it is answered
_popupNumber = [0]


class PopupReturn(object):
	"""What the player chose in a script's popup, as the event manager's applyEvent gets it."""

	def __init__(self, button, chosen, checked, edits, spinners):
		self._button, self._chosen, self._checked, self._edits, self._spinners = button, chosen, checked, edits, spinners

	def getButtonClicked(self): return self._button
	def getSelectedRadioButton(self, iGroup=0): return self._chosen.get((_C_RADIO, int(iGroup)), -1)
	def getSelectedPullDownValue(self, iGroup=0): return self._chosen.get((_C_PULLDOWN, int(iGroup)), -1)
	def getSelectedListBoxValue(self, iGroup=0): return self._chosen.get((_C_LISTBOX, int(iGroup)), -1)
	def getCheckboxBitfield(self, iGroup=0): return self._checked.get(int(iGroup), 0)
	def getEditBoxString(self, iGroup=0): return self._edits.get(int(iGroup), u'')
	def getSpinnerWidgetValue(self, iGroup=0): return self._spinners.get(int(iGroup), 0)
	def getRadioButtonSize(self): return len([k for k in self._chosen if k[0] == _C_RADIO])
	def getPulldownSize(self): return len([k for k in self._chosen if k[0] == _C_PULLDOWN])
	def getListBoxSize(self): return len([k for k in self._chosen if k[0] == _C_LISTBOX])
	def getCheckboxSize(self): return len(self._checked)
	def getEditboxSize(self): return len(self._edits)
	def getSpinnerWidsize(self): return len(self._spinners)


class CyPopup(object):
	"""A script's own popup (the engine's CyPopup, PyPopup's): filled, then launched. Its
	answer goes to CvEventInterface.applyEvent with its id and user data, as the original's
	does for a popup with an event context; one without (PyPopup.PyPopup()) only tells.
	Pulldowns and list boxes are choices among their entries; tables are lines."""

	def __init__(self, iID=-1, eContextType=-1, bDynamic=True):
		self._id, self._context = _int(iID), _int(eContextType)
		self._header = u''
		self._items = []
		self._userData = None
		self._buttons = 0
		self._spinners = {}
		self._tables = {}
		self._onAnswer = None   # (the engine's own popups: what is done with the answer)

	def __getattr__(self, name):
		if name.startswith('__'):
			raise AttributeError(name)
		_log('CyPopup.' + name)
		return lambda *args, **kwargs: None

	def _add(self, kind, text=u'', help=u'', icon='', id=-1, group=0, checked=False, control=_C_RADIO):
		self._items.append([kind, _text(text), _text(help), _str(icon), int(id), int(group), bool(checked), control])

	def _find(self, kind, control, iID, iGroup):
		for item in self._items:
			if item[0] == kind and item[7] == control and item[4] == int(iID) and item[5] == int(iGroup):
				return item
		return None

	def _choose(self, control, iID, iGroup):
		for item in self._items:
			if item[0] == _P_RADIO and item[7] == control and item[5] == int(iGroup):
				item[6] = item[4] == int(iID)

	def isNone(self): return False
	def setUserData(self, userData): self._userData = userData
	def setPosition(self, iX, iY): pass
	def setSize(self, iXS, iYS): pass
	def setTimer(self, iTime): pass

	# texts
	def setHeaderString(self, szText, uiFlags=_FONT_CENTER): self._header = _text(szText)
	def setBodyString(self, szText, uiFlags=_FONT_LEFT): self._add(_P_TEXT, szText)
	def setPythonBodyString(self, szText, szName, szHelpText, uiFlags=_FONT_LEFT): self._add(_P_TEXT, szText, szHelpText)
	def setPythonBodyStringXY(self, szText, szName, szHelpText, iX=-1, iY=-1, uiFlags=_FONT_LEFT): self._add(_P_TEXT, szText, szHelpText)
	def addSeparator(self, *args): self._add(_P_SEPARATOR)

	# radio buttons and checkboxes
	def createRadioButtons(self, iNumButtons, iGroup=0):
		for i in range(int(iNumButtons)):
			self._add(_P_RADIO, id=i, group=iGroup, checked=i == 0)

	def createPythonRadioButtons(self, iNumButtons, iGroup=0): self.createRadioButtons(iNumButtons, iGroup)

	def setRadioButtonText(self, iRadioButtonID, szText, iGroup=0): self.setPythonRadioButtonText(iRadioButtonID, szText, u'', iGroup)

	def setPythonRadioButtonText(self, iRadioButtonID, szText, szHelpText, iGroup=0):
		item = self._find(_P_RADIO, _C_RADIO, iRadioButtonID, iGroup)
		if item is not None:
			item[1], item[2] = _text(szText), _text(szHelpText)

	def createCheckBoxes(self, iNumBoxes, iGroup=0):
		for i in range(int(iNumBoxes)):
			self._add(_P_CHECK, id=i, group=iGroup)

	def createPythonCheckBoxes(self, iNumBoxes, iGroup=0): self.createCheckBoxes(iNumBoxes, iGroup)

	def setCheckBoxText(self, iCheckBoxID, szText, iGroup=0): self.setPythonCheckBoxText(iCheckBoxID, szText, u'', iGroup)

	def setPythonCheckBoxText(self, iCheckBoxID, szText, szHelpText, iGroup=0):
		item = self._find(_P_CHECK, _C_RADIO, iCheckBoxID, iGroup)
		if item is not None:
			item[1], item[2] = _text(szText), _text(szHelpText)

	def setCheckBoxState(self, iCheckBoxID, bChecked, iGroup=0):
		item = self._find(_P_CHECK, _C_RADIO, iCheckBoxID, iGroup)
		if item is not None:
			item[6] = bool(bChecked)

	# edit boxes and spin boxes
	def createEditBox(self, szText, *args):
		# (szText, iGroup) or (szText, iX, iY, iGroup)
		self._add(_P_EDIT, szText, group=_int(args[-1], 0) if args else 0)

	def createEditBoxXY(self, szText, iX=-1, iY=-1, iGroup=0): self._add(_P_EDIT, szText, group=iGroup)
	def createPythonEditBox(self, szText, szHelpText, iGroup=0): self._add(_P_EDIT, szText, szHelpText, group=iGroup)
	def createPythonEditBoxXY(self, szText, szHelpText, iGroup=0, iX=-1, iY=-1): self._add(_P_EDIT, szText, szHelpText, group=iGroup)
	def setEditBoxMaxCharCount(self, *args): pass

	def createSpinBox(self, iIndex, szHelpText, iDefault, iIncrement, iMax, iMin):
		# (a box for its number, kept between the bounds)
		self._spinners[int(iIndex)] = (int(iDefault), int(iMin), int(iMax))
		self._add(_P_EDIT, u'%d' % int(iDefault), szHelpText, group=_SPIN_GROUPS + int(iIndex))
		# (drawn as a spin box, its arrows stepping by iIncrement between the bounds)
		self._items[-1].extend([max(1, int(iIncrement)), min(int(iMin), int(iMax)), max(int(iMin), int(iMax))])

	# pulldowns and list boxes: their entries to choose from
	def createPullDown(self, iGroup=0): pass
	def createPullDownXY(self, iGroup=0, iX=-1, iY=-1): pass
	def createPythonPullDown(self, szHelpText, iGroup=0): pass
	def createPythonPullDownXY(self, szHelpText, iGroup=0, iX=-1, iY=-1): pass
	def createListBox(self, iGroup=0): pass
	def createListBoxXY(self, iGroup=0, iX=-1, iY=-1): pass
	def createPythonListBox(self, szHelpText, iGroup=0): pass
	def createPythonListBoxXY(self, szHelpText, iGroup=0, iX=-1, iY=-1): pass

	def _entry(self, control, szText, iID, iGroup):
		first = not [i for i in self._items if i[0] == _P_RADIO and i[7] == control and i[5] == int(iGroup)]
		self._add(_P_RADIO, szText, id=_int(iID, 0), group=iGroup, checked=first, control=control)

	def addPullDownString(self, szText, iID, iGroup=0): self._entry(_C_PULLDOWN, szText, iID, iGroup)
	def addListBoxString(self, szText, iID, iGroup=0): self._entry(_C_LISTBOX, szText, iID, iGroup)
	def setSelectedPulldownID(self, iID, iGroup=0): self._choose(_C_PULLDOWN, iID, iGroup)
	def setSelectedListBoxStringID(self, iID, iGroup=0): self._choose(_C_LISTBOX, iID, iGroup)

	# buttons and pictures
	def addButton(self, szText): self.addPythonButton('', szText, u'')
	def addButtonXY(self, szText, iX=-1, iY=-1): self.addPythonButton('', szText, u'')

	def addPythonButton(self, szFunctionName, szButtonText, szHelpText, szArt='', iData1=-1, iData2=-1, bOption=True):
		self._add(_P_BUTTON, szButtonText, szHelpText, szArt if _str(szArt).lower().endswith('.dds') else '', id=self._buttons)
		self._buttons += 1

	def addPythonButtonXY(self, szFunctionName, szButtonText, szHelpText, szArt='', iData1=-1, iData2=-1, bOption=True, iX=-1, iY=-1):
		self.addPythonButton(szFunctionName, szButtonText, szHelpText, szArt, iData1, iData2, bOption)

	def addDDS(self, szImageLocation, iX=0, iY=0, iWidth=0, iHeight=0): self._add(_P_IMAGE, icon=szImageLocation)
	def addPythonDDS(self, szImageLocation, szHelpText, iX=0, iY=0, iWidth=0, iHeight=0): self._add(_P_IMAGE, help=szHelpText, icon=szImageLocation)

	# tables: a line per row
	def createTable(self, iRows, iColumns, iGroup=0): self._tables[int(iGroup)] = {}
	def setTableCellSize(self, iCol, iPixels, iGroup=0): pass
	def setTableYSize(self, iRow, iSize, iGroup=0): pass
	def addTableCellText(self, iRow, iCol, szText, iGroup=0): self._tables.setdefault(int(iGroup), {})[(int(iRow), int(iCol))] = _text(szText)
	def addTableCellImage(self, iRow, iCol, szImage, iGroup=0): pass
	def addTableCellDDS(self, iRow, iCol, szImage, iX=0, iY=0, iWidth=0, iHeight=0, iGroup=0): pass

	def completeTableAndAttach(self, iGroup=0, iX=-1, iY=-1):
		cells = self._tables.pop(int(iGroup), {})
		for row in sorted(set([r for r, c in cells])):
			self._add(_P_TEXT, u'    '.join([cells[(r, c)] for r, c in sorted(cells) if r == row and cells[(r, c)]]))

	def launch(self, bCreateOkButton=True, eState=0):
		_popupNumber[0] += 1
		number = _popupNumber[0]
		_popups[number] = self
		# (POPUPSTATE_IMMEDIATE: before the ones waiting)
		oc4host.popup_launch(number, self._header, [tuple(i) for i in self._items], bool(bCreateOkButton), _int(eState, 0) == 0)


def popupAnswered(number, button, chosen, checked, edits):
	"""The host: the player answered the script's popup `number`."""
	popup = _popups.pop(number, None)
	if popup is None or (popup._onAnswer is None and (popup._id == -1 or popup._context == -1)):
		return
	spinners = {}
	for index, (default, low, high) in popup._spinners.items():
		text = dict(edits).get(_SPIN_GROUPS + index, u'')
		try:
			value = int(text)
		except ValueError:
			value = default
		spinners[index] = max(min(value, max(low, high)), min(low, high))
	edits = dict([(g, t) for g, t in edits if g < _SPIN_GROUPS])
	answer = PopupReturn(button, dict([((c, g), i) for c, g, i in chosen]), dict(checked), edits, spinners)
	if popup._onAnswer is not None:
		popup._onAnswer(answer)
		return
	import CvEventInterface
	CvEventInterface.applyEvent((popup._id, _cpe.CyGame().getActivePlayer(), popup._userData, answer))


class CyPopupInfo(object):
	"""A popup for the DLL to show (the engine's CyPopupInfo, over the DLL's CvPopupInfo):
	BUTTONPOPUP_PYTHON ones call the script back (on focus, when clicked) through the DLL."""

	def __init__(self):
		self._type, self._data, self._flags, self._options = 0, [-1, -1, -1], 0, [False, False]
		self._text, self._onFocus, self._onClicked, self._module = u'', '', '', ''
		self._buttons = []

	def __getattr__(self, name):
		if name.startswith('__'):
			raise AttributeError(name)
		_log('CyPopupInfo.' + name)
		return lambda *args, **kwargs: None

	def isNone(self): return False
	def setButtonPopupType(self, eValue): self._type = int(eValue)
	def getButtonPopupType(self): return _cpe.ButtonPopupTypes(self._type)
	def setData1(self, i): self._data[0] = int(i)
	def setData2(self, i): self._data[1] = int(i)
	def setData3(self, i): self._data[2] = int(i)
	def getData1(self): return self._data[0]
	def getData2(self): return self._data[1]
	def getData3(self): return self._data[2]
	def setFlags(self, i): self._flags = int(i)
	def getFlags(self): return self._flags
	def setOption1(self, b): self._options[0] = bool(b)
	def setOption2(self, b): self._options[1] = bool(b)
	def getOption1(self): return self._options[0]
	def getOption2(self): return self._options[1]
	def setText(self, szText): self._text = _text(szText)
	def getText(self): return self._text
	def setOnFocusPythonCallback(self, s): self._onFocus = _str(s)
	def getOnFocusPythonCallback(self): return self._onFocus
	def setOnClickedPythonCallback(self, s): self._onClicked = _str(s)
	def getOnClickedPythonCallback(self): return self._onClicked
	def setPythonModule(self, s): self._module = _str(s)
	def getPythonModule(self): return self._module
	def addPythonButton(self, szText, szArt=''): self._buttons.append((_text(szText), _str(szArt)))
	def getNumPythonButtons(self): return len(self._buttons)
	def getPythonButtonText(self, i): return self._buttons[int(i)][0]
	def getPythonButtonArt(self, i): return self._buttons[int(i)][1]

	def addPopup(self, iPlayer):
		oc4host.popup_info_add(int(iPlayer), self._type, self._data[0], self._data[1], self._data[2], self._flags, self._options[0],
			self._options[1], self._text, self._onFocus, self._onClicked, self._module, self._buttons)


for _name in ('CyPopup', 'CyPopupInfo', 'PopupReturn'):
	setattr(_cpe, _name, globals()[_name])


# -------------------------------------------------------------------- diplomacy

_DIPLO = 9000   # the engine's own diplomacy screen (Screens.cpp's kDiplomacyScreen)
_diplo = {}     # what the rows of its lists stand for: list name -> [entry, ...]


class CyDiplomacy(object):
	"""The engine's side of a talk with a leader, for the game's script (CvDiplomacy.py): the
	host keeps the talk (what the leader says, the player's answers) and its trade table."""

	def __getattr__(self, name):
		if name.startswith('__'):
			raise AttributeError(name)
		_log('CyDiplomacy.' + name)
		return lambda *args, **kwargs: 0

	def getWhoTradingWith(self): return oc4host.diplo_who()
	def getData(self): return oc4host.diplo_data()
	def setAIString(self, szString, args=()): oc4host.diplo_set_ai_string(_text(szString), tuple(args or ()))
	def setAIComment(self, eComment): oc4host.diplo_set_ai_comment(int(eComment))
	def clearUserComments(self):
		# (new answers: the highlight back on the last one, as the original's, even when they are
		# the same answers again: seen in Wine after an item was put on the table)
		_diploSel[0] = -1
		oc4host.diplo_clear_user()

	def addUserComment(self, eComment, iData1, iData2, szString, args=()):
		oc4host.diplo_add_user(int(eComment), _int(iData1), _int(iData2), _text(szString), tuple(args or ()))

	def startTrade(self, eComment=-1, bRenegotiate=False): oc4host.diplo_start_trade(bool(bRenegotiate))
	def endTrade(self): oc4host.diplo_end_trade()
	def showAllTrade(self, bShow): oc4host.diplo_show_all(bool(bShow))
	def ourOfferEmpty(self): return int(oc4host.diplo_our_empty())
	def theirOfferEmpty(self): return int(oc4host.diplo_their_empty())
	def atWar(self): return bool(oc4host.diplo_at_war())
	def isAIOffer(self): return bool(oc4host.diplo_is_ai_offer())
	def setAIOffer(self, iOffer): oc4host.diplo_set_ai_offer(bool(iOffer))
	def offerDeal(self): return int(oc4host.diplo_offer())
	def counterPropose(self): return int(oc4host.diplo_counter())
	def implementDeal(self): oc4host.diplo_implement()
	def declareWar(self): oc4host.diplo_declare_war()
	def diploEvent(self, eDiploEvent, iData1, iData2): oc4host.diplo_event(int(eDiploEvent), _int(iData1), _int(iData2))
	def hasAnnualDeal(self): return bool(oc4host.diplo_annual())
	def theirVassalTribute(self): return bool(oc4host.diplo_vassal_tribute())

	def _offer(self, theirs, i):
		# (the i-th item of an offer as the game's TradeData, None past its end: BUG's
		# DiplomacyUtil reads them so, for its deal events)
		items = oc4host.diplo_offer_data(bool(theirs))
		if not 0 <= _int(i, -1) < len(items):
			return None
		data = _cpe.TradeData()
		data.ItemType, data.iData = _cpe.TradeableItems(items[int(i)][0]), items[int(i)][1]
		return data

	def getPlayerTradeOffer(self, i): return self._offer(False, i)
	def getTheirTradeOffer(self, i): return self._offer(True, i)
	def closeScreen(self):
		if _diploAnswering:
			_diploAnswering[-1] = True
		else:
			oc4host.diplo_close()
	def performHeadAction(self, eAction):
		who = oc4host.diplo_who()
		if who >= 0:
			leader = _int(_cpe.CyGlobalContext().getPlayer(who).getLeaderType())
			_headAction(_screens.get(_DIPLO), 'DiploLeader', _int(eAction, -1), leader)


_cpe.CyDiplomacy = CyDiplomacy


def _art(name):
	try:
		return _str(_cpe.CyArtFileMgr().getInterfaceArtInfo(name).getPath())
	except Exception:
		return ''


_diploOpen = set()  # the item lists the player opened in this talk ('their', 'our')
_diploFolded = set()  # the groups the player folded in them: (whether the leader's, the heading)
_diploSel = [-1, None]  # the highlighted answer and the menu it is of
# The middle column's parts, down from its top at 1600 x 900 (measured in Wine): the title bar, the
# leader between the posts, the panel of what the leader says and the answers.
_TALK_W = 481
_TALK_BAR, _TALK_POSTS, _TALK_LEADER, _TALK_FOOT = (0, 43), (43, 505), (48, 501), 505
_TALK_SPEECH, _TALK_ANSWERS = (513, 595), (597, 726)
_TALK_H = 736   # (its height, kept whole on the display)


def _diploList(screen, name, header, items, theirs, offered, x, y, w, h, root=None, opened=True):
	"""A list of the trade table on the theme's diplomacy panels (Panel_Dip_Top/Bottom and their
	header strips): a player's items, a tree under "Tradeable Items" (open or closed), or an
	offer. An item its owner will not give is red (its help says why)."""
	WidgetTypes = _cpe.WidgetTypes
	# (measured in Wine at 1600 x 900: the heading's strip 28 high, its words dark on the stone, the
	# rows 2 in, 25 high and those with a picture 32, every other one lit as the city screen's tables:
	# Civ4Theme_Custom.thm's "Diplomacy table")
	screen.addOwnPanel(name + 'Panel', u'', u'', True, False, x, y + 28, w, h - 28, _cpe.PanelStyles.PANEL_STYLE_MAIN)
	screen.setStyle(name + 'Panel', 'Panel_Dip_Bottom_Style' if offered else 'Panel_Dip_Top_Style')
	screen.addOwnPanel(name + 'Header', u'', u'', True, False, x, y, w, 28, _cpe.PanelStyles.PANEL_STYLE_MAIN)
	screen.setStyle(name + 'Header', 'Panel_Dip_SidesHeaderBottom_Style' if offered else 'Panel_Dip_SidesHeaderTop_Style')
	screen.setLabel(name + 'Title', 'Background', u'<font=3>' + _text(header) + u'</font>', _FONT_CENTER, x + w / 2, y + 3, -0.1,
		_cpe.FontTypes.GAME_FONT, WidgetTypes.WIDGET_GENERAL, -1, -1)
	screen.setStyle(name + 'Title', '__stone')
	screen.addTableControlGFC(name, 1, x + 2, y + 28, w - 4, h - 30, False, False, 32, 32, _cpe.TableStyles.TABLE_STYLE_CITY)
	screen.setTableColumnHeader(name, 0, u'', w - 4)
	table = screen._s.get(name)
	rows = []
	tree = table.tree = []
	if root is not None:
		row = screen.appendTableRow(name)
		screen.setTableText(name, 0, row, u'<font=3>' + _text(root) + u'</font>', '', WidgetTypes.WIDGET_GENERAL, -1, -1, _FONT_LEFT)
		tree.append((25, -2, None))
		rows.append(('root', theirs))
	if opened:
		under, group = False, None
		for (itemType, data, text, icon, heading, denied) in items:
			if heading:
				group = (bool(theirs), text)
			elif group in _diploFolded and root is not None:
				continue
			row = screen.appendTableRow(name)
			# (in the tree: headings under its root, their items under them)
			if heading:
				under = True
				cell = u'<font=3>' + text + u'</font>'
			elif denied:
				cell = u'<font=3><color=255,0,0,255>' + text + u'</color></font>'
			else:
				cell = u'<font=3>' + text + u'</font>'
			widget = WidgetTypes.WIDGET_GENERAL if heading else WidgetTypes.WIDGET_TRADE_ITEM
			screen.setTableText(name, 0, row, cell, icon, widget, itemType, data, _FONT_LEFT)
			# (24 a level, Civ4Theme_Tree.thm's IndentWidth; a picture's 2 further left)
			tree.append((32 if icon else 25, (0 if root is None else 24 if heading or not under else 48) - (4 if icon else 2),
				group not in _diploFolded if heading and root is not None else None))
			if theirs and not heading:
				# (the leader's item: the help says what it is to the player, bOption)
				table.rows[row][0] = table.rows[row][0] + (True,)
			rows.append(('item', theirs, offered, itemType, data, heading, denied, text))
	_diplo[name] = rows


def diploShow():
	"""The host: the talk changed. The engine's diplomacy screen shows it as the original does,
	over the map and the interface: in the middle the original's frame, its title bar with the
	leader's name and attitude, the leader between its posts (its portrait: the original's head
	is 3D), what the leader says and the answers; on its sides what each one has (a tree of
	tradeable items, open when they trade) and what each offers. A click moves an item into its
	offer, or out of it."""
	s = _screenOf(_DIPLO, 'DiplomacyScreen')
	kept = dict([(n, (w.offset, w.hoffset)) for n, w in s.widgets.items()])
	reset(_DIPLO)
	_diplo.clear()
	who = oc4host.diplo_who()
	if who < 0:
		_diploOpen.clear()
		_diploFolded.clear()
		_heads.pop('DiploLeader', None)
		hide(_DIPLO)
		oc4host.audio_talk_music(-1, -1)
		return
	gc = _cpe.CyGlobalContext()
	WidgetTypes, PanelStyles, FontTypes = _cpe.WidgetTypes, _cpe.PanelStyles, _cpe.FontTypes
	translator = _cpe.CyTranslator()
	screen = CyGInterfaceScreen('DiplomacyScreen', _DIPLO)
	s.closeOnEscape = False
	W, H = _resolution
	me = oc4host.diplo_player()
	them, us = gc.getPlayer(who), gc.getPlayer(me)
	leader = gc.getLeaderHeadInfo(them.getLeaderType())
	trading, showAll, current = oc4host.diplo_trading()
	# (the leader's music for the era we are in: at war its war theme, each after its intro)
	era = us.getCurrentEra()
	if gc.getTeam(us.getTeam()).isAtWar(them.getTeam()):
		oc4host.audio_talk_music(leader.getDiploWarIntroMusicScriptIds(era), leader.getDiploWarMusicScriptIds(era))
	else:
		oc4host.audio_talk_music(leader.getDiploPeaceIntroMusicScriptIds(era), leader.getDiploPeaceMusicScriptIds(era))
	screen.setDimensions(0, 0, W, H)
	screen.showWindowBackground(False)
	# (the talk takes every click; the map and the interface show through)
	screen.addOwnPanel('DiploCover', u'', u'', True, False, 0, 0, W, H, PanelStyles.PANEL_STYLE_EMPTY)

	# The middle column: the theme's own panels for it (Civ4Theme_Custom.thm's "Diplomacy panel center
	# middle", "bottom", "sides top"), 478 x 736 of them seen in the middle of the screen (Wine, 1600 x 900,
	# from 561, 84), the map and the interface round it.
	CW, CH = _TALK_W, min(_TALK_H, H)
	cx, cy = (W - CW) / 2, (H - CH) / 2 + 2
	fy = lambda v: cy + v * CH / _TALK_H

	def part(name, style, x, y0, y1, w):
		screen.addOwnPanel(name, u'', u'', True, False, x, fy(y0), w, fy(y1) - fy(y0), PanelStyles.PANEL_STYLE_MAIN)
		screen.setStyle(name, style)

	# the leader, between the posts (over their panel, whose middle is not quite clear)
	part('DiploPosts', 'Panel_Dip_CenterMiddle_Style', cx, _TALK_POSTS[0], _TALK_POSTS[1], CW)
	try:
		mood = int(them.AI_getAttitude(me))
	except Exception:
		mood = -1
	screen.addLeaderheadGFC('DiploLeader', them.getLeaderType(), mood, cx + 64, fy(_TALK_LEADER[0]), CW - 127, fy(_TALK_LEADER[1]) - fy(_TALK_LEADER[0]),
		WidgetTypes.WIDGET_LEADERHEAD, who, me)
	part('DiploFoot', 'Panel_Dip_Bottom_Style', cx, _TALK_FOOT, _TALK_H, CW)
	part('DiploBar', 'Panel_Dip_Top_Style', cx, _TALK_BAR[0], _TALK_BAR[1], CW)
	part('DiploSpeech', 'Panel_Tan15_Style', cx + 8, _TALK_SPEECH[0], _TALK_SPEECH[1], CW - 16)

	# its title bar: the leader, the civilization, its attitude
	try:
		attitude = gc.getAttitudeInfo(them.AI_getAttitude(me)).getDescription()
	except Exception:
		attitude = u''
	title = u'%s - %s' % (them.getName(), them.getCivilizationDescription(0))
	if attitude:
		title += u' (%s)' % attitude
	# (its state religion's symbol before it, its civics at the bar's right, each one's name under the
	# mouse and nothing on a click: seen in Wine)
	if them.getStateReligion() >= 0:
		title = u'%c ' % gc.getReligionInfo(them.getStateReligion()).getChar() + title
	for i in range(gc.getNumCivicOptionInfos()):
		civic = gc.getCivicInfo(them.getCivics(i))
		name = 'DiploCivic%d' % i
		screen.addDDSGFC(name, civic.getButton(), cx + CW - 6 - 27 * (gc.getNumCivicOptionInfos() - i), fy(_TALK_BAR[0]) + 10, 20, 20,
			WidgetTypes.WIDGET_GENERAL, -1, -1)
		screen._s.get(name).help = civic.getDescription()
	screen.setText('DiploTitle', 'Background', u'<font=3b>' + title + u'</font>', _FONT_LEFT, cx + 6, fy(_TALK_BAR[0]) + 8,
		-0.1, FontTypes.TITLE_FONT, WidgetTypes.WIDGET_LEADERHEAD, who, me)

	# what the leader says
	sy0, sy1 = fy(_TALK_SPEECH[0]), fy(_TALK_SPEECH[1])
	screen.addMultilineText('DiploAIText', u'<font=3>' + oc4host.diplo_ai_text() + u'</font>', cx + 13, sy0 + 6, CW - 26, sy1 - sy0 - 13,
		WidgetTypes.WIDGET_GENERAL, -1, -1, _FONT_LEFT)

	# the answers, one under the other in the middle (gold under the mouse); they scroll when many
	ay0, ay1 = fy(_TALK_ANSWERS[0]), fy(_TALK_ANSWERS[1])
	# (as wide as the frame: inside its 8 px margins 464 px, where Wine has some 460 for an answer)
	screen.addScrollPanel('DiploAnswers', u'', cx, ay0, CW, ay1 - ay0, PanelStyles.PANEL_STYLE_EMPTY)
	if screen._s.get('DiploAnswers') is not None:
		screen._s.get('DiploAnswers').view = False # (its own measures, below)
	answers = []
	# (an answer wider than the panel wraps, its lines from x 583, 23 px into the frame, each
	# further line 21 px lower, as Wine draws "I agree. We will convert to Confucianism immediately. (Convert
	# Religion)" at 1600 x 900; one nearly as wide as the panel, "But of course... we now see the
	# error of our ways. (Start Revolution)", 450 of 470 px, stays one line there)
	step, lineStep, inset = 31, 21, 15
	inner = CW - 16
	room = inner - inset
	y = 0
	user = oc4host.diplo_user()
	# (the highlighted answer, gold: on a new menu its last one, the way out; the mouse and the
	# arrow keys move it, Enter takes it: seen in Wine)
	menu = tuple([(c, d1, d2) for (c, d1, d2, a) in user])
	if menu != _diploSel[1] or not 0 <= _diploSel[0] < len(user):
		_diploSel[:] = [len(user) - 1, menu]
	for i, (comment, data1, data2, answer) in enumerate(user):
		lines = _diploWrap(answer, room, inner)
		for n, line in enumerate(lines):
			if i == _diploSel[0]:
				line = u'<color=255,230,153,255>' + line + u'</color>'
			text = u'<font=3>' + line + u'</font>'
			x = inset if len(lines) > 1 else max(0, (inner - _textWidth(text, 3)) / 2)
			screen.setTextAt('DiploAnswer%d' % i if n == 0 else 'DiploAnswer%d_%d' % (i, n), 'DiploAnswers', text, _FONT_LEFT, x, y + n * lineStep, -0.1,
				FontTypes.GAME_FONT, WidgetTypes.WIDGET_DIPLOMACY_RESPONSE, comment, i)
		y += step + (len(lines) - 1) * lineStep
		answers.append((comment, data1, data2))
	_diplo['answers'] = answers

	# The sides: what each one has (its tradeable items), what each offers; as tall as the frame.
	# Only while they trade (an AI's proposal, the script's startTrade / showAllTrade, until its
	# endTrade): a greeting, a first contact, the talk's menu show the leader alone, as in the
	# original.
	if trading:
		SW = 258
		lx, rx = cx - 264, cx + CW + 6
		top, bottom, split = fy(0), fy(_TALK_H), fy(_TALK_FOOT)
		theirName, root = them.getName().upper(), translator.getText('TXT_KEY_TRADEABLE_ITEMS', ())
		listsOpen = showAll and not current
		_diploList(screen, 'DiploTheirItems', translator.getText('TXT_KEY_TRADE_PLAYER_HAS', (theirName,)).upper(), oc4host.diplo_items(True, False),
			True, False, lx, top, SW, split - top, root, listsOpen or 'their' in _diploOpen)
		_diploList(screen, 'DiploOurItems', translator.getText('TXT_KEY_TRADE_YOU_HAVE', ()).upper(), oc4host.diplo_items(False, False),
			False, False, rx, top, SW, split - top, root, listsOpen or 'our' in _diploOpen)
		_diploList(screen, 'DiploTheirOffer', translator.getText('TXT_KEY_TRADE_PLAYER_OFFERS', (theirName,)).upper(), oc4host.diplo_items(True, True),
			True, True, lx, split, SW, bottom - split)
		_diploList(screen, 'DiploOurOffer', translator.getText('TXT_KEY_TRADE_YOU_OFFER', ()).upper(), oc4host.diplo_items(False, True),
			False, True, rx, split, SW, bottom - split)
		# (under each offer with something on it, once the player changed the table, a CLEAR TABLE
		# button that takes it all off: seen in Wine, TXT_KEY_TRADE_CLEAR_TABLE, 117 x 26 at the
		# offer's foot; none on an AI's offer, renegotiated or not, until an item is clicked)
		if not current and oc4host.diplo_edited():
			for name, x, items in (('DiploTheirClear', lx, _diplo.get('DiploTheirOffer')), ('DiploOurClear', rx, _diplo.get('DiploOurOffer'))):
				if items:
					screen.setButtonGFC(name, translator.getText('TXT_KEY_TRADE_CLEAR_TABLE', ()), '', x + (SW - 117) / 2, bottom - 34, 117, 26,
						WidgetTypes.WIDGET_GENERAL, -1, -1, _cpe.ButtonStyles.BUTTON_STYLE_STANDARD)

	for n, (offset, hoffset) in kept.items():
		w = s.widgets.get(n)
		if w is not None:
			w.offset, w.hoffset = offset, hoffset
	screen.showScreen(0, False)

def _diploRefresh():
	"""The trade table changed: the script's answers for it again (the original's refresh)."""
	import CvDiplomacyInterface
	CvDiplomacyInterface.refresh((oc4host.diplo_comment(),))


def _diploGold(theirs, itemType, text):
	"""Gold into an offer: how much is asked first (most what its owner can give). As the original
	(seen in Wine): headed "Gold" (TXT_KEY_TRADE_TITLE_GOLD), the question by whose gold it is
	("How much gold per turn would you like from them?" for the leader's, "... to offer?" for ours),
	the box at 0."""
	perTurn = itemType == int(_cpe.TradeableItems.TRADE_GOLD_PER_TURN)
	most = oc4host.diplo_max_gold(bool(theirs), perTurn)
	if most <= 0:
		return
	translator = _cpe.CyTranslator()
	popup = CyPopup(-1, -1)
	popup.setHeaderString(translator.getText('TXT_KEY_TRADE_TITLE_GOLD', ()))
	question = ('TXT_KEY_TRADE_GPT_' if perTurn else 'TXT_KEY_TRADE_GOLD_') + ('FROM_THEM' if theirs else 'TO_OFFER')
	popup.setBodyString(translator.getText(question, ()))
	popup.createSpinBox(0, u'', 0, 1, most, 0)

	def answered(answer):
		amount = answer.getSpinnerWidgetValue(0)
		if amount > 0 and oc4host.diplo_who() >= 0:
			oc4host.diplo_toggle(bool(theirs), False, itemType, 0, amount)
			_diploRefresh()

	popup._onAnswer = answered
	popup.launch(True, 0)



def _diploCancelAsk(theirs, row):
	"""A current deal's item clicked: the original asks first, in a popup at the top right, "Are you
	sure you wish to cancel this deal?" with "Absolutely, cancel this deal." and "Hrmmm, perhaps we
	should rethink this?" (seen in Wine; the game's TXT_KEY_POPUP_CANCEL_DEAL texts). Yes cancels it
	and the leader greets again, as at a new talk, with its menu (seen in Wine); a deal that can't be
	cancelled yet says why."""
	translator = _cpe.CyTranslator()
	popup = CyPopup(-1, -1)
	popup.setBodyString(translator.getText('TXT_KEY_POPUP_CANCEL_DEAL', ()))
	popup.addButton(translator.getText('TXT_KEY_POPUP_CANCEL_DEAL_YES', ()))
	popup.addButton(translator.getText('TXT_KEY_POPUP_CANCEL_DEAL_NO', ()))

	def answered(answer):
		if answer.getButtonClicked() != 0 or oc4host.diplo_who() < 0:
			return
		done, reason = oc4host.diplo_cancel(theirs, row)
		if done:
			import CvDiplomacyInterface
			CvDiplomacyInterface.beginDiplomacy((oc4host.diplo_comment(), 0))
		elif reason:
			CyInterface().addImmediateMessage(reason, '')

	popup._onAnswer = answered
	popup.launch(False, 0)


def _diploTrade():
	"""An item taken while the leader only talks, or makes its own offer: now they trade (the
	script's answers for AI_DIPLOCOMMENT_TRADING, both lists open)."""
	trading, showAll, current = oc4host.diplo_trading()
	if trading and showAll and not current:
		return
	import CvDiplomacy
	CvDiplomacy.CvDiplomacy().setAIComment(_cpe.CyGlobalContext().getInfoTypeForString('AI_DIPLOCOMMENT_TRADING'))
	oc4host.diplo_show_all(True)


# (an answer's handlers all see the talk; one that closes it closes it after them, as BUG's
# DiplomacyUtil runs after the mod's own handleUserResponse and still asks who it was with)
_diploAnswering = []


def _diploWrap(answer, room, single):
	"""An answer's lines: one if it is at most single wide, else whole words, each line at most
	room wide."""
	if _textWidth(u'<font=3>' + answer + u'</font>', 3) <= single:
		return [answer]
	lines, line = [], u''
	for word in answer.split(u' '):
		trial = line + u' ' + word if line else word
		if line and _textWidth(u'<font=3>' + trial + u'</font>', 3) > room:
			lines.append(line)
			line = word
		else:
			line = trial
	if line:
		lines.append(line)
	return lines


def _diploAnswer(entry):
	import CvDiplomacyInterface
	_diploAnswering.append(False)
	# (an answer ends the leader's own offer: renegotiating keeps its items on the table, but as
	# the player's to propose, "Would you accept this deal?", not "We accept your offer."; seen in
	# Wine after an AI cancelled a deal, "Care to negotiate?". CvDiplomacy.py sets the comment, and
	# so the answers, before it calls showAllTrade; a counter-proposal sets the offer again)
	oc4host.diplo_set_ai_offer(False)
	try:
		CvDiplomacyInterface.handleUserResponse(entry)
	finally:
		if _diploAnswering.pop():
			oc4host.diplo_close()


def diploClick(name, part, right=False, shift=False):
	"""The host: a click on the diplomacy screen. An answer is the script's (handleUserResponse);
	"Tradeable Items" opens its list or closes it; an item goes into its offer, or out of it, and
	the script answers the table again."""
	name = _str(name)
	if right:
		return
	# (a wrapped answer's further lines are "DiploAnswer<i>_<line>")
	if name.startswith('DiploAnswer') and name[11:].split('_')[0].isdigit():
		answers = _diplo.get('answers', [])
		if int(name[11:].split('_')[0]) < len(answers):
			_diploAnswer(answers[int(name[11:].split('_')[0])])
		return
	if name in ('DiploTheirClear', 'DiploOurClear'):
		theirs = name == 'DiploTheirClear'
		for entry in list(_diplo.get('DiploTheirOffer' if theirs else 'DiploOurOffer', [])):
			oc4host.diplo_toggle(theirs, True, entry[3], entry[4], 0)
		_diploRefresh()
		return
	rows = _diplo.get(name)
	row = int(part) >> 8
	if not rows or not 0 <= row < len(rows):
		return
	if rows[row][0] == 'root':
		side = 'their' if rows[row][1] else 'our'
		if side in _diploOpen:
			_diploOpen.discard(side)
		else:
			_diploOpen.add(side)
		diploShow()
		return
	kind, theirs, offered, itemType, data, heading, denied, text = rows[row]
	if heading and int(part) & 255 == 128:
		# (a group's box folds it and opens it)
		_diploFolded.symmetric_difference_update([(bool(theirs), text)])
		diploShow()
		return
	if heading or (denied and not offered):
		return
	# (the current deals shown: a click on an item of one asks whether to cancel its deal)
	if offered and oc4host.diplo_trading()[2]:
		if oc4host.diplo_deal_row(bool(theirs), row):
			_diploCancelAsk(bool(theirs), row)
		return
	_diploTrade()
	if not offered and itemType in (int(_cpe.TradeableItems.TRADE_GOLD), int(_cpe.TradeableItems.TRADE_GOLD_PER_TURN)):
		_diploGold(theirs, itemType, text)
		return
	oc4host.diplo_toggle(bool(theirs), bool(offered), itemType, data, 0)
	_diploRefresh()


def _diploPick(index):
	answers = _diplo.get('answers', [])
	if 0 <= index < len(answers):
		_diploAnswer(answers[index])


def diploEscape():
	"""Esc in a talk: its last answer, the way out (Farewell; at a first contact the peace; an
	offer's or a demand's no), from every menu and sub-menu, the trade table too: seen in Wine,
	where Esc in the trade table or in "What do you think of..." closed the talk. Never war; the
	talk keeps the key either way."""
	answers = _diplo.get('answers', [])
	if answers and answers[-1][0] != _cpe.CyGlobalContext().getInfoTypeForString('USER_DIPLOCOMMENT_WAR'):
		_diploPick(len(answers) - 1)
	return True


def diploHover(index):
	"""The host: the mouse rests on answer `index` (-1: on none). It is the highlighted one then, and
	stays so when the mouse leaves (seen in Wine)."""
	if 0 <= index < len(_diplo.get('answers', [])) and index != _diploSel[0]:
		_diploSel[0] = index
		diploShow()


def diploKey(key):
	"""The host: a key (a Windows key code) while a talk is up, which keeps it. Up and Down move the
	highlight (no wrap), Enter and Space take the highlighted answer (seen in the original); 1 to 9 the answer so
	numbered."""
	answers = _diplo.get('answers', [])
	if key in (0x26, 0x28):
		index = max(0, min(len(answers) - 1, _diploSel[0] + (1 if key == 0x28 else -1)))
		if index != _diploSel[0]:
			_diploSel[0] = index
			diploShow()
	elif key in (0x0D, 0x20):
		_diploPick(_diploSel[0])
	elif 0x31 <= key <= 0x39:
		_diploPick(key - 0x31)
	elif key == 0x1B:
		diploEscape()
	return True
