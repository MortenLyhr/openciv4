## openciv4: the WorldBuilder's engine side, which the original's executable draws for
## CvWorldBuilderScreen: its tool palettes (the player's units, buildings and techs; the map's
## improvements, resources, terrain and territory; a unit's or a city's edit panel with its
## promotions, buildings, religions and corporations), its flyout menu and its own buttons (save,
## the modes, exit). The script builds them by sections (addTabSection) and hears what is
## chosen through CvScreensInterface (WorldBuilderOn...BrushSelected, the edit panel's callbacks);
## here they are widgets of its screen named OC4WB..., whose clicks come back to handleInput.

import CvPythonExtensions as _cpe
import oc4host
import oc4screens

_gc = _cpe.CyGlobalContext()
_GRID_BELOW = 15     # (room under the last row, the page to the scroll bar without it: the grips of four lists in
                     # Wine, 5, 14, 18 and 23 rows, are 100, 35, 27 and 21 long)
_COLUMNS = 7         # items to a row of a palette
_CELL = 34           # from one to the next (Wine, wine-wb/hv-tab-buildings.png)
_ICON = 30
_widgets = []       # the widgets drawn (deleted and drawn again each time)
_scrolled = {}      # a palette's scroll panel: (mode, tab, panel) -> how far it was scrolled
_drawing = [None]   # (mode, tab) of the palette being drawn
_picked = set()     # (mode, tab): the palettes where an item has been chosen
_choices = {}       # a widget's name: what its click does


def _u(s):
	if isinstance(s, unicode):
		return s
	try:
		return str(s).decode('utf-8')
	except Exception:
		return unicode(str(s), 'latin-1')


def _screenId():
	import CvScreenEnums
	return CvScreenEnums.WORLDBUILDER_SCREEN


def _screen():
	return _cpe.CyGInterfaceScreen('WorldBuilderScreen', _screenId())


def _wb():
	import CvScreensInterface
	return CvScreensInterface.worldBuilderScreen


def _call(module, function, args):
	try:
		m = __import__(module)
		return getattr(m, function)(args)
	except Exception:
		import traceback
		traceback.print_exc()


class _TabCtrl(object):
	"""A WorldBuilder tool control: its sections (tabs) and, for the edit panel, its controls."""

	def __init__(self, kind):
		self.kind = kind
		self.sections = []
		self.controls = []
		self.active = 0
		self.enabled = False
		self.dead = False

	def setNumColumns(self, n): pass
	def setColumnLength(self, n): pass
	def setCheckBoxState(self, *args): pass

	def addTabSection(self, name):
		self.sections.append(_u(name))
		self.controls.append([])

	def getActiveTab(self): return self.active

	def setActiveTab(self, i):
		self.active = int(i)
		_draw()

	def enable(self, bOn):
		self.enabled = bool(bOn)
		_draw()

	def isEnabled(self): return self.enabled and not self.dead
	def isNone(self): return self.dead

	def destroy(self):
		self.dead = True
		self.enabled = False
		_draw()

	# the edit panel's controls, into its last section
	def _add(self, *c):
		if not self.controls:
			self.addTabSection(u'')
		self.controls[-1].append(c)

	def addSectionLabel(self, szText, iSection=0): self._add('label', _u(szText))
	def addSectionEditCtrl(self, szText, szModule, szFunction, szId, iSection=0): self._add('edit', _u(szText), szModule, szFunction)
	def addSectionButton(self, szText, szModule, szFunction, szId, iSection=0): self._add('button', _u(szText), szModule, szFunction)

	def addSectionDropdown(self, szName, choices, szModule, szFunction, szId, iSection=0, iSelected=0):
		self._add('dropdown', szName, [_u(c) for c in choices], szModule, szFunction, int(iSelected))

	def addSectionSpinner(self, szName, szModule, szFunction, szId, iSection, fMin, fMax, fStep, fValue, *args):
		self._add('spinner', szName, szModule, szFunction, float(fMin), float(fMax), float(fStep), float(fValue))

	def setDropDownSelection(self, szSection, szName, iIndex):
		for section in self.controls:
			for i, c in enumerate(section):
				if c[0] == 'dropdown' and c[1] == szName:
					section[i] = c[:5] + (int(iIndex),)
		_draw()


_ctrls = {'player': _TabCtrl('player'), 'map': _TabCtrl('map'), 'edit': _TabCtrl('edit'), 'advanced': _TabCtrl('advanced')}
_ctrls['edit'].dead = True


def _fresh(kind):
	_ctrls[kind] = _TabCtrl(kind)
	return _ctrls[kind]


def reset():
	"""The WorldBuilder opened or closed: its palettes, edit panel and flyout as new, their widgets
	gone, so each opening starts as the first (the script's interfaceScreen adds the map
	palette's tabs again each time it opens, which the executable's new control takes)."""
	global _flyout
	_clear(_screen())
	for kind in ('player', 'map', 'advanced'):
		_fresh(kind)
	_fresh('edit').dead = True
	_flyout = None
	_hexTools()


# ---------------------------------------------------------------- the Hex Map mod
#
# CvWorldBuilderScreen works out its brush and its river tool by adding to a plot's column and
# row, which is the square map's arithmetic. On the hex map (GlobalDefines' HEX_MAP) its screen
# object gets these methods in their place, while the game runs; the game's file is not touched.
#  - The brush (sizes 1, 2, 3): the plot and those up to 0, 1 or 2 steps from it.
#  - The river tool: a click picks a plot, a click on one of its six neighbours lays a river on
#    the side between the two; the plot stays picked, so its sides are laid one after the other;
#    a click on the picked plot lets it go. (The sides in the save's flags: the game core's
#    CvPlot::isHexRiverEdge.)

def _hexTools():
	if _gc.getDefineINT("HEX_MAP") == 0:
		return
	wb = _wb()
	if wb is None or getattr(wb, '_oc4hex', False):
		return
	import types
	cmap = _cpe.CyMap()
	eng = _cpe.CyEngine()
	layer = _cpe.AreaBorderLayers.AREA_BORDER_LAYER_WORLD_BUILDER
	colored = _cpe.PlotLandscapeLayers.PLOT_LANDSCAPE_LAYER_REVEALED_PLOTS
	card = _cpe.CardinalDirectionTypes

	def disk(self):
		c = self.m_pCurrentPlot
		n = max(self.m_iBrushWidth, self.m_iBrushHeight) - 1
		out, seen = [], set()
		for y in range(c.getY() - n, c.getY() + n + 1):
			for x in range(c.getX() - n - 1, c.getX() + n + 2):
				p = cmap.plot(x, y)
				if p.isNone() or (p.getX(), p.getY()) in seen:
					continue
				if _cpe.plotDistance(c.getX(), c.getY(), p.getX(), p.getY()) <= n:
					seen.add((p.getX(), p.getY()))
					out.append(p)
		return out

	def highlightBrush(self):
		if self.m_bShowBigBrush:
			if self.m_pCurrentPlot == 0:
				return
			eng.clearAreaBorderPlots(layer)
			for p in disk(self):
				eng.fillAreaBorderPlotAlt(p.getX(), p.getY(), layer, "COLOR_GREEN", 1)

	def each(self, do):
		kept = self.m_pCurrentPlot
		for p in disk(self):
			self.m_pCurrentPlot = p
			do()
		self.m_pCurrentPlot = kept

	def placeMultipleObjects(self):
		each(self, self.placeObject)

	def removeMultipleObjects(self):
		each(self, self.removeObject)

	def setMultipleReveal(self, bReveal):
		each(self, lambda: self.RevealCurrentPlot(bReveal))
		self.showMultipleReveal()

	def riverTool(self):
		if not self.m_bNormalMap or getattr(self, 'm_bUnitEdit', False) or getattr(self, 'm_bCityEdit', False):
			return False
		tab = self.m_normalMapTabCtrl.getActiveTab()
		return (tab == self.m_iTerrainTabID and self.m_iNormalMapCurrentList[tab] == self.m_iRouteListID and
			self.m_iNormalMapCurrentIndexes[tab] == _gc.getNumRouteInfos())

	def same(a, b):
		return a.getX() == b.getX() and a.getY() == b.getY()

	def southSide(p, which):
		"""A river on the plot's south-east or south-west side too (the two share a flag: its
		flow direction says which of them there are)."""
		have = set()
		if p.isNOfRiver():
			d = p.getRiverWEDirection()
			have = {card.CARDINALDIRECTION_SOUTH: set(['SE']), card.CARDINALDIRECTION_NORTH: set(['SW'])}.get(d, set(['SE', 'SW']))
			if len(have) == 2 and which in have:
				return
		have.add(which)
		if len(have) == 2:
			way = card.CARDINALDIRECTION_EAST
		elif 'SE' in have:
			way = card.CARDINALDIRECTION_SOUTH
		else:
			way = card.CARDINALDIRECTION_NORTH
		p.setNOfRiver(True, way)

	def riverBetween(a, b):
		D = _cpe.DirectionTypes
		for d in (D.DIRECTION_NORTHEAST, D.DIRECTION_EAST, D.DIRECTION_SOUTHEAST, D.DIRECTION_SOUTHWEST, D.DIRECTION_WEST, D.DIRECTION_NORTHWEST):
			q = _cpe.plotDirection(a.getX(), a.getY(), d)
			if q.isNone() or not same(q, b):
				continue
			if d == D.DIRECTION_EAST:
				a.setWOfRiver(True, card.CARDINALDIRECTION_SOUTH)
			elif d == D.DIRECTION_WEST:
				b.setWOfRiver(True, card.CARDINALDIRECTION_SOUTH)
			elif d == D.DIRECTION_SOUTHEAST:
				southSide(a, 'SE')
			elif d == D.DIRECTION_SOUTHWEST:
				southSide(a, 'SW')
			elif d == D.DIRECTION_NORTHEAST:
				southSide(b, 'SW')
			else:
				southSide(b, 'SE')
			return True
		return False

	placeSquare = wb.placeObject

	def placeObject(self):
		if not riverTool(self):
			return placeSquare()
		start = self.m_pRiverStartPlot
		if start != -1 and same(start, self.m_pCurrentPlot):
			self.m_pRiverStartPlot = -1
			eng.clearColoredPlots(colored)
			return 1
		if start == -1 or not riverBetween(start, self.m_pCurrentPlot):
			self.m_pRiverStartPlot = self.m_pCurrentPlot
		return 1

	def setRiverHighlights(self):
		eng.clearColoredPlots(colored)
		c = self.m_pRiverStartPlot
		eng.addColoredPlotAlt(c.getX(), c.getY(), _cpe.PlotStyles.PLOT_STYLE_RIVER_SOUTH, colored, "COLOR_GREEN", 1)
		for d in range(_cpe.DirectionTypes.NUM_DIRECTION_TYPES):
			q = _cpe.plotDirection(c.getX(), c.getY(), _cpe.DirectionTypes(d))
			if not q.isNone():
				eng.addColoredPlotAlt(q.getX(), q.getY(), _cpe.PlotStyles.PLOT_STYLE_BOX_FILL, colored, "COLOR_WHITE", .2)

	for f in (highlightBrush, placeMultipleObjects, removeMultipleObjects, setMultipleReveal, placeObject, setRiverHighlights):
		setattr(wb, f.__name__, types.MethodType(f, wb, wb.__class__))
	wb._oc4hex = True


