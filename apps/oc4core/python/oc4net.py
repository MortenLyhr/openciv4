## openciv4: a multiplayer game's dialog, over the game.
##
## What the original says when a player's link breaks, in its own words where it has them: the
## game stands still, the players are told who is awaited, and the host chooses to go on without
## the player (the AI takes its civilization) or to save the game and stop. A player who has
## lost the host is told so and chooses to go on alone or to save and stop. The host (the
## program) shows it and reads the choice: show, takeChoice, close.

import CvPythonExtensions as _cpe
import oc4screens

NET = 31003 # its python file id (none of the game's screens has it)

_state = {'kind': '', 'seats': [], 'choice': None, 'dirty': False}


def _own(english, french):
	try:
		import oc4options
		return french if oc4options._language() == 1 else english
	except Exception:
		return english


def _t(key, args=()):
	try:
		return _cpe.CyTranslator().getText(key, args)
	except Exception:
		return u''


def _names(seats):
	gc = _cpe.CyGlobalContext()
	names = []
	for seat in seats:
		try:
			names.append(u'%s' % gc.getPlayer(seat).getName())
		except Exception:
			names.append(u'?')
	if len(names) > 1:
		return u', '.join(names[:-1]) + _t('TXT_KEY_DROP_NAME_AND', (names[-1],)).replace(u'and ', u' and ').replace(u'et ', u' et ')
	return names[0] if names else u'?'


def _awaited(seats):
	"""The original's first sentence: who is awaited."""
	text = _t('TXT_KEY_DROP_VOTE_HEADER', (_names(seats),))
	if not text or text.startswith('TXT_KEY'):
		return _own(u'We are waiting for %s to reconnect to the game.', u'Nous attendons que %s se reconnecte \xe0 la partie.') % _names(seats)
	return text.replace(u'[NEWLINE]', u'\n').split(u'\n')[0].strip()


def _content():
	"""(title, lines, buttons as (choice, label)) of the dialog shown."""
	kind, seats = _state['kind'], _state['seats']
	gone = _t('TXT_KEY_MAIN_MENU_DISCONNECTED') or u'Disconnected'
	go_on = _t('TXT_KEY_DROP_VOTE_CONTINUE_DESC') or u'Save the current game and continue playing'
	stop = _t('TXT_KEY_DROP_VOTE_QUIT_DESC') or u'Save the current game and continue later'
	if kind == 'gone': # the host's: a player is gone
		return gone, [_awaited(seats),
			_own(u'The game stands still. It starts again by itself if the player joins it again at your address.',
				u"La partie est en pause. Elle reprend toute seule si ce joueur la rejoint \xe0 ton adresse."),
			_own(u'To stop waiting, choose:', u"Pour ne plus attendre, choisis :")], [('continue', go_on), ('quit', stop)]
	if kind == 'await': # another player's: a player is gone, the host decides
		return gone, [_awaited(seats), _own(u'The game stands still: the host decides what comes next.',
			u"La partie est en pause : celui qui h\xe9berge d\xe9cide de la suite.")], []
	if kind == 'hostlost':
		return (_t('TXT_KEY_MAIN_MENU_HOST_DISCONNECT_TITLE') or u'Connection Failure'), [
			_t('TXT_KEY_MAIN_MENU_HOST_DISCONNECT_DESC') or u'We have lost our connection to the host.',
			_own(u'Without the host the game cannot go on for the others.', u"Sans celui qui h\xe9berge, la partie ne peut pas continuer \xe0 plusieurs.")], [
			('alone', _own(u'Go on alone: the AI plays the other players', u"Continuer seul : l'ordinateur joue les autres joueurs")), ('quit', stop)]
	if kind == 'hostquit':
		return gone, [_own(u'The host saved the game and stopped it.', u"Celui qui h\xe9berge a sauvegard\xe9 la partie et l'a arr\xeat\xe9e."),
			_own(u'It can host it again from its save, and you join it again.',
				u"Il peut l'h\xe9berger \xe0 nouveau depuis sa sauvegarde, et tu la rejoins.")], [
			('menu', _t('TXT_KEY_MAIN_MENU_GO_BACK') or u'Go Back')]
	if kind == 'rehost':
		return gone, [_own(u'The player is back: the game starts again for everyone...', u"Le joueur est revenu : la partie reprend pour tout le monde...")], []
	if kind == 'resync':
		return _own(u'One moment', u'Un instant'), [_own(u'The game had become different for one of the players.', u"La partie n'\xe9tait plus la m\xeame chez l'un des joueurs."),
			_own(u'It starts again for everyone, from now...', u'Elle reprend pour tout le monde, \xe0 partir de maintenant...')], []
	return u'', [], []


def show(kind, seats):
	_state['kind'], _state['seats'], _state['choice'] = kind, [int(s) for s in seats], None
	_state['dirty'] = True
	oc4screens._changed()


def close():
	if _state['kind']:
		_state['kind'] = ''
		_state['dirty'] = True
		oc4screens._changed()


def takeChoice():
	c = _state['choice']
	_state['choice'] = None
	return c


def resized():
	if _state['kind']:
		_state['dirty'] = True
		oc4screens._changed()


def _screen():
	return oc4screens.CyGInterfaceScreen('OpenCiv4Net', NET)


def relayout():
	"""(before the screens are drawn: the dialog laid out again if it changed)"""
	if not _state['dirty']:
		return
	_state['dirty'] = False
	oc4screens.reset(NET)
	if not _state['kind']:
		oc4screens.hide(NET)
		return
	title, lines, buttons = _content()
	screen = _screen()
	W, H = screen.getXResolution(), screen.getYResolution()
	screen.setDimensions(0, 0, W, H)
	screen.showScreen(_cpe.PopupStates.POPUPSTATE_IMMEDIATE, False)
	screen.setCloseOnEscape(False)
	general, font = _cpe.WidgetTypes.WIDGET_GENERAL, _cpe.FontTypes.GAME_FONT
	w = min(760, W - 40)
	h = 78 + 26 * len(lines) + 50 * len(buttons) + (16 if buttons else 0)
	x, y = (W - w) / 2, max(60, (H - h) / 2 - 40)
	screen.addPanel('NetBack', u'', u'', True, False, x, y, w, h, _cpe.PanelStyles.PANEL_STYLE_MAIN)
	screen.setLabel('NetTitle', 'Background', u'<font=3b>' + title + u'</font>', 1 << 2, W / 2, y + 16, 0, _cpe.FontTypes.TITLE_FONT, general, -1, -1)
	at = y + 58
	for i, line in enumerate(lines):
		screen.setLabel('NetLine%d' % i, 'Background', u'<font=2>' + line + u'</font>', 1 << 2, W / 2, at, 0, font, general, -1, -1)
		at += 26
	at += 12
	for i, (choice, label) in enumerate(buttons):
		screen.setButtonGFC('NetChoice%d' % i, u'<font=2>' + label + u'</font>', '', x + 40, at, w - 80, 40, general, -1, -1,
			_cpe.ButtonStyles.BUTTON_STYLE_STANDARD)
		at += 50


def handleInput(args):
	notify, ident, function = args[0], args[3], args[5]
	if notify != 0 or function != 'NetChoice':
		return 0
	buttons = _content()[2]
	if 0 <= ident < len(buttons):
		_state['choice'] = buttons[ident][0]
	return 1


oc4screens.beforeDisplay.append(relayout)
