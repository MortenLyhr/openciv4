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
	"""openciv4's own words in the game's language (oc4words has German, Italian and Spanish)."""
	try:
		import oc4options
		import oc4words
		return oc4words.own(english, french, oc4options.language())
	except Exception:
		return english


# The server itself is away: every link of the game goes through it. What a player is told says what happens, what to
# do (wait, as a rule), and what becomes of the game.
_SAFE = (u'Nothing is lost: the game is as it was, and the server keeps the save of every turn.',
	u'Rien n\'est perdu : la partie est telle quelle, et le serveur garde la sauvegarde de chaque tour.')


def _server(seats):
	"""seats: (an update that is under way, seconds away, this computer is offline, this player hosts, it began as an update)"""
	update, seconds, offline, hosts, began = (list(seats) + [0, 0, 0, 0, 0])[:5]
	stop = _t('TXT_KEY_DROP_VOTE_QUIT_DESC') or u'Save the current game and continue later'
	if update:
		return _own(u'The server is being updated', u'Le serveur est mis \xe0 jour'), [
			seconds < 12 and _own(u'This takes a few seconds. The game stands still meanwhile.', u'Cela prend quelques secondes. La partie est en pause entre-temps.')
				or _own(u'It takes longer than usual: %d:%02d so far. If the new version does not start, the one before is put back by itself, within about a minute.',
					u'Cela prend plus de temps que d\'habitude : %d:%02d d\xe9j\xe0. Si la nouvelle version ne d\xe9marre pas, la pr\xe9c\xe9dente est remise toute seule, en une minute environ.') % (seconds // 60, seconds % 60),
			_own(u'You do not need to do anything: the game goes on by itself.', u'Tu n\'as rien \xe0 faire : la partie reprend toute seule.'),
			_own(*_SAFE)], []
	lines = [began and _own(u'The update of the server takes longer than usual.', u'La mise \xe0 jour du serveur prend plus de temps que d\'habitude.')
		or _own(u'The link to the server is broken.', u'La liaison avec le serveur est coup\xe9e.')]
	if offline:
		lines.append(_own(u'This computer is not on the internet. Check your connection.', u'Cet ordinateur n\'est pas connect\xe9 \xe0 Internet. V\xe9rifie ta connexion.'))
	lines.append(_own(u'Trying again every second, for %d:%02d now. The game goes on by itself when the server answers.',
		u'Nouvel essai chaque seconde, depuis %d:%02d. La partie reprend toute seule d\xe8s que le serveur r\xe9pond.') % (seconds // 60, seconds % 60))
	lines.append(_own(*_SAFE))
	if seconds < 30 and not offline:
		return _own(u'The server does not answer', u'Le serveur ne r\xe9pond pas'), lines, []
	if not offline and not began:
		lines.append(_own(u'If the others are still linked, the trouble is on your side: check your connection.',
			u'Si les autres sont toujours reli\xe9s, le probl\xe8me est de ton c\xf4t\xe9 : v\xe9rifie ta connexion.'))
	lines.append(_own(u'You can keep waiting, or stop here and come back later: the game stays in the server\'s list.',
		u'Tu peux attendre, ou arr\xeater ici et revenir plus tard : la partie reste dans la liste du serveur.'))
	buttons = [('quit', stop)]
	if not hosts:
		lines.append(_own(u'Going on alone leaves the shared game: the AI plays the others, in your copy only.',
			u'Continuer seul quitte la partie commune : l\'ordinateur joue les autres, dans ta copie seulement.'))
		buttons.insert(0, ('alone', _own(u'Go on alone: the AI plays the other players', u"Continuer seul : l'ordinateur joue les autres joueurs")))
	return _own(u'The server does not answer', u'Le serveur ne r\xe9pond pas'), lines, buttons


def words(which):
	"""A line for the game's messages about the server, as UTF-8."""
	return {
		'updated': _own(u'The server is updated. The game goes on as before.', u'Le serveur est \xe0 jour. La partie continue comme avant.'),
		'back': _own(u'The server answers again. The game goes on as before.', u'Le serveur r\xe9pond de nouveau. La partie continue comme avant.'),
		'update-alone': _own(u'The server is being updated. Play on: your turns are saved there again in a moment.',
			u'Le serveur est mis \xe0 jour. Continue \xe0 jouer : tes tours y seront de nouveau sauvegard\xe9s dans un instant.'),
		'fell': _own(u'No direct connection to the host. The game goes on through the server.', u'Pas de connexion directe avec l\'h\xf4te. La partie continue par le serveur.'),
		'stats-item': _own(u'Multiplayer statistics...', u'Statistiques multijoueur...'),
		'away-alone': _own(u'The server does not answer. Play on: your turns are saved there again when it is back.',
			u'Le serveur ne r\xe9pond pas. Continue \xe0 jouer : tes tours y seront de nouveau sauvegard\xe9s \xe0 son retour.'),
	}.get(which, u'').encode('utf-8')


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
			if not 0 <= seat < gc.getMAX_PLAYERS(): # (what another game said: the game looks it up with no check)
				raise ValueError(seat)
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
	if kind == 'server':
		return _server(seats)
	if kind == 'stats':
		return _statsContent()
	if kind == 'suggest':
		return _suggestContent(seats)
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
	if kind == 'movepick': # (this player's own window) who is to host
		me = _cpe.CyGlobalContext().getGame().getActivePlayer()
		buttons = [('move:%d' % s, s == me and _own(u'I host the game', u"J'h\xe9berge la partie") or _own(u'%s hosts the game', u'%s h\xe9berge la partie') % _names([s])) for s in seats]
		return _own(u'Let another player host', u"Changer d'h\xe9bergeur"), [
			_own(u'Who is to host? The players vote, and that player has to agree.', u'Qui doit h\xe9berger ? Les joueurs votent, et ce joueur doit accepter.'),
			_own(u'The game goes on as it is.', u'La partie continue telle quelle.')], buttons + [('moveclose', _t('TXT_KEY_MAIN_MENU_GO_BACK') or u'Go Back')]
	if kind == 'movevote': # (to host, who asked, votes needed, seconds left, being done, yeses, who answered...)
		to, by, needed, seconds, doing, yes = seats[:6]
		me = _cpe.CyGlobalContext().getGame().getActivePlayer()
		title = _own(u'Let another player host', u"Changer d'h\xe9bergeur")
		if doing:
			return title, [to == me and _own(u'You are to host the game.', u'Tu vas h\xe9berger la partie.') or _own(u'%s is to host the game.', u'%s va h\xe9berger la partie.') % _names([to]),
				_own(u'Trying whether everybody can reach that computer...', u'V\xe9rification que tous peuvent joindre cet ordinateur...')], []
		lines = [to == me and _own(u'%s asks: will you host the game from now on?', u"%s demande : veux-tu h\xe9berger la partie \xe0 partir de maintenant ?") % _names([by])
			or _own(u'%s asks: shall %s host the game from now on?', u"%s demande : %s doit-il h\xe9berger la partie \xe0 partir de maintenant ?") % (_names([by]), _names([to]))]
		if by == to and to != me:
			lines = [_own(u'%s would like to host the game from now on.', u'%s aimerait h\xe9berger la partie \xe0 partir de maintenant.') % _names([to])]
		elif by == to:
			lines = [_own(u'You asked to host the game from now on.', u'Tu as demand\xe9 \xe0 h\xe9berger la partie \xe0 partir de maintenant.')]
		elif by == me:
			lines = [_own(u'You asked that %s hosts the game from now on.', u'Tu as demand\xe9 que %s h\xe9berge la partie \xe0 partir de maintenant.') % _names([to])]
		lines.append(_own(u'Votes: %d of the %d needed. %d seconds left.', u'Votes : %d sur %d n\xe9cessaires. Encore %d secondes.') % (yes, needed, seconds))
		if to != me and to not in seats[6:]:
			lines.append(_own(u'%s has to agree.', u'%s doit accepter.') % _names([to]))
		if me in seats[6:]:
			return title, lines + [_own(u'You have answered.', u'Tu as r\xe9pondu.')], []
		return title, lines, [('moveyes', _own(u'Yes', u'Oui')), ('moveno', _own(u'No', u'Non'))]
	if kind == 'waitref':
		return _waitRef(seats, stop)
	if kind == 'newhost': # the host is gone, a server's lobby asks who goes on: (seconds left, this player's word or -1, then seat and votes of each)
		seconds, mine = seats[:2]
		me = _cpe.CyGlobalContext().getGame().getActivePlayer()
		who = [tuple(seats[i:i + 2]) for i in range(2, len(seats) - 1, 2)]
		lines = [_own(u'The host is gone. Who hosts the game from now on?', u"L'h\xf4te est parti. Qui h\xe9berge la partie maintenant ?"),
			_own(u'In %d seconds the server chooses by itself.', u'Dans %d secondes, le serveur choisit tout seul.') % seconds]
		buttons = []
		for seat, votes in who:
			label = seat == me and _own(u'I host the game', u"J'h\xe9berge la partie") or _own(u'%s hosts the game', u'%s h\xe9berge la partie') % _names([seat])
			label += u' (%d)' % votes
			buttons.append(('newhost:%d' % seat, seat == mine and _own(u'Your vote: ', u'Ton vote : ') + label or label))
		return _own(u'One moment', u'Un instant'), lines, buttons
	if kind == 'moved': # the hosting has come here, the others are on their way
		return _own(u'One moment', u'Un instant'), [_own(u'You host the game now.', u"C'est toi qui h\xe9berges la partie maintenant."),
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


def closeForGame():
	"""The game's own windows are over (a link made again, a vote ended). The statistics stay while a game is played: the player
	opened them, and changing the tick there makes the link anew."""
	if _state['kind'] == 'stats':
		try:
			import oc4host
			if oc4host.net_stats().get('active'):
				return
		except Exception:
			pass
	close()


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
	w = min(_state['kind'] == 'stats' and 900 or 760, W - 40)
	h = 78 + 26 * len(lines) + 50 * len(buttons) + (16 if buttons else 0)
	x, y = (W - w) / 2, _state['kind'] in ('board', 'movevote') and 130 or max(60, (H - h) / 2 - 40) # (above it what the players say)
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
	if notify == 0 and function == 'OC4NetOpen':
		_panel['open'] = not _panel['open']
		return 1
	if notify == 0 and function == 'OC4NetPause':
		_state['choice'] = 'pause'
		return 1
	if notify != 0 or function != 'NetChoice':
		return 0
	buttons = _content()[2]
	if 0 <= ident < len(buttons):
		choice = buttons[ident][0]
		if choice.startswith('stats'):
			_statsChoice(choice)
			return 1
		if choice:
			_state['choice'] = choice
		if choice.startswith('vote:'):
			_state['voted'] = _state['voted'] + [int(choice[5:])]
			_state['dirty'] = True
			oc4screens._changed()
	return 1


# ---------------------------------------------------------------- the players, in the interface's corner

# A message's way to another player and back, in milliseconds: the colours. The host runs up to 8 frames of 33 ms
# ahead of the slowest player, so up to about 260 ms the game goes at full speed; half of that is good.
_GOOD, _FAIR = 130, 260
_GREEN, _YELLOW, _RED, _DIM = u'120,230,120', u'245,215,90', u'255,110,100', u'190,190,190'
_panel = {'open': True, 'drawn': None, 'names': []}


def _coloured(text, colour):
	return u'<color=%s>%s</color>' % (colour, text)


def _short(text, most):
	return len(text) > most and text[:most - 1].rstrip() + u'\u2026' or text


def _pingText(ms):
	if ms < 0:
		return _coloured(u'...', _DIM)
	if ms >= 2000:
		return _coloured(_own(u'no answer', u'pas de r\xe9ponse'), _RED)
	return _coloured(u'%d ms' % ms, ms <= _GOOD and _GREEN or ms <= _FAIR and _YELLOW or _RED)


def _waiting(rows, paused, me):
	"""Who everyone is waiting for, in a line (and its colour)."""
	if paused >= 0:
		return paused == me and _own(u'You paused the game', u'Tu as mis en pause') or _own(u'Paused by %s', u'Pause : %s') % _short(_names([paused]), 18), _YELLOW
	slow = [r[0] for r in rows if r[3]]
	if slow:
		return (slow == [me] and _own(u"Waiting for your computer", u'On attend ton ordinateur') or
			_own(u"Waiting for %s's computer", u"On attend l'ordinateur de %s") % _short(_names([s for s in slow if s != me]), 18)), _RED
	turn = [r[0] for r in rows if r[4]]
	if not turn or len(turn) == len(rows):
		return u'', _DIM
	if turn == [me]:
		return _own(u'Everyone waits for you', u"Tout le monde t'attend"), _YELLOW
	if me in turn:
		return _own(u'Still playing: you and %d more', u'Jouent encore : toi et %d autres') % (len(turn) - 1), _DIM
	return _short(_own(u'Waiting for %s', u'On attend %s') % _names(turn), 34), _YELLOW


def players(mainId, rows, paused):
	"""A multiplayer game's players: how good the link to each is, who has not ended the turn, who is waited for, and
	the pause. rows: (seat, ms there and back, hosts the game, its computer is waited for, its turn goes on)."""
	screen = oc4screens.CyGInterfaceScreen('MainInterface', int(mainId))
	me = _cpe.CyGlobalContext().getGame().getActivePlayer()
	turn = [r[0] for r in rows if r[4]]
	if _state['kind'] == 'stats': # (its numbers anew, once a second, only while it is open)
		_stat['beat'] += 1
		if _stat['beat'] % 4 == 0:
			_state['dirty'] = True
			oc4screens._changed()
	oc4screens.netPaused[0] = paused
	oc4screens.netWaitsForMe[0] = len(rows) > 1 and turn == [me]
	try:
		import oc4host
		up = len(rows) > 1 and oc4host.ui_show_interface() == 0 and not oc4host.ui_city_screen_up()
	except Exception:
		up = len(rows) > 1
	others = [r for r in rows if r[0] != me]
	wait, colour = _waiting(rows, paused, me)
	now = up and (screen.getXResolution(), _panel['open'], paused >= 0, wait, colour, tuple([(r[0], r[1], r[2], r[4], _names([r[0]])) for r in others])) or None
	said = u'%s | %s' % (wait, u', '.join([u'%s %s%s' % (_names([r[0]]), r[1], r[4] and u' playing' or u'') for r in others]))
	if now == _panel['drawn'] and (now is None or screen._s.get('OC4NetPanel') is not None):
		return said.encode('utf-8')
	for name in _panel['names']:
		screen.deleteWidget(name)
	_panel['drawn'], _panel['names'] = now, []
	if now is None:
		return said.encode('utf-8')

	def put(name):
		_panel['names'].append(name)
		return name
	general, font, style = _cpe.WidgetTypes.WIDGET_GENERAL, _cpe.FontTypes.SMALL_FONT, _cpe.ButtonStyles.BUTTON_STYLE_STANDARD
	# (on the left under the research and gold lines: on the right the pop-ups would cover it)
	w = 268
	x, y = 6, 140
	shown = _panel['open'] and others or []
	h = 36 + 20 * len(shown) + (wait and 22 or 0)
	screen.addPanel(put('OC4NetPanel'), u'', u'', True, False, x, y, w, h, _cpe.PanelStyles.PANEL_STYLE_HUD_HELP)
	screen.setButtonGFC(put('OC4NetOpen'), u'<font=2>' + (_panel['open'] and _own(u'Hide Players', u'Cacher les joueurs') or _own(u'Players', u'Joueurs')) + u'</font>', '',
		x + 8, y + 6, 124, 24, general, -1, -1, style)
	screen.setButtonGFC(put('OC4NetPause'), u'<font=2>' + (paused >= 0 and _own(u'Go On', u'Reprendre') or _own(u'Pause', u'Pause')) + u'</font>', '',
		x + w - 132, y + 6, 124, 24, general, -1, -1, style)
	at = y + 35
	for i, (seat, ms, hosts, _, playing) in enumerate(shown):
		name = _short(_names([seat]), hosts and 14 or 20) + (hosts and _own(u' (host)', u' (h\xf4te)') or u'')
		screen.setLabel(put('OC4NetName%d' % i), 'Background', u'<font=2>' + (playing and name or _coloured(name, _DIM)) + u'</font>', 1 << 0, x + 12, at, -0.3, font, general, -1, -1)
		if not playing:
			screen.setLabel(put('OC4NetDone%d' % i), 'Background', u'<font=1>' + _coloured(_own(u'done', u'fini'), _DIM) + u'</font>', 1 << 1, x + w - 84, at + 2, -0.3, font, general, -1, -1)
		screen.setLabel(put('OC4NetPing%d' % i), 'Background', u'<font=2>' + _pingText(ms) + u'</font>', 1 << 1, x + w - 12, at, -0.3, font, general, -1, -1)
		at += 20
	if wait:
		screen.setLabel(put('OC4NetWait'), 'Background', u'<font=2>' + _coloured(wait, colour) + u'</font>', 1 << 2, x + w / 2, at + 1, -0.3, font, general, -1, -1)
	return said.encode('utf-8')


# ---------------------------------------------------------------- the referee gone, and who stands by for them

def _substitutes():
	"""The lobby's word of the vote (subs.go): (seconds until it counts, votes needed, this player's vote, votes to wait,
	[(place, votes, name)]), or None while nobody stands by."""
	import oc4host
	text = oc4host.net_stats().get('substitutes') or u''
	if isinstance(text, str): # (as the names came: UTF-8)
		text = text.decode('utf-8', 'replace')
	parts = text.split(u' ')
	try:
		subs = []
		for word in parts[4:]:
			place, votes, name = word.split(u':', 2)
			subs.append((int(place), int(votes), name.replace(u'\xa0', u' ')))
		return int(parts[0]), int(parts[1]), parts[2], int(parts[3].split(u':')[1]), subs
	except (ValueError, IndexError):
		return None


def _waitRef(seats, stop):
	title = _own(u'One moment', u'Un instant')
	if seats and seats[0] == 1:
		return title, [_own(u'A substitute referee is the referee now. The game goes on as soon as their page hosts it.', u"Un arbitre rempla\xe7ant est l'arbitre maintenant. La partie reprend d\xe8s que sa page l'h\xe9berge.")], [('quit', stop)]
	lines = [_own(u'The referee is gone. The game waits until it is back.', u"L'arbitre est parti. La partie attend son retour.")]
	vote = _substitutes()
	if vote is None:
		return title, lines, [('quit', stop)]
	seconds, needed, mine, waits, subs = vote
	if seconds > 0:
		lines.append(_own(u'In %s the votes count: a substitute referee takes over, or everybody waits.', u'Dans %s les votes comptent : un arbitre rempla\xe7ant prend le relais, ou tout le monde attend.') % (u'%d:%02d' % (seconds // 60, seconds % 60)))
	else:
		lines.append(_own(u'A substitute referee takes over, or everybody waits. Votes needed: %d.', u'Un arbitre rempla\xe7ant prend le relais, ou tout le monde attend. Votes n\xe9cessaires : %d.') % needed)
	buttons = []
	yours = _own(u'Your vote: ', u'Ton vote : ')
	for place, votes, name in subs:
		buttons.append(('substitute:%d' % place, (mine == unicode(place) and yours or u'') + _own(u'%s is the referee (%d)', u'%s est l\'arbitre (%d)') % (_short(name, 20), votes)))
	buttons.append(('substitute:wait', (mine == u'wait' and yours or u'') + _own(u'Wait for the referee (%d)', u"Attendre l'arbitre (%d)") % waits))
	return title, lines, buttons + [('quit', stop)]


# ---------------------------------------------------------------- how the players are linked (the game menu's item)

_stat = {'copied': False, 'beat': 0, 'kicked': []}


def _watchers(text):
	"""The lobby's word of who watches (watch.go): (seat, votes to send them away, of how many, name) of each."""
	if isinstance(text, str): # (as the names came: UTF-8)
		text = text.decode('utf-8', 'replace')
	rows = []
	for word in text.split(u' '):
		parts = word.split(u':', 3)
		try:
			rows.append((int(parts[0]), int(parts[1]), int(parts[2]), parts[3].replace(u'\xa0', u' ')))
		except (ValueError, IndexError):
			pass
	return rows


def _size(n):
	if n >= 1 << 20:
		return u'%.1f MB' % (n / 1048576.0)
	return u'%d KB' % ((n + 1023) / 1024)


def _how(code):
	return {'d': _own(u'direct', u'directe'), 't': _own(u'through the server (looking for a direct way)', u'par le serveur (recherche d\'un chemin direct)'), 'b': _own(u'through the server (no direct way was found)', u'par le serveur (aucun chemin direct trouv\xe9)'), 'o': _own(u'through the server (direct connection is off)', u'par le serveur (connexion directe d\xe9sactiv\xe9e)'), 'h': _own(u'through the server (the host has direct connection off)', u'par le serveur (l\'h\xf4te a d\xe9sactiv\xe9 la connexion directe)'), 'g': _own(u'through the server (as this game was made)', u'par le serveur (r\xe9glage de cette partie)'), 'p': _own(u'through the server (a program, not a browser)', u'par le serveur (un programme, pas un navigateur)'), 'w': _own(u'not linked yet', u'pas encore reli\xe9')}.get(code, code)


def _told(text):
	"""The lobby's word of everybody: (seat, how, ms to the server, able) of each."""
	rows = []
	for word in text.split():
		parts = word.split(':')
		try:
			rows.append((int(parts[0]), parts[1], int(parts[2]), parts[3]))
		except (ValueError, IndexError):
			pass
	return rows


def _statLines():
	"""What the statistics page says, a line each. No address of anybody is known here."""
	import oc4host
	s = oc4host.net_stats()
	me = _cpe.CyGlobalContext().getGame().getActivePlayer()
	pings = dict(s.get('pings') or [])
	rows = _told(s.get('told') or u'')
	host = ([r[0] for r in rows if r[1].startswith('H')] or [s.get('host', -1)])[0]

	def who(seat):
		return seat == 99 and _own(u'Referee', u'Arbitre') or seat == me and _own(u'You', u'Toi') or _names([seat])

	def ms(n):
		return n >= 0 and u'%d ms' % n or u'...'
	lines = [host == 99 and _own(u'A referee hosts the game.', u'Un arbitre h\xe9berge la partie.') or host == me and _own(u'You host the game.', u'Tu h\xe9berges la partie.') or host >= 0 and _own(u'%s hosts the game.', u'%s h\xe9berge la partie.') % _names([host]) or u'']
	if s.get('server'):
		lines.append((s.get('serverAway') and _own(u'The server does not answer right now. Link made again: %d times.', u'Le serveur ne r\xe9pond pas en ce moment. Lien refait : %d fois.') or _own(u'The server answers. Link made again: %d times.', u'Le serveur r\xe9pond. Lien refait : %d fois.')) % max(0, s.get('made', 1) - 1))
	if not rows: # (no lobby that tells of the links: the players by what the host measures)
		rows = [(seat, seat == host and 'H' or '', -1, '-') for seat in sorted(pings)]
	for seat, how, server, able in rows:
		parts = []
		if seat != host and seat in pings:
			parts.append(_own(u'%s to the host', u'%s jusqu\'\xe0 l\'h\xf4te') % ms(pings.get(seat, -1)))
		if server >= 0:
			parts.append(_own(u'%s to the server', u'%s jusqu\'au serveur') % ms(server))
		name = who(seat) + (seat == host and u' (%s)' % _own(u'host', u'h\xf4te') or u'')
		lines.append(u'%s: %s' % (name, u', '.join((not how.startswith('H') and how and [_how(how)] or []) + parts)))
	if s.get('server') and s.get('choice') == 1 and s.get('able', -1) >= 0:
		lines.append((_own(u'Your browser or network does not allow direct connections.', u'Ton navigateur ou ton r\xe9seau ne permet pas les connexions directes.'), _own(u'Your browser can connect directly only inside your own network.', u'Ton navigateur ne peut se connecter directement que dans ton propre r\xe9seau.'), _own(u'Your browser can connect directly.', u'Ton navigateur peut se connecter directement.'))[s['able']])
	if s.get('order', -1) >= 0 and not s.get('hosting'):
		lines.append(_own(u'Your orders come back after %d ms (usually %d ms).', u'Tes ordres reviennent apr\xe8s %d ms (d\'habitude %d ms).') % (s['order'], s.get('orderUsual', s['order'])))
	if s.get('server'):
		lines.append(_own(u'Through the server: %s sent, %s received. Direct: %s sent, %s received.', u'Par le serveur : %s envoy\xe9s, %s re\xe7us. Direct : %s envoy\xe9s, %s re\xe7us.') % (_size(s.get('sentServer', 0)), _size(s.get('gotServer', 0)), _size(s.get('sentDirect', 0)), _size(s.get('gotDirect', 0))))
	if s.get('watching'):
		lines.append(_own(u'You watch this game: you see the whole map, and nothing you do changes it.', u'Tu regardes cette partie : tu vois toute la carte, et rien de ce que tu fais ne la change.'))
	watchers = _watchers(s.get('watchers') or u'')
	if watchers:
		lines.append(_own(u'Watching (linked directly to the host): %d', u'Regardent (reli\xe9s directement \xe0 l\'h\xf4te) : %d') % len(watchers))
	for seat, yes, of, name in watchers:
		lines.append(yes and _own(u'%s: %d of %d voted to send them away', u'%s : %d sur %d ont vot\xe9 pour les renvoyer') % (_short(name, 24), yes, of) or _short(name, 24))
	lines.append(s.get('apart') and _own(u'This game differs from the host\'s and is being repaired.', u'Cette partie diff\xe8re de celle de l\'h\xf4te et est en cours de r\xe9paration.') or _own(u'The games are in sync.', u'Les parties sont synchronis\xe9es.'))
	return [l for l in lines if l], s


def _statsContent():
	lines, s = _statLines()
	buttons = []
	if s.get('server') and s.get('choice', -1) >= 0:
		buttons.append(('statsdirect', s['choice'] and _own(u'Direct connection: on. Turn off', u'Connexion directe : activ\xe9e. D\xe9sactiver') or _own(u'Direct connection: off. Turn on', u'Connexion directe : d\xe9sactiv\xe9e. Activer')))
	for seat, yes, of, name in _watchers(s.get('watchers') or u''):
		if seat in _stat['kicked']:
			buttons.append(('', _own(u'You voted to send %s away', u'Tu as vot\xe9 pour renvoyer %s') % _short(name, 20)))
		elif not s.get('watching'):
			buttons.append(('statskick:%d' % seat, _own(u'Vote to send %s away', u'Voter pour renvoyer %s') % _short(name, 20)))
	buttons += [('statscopy', _stat['copied'] and _own(u'Copied', u'Copi\xe9') or _own(u'Copy', u'Copier')), ('statsclose', _own(u'Close', u'Fermer'))]
	return _own(u'Multiplayer statistics', u'Statistiques multijoueur'), lines, buttons


def _statsChoice(choice):
	"""The page's own buttons: nothing of them is the host program's to hear."""
	import oc4host
	if choice == 'statsclose':
		_stat['copied'] = False
		close()
	elif choice == 'statscopy':
		title, lines, buttons = _statsContent()
		oc4host.copy_text((u'OpenCiv4, ' + title + u'\n' + u'\n'.join(lines)).encode('utf-8'))
		_stat['copied'] = True
	elif choice.startswith('statskick:'):
		seat = int(choice[10:])
		oc4host.net_kick(seat)
		_stat['kicked'] = _stat['kicked'] + [seat]
	elif choice == 'statsdirect':
		oc4host.net_direct(oc4host.net_stats().get('choice') != 1)
	_state['dirty'] = True
	oc4screens._changed()


def _suggestContent(seats):
	import oc4host
	to, could = seats[0], seats[1:]
	me = _cpe.CyGlobalContext().getGame().getActivePlayer()
	host = oc4host.net_stats().get('host', -1)
	lines = [host == me and _own(u'You host the game, and no direct connection can be made to you.', u'Tu h\xe9berges la partie, et aucune connexion directe n\'est possible avec toi.') or _own(u'No direct connection can be made to %s, who hosts the game.', u'Aucune connexion directe n\'est possible avec %s, qui h\xe9berge la partie.') % _names([host]), _own(u'These players could connect directly: %s.', u'Ces joueurs pourraient se connecter directement : %s.') % _names(could), _own(u'The game could be faster with another host. The players vote; nothing changes without it.', u'La partie pourrait \xeatre plus rapide avec un autre h\xf4te. Les joueurs votent ; rien ne change sans vote.')]
	return _own(u'A better host?', u'Un meilleur h\xf4te ?'), lines, [('move:%d' % to, to == me and _own(u'Ask for a vote: I host the game', u'Demander un vote : j\'h\xe9berge la partie') or _own(u'Ask for a vote: %s hosts the game', u'Demander un vote : %s h\xe9berge la partie') % _names([to])), ('moveclose', _own(u'Not now', u'Pas maintenant'))]


oc4screens.beforeDisplay.append(relayout)