# ---------------------------------------------------------------- the functions the script calls

def initWBToolPlayerControl(): _fresh('player')
def getWBToolNormalPlayerTabCtrl(): return _ctrls['player']
def addWBPlayerControlTabs(): _draw()
def getWBToolNormalMapTabCtrl(): return _ctrls['map']
def setWBInitialCtrlTabPlacement():
	# (the player's palette shown first, as the original opens)
	if not any(c.isEnabled() for c in _ctrls.values()) and not oc4host.ui_in_advanced_start():
		_ctrls['player'].enabled = True
	_draw()
def initWBToolAdvancedStartControl():
	# (made anew after each purchase, Advanced_Start_DIRTY_BIT: folded or not as it was; the item chosen no
	# longer framed, though still the one placed, as seen in the original on Windows)
	was = _ctrls['advanced']
	c = _fresh('advanced')
	c.enabled = True
	c.folded, c.tabFirst = getattr(was, 'folded', False), getattr(was, 'tabFirst', 0)
	_picked.difference_update([p for p in _picked if p[0] == 'advanced'])
def getWBToolAdvancedStartTabCtrl(): return _ctrls['advanced']
def addWBAdvancedStartControlTabs():
	_asLists[:] = oc4host.ui_advanced_start_lists()
	_draw()


# Advanced Start's lists, by tab and list: [(id, help, button)] (the game core's, CvGameTextMgr's
# get...DataForAS). The script gives a place in a list and asks what is there: -1 past its end, as
# logged in the original on Windows (testgames/shots/pn50-advstart/lists.txt).
_asLists = []


def _asAt(tab, l, i):
	try:
		return _asLists[tab][l][i][0] if i >= 0 else -1
	except IndexError:
		return -1


def getASUnit(i): return _asAt(1, 0, i)
def getASBuilding(i): return _asAt(0, 2, i)
def getASRoute(i): return _asAt(2, 0, i)
def getASImprovement(i): return _asAt(2, 1, i)
def initWBToolEditCtrl(): _fresh('edit')
def getWBToolEditTabCtrl(): return _ctrls['edit']


def initWBToolEditCtrlTab(bUnit):
	"""The edit window's second tab, as the original's: a unit's promotions, a city's buildings (the
	city's religions, holy cities, corporations and headquarters are rows of its first tab)."""
	e = _ctrls['edit']
	e.unit = bool(bUnit)
	e.addTabSection(_text('TXT_KEY_WB_PROMOTIONS') or u'Promotions' if bUnit else _text('TXT_KEY_WB_BUILDINGS') or u'Buildings')
	e.enabled = True
	_draw()


def refreshWBEditCtrlReligionButtons(b): _draw()
def refreshWBEditCtrlCorporationButtons(b): _draw()
# The diplomacy mode's window (CvWorldBuilderDiplomacyScreen): a tab control, as
# the options screen's (oc4options.CyGTabCtrl, one window of tabs, centred).
_diplomacy = {'ctrl': None}


def initWBDiplomacyCtrl(szName, bStatic=True, bCloseButton=False):
	import oc4options
	_diplomacy['ctrl'] = oc4options.CyGTabCtrl(szName, bStatic, bCloseButton)
	# (its title bar has an x in Wine, though the script asks for no close button; it does as Exit)
	_diplomacy['ctrl']._close = 'WBDExitButton'


def getWBToolDiplomacyTabCtrl(): return _diplomacy['ctrl']


def destroyWBDiplomacyCtrl():
	ctrl, _diplomacy['ctrl'] = _diplomacy['ctrl'], None
	if ctrl is not None:
		ctrl.destroy()


def saveDiplomacySettings(): pass
def setDiplomacySettings(): pass


def isMouseOverGameSurface(): return bool(oc4host.ui_mouse_over_map())
def setFocusToCVG(): pass
def getWBSaveExtension(): return '.CivBeyondSwordWBSave'


class CyGFlyoutMenu(object):
	"""The flyout menu at the mouse (a plot's units, its city, ...)."""

	def __init__(self):
		self.items = []

	def addTextItem(self, szText, szModule, szFunction, iData):
		self.items.append((_u(szText), szModule, szFunction, iData))

	def show(self):
		global _flyout
		_flyout = self
		_draw()

	def destroy(self):
		global _flyout
		if _flyout is self:
			_flyout = None
		_draw()


_flyout = None


# ---------------------------------------------------------------- what a palette holds

def _art(tag):
	"""An interface art's file (CIV4ArtDefines_Interface), or '' (the item shows its name)."""
	try:
		return str(_cpe.CyArtFileMgr().getInterfaceArtInfo(tag).getPath())
	except Exception:
		return ''


