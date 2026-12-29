## openciv4: the servers and their games, in the main menu's Multiplayer (the browser version's).
##
## A list of servers; signed in to one, its games, a new one set up as a Custom Game is, a game's staging room
## with its seats, and off into the game. All of it is drawn here, in the custom game page's look; the page
## speaks to the servers (oc4host.servers, tools/wasm/servers.js): it is given orders as JSON and says how
## things stand each time something has changed. The words are the game's own where its texts have them
## (TXT_KEY_MAIN_MENU_..., TXT_KEY_PITBOSS_..., TXT_KEY_STAGING_ROOM_..., XML/Text).

import json
import CvPythonExtensions as _cpe
import oc4screens
import oc4menu
from oc4menu import _t, _own, _u, _button, _label, _setupPanel, _setupParent, _setupField, _setupLabel, _setupSection

_L = {
	'page': 'games', # games, room, sit, make, add, account, confirm
	'now': None,     # what the page said last
	'n': 0,          # the orders so far
	'busy': 0,       # the one that is awaited
	'then': None,    # what to do when it has ended
	'said': u'', 'good': False, # the line at the bottom
	'game': '',      # the room's game
	'started': None, # whether that one had started when it was looked at last
	'sit': {}, 'make': None, 'confirm': None,
	'who': None, 'asked': 0, # who is signed in, for the main menu, and the frames since that was asked
	'account': False, # the account is to be shown once its server has answered
}
_GOLD = u'<color=229,207,161>%s</color>'


# Direct links to the host's page are each player's own choice, kept by the browser (tools/wasm/servers.js, 'oc4-direct'): asked
# wherever a game is made and a seat or the referee's place is taken.
def _directLabel():
	return _own(u'Direct connection (faster when possible)', u'Connexion directe (plus rapide si possible)')


def _directNote():
	return _own(u"The host and you can then see each other's internet address.", u"L'h\xf4te et toi pouvez alors voir l'adresse internet l'un de l'autre.")


def _directNow():
	return bool((_L['now'] or {}).get('direct', True))
_GREY = u'<color=188,200,230>%s</color>'


def _host():
	import oc4host
	return oc4host


def there():
	"""Whether this openciv4 has servers to show (the browser version, on a page for them)."""
	import os
	return bool(os.environ.get('OC4_LOBBY')) and hasattr(_host(), 'servers')


def making():
	return _L['page'] == 'make'


def _order(do, then=None, **more):
	_L['n'] += 1
	_L['busy'], _L['then'] = _L['n'], then
	_L['said'] = u''
	more.update({'do': do, 'n': _L['n']})
	_host().servers(json.dumps(more))


def _say(text, good=False):
	_L['said'], _L['good'] = text, good


def _plain(text):
	"""Others' words, which are no markup."""
	return _u(text or u'').replace(u'<', u'\u2039').replace(u'>', u'\u203a').replace(u'[', u'(').replace(u']', u')')


def _fit(text, width):
	if oc4screens._textWidth(text) <= width:
		return text
	while text and oc4screens._textWidth(text.rstrip() + u'\u2026') > width:
		text = text[:-1]
	return text.rstrip() + u'\u2026'


def opened(trouble=u''):
	_L.update({'page': 'games', 'now': None, 'busy': 0, 'then': None, 'said': trouble, 'good': False, 'confirm': None, 'account': False, 'asked': 0})
	_host().servers(json.dumps({'do': 'open', 'n': 0}))


def signedIn():
	"""Who is signed in at the server used last: {'name', 'at'}, or None."""
	return _L['who'] if there() else None


def signedInChanged():
	"""Each frame while the main menu is up: whether that is somebody else now (looked at about once a second)."""
	if not there():
		return False
	_L['asked'] -= 1
	if _L['asked'] > 0:
		return False
	_L['asked'] = 30
	was, _L['who'] = _L['who'], json.loads(_host().servers(json.dumps({'do': 'who'})) or 'null')
	return was != _L['who']


def openAccount():
	"""From the main menu: the account of who is signed in there."""
	at = _L['who']['at']
	opened()
	_L['account'] = True
	_order('server', at=at)


def _account(now):
	_L['page'], _L['name'], _L['shown'] = 'account', now['me']['name'] or u'', now['me']
	_order('prepare', add=True)


def look():
	"""Each frame while the pages are up: what has changed since."""
	text = _host().servers('')
	if not text:
		return
	first = _L['now'] is None
	was, now = _L['now'], json.loads(text)
	_L['now'] = now
	if was and was['state'] != 'in' and now['state'] == 'in':
		_L['said'] = u'' # (signed in: the line about the window is done with)
	redraw = first or _L['page'] in ('games', 'room')
	if first and now['state'] == 'none' and not _L['account'] and len(now['servers']) == 1 and not now['invite']:
		_order('server', at=now['servers'][0]['at']) # (there is nothing to choose)
	# (the server away for a moment, an update of it as a rule: the page asks again by itself, and the player is told to wait)
	if now.get('away') and not _L.get('away'):
		_L['away'] = True
		_say(_own(u'The server does not answer: it may be being updated. Trying again by itself. Your games and saves there are kept.',
			u'Le serveur ne r\xe9pond pas : il est peut-\xeatre mis \xe0 jour. Nouvel essai automatique. Tes parties et sauvegardes y sont conserv\xe9es.'))
		redraw = True
	elif not now.get('away') and _L.get('away'):
		_L['away'] = False
		_say(_own(u'The server answers again.', u'Le serveur r\xe9pond de nouveau.'), True)
		redraw = True
	if now['trouble']:
		_say(_u(now['trouble']).replace(u'multiplayer: ', u'').split(u'\n')[-1])
		_host().servers(json.dumps({'do': 'heard'}))
	done = now['done']
	if done and done['n'] == 'signin':
		if _L['page'] == 'account' and done != (was or now)['done']:
			_keep()
			redraw = True
		_say(_u(done['what']))
	elif done and done['n'] == _L['busy']:
		then, _L['busy'], _L['then'] = _L['then'], 0, None
		if not done['ok']:
			_keep()
			_say(_u(done['what']))
		elif then:
			then(done['what'])
		redraw = True
	if now['play']:
		oc4menu._state['choice'] = ('relay', now['play'].encode('utf-8'))
	if _L['account'] and not _L['busy']:
		_L['account'], redraw = False, True
		if now['state'] == 'in': # (else the page says how it is)
			_account(now)
	if _L['page'] == 'account' and now['state'] == 'in' and now['me'] != _L['shown']: # (come back from the window with Steam or Discord added)
		_keep()
		if _L['name'] == (_L['shown']['name'] or u''): # (who had none has the one from Discord now)
			_L['name'] = now['me']['name'] or u''
		for way, text in (('steam', _own(u'Steam is added. Both now lead to this account.', u'Steam est ajout\xe9. Les deux m\xe8nent maintenant \xe0 ce compte.')),
				('discord', _own(u'Discord is added. Both now lead to this account.', u'Discord est ajout\xe9. Les deux m\xe8nent maintenant \xe0 ce compte.'))):
			if now['me'][way] and not _L['shown'][way]:
				_say(text, True)
		_L['shown'], redraw = now['me'], True
	_invited(now)
	if _L['page'] in ('room', 'account', 'make', 'sit') and now['state'] not in ('in', 'asking'):
		_L['page'], redraw = 'games', True
	if _L['page'] == 'room':
		game = _game()
		if game is None:
			if now['state'] == 'in':
				_L['page'] = 'games'
				_say(_own(u'This game is not here any more.', u"Cette partie n'est plus l\xe0."))
		else:
			# (its host has launched it: whoever sits in the room goes along)
			if game['started'] and _L['started'] is False and _mine(game) >= 0 and not _L['busy'] and not oc4menu._state['choice']:
				_play()
			_L['started'] = game['started']
			if _L.pop('first', False):
				_openSit(0)
	if redraw:
		oc4menu._draw()


def _invited(now):
	invite = now['invite']
	if not invite or _L['busy'] or _L['page'] not in ('games',):
		return
	if not invite['known']:
		_ask(_own(u'This link leads to the server %s, which you have not used before. Only go there if you know who sent it.',
			u"Ce lien m\xe8ne au serveur %s, que tu n'as jamais utilis\xe9. N'y va que si tu sais qui l'a envoy\xe9.") % _plain(invite['host']),
			_own(u'Go there', u'Y aller'), lambda: _order('add', text=invite['at']), lambda: _order('uninvite'))
	elif now['at'] == invite['at'] and now['state'] == 'in':
		if [g for g in now['games'] if g['id'] == invite['game']]:
			_enterRoom(invite['game'])
		else:
			_say(_own(u'This game is not here any more.', u"Cette partie n'est plus l\xe0."))
		_order('uninvite')


def _game():
	for g in _L['now'] and _L['now']['games'] or ():
		if g['id'] == _L['game']:
			return g
	return None


def _subs(game):
	"""The substitute referees in line (a server of before says nothing of them)."""
	return (game.get('referee') or {}).get('substitutes') or []


def _mine(game):
	for i, s in enumerate(game['seats']):
		if s['mine']:
			return i
	return -1


def _free(game):
	return len([s for s in game['seats'] if not s['taken']])


def _enterRoom(id):
	_L['game'], _L['started'], _L['page'] = id, None, 'room'


def _play():
	_order('play', id=_L['game'])
	_say(_t('TXT_KEY_MAIN_MENU_LAUNCHING', u'Launching Civilization 4!'), True)


