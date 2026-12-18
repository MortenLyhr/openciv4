## openciv4: a multiplayer game's dialog, over the game.
##
## What the original says when a player's link breaks, in its own words where it has them: the
## game stands still and the players are told who is awaited, for how long, and how many want the
## AI to play on for them now (a button for each; the rules are LostPlayers.h's). The host may also
## save the game and stop. A player who has lost the host is told so, and may wait, go on alone, or
## save and stop. The host (the program) shows it and reads the choice: show, takeChoice, close.

import CvPythonExtensions as _cpe
import oc4screens

NET = 31003 # its python file id (none of the game's screens has it)

_state = {'kind': '', 'seats': [], 'choice': None, 'dirty': False, 'drawn': None, 'voted': []}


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


def _rows():
	n = _state['seats']
	return [tuple(n[i:i + 4]) for i in range(1, len(n) - 3, 4)]


def _isHost():
	try:
		import oc4host
		return bool(oc4host.net_host())
	except Exception:
		return False


def _content():
	"""(title, lines, buttons as (choice, label)) of the dialog shown."""
	kind, seats = _state['kind'], _state['seats']
	gone = _t('TXT_KEY_MAIN_MENU_DISCONNECTED') or u'Disconnected'
	stop = _t('TXT_KEY_DROP_VOTE_QUIT_DESC') or u'Save the current game and continue later'
	if kind == 'board': # players are gone: the votes needed, then (seat, loading, seconds left, votes) of each
		rows = _rows()
		lines = [_awaited([r[0] for r in rows]), _own(u'The game stands still. What you order now is done when it goes on.',
			u'La partie est en pause. Tes ordres seront ex\xe9cut\xe9s quand elle reprendra.')]
		buttons = []
		for seat, loading, seconds, votes in rows:
			name = _names([seat])
			left = seconds >= 0 and _own(u'the AI plays on in %s', u"l'ordinateur joue dans %s") % (u'%d:%02d' % (seconds // 60, seconds % 60)) or _own(u'awaited', u'attendu')
			if loading:
				left = _own(u'back, loading the game', u'de retour, chargement de la partie') + (seconds >= 0 and u' (%d:%02d)' % (seconds // 60, seconds % 60) or u'')
			lines.append(u'%s: %s. %s' % (name, left, _own(u'Votes for the AI: %d of the %d needed', u"Votes pour l'ordinateur : %d sur %d n\xe9cessaires") % (votes, seats[0])))
			if seat in _state['voted']:
				buttons.append(('', _own(u'You voted: the AI plays %s', u"Tu as vot\xe9 : l'ordinateur joue %s") % name))
			else:
				buttons.append(('vote:%d' % seat, _own(u'Vote: let the AI play %s now', u"Voter : l'ordinateur joue %s maintenant") % name))
		if _isHost():
			buttons.append(('quit', stop))
		return gone, lines, buttons
	if kind == 'away': # a player's own link to the host is broken
		return (_t('TXT_KEY_MAIN_MENU_HOST_DISCONNECT_TITLE') or u'Connection Failure'), [
			_t('TXT_KEY_MAIN_MENU_HOST_DISCONNECT_DESC') or u'We have lost our connection to the host.',
			_own(u'Trying again all the time. If the host stays away, another player takes over by itself.',
				u"Nouvel essai en continu. Si l'h\xf4te ne revient pas, un autre joueur prend le relais tout seul."),
			_own(u'To stop waiting, choose:', u"Pour ne plus attendre, choisis :")], [
			('alone', _own(u'Go on alone: the AI plays the other players', u"Continuer seul : l'ordinateur joue les autres joueurs")), ('quit', stop)]
	if kind == 'gather': # the host is gone, this player hosts now
		return _own(u'One moment', u'Un instant'), [_own(u'The host is gone. You host the game now.', u"L'h\xf4te est parti. C'est toi qui h\xe9berges la partie maintenant."),
			_own(u'Linking the other players...', u'Connexion des autres joueurs...')], []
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
		return gone, [_own(u'The host starts the game again: joining it...', u"L'h\xf4te relance la partie : connexion...")], []
	if kind == 'resync':
		return _own(u'One moment', u'Un instant'), [_own(u'The game had become different for one of the players.', u"La partie n'\xe9tait plus la m\xeame chez l'un des joueurs."),
			_own(u'It starts again for everyone, from now...', u'Elle reprend pour tout le monde, \xe0 partir de maintenant...')], []
	return u'', [], []


def show(kind, seats):
	_state['kind'], _state['seats'] = kind, [int(s) for s in seats]
	gone = kind == 'board' and [r[0] for r in _rows()] or []
	_state['voted'] = [s for s in _state['voted'] if s in gone]
	_state['dirty'] = True
	oc4screens._changed()


def close():
	if _state['kind']:
		_state['kind'], _state['choice'], _state['voted'] = '', None, []
		_state['dirty'] = True
		oc4screens._changed()


def takeChoice():
	c = _state['choice']
	_state['choice'] = None
	return c


def resized():
	if _state['kind']:
		_state['dirty'], _state['drawn'] = True, None
		oc4screens._changed()


def _screen():
	return oc4screens.CyGInterfaceScreen('OpenCiv4Net', NET)


def relayout():
	"""(before the screens are drawn: the dialog laid out again if it changed)"""
	if not _state['dirty']:
		return
	_state['dirty'] = False
	title, lines, buttons = _state['kind'] and _content() or (u'', [], [])
	screen = _screen()
	if _state['kind'] and _state['drawn'] == (title, len(lines), buttons):
		# (only the texts have changed, a countdown's: a button held down stays the same one)
		for i, (x, y) in enumerate(_state['lines']):
			screen.setLabel('NetLine%d' % i, 'Background', u'<font=2>' + lines[i] + u'</font>', 1 << 2, x, y, 0, _cpe.FontTypes.GAME_FONT, _cpe.WidgetTypes.WIDGET_GENERAL, -1, -1)
		return
	_state['drawn'] = (title, len(lines), buttons)
	oc4screens.reset(NET)
	if not _state['kind']:
		_state['drawn'] = None
		oc4screens.hide(NET)
		return
	W, H = screen.getXResolution(), screen.getYResolution()
	screen.setDimensions(0, 0, W, H)
	screen.showScreen(_cpe.PopupStates.POPUPSTATE_IMMEDIATE, False)
	screen.setCloseOnEscape(False)
	general, font = _cpe.WidgetTypes.WIDGET_GENERAL, _cpe.FontTypes.GAME_FONT
	w = min(760, W - 40)
	h = 78 + 26 * len(lines) + 50 * len(buttons) + (16 if buttons else 0)
	x, y = (W - w) / 2, _state['kind'] == 'board' and 130 or max(60, (H - h) / 2 - 40) # (above it what the players say)
	screen.addPanel('NetBack', u'', u'', True, False, x, y, w, h, _cpe.PanelStyles.PANEL_STYLE_MAIN)
	screen.setLabel('NetTitle', 'Background', u'<font=3b>' + title + u'</font>', 1 << 2, W / 2, y + 16, 0, _cpe.FontTypes.TITLE_FONT, general, -1, -1)
	at = y + 58
	_state['lines'] = [(W / 2, at + 26 * i) for i in range(len(lines))]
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
		choice = buttons[ident][0]
		if choice:
			_state['choice'] = choice
		if choice.startswith('vote:'):
			_state['voted'] = _state['voted'] + [int(choice[5:])]
			_state['dirty'] = True
			oc4screens._changed()
	return 1


oc4screens.beforeDisplay.append(relayout)