def _items(ctrl):
	"""The active section's items: (list, index, button art, label, selected, help): help the widget
	type and data whose game core help the item shows (the original's palette: a unit's,
	building's, tech's, resource's... help), None its name."""
	gc = _gc
	W = _cpe.WidgetTypes
	wb = _wb()
	tab = ctrl.active
	out = []
	if ctrl.kind == 'player':
		try:
			current = wb.m_iNormalPlayerCurrentIndexes[tab]
		except Exception:
			current = -1
		if tab == 0:
			for i in range(gc.getNumUnitInfos()):
				out.append((0, i, gc.getUnitInfo(i).getButton(), gc.getUnitInfo(i).getDescription(), i == current, (W.WIDGET_PEDIA_JUMP_TO_UNIT, i)))
		elif tab == 1:
			# (as the original's list: a city first, then the buildings, one on: the script
			# places a city for 0 and building i - 1 for i)
			try:
				found = gc.getMissionInfo(_cpe.MissionTypes.MISSION_FOUND).getButton()
			except Exception:
				found = ''
			out.append((0, 0, found, u'City', current == 0, None))
			for i in range(gc.getNumBuildingInfos()):
				out.append((0, i + 1, gc.getBuildingInfo(i).getButton(), gc.getBuildingInfo(i).getDescription(), i + 1 == current, (W.WIDGET_PEDIA_JUMP_TO_BUILDING, i)))
		elif tab == 2:
			try:
				team = gc.getTeam(gc.getPlayer(wb.m_iCurrentPlayer).getTeam())
			except Exception:
				team = None
			for i in range(gc.getNumTechInfos()):
				out.append((0, i, gc.getTechInfo(i).getButton(), gc.getTechInfo(i).getDescription(), team is not None and team.isHasTech(i), (W.WIDGET_PEDIA_JUMP_TO_TECH, i)))
	elif ctrl.kind == 'map':
		try:
			current, currentList = wb.m_iNormalMapCurrentIndexes[tab], wb.m_iNormalMapCurrentList[tab]
		except Exception:
			current, currentList = -1, -1
		sel = lambda l, i: l == currentList and i == current
		if tab == 0:
			# (as the original's list: without the graphical only ones, which the script skips
			# when it counts its way to the improvement placed)
			k = 0
			for i in range(gc.getNumImprovementInfos()):
				info = gc.getImprovementInfo(i)
				if not info.isGraphicalOnly():
					out.append((0, k, info.getButton(), info.getDescription(), sel(0, k), None))
					k += 1
		elif tab == 1:
			for i in range(gc.getNumBonusInfos()):
				out.append((0, i, gc.getBonusInfo(i).getButton(), gc.getBonusInfo(i).getDescription(), sel(0, i), (W.WIDGET_PEDIA_JUMP_TO_BONUS, i)))
		elif tab == 2:
			# (as the original's list, seen in Wine: without the graphical only terrains, the peak
			# and the hill, which the plot types place; each list on rows of its own)
			for i in range(gc.getNumTerrainInfos()):
				if not gc.getTerrainInfo(i).isGraphicalOnly():
					out.append((0, i, gc.getTerrainInfo(i).getButton(), gc.getTerrainInfo(i).getDescription(), sel(0, i), (W.WIDGET_PEDIA_JUMP_TO_TERRAIN, i)))
			# (the plot types and the river with the original's own buttons)
			for i, (name, art) in enumerate(((u'Peak', 'WORLDBUILDER_PLOT_TYPE_MOUNTAIN'), (u'Hills', 'WORLDBUILDER_PLOT_TYPE_HILL'),
					(u'Flat', 'WORLDBUILDER_PLOT_TYPE_PLAINS'), (u'Water', 'WORLDBUILDER_PLOT_TYPE_OCEAN'))):
				out.append((1, i, _art(art), name, sel(1, i), None))
			k = 0
			for i in range(gc.getNumFeatureInfos()):
				info = gc.getFeatureInfo(i)
				for j in range(info.getNumVarieties()):
					# (each variety its own button, as the original's: the forest's leafy, evergreen
					# and snowy ones)
					try:
						button = oc4host.feature_variety_button(i, j) or info.getButton()
					except Exception:
						button = info.getButton()
					out.append((2, k, button, info.getDescription(), sel(2, k), (W.WIDGET_PEDIA_JUMP_TO_FEATURE, i)))
					k += 1
			for i in range(gc.getNumRouteInfos()):
				out.append((3, i, gc.getRouteInfo(i).getButton(), gc.getRouteInfo(i).getDescription(), sel(3, i), None))
			out.append((3, gc.getNumRouteInfos(), _art('WORLDBUILDER_RIVER_PLACEMENT'), u'River', sel(3, gc.getNumRouteInfos()), None))
		elif tab == 3:
			for i in range(gc.getMAX_CIV_PLAYERS()):
				p = gc.getPlayer(i)
				if p.isEverAlive():
					civ = gc.getCivilizationInfo(p.getCivilizationType())
					out.append((0, i, civ.getButton(), p.getCivilizationShortDescription(0), sel(0, i), None))
	elif ctrl.kind == 'advanced':
		try:
			current = (wb.m_iAdvancedStartCurrentList[tab], wb.m_iAdvancedStartCurrentIndexes[tab])
		except Exception:
			current = None
		for l, items in enumerate(_asLists[tab] if tab < len(_asLists) else ()):
			for i, (what, text, button) in enumerate(items):
				# (the script knows a city, population and culture by their own numbers 0, 1 and 2, not by
				# their places: the city alone is there until the first city)
				n = what if (tab, l) == (0, 0) else i
				out.append((l, n, button, text, (l, n) == current, None))
	elif ctrl.kind == 'edit':
		plot = getattr(wb, 'm_pActivePlot', 0)
		if not plot:
			return out
		if getattr(ctrl, 'unit', False):
			if tab == 1:
				try:
					unit = plot.getUnit(wb.m_iCurrentUnit)
				except Exception:
					unit = None
				for i in range(gc.getNumPromotionInfos()):
					out.append((0, i, gc.getPromotionInfo(i).getButton(), gc.getPromotionInfo(i).getDescription(), unit is not None and unit.isHasPromotion(i), (W.WIDGET_HELP_PROMOTION, i)))
		elif plot.isCity():
			city = plot.getPlotCity()
			if tab == 1:
				# (the free ones too: CvWorldBuilderScreen.getNumBuilding, which the original asks
				# through CvScreensInterface.WorldBuilderHasBuilding)
				for i in range(gc.getNumBuildingInfos()):
					out.append((0, i, gc.getBuildingInfo(i).getButton(), gc.getBuildingInfo(i).getDescription(), city.getNumBuilding(i) > 0, (W.WIDGET_PEDIA_JUMP_TO_BUILDING, i)))
			elif tab == 0:
				# (under the city's data, a row each: its religions, its holy cities, its
				# corporations, its headquarters)
				for row in ('religion', 'holy'):
					for i in range(gc.getNumReligionInfos()):
						on = city.isHasReligion(i) if row == 'religion' else city.isHolyCityByType(i)
						out.append((row, i, gc.getReligionInfo(i).getButton(), gc.getReligionInfo(i).getDescription(), on, (W.WIDGET_PEDIA_JUMP_TO_RELIGION, i)))
				for row in ('corp', 'hq'):
					for i in range(gc.getNumCorporationInfos()):
						on = city.isHasCorporation(i) if row == 'corp' else city.isHeadquartersByType(i)
						out.append((row, i, gc.getCorporationInfo(i).getButton(), gc.getCorporationInfo(i).getDescription(), on, (W.WIDGET_PEDIA_JUMP_TO_CORPORATION, i)))
	return out


def _chosen(ctrl, item):
	"""A palette's item clicked: as the original's palette tells the script."""
	import CvScreensInterface as si
	l, i = item[0], item[1]
	tab = ctrl.active
	_picked.add((ctrl.kind, tab))
	if ctrl.kind == 'player':
		si.WorldBuilderOnNormalPlayerBrushSelected((l, i, tab))
	elif ctrl.kind == 'map':
		si.WorldBuilderOnNormalMapBrushSelected((l, i, tab))
	elif ctrl.kind == 'advanced':
		si.WorldBuilderOnAdvancedStartBrushSelected((l, i, tab))
	elif ctrl.kind == 'edit':
		calls = {'religion': si.WorldBuilderOnWBEditReligionSelected, 'holy': si.WorldBuilderOnWBEditHolyCitySelected,
			'corp': si.WorldBuilderOnWBEditCorporationSelected, 'hq': si.WorldBuilderOnWBEditHeadquartersSelected}
		if l in calls:
			calls[l]((0, i, tab))
		else:
			si.WorldBuilderOnWBEditBrushSelected((l, i, tab))


# ---------------------------------------------------------------- drawing

def _add(name, choice=None):
	_widgets.append(name)
	if choice is not None:
		_choices[name] = choice
	return name


def _clear(screen):
	# (what the panels were scrolled to: a palette drawn again keeps it, as the original's,
	# whose palette is not rebuilt when an item is chosen; seen in the user's game 2026-12-12:
	# a unit chosen down the list sent the list back to its top)
	if _drawing[0] is not None:
		for name in _widgets:
			if name.startswith('OC4WBGrid'):
				w = screen._s.get(name)
				if w is not None:
					_scrolled[_drawing[0] + (name,)] = (getattr(w, 'offset', 0), getattr(w, 'hoffset', 0))
	_drawing[0] = None
	for name in _widgets:
		screen.deleteWidget(name)
	del _widgets[:]
	_choices.clear()


def _shown():
	for kind in ('edit', 'advanced', 'player', 'map'):
		c = _ctrls[kind]
		if c.isEnabled() and c.sections:
			return c
	return None