def _ask(text, yes, do, no=None):
	_L['confirm'] = {'text': text, 'yes': yes, 'do': do, 'no': no, 'back': _L['page']}
	_L['page'] = 'confirm'


# ---------------------------------------------------------------- the pages

def draw(screen, W, H):
	_setupPanel(screen, 'CGBackdrop', '__setupBackdrop', 0, 0, W, H)
	if _L['now'] is None:
		return
	{'games': _gamesPage, 'room': _roomPage, 'sit': _sitPage, 'make': _makePage, 'add': _addPage, 'account': _accountPage,
		'confirm': _confirmPage}[_L['page']](screen, W, H)


def _frame(screen, W, H, title, right):
	"""The header and the bar with the buttons, as the custom game page's: (x, width, top, bottom) of what is between."""
	w = min(W - 52, 1344)
	x, y = (W - w) / 2, 20
	_setupPanel(screen, 'LBHeader', '__setupPanel', x, y, w, 48)
	_label(screen, 'LBTitle', _fit(title, w * 2 / 5), x + 15, y + 10, '4b')
	_label(screen, 'LBRight', u'<color=203,212,236>%s</color>' % right, x + w - 15, y + 15, 2, 1 << 1)
	fy = H - 66
	_setupPanel(screen, 'LBActions', '__setupPanel', x, fy, w, 46)
	_flat(screen, 'LBBack', _t('TXT_KEY_MAIN_MENU_GO_BACK', u'Go Back'), x + 7, fy + 6, 116, 34)
	return x, w, y + 60, H - 78


def _flat(screen, name, text, x, y, w, h=34, primary=False, parent=None):
	_button(screen, name, text, x, y, w, h)
	screen.setStyle(name, primary and '__setupPrimary' or '__setupField')
	if parent:
		_setupParent(screen, name, parent)


def _tell(screen, x, w, y, text=u''):
	"""The bar's line: what went wrong or right, else what there is to know here."""
	if _L['busy'] and not _L['said']:
		text = _own(u'One moment\u2026', u'Un instant\u2026')
	said = _L['said'] or text
	colour = _L['said'] and not _L['good'] and u'255,172,139' or u'203,212,236'
	_label(screen, 'LBSaid', u'<color=%s>%s</color>' % (colour, _fit(_plain(said), w)), x + w / 2, y, 2, 1 << 2)


def _gamesPage(screen, W, H):
	now = _L['now']
	x, w, top, bottom = _frame(screen, W, H, _t('TXT_KEY_MAIN_MENU_MULTIPLAYER', u'Multiplayer'), now['at'] and now['host'] or u'')
	left, gap, under = max(270, w * 25 / 100), 12, 0
	me = now['me']
	if me:
		under = 122
		_setupPanel(screen, 'LBMe', '__setupPanel', x, bottom - 110, left, 110)
		_label(screen, 'LBMeName', _GOLD % _fit(_plain(me['name'] or _own(u'Signed in', u'Connect\xe9')), left - 26), x + 13, bottom - 100, '2b')
		_label(screen, 'LBMeAt', _GREY % _fit(now['host'], left - 26), x + 13, bottom - 80)
		_flat(screen, 'LBAccount', _own(u'My Account', u'Mon compte'), x + 10, bottom - 46, left - 20)
	_setupSection(screen, 'LBServers', _own(u'Servers', u'Serveurs'), x, top, left, bottom - top - under - 46)
	inside = left - 37
	for i, s in enumerate(now['servers']):
		_flat(screen, 'LBServer%d' % i, _fit(s['host'], inside - 14), 0, i * 38, inside, 32, s['at'] == now['at'], 'LBServers')
	by = bottom - under - 40
	half = (left - gap) / 2
	forget = [s for s in now['servers'] if s['at'] == now['at'] and s['added']]
	_flat(screen, 'LBAdd', _own(u'Add a Server', u'Ajouter un serveur'), x, by, forget and half or left)
	if forget:
		_flat(screen, 'LBForget', _own(u'Remove', u'Retirer'), x + half + gap, by, half)

	gx, gw = x + left + gap, w - left - gap
	title = now['at'] and u'%s: %s' % (_t('TXT_KEY_MAIN_MENU_MULTIPLAYER_INTERNET_GAMES', u'Internet Games'), now['host']) or _t('TXT_KEY_MAIN_MENU_MULTIPLAYER_INTERNET_GAMES', u'Internet Games')
	_setupPanel(screen, 'LBGamesFrame', '__setupPanel', gx, top, gw, bottom - top)
	_label(screen, 'LBGamesTitle', _GOLD % title, gx + 13, top + 10, '2b')
	middle, my = gx + gw / 2, top + (bottom - top) / 2 - 60
	fy = H - 60
	note = u''

	def lines(all):
		for i, line in enumerate(all):
			_label(screen, 'LBText%d' % i, _fit(line, gw - 40), middle, my + 24 * i, 3, 1 << 2)
		return my + 24 * len(all) + 20

	if now['state'] == 'none':
		lines([_own(u'Choose a server.', u'Choisis un serveur.')])
	elif now['state'] == 'asking':
		lines([_t('TXT_KEY_CONNECT_UPDATE_HOST_ATTEMPT', u'Contacting host...')])
	elif now['state'] == 'trouble':
		at = lines([_plain(now['why'])])
		_flat(screen, 'LBAgain', _own(u'Try Again', u'R\xe9essayer'), middle - 100, at, 200)
	elif now['state'] == 'out' and not now['ready']:
		at = lines([_own(u'This server is still being set up. Come back later.', u'Ce serveur est encore en pr\xe9paration. Reviens plus tard.')])
		_flat(screen, 'LBAgain', _own(u'Try Again', u'R\xe9essayer'), middle - 100, at, 200)
	elif now['state'] == 'out':
		at = lines([now['invite'] and _own(u'Sign in to join the game you are invited to.', u'Connecte-toi pour rejoindre la partie o\xf9 tu es invit\xe9.')
			or _own(u'Sign in to see the games, to join one or to host your own.', u'Connecte-toi pour voir les parties, en rejoindre une ou h\xe9berger la tienne.'),
			_own(u'A small window opens for it; the game goes on here.', u"Une petite fen\xeatre s'ouvre pour cela ; le jeu continue ici.")])
		_flat(screen, 'LBSignSteam', _own(u'Sign in through Steam', u'Se connecter avec Steam'), middle - 140, at, 280, 40, True)
		if now['discord']:
			_flat(screen, 'LBSignDiscord', _own(u'Sign in through Discord', u'Se connecter avec Discord'), middle - 140, at + 50, 280, 40, True)
		note = _own(u'The server learns only your player number (and your name at Discord). Never your password or e-mail.',
			u"Le serveur n'apprend que ton num\xe9ro de joueur (et ton nom sur Discord). Jamais ton mot de passe ni ton e-mail.")
		if not now.get('own', True): # (a server somebody added: this page cannot vouch for what it shows in its window)
			note = _own(u'This server is not this page\'s own. Type your password only if the window\'s address is steamcommunity.com or discord.com.',
				u"Ce serveur n'est pas celui de cette page. Ne tape ton mot de passe que si l'adresse de la fen\xeatre est steamcommunity.com ou discord.com.")
	else:
		_gamesTable(screen, gx, top + 34, gw, bottom - top - 34)
		if not now['games']:
			lines([_own(u'No games yet. Host one, and send your friends its invite link.', u"Aucune partie pour le moment. H\xe9berges-en une et envoie l'invitation \xe0 tes amis.")])
		older = [g for g in now['games'] if g['update'] and g['update']['may'] and g['version']]
		if older:
			note = _own(u'OpenCiv4 %s is out. Open your game to update it: %s', u'OpenCiv4 %s est sorti. Ouvre ta partie pour la mettre \xe0 jour : %s') % (older[0]['update']['to'], _plain(older[0]['settings']['Name']))
		if me['creates'] == 'yes':
			_flat(screen, 'LBHost', _t('TXT_KEY_HOST_GAME', u'Host Game'), x + w - 189, fy, 182, 34, True)
		elif me['creates'] == 'ask':
			_flat(screen, 'LBAskLeave', _own(u'Ask to Host Games', u'Demander \xe0 h\xe9berger'), x + w - 249, fy, 242)
			note = _own(u'You can join games. An administrator can let you host your own.', u"Tu peux rejoindre des parties. Un administrateur peut te laisser h\xe9berger les tiennes.")
		else:
			note = _own(u'You have asked to host games. An administrator will look at it.', u'Tu as demand\xe9 \xe0 h\xe9berger des parties. Un administrateur va regarder.')
	_tell(screen, x + 130, w - 390, fy + 8, note)


def _columns(x, w, parts, gap=8):
	space = w - 12 - gap * (len(parts) - 1)
	out, at = [], x + 6
	for p in parts:
		out.append((at, space * p / 100))
		at += out[-1][1] + gap
	return out


def _table(screen, name, x, y, w, h, parts, titles):
	"""A header and a panel under it that scrolls: its columns, inside."""
	inside = w - 36
	_setupPanel(screen, name + 'Head', '__setupBand', x + 1, y, w - 2, 30)
	columns = _columns(0, inside, parts)
	for i, title in enumerate(titles):
		_label(screen, '%sTitle%d' % (name, i), _GOLD % title, x + 10 + columns[i][0], y + 8, '2b')
	_setupPanel(screen, name, 'PANEL_STYLE_EMPTY', x + 10, y + 34, w - 20, h - 42, True)
	return inside, columns


