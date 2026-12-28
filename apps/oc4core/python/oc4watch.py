## openciv4: watching the AI play. Ctrl+Shift+X asks for how many turns the AI plays the player's
## civilization (as BUG's and other mods' AI AutoPlay had it on those keys); an AI in the Custom Game's
## first slot starts a game watched from its first turn. Nothing of the original's: the buttons are made as
## its end turn button is, the window of its controls. What it does is the host's (oc4host.watch_*,
## Utility.cpp); the player's orders go nowhere meanwhile, so everything can be looked at and nothing changed.
##
## While the AI plays: the end turn button (one turn, then paused), and left of it Pause, Play and the
## eye, which opens the window with the rest. What they do is said once, as the watching begins.

##
## A referee whose program shows the game they host (Server.h) watches it the same way, as any civilization or
## with the whole map, but only watches: of the buttons there is the eye alone, and its window has nothing that
## moves, stops or changes the game. It stands in for the game's menu too (Esc).

import time

import CvPythonExtensions as _cpe
import oc4host
import oc4options
import oc4screens

_W, _H = 400, 268
_state = {'ctrl': None, 'kind': None, 'shown': None, 'rect': None, 'players': [], 'turns': u'10', 'started': False,
	'open': False, 'help': None, 'sure': False}


def _own(english, french):
	import oc4menu
	return oc4menu._own(english, french)


def _isUp():
	ctrl = _state['ctrl']
	return ctrl is not None and oc4options._state['ctrl'] is ctrl


def _close():
	ctrl = _state['ctrl']
	if ctrl is not None and ctrl._rect is not None:
		_state['rect'] = ctrl._rect
	_state['ctrl'] = _state['kind'] = _state['shown'] = None
	if ctrl is not None and oc4options._state['ctrl'] is ctrl:
		ctrl.destroy()


def newGame():
	"""The host: another game."""
	_close()
	_hideButtons()
	_state['started'] = _state['open'] = False
	_state['help'] = None


def _window(kind, title, w, h):
	_close()
	ctrl = oc4options.CyGTabCtrl(title)
	ctrl._passInput = True # (the map under it still takes clicks and keys)
	ctrl._noTabs = True
	ctrl.setSize(w, h)
	_state['ctrl'], _state['kind'] = ctrl, kind
	return ctrl


def key():
	"""The host: Ctrl+Shift+X."""
	if oc4host.referee_state() is not None:
		_state['open'] = not _state['open']
		if not _state['open']:
			_shut()
	elif oc4host.watch_state()[0]:
		oc4host.watch_stop()
		_close()
	elif _isUp():
		_close()
	else:
		_ask()


# ---------------------------------------------------------------- for how many turns

def _ask(problem=None):
	if problem is None:
		problem = oc4host.watch_problem()
	ctrl = _window('ask', u'AI Autoplay', 400, 232)
	ctrl._close = _close
	ctrl.attachTabItem('WatchForm', u'')
	box = 'WatchBox'
	ctrl.attachVBox('WatchForm', box)
	ctrl.attachLabel(box, 'WatchText1', u'The AI plays your civilization while you watch.')
	ctrl.attachLabel(box, 'WatchText2', u'Ctrl+Shift+X gives it back to you at any time.')
	ctrl.attachHBox(box, 'WatchTurnsRow')
	ctrl.attachLabel('WatchTurnsRow', 'WatchTurnsText', u'Turns (0: until you take over)')
	ctrl.attachEdit('WatchTurnsRow', 'WatchTurns', _state['turns'], 'oc4watch', 'ignore', 't')
	ctrl._byName['WatchTurns'].flags.add('OC4_DIGITS')
	ctrl.attachLabel(box, 'WatchProblem', problem and u'<color=255,172,139>%s</color>' % problem or u'')
	ctrl.attachHBox(box, 'WatchAskRow')
	ctrl.attachButton('WatchAskRow', 'WatchStart', u'Let the AI play', 'oc4watch', 'handleStart', 's')
	ctrl.attachButton('WatchAskRow', 'WatchCancel', u'Cancel', 'oc4watch', 'handleCancel', 'c')
	for name in ('WatchTurnsRow', 'WatchAskRow'):
		ctrl.setLayoutFlag(name, 'LAYOUT_SIZE_HEXPANDING')


def ignore(args): return 1


def handleCancel(args):
	_close()
	return 1


def handleStart(args):
	text = _state['ctrl'].getText('WatchTurns').strip()
	_state['turns'] = text or u'0'
	try:
		turns = int(_state['turns'])
	except ValueError:
		turns = 0
	if oc4host.watch_start(turns):
		_state['started'] = True # (from a game played: its map stays the player's own until they ask for the whole)
		_state['help'] = time.time() + _HELP_SECONDS
		_close()
	else:
		_ask(oc4host.watch_problem() or u'This mod\'s game core does not let the AI take over.')
	return 1