# The tool window, as the original's (measured on it at 1920 x 1080): at the top left, the
# theme's tool window frame and title bar, the tab control's tabs, under them the items in a
# scroll panel, seven to a row.
_WINDOW_INNER = '@GFC_Control_DefaultWindow_Style|GFC_CtrlTheme_Bitmap_Control_Window_Skin_Inner_Default'
_WINDOW_TITLE = '@|SF_CtrlTheme_Civ4_Control_Window_Skin_Tool_TitleBar_Full_Default'
# (resizable, its grip's dots at the bottom right, seen so in Wine, the palettes' and the edit window's)
_WINDOW_FRAME = '@SF_CtrlTheme_Civ4_Control_Window_ToolResize_InFrameBorder_Normal_Style|GFC_CtrlTheme_Bitmap_Control_Border_Skin_Full_Default'
# (the edit window is the theme's standard window, rounded, its title bar 28 high, seen so in Wine;
# the palettes' a tool window, its bar 20: BarThickness, Civ4Theme_Window.thm)
_EDIT_TITLE = '@|SF_CtrlTheme_Civ4_Control_Window_Skin_Standard_TitleBar_Full_Default'
_EDIT_FRAME = '@SF_CtrlTheme_Civ4_Control_Window_StandardResize_InFrameBorder_Normal_Style|GFC_CtrlTheme_Bitmap_Control_Border_Skin_Full_Default'
_TITLE_H = 20
_TAB_SKIN = '@GFC_CtrlTheme_Bitmap_Control_Tab_SkinStyle_Top_Begin_BaseLevel_Single|GFC_CtrlTheme_Bitmap_Control_Tab_Skin_Full_'
# The page under the tabs, its light line along them included, and a tab cut at its end (torn).
_TAB_STYLE = '@GFC_CtrlTheme_Bitmap_Control_Tab_SkinStyle_Top_Begin_BaseLevel_Single|'
_TAB_FRAME = _TAB_STYLE + 'GFC_CtrlTheme_Bitmap_Control_Tab_Skin_Frame_Default'
_TAB_CUT = _TAB_STYLE + 'GFC_CtrlTheme_Bitmap_Control_Tab_Skin_EndCut_'
# The tabs end 11 px from the window's right edge. When they do not fit there (the map mode's),
# as seen in Wine at 1600 x 900: the theme's End_Arrow_Indent (30, Civ4Theme_Tab.thm) is kept
# for two arrow buttons, and the tab after the last whole one shows up to there, narrowed to end
# there, its word cut. The arrows are the theme's tab arrows (12 x 25 each, the art
# Civ4/tab_arrows.tga 14 x 14 in their middle); an arrow with nothing more that way is grey.
_TAB_ARROWS = ('SF_CtrlTheme_Civ4_Control_Tab_Arrow_LeftButton_Style', 'SF_CtrlTheme_Civ4_Control_Tab_Arrow_RightButton_Style')
_TAB_END, _ARROW_INDENT, _ARROW_X, _ARROW_Y, _ARROW_H = 11, 30, (38, 26), 6, 25
_TITLES = {'player': 'TXT_KEY_WB_PLAYER_MODE', 'map': 'TXT_KEY_WB_MAP_MODE', 'edit': 'TXT_KEY_WB_WORLD_BUILDER_EDIT_CONTROL',
	'advanced': 'TXT_KEY_GAME_OPTION_ADVANCED_START'}
_WX, _WY, _WW = 0, 0, 315   # (seen in Wine at 1600 x 900: 315 wide in player and map mode)
# (a tab: as wide as its word and 23, the next 3 over it, so one dark line parts them; the chosen
# one over both its neighbours, a pixel lower, where it covers the light line under the tabs)
_TAB_X, _TAB_Y, _TAB_H = 12, 28, 31
_TAB_ROOM, _TAB_OVER, _TAB_WORD = 23, 3, 5
# (the tab page, 12 in at each side, and its inside, where the items are: the theme's FrameMargin 8
# and FrameExtent 1 over it, Civ4Theme_Tab.thm; seen so in Wine, the page 59 to 225 down)
_BODY_X, _BODY_Y, _BODY_IN = 12, 59, 8
_GRID_H = 149       # four rows and a half show, as the original's


def _place(kind):
	"""A palette's x, y, width and the height of its items: where it was dragged to, else where it opens.
	Advanced Start's at the bottom, 291 in, 498 wide and 174 high: measured on Windows at 1600 x 900."""
	if kind in _places:
		return _places[kind]
	if kind == 'advanced':
		return (290, _screen().getYResolution() - 175, 500, 89)
	return (_WX, _WY, _WW, _GRID_H)


def _text(key):
	try:
		return _u(_cpe.CyTranslator().getText(key, ()))
	except Exception:
		return u''


def _light(screen, name):
	# (a palette's picture lights up under the mouse, as in Wine)
	w = screen._s.get(name)
	if w is not None:
		w.hoverLight = True


def _style(screen, name, style):
	w = screen._s.get(name)
	if w is not None:
		w.style = style


def _draw():
	try:
		if not oc4host.ui_world_builder():
			return
		screen = _screen()
	except Exception:
		return
	_clear(screen)
	ctrl = _shown()
	general = _cpe.WidgetTypes.WIDGET_GENERAL
	if ctrl is not None and ctrl.kind == 'edit':
		_drawEdit(screen, ctrl)
	elif ctrl is not None:
		tabs = _tabWidths(ctrl)
		# (as the original's: as wide as the player mode's; the tabs that do not fit scrolled to
		# with the two arrows at the right, the map mode's)
		wx, wy, width, gridH = _place(ctrl.kind)
		body_w = width - 2 * _BODY_X
		items = _items(ctrl)
		body_h = (gridH if items or ctrl.kind == 'advanced' or ctrl.kind in _places else 0) + 2 * _BODY_IN + 1
		folded = getattr(ctrl, 'folded', False)
		height = _TITLE_H if folded else _BODY_Y + body_h + 10
		# (the window: its inside and its frame under the title bar, the title on the bar)
		_window(screen, wx, wy, width, height, _TITLE_H, _text(_TITLES.get(ctrl.kind, '')), 4, -1)
		_drags(screen, ctrl.kind, (wx, wy, width, height), _TITLE_H, None if folded else (_LEAST_W, _LEAST_H), _resizePalette)
		# (the title bar's button that folds the window up to the bar: the theme's glyph, 15 x 16,
		# as in Wine. Folded, only the title bar stays: seen on Windows.)
		_glyph(screen, 'OC4WBFold', ('fold', ctrl), 'CollapseRestoreButton' if folded else 'CollapseButton', wx + width - 19, wy + 2)
		if folded:
			tabs, items = [], []
		else:
			_panel(screen, 'OC4WBBody', wx + _BODY_X, wy + _BODY_Y, width - 2 * _BODY_X, body_h, _TAB_FRAME)
		if tabs:
			_tabStrip(screen, ctrl, wx, wy, width, _TAB_Y)
		if items and gridH >= 2 * _CELL / 3:
			_drawGrid(screen, ctrl, items, wx + _BODY_X + _BODY_IN, wy + _BODY_Y + _BODY_IN + 1, width - 2 * (_BODY_X + _BODY_IN), gridH)
	if _flyout is not None and _flyout.items:
		mx, my = 300, 200
		screen.addOwnPanel(_add('OC4WBFlyout'), u'', u'', True, False, mx, my, 240, 24 * len(_flyout.items) + 12, _cpe.PanelStyles.PANEL_STYLE_MAIN)
		for k, item in enumerate(_flyout.items):
			screen.setText(_add('OC4WBFly%d' % k, ('fly', item)), 'Background', item[0], 0, mx + 10, my + 8 + 24 * k, -0.3, _cpe.FontTypes.GAME_FONT, general, -1, -1)


# Where a tool's window was dragged to and how big: by tool, as long as the program runs (in Wine
# each keeps its own from one use of the tool to the next): a palette's x, y, width and the height
# of its items; the edit window's x, y and how much wider and higher than its contents need.
_places = {}
# (the smallest a window goes, about, in Wine)
_LEAST_W, _LEAST_H = 166, 62
_EDIT_LEAST = (166, 60)  # (the edit window's: measured on Windows, testgames/shots/pn50-wbsmall)
_editNeeds = [0, 0]      # the edit window's width and height as it opens


def _drags(screen, key, rect, bar, smallest, call):
	"""The window's title bar to move it by, its edges and grip to resize it."""
	x, y, w, h = rect
	oc4screens.windowDrags(screen, 'wb' + key, x, y, w, h, bar, smallest, lambda to: call(key, rect, to))
	for sides in ('m', 't', 'l', 'r', 'b', 'rb'):
		_add('OC4Drag_%s_wb%s' % (sides, key))


def _resizePalette(key, was, to):
	x, y, w, h = _place(key)
	_places[key] = (to[0], to[1], to[2], max(0, h + to[3] - was[3]))
	_draw()


def _resizeEdit(key, was, to):
	_places[key] = (to[0], to[1], to[2] - _editNeeds[0], to[3] - _editNeeds[1])
	_draw()


def _panel(screen, name, x, y, w, h, style):
	screen.addOwnPanel(_add(name), u'', u'', True, False, x, y, w, h, _cpe.PanelStyles.PANEL_STYLE_MAIN)
	_style(screen, name, style)