def _row(screen, name, panel, i, inside, mine):
	_setupPanel(screen, '%sRow%d' % (name, i), mine and '__setupHuman' or i % 2 and '__setupBand' or '__setupStripe', 0, i * 36, inside, 35)
	_setupParent(screen, '%sRow%d' % (name, i), panel)


def _gamesTable(screen, x, y, w, h):
	inside, columns = _table(screen, 'LBGames', x, y, w, h, (28, 17, 17, 8, 9, 12, 9), (_own(u'Game', u'Partie'), _own(u'Mod', u'Mod'),
		_t('TXT_KEY_PITBOSS_MAP', u'Map').rstrip(u': '), _own(u'Version', u'Version'), _own(u'Players', u'Joueurs'), _own(u'Status', u'\xc9tat'), u''))
	games = _L['now']['games']
	games.sort(key=lambda g: not (g['made'] or _mine(g) >= 0)) # (the player's own first)
	for i, g in enumerate(games):
		s, mine = g['settings'], _mine(g) >= 0
		_row(screen, 'LBGames', 'LBGames', i, inside, mine or g['made'])
		seats = len(g['seats'])
		cells = (_plain(s['Name']), _plain(s['ModLabel'] or s['Mod'] or u'Beyond the Sword'), _plain(s['Map']).replace(u'_', u' '), _plain(g['version']), u'%d/%d' % (seats - _free(g), seats), _status(g))
		for k, text in enumerate(cells):
			_setupLabel(screen, 'LBGames', 'LBCell%d_%d' % (k, i), _fit(text, columns[k][1]), columns[k][0], i * 36 + 10)
		_flat(screen, 'LBOpen%d' % i, not mine and _free(g) and _t('TXT_KEY_MAIN_MENU_JOIN', u'Join') or _own(u'Open', u'Ouvrir'),
			columns[6][0], i * 36 + 4, columns[6][1], 27, False, 'LBGames')


def _status(g):
	if g['status']:
		return _own(u'Turn %d', u'Tour %d') % g['status']['turn']
	if g['started']:
		return _own(u'Started', u'Commenc\xe9e')
	return g['locked'] and _t('TXT_KEY_MAIN_MENU_PASSWORD', u'Password') or _own(u'Open', u'Ouverte')


def _typeName(kind, name):
	"""An option's name in this game's texts, from its type (a mod's which is not here: from the type)."""
	gc = _cpe.CyGlobalContext()
	try:
		i = gc.getInfoTypeForString(str(name))
		if i >= 0:
			return getattr(gc, kind)(i).getDescription()
	except Exception:
		pass
	return u' '.join([p.capitalize() for p in _u(name).split(u'_')[1:]])


