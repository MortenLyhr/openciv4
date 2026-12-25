## openciv4: watching the AI play. Ctrl+Shift+X asks for how many turns the AI plays the player's
## civilization (as BUG's and other mods' AI AutoPlay had it on those keys); an AI in the Custom Game's
## first slot starts a game watched from its first turn. Nothing of the original's: the window is made of
## its controls. What it does is the host's (oc4host.watch_*, Utility.cpp); the player's orders go
## nowhere meanwhile, so everything can be looked at and nothing changed.

import CvPythonExtensions as _cpe
import oc4host
import oc4options
import oc4screens

_W, _H = 400, 320
_state = {'ctrl': None, 'kind': None, 'shown': None, 'rect': None, 'players': [], 'turns': u'10', 'started': False}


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
	_state['started'] = False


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
	if oc4host.watch_state()[0]:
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
		_draw()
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


def _draw():
	on, paused, left, whole, seat, viewed, fast = oc4host.watch_state()
	ctrl = _window('watch', u'Watching the AI', _W, _H)
	ctrl._keepOnEscape = True # (Esc is the game's menu)
	screen = oc4options._screen()
	ctrl._rect = _state['rect'] or (10, screen.getYResolution() / 2 - _H, _W, _H)
	ctrl.attachTabItem('WatchForm', u'')
	box = 'WatchBox'
	ctrl.attachVBox('WatchForm', box)
	ctrl.attachLabel(box, 'WatchStatus', _status(paused, left))
	ctrl.attachHBox(box, 'WatchRow')
	ctrl.attachButton('WatchRow', 'WatchPause', paused and u'Resume' or u'Pause', 'oc4watch', 'handlePause', 'p')
	ctrl.attachButton('WatchRow', 'WatchStep', u'One Turn', 'oc4watch', 'handleStep', 'n')
	ctrl.setLayoutFlag('WatchRow', 'LAYOUT_SIZE_HEXPANDING')
	ctrl.attachCheckBox(box, 'WatchFast', u'As fast as possible', 'oc4watch', 'handleFast', 'f', fast)
	ctrl.setToolTip('WatchFast', u'Else a turn takes at least a second.')
	ctrl.attachLabel(box, 'WatchAsText', u'See the game as')
	_state['players'] = players = _players()
	at = [i for i, (p, name) in enumerate(players) if p == viewed]
	ctrl.attachDropDown(box, 'WatchAs', '', tuple([name for p, name in players]), 'oc4watch', 'handleAs', 'v', at and at[0] or 0)
	ctrl.setLayoutFlag('WatchAs', 'LAYOUT_SIZE_HEXPANDING')
	ctrl.attachCheckBox(box, 'WatchMap', u'Show the whole map', 'oc4watch', 'handleMap', 'm', whole)
	ctrl.setToolTip('WatchMap', u'Everything on the map, whatever the civilization you look through has seen of it.')
	ctrl.attachButton(box, 'WatchStop', u'Take Over (Ctrl+Shift+X)', 'oc4watch', 'handleStop', 'x')
	ctrl.setLayoutFlag('WatchStop', 'LAYOUT_SIZE_HEXPANDING')
	_state['shown'] = (paused, whole, viewed, fast, [p for p, name in players])
	_state['status'] = _status(paused, left)


def tick():
	"""The host, each frame: the window up while the AI plays, as things are."""
	on, paused, left, whole, seat, viewed, fast = oc4host.watch_state()
	if not on:
		if _state['kind'] == 'watch':
			_close()
		elif _state['kind'] and not _isUp():
			_state['ctrl'] = _state['kind'] = None
		_state['started'] = False
		return
	if not _state['started']:
		# (a game of AI players only: all of it seen from the start)
		_state['started'] = True
		oc4host.watch_whole_map(True)
		whole = True
	if _cpe.CyInterface().isCityScreenUp():
		if _isUp():
			_close() # (it would cover the city's lists; the game waits meanwhile)
		return
	if not _isUp() and oc4options._state['ctrl'] is not None:
		return # (the options, or the Debug Menu, in its place: it comes back after them)
	if not _isUp() or _state['shown'] != (paused, whole, viewed, fast, [p for p, name in _players()]):
		_draw()
		return
	# (the turns left change while a button is pressed: only the words, the controls stay as they are)
	text = _status(paused, left)
	if text != _state['status']:
		_state['status'] = text
		node = _state['ctrl']._byName['WatchStatus']
		node.text = text
		w = oc4options._screen()._s.get('OptW%d' % node.id)
		if w is not None:
			w.text = oc4options._FONT + text + u'</font>'
			oc4screens._changed()


def handlePause(args):
	oc4host.watch_pause(not oc4host.watch_state()[1])
	return 1


def handleStep(args):
	oc4host.watch_step()
	return 1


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
	oc4host.watch_stop()
	_close()
	return 1