def _window(screen, x, y, w, h, bar, title, tx, ty, frame=_WINDOW_FRAME, top=_WINDOW_TITLE):
	"""A tool window: its inside and its frame under its title bar, and its title."""
	if h > bar:
		# (the glass inside the border's margin, GFC_Control_Border_Size_Margin of its style)
		_panel(screen, 'OC4WBWindow', x + 12, y + bar + 8, w - 24, h - bar - 8 - (10 if frame == _WINDOW_FRAME else 15), _WINDOW_INNER)
		_panel(screen, 'OC4WBFrame', x, y + bar, w, h - bar, frame)
	_panel(screen, 'OC4WBTitleBar', x, y, w, bar, top)
	if title:
		screen.setLabel(_add('OC4WBTitle'), 'Background', u'<font=3b>' + title + u'</font>', 1 << 0, x + tx, y + ty, -0.3,
			_cpe.FontTypes.TITLE_FONT, _cpe.WidgetTypes.WIDGET_GENERAL, -1, -1)
		screen.setStyle('OC4WBTitle', '__stone')


def _glyph(screen, name, choice, button, x, y):
	screen.setButtonGFC(_add(name, choice), u'', '', x, y, 15, 16, _cpe.WidgetTypes.WIDGET_GENERAL, -1, -1, _cpe.ButtonStyles.BUTTON_STYLE_STANDARD)
	screen.setStyle(name, 'SF_CtrlTheme_Civ4_Control_TitleBar_Standard_%s_Normal_Style' % button)


def _tabWidths(ctrl):
	"""Each tab's name and width (its word and _TAB_ROOM)."""
	tabs = []
	for name in ctrl.sections:
		try:
			w = int(oc4screens._textWidth(name, 3))
		except Exception:
			w = 9 * len(name)
		tabs.append((name, w + _TAB_ROOM))
	return tabs


def _tabStrip(screen, ctrl, wx, wy, width, ty, bottom=None):
	"""A window's tabs, each as wide as its word; where they do not all fit, the one that does not
	fit whole torn at the arrows, which move the strip. `bottom`: cut there (a window made low)."""
	general = _cpe.WidgetTypes.WIDGET_GENERAL
	first = len(_widgets)
	tabs = _tabWidths(ctrl)
	cut = wx + width - _TAB_END
	scroll = wx + _TAB_X + sum(tw - _TAB_OVER for name, tw in tabs) > cut
	if scroll:
		cut -= _ARROW_INDENT
	at = min(getattr(ctrl, 'tabFirst', 0), len(tabs) - 1) if scroll else 0
	x = wx + _TAB_X
	strip, more = [], False
	for i, (name, tw) in enumerate(tabs):
		if i < at:
			continue
		if scroll and x >= cut:
			more = True
			break
		part = scroll and x + tw > cut
		more = more or part
		# (clicking the cut one also moves the strip a tab on, as seen in Wine: Terrains then whole)
		strip.append((i, name, x, wy + ty, tw, ('tab', ctrl, i, part), cut if part else None))
		x += tw - _TAB_OVER
	_drawTabs(screen, ctrl, strip)
	if scroll:
		for k, d in enumerate((-1, 1)):
			b = _add('OC4WBTabScroll%d' % k, ('tabscroll', ctrl, d, len(tabs)))
			screen.setButtonGFC(b, u'', '', wx + width - _ARROW_X[k], wy + ty + _ARROW_Y, 14, _ARROW_H, general, -1, -1,
				_cpe.ButtonStyles.BUTTON_STYLE_STANDARD)
			_style(screen, b, _TAB_ARROWS[k])
			screen.enable(b, at > 0 if d < 0 else more)
	if bottom is not None and bottom < wy + ty + _TAB_H:
		_cutTo(screen, _widgets[first:], (wx, wy, wx + width, bottom))


def _cutTo(screen, names, rect):
	"""Widgets shown (and clicked) only in this part of the screen."""
	for name in names:
		w = screen._s.get(name)
		if w is not None:
			w.clipRect = oc4screens._clipTo(w.clipRect, rect)


def _into(screen, panel, names):
	"""Widgets made at their places on the screen, put into a scroll panel there: it scrolls them."""
	to = screen._s.get(panel)
	held = [w for w in [screen._s.get(name) for name in names] if w is not None and w.mode == 'abs']
	for w in sorted(held, key=lambda w: w.seq):
		screen._s.order.remove(w.name)
		w.parent, w.mode = to.name, 'rel'
		w.x, w.y = w.x - to.x, w.y - to.y
		# (after the panel, or that would lie over them for the mouse)
		screen._s.seq += 1
		w.seq = screen._s.seq
		to.children.append(w.name)


def _drawTabs(screen, ctrl, strip):
	"""The tabs (number, word, place, width, what a click does, where one is cut): the chosen one
	last. Lit under the mouse, as the theme's and as seen in Wine (map-bonuses.png)."""
	general = _cpe.WidgetTypes.WIDGET_GENERAL
	for i, name, x, y, w, choice, cut in sorted(strip, key=lambda t: t[0] == ctrl.active):
		on = i == ctrl.active
		skin = _TAB_SKIN if cut is None else _TAB_CUT
		tab = _add('OC4WBTabBack%d' % i, choice)
		screen.setButtonGFC(tab, u'', '', x, y + (1 if on else 0), w if cut is None else cut - x, _TAB_H, general, -1, -1, _cpe.ButtonStyles.BUTTON_STYLE_STANDARD)
		_style(screen, tab, skin + ('Select|' if on else 'Default|') + skin.split('|')[1] + ('SelectRollover' if on else 'Rollover'))
		word = _add('OC4WBTab%d' % i, choice)
		screen.setText(word, 'Background', name, 1 << 0, x + (_TAB_ROOM + 1) / 2 - 2, y + _TAB_WORD, -0.3, _cpe.FontTypes.GAME_FONT, general, -1, -1)
		screen.setStyle(word, '__stone')
		widget = screen._s.get(word)
		if cut is not None and widget is not None:
			widget.clipRect = (x, y, cut - 6, y + _TAB_H)  # (EndCut_ClipMargin)


def _item(screen, ctrl, item, k, parent, cx, cy):
	"""One item: its button (on the highlight when chosen), its help as the original's palette
	shows it under the mouse: the game's help of what it places, else its name as a link."""
	general = _cpe.WidgetTypes.WIDGET_GENERAL
	# (the player mode's Technologies: a tech the player knows framed in yellow, as the original's,
	# seen in Wine; an image check box that is on with the highlight BUTTON_HILITE_SQUARE
	# (Button_SELECT.dds), the art CvWorldBuilderScreen.py gives its tool buttons' check boxes.
	# The item chosen in a palette, the brush, is framed the same: seen in Wine, the Settler
	# chosen in the player mode's Units, testgames/shots/wine-wb/pl-settler-chosen.png)
	# Until one is chosen, none is framed (Wine, wb-open.png: the script's index starts at the
	# first item, but the original frames nothing).
	# The edit window frames what the unit or the city has (its promotions, buildings, religions,
	# corporations) the same way: not seen in our Wine pictures, taken from the known techs' frame.
	known = item[4] and (ctrl.kind == 'edit' or (ctrl.kind == 'player' and ctrl.active == 2) or (ctrl.kind, ctrl.active) in _picked)
	name = 'OC4WBItem%d' % k
	# (a picture placed in a panel is drawn a pixel in from its sides)
	edge = 1
	if known and item[2]:
		screen.addCheckBoxGFCAt(parent, _add(name, ('item', ctrl, item)), item[2], _art('BUTTON_HILITE_SQUARE'), cx - edge, cy - edge, _ICON + 2 * edge, _ICON + 2 * edge, general, -1, -1,
			_cpe.ButtonStyles.BUTTON_STYLE_LABEL)
		_light(screen, name)
		screen.setState(name, True)
	elif item[2]:
		screen.setImageButtonAt(_add(name, ('item', ctrl, item)), parent, item[2], cx - edge, cy - edge, _ICON + 2 * edge, _ICON + 2 * edge, general, -1, -1)
		_light(screen, name)
	else:
		screen.setTextAt(_add(name, ('item', ctrl, item)), parent, item[3][:6], 0, cx, cy + 8, -0.3, _cpe.FontTypes.SMALL_FONT, general, -1, -1)
	w = screen._s.get(name)
	if w is not None:
		if item[5]:
			w.helpWidget = (int(item[5][0]), int(item[5][1]), -1)
		else:
			w.help = _u(item[3]) if ctrl.kind == 'advanced' else u'<link=literal>' + _u(item[3]) + u'</link>'