def _roomPage(screen, W, H):
	now, g = _L['now'], _game()
	if g is None:
		return
	s, mine, free, host = g['settings'], _mine(g), _free(g), g['runs']
	x, w, top, bottom = _frame(screen, W, H, _plain(s['Name']), u'%s, %s' % (_t('TXT_KEY_MAIN_MENU_STAGING_NAME', u'Staging Room'), now['host']))
	gap, right = 12, max(300, w * 31 / 100)
	left = w - right - gap

	_setupPanel(screen, 'LBSeatsFrame', '__setupPanel', x, top, left, bottom - top)
	inside, columns = _table(screen, 'LBSeats', x, top + 1, left, bottom - top - 1, (27, 31, 16, 26), (_t('TXT_KEY_MAIN_MENU_PLAYER', u'Player'),
		_t('TXT_KEY_PITBOSS_LEADER', u'Leader'), _own(u'Status', u'\xc9tat'), u''))
	live = g['status'] and g['status']['seats'] or []
	judge = g.get('referee') # (a server of before says nothing of it)
	judges = judge and judge['mine']
	if judge:
		_row(screen, 'LBSeats', 'LBSeats', 0, inside, judges)
		name = judge['taken'] and _plain(judge['name']) or judge['here'] and _own(u'A program', u'Un programme') or _GREY % _own(u'Nobody yet', u'Personne encore')
		waits = judge['taken'] and not judge.get('accepted', True) # (of a hidden game: for who made it)
		state = waits and _own(u'To be accepted', u'\xc0 accepter') or judge['here'] and _t('TXT_KEY_PITBOSS_STATUS_INGAME', u'In Game!') or judge['taken'] and (g['started'] and _own(u'Away', u'Absent') or _t('TXT_KEY_MAIN_MENU_READY', u'Ready')) or u''
		for k, text in enumerate((name, _own(u'Referee', u'Arbitre'), state)):
			_setupLabel(screen, 'LBSeats', 'LBJudge%d' % k, _fit(text, columns[k][1]), columns[k][0], 10)
		if not judge['taken'] and mine < 0:
			_flat(screen, 'LBJudge', _own(u'Be the Referee', u"\xcatre l'arbitre"), columns[3][0], 4, columns[3][1], 27, False, 'LBSeats')
		elif judge['taken'] and (judges or host):
			at, width = columns[3]
			if waits and host:
				width = (width - 6) / 2
				_flat(screen, 'LBAccept', _own(u'Accept', u'Accepter'), at, 4, width, 27, True, 'LBSeats')
				at += width + 6
			_flat(screen, 'LBUnjudge', judges and _own(u'Leave', u'Quitter') or _t('TXT_KEY_PITBOSS_KICK', u'Kick'), at, 4, width, 27, False, 'LBSeats')
	# (substitute referees, below the referee: in line to take the place, when the players choose them. subs.go)
	subs = _subs(g)
	subRows = judge and judge.get('substitutesMost') is not None and min(judge['substitutesMost'], len(subs) + 1) or 0
	standsIn = [k for k, sub in enumerate(subs) if sub['mine']]
	for k in range(subRows):
		sub = k < len(subs) and subs[k] or None
		ry = (1 + k) * 36
		_row(screen, 'LBSeats', 'LBSeats', 1 + k, inside, sub and sub['mine'])
		waits = sub and not sub['accepted']
		name = sub and _plain(sub['name']) or _GREY % _own(u'Nobody yet', u'Personne encore')
		state = waits and _own(u'To be accepted', u'\xc0 accepter') or sub and sub['here'] and _own(u'Standing by', u'En attente') or sub and g['started'] and _own(u'Away', u'Absent') or sub and _t('TXT_KEY_MAIN_MENU_READY', u'Ready') or u''
		for c, text in enumerate((name, _own(u'Substitute referee %d', u'Arbitre rempla\xe7ant %d') % (k + 1), state)):
			_setupLabel(screen, 'LBSeats', 'LBSubText%d_%d' % (c, k), _fit(text, columns[c][1]), columns[c][0], ry + 10)
		if sub is None and mine < 0 and not judges and not standsIn:
			_flat(screen, 'LBSubTake%d' % k, _own(u'Stand By', u'Se proposer'), columns[3][0], ry + 4, columns[3][1], 27, False, 'LBSeats')
		elif sub and (sub['mine'] or host):
			at, width = columns[3]
			if waits and host:
				width = (width - 6) / 2
				_flat(screen, 'LBSubAccept%d' % k, _own(u'Accept', u'Accepter'), at, ry + 4, width, 27, True, 'LBSeats')
				at += width + 6
			_flat(screen, 'LBSubLeave%d' % k, sub['mine'] and _own(u'Leave', u'Quitter') or _t('TXT_KEY_PITBOSS_KICK', u'Kick'), at, ry + 4, width, 27, False, 'LBSeats')
	for i, seat in enumerate(g['seats']):
		row = i + (judge and 1 or 0) + subRows
		_row(screen, 'LBSeats', 'LBSeats', row, inside, seat['mine'])
		at = i < len(live) and live[i] or None
		here = g['running'] and at is not None and at['state'] == 'here'
		plays = at and at['leader'] and u'%s, %s' % (at['leader'], at['civ']) or seat['plays'] or (not g['started'] and seat['taken'] and _t('TXT_KEY_MAIN_MENU_RANDOM', u'Random')) or u''
		if not seat['taken']:
			state = g['started'] and _t('TXT_KEY_PITBOSS_COMPUTER', u'Computer') or u''
		elif not g['started']:
			state = _t('TXT_KEY_MAIN_MENU_READY', u'Ready')
		elif here:
			state = _t('TXT_KEY_PITBOSS_STATUS_INGAME', u'In Game!')
		else:
			state = g['running'] and at is not None and at['state'] == 'ai' and _t('TXT_KEY_PITBOSS_COMPUTER', u'Computer') or _own(u'Away', u'Absent')
		name = seat['taken'] and _plain(seat['name'] or _t('TXT_KEY_MAIN_MENU_PLAYER', u'Player')) or _GREY % _own(u'Open seat', u'Place libre')
		for k, text in enumerate((name, _fit(_plain(plays), columns[1][1]), state)):
			_setupLabel(screen, 'LBSeats', 'LBSeat%d_%d' % (k, i), text, columns[k][0], row * 36 + 10)
		bx, bw = columns[3][0], (columns[3][1] - 6) / 2
		if not seat['taken'] and (judges or judge and judge['knew']):
			pass # (who has seen all of it does not play)
		elif not seat['taken'] and (mine < 0 or not g['started']):
			_flat(screen, 'LBTake%d' % i, mine < 0 and _t('TXT_KEY_MAIN_MENU_JOIN', u'Join') or _own(u'Move Here', u'Venir ici'), bx, row * 36 + 4, columns[3][1], 27, mine < 0, 'LBSeats')
		elif seat['mine'] and not g['started']:
			_flat(screen, 'LBChange%d' % i, _own(u'Change', u'Changer'), bx, row * 36 + 4, bw, 27, False, 'LBSeats')
			_flat(screen, 'LBStand%d' % i, _own(u'Leave', u'Quitter'), bx + bw + 6, row * 36 + 4, bw, 27, False, 'LBSeats')
		elif seat['taken'] and (seat['mine'] or host):
			_flat(screen, 'LBStand%d' % i, seat['mine'] and _own(u'Leave', u'Quitter') or _t('TXT_KEY_PITBOSS_KICK', u'Kick'), bx, row * 36 + 4, columns[3][1], 27, False, 'LBSeats')

	_setupSection(screen, 'LBSettings', _t('TXT_KEY_MAIN_MENU_SETTINGS', u'Settings'), x + left + gap, top, right, bottom - top)
	rows = [(_own(u'Mod', u'Mod'), s['ModLabel'] or s['Mod'] or u'Beyond the Sword'), (_t('TXT_KEY_PITBOSS_MAP', u'Map').rstrip(u': '), s['Map'].replace(u'_', u' ')),
		(_t('TXT_KEY_PITBOSS_SIZE', u'Size').rstrip(u': '), g['size']), (_t('TXT_KEY_PITBOSS_SPEED', u'Speed').rstrip(u': '), g['speed']),
		(_t('TXT_KEY_PITBOSS_DIFFICULTY', u'Difficulty').rstrip(u': '), g['difficulty']), (_t('TXT_KEY_STAGING_ROOM_CIVS_TAG', u'Civilizations').rstrip(u': '), u'%d' % s['Civs'])]
	if g['version']:
		rows.insert(1, (_own(u'Version', u'Version'), g['version']))
	if s.get('Before'): # (for the others: who made the game did it)
		was = s['Before']['Version'] or (g['back'] and g['back']['to']) or u'?'
		rows.insert(2, (_own(u'Before', u'Avant'), s['Before']['Turn'] >= 0 and _own(u'%s, to turn %d', u"%s, jusqu'au tour %d") % (was, s['Before']['Turn']) or was))
	for key, tag, fallback, kind in (('Climate', 'CLIMATE', u'Climate', 'getClimateInfo'), ('Sea', 'SEALEVEL', u'Sea Level', 'getSeaLevelInfo'), ('Era', 'ERA', u'Era', 'getEraInfo')):
		if s.get(key):
			rows.append((_t('TXT_KEY_PITBOSS_' + tag, fallback).rstrip(u': '), _typeName(kind, s[key])))
	rows.append((_t('TXT_KEY_MP_OPTION_TURN_TIMER', u'Turn Timer'), dict(oc4menu._timers()).get(s['Timer'], u'')))
	rows.append((_own(u'Who drops out', u'Joueur absent'), s['Wait'] and _own(u'awaited %d min', u'attendu %d min') % s['Wait'] or _own(u'awaited', u'attendu')))
	if s.get('Secret'):
		rows.append((_own(u'Hidden game', u'Partie cach\xe9e'), _own(u'first version', u'premi\xe8re version')))
	elif s.get('Referee'):
		rows.append((_t('TXT_KEY_MAIN_MENU_HOST', u'Host'), _own(u'a referee only', u'un arbitre seulement')))
	if s.get('Watch'):
		rows.append((_own(u'Watchers', u'Spectateurs'), g.get('watching') and _own(u'%d watching', u'%d regardent') % g['watching'] or _own(u'allowed', u'permis')))
	for name, on in sorted((s.get('Options') or {}).items()):
		if on:
			rows.append((_typeName('getGameOptionInfo', name), None))
	victories = s.get('Victories') or []
	if victories:
		shown = [_cpe.CyGlobalContext().getVictoryInfo(v).getType() for v in oc4menu._victories()] # (as on the page it was made on)
		rows.append((_t('TXT_KEY_MAIN_MENU_VICTORIES', u'Victories'), None))
		rows += [(u'  ' + _typeName('getVictoryInfo', v), None) for v in victories if v != 'NONE' and v in shown]
	wide = right - 37
	for i, (label, value) in enumerate(rows):
		if value is None:
			_setupLabel(screen, 'LBSettings', 'LBSet%d' % i, _fit(label, wide), 4, i * 24 + 2)
		else:
			_setupLabel(screen, 'LBSettings', 'LBSet%d' % i, _GREY % _fit(label, wide * 45 / 100), 4, i * 24 + 2)
			_setupLabel(screen, 'LBSettings', 'LBVal%d' % i, _fit(_plain(value), wide * 53 / 100), wide * 46 / 100, i * 24 + 2)

	fy, bx = H - 60, x + 131
	for name, text, width, shown in (('LBLink', _own(u'Copy Invite Link', u"Copier l'invitation"), 160, host or mine >= 0), ('LBReferee', _own(u'Referee', u'Arbitre'), 90, judges or host and not s.get('Secret')),
			('LBUpdate', _own(u'Update', u'Mettre \xe0 jour'), 110, g['update'] and g['update']['may']),
			('LBRevert', _own(u'Go Back to %s', u'Revenir \xe0 %s') % (g['back'] and g['back']['to'] or u''), 150, g['back'] and g['back']['may']),
			('LBHidden', _own(u'Hidden Game', u'Partie cach\xe9e'), 120, s.get('Secret')), ('LBDelete', _own(u'Delete', u'Supprimer'), 100, host)):
		if shown:
			_flat(screen, name, text, bx, fy, width)
			bx += width + 8
	note = u''
	launch = None
	if not g['playable'] and s.get('Version'):
		note = _own(u'Played with OpenCiv4 %s, which this page does not have.', u'Se joue avec OpenCiv4 %s, que cette page n\'a pas.') % s['Version']
	elif not g['playable']:
		note = _own(u'This page has another version of the game\'s mod: you cannot play it here.', u'Cette page a une autre version du mod de la partie : tu ne peux pas y jouer ici.')
	elif standsIn and not subs[standsIn[0]]['accepted']:
		note = _own(u'Who made this game has to accept you as a substitute referee.', u"Qui a cr\xe9\xe9 cette partie doit t'accepter comme arbitre rempla\xe7ant.")
	elif standsIn and g['started'] and g.get('running'):
		launch = _own(u'Stand By', u'Se proposer')
		note = _own(u'You see nothing of the game. If the referee is gone, the players may choose you: keep the page open.', u"Tu ne vois rien de la partie. Si l'arbitre part, les joueurs peuvent te choisir : garde la page ouverte.")
	elif standsIn:
		note = _own(u'You stand in line to be the referee. Stand by here once the game is being played.', u"Tu es en ligne pour \xeatre l'arbitre. Mets-toi en attente ici quand la partie se joue.")
	elif judges and not judge.get('accepted', True):
		note = _own(u'Who made this game has to accept you as its referee.', u"Qui a cr\xe9\xe9 cette partie doit t'accepter comme arbitre.")
	elif g['started'] and judges:
		launch = _t('TXT_KEY_HOST_GAME', u'Host Game')
	elif g['started'] and mine >= 0:
		if g['update']:
			note = g['update']['why'] and _own(u"OpenCiv4 %s is out, but its mod cannot read this game.", u'OpenCiv4 %s est sorti, mais son mod ne peut pas lire cette partie.') % g['update']['to'] or (
				_own(u'OpenCiv4 %s is out.', u'OpenCiv4 %s est sorti.') % g['update']['to'])
		launch = _own(u'Play', u'Jouer')
		if judge and not judge['here']:
			note = judge['taken'] and _own(u'The game waits for its referee.', u'La partie attend son arbitre.') or _own(u'It needs a referee who has no seat.', u"Il faut un arbitre qui n'a pas de place.")
	elif judges and not host:
		note = _own(u'You are the referee. Host the game here once it is launched.', u"Tu es l'arbitre. H\xe9berge la partie ici une fois lanc\xe9e.")
	elif s.get('Secret') and not judge['taken'] and mine < 0 and not free:
		note = _own(u'It needs a referee: somebody without a seat, whom its maker accepts.', u"Il faut un arbitre : quelqu'un sans place, que l'auteur accepte.")
	elif judge and judge['knew']:
		note = _own(u'You have been its referee, so you cannot play in it.', u"Tu en as \xe9t\xe9 l'arbitre : tu ne peux pas y jouer.")
	elif g['started'] and mine < 0 and not judges and s.get('Watch') and g.get('running') and g.get('watchHost') == 'no':
		note = _own(u"The player who hosts now can't be watched: their link goes through the server, or their version can't. Watching needs a direct link to the host.",
			u"Le joueur qui h\xe9berge ne peut pas \xeatre regard\xe9 : son lien passe par le serveur, ou sa version ne le peut pas. Regarder demande un lien direct avec l'h\xf4te.")
	elif g['started'] and mine < 0 and not judges and s.get('Watch') and g.get('running'):
		launch = _own(u'Watch', u'Regarder')
		note = _own(u'You see the whole game and have no say in it. It needs a direct link to the host.', u"Tu vois toute la partie et n'as rien \xe0 dire. Il faut un lien direct avec l'h\xf4te.")
		if g.get('watchHost') == 'unlikely': # (what the host's page found of itself: watch.go)
			note = _own(u"The host's network can probably not be reached directly, so watching may not work.", u"Le r\xe9seau de l'h\xf4te n'est probablement pas joignable directement : regarder risque de ne pas marcher.")
	elif mine < 0 and free and not judges:
		note = _own(u'Choose a seat.', u'Choisis une place.')
	elif not g['started'] and (mine >= 0 or judges) and not free:
		launch = _t('TXT_KEY_MAIN_MENU_LAUNCH', u'Launch!')
	elif not g['started']:
		note = _own(u'Waiting for players\u2026 Copy Invite Link is for your friends.', u"En attente de joueurs\u2026 L'invitation est pour tes amis.")
		if host and free < len(g['seats']):
			launch = _t('TXT_KEY_MAIN_MENU_LAUNCH', u'Launch!')
	if launch:
		_flat(screen, 'LBLaunch', launch, x + w - 149, fy, 142, 34, True)
	_tell(screen, bx, x + w - 157 - bx, fy + 8, note)


