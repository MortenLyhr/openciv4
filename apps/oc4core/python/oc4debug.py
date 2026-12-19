## openciv4: the debug mode's windows, which the original's engine draws when CivilizationIV.ini has
## CheatCode = chipotle: the Debug Menu (Ctrl+D) and, in debug mode (Ctrl+Z), the Unit Debug Menu
## (Ctrl+U). Their titles, boxes and lists are as seen in the original on Windows 11
## (testgames/shots/pn50-cheat). A box whose work is the original engine's own (its quad tree, its
## texture pager, its counters) is shown greyed.

import CvPythonExtensions as _cpe
import oc4host
import oc4options
import oc4screens

_NOT_HERE = u'Part of the original\'s engine: nothing to switch in OpenCiv4.'
_up = {'menu': None, 'unit': None}

# The Debug Menu: its tabs, each a list of columns; a box is its words and, when it does something here,
# what it is called in oc4host.debug_switch.
_TABS = (
	(u'Graphics', (
		((u'WireFrame', None), (u'Fog of War', 'fog'), (u'Disable Textures', None), (u'Render Quadtree', None), (u'Lock QuadTree Vis', None),
			(u'Toggle Camera Flying', None), (u'Rebuild Terrain Light', None), (u'Rebuild Terrain', None), (u'Toggle Cut Trees', None), (u'Display Cut Trees', None)),
		((u'Slow Motion', 'slow'), (u'Super Slow Motion', 'superSlow'), (u'Pause Engine', 'pause'), (u'Unit Debug Menu', 'unitMenu'),
			(u'Display debug texture', None), (u'Throne Room', None), (u'Spaceship', None), (u'Reset Camera', None), (u'Save Plot NIFs', None)))),
	(u'Graphics2', (
		((u'Show Tree Debug Spheres', None), (u'Freeze Screen', None), (u'FullScreen', None), (u'Write FOW', None), (u'Write Terrain Textures', None),
			(u'Force spherical globe', None), (u'Disable Plotbuilder batching', None), (u'Hide batched PB items', None), (u'Debug LSystem Layout', None),
			(u'Debug LSystem Graphics', None)),
		((u'Hide Effects', 'effects'), (u'Hide Interface', 'interface'), (u'Freeze Entities', 'frozen'), (u'Freeze Camera', None), (u'Redraw Minimap', None),
			(u'Redraw GlobeView', None), (u'Print Texture Stats', None), (u'Launch Spaceship Entity', None)))),
	(u'Rendering', (
		((u'Hide Terrain', 'terrain'), (u'Hide Water', 'water'), (u'Hide Decals', None), (u'Hide Entities', None), (u'Hide Bonuses', 'bonuses'),
			(u'Hide Buildings', 'cities'), (u'Hide Generic Buildings', None), (u'Hide City Billboards', 'billboards'), (u'Hide Improvements', 'improvements'),
			(u'Hide Symbols', None)),
		((u'Hide Features', 'features'), (u'Hide Half Tiles', None), (u'Hide Routes', 'routes'), (u'Hide Sub Units', None), (u'Hide Waves', None),
			(u'Hide Unit Entities', 'units'), (u'Hide Selection Cursor', 'selection'), (u'Hide Flags', 'flags'), (u'Hide Bars', 'bars'), (u'Hide Culture', 'culture')),
		((u'Hide Cursor', None), (u'Hide Effects', 'effects'), (u'Hide City FX', None), (u'Hide Beams', None), (u'Hide Plot Landscape', None),
			(u'Show Entity Spheres', None), (u'Show Terrain Spheres', None), (u'Show PB Error Spheres', None), (u'Show Only Alpha Sorting', None), (u'Hide all', 'all')))),
	(u'Rendering 2', (((u'Hide Camera Overlays', None), (u'Hide Plot Indicators', None)),)),
	(u'Profile', (
		((u'Show DLL Profile', None), (u'Show Profile', None), (u'Reset', None), (u'Spike Lock', None), (u'TestDebugText', None), (u'Profile Logging', None),
			(u'ShowEngineCounters', None), (u'ShowEntityCounters', None), (u'ShowGameCounters', None), (u'Direct3D Queries', None)),
		((u'Anim Paging Stats', None), (u'Priority Stats', None), (u'QuadTree Stats', None), (u'Window Status', None)))),
	(u'System', (((u'Music', None), (u'VidMem Avail', None), (u'Allocate 50MB', None)),)),
	(u'Gamebryo', (((u'Stats', None), (u'ShaderDesc', None), (u'Geom Stats', None)),)),
	(u'Game', (((u'Toggle Diplomacy Logging', None), (u'Toggle Python Debug Mode', None), (u'Display Cursor Pos', None), (u'Write Game Text', None),
		(u'Cheat Spaceship', None)),)),
	(u'Audio', (((u'Show All Stats', None), (u'Show 2D Stats', None), (u'Show 3D Stats', None), (u'Show Stream Stats', None)),)),
)
_ALL = ('terrain', 'water', 'bonuses', 'cities', 'billboards', 'improvements', 'features', 'routes', 'units', 'selection', 'flags', 'bars', 'culture', 'effects')
_on = {}     # (what is switched on, by oc4host.debug_switch's names)
_lastTab = [0]