def _gridPlaces(items, columns):
	"""Each item's column and row: a section's lists each start a row of their own, as the
	original's Terrains tab (seen in Wine: the terrains, the plot types, the features, then the
	routes and the river, each on new rows)."""
	places, row, col, last = [], 0, 0, None
	for item in items:
		if last is not None and (item[0] != last or col >= columns):
			row, col = row + 1, 0
		places.append((col, row))
		col, last = col + 1, item[0]
	return places


def _drawGrid(screen, ctrl, items, x, y, w, h, k0=0):
	"""Items in a scroll panel: as many to a row as fit beside its scroll bar (seven, until it is
	made wider), or, when they fit without one, beside nothing (the original's: the map mode's
	improvements eight)."""
	grid = _add('OC4WBGrid%d' % k0)
	screen.addScrollPanel(grid, u'', x, y, w, h, _cpe.PanelStyles.PANEL_STYLE_EXTERNAL)
	_drawing[0] = (ctrl.kind, ctrl.active)
	at = _scrolled.get(_drawing[0] + (grid,))
	panel = screen._s.get(grid)
	if panel is not None:
		panel.inset, panel.bar, panel.below, panel.view = 2, '__narrow', _GRID_BELOW, False
		if at:
			panel.offset, panel.hoffset = at
	columns = max(1, (w - 6) / _CELL)
	places = _gridPlaces(items, columns)
	if places and (places[-1][1] + 1) * _CELL > h - 6:
		# (eight in the edit window as it opens, thirteen in Advanced Start's: seen on Windows)
		columns = max(1, (w - (16 if ctrl.kind == 'advanced' else 26)) / _CELL)
		places = _gridPlaces(items, columns)
	for k, item in enumerate(items):
		_item(screen, ctrl, item, k0 + k, grid, places[k][0] * _CELL, places[k][1] * _CELL)


# The edit window (a unit's or a city's), as the original's (measured in Wine at 1600 x 900): in
# the middle of the screen, the standard window's rounded frame and a title bar with a close box;
# two tabs; its controls 23 in, one under the other: an edit box, a pull down or a spin box 24 high, 8
# apart; a label 21 high; a button 26; under a city's, its religions, holy cities, corporations
# and headquarters, a row each, 34 apart. A spin box is as wide as its longest value needs.
_EDIT_W = {True: 340, False: 312}  # a unit's, a city's
_EDIT_TITLE_H, _EDIT_BODY_Y, _EDIT_TOP = 28, 67, 79
_EDIT_ROW, _EDIT_ICON = 34, 30
_EDIT_INNER = '@GFC_Control_StandardEdit_Style|GFC_CtrlTheme_Bitmap_Control_Edit_Skin_Inner_Default'
_EDIT_BORDER = '@SF_CtrlTheme_Civ4_Control_Edit_Standard_Border_Style|GFC_CtrlTheme_Bitmap_Control_Border_Skin_Full_Inactive'
_SPIN_INNER = '@SF_CtrlTheme_Civ4_Control_SpinBox_Edit_Style|GFC_CtrlTheme_Bitmap_Control_Edit_Skin_Inner_Default'
_SPIN_BORDER = '@SF_CtrlTheme_Civ4_Control_SpinBox_Edit_Border_Style|GFC_CtrlTheme_Bitmap_Control_Border_Skin_Full_Default'
_SPIN_UP = 'SF_CtrlTheme_Civ4_Control_SpinBox_UpButton_Style'
_SPIN_DOWN = 'SF_CtrlTheme_Civ4_Control_SpinBox_DownButton_Style'
_BUTTON_WORD = 3
_CONTROL_H = {'label': 21, 'edit': 24, 'dropdown': 24, 'spinner': 24, 'button': 26}


def _gapAfter(controls, n):
	if controls[n][0] == 'label' or n + 1 >= len(controls):
		return 0
	# (over and under a pull down 1 less, as in the unit's window in Wine)
	if controls[n + 1][0] == 'button':
		return 6
	return 7 if 'dropdown' in (controls[n][0], controls[n + 1][0]) else 8


def _controlsHeight(controls):
	return sum(_CONTROL_H.get(c[0], 0) + _gapAfter(controls, n) for n, c in enumerate(controls))


def _spinWidth(c):
	"""(a spin box: as wide as the longer of its lowest and highest values, 35 + 11 a figure)"""
	return 35 + 11 * max(len('%d' % int(c[4])), len('%d' % int(c[5])))


def _itemsOf(ctrl, tab):
	active, ctrl.active = ctrl.active, tab
	try:
		return _items(ctrl)
	finally:
		ctrl.active = active


def _drawEdit(screen, ctrl):
	unit = bool(getattr(ctrl, 'unit', False))
	controls = ctrl.controls[0] if ctrl.controls else []
	rows = [] if unit else _itemsOf(ctrl, 0)
	nrows = len(set(item[0] for item in rows))
	height = _EDIT_TOP + _controlsHeight(controls) + (6 + (nrows - 1) * _EDIT_ROW + _EDIT_ICON + 18 if nrows else 20) + 7
	width = _EDIT_W[unit]
	try:
		RW, RH = screen.getXResolution(), screen.getYResolution()
	except Exception:
		RW, RH = 1600, 900
	wx, wy = (RW - width) / 2, max(0, (RH - height + 1) / 2)
	_editNeeds[:] = [width, height]
	if 'edit' in _places:
		wx, wy, wider, higher = _places['edit']
		width, height = max(_EDIT_LEAST[0], width + wider), max(_EDIT_LEAST[1], height + higher)
	extra = height - _editNeeds[1]
	_window(screen, wx, wy, width, height, _EDIT_TITLE_H, _shortened(_text(_TITLES['edit']), width - 40), 12, 1, _EDIT_FRAME, _EDIT_TITLE)
	_drags(screen, 'edit', (wx, wy, width, height), _EDIT_TITLE_H, _EDIT_LEAST, _resizeEdit)
	# (the title bar's x: the theme's close glyph, win_glyphs.tga, 15 x 16, as in Wine)
	_glyph(screen, 'OC4WBClose', ('close',), 'CloseButton', wx + width - 15 - 12, wy + 5)
	# (its page ends 14 above the window's end, its tabs 11: cut there in a window made lower)
	if height - 14 > _EDIT_BODY_Y:
		_panel(screen, 'OC4WBBody', wx + _BODY_X, wy + _EDIT_BODY_Y, width - 2 * _BODY_X, max(24, height - _EDIT_BODY_Y - 14), _TAB_FRAME)
		_cutTo(screen, ['OC4WBBody'], (wx, wy, wx + width, wy + height - 14))
	_tabStrip(screen, ctrl, wx, wy, width, _EDIT_BODY_Y - (_BODY_Y - _TAB_Y), wy + height - 11)
	if ctrl.active == 0:
		_drawEditData(screen, ctrl, controls, rows, nrows, wx, wy, width, height, extra)
	else:
		items = _itemsOf(ctrl, ctrl.active)
		if items and height - _EDIT_BODY_Y - 14 - 2 * _BODY_IN > 4:
			_drawGrid(screen, ctrl, items, wx + _BODY_X + _BODY_IN, wy + _EDIT_BODY_Y + _BODY_IN + 1, width - 2 * (_BODY_X + _BODY_IN), height - _EDIT_BODY_Y - 14 - 2 * _BODY_IN - 1)


def _shortened(text, room):
	"""A title as much as fits, and three dots, as the original's ("World Builder Edit Co...")."""
	def wide(t):
		return oc4screens._textWidth(u'<font=3b>' + t + u'</font>', 3)
	if wide(text) <= room:
		return text
	while text and wide(text + u'...') > room:
		text = text[:-1]
	return text + u'...'


# The edit window made smaller than its contents need, measured on Windows (testgames/shots/
# pn50-wbsmall): what is missing in height its spin boxes and its rows of pictures give, kept as
# high as each other, until nothing of them is left; a spin box is cut at its bottom, a row scrolls.
# Then, or when it is narrower than its pull downs (which stay as wide as they opened), its
# contents scroll in what there is between its edges, with a bar below, at the right, or both.
_SPIN_CELL, _SPIN_LEFT = 32, 2
_BAR = 16


def _shares(missing, nspins, nrows):
	"""How high each spin box's place and each row is, and what is still missing."""
	cells = [[_SPIN_CELL, _SPIN_LEFT] for i in range(nspins)] + [[_EDIT_ROW, 0] for i in range(nrows)]
	while missing > 0:
		free = [c for c in cells if c[0] > c[1]]
		if not free:
			break
		highest = max([c[0] for c in free])
		for c in free:
			if c[0] == highest and missing > 0:
				c[0] -= 1
				missing -= 1
	high = [c[0] for c in cells]
	return high[:nspins], high[nspins:], missing