# ---------------------------------------------------------------- while the AI plays

def _players():
	gc = _cpe.CyGlobalContext()
	out = []
	for p in range(gc.getMAX_CIV_PLAYERS()):
		player = gc.getPlayer(p)
		if player.isAlive():
			out.append((p, u'%s (%s)' % (player.getCivilizationShortDescription(0), player.getName())))
	return out


def _status(paused, left):
	text = paused and u'Paused' or u'The AI plays'
	if left:
		text += left == 1 and u': the last turn' or u': %d turns left' % left
	return text


def _hosting(referee):
	"""How the game a referee hosts stands."""
	paused, seats = referee
	if oc4host.net_watcher(): # (the host's game as it comes: the seats are the host's to know)
		return _own(u'You see the game as it is played.', u'Tu vois la partie telle qu\'elle se joue.')
	gc = _cpe.CyGlobalContext()
	away = [gc.getPlayer(p).getName() for p, state in seats if state == 1]
	if paused:
		return _own(u'The game is paused.', u'La partie est en pause.')
	if not [1 for p, state in seats if state == 0]:
		return _own(u'Nobody is here. The game waits.', u'Personne n\'est l\xe0. La partie attend.')
	if away:
		return _own(u'The game waits for %s.', u'La partie attend %s.') % u', '.join(away)
	return _own(u'The game goes on.', u'La partie continue.')


def _drawReferee(referee):
	on, paused, left, whole, seat, viewed, fast = oc4host.watch_state()
	watcher = oc4host.net_watcher()
	ctrl = _window('watch', watcher and _own(u'You are watching', u'Tu regardes') or _own(u'You are the referee', u'Tu es l\'arbitre'), _W, _H)
	ctrl._keepOnEscape = True
	ctrl._close = _shut
	end = _endTurn()
	right, bottom = end is not None and (end.x + end.w, end.y) or (oc4options._screen().getXResolution() - 312, oc4options._screen().getYResolution() - 163)
	ctrl._rect = _state['rect'] or (max(0, right - _W), max(0, bottom - 28 - _H), _W, _H)
	ctrl.attachTabItem('WatchForm', u'')
	box = 'WatchBox'
	ctrl.attachVBox('WatchForm', box)
	text = _hosting(referee)
	ctrl.attachLabel(box, 'WatchStatus', text)
	ctrl.attachLabel(box, 'WatchOnly', _own(u'You watch. Nothing you do here changes the game.', u'Tu regardes. Rien de ce que tu fais ici ne change la partie.'))
	ctrl.attachCheckBox(box, 'WatchMap', _own(u'Show the whole map', u'Montrer toute la carte'), 'oc4watch', 'handleMap', 'm', whole)
	ctrl.attachLabel(box, 'WatchAsText', _own(u'See the game as', u'Voir la partie comme'))
	_state['players'] = players = _players()
	at = [i for i, (p, name) in enumerate(players) if p == viewed]
	ctrl.attachDropDown(box, 'WatchAs', '', tuple([name for p, name in players]), 'oc4watch', 'handleAs', 'v', at and at[0] or 0)
	ctrl.setLayoutFlag('WatchAs', 'LAYOUT_SIZE_HEXPANDING')
	# (asked twice: the others wait then. A watcher keeps nobody waiting)
	ctrl.attachButton(box, 'WatchStop', watcher and _own(u'Stop watching', u'Arr\xeater de regarder') or _state['sure'] and _own(u'The others wait then. Stop hosting?', u'Les autres attendront. Arr\xeater\xa0?') or _own(u'Stop hosting', u'Arr\xeater'), 'oc4watch', 'handleStop', 'x')
	ctrl.setLayoutFlag('WatchStop', 'LAYOUT_SIZE_HEXPANDING')
	_state['shown'] = (whole, viewed, _state['sure'], [p for p, name in players])
	_state['status'] = text