def _dialog(screen, W, H, title, h, w=600):
	x, y = (W - w) / 2, max(30, (H - h) / 2)
	_setupPanel(screen, 'LBDialog', '__setupPanel', x, y, w, h)
	_label(screen, 'LBDialogTitle', _GOLD % title, x + 20, y + 16, '3b')
	return x, y, w


def _edit(screen, name, x, y, w, text, most, password=False):
	screen.addEditBoxGFC(name, x, y, w, 28, _cpe.WidgetTypes.WIDGET_GENERAL, -1, -1, _cpe.FontTypes.GAME_FONT)
	screen.setStyle(name, '__setupField')
	screen.setEditBoxString(name, text)
	screen.setEditBoxMaxCharCount(name, most, most)
	if password:
		screen.setEditBoxPassword(name)


def _choice(screen, name, x, y, w, choices, selected):
	oc4menu._pullDown(screen, name, x, y, w, choices, selected)
	screen._s.get(name).h = 28
	screen.setStyle(name, '__setupField')
	oc4menu._state['customItems'][name] = [data for text, data in choices]


def _end(screen, x, y, w, h, yes, text=None):
	_flat(screen, 'LBCancel', _t('TXT_KEY_POPUP_CANCEL', _own(u'Cancel', u'Annuler')), x + 20, y + h - 54, 130)
	_flat(screen, 'LBYes', yes, x + w - 220, y + h - 54, 200, 34, True)
	_tell(screen, x + 20, w - 40, y + h - 84, text or u'')


def _confirmPage(screen, W, H):
	c = _L['confirm']
	h = len(c['text']) > 450 and 400 or len(c['text']) > 230 and 320 or 240
	x, y, w = _dialog(screen, W, H, _t('TXT_KEY_MAIN_MENU_MULTIPLAYER', u'Multiplayer'), h)
	screen.addMultilineText('LBConfirm', c['text'], x + 20, y + 52, w - 40, h - 150)
	_end(screen, x, y, w, h, c['yes'])


def _aboutHidden():
	"""What a hidden game keeps from whom, and who may be its referee."""
	_ask(_own(u"Hidden games are a first version. Each player's program is given only what that player may know. The referee is somebody who doesn't play: whoever made the game accepts them, and nobody who has had a seat since it began can be it.\n\nWhat stays true: the referee sees everything, and so can whoever runs the server. Players of one team share all they know. Small numbers can be guessed at with a changed program, such as how many units a rival has made.",
		u"Les parties cach\xe9es sont une premi\xe8re version. Le programme de chaque joueur ne re\xe7oit que ce que ce joueur peut savoir. L'arbitre est quelqu'un qui ne joue pas : qui a cr\xe9\xe9 la partie l'accepte, et qui y a eu une place depuis le d\xe9but ne peut pas l'\xeatre.\n\nCe qui reste vrai : l'arbitre voit tout, et qui g\xe8re le serveur le peut aussi. Les joueurs d'une \xe9quipe partagent tout ce qu'ils savent. Un programme modifi\xe9 permet de deviner de petits nombres, comme combien d'unit\xe9s un rival a faites."),
		_t('TXT_KEY_POPUP_OK', u'OK'), lambda: None)


def _addPage(screen, W, H):
	x, y, w = _dialog(screen, W, H, _own(u'Add a Server', u'Ajouter un serveur'), 230)
	_label(screen, 'LBAddLabel', _own(u'Its address, like games.example.com', u'Son adresse, comme games.example.com'), x + 20, y + 58)
	_edit(screen, 'LBAddress', x + 20, y + 82, w - 40, _L.get('address', u''), 200)
	_end(screen, x, y, w, 230, _own(u'Add', u'Ajouter'))


def _sitPage(screen, W, H):
	sit, items = _L['sit'], {}
	oc4menu._state['customItems'] = items
	game = _game()
	if game is None:
		return
	rows, judges = [('name', _own(u'Your name', u'Ton nom'))], sit['number'] < 0
	standsIn = sit['number'] == -2
	if game['locked']:
		rows.append(('password', _t('TXT_KEY_MAIN_MENU_PASSWORD', u'Password')))
	if not game['started'] and not judges:
		rows += [('civ', _own(u'Civilization', u'Civilisation')), ('leader', _t('TXT_KEY_PITBOSS_LEADER', u'Leader'))]
	h = 160 + 40 * len(rows) + (judges and 90 or 0) + 58
	x, y, w = _dialog(screen, W, H, _plain(game['settings']['Name']), h)
	random = _t('TXT_KEY_MAIN_MENU_RANDOM', u'Random')
	for i, (key, label) in enumerate(rows):
		ry = y + 56 + 40 * i
		_label(screen, 'LBSitLabel%d' % i, label, x + 20, ry + 6)
		if key in ('name', 'password'):
			_edit(screen, 'LBSit' + key, x + 200, ry, w - 220, sit[key], key == 'name' and 20 or 100, key == 'password')
		elif key == 'civ':
			_choice(screen, 'LBSitciv', x + 200, ry, w - 220, [(random, u'')] + [(c['name'], c['type']) for c in sit['civs']], sit['civ'])
		else:
			_choice(screen, 'LBSitleader', x + 200, ry, w - 220, [(random, u'')] + _leadersFor(game), sit['leader'])
	if standsIn:
		screen.addMultilineText('LBJudgeText', _own(
			u'A substitute referee sees nothing of the game. When the referee is gone, the players may choose them, and their page hosts the game from then on. In a hidden game who made it accepts you first, and you can never play in it after that.',
			u"Un arbitre rempla\xe7ant ne voit rien de la partie. Quand l'arbitre part, les joueurs peuvent le choisir, et sa page h\xe9berge alors la partie. Dans une partie cach\xe9e, son auteur t'accepte d'abord, et tu ne peux plus jamais y jouer ensuite."), x + 20, y + 60 + 40 * len(rows), w - 40, 80)
	elif judges:
		screen.addMultilineText('LBJudgeText', game['settings'].get('Secret') and _own(
			u'The referee hosts the game and does not play. Who made the game accepts you first. Whoever was the referee of a hidden game cannot play in it. The others wait whenever this page is closed.',
			u"L'arbitre h\xe9berge la partie et ne joue pas. Qui a cr\xe9\xe9 la partie t'accepte d'abord. Qui a \xe9t\xe9 l'arbitre d'une partie cach\xe9e ne peut pas y jouer. Les autres attendent quand cette page est ferm\xe9e.")
			or _own(u'The referee hosts the game and does not play. The others wait whenever this page is closed.',
			u"L'arbitre h\xe9berge la partie et ne joue pas. Les autres attendent quand cette page est ferm\xe9e."), x + 20, y + 60 + 40 * len(rows), w - 40, 80)
	ty = y + 62 + 40 * len(rows) + (judges and 90 or 0)
	screen.addCheckBoxGFC('LBtickSitdirect', '', '', x + 20, ty, 17, 17, _cpe.WidgetTypes.WIDGET_GENERAL, -1, -1, _cpe.ButtonStyles.BUTTON_STYLE_LABEL)
	screen.setStyle('LBtickSitdirect', '__setupCheck')
	screen.setState('LBtickSitdirect', sit.get('direct', True))
	_label(screen, 'LBSitDirectLabel', _directLabel(), x + 45, ty + 1)
	screen.setLabelFor('LBSitDirectLabel', 'LBtickSitdirect')
	_label(screen, 'LBSitDirectNote', _GREY % _directNote(), x + 45, ty + 23, 1)
	_end(screen, x, y, w, h, standsIn and _own(u'Stand By', u'Se proposer') or judges and _own(u'Be the Referee', u"\xcatre l'arbitre") or _t('TXT_KEY_MAIN_MENU_JOIN_GAME', u'Join Game'))


def _leadersFor(game):
	"""(name, type) of the leaders of the civilization chosen (of all, by chance or with Unrestricted Leaders)."""
	sit = _L['sit']
	any = (game['settings'].get('Options') or {}).get('GAMEOPTION_LEAD_ANY_CIV')
	out = {}
	for c in sit['civs']:
		if any or not sit['civ'] or c['type'] == sit['civ']:
			for l in c['leaders'] or ():
				out[l['type']] = l['name']
	return sorted([(n, t) for t, n in out.items()])