def _isUp(kind):
	ctrl = _up[kind]
	return ctrl is not None and oc4options._state['ctrl'] is ctrl and bool(oc4options._screen()._s.shown or oc4options._state['dirty'])


def _close(kind):
	ctrl = _up[kind]
	_up[kind] = None
	if ctrl is not None and oc4options._state['ctrl'] is ctrl:
		ctrl.destroy()


def _window(kind, title):
	for other in _up:
		_close(other)
	ctrl = oc4options.CyGTabCtrl(title)
	ctrl._close = lambda: _close(kind)
	ctrl._passInput = True # (the map under it still takes clicks and keys)
	_up[kind] = ctrl
	return ctrl


def newGame():
	"""The host: another game, or none: the windows and all they switched gone."""
	for kind in _up:
		_close(kind)
	_on.clear()
	_unit.update(_NO_UNIT)


# ---------------------------------------------------------------- the Debug Menu

def toggleMenu():
	if _isUp('menu'):
		_close('menu')
		return
	ctrl = _window('menu', u'Debug Menu')
	ctrl.setSize(736, 404) # (712 wide in the original, where the tabs' words are a little narrower)
	for t, (label, columns) in enumerate(_TABS):
		form, row = 'DebugForm%d' % t, 'DebugRow%d' % t
		ctrl.attachTabItem(form, label)
		ctrl.attachHBox(form, row)
		for c, boxes in enumerate(columns):
			column = 'DebugColumn%d_%d' % (t, c)
			ctrl.attachVBox(row, column)
			ctrl.setLayoutFlag(column, 'LAYOUT_SIZE_HEXPANDING')
			ctrl.setLayoutFlag(column, 'LAYOUT_SPACING_NONE')
			for i, (text, switch) in enumerate(boxes):
				name = 'DebugBox%d_%d_%d' % (t, c, i)
				ctrl.attachCheckBox(column, name, text, 'oc4debug', 'handleBox', switch, bool(switch and _on.get(switch)))
				ctrl._byName[name].rowHeight = 26 if len(boxes) > 8 else 31
				if switch is None:
					ctrl._byName[name].disabled, ctrl._byName[name].tip = True, _NOT_HERE
	ctrl.setActiveTab(_lastTab[0])


def handleBox(args):
	on, switch = bool(args[0]), args[1]
	_lastTab[0] = _up['menu'].getActiveTab() if _up['menu'] is not None else 0
	if switch == 'unitMenu':
		toggleUnitMenu()
		return 1
	for s in (switch == 'all' and _ALL + ('all',) or (switch,)):
		_on[s] = on
		if s != 'all':
			oc4host.debug_switch(s, on)
	ctrl = _up['menu']
	if ctrl is not None: # (a box on two tabs, and Hide all's)
		for n in ctrl._nodes.values():
			if n.kind == 'checkbox' and n.callback and n.callback[2]:
				n.value = bool(_on.get(n.callback[2]))
	return 1


# ---------------------------------------------------------------- the Unit Debug Menu

_NO_UNIT = {'id': None, 'figures': [], 'figure': 0, 'clips': [], 'clip': 0, 'stagger': 50, 'rate': 50, 'looping': False}
_unit = dict(_NO_UNIT)


def toggleUnitMenu():
	if _isUp('unit'):
		_close('unit')
		oc4host.debug_stop()
		return
	_unit.update(_NO_UNIT)
	_readUnit(oc4host.debug_unit())
	_drawUnit()


def tick():
	"""The host, each frame: another unit selected, the window is for that one."""
	if _up['unit'] is None:
		return
	if not _isUp('unit'): # (closed with Esc)
		_up['unit'] = None
		oc4host.debug_stop()
		return
	now = oc4host.debug_unit()
	if now[0] != _unit['id'] or len(now[2]) != len(_unit['figures']):
		_readUnit(now)
		_drawUnit()


def _readUnit(now):
	ident, name, figures = now
	if ident != _unit['id']:
		_unit['figure'], _unit['clip'] = 0, 0
	_unit['id'], _unit['name'], _unit['figures'] = ident, name, figures
	_unit['figure'] = min(_unit['figure'], len(figures))
	_unit['clips'] = _clips()


def _all():
	return _unit['figure'] >= len(_unit['figures'])


def _clips():
	return _unit['figures'] and oc4host.debug_clips(_all() and -1 or _unit['figure']) or []