def _draw():
	on, paused, left, whole, seat, viewed, fast = oc4host.watch_state()
	ctrl = _window('watch', u'Watching the AI', _W, _H)
	ctrl._keepOnEscape = True # (Esc is the game's menu)
	ctrl._close = _shut
	end = _endTurn()
	# (over the buttons, left of the scores, until it is dragged elsewhere)
	right, bottom = end is not None and (end.x, end.y) or (oc4options._screen().getXResolution() - 312, oc4options._screen().getYResolution() - 163)
	ctrl._rect = _state['rect'] or (max(0, right - _W), max(0, bottom - 28 - _H), _W, _H)
	ctrl.attachTabItem('WatchForm', u'')
	box = 'WatchBox'
	ctrl.attachVBox('WatchForm', box)
	ctrl.attachLabel(box, 'WatchStatus', _status(paused, left))
	ctrl.attachCheckBox(box, 'WatchFast', u'As fast as possible', 'oc4watch', 'handleFast', 'f', fast)
	ctrl.setToolTip('WatchFast', u'Else a turn takes at least a second.')
	ctrl.attachCheckBox(box, 'WatchMap', u'Show the whole map', 'oc4watch', 'handleMap', 'm', whole)
	ctrl.setToolTip('WatchMap', u'Everything on the map, whatever the civilization you look through has seen of it.')
	ctrl.attachLabel(box, 'WatchAsText', u'See the game as')
	_state['players'] = players = _players()
	at = [i for i, (p, name) in enumerate(players) if p == viewed]
	ctrl.attachDropDown(box, 'WatchAs', '', tuple([name for p, name in players]), 'oc4watch', 'handleAs', 'v', at and at[0] or 0)
	ctrl.setLayoutFlag('WatchAs', 'LAYOUT_SIZE_HEXPANDING')
	ctrl.attachButton(box, 'WatchStop', u'Take Over (Ctrl+Shift+X)', 'oc4watch', 'handleStop', 'x')
	ctrl.setLayoutFlag('WatchStop', 'LAYOUT_SIZE_HEXPANDING')
	_state['shown'] = (whole, viewed, fast, [p for p, name in players])
	_state['status'] = _status(paused, left)


def _shut():
	_close()
	_state['open'] = _state['sure'] = False


# ---------------------------------------------------------------- the buttons beside the end turn button

_BUTTONS = ('OC4WatchPause', 'OC4WatchPlay', 'OC4WatchView') # (from the end turn button to the left)
_SIGNS = {'OC4WatchPause': u'Pause', 'OC4WatchPlay': u'Play', 'OC4WatchView': u'View'}
_STEP = 34 # (from one to the next: the button's 32 and 2)
_STYLE = 'Button_HUDEndTurn_Style'
_HELP = 'OC4WatchHelp'
_HELP_SECONDS = 12
_HELP_LINES = ((u'Green', u'End Turn: the AI plays one turn'), (u'Play', u'Play: the AI plays on'), (u'Pause', u'Pause'),
	(u'View', u'Speed, whole map, other civilizations, take over'))


def _main():
	import CvScreenEnums
	return oc4screens.CyGInterfaceScreen('MainInterface', int(CvScreenEnums.MAIN_INTERFACE))


def _endTurn():
	"""The main interface's own end turn button, as its script placed it, while it shows (not with the
	interface hidden)."""
	w = _main()._s.get('EndTurnButton')
	if oc4host.referee_state() is not None: # (only its place: they end no turns)
		return w is not None and w.w > 0 and _cpe.CyInterface().getShowInterface() == _cpe.InterfaceVisibility.INTERFACE_SHOW and w or None
	return w is not None and w.shown and w.w > 0 and w or None


def _sign(name, sign, x, y, size, on=False, tip=u'', hit=True):
	screen = _main()
	w = screen._s.get(name)
	if w is None:
		screen.setImageButton(name, '', x, y, size, size, _cpe.WidgetTypes.WIDGET_GENERAL, -1, -1)
		w = screen._s.get(name)
		w.kind = 'endbutton'
		screen.setStyle(name, _STYLE)
		if not hit:
			screen.setHitTest(name, _cpe.HitTestTypes.HITTEST_NOHIT)
	for attr, value in (('text', sign), ('x', x), ('y', y), ('state', bool(on)), ('help', tip)):
		oc4screens._set(w, attr, value)


def _hideHelp():
	screen = _main()
	if screen._s.get(_HELP) is not None:
		for i in range(len(_HELP_LINES)):
			screen.deleteWidget('%sSign%d' % (_HELP, i))
			screen.deleteWidget('%sText%d' % (_HELP, i))
		screen.deleteWidget(_HELP + 'Title')
		screen.deleteWidget(_HELP)


def _hideButtons():
	_hideHelp()
	screen = _main()
	for name in _BUTTONS:
		if screen._s.get(name) is not None:
			screen.deleteWidget(name)


def _showHelp(end):
	screen = _main()
	if screen._s.get(_HELP) is not None:
		return
	general, font, left = _cpe.WidgetTypes.WIDGET_GENERAL, _cpe.FontTypes.GAME_FONT, 1 << 0
	w, h = 412, 44 + 30 * len(_HELP_LINES)
	x, y = max(0, end.x - w), max(0, end.y - 28 - h)
	screen.addPanel(_HELP, u'', u'', True, False, x, y, w, h, _cpe.PanelStyles.PANEL_STYLE_HUD_HELP)
	screen.setLabel(_HELP + 'Title', 'Background', u'<font=3>You are watching the AI play</font>', left, x + 14, y + 8, 0, font, general, -1, -1)
	for i, (sign, text) in enumerate(_HELP_LINES):
		_sign('%sSign%d' % (_HELP, i), sign, x + 12, y + 36 + 30 * i, 26, hit=False)
		screen.setLabel('%sText%d' % (_HELP, i), 'Background', u'<font=2>%s</font>' % text, left, x + 48, y + 40 + 30 * i, 0, font, general, -1, -1)