def _sitChanged(function):
	sit, before = _L['sit'], dict(_L['sit'])
	_keep()
	any = (_game()['settings'].get('Options') or {}).get('GAMEOPTION_LEAD_ANY_CIV')
	if sit['leader'] and not (any and sit['civ']) and (function == 'LBSitleader' or not sit['civ']):
		# (a leader chosen: with their civilization)
		theirs = [c['type'] for c in sit['civs'] if [l for l in c['leaders'] or () if l['type'] == sit['leader']]]
		if sit['civ'] not in theirs:
			if function == 'LBSitleader':
				sit['civ'] = theirs and theirs[0] or u''
			else:
				sit['leader'] = u''
	if sit['leader'] and sit['leader'] not in [t for n, t in _leadersFor(_game())]:
		sit['leader'] = u''
	oc4menu._draw()


def _openSit(number):
	game, me = _game(), _L['now']['me']
	mine = _mine(game)
	was = mine >= 0 and game['seats'][mine] or {}

	def go(civs):
		_L['sit'] = {'number': number, 'name': was.get('name') or me['name'] or u'', 'password': u'', 'civ': was.get('civ') or u'', 'leader': was.get('leader') or u'',
			'civs': civs or [], 'direct': _directNow()}
		_L['page'] = 'sit'
	if game['started'] or number < 0:
		go([])
		oc4menu._draw()
	else:
		_order('leaders', go, id=game['id'])


def _accountPage(screen, W, H):
	now = _L['now']
	me = now['me']
	x, y, w = _dialog(screen, W, H, _own(u'My Account', u'Mon compte') + u': ' + now['host'], 440, 700)
	_label(screen, 'LBAccountName', _own(u'Your name in games', u'Ton nom dans les parties'), x + 20, y + 62)
	_edit(screen, 'LBName', x + 220, y + 56, w - 380, _L.get('name', u''), 20)
	_flat(screen, 'LBRename', _t('TXT_KEY_PITBOSS_SAVE', u'Save'), x + w - 150, y + 54, 130, 32)
	screen.addMultilineText('LBKeeps', _own(
		u'What this server keeps about you: your player number at Steam or Discord, your name at Discord, your name in games, when you were last here, the games you are in with '
		u'their saves, and copies of the games you save when you play alone. Never your password or your e-mail. It sees your internet address while you use it and keeps no list '
		u'of them. In a multiplayer game the host\'s browser and yours may see each other\'s, if both of you have "Direct connection" on. Its daily copies are gone after a week.',
		u"Ce que ce serveur garde de toi : ton num\xe9ro de joueur sur Steam ou Discord, ton nom sur Discord, ton nom dans les parties, ta derni\xe8re visite, tes parties avec leurs "
		u"sauvegardes, et des copies des parties que tu sauvegardes en jouant seul. Jamais ton mot de passe ni ton e-mail. Il voit ton adresse internet pendant que tu l'utilises et "
		u"n'en garde pas de liste. Dans une partie \xe0 plusieurs, le navigateur de l'h\xf4te et le tien peuvent voir l'adresse l'un de l'autre, si vous avez tous les deux activ\xe9 \xab Connexion directe \xbb. Ses copies "
		u"quotidiennes disparaissent apr\xe8s une semaine."), x + 20, y + 100, w - 40, 170)
	# (each has its place: when Discord is added, Delete My Account is not suddenly where the pointer is)
	for place, name, text, shown in ((0, 'LBAddSteam', _own(u'Add Steam', u'Ajouter Steam'), not me['steam']), (0, 'LBAddDiscord', _own(u'Add Discord', u'Ajouter Discord'), now['discord'] and not me['discord']),
			(1, 'LBWeb', _own(u'Administration', u'Administration'), me['runs']), (1, 'LBRemoveAccount', _own(u'Delete My Account', u'Supprimer mon compte'), not me['runs'])):
		if shown:
			_flat(screen, name, text, x + 20 + 210 * place, y + 290, 200)
	_flat(screen, 'LBCancel', _t('TXT_KEY_MAIN_MENU_GO_BACK', u'Go Back'), x + 20, y + 386, 130)
	if now['privacy']:
		_flat(screen, 'LBPrivacy', _own(u'Privacy', u'Confidentialit\xe9'), x + 165, y + 386, 200)
	_flat(screen, 'LBSignOut', _own(u'Sign Out', u'Se d\xe9connecter'), x + w - 220, y + 386, 200)
	_tell(screen, x + 20, w - 40, y + 350)


# ---------------------------------------------------------------- hosting a game: the custom game page, with the seats for people instead of the players' list

_WAITS = (2, 5, 15, 60, 0)
_MAKE = {'name': u'', 'password': u'', 'seats': 2, 'civs': 0, 'timer': -1, 'wait': 5, 'hidden': False, 'direct': True, 'referee': False, 'secret': False, 'watch': False}


def _makePage(screen, W, H):
	gc, c, make = _cpe.CyGlobalContext(), oc4menu._custom(), _L['make']
	now = _L['now']
	items = oc4menu._state['customItems'] = {}
	x, w, top, bottom = _frame(screen, W, H, _t('TXT_KEY_HOST_GAME', u'Host Game'), u' - '.join([s for s in (now['host'], oc4menu._loadedModName()) if s]))
	gap = 12
	_setupPanel(screen, 'LBMakeFrame', '__setupPanel', x, top, w, 142)
	cell = (w - 26 - 3 * gap) / 4
	people = [(u'%d' % n, n) for n in range(1, 19)]
	handicaps = [(gc.getHandicapInfo(i).getDescription(), gc.getHandicapInfo(i).getType()) for i in range(gc.getNumHandicapInfos())]
	waits = [(m and u'%d min' % m or _own(u'as long as it takes', u"jusqu'\xe0 son retour"), m) for m in _WAITS]
	fields = (('LBname', _own(u'Name', u'Nom'), None), ('LBpassword', _t('TXT_KEY_MAIN_MENU_PASSWORD', u'Password'), None), ('LBseats', _own(u'Human players', u'Joueurs humains'), people),
		('LBcivs', _t('TXT_KEY_STAGING_ROOM_CIVS_TAG', u'Civilizations').rstrip(u': '), people[1:]), ('CGhandicap', _t('TXT_KEY_PITBOSS_DIFFICULTY', u'Difficulty').rstrip(u': '), handicaps),
		('LBtimer', _t('TXT_KEY_MP_OPTION_TURN_TIMER', u'Turn Timer'), [(t, v) for v, t in oc4menu._timers()]), ('LBwait', _own(u'Who drops out', u'Joueur absent'), waits))
	for i, (name, label, choices) in enumerate(fields):
		cx, cy = x + 13 + (i % 4) * (cell + gap), top + 10 + (i / 4) * 36
		lw = cell * 42 / 100
		_label(screen, name + 'Label', _fit(label, lw), cx, cy + 7)
		if choices is None:
			_edit(screen, name, cx + lw, cy, cell - lw, make[name[2:]], name == 'LBname' and 60 or 100, name == 'LBpassword')
		else:
			_choice(screen, name, cx + lw, cy, cell - lw, choices, name == 'CGhandicap' and c['handicap'] or make[name[2:]])
	ticks = (('hidden', _own(u'Not in the list, only by its link', u'Hors de la liste, seulement par son lien')), ('direct', _directLabel()),
		('referee', _own(u'Only a referee may host', u'Seul un arbitre peut h\xe9berger')),
		('secret', _own(u'Hidden game (first version): only a referee knows it all', u'Partie cach\xe9e (premi\xe8re version) : seul un arbitre sait tout')))
	if not _L['now']['me'].get('secret'): # (a server from before hidden games would make an ordinary one of it, and say nothing)
		ticks = ticks[:-1]
	if _L['now']['me'].get('watch'): # (docs/spectator-plan.md; a server from before watchers does not say it)
		ticks += (('watch', _own(u'Others may watch (linked directly to the host)', u"D'autres peuvent regarder (li\xe9s directement \xe0 l'h\xf4te)")),)
	for i, (key, label) in enumerate(ticks):
		cx, cy = x + 13 + (i % 3) * (w - 26) / 3, top + 86 + i / 3 * 26
		screen.addCheckBoxGFC('LBtick' + key, '', '', cx, cy, 17, 17, _cpe.WidgetTypes.WIDGET_GENERAL, -1, -1, _cpe.ButtonStyles.BUTTON_STYLE_LABEL)
		screen.setStyle('LBtick' + key, '__setupCheck')
		screen.setState('LBtick' + key, make[key])
		_label(screen, 'LBtickLabel%d' % i, label, cx + 25, cy + 1)
		screen.setLabelFor('LBtickLabel%d' % i, 'LBtick' + key)
		if key == 'direct': # (under it, where no other tick is)
			_label(screen, 'LBtickDirectNote', _GREY % _directNote(), cx + 25, cy + 27, 1)

	random = _t('TXT_KEY_MAIN_MENU_RANDOM', u'Random')
	btop = top + 142 + gap
	bh, bw = bottom - btop, w - 2 * gap
	settingsW, optionsW = bw * 32 / 100, bw * 45 / 100
	victoriesW = bw - settingsW - optionsW
	_setupSection(screen, 'CGSettingsPanel', _t('TXT_KEY_MAIN_MENU_SETTINGS', u'Settings'), x, btop, settingsW, bh)
	_setupSection(screen, 'CGOptionsPanel', _t('TXT_KEY_MAIN_MENU_OPTIONS', u'Options'), x + settingsW + gap, btop, optionsW, bh)
	_setupSection(screen, 'CGVictoriesPanel', _t('TXT_KEY_MAIN_MENU_VICTORIES', u'Victories'), x + settingsW + optionsW + 2 * gap, btop, victoriesW, bh)
	oc4menu._setupSettings(screen, settingsW - 37, c, items, random)
	oc4menu._setupChecks(screen, 'CGOptionsPanel', 'CGOption', [(o, gc.getGameOptionInfo(o)) for o in oc4menu._gameOptions()], c['options'], optionsW - 39, 2)
	oc4menu._setupChecks(screen, 'CGVictoriesPanel', 'CGVictory', [(v, gc.getVictoryInfo(v)) for v in oc4menu._victories()], c['victories'], victoriesW - 39, 1)
	_flat(screen, 'LBMake', _t('TXT_KEY_HOST_GAME', u'Host Game'), x + w - 189, H - 60, 182, 34, True)
	_tell(screen, x + 130, w - 330, H - 52, _own(u'The players choose their seats and leaders in the staging room.', u'Les joueurs choisissent leurs places et dirigeants dans la salle.'))