def _drawEditData(screen, ctrl, controls, rows, nrows, wx, wy, width, height, extra):
	"""The edit window's first tab: its controls, and a city's rows of pictures under them."""
	# (where its contents show)
	x0, y0, x1, y1 = wx + 19, wy + 75, wx + width - 20, wy + height - 20
	if y1 - y0 < 4:
		return
	spins = [c for c in controls if c[0] == 'spinner']
	# (the narrowest its controls go: the width they open with when it has pull downs; without, a
	# city's, they go on narrower: here until the widest spin box, our own choice)
	if [c for c in controls if c[0] == 'dropdown']:
		least = _editNeeds[0] - 46
	else:
		least = max([_spinWidth(c) for c in spins] + [80])
	across = down = False
	for i in range(3):
		spinHigh, rowHigh, missing = _shares(-(extra - (_BAR if across else 0)), len(spins), nrows)
		down = missing > 0
		over = least + 7 > x1 - x0 - (_BAR if down else 0)
		if over == across:
			break
		across = over
	cx, cw = wx + 23, max(least, width - 46 - (_BAR if down else 0))
	first = len(_widgets)
	y = _drawControls(screen, ctrl, controls, cx, wy + _EDIT_TOP, cw, max(0, extra - (_BAR if across else 0)), spinHigh) + 6
	row, k, prev = -1, 0, None
	for item in rows:
		if item[0] != prev:
			if row >= 0:
				y += rowHigh[row]
			row, k, prev = row + 1, 0, item[0]
			high, parent = rowHigh[row], 'Background'
			if 4 < high < _EDIT_ROW:
				parent = _add('OC4WBRow%d' % row)
				screen.addScrollPanel(parent, u'', cx - 2, y - 1, cw + 5, high - 2, _cpe.PanelStyles.PANEL_STYLE_EXTERNAL)
				panel = screen._s.get(parent)
				panel.inset, panel.bar, panel.view, panel.sideways = 0, '__narrow', False, False
		if parent != 'Background':
			_item(screen, ctrl, item, 1000 + row * 100 + k, parent, 1 + k * _EDIT_ROW, 1)
		elif high >= _EDIT_ROW:
			_item(screen, ctrl, item, 1000 + row * 100 + k, parent, cx - 1 + k * _EDIT_ROW, y)
		k += 1
	if not (across or down):
		return
	inside = _widgets[first:]
	_drawing[0] = (ctrl.kind, ctrl.active)
	name = _add('OC4WBGridEdit')
	screen.addScrollPanel(name, u'', x0, y0, x1 - x0, y1 - y0, _cpe.PanelStyles.PANEL_STYLE_EXTERNAL)
	panel = screen._s.get(name)
	panel.inset, panel.view, panel.below, panel.corner = 0, False, _BAR if across else 4, True
	panel.offset, panel.hoffset = _scrolled.get(_drawing[0] + (name,), (0, 0))
	# (a place as wide and as high as all of it, so that the last of it can be scrolled clear of the bars)
	screen.addPanel(_add('OC4WBRoom'), u'', u'', True, False, x0, y0, cx + cw + 3 - x0 + (_BAR if down else 0), 1, _cpe.PanelStyles.PANEL_STYLE_EMPTY)
	_into(screen, name, inside + ['OC4WBRoom'])
	_cutTo(screen, inside, (x0, y0, x1 - (_BAR if down else 0), y1 - (_BAR if across else 0)))


def _editSkin(screen, k, x, y, w, more, *styles):
	"""An edit box's dark inside and its light rim, the theme's (the box over them only its text)."""
	for n, style in enumerate(styles):
		d = 0 if n else 3  # (the rim's light line is 3 inside its rectangle: the inside kept in it)
		_panel(screen, 'OC4WBEditSkin%d_%d' % (k, n), x + d, y + d, w - 2 * d, 31 + more - 2 * d, style)


def _drawControls(screen, ctrl, controls, x, y, width, extra, spinHigh):
	"""(`extra`: the height the window has to spare, which its edit boxes, spin boxes and button
	share; its labels and pull downs stay as high as they are: seen in Wine; `spinHigh`: how high
	each spin box's place is, less in a window made lower)"""
	spin = -1
	stretch = [k for k, c in enumerate(controls) if c[0] in ('edit', 'spinner', 'button')]
	general = _cpe.WidgetTypes.WIDGET_GENERAL
	font = _cpe.FontTypes.GAME_FONT
	for k, c in enumerate(controls):
		kind = c[0]
		more = extra / len(stretch) + (1 if stretch.index(k) < extra % len(stretch) else 0) if k in stretch else 0
		if kind == 'label':
			screen.setText(_add('OC4WBCtl%d' % k), 'Background', c[1], 0, x - 5, y - 6, -0.3, font, general, -1, -1)
		elif kind == 'edit':
			name = _add('OC4WBEdit%d' % k, ('edit', c[2], c[3]))
			_editSkin(screen, k, x - 3, y - 3, width + 6, more, _EDIT_INNER, _EDIT_BORDER)
			screen.addEditBoxGFC(name, x, y, width, 24 + more, general, -1, -1, font)
			screen.setStyle(name, '__bare')
			screen.setEditBoxString(name, c[1])
		elif kind == 'button':
			name = _add('OC4WBCtl%d' % k, ('call', c[2], c[3], ()))
			screen.setButtonGFC(name, u'', '', x - 3, y - 2, width + 6, 32 + more, general, -1, -1, _cpe.ButtonStyles.BUTTON_STYLE_STANDARD)
			# (its word 26 right of the middle, in both edit windows in Wine)
			word = _add('OC4WBCtlWord%d' % k, ('call', c[2], c[3], ()))
			wide = int(oc4screens._textWidth(c[1], 3))
			screen.setText(word, 'Background', c[1], 1 << 0, x + (width - wide + 1) / 2 + 24, y + _BUTTON_WORD + more / 2, -0.3, _cpe.FontTypes.GAME_FONT, general, -1, -1)
			screen.setStyle(word, '__stone')
		elif kind == 'dropdown':
			name = _add('OC4WBDrop%d' % k, ('drop', c[3], c[4]))
			# (the combo box is 31 high, its stone the middle 24: the stone on this control's place)
			screen.addDropDownBoxGFC(name, x - 3, y - 3, width + 6, general, -1, -1, font)
			for i, choice in enumerate(c[2]):
				screen.addPullDownString(name, choice, i, i, i == c[5])
		elif kind == 'spinner':
			# (an edit box with the value, its up and down buttons at its right)
			sw = _spinWidth(c)
			spin += 1
			less = _SPIN_CELL - spinHigh[spin]
			y -= less
			first = len(_widgets)
			if less >= 27:
				y += _CONTROL_H[kind] + more + _gapAfter(controls, k)
				continue
			y += less
			name = _add('OC4WBEdit%d' % k, ('spinedit', ctrl, k))
			_editSkin(screen, k, x - 3, y - 3, sw - 15, more, _SPIN_INNER, _SPIN_BORDER)
			screen.addEditBoxGFC(name, x, y, sw - 21, 24, general, -1, -1, font)
			screen.setStyle(name, '__bare')
			screen.setEditBoxString(name, u'%d' % int(c[7]))
			w = screen._s.get(name)
			if w is not None:
				w.allowed = u'-0123456789'
			for part, d, style, by in (('OC4WBPlus%d', 1, _SPIN_UP, y - 3 + more / 2), ('OC4WBMinus%d', -1, _SPIN_DOWN, y + 12 + more / 2)):
				b = _add(part % k, ('spin', ctrl, k, d))
				screen.setButtonGFC(b, u'', '', x + sw - 21, by, 25, 15, general, -1, -1, _cpe.ButtonStyles.BUTTON_STYLE_STANDARD)
				_style(screen, b, style)
			if less:
				_cutTo(screen, _widgets[first:], (x - 3, y - 3, x + sw + 10, y + 27 - less))
				y -= less
		y += _CONTROL_H.get(kind, 0) + more + _gapAfter(controls, k)
	return y


def editDone(name, text):
	"""Enter in one of the edit window's edit boxes: the script told, as the original's."""
	choice = _choices.get(name)
	if choice is None:
		return
	if choice[0] == 'edit':
		_call(choice[1], choice[2], (_u(text),))
	elif choice[0] == 'spinedit':
		ctrl, k = choice[1], choice[2]
		c = list(ctrl.controls[0][k])
		try:
			value = int(text)
		except ValueError:
			value = int(c[7])
		c[7] = max(c[4], min(c[5], value))
		ctrl.controls[0][k] = tuple(c)
		_call(c[2], c[3], (int(c[7]),))
	_draw()


# ---------------------------------------------------------------- input