def _buttons(paused, left):
	end = _endTurn()
	if end is None or _cpe.CyInterface().isCityScreenUp(): # (the game waits while a city is looked at)
		_hideButtons()
		return
	if oc4host.referee_state() is not None:
		_sign('OC4WatchView', _SIGNS['OC4WatchView'], end.x, end.y, end.w, _state['open'], _own(u'Whole map, other civilizations, stop hosting', u'Toute la carte, les autres civilisations, arr\xeater'))
		return
	more = left and u'\n' + _status(paused, left) or u''
	for i, (name, on, tip) in enumerate((('OC4WatchPause', paused, u'Pause'), ('OC4WatchPlay', not paused, u'Play: the AI plays on' + more),
			('OC4WatchView', _state['open'], u'Speed, whole map, other civilizations, take over'))):
		_sign(name, _SIGNS[name], end.x - _STEP * (i + 1), end.y, end.w, on, tip)
	if _state['help'] is not None:
		_showHelp(end)


def handleInput(args):
	"""One of the buttons (oc4screens' input tuple: notify at 0, the name at 5)."""
	if args[0] != 0: # NOTIFY_CLICKED
		return 1
	name = str(args[5])
	_state['help'] = None
	_hideHelp()
	if name == 'OC4WatchPlay':
		oc4host.watch_pause(False)
	elif name == 'OC4WatchPause':
		oc4host.watch_pause(True)
	elif name == 'OC4WatchView':
		if _state['open']:
			_shut()
		else:
			_state['open'] = True
	return 1


def tick():
	"""The host, each frame: the buttons up while the AI plays, as things are, and the window if it is open."""
	on, paused, left, whole, seat, viewed, fast = oc4host.watch_state()
	if not on:
		if _state['kind'] == 'watch':
			_close()
		elif _state['kind'] and not _isUp():
			_state['ctrl'] = _state['kind'] = None
		if _state['started'] or _state['help'] is not None:
			_hideButtons()
		_state['started'] = _state['open'] = False
		_state['help'] = None
		return
	referee = oc4host.referee_state()
	if referee is not None:
		if oc4host.referee_menu(): # (Esc, or the menu's button)
			_state['open'] = not _state['open']
			if not _state['open']:
				_shut()
		if not _state['started']:
			_state['started'] = _state['open'] = True # (up at first: it says what they can do)
			oc4host.watch_whole_map(True)
			whole = True
	if not _state['started']:
		# (a game of AI players only: all of it seen from the start)
		_state['started'] = True
		oc4host.watch_whole_map(True)
		whole = True
		_state['help'] = 0
	# (what the buttons do: in a game that waits for its first turn until then, else for a moment)
	if _state['help'] is not None and (_state['help'] and time.time() > _state['help'] or not _state['help'] and not paused):
		_state['help'] = None
		_hideHelp()
	_buttons(paused, left)
	if not _state['open']:
		return
	if _cpe.CyInterface().isCityScreenUp():
		if _isUp():
			_close() # (it would cover the city's lists; the game waits meanwhile)
		return
	if not _isUp() and oc4options._state['ctrl'] is not None:
		return # (the options, or the Debug Menu, in its place: it comes back after them)
	if referee is not None and (not _isUp() or _state['shown'] != (whole, viewed, _state['sure'], [p for p, name in _players()])):
		_drawReferee(referee)
		return
	if referee is None and (not _isUp() or _state['shown'] != (whole, viewed, fast, [p for p, name in _players()])):
		_draw()
		return
	# (the turns left change while a button is pressed: only the words, the controls stay as they are)
	text = referee is None and _status(paused, left) or _hosting(referee)
	if text != _state['status']:
		_state['status'] = text
		node = _state['ctrl']._byName['WatchStatus']
		node.text = text
		w = oc4options._screen()._s.get('OptW%d' % node.id)
		if w is not None:
			w.text = oc4options._FONT + text + u'</font>'
			oc4screens._changed()


def handleFast(args):
	oc4host.watch_fast(bool(args[0]))
	return 1


def handleAs(args):
	at = int(args[0])
	if 0 <= at < len(_state['players']):
		oc4host.watch_as(_state['players'][at][0])
	return 1


def handleMap(args):
	oc4host.watch_whole_map(bool(args[0]))
	return 1


def handleStop(args):
	if oc4host.referee_state() is not None:
		if _state['sure'] or oc4host.net_watcher():
			oc4host.referee_stop()
		_state['sure'] = True
		return 1
	oc4host.watch_stop()
	_close()
	return 1