def _keep():
	"""What was typed and chosen on the page, before it is drawn again."""
	screen, page = oc4menu._screen(), _L['page']

	def typed(name):
		return screen._s.get(name) is not None and _u(screen.getEditBoxString(name)) or u''

	def picked(name):
		values, k = oc4menu._state.get('customItems', {}).get(name), screen.getSelectedPullDownID(name)
		return values is not None and 0 <= k < len(values) and values[k]
	if page == 'add':
		_L['address'] = typed('LBAddress')
	elif page == 'account':
		_L['name'] = typed('LBName')
	elif page == 'sit':
		for key in ('name', 'password'):
			_L['sit'][key] = typed('LBSit' + key)
		if screen._s.get('LBSitciv') is not None:
			_L['sit']['civ'], _L['sit']['leader'] = picked('LBSitciv') or u'', picked('LBSitleader') or u''
		if screen._s.get('LBtickSitdirect') is not None:
			_L['sit']['direct'] = bool(screen.getCheckBoxState('LBtickSitdirect'))
	elif page == 'make' and screen._s.get('LBname') is not None:
		make = _L['make']
		make['name'], make['password'] = typed('LBname'), typed('LBpassword')
		for key in ('seats', 'civs', 'timer', 'wait'):
			make[key] = picked('LB' + key)
		for key in ('hidden', 'direct', 'referee', 'secret', 'watch'):
			make[key] = screen._s.get('LBtick' + key) is not None and bool(screen.getCheckBoxState('LBtick' + key))
		make['referee'] = make['referee'] or make['secret'] # (only a referee can keep it hidden)
		oc4menu._keepCustom()


def _openMake():
	c = oc4menu._custom()
	if _L['make'] is None:
		_L['make'] = dict(_MAKE)
		_L['make']['direct'] = _directNow()
		_L['make']['civs'] = max(2, min(18, oc4menu._defaultPlayers(c['size'])))
	me = _L['now']['me']
	if not _L['make']['name'] and me['name']:
		_L['make']['name'] = _own(u"%s's game", u'La partie de %s') % me['name']
	_L['page'] = 'make'


def _lists():
	"""What this game can be made with, for the others to choose their leaders from: names only, none of the game's files."""
	gc = _cpe.CyGlobalContext()

	def named(count, get):
		return [{'type': get(i).getType(), 'name': _u(get(i).getDescription())} for i in range(count)]
	civs = []
	for name, civ in oc4menu._civs(True):
		civs.append({'type': civ, 'name': _u(name), 'leaders': [{'type': l, 'name': _u(n)} for n, l in oc4menu._civLeaders(civ, False)]})
	return {'civs': civs, 'maps': [m for m in oc4menu._state['maps'] if m != u'aDebugMap'], 'sizes': named(gc.getNumWorldInfos(), gc.getWorldInfo),
		'speeds': named(gc.getNumGameSpeedInfos(), gc.getGameSpeedInfo), 'difficulties': named(gc.getNumHandicapInfos(), gc.getHandicapInfo),
		'timers': named(gc.getNumTurnTimerInfos(), gc.getTurnTimerInfo)}


def _make():
	make, c = _L['make'], oc4menu._custom()
	if make['civs'] < make['seats']:
		make['civs'] = max(2, make['seats'])
	problem = u''
	if not make['name'].strip():
		make['name'] = _own(u'New game', u'Nouvelle partie')
	if 'GAMEOPTION_ALWAYS_WAR' in c['options'] and 'GAMEOPTION_ALWAYS_PEACE' in c['options']:
		problem = u'Always War and Always Peace cannot both be on.'
	elif make['civs'] > len(oc4menu._civs(False)):
		problem = u'There are not enough civilizations for that many random ones.'
	if problem:
		_say(problem)
		return
	game = {'Mod': oc4menu._loadedMod().rstrip(u'\\').split(u'\\')[-1], 'Name': make['name'].strip(), 'Password': make['password'], 'Seats': make['seats'], 'Civs': make['civs'], 'Timer': make['timer'], 'Wait': make['wait'],
		'Hidden': make['hidden'], 'Referee': make['referee'], 'Secret': make['secret'], 'Lists': _lists()}
	if make['watch'] and not make['referee']: # (a game a referee hosts has no direct links: watch.go)
		game['Watch'] = True
	s = oc4menu._customSettings(c)
	game.update({'Map': c['map'], 'Size': s['size'], 'Speed': s['speed'], 'Difficulty': s['handicap'], 'Climate': s.get('climate', ''), 'Sea': s.get('sea', ''), 'Era': s.get('era', ''), 'Options': s['options'], 'Victories': s['victories'] or ['NONE'],
		'MapOptions': dict([('%d' % k, v) for k, v in s['mapOptions'].items()]), 'StartPoints': s.get('advancedStartPoints', 0)})
	oc4menu._writeCustomFile(c)

	direct = bool(make['direct'])

	def made(id):
		_L['make'] = None
		_enterRoom(id)
		if _L['now']['me']['name']: # (who hosts it sits in it, as in the original)
			_order('sit', id=id, seat={'Seat': 0, 'Name': _L['now']['me']['name'], 'Civ': '', 'Leader': ''}, direct=direct)
		elif not make['referee']:
			_L['first'] = True # (somebody new here: asked for a name, once the room is known)
	_order('make', made, game=game, direct=direct)


# ---------------------------------------------------------------- input

def back():
	"""Go Back, Cancel or Esc; False: out of these pages."""
	page = _L['page']
	_keep()
	_L['said'] = u''
	if page == 'games':
		return False
	if page == 'confirm':
		c = _L['confirm']
		_L['page'] = c['back']
		if c['no']:
			c['no']()
	else:
		_L['page'] = page == 'sit' and 'room' or 'games'
	return True


def _yes():
	page = _L['page']
	if page == 'confirm':
		c = _L['confirm']
		_L['page'] = c['back']
		c['do']()
	elif page == 'add':
		def added(what):
			_L['page'], _L['address'] = 'games', u''
		_order('add', added, text=_L['address'])
	elif page == 'sit':
		sit = _L['sit']

		def seated(what):
			_L['page'] = 'room'
		if sit['number'] == -2:
			_order('substitute', seated, id=_L['game'], name=u' '.join(sit['name'].split()), password=sit['password'])
			return
		if sit['number'] < 0:
			_order('judge', seated, id=_L['game'], name=u' '.join(sit['name'].split()), password=sit['password'], direct=bool(sit.get('direct', True)))
			return
		_order('sit', seated, id=_L['game'], seat={'Seat': sit['number'], 'Name': u' '.join(sit['name'].split()), 'Password': sit['password'], 'Civ': sit['civ'], 'Leader': sit['leader']}, direct=bool(sit.get('direct', True)))


def _launch():
	game = _game()
	id, free, mine = game['id'], _free(game), _mine(game)
	judges = (game.get('referee') or {}).get('mine')
	if game['started'] and mine < 0 and [1 for sub in _subs(game) if sub['mine']]:
		_order('standby', id=id)
		_say(_t('TXT_KEY_MAIN_MENU_LAUNCHING', u'Launching Civilization 4!'), True)
		return
	if game['started'] and mine < 0 and not judges and game['settings'].get('Watch'):
		_order('watch', id=id)
		_say(_t('TXT_KEY_MAIN_MENU_LAUNCHING', u'Launching Civilization 4!'), True)
		return
	if game['started'] or not free and mine >= 0:
		_play()
		return

	def start():
		_L['started'] = True # (this player goes in once, by this)
		_order('start', lambda what: (mine >= 0 or judges) and _play(), id=id)
	if not free:
		start()
		return
	_ask(free == 1 and _own(u'One seat is still open. The computer plays it until somebody takes it. Launch the game now?',
		u"Une place est encore libre. L'ordinateur la joue jusqu'\xe0 ce que quelqu'un la prenne. Lancer la partie maintenant ?")
		or _own(u'%d seats are still open. The computer plays them until somebody takes them. Launch the game now?',
		u"%d places sont encore libres. L'ordinateur les joue jusqu'\xe0 ce que quelqu'un les prenne. Lancer la partie maintenant ?") % free,
		_t('TXT_KEY_MAIN_MENU_LAUNCH', u'Launch!'), start)