def handleInput(argsList):
	"""A click on one of the palettes' widgets (oc4screens' input tuple: notify, data, ..., the
	function name at 5, the id at 3)."""
	notify, data, function, wid = argsList[0], argsList[1], argsList[5], argsList[3]
	name = '%s%d' % (function, wid) if function in ('OC4WBTab', 'OC4WBTabBack', 'OC4WBItem', 'OC4WBFly', 'OC4WBCtl', 'OC4WBDrop', 'OC4WBMinus', 'OC4WBPlus', 'OC4WBEdit', 'OC4WBTabScroll') else function
	choice = _choices.get(name)
	if choice is None:
		return 1
	what = choice[0]
	if what == 'tab':
		choice[1].active = choice[2]
		if len(choice) > 3 and choice[3]:
			choice[1].tabFirst = getattr(choice[1], 'tabFirst', 0) + 1
	elif what == 'tabscroll':
		ctrl = choice[1]
		ctrl.tabFirst = max(0, min(choice[3] - 1, getattr(ctrl, 'tabFirst', 0) + choice[2]))
	elif what == 'item':
		_chosen(choice[1], choice[2])
	elif what == 'fly':
		item = choice[1]
		global _flyout
		_flyout = None
		_call(item[1], item[2], (item[3],))
	elif what == 'call':
		_call(choice[1], choice[2], choice[3])
	elif what == 'drop':
		if notify == 11:  # NOTIFY_LISTBOX_ITEM_SELECTED
			_call(choice[1], choice[2], (int(data),))
	elif what == 'spin':
		ctrl, k, d = choice[1], choice[2], choice[3]
		c = list(ctrl.controls[0][k])
		c[7] = max(c[4], min(c[5], c[7] + d * c[6]))
		ctrl.controls[0][k] = tuple(c)
		_call(c[2], c[3], (int(c[7]),))
	elif what in ('edit', 'spinedit'):
		return 1  # (a click into it: it takes the keys; Enter tells the script, editDone)
	elif what == 'fold':
		choice[1].folded = not getattr(choice[1], 'folded', False)
	elif what == 'close':
		_closeEdit()
	_draw()
	return 1


def _closeEdit():
	"""The edit window's close box: the window gone, the palette of the mode back."""
	_ctrls['edit'].destroy()
	wb = _wb()
	try:
		wb.m_bCtrlEditUp = False
		(_ctrls['map'] if wb.m_bNormalMap else _ctrls['player']).enabled = True
	except Exception:
		_ctrls['player'].enabled = True


def widgetClicked(widget, iData1, iData2):
	"""The WorldBuilder's own buttons (WIDGET_WB_...), as the executable answers them."""
	import CvScreensInterface as si
	W = _cpe.WidgetTypes
	calls = {
		W.WIDGET_WB_ALL_PLOTS_BUTTON: si.WorldBuilderAllPlotsCB, W.WIDGET_WB_LANDMARK_BUTTON: si.WorldBuilderLandmarkCB,
		W.WIDGET_WB_ERASE_BUTTON: si.WorldBuilderEraseCB, W.WIDGET_WB_EXIT_BUTTON: si.WorldBuilderExitCB,
		W.WIDGET_WB_UNIT_EDIT_BUTTON: si.WorldBuilderToggleUnitEditCB, W.WIDGET_WB_CITY_EDIT_BUTTON: si.WorldBuilderToggleCityEditCB,
		W.WIDGET_WB_NORMAL_PLAYER_TAB_MODE_BUTTON: si.WorldBuilderNormalPlayerTabModeCB, W.WIDGET_WB_NORMAL_MAP_TAB_MODE_BUTTON: si.WorldBuilderNormalMapTabModeCB,
		W.WIDGET_WB_REVEAL_TAB_MODE_BUTTON: si.WorldBuilderRevealTabModeCB, W.WIDGET_WB_DIPLOMACY_MODE_BUTTON: si.WorldBuilderDiplomacyModeCB,
		W.WIDGET_WB_REVEAL_ALL_BUTTON: si.WorldBuilderRevealAllCB, W.WIDGET_WB_UNREVEAL_ALL_BUTTON: si.WorldBuilderUnRevealAllCB,
	}
	if widget == W.WIDGET_WB_SAVE_BUTTON:
		_save()
	elif widget == W.WIDGET_WB_LOAD_BUTTON:
		_cpe.CyInterface().addImmediateMessage(u'Loading a scenario: start it from the command line (--map <file>.CivBeyondSwordWBSave)', '')
	elif widget in calls:
		calls[widget]()
	_draw()


def widgetHelp(widget, iData1, iData2):
	"""The help the original shows for the WorldBuilder's own buttons (WIDGET_WB_...); u'' for any
	other widget. Each was seen in the running original under Wine (every button hovered) and is the
	game's text that says exactly that. Where two keys say the same in English (Save,
	Load, Player Mode, Map Mode) the one named for the button or its action is used; the screen
	can't tell them apart."""
	W = _cpe.WidgetTypes
	keys = {
		W.WIDGET_WB_SAVE_BUTTON: 'TXT_KEY_ACTION_SAVE', W.WIDGET_WB_LOAD_BUTTON: 'TXT_KEY_ACTION_LOAD',
		W.WIDGET_WB_ALL_PLOTS_BUTTON: 'TXT_KEY_WB_CHANGE_ALL_PLOTS', W.WIDGET_WB_ERASE_BUTTON: 'TXT_KEY_WB_ERASE_PLOTS',
		W.WIDGET_WB_LANDMARK_BUTTON: 'TXT_KEY_WB_LANDMARK_PLOTS', W.WIDGET_WB_EXIT_BUTTON: 'TXT_KEY_WB_EXIT',
		W.WIDGET_WB_UNIT_EDIT_BUTTON: 'TXT_KEY_WB_EDIT_UNIT', W.WIDGET_WB_CITY_EDIT_BUTTON: 'TXT_KEY_WB_EDIT_CITY',
		W.WIDGET_WB_NORMAL_PLAYER_TAB_MODE_BUTTON: 'TXT_KEY_WB_NORMAL_PLAYER', W.WIDGET_WB_NORMAL_MAP_TAB_MODE_BUTTON: 'TXT_KEY_WB_NORMAL_MAP',
		W.WIDGET_WB_REVEAL_TAB_MODE_BUTTON: 'TXT_KEY_WB_REVEAL_TILE', W.WIDGET_WB_REVEAL_ALL_BUTTON: 'TXT_KEY_WB_REVEAL_ALL',
		W.WIDGET_WB_UNREVEAL_ALL_BUTTON: 'TXT_KEY_WB_UNREVEAL_ALL', W.WIDGET_WB_REGENERATE_MAP: 'TXT_KEY_WB_REGENERATE_MAP',
		W.WIDGET_WB_DIPLOMACY_MODE_BUTTON: 'TXT_KEY_WB_DIPLOMACY',
	}
	key = keys.get(widget)
	return _text(key) if key else u''


def _save():
	"""The world as a WorldBuilder save (CvWBInterface.writeDesc), into the original's folder of
	them: Documents\\My Games\\Beyond the Sword\\Saves\\WorldBuilder, named by the time."""
	import os, time
	import CvWBInterface
	try:
		folder = os.path.join(os.path.dirname(os.path.dirname(oc4host.profile_path())), 'Beyond the Sword', 'Saves', 'WorldBuilder')
		if not os.path.isdir(folder):
			os.makedirs(folder)
		path = os.path.join(folder, time.strftime('WB-%Y%m%d-%H%M%S') + getWBSaveExtension())
		CvWBInterface.writeDesc((path,))
		_cpe.CyInterface().addImmediateMessage(u'Saved: %s' % _u(path), '')
	except Exception, e:
		_cpe.CyInterface().addImmediateMessage(u'Not saved: %s' % _u(e), '')


# The functions the script imports from CvPythonExtensions.
for _name in ('initWBToolPlayerControl', 'getWBToolNormalPlayerTabCtrl', 'addWBPlayerControlTabs', 'getWBToolNormalMapTabCtrl',
		'setWBInitialCtrlTabPlacement', 'initWBToolAdvancedStartControl', 'getWBToolAdvancedStartTabCtrl', 'addWBAdvancedStartControlTabs',
		'initWBToolEditCtrl', 'getWBToolEditTabCtrl', 'initWBToolEditCtrlTab', 'refreshWBEditCtrlReligionButtons',
		'refreshWBEditCtrlCorporationButtons', 'initWBDiplomacyCtrl', 'getWBToolDiplomacyTabCtrl', 'destroyWBDiplomacyCtrl',
		'saveDiplomacySettings', 'setDiplomacySettings', 'isMouseOverGameSurface', 'setFocusToCVG', 'getWBSaveExtension', 'CyGFlyoutMenu',
		'getASUnit', 'getASBuilding', 'getASRoute', 'getASImprovement'):
	setattr(_cpe, _name, globals()[_name])