def _drawUnit():
	screen = oc4options._screen()
	old = _up['unit']
	ctrl = _window('unit', u'Unit Debug Menu')
	ctrl._noTabs = True
	ctrl._rect = old is not None and old._rect or (0, 0, 550, screen.getYResolution())
	ctrl.setSize(550, screen.getYResolution())
	ctrl._rect = old is not None and old._rect or (0, 0, 550, screen.getYResolution())
	f = 'DebugUnitForm'
	ctrl.attachTabItem(f, u'')
	box = 'DebugUnitBox'
	ctrl.attachVBox(f, box)
	clips, clip = _unit['clips'], None
	if clips:
		clip = clips[min(_unit['clip'], len(clips) - 1)]

	def label(name, text):
		ctrl.attachLabel(box, name, text)
	def wide(name):
		ctrl.setLayoutFlag(name, 'LAYOUT_SIZE_HEXPANDING')
	def shown(name, text):
		ctrl.attachEdit(box, name, text, 'oc4debug', 'ignore', name)
		ctrl._byName[name].disabled = True
		wide(name)
	label('DebugUnitL1', u'Current Unit')
	shown('DebugUnitName', _unit['id'] is not None and u'%s (ID=%d)' % (_unit['name'], _unit['id']) or u'')
	label('DebugUnitL2', u'Current SubUnit')
	figures = [u'#%d. %s' % (i + 1, tag) for i, tag in enumerate(_unit['figures'])]
	ctrl.attachDropDown(box, 'DebugUnitFigure', '', tuple(figures + [u'All Sub-units (staggered)']), 'oc4debug', 'handleFigure', 'f', _unit['figure'])
	wide('DebugUnitFigure')
	label('DebugUnitL3', u'Animation EventCode')
	ctrl.attachDropDown(box, 'DebugUnitClip', '', tuple([u'%s(#%d)' % (c[0], c[1]) for c in clips] or [u'']), 'oc4debug', 'handleClip', 'c', _unit['clip'])
	wide('DebugUnitClip')
	ctrl.attachHBox(box, 'DebugUnitPlayRow')
	ctrl.attachButton('DebugUnitPlayRow', 'DebugUnitPlay', u'Play Animation', 'oc4debug', 'handlePlay', 'play')
	ctrl.attachButton('DebugUnitPlayRow', 'DebugUnitLoop', u'Loop Animation', 'oc4debug', 'handlePlay', 'loop')
	ctrl.attachCheckBox('DebugUnitPlayRow', 'DebugUnitReset', u'Reset Loop', 'oc4debug', 'ignore', 'r', False)
	ctrl._byName['DebugUnitReset'].disabled, ctrl._byName['DebugUnitReset'].tip = True, u'A loop always begins again from its start in OpenCiv4.'
	label('DebugUnitL4', u'Staggering Percentage')
	ctrl.attachHSlider(box, 'DebugUnitStagger', 'oc4debug', 'handleStagger', 's', 0, 100, _unit['stagger'])
	wide('DebugUnitStagger')
	ctrl._byName['DebugUnitStagger'].disabled = not _all()
	label('DebugUnitL5', u'Animation Length')
	shown('DebugUnitLength', clip and u'%.4f seconds' % clip[2] or u'')
	label('DebugUnitL6', u'Animation Text Keys')
	keys = ctrl._node('table', box, 'DebugUnitKeys')
	keys.columns = ((u'Time', 80), (u'Text', 0))
	keys.rows = [(u'%.4f' % at, (text.strip().splitlines() or [u''])[0]) for at, text in clip and clip[3] or []]
	ctrl.setLayoutFlag('DebugUnitKeys', 'LAYOUT_SIZE_VEXPANDING')
	label('DebugUnitL7', u'Unit Update Rate')
	ctrl.attachHSlider(box, 'DebugUnitRate', 'oc4debug', 'handleRate', 'u', 0, 100, _unit['rate'])
	wide('DebugUnitRate')


def ignore(args): return 1


def handleFigure(args):
	_unit['figure'], _unit['clip'] = int(args[0]), 0
	_unit['clips'] = _clips()
	_drawUnit()
	return 1


def handleClip(args):
	_unit['clip'] = int(args[0])
	_drawUnit()
	return 1


def _play(loop):
	if _unit['clips']:
		_unit['looping'] = loop
		oc4host.debug_play(_all() and -1 or _unit['figure'], _unit['clips'][_unit['clip']][1], loop, _all() and _unit['stagger'] / 100.0 or 0.0)


def handlePlay(args):
	_play(args == 'loop')
	return 1


def handleStagger(args):
	_unit['stagger'] = int(args[0])
	if _unit['looping']:
		_play(True)
	return 1


def handleRate(args):
	_unit['rate'] = int(args[0])
	oc4host.debug_rate(_unit['rate'] / 50.0)
	return 1