def handleInput(args):
	notify, function, id = args[0], args[5], args[3]
	if notify == 11:
		if function.startswith('CG'):
			size = oc4menu._custom()['size']
			_keep()
			oc4menu._customChanged(function, id)
			if oc4menu._custom()['size'] != size:
				_L['make']['civs'] = max(2, _L['make']['seats'], min(18, oc4menu._defaultPlayers(oc4menu._custom()['size'])))
				oc4menu._draw()
		elif function.startswith('LBSit'):
			_sitChanged(function)
		elif function in ('LBseats', 'LBcivs'):
			_keep()
			make = _L['make']
			if make['civs'] < max(2, make['seats']):
				make['civs'] = max(2, make['seats'])
			oc4menu._draw()
		return 1
	if notify != 0:
		return 0
	if function in ('CGVictory', 'CGOption'):
		_keep()
		oc4menu._customChanged(function, id)
		return 1
	if function.startswith('LBtick'):
		return 1
	if not function.startswith('LB') or _L['now'] is None:
		return 0
	if function in ('LBBack', 'LBCancel'):
		_L['busy'], _L['then'] = 0, None
		if not back():
			oc4menu._state['page'] = 'main'
		oc4menu._draw()
		return 1
	if _L['busy']:
		return 1 # (the answer first)
	now = _L['now']
	_keep()
	_L['said'] = u''
	copied = lambda what: _say(_own(u'Copied. Send it to those you want in the game.', u'Copi\xe9e. Envoie-la \xe0 ceux que tu veux dans la partie.'), True)
	if function == 'LBServer':
		if now['servers'][id]['at'] != now['at']:
			_order('server', at=now['servers'][id]['at'])
	elif function == 'LBAgain':
		_order('again')
	elif function == 'LBAdd':
		_L['page'] = 'add'
	elif function == 'LBForget':
		_ask(_own(u'Remove the server %s from your list, and sign out there?', u'Retirer le serveur %s de ta liste, et te d\xe9connecter ?') % now['host'], _own(u'Remove', u'Retirer'), lambda: _order('forget'))
	elif function in ('LBSignSteam', 'LBSignDiscord', 'LBAddSteam', 'LBAddDiscord'):
		_order('signin', lambda what: _say(_own(u'Sign in in the window that has opened.', u"Connecte-toi dans la fen\xeatre qui s'est ouverte."), True), service=function.endswith('Steam') and 'steam' or 'discord')
	elif function == 'LBAskLeave':
		_order('askleave')
	elif function == 'LBAccount':
		_account(now)
	elif function == 'LBRename':
		_order('name', lambda what: _say(_t('TXT_KEY_PITBOSS_SAVED', u'Saved!'), True), name=u' '.join(_L['name'].split()))
	elif function == 'LBSignOut':
		_order('signout')
	elif function == 'LBPrivacy':
		_order('privacy')
	elif function == 'LBWeb':
		_order('web')
	elif function == 'LBRemoveAccount':
		_ask(_own(u'Delete your account at %s? Your seats, your name and the saved games kept there for you are gone for good. What is saved in this browser stays.',
			u"Supprimer ton compte sur %s ? Tes places, ton nom et les sauvegardes gard\xe9es l\xe0 pour toi sont perdus pour de bon. Ce qui est sauvegard\xe9 dans ce navigateur reste.") % now['host'],
			_own(u'Delete', u'Supprimer'), lambda: _order('deleteaccount'))
	elif function == 'LBHost':
		_openMake()
	elif function == 'LBMake':
		_make()
	elif function == 'LBOpen':
		_enterRoom(now['games'][id]['id'])
	elif function in ('LBTake', 'LBChange'):
		_openSit(id)
	elif function == 'LBJudge':
		_openSit(-1)
	elif function == 'LBSubTake':
		_openSit(-2)
	elif function == 'LBSubAccept':
		sub, room = _subs(_game())[id], _L['game']
		_ask(_own(u"Accept %s as a substitute referee? If the players choose them, they see everything in this game. Only accept somebody you know, who doesn't also play in it under another name.",
			u"Accepter %s comme arbitre rempla\xe7ant ? Si les joueurs le choisissent, il voit tout dans cette partie. N'accepte que quelqu'un que tu connais et qui n'y joue pas aussi sous un autre nom.") % _plain(sub['name']),
			_own(u'Accept', u'Accepter'), lambda: _order('subaccept', id=room, name=sub['name']))
	elif function == 'LBSubLeave':
		sub, room = _subs(_game())[id], _L['game']
		_order('unsubstitute', id=room, name=sub['name'])
	elif function == 'LBHidden':
		_aboutHidden()
	elif function == 'LBAccept':
		judge, room = _game()['referee'], _L['game']
		_ask(_own(u"Accept %s as the referee? The referee sees everything in this game. Only accept somebody you know, who doesn't also play in it under another name.",
			u"Accepter %s comme arbitre ? L'arbitre voit tout dans cette partie. N'accepte que quelqu'un que tu connais et qui n'y joue pas aussi sous un autre nom.") % _plain(judge['name']),
			_own(u'Accept', u'Accepter'), lambda: _order('accept', id=room, name=judge['name']))
	elif function == 'LBUnjudge':
		judge, room = _game()['referee'], _L['game']
		do = lambda: _order('unjudge', id=room)
		if not judge['here']:
			do()
		else:
			_ask(_own(u'The game waits then until it has another referee. Go on?', u"La partie attend alors un autre arbitre. Continuer ?"), judge['mine'] and _own(u'Leave', u'Quitter') or _t('TXT_KEY_PITBOSS_KICK', u'Kick'), do)
	elif function == 'LBStand':
		game = _game()
		seat = game['seats'][id]
		do = lambda: _order('stand', id=game['id'], seat=id)
		if not game['started']:
			do()
		elif seat['mine']:
			_ask(_own(u'Leave your seat? The computer plays on, and somebody else can take it.', u"Quitter ta place ? L'ordinateur continue, et quelqu'un d'autre peut la prendre."), _own(u'Leave', u'Quitter'), do)
		else:
			_ask(_own(u"Free %s's seat? Somebody else can take it then.", u"Lib\xe9rer la place de %s ? Quelqu'un d'autre peut alors la prendre.") % _plain(seat['name']), _t('TXT_KEY_PITBOSS_KICK', u'Kick'), do)
	elif function == 'LBLink':
		_order('link', copied, id=_L['game'])
	elif function == 'LBReferee':
		_ask(_own(u"A referee can also be a program without a browser, on a computer that stays on. This copies the line that starts it, once the game has started; a line made before ends.",
			u"L'arbitre peut aussi \xeatre un programme sans navigateur, sur un ordinateur qui reste allum\xe9. Ceci copie la ligne qui le lance, une fois la partie commenc\xe9e ; une ligne pr\xe9c\xe9dente ne vaut plus."),
			_own(u'Copy', u'Copier'), lambda: _order('referee', lambda what: _say(_own(u'Copied.', u'Copi\xe9e.'), True), id=_L['game']))
	elif function == 'LBUpdate':
		game = _game()
		s, to = game['settings'], game['update']['to']
		text = _own(u'Update \u201c%s\u201d to OpenCiv4 %s? For everyone in it, the game goes on where it is, with that version. The computer players may decide differently from then on.',
			u"Mettre \xab %s \xbb \xe0 jour vers OpenCiv4 %s ? Pour tous ses joueurs, la partie continue o\xf9 elle en est, avec cette version. Les joueurs de l'ordinateur pourront d\xe9cider autrement.") % (_plain(s['Name']), to)
		if game['started']:
			text += u' ' + _own(u'The current save is kept, so you can go back.', u'La sauvegarde actuelle est gard\xe9e : tu peux revenir en arri\xe8re.')
		if s.get('Before'):
			text += u' ' + _own(u'It replaces the one kept last time.', u'Elle remplace celle gard\xe9e la derni\xe8re fois.')
		_ask(text, _own(u'Update', u'Mettre \xe0 jour'), lambda: _order('update', lambda what: _say(_own(u'Updated.', u'Mise \xe0 jour faite.'), True), id=game['id']))
	elif function == 'LBRevert':
		game = _game()
		to, turn = game['back']['to'], game['back']['turn']
		text = turn >= 0 and _own(u'Go back to OpenCiv4 %s and to turn %d? What was played since is kept on the server, so you can return to it.', u"Revenir \xe0 OpenCiv4 %s et au tour %d ? Ce qui a \xe9t\xe9 jou\xe9 depuis est gard\xe9 sur le serveur : tu pourras y retourner.") % (to, turn) or (
			_own(u'Go back to OpenCiv4 %s and to the save of then? What was played since is kept on the server, so you can return to it.', u"Revenir \xe0 OpenCiv4 %s et \xe0 la sauvegarde d'alors ? Ce qui a \xe9t\xe9 jou\xe9 depuis est gard\xe9 sur le serveur : tu pourras y retourner.") % to)
		_ask(text, _own(u'Go Back', u'Revenir'), lambda: _order('back', lambda what: _say(_own(u'Done.', u"C'est fait."), True), id=game['id']))
	elif function == 'LBDelete':
		def deleted(what):
			_L['page'] = 'games'
		_ask(_own(u'Delete \u201c%s\u201d for everyone, with its save?', u'Supprimer \xab %s \xbb pour tout le monde, avec sa sauvegarde ?') % _plain(_game()['settings']['Name']), _own(u'Delete', u'Supprimer'),
			lambda: _order('end', deleted, id=_L['game']))
	elif function == 'LBLaunch':
		_launch()
	elif function == 'LBYes':
		_yes()
	else:
		return 0
	oc4menu._draw()
	return 1
