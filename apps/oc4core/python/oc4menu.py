## openciv4: a temporary main menu.
##
## The original's main menu is the engine's own (Civ4BeyondSword.exe draws it; the scripts have
## no part in it), so this one stands in for it until it is made: a new game (the leader, the
## map script, the world, the difficulty and the speed from the XML), a saved game, or the way
## out. It is a screen like the game's (oc4screens' widgets), drawn before any game exists;
## the host reads what was chosen with takeChoice().

import os
import re
import time
import CvPythonExtensions as _cpe
import oc4screens

MENU = 31000 # its python file id (none of the game's screens has it)

_state = {
	'page': 'main',
	'title': u'',
	'maps': [],    # map script module names
	'scenarios': [], 'scenarioList': None, 'scenario': 0, 'side': 0, 'level': -1, 'speed': -1, 'offered': {}, 'restart': False, 'scrolled': 0, # the scenarios' files, what they say of themselves (_readScenario), the one chosen and its side
	'folders': [], # (folder, label): where saves are looked for
	'saves': [],   # (path, name, label, modified) of the load page, newest first
	'mods': [],    # (folder, note) of the other mods: in the Mods folders or played here, as saves name them ('Mods\Name\'; '': the game without one); note '32': only a 32-bit game core
	'warned': None, # the 32-bit mod picked once: picked again, it starts (without the starter, which asks itself)
	'known': None, # what the starter says of the mods there are (_knownMods), None: not yet
	'installable': [], # (section, label, from, state, the folder it saves in) of those it can install; state 'installed', 'update' or 'ready'
	'modRow': 0,   # the mods page's row
	'modLook': 0,  # the browser's Load a Mod: the mod whose details are shown (a number in _mods())
	'saveFiles': None, # how many saves came in as files, when the load page was drawn (the browser version)
	'artShown': None, 'artAsk': None, # the Blue Marble page: how the pack stands, the parts that wait for it
	'before': 'main', # the page More from your game was opened from
	'updating': u'', # what the notice of a newer release says in its place, once it was chosen
	'asking': None, # what to do with the starter's answer, while it is awaited
	'choice': None,
	'message': u'', # why the last choice could not be played (shown on the page it came from)
	'picked': {},  # the new game page's choices, kept across pages: dropdown name -> index
	'custom': None, # the custom game page's choices (see _customDefaults)
	'lists': {},   # the civilizations' and leaders' lists, made once a menu (key -> list)
}

_DROPDOWNS = ('MenuLeader', 'MenuMap', 'MenuSize', 'MenuClimate', 'MenuSea', 'MenuEra', 'MenuSpeed', 'MenuHandicap')


def _gc():
	return _cpe.CyGlobalContext()


def _t(key, fallback):
	text = _cpe.CyTranslator().getText(key, ())
	return text if text and text != key else fallback


def _said(message):
	"""A save that cannot be played, as main.cpp's cannotLoad tells it ("\t<why>\t<the file>[\t<its mod>]"), in the player's words:
	the game's own "Load Failed." first, then why (its saidInEnglish has the same in English). Other messages stay as they are."""
	if not message.startswith(u'\t'):
		return message
	part = message[1:].split(u'\t')
	why, name = part[0], len(part) > 1 and part[1] or u''
	if why == u'missing':
		text = _t('TXT_KEY_LOADSAVE_FILE_NOT_EXIST', u'The specified file does not exist.').replace(u'[NEWLINE]', u'\n').split(u'\n')[0]
		said = u'%s: %s' % (name, text)
	elif why == u'version':
		said = _own(u'%s is from another version of the game, which cannot be read here.', u"%s vient d'une autre version du jeu, qui ne peut pas \xeatre lue ici.") % name
	elif why == u'mod':
		mod = (len(part) > 2 and part[2] or u'').replace(u'/', u'\\').rstrip(u'\\').split(u'\\')[-1]
		said = _own(u'%s needs the mod %s, which is not here.', u"%s a besoin du mod %s, qui n'est pas ici.") % (name, mod)
	else:
		said = _own(u'%s cannot be read: it is damaged, or it is not a saved game.', u"%s ne peut pas \xeatre lu : il est endommag\xe9, ou ce n'est pas une partie sauvegard\xe9e.") % name
	return _t('TXT_KEY_MAIN_MENU_LOAD_FAILED', u'Load Failed.') + u' ' + said


def _own(english, french):
	"""openciv4's own words, which the game's texts do not have, in the game's language (oc4words has the others)."""
	try:
		import oc4options
		import oc4words
		return oc4words.own(english, french, oc4options.language())
	except Exception:
		return english


def _u(s):
	if isinstance(s, unicode):
		return s
	try:
		return s.decode('utf-8')
	except UnicodeDecodeError:
		return s.decode('mbcs')


def _screen():
	return oc4screens.CyGInterfaceScreen('OpenCiv4MainMenu', MENU)


def show(title, maps, folders, message='', page='', mods=()):
	"""The menu up, on its first page: maps are the map scripts' module names, folders
	(folder, label) pairs where saved games are; with a message (a choice that could not be
	played) on the page given ('new', 'custom', 'load' or 'multi'; else the load page), saying it.
	The page 'wait' is a multiplayer game's waiting room (setWaiting)."""
	_state['title'] = _u(title)
	isScenario = lambda m: m.lower().endswith(('.civbeyondswordwbsave', '.civwarlordswbsave', '.civ4worldbuildersave'))
	_state['maps'] = sorted([_u(m) for m in maps if not isScenario(m)], key=lambda m: m.lower())
	_state['scenarios'] = [m for m in maps if isScenario(m)] # (their paths, utf-8; read when the page is first opened: _scenarios)
	_state['scenarioList'], _state['scenario'], _state['side'], _state['level'], _state['speed'], _state['restart'] = None, 0, 0, -1, -1, False
	_state['folders'] = [(_u(f), _u(l)) for f, l in folders]
	_state['mods'] = [tuple(m.split('\t', 1)) if '\t' in m else (m, '') for m in mods]
	_state['warned'] = None
	_state['known'] = None
	_state['modRow'] = 0
	_state['updating'] = u''
	_state['choice'] = None
	_state['lists'] = {}
	_state['message'] = _said(_u(message))
	if page.startswith('scenarioat'): # (a mod loaded for one of its scenarios: on with that one)
		at = [i for i, s in enumerate(_scenarios()) if _placeOf(s['path'], None) == page]
		page, _state['scenario'] = 'scenarios', at and at[0] or 0
	_state['page'] = page if page in ('new', 'custom', 'load', 'mods', 'install', 'multi', 'wait', 'scenarios') or page == 'art' and _artPack() else 'load' if message else 'main'
	_state['up'] = True
	if _state['page'] in ('mods', 'install'):
		_askMods()
	if _servers():
		_lobby().opened(_state['message'])
	_draw()


def relayout():
	_draw()


def covered(up):
	"""The host, every frame: whether a screen of the game's is up over the menu (the Hall of Fame, the Civilopedia,
	a replay). Only the menu's picture is seen beside it, in the original too; its lines are back when it is closed."""
	if _state['page'] == 'over' and not up:
		_state['page'] = 'main'
		_draw()


def _open(show):
	"""One of the game's own screens over the menu."""
	_state['page'] = 'over'
	_draw()
	try:
		show()
	except Exception:
		import traceback
		traceback.print_exc() # (covered() brings the menu back)


def _hallOfFame():
	import CvScreensInterface
	CvScreensInterface.showHallOfFame((True,))


def _civilopedia():
	# (where it was left, as from the original's menu: pediaShow's)
	import CvScreensInterface
	CvScreensInterface.pediaShow()


def close():
	oc4screens.reset(MENU)
	oc4screens._screens.pop(MENU, None)
	oc4screens._changed()


def takeChoice():
	"""None while the player chooses; then ('new', {settings}), ('load', utf-8 path, humans to host for or 0),
	('join', address), ('mod', its folder[, the page its menu opens on]) or ('exit',).
	A new game's settings may also hold 'players' (a count), 'options' ({'GAMEOPTION_...': on}),
	'victories' (['VICTORY_...'], those on), 'mapOptions' ({option: value}), 'slots'
	({slot: {'status': 'human'|'ai'|'closed', 'civ', 'leader', 'team'}}) and 'advancedStartPoints';
	left out, the usual. ('relay', 'ws://... key') is a server's game (oc4lobby)."""
	_hearStarter()
	if _state['page'] == 'art':
		_artLook()
	elif _state['page'] == 'load' and _saveFiles() != _state['saveFiles']:
		_draw() # (a save more)
	if _servers():
		_lobby().look()
	elif _state['page'] == 'main' and _lobby().signedInChanged():
		_draw()
	c = _state['choice']
	_state['choice'] = None
	return c


# ---------------------------------------------------------------- the starter (apps/oc4start)

def _hasStarter():
	import oc4host
	return oc4host.has_starter()


def _ask(then, *parts):
	"""Asks the starter, and calls then(answer) when it has answered; the menu goes on meanwhile."""
	import oc4host
	if _state['asking'] or not oc4host.has_starter():
		return
	_state['asking'] = then
	oc4host.ask_starter([p.encode('utf-8') for p in parts])


def _hearStarter():
	if not _state['asking']:
		return
	import oc4host
	answer = oc4host.starter_answer()
	if answer is not None:
		then = _state['asking']
		_state['asking'] = None
		then(_u(answer))
		if _state['up'] and _state['page'] in ('main', 'mods', 'install'):
			_draw()


def _askMods():
	_ask(_knownMods, u'mods')


def _knownMods(answer):
	"""The starter's list (apps/oc4start/page.go, modsPage)."""
	known, installable = [], []
	for part in answer.split(u'\x1e'):
		f = part.split(u'\x1f')
		if f[0] == u'm' and len(f) >= 8:
			known.append({'name': f[1], 'files': f[2], 'listed': f[3] == u'1', 'loaded': f[4] == u'1', 'version': f[5], 'from': f[6], 'since': f[7],
				'may': [(m[:-2], m.endswith(u'=1')) for m in f[8:]]})
		elif f[0] == u'i' and len(f) == 6:
			installable.append(tuple(f[1:]))
	if _state['known'] is None:
		# (first the one loaded, if there is one)
		_state['modRow'] = ([i + 1 for i, m in enumerate(known) if m['loaded']] or [0])[0]
	_state['known'] = known
	_state['installable'] = installable


def _installed(answer):
	_state['message'] = answer.split(u' ', 1)[-1]
	_askMods()


def _permission(answer):
	if answer != u'yes':
		_state['message'] = u'Nothing was changed.'
	_askMods()


def _lobby():
	import oc4lobby
	return oc4lobby


def _servers():
	"""Whether the multiplayer page is up as the servers' (the browser version's, oc4lobby)."""
	return _state['page'] == 'multi' and _lobby().there()


def escape():
	if _servers() and _lobby().back():
		_draw()
		return True
	if _state['page'] == 'art' and _state['artShown']['loading'] is not None:
		return True # (the menu is there again when the pictures are)
	if _state['page'] in ('modinfo', 'more'):
		_state['page'] = _state['page'] == 'modinfo' and 'mods' or _state['before']
		_draw()
		return True
	if _state['page'] == 'wait':
		# (the waiting room's way out is its Cancel)
		_state['choice'] = ('exit',)
		return True
	if _state['page'] == 'scenarios' and _state['restart']:
		_state['restart'] = False
		_draw()
		return True
	if _state['page'] != 'main':
		_keepPicks()
		_keepCustom()
		_state['message'] = u''
		_state['page'] = 'main'
		_draw()
	return True


# ---------------------------------------------------------------- pages

def _draw():
	if _inBrowser(): # (the page's notice of a new version is over the first page only)
		import oc4host
		oc4host.menu_page(_state['page'] == 'main')
	screen = _screen()
	table = screen._s.get('MenuModList') or screen._s.get('MenuScenarioList')
	scrolled = table is not None and table.offset or 0
	if _state['page'] == 'scenarios' and table is None: # (back from the question)
		scrolled = _state['scrolled']
	_state['scrolled'] = _state['page'] == 'scenarios' and scrolled or 0
	if _state['page'] in ('custom', 'multi'):
		offsets = _state.setdefault('customOffsets', {})
		for name in ('CGRoster', 'CGSettingsPanel', 'CGOptionsPanel', 'CGVictoriesPanel', 'LBServers', 'LBGames', 'LBSeats', 'LBSettings'):
			widget = screen._s.get(name)
			if widget is not None:
				offsets[name] = widget.offset
	oc4screens.reset(MENU)
	W, H = screen.getXResolution(), screen.getYResolution()
	screen.setDimensions(0, 0, W, H)
	screen.showScreen(_cpe.PopupStates.POPUPSTATE_IMMEDIATE, False)
	screen.setCloseOnEscape(False)
	screen._s.under = True
	scene = _scene()
	art = not scene and _background()
	if scene:
		w = screen._image('model', 'MenuScene', None, scene, 0, 0, W, H, _cpe.WidgetTypes.WIDGET_GENERAL, -1, -1, 'abs')
		w.tex2, w.text = '', u'0 0 1 1||menu'
	elif art:
		# (the loading screen's picture, 4:3, over the whole window)
		scale = max(W / 1024.0, H / 768.0)
		w, h = int(1024 * scale), int(768 * scale)
		screen.addDDSGFC('MenuBackground', art, (W - w) / 2, (H - h) / 2, w, h, _cpe.WidgetTypes.WIDGET_GENERAL, -1, -1)
	if _state['page'] == 'custom':
		_setupPanel(screen, 'CGBackdrop', '__setupBackdrop', 0, 0, W, H)
		_customPage(screen, W, H)
		return
	if _servers():
		_lobby().draw(screen, W, H)
		return
	if _state['page'] == 'over':
		return
	if not scene:
		screen.addOwnPanel('MenuTitleBar', u'', u'', True, False, 0, 0, W, 56, _cpe.PanelStyles.PANEL_STYLE_TOPBAR)
		screen.setLabel('MenuTitle', 'Background', u'<font=4b>' + _state['title'] + u'</font>', 1 << 2, W / 2, 14, 0,
			_cpe.FontTypes.TITLE_FONT, _cpe.WidgetTypes.WIDGET_GENERAL, -1, -1)
	screen.addOwnPanel('MenuBottomBar', u'', u'', True, False, 0, H - BAR, W, BAR, _cpe.PanelStyles.PANEL_STYLE_BOTTOMBAR)
	screen.setLabel('MenuVersion', 'Background', u'<font=1>' + _versionText() + u'</font>', 1 << 1, W - 12, H - 32, 0,
		_cpe.FontTypes.SMALL_FONT, _cpe.WidgetTypes.WIDGET_GENERAL, -1, -1)
	{'main': _mainPage, 'new': _newPage, 'load': _loadPage, 'multi': _multiPage, 'mods': _modsPage, 'install': _installPage,
		'wait': _waitPage, 'art': _artPage, 'modinfo': _modInfoPage, 'language': _languagePage, 'scenarios': _scenarioPage, 'more': _morePage}[_state['page']](screen, W, H)
	table = screen._s.get('MenuModList') or screen._s.get('MenuScenarioList')
	if table is not None:
		table.offset = scrolled # (the list stays where it was as another row is chosen)


def _openingMenu():
	"""The opening menu the options chose (CyUserProfile.getMainMenu: CIV4MainMenus.xml), or None."""
	try:
		gc = _gc()
		i = int(_cpe.CyUserProfile().getMainMenu())
		if 0 <= i < gc.getNumMainMenus():
			return gc.getMainMenus(i)
	except Exception:
		pass
	return None


def _scene():
	"""The chosen opening menu's scene, a model with its own camera (CIV4MainMenus.xml's Scene), or '' (Warlords' is an animated one, KFM)."""
	try:
		path = str(_cpe.CyArtFileMgr().getInterfaceArtInfo(_openingMenu().getScene()).getPath())
		return path.lower().endswith('.nif') and path or ''
	except Exception:
		return ''


def _background():
	"""The chosen opening menu's loading picture (where its scene is not one we show), else BtS's."""
	afm = _cpe.CyArtFileMgr()
	menu = _openingMenu()
	tags = ((menu.getLoading(),) if menu else ()) + ('MAINMENU_LOAD_BTS', 'MAINMENU_LOAD')
	for tag in tags:
		try:
			info = afm.getInterfaceArtInfo(tag)
			if info and info.getPath():
				return info.getPath()
		except Exception:
			pass
	return ''


def soundtrack():
	"""The chosen opening menu's music (its 2D sound script), for the host."""
	menu = _openingMenu()
	try:
		return str(menu.getSoundtrack()) if menu and menu.getSoundtrack() else 'AS2D_OPENING_MENU'
	except Exception:
		return 'AS2D_OPENING_MENU'


def _button(screen, name, text, x, y, w, h=40):
	screen.setButtonGFC(name, u'<font=3>' + text + u'</font>', '', x, y, w, h, _cpe.WidgetTypes.WIDGET_GENERAL, -1, -1,
		_cpe.ButtonStyles.BUTTON_STYLE_STANDARD)


BAR = 53 # the bar at the window's foot (seen in the original at 1600x900, as all of _mainPage's places)


def _line(screen, name, text, x, y, w, h):
	_button(screen, name, text, x, y, w, h)
	screen._s.get(name).text = text.upper()
	screen.setStyle(name, '__menuLine')


def _mainPage(screen, W, H):
	"""As the original's opening menu looks: its lines on the clear blue panel, the way out in the bar at the foot. What is on it is the
	original's Single Player page and Multiplayer."""
	lines = []
	if _returnAddress():
		# (the multiplayer game this player was in, after a crash or a restart: the seat is theirs still)
		lines.append(('MenuReturn', _own(u'Return to the game', u'Retourner dans la partie')))
	lines.append(('MenuNew', _t('TXT_KEY_MAIN_MENU_PLAY_NOW', u'Play Now!')))
	lines.append(('MenuLoad', _t('TXT_KEY_MAIN_MENU_LOAD_GAME', u'Load Game')))
	# (before Custom Game, as in the original's Single Player menu: seen on Windows 11, 2026-12-28)
	if _state['scenarios']:
		lines.append(('MenuScenarios', _t('TXT_KEY_MAIN_MENU_SCENARIO', u'Play a Scenario')))
	lines.append(('MenuCustom', _t('TXT_KEY_MAIN_MENU_CUSTOM_GAME', u'Custom Game')))
	lines.append(('MenuMulti', _t('TXT_KEY_MAIN_MENU_MULTIPLAYER', u'Multiplayer')))
	lines.append(('MenuFame', _t('TXT_KEY_MAIN_MENU_HALL_OF_FAME', u'View Hall of Fame')))
	lines.append(('MenuPedia', _t('TXT_KEY_MAIN_MENU_CIVILOPEDIA', u'Civilopedia')))
	lines.append(('MenuMods', _t('TXT_KEY_MAIN_MENU_LOAD_MOD', u'Load a Mod')))
	if _artPack():
		lines.append(('MenuArt', u'Blue Marble'))
	lines.append(('MenuLanguage', _t('TXT_KEY_OPTIONS_SCREEN_LANGUAGE', u'Language')))
	_state['host'] = 0
	below = _lines(screen, W, H, lines, 'MenuExit', _t('TXT_KEY_MAIN_MENU_EXIT_GAME', u'Exit Game'))
	try:
		_updateNotice(screen, W, H, below)
	except Exception: # (the menu is there without it)
		import traceback
		traceback.print_exc()
	_signedIn(screen, W, H)


def _signedIn(screen, W, H):
	"""In the bar: who is signed in to a server (their saves are kept there too), and the way to their account, where one signs out."""
	who = _lobby().signedIn()
	if not who or _inBrowser() and _state.get('update'): # (a newer version's line stands there: _updateNotice)
		return
	name = _lobby()._plain(who['name'])
	text = name and _own(u'Signed in as %s', u'Connect\xe9 en tant que %s') % name or _own(u'Signed in', u'Connect\xe9')
	# (in the middle, between the way out and the version; no room in the narrowest windows)
	left = 51 + oc4screens._textWidth(_t('TXT_KEY_MAIN_MENU_EXIT_GAME', u'Exit Game').upper(), _cpe.FontTypes.TITLE_FONT) + 16
	right = W - 12 - oc4screens._textWidth(_versionText(), _cpe.FontTypes.SMALL_FONT) - 16
	room = 2 * min(W / 2 - left, right - W / 2)
	if room < 120:
		return
	screen.setText('MenuWho', 'Background', u'<font=2>' + _lobby()._fit(text, room) + u'</font>', 1 << 2, W / 2, H - 34, 0, _cpe.FontTypes.GAME_FONT, _cpe.WidgetTypes.WIDGET_GENERAL, -1, -1)


def _titleFoot(W, H):
	"""Where the title of the menu's scene ends: 0.2252 of the picture's width below its top (seen in the original at 1600x900), the
	picture 4:3 over the whole window and cut as ModelView's fillWidth cuts it. Without a scene, our own title bar."""
	if not _scene():
		return 56
	wide = max(W, H * 4 / 3.0)
	return int(0.2252 * wide - min((0.75 * wide - H) / 2, 0.09375 * wide))


def _lines(screen, W, H, lines, way, out, left=None):
	"""The panel with these lines ((name, text)), and the way out in the bar; where the panel ends. Left: its place across, else the window's middle."""
	# (as wide and as high as the original's where there is room; its place is ours, asked for by a player: the window's
	# middle, lower where it would cover the title. The original has it at 412 of 900, but five lines at most)
	head, foot = _titleFoot(W, H) + 10, H - BAR - 12
	step = min(45, max((foot - head - 23) // len(lines), 0))
	if step < 32:
		# (no room for them between the title and the bar: over the title, and closer still in the lowest windows)
		head = 12
		step = min(45, max((foot - head - 23) // len(lines), 20))
	w, h = min(432, W - 24), step * len(lines) + 23
	x, y = left is None and (W - w) / 2 or left, max(min(max((H - h) / 2, head), foot - h), 5)
	screen.addOwnPanel('MenuMainPanel', u'', u'', True, False, x - 5, y - 4, w + 10, h + 9, _cpe.PanelStyles.PANEL_STYLE_MAIN)
	screen._s.get('MenuMainPanel').pstyle = '__mainStart'
	for i, (name, text) in enumerate(lines):
		_line(screen, name, text, x, y + 13 + step * i, w, step)
	screen.setText(way, 'Background', u'<font=4>' + out.upper() + u'</font>', 1 << 0, 51, H - 36, 0, _cpe.FontTypes.TITLE_FONT, _cpe.WidgetTypes.WIDGET_GENERAL, -1, -1)
	return y + h


# (each language by its own name, so that who chose a wrong one finds the way back; the numbers are CivilizationIV.ini's)
_LANGUAGES = (u'English', u'Fran\xe7ais', u'Deutsch', u'Italiano', u'Espa\xf1ol')


def _languagePage(screen, W, H):
	"""The options' Language, from the menu (the original has it only in the options): a click takes it, at once."""
	import oc4options
	names = [i < len(_LANGUAGES) and _LANGUAGES[i] or _t('TXT_KEY_LANGUAGE_%d' % i, u'%d' % i) for i in range(_cpe.CvGameText().getNumLanguages())]
	_lines(screen, W, H, [('MenuTongue%d' % i, name) for i, name in enumerate(names)], 'MenuBack', _t('TXT_KEY_MAIN_MENU_GO_BACK', u'Go Back'))
	now = screen._s.get('MenuTongue%d' % oc4options.language())
	if now is not None:
		now.state = True # (a tick: the yellow is the selected line's)


def _pageModsPage(screen, W, H):
	"""Load a Mod in the browser: the page's own mods in the menu's lines, and beside them what the one clicked is, its add-ons for BUG if it
	takes them, and a button that loads it. The menu is that mod's then and new games are played with it, until another is loaded, in the next
	visits too. Where the window is too narrow for both, a click on a line opens its details on a page of their own (_modInfoPage)."""
	mods, wide = _mods(), _modsWide(W)
	lines = [('MenuPageMod%d' % i, name) for i, (name, folder) in enumerate(mods)]
	if _more():
		lines.append(('MenuMore', _own(u'More from your game', u'Encore de ton jeu')))
	lw = min(432, W - 24)
	dw = wide and min(720, W - lw - 10 - 24 - 48) or 0
	_lines(screen, W, H, lines, 'MenuBack', _t('TXT_KEY_MAIN_MENU_GO_BACK', u'Go Back'), wide and (W - lw - 10 - 24 - dw) / 2 + 5 or None)
	for i, (name, folder) in enumerate(mods):
		if folder == _loadedMod():
			screen._s.get('MenuPageMod%d' % i).state = True # (the tick: the loaded one. The yellow line is the one looked at)
	if wide: # (level with the lines where there is room)
		panel = screen._s.get('MenuMainPanel')
		_modDetails(screen, panel.x + panel.w + 24, *_modDetailsPlace(W, H, dw, panel.y)[1:])


def _modsWide(W):
	"""Whether the window has room for the details beside the lines."""
	return W >= 432 + 10 + 24 + 440 + 48


def _modInfoPage(screen, W, H):
	"""A mod's details on a page of their own, where the window has no room for them beside the lines."""
	_modDetails(screen, *_modDetailsPlace(W, H, min(720, W - 24)))
	screen.setText('MenuBack', 'Background', u'<font=4>' + _t('TXT_KEY_MAIN_MENU_GO_BACK', u'Go Back').upper() + u'</font>', 1 << 0, 51, H - 36, 0,
		_cpe.FontTypes.TITLE_FONT, _cpe.WidgetTypes.WIDGET_GENERAL, -1, -1)


def _modDetailsPlace(W, H, w, y=None):
	"""(x, y, w, h) of the details (x for the page of their own): from y, else under the title, and higher where they would be less than 400
	high (the add-ons for BUG and the Load button need that); at most 560 high."""
	foot = H - BAR - 12
	if y is None or foot - y < 400:
		y = max(min(y is None and 9999 or y, foot - 400), _titleFoot(W, H) + 10, 12)
	return (W - w) / 2, y, w, max(min(foot - y, 560), 380)


# What each of the page's mods is, by its label: who made it and a line on it (openciv4's own words; the German, Italian and Spanish are in oc4words).
_MOD_ABOUT = {
	u'': (u'', (u'Beyond the Sword as it came, with no mod.', u'Beyond the Sword tel quel, sans mod.')),
	u'BUG': (u'the BUG team', (u'More on the screen: alerts, turn timers, every civilization\'s score and many small helps. The rules stay the game\'s own, so its saves are like the plain game\'s.',
		u'Plus d\'informations \xe0 l\'\xe9cran : alertes, chronos de tour, le score de chaque civilisation et beaucoup de petites aides. Les r\xe8gles restent celles du jeu.')),
	u'BULL': (u'the BUG team', (u'BUG\'s game core: more in the help text of units, buildings and deals. The rules stay the game\'s own.',
		u'Le c\u0153ur de jeu de BUG : plus de d\xe9tails dans l\'aide des unit\xe9s, des b\xe2timents et des accords. Les r\xe8gles restent celles du jeu.')),
	u'BUG + BULL': (u'the BUG team', (u'BUG and its game core together: the most help on the screen. The rules stay the game\'s own.',
		u'BUG et son c\u0153ur de jeu ensemble : le plus d\'aide \xe0 l\'\xe9cran. Les r\xe8gles restent celles du jeu.')),
	u'AdvCiv': (u'f1rpo', (u'Advanced Civ: a smarter AI and many changes to the rules. Its games are not the plain game\'s.',
		u'Advanced Civ : une IA plus fine et beaucoup de changements aux r\xe8gles. Ses parties ne sont pas celles du jeu de base.')),
	u'Next War': (u'Firaxis', (u'Into the future: new technologies, units and wonders after the modern age.',
		u'Vers le futur : nouvelles technologies, unit\xe9s et merveilles apr\xe8s l\'\xe8re moderne.')),
	u'Gods of Old': (u'Firaxis', (u'The ancient Middle East, where the gods take part.', u'L\'Orient ancien, o\xf9 les dieux prennent part.')),
}


def _modAbout(name, folder):
	"""(by, the line on it) of one of the page's mods, by its label; one not known here came with the player's own game."""
	if not folder:
		name = u''
	by, words = _MOD_ABOUT.get(name, (u'', None))
	if words is None:
		return u'', _own(u'It came with your game.', u'Il est fourni avec ton jeu.')
	return by, _own(*words)


def _modDetails(screen, x, y, w, h):
	"""The details of the mod looked at: its name, who made it, what it is, its add-ons for BUG if it takes them, and the button that loads it."""
	mods = _mods()
	_state['modLook'] = look = max(0, min(_state['modLook'], len(mods) - 1))
	name, folder = mods[look]
	by, about = _modAbout(name, folder)
	loaded = folder == _loadedMod()
	screen.addOwnPanel('MenuModInfoPanel', u'', u'', True, False, x, y, w, h, _cpe.PanelStyles.PANEL_STYLE_MAIN)
	screen.setLabel('MenuModInfoName', 'Background', u'<font=4b>' + name + u'</font>', 1 << 2, x + w / 2, y + 16, 0,
		_cpe.FontTypes.TITLE_FONT, _cpe.WidgetTypes.WIDGET_GENERAL, -1, -1)
	at = y + 54
	if by:
		_label(screen, 'MenuModInfoBy', u'<color=203,212,236>' + _own(u'by %s', u'par %s') % by + u'</color>', x + w / 2, at, 2, 1 << 2)
		at += 26
	screen.addMultilineText('MenuModInfoAbout', u'<font=3>' + about + u'</font>', x + 30, at + 8, w - 60, 64, _cpe.WidgetTypes.WIDGET_GENERAL, -1, -1, 1 << 0)
	at += 76
	addOns = _addOns()
	if addOns and name in addOns['mods']:
		_addOnsBlock(screen, addOns, x + 24, at, w - 48)
	if loaded:
		_label(screen, 'MenuModInfoLoaded', u'<color=255,229,121>' + _own(u'This mod is loaded.', u'Ce mod est charg\xe9.') + u'</color>', x + 30, y + h - 48, 3)
		return
	now = _loadedModName()
	_label(screen, 'MenuModInfoLoaded', u'<color=203,212,236>' + (now and _own(u'Loaded now: %s', u'Charg\xe9 : %s') % now or
		_own(u'No mod is loaded now.', u'Aucun mod n\'est charg\xe9.')) + u'</color>', x + 30, y + h - 46, 2)
	text = folder and _own(u'Load %s', u'Charger %s') % name or _own(u'Play without a Mod', u'Jouer sans mod')
	bw = min(max(oc4screens._textWidth(text, int(_cpe.FontTypes.GAME_FONT)) + 60, 200), w / 2)
	_button(screen, 'MenuModLoad', _shortened(text, bw - 30), x + w - 30 - bw, y + h - 60, bw)


def _more():
	"""What else came with the player's own game that this browser has not got yet (tools/wasm/start.js, copied): the mods' names and whether
	the movies too; None where there is nothing, and outside the browser."""
	names = [n for n in _u(os.environ.get('OC4_MORE', '')).split(u'\t') if n]
	return names and ([n for n in names if n != u'*movies'], u'*movies' in names) or None


def _morePage(screen, W, H):
	"""The game's folder is asked for here only, where its mods are wanted; one choosing takes everything the browser can use."""
	mods, movies = _more() or ([], False)
	w, h = min(620, W - 24), movies and 370 or 300
	x, y = (W - w) / 2, (H - h) / 2
	screen.addOwnPanel('MenuMorePanel', u'', u'', True, False, x, y, w, h, _cpe.PanelStyles.PANEL_STYLE_MAIN)
	screen.setLabel('MenuMoreHeader', 'Background', u'<font=3b>' + _own(u'More from your game', u'Encore de ton jeu') + u'</font>', 1 << 2, W / 2, y + 18, 0,
		_cpe.FontTypes.TITLE_FONT, _cpe.WidgetTypes.WIDGET_GENERAL, -1, -1)
	text = []
	if mods:
		text.append(_own(u'These mods and their scenarios came with your game: %s.', u'Ces mods et leurs sc\xe9narios sont fournis avec ton jeu : %s.') % u', '.join(mods))
	if movies:
		text.append(_own(u'The movies are not here yet either.', u'Les films ne sont pas encore l\xe0 non plus.'))
	text.append(_own(u'To add everything at once, choose the folder your game is installed in. What is missing is copied into this browser (about %d MB) and sent nowhere.',
		u"Pour tout ajouter d'un coup, choisis le dossier o\xf9 ton jeu est install\xe9. Ce qui manque est copi\xe9 dans ce navigateur (environ %d Mo) et envoy\xe9 nulle part.") % (120 + (movies and 400 or 0)))
	screen.addMultilineText('MenuMoreText', u'<font=3>' + u'\n\n'.join(text) + u'</font>', x + 30, y + 60, w - 60, h - 140, _cpe.WidgetTypes.WIDGET_GENERAL, -1, -1, 1 << 0)
	_button(screen, 'MenuBack', _t('TXT_KEY_MAIN_MENU_GO_BACK', u'Go Back'), x + 30, y + h - 64, 200)
	_button(screen, 'MenuMoreFolder', _own(u'Choose the folder...', u'Choisir le dossier...'), x + w - 270, y + h - 64, 240)


def _updateAvailable():
	"""A newer release of an installed OpenCiv4, as the host found it in the background ('' none)."""
	try:
		import oc4host
		return _u(oc4host.update_available())
	except Exception:
		return u''


def _versionText():
	"""The main menu's corner: the release this copy is, or the plain name for a build from source."""
	try:
		import oc4host
		version = _u(oc4host.installed_version())
	except Exception:
		version = u''
	return u' '.join([u'OpenCiv4'] + [s for s in (version, _loadedModName()) if s])


def _updated(answer):
	"""(a yes is never heard: the starter ends the game and installs the new one)"""
	_state['updating'] = answer != u'no' and answer.split(u' ', 1)[-1] or u''


def _inBrowser():
	import oc4host
	return hasattr(oc4host, 'load_page_again')


def _updateNotice(screen, W, H, below):
	"""Under the main page's panel, once the host has found a newer release: a line saying so and
	a button that installs it and starts the game again (OpenCiv4's own: the original has none)."""
	version = _updateAvailable()
	_state['update'] = version
	if not version:
		return
	# (all players of a shared game need the same version: none is installed while one is played, and in the middle
	# of one that will go on later only if the player insists)
	if _inBrowser(): # (put aside with "Later": a line in the bar, which opens the page's notice again)
		text = _own(u'OpenCiv4 %s is out', u'OpenCiv4 %s est sorti') % version
		screen.setText('MenuUpdate', 'Background', u'<font=3><color=255,229,121>' + text + u'</color></font>', 1 << 2, W / 2, H - 34, 0,
			_cpe.FontTypes.TITLE_FONT, _cpe.WidgetTypes.WIDGET_GENERAL, -1, -1)
		return
	shared = _sharedGame()
	if shared:
		lines = shared == 'playing' and (_own(u'OpenCiv4 %s is available.', u'OpenCiv4 %s est disponible.') % version,
			_own(u'A shared game is being played now: update after it.', u'Une partie \xe0 plusieurs est en cours : mets \xe0 jour apr\xe8s.')) or (
			_own(u'OpenCiv4 %s is available, but your shared game', u'OpenCiv4 %s est disponible, mais ta partie \xe0 plusieurs') % version,
			_own(u'is not over. Update when all its players do.', u"n'est pas finie. Mettez tous \xe0 jour en m\xeame temps."))
		w = 420
		x = (W - w) / 2
		screen.addOwnPanel('MenuUpdatePanel', u'', u'', True, False, x, below + 14, w, shared == 'playing' and 74 or 122, _cpe.PanelStyles.PANEL_STYLE_MAIN)
		for i, line in enumerate(_state['updating'] and [_state['updating']] or lines):
			screen.setLabel('MenuUpdateNote%d' % i, 'Background', u'<font=2>' + line + u'</font>', 1 << 2, W / 2, below + 30 + 22 * i, 0, _cpe.FontTypes.GAME_FONT,
				_cpe.WidgetTypes.WIDGET_GENERAL, -1, -1)
		if shared != 'playing':
			_button(screen, 'MenuUpdate', _own(u'Update Anyway', u'Mettre \xe0 jour quand m\xeame'), x + 30, below + 82, w - 60)
		return
	w = 360
	x = (W - w) / 2
	screen.addOwnPanel('MenuUpdatePanel', u'', u'', True, False, x, below + 14, w, 100, _cpe.PanelStyles.PANEL_STYLE_MAIN)
	screen.setLabel('MenuUpdateNote', 'Background', u'<font=2>' + (_state['updating'] or u'OpenCiv4 %s is available.' % version) + u'</font>', 1 << 2,
		W / 2, below + 30, 0, _cpe.FontTypes.GAME_FONT, _cpe.WidgetTypes.WIDGET_GENERAL, -1, -1)
	_button(screen, 'MenuUpdate', u'Update and Restart', x + 30, below + 60, w - 60)


def updateChanged():
	"""The host found a newer release after the menu was drawn: the main page again, with its notice."""
	if _state.get('page') == 'main' and _state.get('update', u'') != _updateAvailable():
		_draw()


def _modName(folder):
	name = _u(folder).strip('\\/')
	return name.split('\\')[-1] if name else u'Beyond the Sword (no mod)'


_INSTALL_STATES = {'installed': u'installed', 'ready': u'not installed', 'update': u'update'}


# The theme's tabs, as the World Builder's and the options' (oc4wb.py, oc4options.py).
_TAB_SKIN = '@GFC_CtrlTheme_Bitmap_Control_Tab_SkinStyle_Top_Begin_BaseLevel_Single|GFC_CtrlTheme_Bitmap_Control_Tab_Skin_Full_'
_TAB_BASELINE = '@GFC_CtrlTheme_Bitmap_Control_Tab_SkinStyle_Top_Begin_BaseLevel_Single|GFC_CtrlTheme_Bitmap_Control_Tab_Skin_Baseline_Default'
_TAB_DARK = u'<color=40,28,16>'
_TAB_H = 28


def _setStyle(screen, name, style):
	w = screen._s.get(name)
	if w is not None:
		w.style = style


def _modTabs(screen, x, y, w, page):
	"""The mods window's two tabs, Load a Mod and Install a Mod: the theme's tab skins, the open one
	raised, and its line under them."""
	tabs = (('MenuTabLoad', _t('TXT_KEY_MAIN_MENU_LOAD_MOD', u'Load a Mod'), 'mods'), ('MenuTabInstall', u'Install a Mod', 'install'))
	cx = x
	for name, label, tab in tabs:
		tw = 150
		screen.addOwnPanel(name + 'Back', u'', u'', True, False, cx, y, tw, _TAB_H, _cpe.PanelStyles.PANEL_STYLE_MAIN)
		_setStyle(screen, name + 'Back', _TAB_SKIN + ('Select' if tab == page else 'Default'))
		screen.setText(name, 'Background', u'<font=3>' + _TAB_DARK + label + u'</color></font>', 1 << 2, cx + tw / 2, y + 4, 0,
			_cpe.FontTypes.GAME_FONT, _cpe.WidgetTypes.WIDGET_GENERAL, -1, -1)
		cx += tw + 2
	screen.addOwnPanel('MenuTabBaseline', u'', u'', True, False, x, y + _TAB_H - 2, w, 7, _cpe.PanelStyles.PANEL_STYLE_MAIN)
	_setStyle(screen, 'MenuTabBaseline', _TAB_BASELINE)
	return y + _TAB_H + 10


def _modsWindow(screen, W, H, page):
	w, h = 720, 620
	x, y = (W - w) / 2, (H - h) / 2
	screen.addOwnPanel('MenuModsPanel', u'', u'', True, False, x, y, w, h, _cpe.PanelStyles.PANEL_STYLE_MAIN)
	screen.setLabel('MenuModsHeader', 'Background', u'<font=3b>Mods</font>', 1 << 2, W / 2, y + 16, 0,
		_cpe.FontTypes.TITLE_FONT, _cpe.WidgetTypes.WIDGET_GENERAL, -1, -1)
	top = _modTabs(screen, x + 24, y + 50, w - 48, page)
	# (a long one on two lines)
	words, lines = _state['message'].split(u' '), [u'']
	for word in words:
		if len(lines[-1]) + len(word) > 90 and len(lines) < 2:
			lines.append(u'')
		lines[-1] = (lines[-1] + u' ' + word).strip()
	for i, line in enumerate(lines):
		if line:
			screen.setLabel('MenuModsMessage%d' % i, 'Background', u'<font=2>' + line + u'</font>', 1 << 2, W / 2, y + h - 88 - 18 * (len(lines) - 1 - i), 0,
				_cpe.FontTypes.GAME_FONT, _cpe.WidgetTypes.WIDGET_GENERAL, -1, -1)
	_button(screen, 'MenuBack', _t('TXT_KEY_MAIN_MENU_GO_BACK', u'Go Back'), x + 24, y + h - 64, 160)
	return x, y, w, h, top


def _note(screen, name, text, x, y):
	screen.setLabel(name, 'Background', u'<font=2>' + text + u'</font>', 1 << 0, x, y, 0, _cpe.FontTypes.GAME_FONT,
		_cpe.WidgetTypes.WIDGET_GENERAL, -1, -1)


_MOD_NOTES = {'': u'', '32': u'only a 32-bit core', 'g': u'in the game\'s Mods', 'g32': u'in the game\'s Mods, 32-bit core'}


def _modRows():
	"""The mods page's rows: what the starter says of each, with the host's note (_MOD_NOTES)."""
	notes = dict(_state['mods'])
	rows = [dict(m, note=notes.get(m['name'], '')) for m in _state['known'] or []]
	if [m for m in rows if m['loaded']]:
		rows.insert(0, {'name': u'', 'files': u'', 'listed': False, 'loaded': False, 'version': u'', 'from': u'', 'since': u'', 'may': [], 'note': ''})
	return rows


def _filesText(m):
	if not m['name']:
		return u''
	if m['files'] == 'new':
		return u'not known yet'
	if m['files'] == 'changed':
		return u'<color=255,190,60>changed</color>'
	return m['listed'] and u'listed, unchanged' or u'your own, unchanged'


def _mayText(m):
	if [f for f, yes in m['may'] if yes]:
		return u'saves its settings'
	return m['may'] and u'may not save settings' or u''


def _modsPage(screen, W, H):
	"""Load a Mod: the mods in openciv4's Mods folder and the game's (a folder put there is listed)
	and the others played here; the program starts again in the one chosen, for that run. Started by the
	starter, the page also shows what each may do: taken away here, given by the starter alone, which
	asks in a window of its own."""
	if _mods():
		_pageModsPage(screen, W, H)
		return
	if not _hasStarter():
		_modsPageAlone(screen, W, H)
		return
	x, y, w, h, top = _modsWindow(screen, W, H, 'mods')
	_note(screen, 'MenuModsAbout', u'The one you load is played until you quit; the game starts without a mod.', x + 24, top)
	if _state['known'] is None:
		_note(screen, 'MenuModsNone', u'Looking at the mods and their files...', x + 40, top + 50)
		return
	rows = _modRows()
	if not rows:
		_note(screen, 'MenuModsNone', u'No mods yet: install one on the Install a Mod tab.', x + 40, top + 50)
		return
	_state['modRow'] = row = max(0, min(_state['modRow'], len(rows) - 1))
	tableH = 216
	screen.addTableControlGFC('MenuModList', 3, x + 24, top + 30, w - 48, tableH, False, True, 24, 24, _cpe.TableStyles.TABLE_STYLE_STANDARD)
	screen.setTableColumnHeader('MenuModList', 0, u'', w - 48 - 370)
	screen.setTableColumnHeader('MenuModList', 1, u'', 170)
	screen.setTableColumnHeader('MenuModList', 2, u'', 200)
	for m in rows:
		i = screen.appendTableRow('MenuModList')
		name = _modName(m['name']) + (m['version'] and u' ' + m['version']) + (m['loaded'] and u' (loaded)' or u'')
		for column, text in enumerate((name, _filesText(m), _mayText(m))):
			screen.setTableText('MenuModList', column, i, text, '', _cpe.WidgetTypes.WIDGET_GENERAL, -1, -1, 1 << 0)
	screen.selectRow('MenuModList', row, True)
	m = rows[row]
	# The row's mod: where it is from, its files, what it may do.
	at = top + 30 + tableH + 14
	screen.setLabel('MenuModHeader', 'Background', u'<font=3b>' + _modName(m['name']) + u'</font>', 1 << 0, x + 24, at, 0,
		_cpe.FontTypes.TITLE_FONT, _cpe.WidgetTypes.WIDGET_GENERAL, -1, -1)
	if m['name']:
		lines = []
		if m['files'] == 'new':
			lines.append((u'From', _MOD_NOTES.get(m['note'], u'') or u'not known'))
			lines.append((u'Files', u'OpenCiv4 does not know them: you are asked when you load it'))
		else:
			lines.append((u'From', m['from'] or _MOD_NOTES.get(m['note'], u'') or u'not known'))
			lines.append((u'Files', (m['files'] == 'changed' and u'changed since %s: you are asked when you load it' or u'unchanged since %s') % m['since']))
		if not m['may']:
			lines.append((u'May', m['files'] == 'new' and u'nothing so far' or u'be played, nothing more'))
		lines.append((u'May not', u'use the network, start programs or read your other files'))
		for i, (label, text) in enumerate(lines):
			_note(screen, 'MenuModLabel%d' % i, u'<color=200,190,150>' + label + u'</color>', x + 24, at + 28 + 22 * i)
			_note(screen, 'MenuModText%d' % i, text, x + 110, at + 28 + 22 * i)
		for i, (folder, yes) in enumerate(m['may'][:2]):
			ly = at + 28 + 22 * len(lines) + 30 * i
			_note(screen, 'MenuModMay%d' % i, u'<color=200,190,150>' + (yes and u'May' or u'May not') + u'</color>', x + 24, ly)
			_note(screen, 'MenuModMayText%d' % i, u'save its settings in its folder ' + folder, x + 110, ly)
			if m['files'] == 'unchanged':
				_button(screen, 'MenuModRight%d' % i, yes and u'Take Away' or u'Allow...', x + w - 24 - 130, ly - 4, 130, 28)
	if not m['loaded']:
		_button(screen, 'MenuModGo', m['name'] and u'Load the Mod' or u'Play without a Mod', x + w - 224, y + h - 64, 200)


def _modsPageAlone(screen, W, H):
	x, y, w, h, top = _modsWindow(screen, W, H, 'mods')
	_note(screen, 'MenuModsAbout', u'The mods installed for OpenCiv4, and those in the game\'s own Mods folder.', x + 24, top)
	_note(screen, 'MenuModsAbout2', u'The one you load is played until you quit; the game starts without a mod.', x + 24, top + 22)
	screen.addTableControlGFC('MenuModList', 2, x + 24, top + 52, w - 48, y + h - 112 - (top + 52), False, True, 24, 24, _cpe.TableStyles.TABLE_STYLE_STANDARD)
	screen.setTableColumnHeader('MenuModList', 0, u'', w - 48 - 260)
	screen.setTableColumnHeader('MenuModList', 1, u'', 260)
	for folder, note in _state['mods']:
		row = screen.appendTableRow('MenuModList')
		screen.setTableText('MenuModList', 0, row, _modName(folder), '', _cpe.WidgetTypes.WIDGET_GENERAL, -1, -1, 1 << 0)
		screen.setTableText('MenuModList', 1, row, _MOD_NOTES.get(note, u''), '', _cpe.WidgetTypes.WIDGET_GENERAL, -1, -1, 1 << 0)
	if _state['mods']:
		screen.selectRow('MenuModList', 0, True)
	else:
		_note(screen, 'MenuModsNone', u'No mods yet.', x + 40, top + 50)
	_button(screen, 'MenuModGo', u'Load the Mod', x + w - 204, y + h - 64, 180)


def _installPage(screen, W, H):
	"""Install a Mod: the mods of OpenCiv4's list, which the starter downloads from the site shown, checks
	and unpacks into openciv4's Mods folder; and any mod's zip from this computer."""
	x, y, w, h, top = _modsWindow(screen, W, H, 'install')
	if not _hasStarter():
		_note(screen, 'MenuDlAlone', u'Mods are installed by OpenCiv4\'s starter (oc4start). This game was started without it.', x + 24, top)
		return
	if _state['known'] is None:
		_note(screen, 'MenuDlWait', u'Looking at the mods and their files...', x + 24, top)
		return
	screen.setLabel('MenuDlHeader', 'Background', u'<font=3b>Download from the internet</font>', 1 << 0, x + 24, top, 0,
		_cpe.FontTypes.TITLE_FONT, _cpe.WidgetTypes.WIDGET_GENERAL, -1, -1)
	_note(screen, 'MenuDlAbout', u'Downloads the mod you choose from the site shown, checks that it is the known file, and installs it.', x + 24, top + 26)
	listTop = top + 52
	screen.addTableControlGFC('MenuInstallList', 3, x + 24, listTop, w - 48, 128, False, True, 24, 24, _cpe.TableStyles.TABLE_STYLE_STANDARD)
	screen.setTableColumnHeader('MenuInstallList', 0, u'Mod', w - 48 - 320 - 110)
	screen.setTableColumnHeader('MenuInstallList', 1, u'From', 320)
	screen.setTableColumnHeader('MenuInstallList', 2, u'', 110)
	for section, label, source, state, writes in _state['installable']:
		row = screen.appendTableRow('MenuInstallList')
		screen.setTableText('MenuInstallList', 0, row, label, '', _cpe.WidgetTypes.WIDGET_GENERAL, -1, -1, 1 << 0)
		screen.setTableText('MenuInstallList', 1, row, source, '', _cpe.WidgetTypes.WIDGET_GENERAL, -1, -1, 1 << 0)
		screen.setTableText('MenuInstallList', 2, row, _INSTALL_STATES.get(state, state), '', _cpe.WidgetTypes.WIDGET_GENERAL, -1, -1, 1 << 0)
	if _state['installable']:
		screen.selectRow('MenuInstallList', 0, True)
	_button(screen, 'MenuInstallGo', u'Download and Install', x + w - 24 - 220, listTop + 136, 220)
	zipTop = listTop + 200
	screen.setLabel('MenuZipHeader', 'Background', u'<font=3b>A zip file on this computer</font>', 1 << 0, x + 24, zipTop, 0,
		_cpe.FontTypes.TITLE_FONT, _cpe.WidgetTypes.WIDGET_GENERAL, -1, -1)
	_note(screen, 'MenuZipAbout', u'Any mod packed as a zip, downloaded by you: it is unpacked into OpenCiv4\'s Mods folder, and plays locked in.', x + 24, zipTop + 26)
	_button(screen, 'MenuInstallZip', u'Choose a Zip File...', x + w - 24 - 220, zipTop + 52, 220)


def _multiFile():
	try:
		import oc4host
		path = oc4host.profile_path()
	except Exception:
		return ''
	return os.path.join(os.path.dirname(path), 'multiplayer.json') if path else ''


def _kept(name, default):
	"""What multiplayer.json, beside openciv4's profile, has: the address last joined, Tailscale on or off."""
	try:
		import json
		f = open(_multiFile(), 'rb')
		try:
			return json.loads(f.read()).get(name, default)
		finally:
			f.close()
	except Exception:
		return default


def _keep():
	try:
		import json
		kept = json.dumps({'address': _state.get('address', u''), 'tailscale': bool(_state.get('tailscale')), 'away': _state.get('away', 5), 'votes': _state.get('votes', 50), 'timer': _state.get('timer', -1)})
		f = open(_multiFile(), 'wb')
		try:
			f.write(kept)
		finally:
			f.close()
	except Exception:
		pass


def _hasTailscale():
	try:
		import oc4host
		return bool(oc4host.has_tailscale())
	except Exception:
		return False


def overTailscale():
	"""The game is hosted for friends on Tailscale (the multiplayer page's switch)."""
	return bool(_state.get('tailscale')) and _hasTailscale()


# How long a player who drops out is awaited (minutes, 0: until they are back), and how many of the others' votes
# let the AI play on for them sooner (percent).
_AWAY = (1, 2, 3, 5, 10, 15, 30, 0)
_VOTES = (1, 25, 50, 67, 75, 100)


def _timers():
	"""The turns' time limits the game has (CIV4TurnTimerInfo.xml: quarters of a second), none first."""
	out = [(-1, _own(u'no limit', u'sans limite'))]
	try:
		gc = _cpe.CyGlobalContext()
		for i in range(gc.getNumTurnTimerInfos()):
			t = gc.getTurnTimerInfo(i)
			out.append((i, u'%s (%d:%02d +)' % (t.getDescription(), t.getBaseTime() / 240, t.getBaseTime() / 4 % 60)))
	except Exception:
		pass
	return out


def patience():
	"""These two and the turns' time limit, as chosen on the multiplayer page: for the host (the program), which tells the other players."""
	_keptChoices()
	return _state['away'], _state['votes'], _state['timer']


def _keptChoices():
	if 'address' not in _state:
		_state['address'] = _u(_kept('address', u''))
		_state['tailscale'] = bool(_kept('tailscale', False))
		away, votes = _kept('away', 5), _kept('votes', 50)
		_state['away'] = away in _AWAY and away or (away != 0 and 5 or 0)
		_state['votes'] = votes in _VOTES and votes or 50
		timer = _kept('timer', -1)
		_state['timer'] = timer in [t[0] for t in _timers()] and timer or (timer == 0 and 0 or -1)


def _keepPatience(screen):
	if screen._s.get('MenuAway') is not None:
		_state['away'] = screen.getPullDownData('MenuAway', screen.getSelectedPullDownID('MenuAway'))
		_state['votes'] = screen.getPullDownData('MenuVotes', screen.getSelectedPullDownID('MenuVotes'))
		_state['timer'] = screen.getPullDownData('MenuTimer', screen.getSelectedPullDownID('MenuTimer'))
		_state['humans'] = screen.getPullDownData('MenuHumans', screen.getSelectedPullDownID('MenuHumans'))
		_keep()


def _sharedGame():
	"""A multiplayer game not played to its end (PlayedBefore.h): 'playing' while another OpenCiv4 plays it, 'left' for
	two weeks after it was played last, '' none."""
	try:
		path = os.path.join(os.path.dirname(_multiFile()), 'multiplayer-game.txt')
		if not os.path.exists(path):
			return ''
		age = time.time() - os.path.getmtime(path)
		f = open(path, 'rb')
		try:
			word = f.read(20).strip()
		finally:
			f.close()
		if word == 'playing' and age < 90:
			return 'playing'
		return age < 14 * 86400 and 'left' or ''
	except Exception:
		return ''


def _returnFile():
	profile = _multiFile()
	return profile and os.path.join(os.path.dirname(profile), 'multiplayer-return.txt') or ''


def _returnAddress():
	"""The host's address of the game this player was in last (PlayedBefore.h), for two days ('' none)."""
	try:
		path = _returnFile()
		if not path or not os.path.exists(path) or time.time() - os.path.getmtime(path) > 2 * 86400:
			return u''
		f = open(path, 'rb')
		try:
			return _u(f.readline().strip())
		finally:
			f.close()
	except Exception:
		return u''


def _reported(answer):
	_state['message'] = (answer == u'yes' and _own(u'The report is in the folder that has opened.\nNothing was sent: send it to us with what happened.',
		u"Le rapport est dans le dossier qui vient de s'ouvrir.\nRien n'a \xe9t\xe9 envoy\xe9 : envoie-le-nous avec ce qui s'est pass\xe9.")
		or _own(u'The report could not be written.', u"Le rapport n'a pas pu \xeatre \xe9crit."))
	_state['told'] = answer == u'yes' and _state['message'] or None # (good news: not in red)
	if _state['up'] and _state['page'] == 'multi':
		_keepPatience(_screen())
		_draw()


def _multiPage(screen, W, H):
	"""Multiplayer: host a new game or a saved one for a number of humans (the others join it,
	port 2056; the host is told the address to give them), or join one at an address: the one
	last joined, until another is typed or pasted."""
	_keptChoices()
	link = _hasTailscale()
	why = _state['message'] and _state['message'].split(u'\n')[:3] or []
	w, h = 560, 514 + 24 * (len(why) > 2)
	if link:
		h += 84
	if _hasStarter():
		h += 52
	x, y = (W - w) / 2, (H - h) / 2
	screen.addOwnPanel('MenuMultiPanel', u'', u'', True, False, x, y, w, h, _cpe.PanelStyles.PANEL_STYLE_MAIN)
	screen.setLabel('MenuMultiHeader', 'Background', u'<font=3b>' + _t('TXT_KEY_MAIN_MENU_MULTIPLAYER', u'Multiplayer') + u'</font>',
		1 << 2, W / 2, y + 18, 0, _cpe.FontTypes.TITLE_FONT, _cpe.WidgetTypes.WIDGET_GENERAL, -1, -1)
	screen.setLabel('MenuHumansLabel', 'Background', u'<font=2>' + _own(u'Human players', u'Joueurs humains') + u'</font>', 1 << 0, x + 30, y + 68, 0,
		_cpe.FontTypes.GAME_FONT, _cpe.WidgetTypes.WIDGET_GENERAL, -1, -1)
	screen.addDropDownBoxGFC('MenuHumans', x + w - 190, y + 64, 160, _cpe.WidgetTypes.WIDGET_GENERAL, -1, -1, _cpe.FontTypes.GAME_FONT)
	for n in range(2, 9):
		screen.addPullDownString('MenuHumans', u'%d' % n, n - 2, n, n == _state.get('humans', 2))
	for name, label, choices, chosen in (
			('MenuAway', _own(u'A player who drops out is awaited for', u'Un joueur d\xe9connect\xe9 est attendu'),
				[(m, m and u'%d min' % m or _own(u'as long as it takes', u"jusqu'\xe0 son retour")) for m in _AWAY], _state['away']),
			('MenuVotes', _own(u'Votes that let the AI play on sooner', u"Votes pour que l'ordinateur joue avant"),
				[(v, v == 1 and _own(u'one is enough', u'un seul suffit') or v == 100 and _own(u'all', u'tous') or u'%d %%' % v) for v in _VOTES], _state['votes']),
			('MenuTimer', _own(u'Time for a turn (more for a large empire)', u'Temps par tour (plus pour un grand empire)'), _timers(), _state['timer'])):
		y, h = y + 38, h - 38
		screen.setLabel(name + 'Label', 'Background', u'<font=2>' + label + u'</font>', 1 << 0, x + 30, y + 68, 0,
			_cpe.FontTypes.GAME_FONT, _cpe.WidgetTypes.WIDGET_GENERAL, -1, -1)
		screen.addDropDownBoxGFC(name, x + w - 190, y + 64, 160, _cpe.WidgetTypes.WIDGET_GENERAL, -1, -1, _cpe.FontTypes.GAME_FONT)
		for i, (value, text) in enumerate(choices):
			screen.addPullDownString(name, text, i, value, value == chosen)
	if link:
		_button(screen, 'MenuTailscale', _own(u'Friends over the Internet (Tailscale): %s', u'Amis par Internet (Tailscale) : %s')
			% (_state['tailscale'] and _own(u'on', u'oui') or _own(u'off', u'non')), x + 30, y + 106, w - 60)
		screen.setLabel('MenuTailscaleNote', 'Background', u'<font=2>' + _own(u'Each player needs a free Tailscale account (tailscale.com).',
			u'Chaque joueur a besoin d\'un compte Tailscale gratuit (tailscale.com).') + u'</font>', 1 << 2, W / 2, y + 150, 0,
			_cpe.FontTypes.GAME_FONT, _cpe.WidgetTypes.WIDGET_GENERAL, -1, -1)
		y, h = y + 84, h - 84
	_button(screen, 'MenuHostNew', _own(u'Host a new game', u'H\xe9berger une nouvelle partie'), x + 30, y + 110, w - 60)
	_button(screen, 'MenuHostLoad', _own(u'Host a saved game', u'H\xe9berger une partie sauvegard\xe9e'), x + 30, y + 162, w - 60)
	screen.setLabel('MenuAddressLabel', 'Background', u'<font=2>' + _own(u'Join the game at', u"Rejoindre la partie \xe0 l'adresse") + u'</font>', 1 << 0,
		x + 30, y + 232, 0, _cpe.FontTypes.GAME_FONT, _cpe.WidgetTypes.WIDGET_GENERAL, -1, -1)
	screen.addEditBoxGFC('MenuAddress', x + w - 290, y + 226, 260, 30, _cpe.WidgetTypes.WIDGET_GENERAL, -1, -1, _cpe.FontTypes.GAME_FONT)
	screen.setEditBoxString('MenuAddress', _state['address'])
	screen.setLabel('MenuAddressHint', 'Background', u'<font=1>' + _own(u'Click in the box: Ctrl+V pastes the address the host gave you.',
		u"Clique dans la case : Ctrl+V colle l'adresse re\xe7ue de celui qui h\xe9berge.") + u'</font>', 1 << 0,
		x + 30, y + 270, 0, _cpe.FontTypes.GAME_FONT, _cpe.WidgetTypes.WIDGET_GENERAL, -1, -1)
	# (why the game could not be joined, up to three lines)
	for i, line in enumerate(why):
		screen.setLabel('MenuMultiMessage%d' % i, 'Background', u'<font=2><color=%s>' % (_state['message'] == _state.get('told') and u'255,255,255' or u'255,96,96') + line + u'</color></font>', 1 << 2, W / 2,
			y + 294 + 20 * i, 0, _cpe.FontTypes.GAME_FONT, _cpe.WidgetTypes.WIDGET_GENERAL, -1, -1)
	if _hasStarter():
		h -= 52
		_button(screen, 'MenuReport', _own(u'Report a Problem', u'Signaler un probl\xe8me'), x + 30, y + h - 12, w - 60)
	_button(screen, 'MenuJoin', _own(u'Join', u'Rejoindre'), x + w - 230, y + h - 64, 200)
	_button(screen, 'MenuBack', _t('TXT_KEY_MAIN_MENU_GO_BACK', u'Go Back'), x + 30, y + h - 64, 200)


# A multiplayer game's waiting room, while the players gather: the host's, with the address to
# give the others and how many are here, or a joining player's, while it reaches the host and
# until the host has everyone. The host (the program) says what it shows: setWaiting.

def setWaiting(role, headline, lines, address, here, players):
	room = {'role': _u(role), 'headline': _u(headline), 'lines': [_u(l) for l in lines], 'address': _u(address), 'here': int(here),
		'players': int(players)}
	was = _state.get('room') or {}
	room['copied'] = was.get('copied', False) and was.get('address') == room['address']
	if room != was:
		_state['room'] = room
		if _state['up'] and _state['page'] == 'wait':
			_draw()


def _waitPage(screen, W, H):
	room = _state.get('room') or {'role': u'host', 'headline': u'', 'lines': [], 'address': u'', 'here': 0, 'players': 0, 'copied': False}
	general = _cpe.WidgetTypes.WIDGET_GENERAL
	w = 720
	h = 250 + 24 * len(room['lines']) + (110 if room['address'] else 0)
	x, y = (W - w) / 2, max(70, (H - h) / 2)
	screen.addPanel('MenuWaitPanel', u'', u'', True, False, x, y, w, h, _cpe.PanelStyles.PANEL_STYLE_MAIN)
	screen.setLabel('MenuWaitHeader', 'Background', u'<font=3b>' + _t('TXT_KEY_MAIN_MENU_MULTIPLAYER', u'Multiplayer') + u'</font>',
		1 << 2, W / 2, y + 18, 0, _cpe.FontTypes.TITLE_FONT, general, -1, -1)
	at = y + 64
	if room['role'] == u'host' and room['players'] > 0:
		screen.setLabel('MenuWaitCount', 'Background', u'<font=3>' + _own(u'Waiting for the other players: %d of %d are here',
			u'En attente des autres joueurs : %d sur %d sont l\xe0') % (room['here'], room['players']) + u'</font>', 1 << 2, W / 2, at, 0,
			_cpe.FontTypes.GAME_FONT, general, -1, -1)
		at += 46
	if room['headline']:
		screen.setLabel('MenuWaitHeadline', 'Background', u'<font=3>' + room['headline'] + u'</font>', 1 << 2, W / 2, at, 0,
			_cpe.FontTypes.GAME_FONT, general, -1, -1)
		at += 38
	if room['address']:
		screen.setLabel('MenuWaitAddress', 'Background', u'<font=%s><color=255,230,140>' % (len(room['address']) > 36 and u'3' or u'4b') + room['address'] + u'</color></font>', 1 << 2, W / 2, at, 0,
			_cpe.FontTypes.TITLE_FONT, general, -1, -1)
		at += 48
		if room['role'] == u'signin':
			_button(screen, 'MenuWaitSignIn', _own(u'Open the sign-in page', u'Ouvrir la page de connexion'), W / 2 - 150, at, 300)
		else:
			_button(screen, 'MenuWaitCopy', _own(u'Copied!', u'Copi\xe9e !') if room['copied'] else _own(u'Copy the address', u"Copier l'adresse"),
				W / 2 - 150, at, 300)
		at += 62
	for i, line in enumerate(room['lines']):
		screen.setLabel('MenuWaitLine%d' % i, 'Background', u'<font=2>' + line + u'</font>', 1 << 2, W / 2, at, 0, _cpe.FontTypes.GAME_FONT, general, -1, -1)
		at += 24
	_button(screen, 'MenuWaitCancel', _own(u'Cancel', u'Annuler'), W / 2 - 100, y + h - 62, 200)


def _leaders():
	"""(leader, civilization) of the playable civilizations, by the leader's name."""
	gc = _gc()
	out = []
	for c in range(gc.getNumCivilizationInfos()):
		civ = gc.getCivilizationInfo(c)
		if not civ.isPlayable():
			continue
		for l in range(gc.getNumLeaderHeadInfos()):
			if civ.isLeaders(l):
				out.append((gc.getLeaderHeadInfo(l).getDescription(), civ.getShortDescription(0), l, c))
	out.sort(key=lambda e: (e[0], e[1]))
	return out


def _infos(count, get, default):
	"""(description, index, is the default) of an info class."""
	return [(get(i).getDescription(), i, i == default) for i in range(count)]


def _define(name, infoType, fallback):
	"""The default of an info class: its STANDARD_ define, else the type so named."""
	gc = _gc()
	i = gc.getDefineINT(name) if name else -1
	if i <= 0 and infoType:
		j = gc.getInfoTypeForString(infoType)
		i = j if j >= 0 else i
	return i if i >= 0 else fallback


def _newPage(screen, W, H):
	gc = _gc()
	addOns = _addOnsPlayed()
	w, h = 700, addOns and 610 or 560
	x, y = (W - w) / 2, (H - h) / 2
	screen.addOwnPanel('MenuNewPanel', u'', u'', True, False, x, y, w, h, _cpe.PanelStyles.PANEL_STYLE_MAIN)
	screen.setLabel('MenuNewHeader', 'Background', u'<font=3b>' + _t('TXT_KEY_MAIN_MENU_PLAY_NOW', u'Play Now!') + u'</font>',
		1 << 2, W / 2, y + 18, 0, _cpe.FontTypes.TITLE_FONT, _cpe.WidgetTypes.WIDGET_GENERAL, -1, -1)
	maps = _state['maps']
	defaultMap = [m.lower() for m in maps].index('continents') if 'continents' in [m.lower() for m in maps] else 0
	rows = [
		('MenuLeader', _t('TXT_KEY_MAIN_MENU_CHOOSE_CIVILIZATION', u'Choose your Civilization'),
			[(_t('TXT_KEY_MAIN_MENU_RANDOM', u'Random'), -1, True)] +
			[(u'%s (%s)' % (n, c), i, False) for i, (n, c, l, civ) in enumerate(_leaders())]),
		('MenuMap', _t('TXT_KEY_MAIN_MENU_SELECT_MAP', u'Map'), [(m, i, i == defaultMap) for i, m in enumerate(maps)]),
		('MenuSize', _t('TXT_KEY_MAIN_MENU_SELECT_WORLD_SIZE', u'World size'),
			_infos(gc.getNumWorldInfos(), gc.getWorldInfo, _define('', 'WORLDSIZE_STANDARD', 0))),
		('MenuClimate', _t('TXT_KEY_MAIN_MENU_SELECT_CLIMATE', u'Climate'),
			_infos(gc.getNumClimateInfos(), gc.getClimateInfo, _define('STANDARD_CLIMATE', 'CLIMATE_TEMPERATE', 0))),
		('MenuSea', _t('TXT_KEY_MAIN_MENU_SELECT_SEALEVEL', u'Sea level'),
			_infos(gc.getNumSeaLevelInfos(), gc.getSeaLevelInfo, _define('STANDARD_SEALEVEL', 'SEALEVEL_MEDIUM', 0))),
		('MenuEra', _t('TXT_KEY_PEDIA_CATEGORY_ERA', u'Era'),
			_infos(gc.getNumEraInfos(), gc.getEraInfo, _define('STANDARD_ERA', 'ERA_ANCIENT', 0))),
		('MenuSpeed', _t('TXT_KEY_MAIN_MENU_SELECT_GAME_SPEED', u'Game speed'),
			_infos(gc.getNumGameSpeedInfos(), gc.getGameSpeedInfo, _define('STANDARD_GAMESPEED', 'GAMESPEED_NORMAL', 0))),
		('MenuHandicap', _t('TXT_KEY_MAIN_MENU_SELECT_DIFFICULTY', u'Difficulty'),
			_infos(gc.getNumHandicapInfos(), gc.getHandicapInfo, _define('STANDARD_HANDICAP', 'HANDICAP_NOBLE', 0))),
	]
	picked = _state['picked']
	ry = y + 60
	for name, label, items in rows:
		screen.setLabel(name + 'Label', 'Background', u'<font=2>' + label + u'</font>', 1 << 0, x + 30, ry + 4, 0,
			_cpe.FontTypes.GAME_FONT, _cpe.WidgetTypes.WIDGET_GENERAL, -1, -1)
		screen.addDropDownBoxGFC(name, x + w - 340, ry, 310, _cpe.WidgetTypes.WIDGET_GENERAL, -1, -1, _cpe.FontTypes.GAME_FONT)
		keep = picked.get(name, -1)
		for k, (text, data, default) in enumerate(items):
			screen.addPullDownString(name, text, k, data, (k == keep) if keep >= 0 else default)
		ry += 50
	if addOns:
		_label(screen, 'MenuAddOnsLabel', _own(u'Add-ons', u'Modules'), x + 30, ry + 4)
		_label(screen, 'MenuAddOnsOn', _shortened(addOns, 300), x + w - 332, ry + 4)
	if _state['message']:
		_label(screen, 'MenuNewMessage', u'<color=255,96,96>' + _state['message'] + u'</color>', W / 2, y + h - 100, 2, 1 << 2)
	_button(screen, 'MenuLaunch', _t('TXT_KEY_MAIN_MENU_LAUNCH', u'Launch!'), x + w - 230, y + h - 64, 200)
	_button(screen, 'MenuBack', _t('TXT_KEY_MAIN_MENU_GO_BACK', u'Go Back'), x + 30, y + h - 64, 200)


def _typeOf(name):
	return _gc().getInfoTypeForString(name) if name and name != 'NONE' else -1


def _placeOf(path, folder):
	"""The page that opens a mod's menu on its scenario at path: which of its files, as a letter (the starter lets only letters
	through). folder: as show() was given it, None for the loaded mod's."""
	names = sorted([p for f, p in map(_scenarioFile, _state['scenarios']) if f == folder and os.path.dirname(p) == os.path.dirname(path)], key=lambda p: p.lower())
	return 'scenarioat' + chr(ord('a') + min(names.index(path), 25))


def _scenarioFile(line):
	"""(the folder of a mod that is not loaded, or None, the path)."""
	folder, tab, path = line.rpartition('\t')
	return tab and folder or None, path


def _readScenario(line):
	"""What a WorldBuilder save says of itself, from its beginning only (the map after it is most of the file): None for one that is a mod
	and no scenario ("Random=1": CvWBInterface.isRandomMap) or that cannot be read."""
	folder, path = _scenarioFile(line)
	game, players, forced, now = {}, [], [], None
	try:
		f = open(path, 'rb')
		try:
			for line in f:
				line = line.strip()
				if line == 'BeginPlot':
					break
				if line in ('BeginGame', 'BeginMap'):
					now = game
				elif line == 'BeginPlayer':
					now = {}
					players.append(now)
				elif line.startswith('End') or line.startswith('Begin'):
					now = None
				elif now is not None and '=' in line:
					key, value = line.split('=', 1)
					if key == 'ForceControl':
						forced.append(value.strip())
					now.setdefault(key.strip(), value.strip())
		finally:
			f.close()
	except (IOError, OSError):
		return None
	if game.get('Random', '0') not in ('0', ''):
		return None
	mod = game.get('ModPath', '')
	if mod and not folder and '/mods/' not in path.replace('\\', '/').lower():
		return None # (in the first game's folder, but for a mod that is not loaded: American Revolution, Desert War, ...)
	def text(s):
		return s.startswith('TXT_KEY_') and _t(s, _u(s)) or s.decode('latin-1')
	gc = _gc()
	sides, named = [], False
	for p in players:
		civ, leader, handicap = [_typeOf(p.get(k)) for k in ('CivType', 'LeaderType', 'Handicap')]
		if civ < 0:
			if (p.get('CivType') or 'NONE') != 'NONE' and not folder:
				return None # (a civilization the loaded mod does not have)
			continue
		named = True
		if p.get('PlayableCiv', '0') != '1':
			continue
		who = text(p.get('LeaderName', '')) or leader >= 0 and gc.getLeaderHeadInfo(leader).getDescription() or u''
		land = text(p.get('CivDesc', '')) or gc.getCivilizationInfo(civ).getDescription()
		sides.append((who and u'%s - %s' % (who, land) or land, p['CivType'], handicap, civ, leader))
	# (the first game's own with "(Civ4)" after them; the map's size, then what it is about; the level and the speed open unless the
	# file forces them: all seen in the original, Windows 11, 2026-12-28)
	name, kind = os.path.splitext(os.path.basename(path))
	first, size = kind.lower() == '.civ4worldbuildersave', _typeOf(game.get('world size'))
	about = [size >= 0 and _cpe.CyTranslator().getText('TXT_KEY_WB_SIZE_TAG', (gc.getWorldInfo(size).getDescription(),)) or u'', text(game.get('Description', ''))]
	if folder: # (its sides are known once the mod is loaded)
		sides, named = [], False
	return {'path': path, 'folder': folder, 'name': _u(name) + (first and u' (Civ4)' or u''), 'first': first, 'about': u'\n'.join([a for a in about if a]),
		'sides': sides, 'named': named, 'mod': mod, 'speed': _typeOf(game.get('Speed')), 'forced': forced}


def _scenarios():
	if _state['scenarioList'] is None:
		# (the first game's test maps, a_AnimationTest, AllGrass_Tiny_41x41, ..., which not every copy of it has: left out, our choice.
		# Beyond the Sword's own, a_CivSpecificUnits, is in the original's list)
		found = [_readScenario(p) for p in _state['scenarios'] if not (p.lower().endswith('.civ4worldbuildersave') and os.path.basename(p).startswith(('a_', 'AllGrass_')))]
		found = [s for s in found if s and (s['sides'] or not s['named'])]
		# (a mod with scenarios of its own shows only them, as in the original with Charlemagne loaded; else the first game's, Beyond
		# the Sword's, then the mods', in the original's order)
		_state['scenarioList'] = sorted([s for s in found if s['mod'] and not s['folder']] or found, key=lambda s: (not s['first'], (s['folder'] or '').lower(), s['name'].lower()))
	return _state['scenarioList']


def _aboutSide(civ, leader):
	"""A leader's traits, and the units and buildings only that civilization has, as the original's page says them."""
	texts = _cpe.CyGameTextMgr()
	lines = [texts.parseLeaderTraits(leader, civ, True, False), texts.parseCivInfos(civ, True)]
	return re.sub(u'<[^>]*>', u'', u'\n'.join([line.strip() for line in lines]))


def _scenarioPage(screen, W, H):
	"""The scenarios of the game and the loaded mod, what the one chosen is about, whom to play and how hard. The original has the same
	on four pages (Select a Map, Select a Civilization, Your Details, Game Snapshot: Windows 11, 2026-12-28), without the names to type."""
	if _state['restart']: # (alone: a list's scroll bar is drawn over any panel)
		_restartQuestion(screen, W, H, _scenarios()[_state['scenario']])
		return
	w, h = min(860, W - 24), min(580, H - 100)
	x, y = (W - w) / 2, (H - h) / 2
	screen.addOwnPanel('MenuScenarioPanel', u'', u'', True, False, x, y, w, h, _cpe.PanelStyles.PANEL_STYLE_MAIN)
	screen.setLabel('MenuScenarioHeader', 'Background', u'<font=3b>' + _t('TXT_KEY_MAIN_MENU_SELECT_A_MAP', u'Select a Map') + u'</font>',
		1 << 2, W / 2, y + 18, 0, _cpe.FontTypes.TITLE_FONT, _cpe.WidgetTypes.WIDGET_GENERAL, -1, -1)
	listed, left = _scenarios(), 270
	screen.addTableControlGFC('MenuScenarioList', 1, x + 24, y + 56, left, h - 140, False, True, 24, 24, _cpe.TableStyles.TABLE_STYLE_STANDARD)
	screen.setTableColumnHeader('MenuScenarioList', 0, u'', left)
	for s in listed:
		row = screen.appendTableRow('MenuScenarioList')
		screen.setTableText('MenuScenarioList', 0, row, s['name'], '', _cpe.WidgetTypes.WIDGET_GENERAL, -1, -1, 1 << 0)
	_button(screen, 'MenuBack', _t('TXT_KEY_MAIN_MENU_GO_BACK', u'Go Back'), x + 30, y + h - 64, 200)
	if _more() and _more()[0]:
		_button(screen, 'MenuMore', _own(u'More from your game', u'Encore de ton jeu'), x + w / 2 - 130, y + h - 64, 260)
	if not listed:
		return
	gc, s, side = _gc(), listed[_state['scenario']], _state['side']
	screen.selectRow('MenuScenarioList', _state['scenario'], True)
	rx, rw = x + left + 48, w - left - 72
	if s['folder']:
		# (its mod first: the original asks after the choice of the map, starts again and goes on with the sides)
		screen.addMultilineText('MenuScenarioAbout', u'<font=2>' + s['about'] + u'</font>', rx, y + 56, rw, h - 140, _cpe.WidgetTypes.WIDGET_GENERAL, -1, -1, 1 << 0)
		_button(screen, 'MenuScenarioMod', _t('TXT_KEY_MAIN_MENU_OK', u'OK'), x + w - 230, y + h - 64, 200)
		return
	screen.addMultilineText('MenuScenarioAbout', u'<font=2>' + s['about'] + u'</font>', rx, y + 56, rw, h - 400, _cpe.WidgetTypes.WIDGET_GENERAL, -1, -1, 1 << 0)
	_label(screen, 'MenuSideLabel', _t('TXT_KEY_MAIN_MENU_SELECT_A_CIV', u'Select a Civilization'), rx, y + h - 334)
	level, about = -1, None
	if s['sides']:
		sides = [name for name, civ, handicap, c, l in s['sides']]
		level, about = s['sides'][side][2], s['sides'][side][3:]
	else: # (a map without players of its own, as Europe: those of a new game)
		sides = [_t('TXT_KEY_MAIN_MENU_RANDOM', u'Random')] + [u'%s - %s' % (n, gc.getCivilizationInfo(civ).getDescription()) for n, c, l, civ in _leaders()]
		if side > 0:
			about = _leaders()[side - 1][3], _leaders()[side - 1][2]
	_pullDown(screen, 'MenuSide', rx, y + h - 308, rw, [(name, i) for i, name in enumerate(sides)], side)
	if about and about[1] >= 0:
		screen.addDDSGFC('MenuSideLeader', gc.getLeaderHeadInfo(about[1]).getButton(), rx + 2, y + h - 264, 64, 64)
		screen.addMultilineText('MenuSideAbout', u'<font=2>' + _aboutSide(*about) + u'</font>', rx + 76, y + h - 268, rw - 76, 114, _cpe.WidgetTypes.WIDGET_GENERAL, -1, -1, 1 << 0)
	half, standard = (rw - 16) / 2, _define('STANDARD_HANDICAP', 'HANDICAP_NOBLE', 0)
	for i, (name, title, fallback, force, count, info, now) in enumerate((
			('MenuScenarioLevel', 'TXT_KEY_MAIN_MENU_SELECT_DIFFICULTY_TITLE', u'DIFFICULTY', 'FORCECONTROL_HANDICAP', gc.getNumHandicapInfos(), gc.getHandicapInfo,
				[k for k in (_state['level'], level, standard) if k >= 0][0]),
			('MenuScenarioSpeed', 'TXT_KEY_MAIN_MENU_SELECT_GAME_SPEED_TITLE', u'GAME SPEED', 'FORCECONTROL_SPEED', gc.getNumGameSpeedInfos(), gc.getGameSpeedInfo,
				[k for k in (_state['speed'], s['speed'], _define('STANDARD_GAMESPEED', 'GAMESPEED_NORMAL', 0)) if k >= 0][0]))):
		_label(screen, name + 'Label', _t(title, fallback), rx + i * (half + 16), y + h - 146)
		# (one the file forces is the only one there: greyed in the original)
		_state['offered'][name] = _pullDown(screen, name, rx + i * (half + 16), y + h - 120, half,
			[(text, k) for text, k, default in _infos(count, info, 0) if force not in s['forced'] or k == now], now)
	_button(screen, 'MenuScenarioGo', _t('TXT_KEY_MAIN_MENU_LAUNCH', u'Launch!'), x + w - 230, y + h - 64, 200)


def _restartQuestion(screen, W, H, s):
	"""The original's question, in its words and its place, the window's middle."""
	text = _cpe.CyTranslator().getText('TXT_KEY_MAIN_MENU_MOD_RESTART', (_u(s['folder']),))
	if '32' in dict(_state['mods']).get(s['folder'], '') and not _hasStarter(): # (as Load a Mod says it; the starter asks in a window of its own)
		text += u'\n\n%s has only the original\'s 32-bit game core: it plays on the game\'s own core and may not work.' % _modName(s['folder'])
	w, h = min(560, W - 40), u'\n\n' in text and 210 or 150
	x, y = (W - w) / 2, (H - h) / 2
	screen.addOwnPanel('MenuRestartPanel', u'', u'', True, False, x, y, w, h, _cpe.PanelStyles.PANEL_STYLE_MAIN)
	screen.addMultilineText('MenuRestartText', u'<font=3>' + text + u'</font>', x + 20, y + 24, w - 40, h - 90, _cpe.WidgetTypes.WIDGET_GENERAL, -1, -1, 1 << 0)
	_button(screen, 'MenuRestartYes', _t('TXT_KEY_MAIN_MENU_OK', u'OK'), x + w / 2 - 170, y + h - 58, 160)
	_button(screen, 'MenuRestartNo', _t('TXT_KEY_POPUP_CANCEL', u'Cancel'), x + w / 2 + 10, y + h - 58, 160)


def _chosen(name):
	"""The level or speed chosen on the scenario page."""
	return _state['offered'][name][max(_screen().getSelectedPullDownID(name), 0)][1]


def _launchScenario():
	gc, s, side = _gc(), _scenarios()[_state['scenario']], _state['side']
	level = gc.getHandicapInfo(_chosen('MenuScenarioLevel')).getType()
	settings = {'map': s['path'], 'seed': int(time.time() * 1000) & 0x7fffffff, 'host': 0, 'addOns': [], 'handicap': level, 'scenarioHandicap': level,
		'scenarioSpeed': gc.getGameSpeedInfo(_chosen('MenuScenarioSpeed')).getType()}
	if s['sides']:
		settings['civ'] = s['sides'][side][1]
	elif side > 0: # (0: random)
		n, c, l, civ = _leaders()[side - 1]
		settings['civ'], settings['leader'] = gc.getCivilizationInfo(civ).getType(), gc.getLeaderHeadInfo(l).getType()
	_state['choice'] = ('new', settings)


def _saves():
	out = []
	for folder, label in _state['folders']:
		try:
			names = os.listdir(folder)
		except OSError:
			continue
		for n in names:
			if n.lower().endswith('.civbeyondswordsave'):
				p = os.path.join(folder, n)
				try:
					out.append((p, n[:-len('.CivBeyondSwordSave')], label, os.path.getmtime(p)))
				except OSError:
					pass
	out.sort(key=lambda s: -s[3])
	return out


def _loadPage(screen, W, H):
	w, h = 760, min(640, H - 120)
	x, y = (W - w) / 2, (H - h) / 2
	screen.addOwnPanel('MenuLoadPanel', u'', u'', True, False, x, y, w, h, _cpe.PanelStyles.PANEL_STYLE_MAIN)
	screen.setLabel('MenuLoadHeader', 'Background', u'<font=3b>' + _t('TXT_KEY_MAIN_MENU_LOAD_GAME_TITLE', u'Load Game') + u'</font>',
		1 << 2, W / 2, y + 18, 0, _cpe.FontTypes.TITLE_FONT, _cpe.WidgetTypes.WIDGET_GENERAL, -1, -1)
	_state['saves'] = _saves()
	screen.addTableControlGFC('MenuSaves', 3, x + 24, y + 56, w - 48, h - 140, True, True, 24, 24, _cpe.TableStyles.TABLE_STYLE_STANDARD)
	screen.setTableColumnHeader('MenuSaves', 0, _t('TXT_KEY_MAIN_MENU_LOADSAVE_FILE_NAME', u'Filename'), w - 48 - 160 - 190)
	screen.setTableColumnHeader('MenuSaves', 1, u'', 160)
	screen.setTableColumnHeader('MenuSaves', 2, _t('TXT_KEY_MAIN_MENU_LOADSAVE_MODIFIED', u'Modified'), 190)
	for path, name, label, modified in _state['saves']:
		row = screen.appendTableRow('MenuSaves')
		screen.setTableText('MenuSaves', 0, row, name, '', _cpe.WidgetTypes.WIDGET_GENERAL, -1, -1, 1 << 0)
		screen.setTableText('MenuSaves', 1, row, label, '', _cpe.WidgetTypes.WIDGET_GENERAL, -1, -1, 1 << 0)
		screen.setTableText('MenuSaves', 2, row, time.strftime('%Y-%m-%d %H:%M', time.localtime(modified)), '',
			_cpe.WidgetTypes.WIDGET_GENERAL, -1, -1, 1 << 0)
	if _state['saves']:
		screen.selectRow('MenuSaves', 0, True)
	if _state['message']:
		screen.setLabel('MenuMessage', 'Background', u'<color=255,96,96>' + _state['message'] + u'</color>', 1 << 2, W / 2, y + h - 100, 0,
			_cpe.FontTypes.GAME_FONT, _cpe.WidgetTypes.WIDGET_GENERAL, -1, -1)
	_button(screen, 'MenuLoadGo', _t('TXT_KEY_MAIN_MENU_LOAD_GAME', u'Load Game'), x + w - 230, y + h - 64, 200)
	_button(screen, 'MenuBack', _t('TXT_KEY_MAIN_MENU_GO_BACK', u'Go Back'), x + 30, y + h - 64, 200)
	if _saveFiles() is not None:
		_state['saveFiles'] = _saveFiles()
		_button(screen, 'MenuLoadFiles', _own(u'Files...', u'Fichiers...'), x + w / 2 - 80, y + h - 64, 160)


def _saveFiles(open=False):
	"""How many saves were put into the browser as files (and shows the page's list to do it); None where saves are files anyway."""
	import oc4host
	files = getattr(oc4host, 'save_files', None)
	return files and files(open)


# ---------------------------------------------------------------- BUG's add-ons (the browser version's)

def _addOns(on=None):
	"""BUG's add-ons the browser's page has (tools/wasm/mods.js): {'list': [...], 'on': {name: level}, 'mods': [the mods that take them], 'here':
	whether the loaded one does}, with these ticked from now on when they are given; None where there are none."""
	if not _mods():
		return None
	import json
	import oc4host
	said = oc4host.add_ons(on is not None and json.dumps(on) or '')
	said = said and json.loads(said)
	return said and said['list'] and said or None


def _addOnsPlayed():
	"""What a new game is played with, in words; u'' for none. They are played alone only, so what hosts a game does not show them."""
	addOns = not _state.get('host') and _addOns()
	return addOns and addOns['here'] and _addOnsText(addOns) or u''


def _inTongue(texts):
	"""One of an add-on's texts, which are in the order of the languages."""
	import oc4options
	i = oc4options.language()
	return texts[i < len(texts) and i or 0]


def _addOnLevel(addOns, a):
	"""An add-on's level: the one chosen, else its usual one; u'' for one without."""
	levels = [level for level, name in a.get('levels') or ()]
	chosen = addOns['on'].get(a['name'])
	return levels and (chosen in levels and chosen or a['level']) or u''


def _addOnsText(addOns):
	names = []
	for a in addOns['list']:
		if a['name'] in addOns['on']:
			level = dict([(l, _inTongue(n)) for l, n in a.get('levels') or ()]).get(_addOnLevel(addOns, a))
			names.append(level and u'%s (%s)' % (a['name'], level) or a['name'])
	return u', '.join(names)


def _shortened(text, width):
	"""What of a button's text there is room for."""
	font = int(_cpe.FontTypes.GAME_FONT)
	if oc4screens._textWidth(text, font) <= width:
		return text
	while text and oc4screens._textWidth(text.rstrip() + u'\u2026', font) > width:
		text = text[:-1]
	return text.rstrip() + u'\u2026'


def _chosenAddOns():
	"""For the new game's settings: those ticked, 'name=level'."""
	addOns = not _state.get('host') and _addOns()
	return addOns and addOns['here'] and [(u'%s=%s' % (a['name'], _addOnLevel(addOns, a))).encode('utf-8') for a in addOns['list'] if a['name'] in addOns['on']] or []


def _addOnsBlock(screen, addOns, x, y, w):
	"""BUG's add-ons, in the details of a mod that takes them: each with a tick and its level, several at once. They are the same for
	every mod that takes them (BUG and BUG + BULL), so the note under them names those."""
	# (a row is 66 high, 104 with room for its level's pull-down: so a tick alone leaves no empty room)
	tops = [0]
	for a in addOns['list']:
		tops.append(tops[-1] + (104 if a.get('levels') else 66))
	screen.addOwnPanel('MenuAddOnsPanel', u'', u'', True, False, x, y, w, 78 + tops[-1], _cpe.PanelStyles.PANEL_STYLE_MAIN)
	screen._s.get('MenuAddOnsPanel').pstyle = '__mainStart'
	_label(screen, 'MenuAddOnsHeader', u'<font=3b>' + _own(u'Add-ons for BUG', u'Modules pour BUG') + u'</font> <color=203,212,236>' +
		_own(u'Tick as many as you like.', u'Coche tous ceux que tu veux.') + u'</color>', x + 18, y + 10, 2)
	for i, a in enumerate(addOns['list']):
		ry, on = y + 42 + tops[i], a['name'] in addOns['on']
		screen.addCheckBoxGFC('MenuAddOn%d' % i, '', '', x + 18, ry, 20, 20, _cpe.WidgetTypes.WIDGET_GENERAL, -1, -1, _cpe.ButtonStyles.BUTTON_STYLE_LABEL)
		screen.setStyle('MenuAddOn%d' % i, '__setupCheck')
		screen.setState('MenuAddOn%d' % i, on)
		_label(screen, 'MenuAddOnName%d' % i, u'%s <color=203,212,236>(%s)</color>' % (a['name'], a['by']), x + 48, ry + 1, '2b')
		screen.setLabelFor('MenuAddOnName%d' % i, 'MenuAddOn%d' % i)
		screen.addMultilineText('MenuAddOnAbout%d' % i, u'<font=2>' + _inTongue(a['about']) + u'</font>', x + 44, ry + 24, w - 64, 40, _cpe.WidgetTypes.WIDGET_GENERAL, -1, -1, 1 << 0)
		if a.get('levels') and on:
			# (room for a longer level, such as one that asks when the game starts)
			_pullDown(screen, 'MenuAddOnLevel%d' % i, x + 48, ry + 62, min(280, w - 70), [(_inTongue(name), level) for level, name in a['levels']], _addOnLevel(addOns, a))
	_label(screen, 'MenuAddOnsNote', u'<color=203,212,236>' + _own(u'Played with %s, in games you play alone.', u'Avec %s, dans les parties en solo.') % _own(u' or ', u' ou ').join(addOns['mods']) + u'</color>',
		x + 18, y + 48 + tops[-1], 2)


def _addOnsInput(notify, function, id):
	addOns = _addOns()
	if not addOns or not 0 <= id < len(addOns['list']):
		return 0
	a, on = addOns['list'][id], dict(addOns['on'])
	if notify == 0 and function == 'MenuAddOn':
		if a['name'] in on:
			del on[a['name']]
		else:
			on[a['name']] = _addOnLevel(addOns, a)
	elif notify == 11 and function == 'MenuAddOnLevel':
		k = _screen().getSelectedPullDownID('MenuAddOnLevel%d' % id)
		if not 0 <= k < len(a['levels']):
			return 0
		on[a['name']] = a['levels'][k][0]
	else:
		return 0
	_addOns(on)
	_draw()
	return 1


# ---------------------------------------------------------------- Blue Marble (the browser version's: elsewhere the pack is installed, and its parts are in the options only)

def _artPack(word=''):
	"""How it stands with the art pack the page can fetch (tools/wasm/mods.js), after the word said; None without one."""
	import os
	if not os.environ.get('OC4_ART'):
		return None
	import json
	import oc4host
	said = oc4host.art_pack(word)
	return said and json.loads(said) or None


def _artPage(screen, W, H):
	import oc4options
	pack, on = _state['artShown'], oc4options.artOn()
	pack = _state['artShown'] = _artPack()
	parts = oc4options.ART_PARTS
	w, h = 700, 236 + 28 * len(parts)
	x, y = (W - w) / 2, (H - h) / 2
	screen.addOwnPanel('MenuArtPanel', u'', u'', True, False, x, y, w, h, _cpe.PanelStyles.PANEL_STYLE_MAIN)
	screen.setLabel('MenuArtHeader', 'Background', u'<font=3b>Blue Marble</font>', 1 << 2, W / 2, y + 18, 0, _cpe.FontTypes.TITLE_FONT, _cpe.WidgetTypes.WIDGET_GENERAL, -1, -1)
	_label(screen, 'MenuArtAbout', _own(u'The world as it looks from space, by Kai Fiebach (ColdFever).', u"Le monde vu de l'espace, par Kai Fiebach (ColdFever)."), W / 2, y + 52, 2, 1 << 2)
	_label(screen, 'MenuArtNasa', _own(u"Its ground is made from NASA's Blue Marble pictures of the Earth.", u'Son sol est fait des images Blue Marble de la Terre, par la NASA.'), W / 2, y + 72, 2, 1 << 2)
	for i, (key, title, help) in enumerate(parts):
		ry = y + 108 + 28 * i
		screen.addCheckBoxGFC('MenuArtPart%d' % i, '', '', x + 40, ry, 20, 20, _cpe.WidgetTypes.WIDGET_GENERAL, -1, -1, _cpe.ButtonStyles.BUTTON_STYLE_LABEL)
		screen.setStyle('MenuArtPart%d' % i, '__setupCheck')
		screen.setState('MenuArtPart%d' % i, key in on)
		_label(screen, 'MenuArtText%d' % i, title, x + 70, ry + 2, 2, 1 << 0, help)
		screen.setLabelFor('MenuArtText%d' % i, 'MenuArtPart%d' % i)
	megabytes = pack['size'] / 1000000
	if pack['loading'] is not None:
		line = _own(u'Fetching the pictures: %d of %d MB', u'Chargement des images : %d sur %d Mo') % (megabytes * pack['loading'], megabytes)
	elif pack['trouble']:
		line = u'<color=255,96,96>%s</color>' % (_own(u'The pictures could not be fetched: %s', u'Les images ne sont pas arriv\xe9es : %s') % pack['trouble'])
	elif _state['artAsk']:
		line = _own(u'The pictures are fetched once, %d MB. Fetch them now?', u'Les images sont charg\xe9es une fois, %d Mo. Les charger maintenant ?') % megabytes
	elif pack['here']:
		line = _own(u'Changes show at once. In a game you find these in the options, Ctrl+O.', u'Les changements se voient aussit\xf4t. En jeu, ils sont dans les options, Ctrl+O.')
	else:
		line = _own(u'Turn a part on, and the pictures are fetched: %d MB.', u'Active une partie, et les images sont charg\xe9es : %d Mo.') % megabytes
	_label(screen, 'MenuArtLine', line, W / 2, y + h - 100, 2, 1 << 2)
	if _state['artAsk']:
		_button(screen, 'MenuArtNo', _own(u'Not Now', u'Pas maintenant'), x + 30, y + h - 64, 200)
		_button(screen, 'MenuArtFetch', _own(u'Fetch', u'Charger'), x + w - 230, y + h - 64, 200)
	elif pack['loading'] is None:
		_button(screen, 'MenuBack', _t('TXT_KEY_MAIN_MENU_GO_BACK', u'Go Back'), x + 30, y + h - 64, 200)
		_button(screen, 'MenuArtAll', on and _own(u'All Off', u'Tout d\xe9sactiver') or _own(u'All On', u'Tout activer'), x + w - 230, y + h - 64, 200)


def _artLook():
	"""The page again as the pictures come in."""
	now = _artPack()
	if now and now != _state['artShown']:
		_draw()


def _artInput(function, id):
	import oc4options
	parts, on = [p[0] for p in oc4options.ART_PARTS], oc4options.artOn()
	if _state['artShown']['loading'] is not None:
		return 1
	if function == 'MenuArtFetch':
		oc4options.setArt(_state['artAsk'])
		_state['artAsk'] = None
		_artPack('get')
	elif function == 'MenuArtNo':
		_state['artAsk'] = None
	elif function in ('MenuArtPart', 'MenuArtAll'):
		if function == 'MenuArtAll':
			on = not on and parts or []
		else:
			on = [p for i, p in enumerate(parts) if (p in on) != (i == id)]
		if on and not _state['artShown']['here']:
			_state['artAsk'] = on
		else:
			oc4options.setArt(on)
			_artPack(on and 'on' or 'off')
	else:
		return 0
	_draw()
	return 1


# ---------------------------------------------------------------- the custom game page
#
# The original's Single Player -> Custom Game: the player slots (Human, AI or Closed, each
# with its civilization, leader and team), the world, the map script's own options, the
# victory conditions and the game options. Its choices stay in _state['custom'] (by type
# name, so another mod's are kept as far as they apply) and in customgame.json beside
# openciv4's profile, so the next game starts from them.

def _customFile():
	try:
		import oc4host
		path = oc4host.profile_path()
	except Exception:
		return ''
	return os.path.join(os.path.dirname(path), 'customgame.json') if path else ''


def _readCustomFile():
	path = _customFile()
	if not path:
		return None
	try:
		import json
		f = open(path, 'rb')
		try:
			data = json.loads(f.read())
		finally:
			f.close()
		return data if isinstance(data, dict) else None
	except Exception:
		return None


def _writeCustomFile(c):
	path = _customFile()
	if not path:
		return
	try:
		import json
		data = dict(c)
		# (not how many play: each game starts from the world size's own count)
		data.pop('touched', None)
		data['slots'] = [dict([(k, v) for k, v in slot.items() if k != 'status']) for slot in c['slots']]
		data['mapOptions'] = dict([(m, dict([(str(k), v) for k, v in o.items()])) for m, o in c['mapOptions'].items()])
		f = open(path, 'wb')
		try:
			f.write(json.dumps(data, sort_keys=True, indent=1))
		finally:
			f.close()
	except Exception:
		pass


def _type(count, get, name, fallback):
	"""The index of the info of that type name, else fallback."""
	for i in range(count):
		if get(i).getType() == name:
			return i
	return fallback


def _mapModule(name):
	try:
		return __import__(str(name))
	except Exception:
		return None


def _mapCall(module, fn, args, default):
	f = getattr(module, fn, None) if module is not None else None
	if f is None:
		return default
	try:
		return f(args) if args is not None else f()
	except Exception:
		return default


def _mapOptions(name):
	"""The map script's options, its hidden ones too (only Play Now hides them): (option, its
	name, [(value, text)], default, random)."""
	module = _mapModule(name)
	count = _mapCall(module, 'getNumCustomMapOptions', None, 0) or 0
	out = []
	for i in range(count):
		values = _mapCall(module, 'getNumCustomMapOptionValues', (i,), 0) or 0
		out.append((i, _u(_mapCall(module, 'getCustomMapOptionName', (i,), u'%d' % (i + 1))),
			[(v, _u(_mapCall(module, 'getCustomMapOptionDescAt', (i, v), u'%d' % (v + 1)))) for v in range(values)],
			_mapCall(module, 'getCustomMapOptionDefault', (i,), 0) or 0,
			bool(_mapCall(module, 'isRandomCustomMapOption', (i,), False))))
	return out, bool(_mapCall(module, 'isClimateMap', None, True)), bool(_mapCall(module, 'isSeaLevelMap', None, True))


def _gameOptions():
	gc = _gc()
	out = []
	for i in range(gc.getNumGameOptionInfos()):
		info = gc.getGameOptionInfo(i)
		visible = getattr(info, 'getVisible', None)
		if visible is None or visible():
			out.append(i)
	return out


def _worldRows():
	"""The world's pull downs: (key, label, count, get, default type)."""
	gc = _gc()
	return [
		('size', _t('TXT_KEY_MAIN_MENU_SELECT_WORLD_SIZE', u'World size'), gc.getNumWorldInfos(), gc.getWorldInfo, 'WORLDSIZE_STANDARD'),
		('climate', _t('TXT_KEY_MAIN_MENU_SELECT_CLIMATE', u'Climate'), gc.getNumClimateInfos(), gc.getClimateInfo, 'CLIMATE_TEMPERATE'),
		('sea', _t('TXT_KEY_MAIN_MENU_SELECT_SEALEVEL', u'Sea level'), gc.getNumSeaLevelInfos(), gc.getSeaLevelInfo, 'SEALEVEL_MEDIUM'),
		('era', _t('TXT_KEY_PEDIA_CATEGORY_ERA', u'Era'), gc.getNumEraInfos(), gc.getEraInfo, 'ERA_ANCIENT'),
		('speed', _t('TXT_KEY_MAIN_MENU_SELECT_GAME_SPEED', u'Game speed'), gc.getNumGameSpeedInfos(), gc.getGameSpeedInfo, 'GAMESPEED_NORMAL'),
		('handicap', _t('TXT_KEY_MAIN_MENU_SELECT_DIFFICULTY', u'Difficulty'), gc.getNumHandicapInfos(), gc.getHandicapInfo, 'HANDICAP_NOBLE'),
	]


def _defaultPlayers(sizeType):
	gc = _gc()
	i = _type(gc.getNumWorldInfos(), gc.getWorldInfo, sizeType, -1)
	return gc.getWorldInfo(i).getDefaultPlayers() if i >= 0 else 7


def _openSlots(c, n):
	"""The first n slots open (the human's and n - 1 AIs), the others closed."""
	for p, slot in enumerate(c['slots']):
		if p > 0:
			slot['status'] = 'ai' if p < n else 'closed'


def _mods():
	"""(label, folder as saves have it) of the browser page's own mods, the game without one first; none in every other version."""
	import os
	lines = [_u(l).split(u'\t') for l in os.environ.get('OC4_MODS', '').split('\n') if l]
	return lines and [(_own(u'None', u'Aucun'), u'')] + [(l[1], u'Mods\\%s\\' % l[0]) for l in lines]


def _loadedMod():
	"""The one of them that is loaded ('' none)."""
	import os
	name = _u(os.environ.get('OC4_MOD', ''))
	return name and u'Mods\\%s\\' % name


def _loadedModName():
	return _loadedMod() and dict([(m, n) for n, m in _mods()]).get(_loadedMod(), u'') or u''


def _customDefaults():
	gc = _gc()
	maps = _state['maps']
	names = [m.lower() for m in maps]
	c = {
		'map': maps[names.index('continents')] if 'continents' in names else (maps[0] if maps else u''),
		'mapOptions': {},
		'victories': [gc.getVictoryInfo(i).getType() for i in range(gc.getNumVictoryInfos())],
		'options': [gc.getGameOptionInfo(i).getType() for i in range(gc.getNumGameOptionInfos()) if gc.getGameOptionInfo(i).getDefault()],
		'slots': [{'status': p == 0 and 'human' or 'ai', 'civ': '', 'leader': '', 'team': p} for p in range(gc.getMAX_CIV_PLAYERS())],
		'touched': False,
		'startPoints': 600,
	}
	for key, label, count, get, default in _worldRows():
		c[key] = default
	_openSlots(c, _defaultPlayers(c['size']))
	saved = _readCustomFile()
	if saved:
		# (what the last game was set up with, as far as this game's XML has it)
		if saved.get('map', u'').lower() in names:
			c['map'] = maps[names.index(saved['map'].lower())]
		for key, label, count, get, default in _worldRows():
			if _type(count, get, saved.get(key), -1) >= 0:
				c[key] = saved[key]
		for key, count, get in (('victories', gc.getNumVictoryInfos(), gc.getVictoryInfo),
				('options', gc.getNumGameOptionInfos(), gc.getGameOptionInfo)):
			if isinstance(saved.get(key), list):
				c[key] = [v for v in saved[key] if _type(count, get, v, -1) >= 0]
		if isinstance(saved.get('mapOptions'), dict):
			for m, o in saved['mapOptions'].items():
				try:
					c['mapOptions'][m] = dict([(int(k), int(v)) for k, v in o.items()])
				except (ValueError, AttributeError, TypeError):
					pass
		slots = saved.get('slots')
		if isinstance(slots, list) and len(slots) == len(c['slots']):
			for p, s in enumerate(slots):
				if not isinstance(s, dict):
					continue
				slot = c['slots'][p]
				if _type(gc.getNumCivilizationInfos(), gc.getCivilizationInfo, s.get('civ'), -1) >= 0:
					slot['civ'] = s['civ']
				if _type(gc.getNumLeaderHeadInfos(), gc.getLeaderHeadInfo, s.get('leader'), -1) >= 0:
					slot['leader'] = s['leader']
				if isinstance(s.get('team'), int) and 0 <= s['team'] < len(c['slots']):
					slot['team'] = s['team']
		if isinstance(saved.get('startPoints'), int) and saved['startPoints'] >= 0:
			c['startPoints'] = saved['startPoints']
	return c


def _custom():
	if _state.get('custom') is None:
		_state['custom'] = _customDefaults()
	return _state['custom']


def _listed(key, make):
	"""The list made once (the game's XML does not change while the menu is up): a mod with
	100+ civilizations would otherwise go through them all for every row at every redraw."""
	lists = _state['lists']
	if key not in lists:
		lists[key] = make()
	return lists[key]


def _civs(human):
	"""(name, type) of the civilizations a slot can play, by name."""
	return _listed(('civs', human), lambda: _makeCivs(human))


def _makeCivs(human):
	gc = _gc()
	out = []
	for i in range(gc.getNumCivilizationInfos()):
		civ = gc.getCivilizationInfo(i)
		if (civ.isPlayable() if human else civ.isAIPlayable()) and i != gc.getDefineINT('BARBARIAN_CIVILIZATION'):
			out.append((civ.getShortDescription(0), civ.getType()))
	out.sort()
	return out


def _civLeaders(civType, anyCiv):
	"""(name, type) of the leaders a civilization can have (all with Lead from any civ), by name."""
	return _listed(('civLeaders', civType, anyCiv), lambda: _makeCivLeaders(civType, anyCiv))


def _makeCivLeaders(civType, anyCiv):
	gc = _gc()
	civ = _type(gc.getNumCivilizationInfos(), gc.getCivilizationInfo, civType, -1)
	barbarian = gc.getDefineINT('BARBARIAN_LEADER')
	out = []
	for l in range(gc.getNumLeaderHeadInfos()):
		if l == barbarian:
			continue
		if anyCiv or (civ >= 0 and gc.getCivilizationInfo(civ).isLeaders(l)):
			out.append((gc.getLeaderHeadInfo(l).getDescription(), gc.getLeaderHeadInfo(l).getType()))
	out.sort()
	return out


def _leadersOf(civTypes):
	"""(name, type) of the leaders of those civilizations, by name."""
	return _listed(('leadersOf', tuple(civTypes)), lambda: _makeLeadersOf(civTypes))


def _makeLeadersOf(civTypes):
	gc = _gc()
	civs = [_type(gc.getNumCivilizationInfos(), gc.getCivilizationInfo, t, -1) for t in civTypes]
	out = []
	for l in range(gc.getNumLeaderHeadInfos()):
		if [c for c in civs if c >= 0 and gc.getCivilizationInfo(c).isLeaders(l)]:
			out.append((gc.getLeaderHeadInfo(l).getDescription(), gc.getLeaderHeadInfo(l).getType()))
	out.sort()
	return out


def _civOfLeader(leaderType, civTypes):
	"""The first of those civilizations the leader leads, or ''."""
	gc = _gc()
	l = _type(gc.getNumLeaderHeadInfos(), gc.getLeaderHeadInfo, leaderType, -1)
	for t in civTypes:
		c = _type(gc.getNumCivilizationInfos(), gc.getCivilizationInfo, t, -1)
		if l >= 0 and c >= 0 and gc.getCivilizationInfo(c).isLeaders(l):
			return t
	return ''


def _leadAnyCiv(c):
	return 'GAMEOPTION_LEAD_ANY_CIV' in c['options']


def _pullDown(screen, name, x, y, w, items, selected):
	"""items: (text, data); the one whose data is selected shown (else the first)."""
	screen.addDropDownBoxGFC(name, x, y, w, _cpe.WidgetTypes.WIDGET_GENERAL, -1, -1, _cpe.FontTypes.GAME_FONT)
	for k, (text, data) in enumerate(items):
		screen.addPullDownString(name, text, k, k, data == selected)
	return items


def _label(screen, name, text, x, y, font=2, flags=1 << 0, help=None):
	text = u'<font=%s>%s</font>' % (font, text)
	if help:
		screen.setHelpLabel(name, 'Background', text, flags, x, y, 0, _cpe.FontTypes.GAME_FONT, help)
	else:
		screen.setLabel(name, 'Background', text, flags, x, y, 0, _cpe.FontTypes.GAME_FONT, _cpe.WidgetTypes.WIDGET_GENERAL, -1, -1)


def _setupPanel(screen, name, style, x, y, w, h, scroll=False):
	screen.addPanel(name, u'', u'', True, scroll, x, y, w, h, _cpe.PanelStyles.PANEL_STYLE_EMPTY)
	screen.setStyle(name, style)
	screen.setHitTest(name, _cpe.HitTestTypes.HITTEST_NOHIT)
	if scroll:
		screen._s.get(name).offset = _state.get('customOffsets', {}).get(name, 0)


def _setupParent(screen, name, panel):
	# The stock dropdown and button constructors place widgets at the screen's origin.
	# Give them local coordinates in the scroll panel so the children clip and move as one.
	w = screen._s.get(name)
	screen._s.order.remove(name)
	screen._s.get(panel).children.append(name)
	w.parent, w.mode = panel, 'rel'


def _setupField(screen, panel, name, x, y, width, choices, selected, items):
	_pullDown(screen, name, x, y, width, choices, selected)
	screen._s.get(name).h = 24  # (its rows are made for it: the theme's is 31)
	_setupParent(screen, name, panel)
	screen.setStyle(name, '__setupField')
	items[name] = [data for text, data in choices]


def _setupLabel(screen, panel, name, text, x, y, font=2):
	screen.setLabelAt(name, panel, u'<font=%s>%s</font>' % (font, text), 1 << 0, x, y, 0,
		_cpe.FontTypes.GAME_FONT, _cpe.WidgetTypes.WIDGET_GENERAL, -1, -1)


def _setupSection(screen, name, title, x, y, w, h):
	_setupPanel(screen, name + 'Frame', '__setupPanel', x, y, w, h)
	_label(screen, name + 'Title', u'<color=229,207,161>%s</color>' % title, x + 13, y + 10, '2b')
	_setupPanel(screen, name, 'PANEL_STYLE_EMPTY', x + 10, y + 34, w - 20, h - 42, True)


def _setupRoster(screen, x, y, w, h, c, shown, items, random):
	gc = _gc()
	_setupPanel(screen, 'CGRosterFrame', '__setupPanel', x, y, w, h)
	parts = (16, 12, 26, 29, 17)
	gap = 8
	inside = w - 36
	space = inside - 12 - gap * (len(parts) - 1)
	columns, widths = [], []
	for fraction in parts:
		columns.append(6 if not columns else columns[-1] + widths[-1] + gap)
		widths.append(space * fraction / 100)

	_setupPanel(screen, 'CGRosterHeader', '__setupBand', x + 1, y + 1, w - 2, 33)
	titles = (_t('TXT_KEY_MAIN_MENU_PLAYER', u'Player'), _t('TXT_KEY_PITBOSS_TEAM', u'Team'),
		_own(u'Civilization', u'Civilisation'), _t('TXT_KEY_PITBOSS_LEADER', u'Leader'), _t('TXT_KEY_PITBOSS_DIFFICULTY', u'Difficulty'))
	for i, (title, col) in enumerate(zip(titles, columns)):
		_label(screen, 'CGColumn%d' % i, u'<color=229,207,161>%s</color>' % title, x + 20 + col, y + 10, '2b')
	panel = 'CGRoster'
	_setupPanel(screen, panel, 'PANEL_STYLE_EMPTY', x + 10, y + 35, w - 20, h - 42, True)

	human, ai = _civs(True), _civs(False)
	anyCiv = _leadAnyCiv(c)
	teams = [(u'Team %d' % (t + 1), t) for t in range(len(c['slots']))]
	handicap = gc.getHandicapInfo(gc.getDefineINT('AI_HANDICAP')).getDescription()
	for p, slot in enumerate(c['slots'][:shown]):
		ry = p * 32
		row = 'CGRow%d' % p
		style = '__setupHuman' if p == 0 else '__setupBand' if p % 2 else '__setupStripe'
		_setupPanel(screen, row, style, 0, ry, inside, 31)
		_setupParent(screen, row, panel)
		if p == 0:
			# (an AI here, OpenCiv4's own: the player watches a game of AI players only, oc4watch)
			_setupField(screen, panel, 'CGStatus0', columns[0], ry + 4, widths[0],
				[(_t('TXT_KEY_MAIN_MENU_HUMAN', u'Human'), 'human'), (_t('TXT_KEY_MAIN_MENU_AI', u'AI'), 'ai')], slot['status'], items)
		else:
			_setupField(screen, panel, 'CGStatus%d' % p, columns[0], ry + 4, widths[0],
				[(_t('TXT_KEY_MAIN_MENU_AI', u'AI'), 'ai'), (_t('TXT_KEY_MAIN_MENU_CLOSED', u'Closed'), 'closed')], slot['status'], items)
		if slot['status'] == 'closed':
			for k in range(1, len(columns)):
				_setupLabel(screen, panel, 'CGClosed%d_%d' % (k, p), u'<color=138,151,166>\u2014</color>', columns[k] + 8, ry + 8)
			continue

		civs = human if slot['status'] == 'human' else ai
		leaders = _civLeaders('', True) if anyCiv else _leadersOf([t for n, t in civs])
		for k, key, choices in ((1, 'Team', teams), (2, 'Civ', [(random, '')] + civs), (3, 'Leader', [(random, '')] + leaders)):
			_setupField(screen, panel, 'CG%s%d' % (key, p), columns[k], ry + 4, widths[k], choices, slot[key.lower()], items)
		if p == 0:
			handicaps = [(gc.getHandicapInfo(i).getDescription(), gc.getHandicapInfo(i).getType()) for i in range(gc.getNumHandicapInfos())]
			_setupField(screen, panel, 'CGhandicap', columns[4], ry + 4, widths[4], handicaps, c['handicap'], items)
		else:
			_setupLabel(screen, panel, 'CGDifficulty%d' % p, u'<color=188,200,230>%s</color>' % handicap, columns[4] + 8, ry + 8)


def _setupSettings(screen, width, c, items, random):
	panel = 'CGSettingsPanel'
	mapOptions, climate, sea = _mapOptions(c['map'])
	rows = [('map', _t('TXT_KEY_PITBOSS_MAP', u'Map').rstrip(u': '), [(m, m) for m in _state['maps']], c['map'])]
	short = {'size': ('SIZE', u'Size'), 'climate': ('CLIMATE', u'Climate'), 'sea': ('SEALEVEL', u'Sea Level'),
		'era': ('ERA', u'Era'), 'speed': ('SPEED', u'Speed')}
	for key, label, count, get, default in _worldRows():
		if key == 'handicap' or (key == 'climate' and not climate) or (key == 'sea' and not sea):
			continue
		tag, fallback = short[key]
		label = _t('TXT_KEY_PITBOSS_' + tag, fallback).rstrip(u': ')
		rows.append((key, label, [(get(i).getDescription(), get(i).getType()) for i in range(count)], c[key]))
	chosen = c['mapOptions'].setdefault(c['map'], {})
	for i, name, values, default, canRandom in mapOptions:
		choices = [(t, v) for v, t in values] + ([(random, -1)] if canRandom else [])
		rows.append(('MapOpt%d' % i, name, choices, chosen.get(i, default)))
	labelWidth = min(width / 2, max(oc4screens._textWidth(label) for key, label, choices, selected in rows) + 14)
	ry = 0
	for key, label, choices, selected in rows:
		name = 'CGMap' if key == 'map' else 'CG' + key
		stacked = oc4screens._textWidth(label) > labelWidth - 10
		_setupLabel(screen, panel, name + 'Label', label, 4, ry + 4)
		ddX, ddY = (4, ry + 22) if stacked else (labelWidth, ry)
		_setupField(screen, panel, name, ddX, ddY, width - ddX, choices, selected, items)
		ry += 32 + (22 if stacked else 0)


def _setupChecks(screen, panel, prefix, entries, selected, width, columns):
	gap = 8
	if width < 425:
		columns = 1
	colW = (width - gap * (columns - 1)) / columns
	perColumn = (len(entries) + columns - 1) / columns
	for k, (i, info) in enumerate(entries):
		cx, cy = 2 + (k / perColumn) * (colW + gap), (k % perColumn) * 26
		name = '%s%d' % (prefix, i)
		screen.addCheckBoxGFCAt(panel, name, '', '', cx, cy + 4, 17, 17, _cpe.WidgetTypes.WIDGET_GENERAL, -1, -1)
		screen.setStyle(name, '__setupCheck')
		screen.setState(name, info.getType() in selected)
		label = '%sLabel%d' % (prefix, i)
		title = info.getDescription()
		shown = title
		if oc4screens._textWidth(title) > colW - 29:
			end = len(title) - 1
			while end > 0 and oc4screens._textWidth(title[:end].rstrip() + u'\u2026') > colW - 29:
				end -= 1
			shown = title[:end].rstrip() + u'\u2026'
		screen.setTextAt(label, panel, u'<font=2>%s</font>' % shown, 1 << 0, cx + 25, cy + 5, 0)
		screen.setLabelFor(label, name) # (a click on the text turns the box)
		help = info.getHelp() if prefix == 'CGOption' else u''
		screen._s.get(label).help = u'\n'.join(t for t in (title if shown != title else u'', help) if t)


def _customPage(screen, W, H):
	gc = _gc()
	c = _custom()
	_state['customItems'] = items = {}
	w = min(W - 52, 1344)
	x, y = (W - w) / 2, 20
	_setupPanel(screen, 'CGHeader', '__setupPanel', x, y, w, 48)
	_label(screen, 'CGTitle', _t('TXT_KEY_MAIN_MENU_CUSTOM_GAME', u'Custom Game'), x + 15, y + 10, '4b')
	_label(screen, 'CGGame', u'<color=203,212,236>%s</color>' % _state['title'], x + w - 15, y + 15, 2, 1 << 1)

	if c['slots'][0]['status'] == 'ai':
		_label(screen, 'CGWatching', u'<color=229,207,161>Every player is an AI: you watch the game</color>', x + w / 2, y + 15, 2, 1 << 2)

	lastOpen = max([p for p, s in enumerate(c['slots']) if s['status'] != 'closed'] + [0])
	shown = min(len(c['slots']), lastOpen + 2)
	random = _t('TXT_KEY_MAIN_MENU_RANDOM', u'Random')
	rosterY = y + 60
	rosterH = 42 + 32 * min(shown, max(4, H / 96))
	_setupRoster(screen, x, rosterY, w, rosterH, c, shown, items, random)

	gap = 12
	btop, bottom = rosterY + rosterH + gap, H - 78
	bh = bottom - btop
	bw = w - 2 * gap
	settingsW, optionsW = bw * 32 / 100, bw * 45 / 100
	victoriesW = bw - settingsW - optionsW
	optionsX, victoriesX = x + settingsW + gap, x + settingsW + optionsW + 2 * gap

	_setupSection(screen, 'CGSettingsPanel', _t('TXT_KEY_MAIN_MENU_SETTINGS', u'Settings'), x, btop, settingsW, bh)
	_setupSection(screen, 'CGOptionsPanel', _t('TXT_KEY_MAIN_MENU_OPTIONS', u'Options'), optionsX, btop, optionsW, bh)
	_setupSection(screen, 'CGVictoriesPanel', _t('TXT_KEY_MAIN_MENU_VICTORIES', u'Victories'), victoriesX, btop, victoriesW, bh)
	_setupSettings(screen, settingsW - 37, c, items, random)
	_setupChecks(screen, 'CGOptionsPanel', 'CGOption', [(o, gc.getGameOptionInfo(o)) for o in _gameOptions()],
		c['options'], optionsW - 39, 2)
	_setupChecks(screen, 'CGVictoriesPanel', 'CGVictory', [(v, gc.getVictoryInfo(v)) for v in _victories()],
		c['victories'], victoriesW - 39, 1)

	fy = bottom + 12
	_setupPanel(screen, 'CGActions', '__setupPanel', x, fy, w, 46)
	_button(screen, 'MenuBack', _t('TXT_KEY_MAIN_MENU_GO_BACK', u'Go Back'), x + 7, fy + 6, 116, 34)
	screen.setStyle('MenuBack', '__setupField')
	addOns = _addOnsPlayed()
	if addOns:
		_label(screen, 'MenuAddOnsOn', _shortened(u'%s: %s' % (_own(u'Add-ons', u'Modules'), addOns), 416), x + 145, fy + 14)
	_button(screen, 'MenuCustomLaunch', _t('TXT_KEY_MAIN_MENU_LAUNCH', u'Launch!'), x + w - 149, fy + 6, 142, 34)
	screen.setStyle('MenuCustomLaunch', '__setupPrimary')
	if _state['message']:
		_label(screen, 'CGMessage', u'<color=255,172,139>%s</color>' % _state['message'], W / 2, fy + 14, 2, 1 << 2)
	elif 'GAMEOPTION_ADVANCED_START' in c['options']:
		_label(screen, 'CGStartPointsLabel', u'Advanced Start Base Points', W / 2 - 16, fy + 14, 2, 1 << 1)
		screen.addEditBoxGFC('CGStartPoints', W / 2, fy + 10, 76, 26, _cpe.WidgetTypes.WIDGET_GENERAL, -1, -1, _cpe.FontTypes.GAME_FONT)
		screen.setStyle('CGStartPoints', '__setupField')
		screen.setEditBoxString('CGStartPoints', u'%d' % c.get('startPoints', 600))
		screen.setEditBoxMaxCharCount('CGStartPoints', 6, 6)
		screen.setEditBoxCharacters('CGStartPoints', u'0123456789')


def _victories():
	gc = _gc()
	return [v for v in range(gc.getNumVictoryInfos()) if not gc.getVictoryInfo(v).isTargetScore()]


def _keepCustom():
	"""The custom page's widgets into _state['custom']."""
	if not (_state['page'] == 'custom' or _servers() and _lobby().making()) or _state.get('custom') is None:
		return
	screen = _screen()
	c = _state['custom']
	items = _state.get('customItems', {})

	def picked(name):
		values = items.get(name)
		k = screen.getSelectedPullDownID(name)
		return values[k] if values is not None and 0 <= k < len(values) else None

	for p, slot in enumerate(c['slots']):
		for key, name in (('status', 'CGStatus%d'), ('civ', 'CGCiv%d'), ('leader', 'CGLeader%d'), ('team', 'CGTeam%d')):
			v = picked(name % p)
			if v is not None:
				slot[key] = v
	v = picked('CGMap')
	if v is not None:
		c['map'] = v
	for key, label, count, get, default in _worldRows():
		v = picked('CG' + key)
		if v is not None:
			c[key] = v
	chosen = c['mapOptions'].setdefault(c['map'], {})
	for name in items:
		if name.startswith('CGMapOpt'):
			v = picked(name)
			if v is not None:
				chosen[int(name[len('CGMapOpt'):])] = v
	gc = _gc()
	shownVictories = set(_victories())
	c['victories'] = [gc.getVictoryInfo(v).getType() for v in range(gc.getNumVictoryInfos())
		if (screen.getCheckBoxState('CGVictory%d' % v) if v in shownVictories else gc.getVictoryInfo(v).getType() in c['victories'])]
	if screen._s.get('CGStartPoints') is not None:
		try:
			points = _u(screen.getEditBoxString('CGStartPoints')).strip()
			c['startPoints'] = min(999999, max(0, int(points or u'0')))
		except (ValueError, TypeError, AttributeError):
			pass
	shown = set(_gameOptions())
	c['options'] = [gc.getGameOptionInfo(o).getType() for o in range(gc.getNumGameOptionInfos())
		if (screen.getCheckBoxState('CGOption%d' % o) if o in shown else gc.getGameOptionInfo(o).getType() in c['options'])]


def _customChanged(function, id):
	"""A pull down or check box of the custom page changed: what follows from it, then the page again."""
	c = _custom()
	size = c['size']
	anyBefore = _leadAnyCiv(c)
	_keepCustom()
	if function == 'CGStatus' and id == 0 and c['slots'][0]['civ'] not in [t for n, t in _civs(c['slots'][0]['status'] == 'human')]:
		c['slots'][0]['civ'] = c['slots'][0]['leader'] = ''
	elif function == 'CGStatus' and id > 0:
		c['touched'] = True
	if c['size'] != size and not c['touched']:
		_openSlots(c, _defaultPlayers(c['size']))
	anyCiv = _leadAnyCiv(c)
	if function == 'CGLeader' and not anyCiv:
		# (a leader chosen: the leader's civilization)
		slot = c['slots'][id]
		if slot['leader']:
			slot['civ'] = _civOfLeader(slot['leader'], [t for n, t in _civs(slot['status'] == 'human')])
	elif function == 'CGCiv':
		# (a civilization chosen: its leader at random)
		c['slots'][id]['leader'] = ''
	if anyCiv and not anyBefore:
		# (Unrestricted Leaders turned on: every leader at random, the civilizations kept)
		for slot in c['slots']:
			slot['leader'] = ''
	# (a leader the civilization cannot have, now: at random)
	anyCiv = _leadAnyCiv(c)
	for slot in c['slots']:
		if slot['leader'] and slot['leader'] not in [t for n, t in _civLeaders(slot['civ'], anyCiv)]:
			slot['leader'] = ''
	_state['message'] = u''
	_draw()


def _customProblem(c, open):
	"""Why the game cannot start so, or u''."""
	gc = _gc()
	if len(open) < 2:
		return u'A game needs at least one AI player.'
	if len(set([s['team'] for p, s in open])) < 2:
		return u'Not every player can be on the same team.'
	if 'GAMEOPTION_ALWAYS_WAR' in c['options'] and 'GAMEOPTION_ALWAYS_PEACE' in c['options']:
		return u'Always War and Always Peace cannot both be on.'
	# (as the engine counts: every random civilization, the human's too, from the AI-playable
	# ones no slot has chosen)
	fixed = set([s['civ'] for p, s in open if s['civ']])
	random = len([1 for p, s in open if not s['civ']])
	if random > len([1 for n, t in _civs(False) if t not in fixed]):
		return u'There are not enough civilizations for that many random ones.'
	return u''


def _customSettings(c):
	"""What the page has but for the players."""
	settings = {'map': c['map'].encode('utf-8')}
	mapOptions, climate, sea = _mapOptions(c['map'])
	for key, label, count, get, default in _worldRows():
		if (key == 'climate' and not climate) or (key == 'sea' and not sea):
			continue
		settings[key] = str(c[key])
	import random
	chosen = c['mapOptions'].get(c['map'], {})
	settings['mapOptions'] = {}
	for i, name, values, default, canRandom in mapOptions:
		v = chosen.get(i, default)
		if v < 0 or v >= len(values):
			v = random.randrange(len(values)) if values else default
		settings['mapOptions'][i] = v
	gc = _gc()
	settings['options'] = dict([(str(gc.getGameOptionInfo(o).getType()), gc.getGameOptionInfo(o).getType() in c['options'])
		for o in range(gc.getNumGameOptionInfos())])
	settings['victories'] = [str(v) for v in c['victories']]
	if 'GAMEOPTION_ADVANCED_START' in c['options']:
		settings['advancedStartPoints'] = c.get('startPoints', 600)
	return settings


def _customLaunch():
	_keepCustom()
	c = _custom()
	open = [(p, s) for p, s in enumerate(c['slots']) if s['status'] != 'closed']
	problem = _customProblem(c, open)
	if problem:
		_state['message'] = problem
		_draw()
		return
	settings = _customSettings(c)
	# (the open slots one after another, as the map scripts count their players; the teams
	# numbered in the order they first come)
	teams = {}
	slots = {}
	for k, (p, s) in enumerate(open):
		slot = {'status': str(s['status']), 'team': teams.setdefault(s['team'], len(teams))}
		if s['civ']:
			slot['civ'] = str(s['civ'])
		if s['leader']:
			slot['leader'] = str(s['leader'])
		slots[k] = slot
	settings['slots'] = slots
	settings['players'] = len(open)
	settings['seed'] = int(time.time() * 1000) & 0x7fffffff
	settings['host'] = _state.get('host', 0)
	settings['addOns'] = _chosenAddOns()
	_writeCustomFile(c)
	_state['choice'] = ('new', settings)


# ---------------------------------------------------------------- input

def _keepPicks():
	if _state['page'] != 'new':
		return
	screen = _screen()
	for name in _DROPDOWNS:
		_state['picked'][name] = screen.getSelectedPullDownID(name)


def _data(name):
	screen = _screen()
	return screen.getPullDownData(name, screen.getSelectedPullDownID(name))


def _launch():
	gc = _gc()
	_keepPicks()
	settings = {}
	leader = _data('MenuLeader')
	if leader >= 0:
		n, c, l, civ = _leaders()[leader]
		settings['civ'] = gc.getCivilizationInfo(civ).getType()
		settings['leader'] = gc.getLeaderHeadInfo(l).getType()
	m = _data('MenuMap')
	if 0 <= m < len(_state['maps']):
		settings['map'] = _state['maps'][m].encode('utf-8')
	for name, key, get in (('MenuSize', 'size', gc.getWorldInfo), ('MenuClimate', 'climate', gc.getClimateInfo),
			('MenuSea', 'sea', gc.getSeaLevelInfo), ('MenuEra', 'era', gc.getEraInfo), ('MenuSpeed', 'speed', gc.getGameSpeedInfo),
			('MenuHandicap', 'handicap', gc.getHandicapInfo)):
		i = _data(name)
		if i >= 0:
			settings[key] = get(i).getType()
	settings['seed'] = int(time.time() * 1000) & 0x7fffffff
	settings['host'] = _state.get('host', 0)
	settings['addOns'] = _chosenAddOns()
	_state['choice'] = ('new', settings)


def handleInput(args):
	"""A click (the host's arguments of CvScreensInterface.handleInput)."""
	notify, data, function = args[0], args[1], args[5]
	if _servers():
		return _lobby().handleInput(args)
	if _state['page'] == 'custom' and function.startswith('CG'):
		# (a pull down chosen, NOTIFY_LISTBOX_ITEM_SELECTED; a check box or its text clicked)
		if notify == 11 or (notify == 0 and function in ('CGVictory', 'CGOption')):
			_customChanged(function, args[3])
			return 1
		return 0
	if _state['restart'] and _state['page'] == 'scenarios': # (the question first)
		if notify == 0 and function == 'MenuRestartYes':
			s = _scenarios()[_state['scenario']]
			_state['choice'] = ('mod', _u(s['folder']).encode('utf-8'), _placeOf(s['path'], s['folder']))
		elif notify == 0 and function == 'MenuRestartNo':
			_state['restart'] = False
			_draw()
		return 1
	if notify == 11 and function == 'MenuScenarioList':
		if 0 <= data < len(_scenarios()) and data != _state['scenario']:
			_state['scenario'], _state['side'], _state['level'], _state['speed'] = data, 0, -1, -1
			_draw()
		return 1
	if notify == 11 and function == 'MenuSide':
		side = _screen().getSelectedPullDownID('MenuSide')
		if side >= 0 and side != _state['side']:
			# (each side has a level of its own in the file; the speed stays)
			_state['side'], _state['speed'] = side, _chosen('MenuScenarioSpeed')
			_state['level'] = _scenarios()[_state['scenario']]['sides'] and -1 or _chosen('MenuScenarioLevel')
			_draw()
		return 1
	if notify == 11 and function == 'MenuModList' and _hasStarter() and _state['known'] is not None:
		# (another mod's row: what is told below the list)
		if 0 <= data < len(_modRows()) and data != _state['modRow']:
			_state['modRow'] = data
			_draw()
		return 1
	if function in ('MenuAddOn', 'MenuAddOnLevel'):
		return _addOnsInput(notify, function, args[3])
	if notify != 0: # (NOTIFY_CLICKED; a pull down's or a table's choice needs nothing now)
		return 0
	screen = _screen()
	if _state['asking'] and _state['page'] in ('mods', 'install'):
		return 1 # (the starter's answer first)
	if _state['page'] == 'art' and function != 'MenuBack':
		return _artInput(function, args[3])
	if function == 'MenuNew':
		_state['page'] = 'new'
	elif function == 'MenuMore':
		_state['before'], _state['page'] = _state['page'], 'more'
	elif function == 'MenuMoreFolder':
		import oc4host
		oc4host.game_folder(_state['before'])
		return 1
	elif function == 'MenuArt':
		_state['page'], _state['artAsk'] = 'art', None
	elif function == 'MenuScenarios':
		_state['page'] = 'scenarios'
	elif function == 'MenuScenarioMod':
		_state['restart'] = True
	elif function == 'MenuScenarioGo':
		_launchScenario()
		return 1
	elif function == 'MenuCustom':
		_state['message'] = u''
		_state['page'] = 'custom'
	elif function == 'MenuCustomLaunch':
		_customLaunch()
		return 1
	elif function == 'MenuLoad':
		_state['page'] = 'load'
	elif function == 'MenuFame':
		_open(_hallOfFame)
		return 1
	elif function == 'MenuPedia':
		_open(_civilopedia)
		return 1
	elif function == 'MenuLanguage':
		_state['page'] = 'language'
	elif function == 'MenuTongue':
		import oc4options
		oc4options.chooseLanguage(args[3])
		_state['lists'] = {} # (names in the language before)
		_state['page'] = 'main'
	elif function == 'MenuExit':
		_state['choice'] = ('exit',)
		return 1
	elif function == 'MenuUpdate' and _inBrowser():
		import oc4host
		oc4host.load_page_again()
	elif function == 'MenuUpdate':
		_state['updating'] = u'Asking, then downloading...'
		_ask(_updated, u'updatenow')
	elif function == 'MenuReturn':
		address = _returnAddress()
		if address:
			_state['choice'] = ('join', address.encode('utf-8'))
		return 1
	elif function == 'MenuMulti':
		_state['page'] = 'multi'
		if _servers():
			_lobby().opened()
	elif function == 'MenuWho':
		_state['page'] = 'multi'
		_lobby().openAccount()
	elif function in ('MenuMods', 'MenuTabLoad', 'MenuTabInstall'):
		_state['page'] = function == 'MenuTabInstall' and 'install' or 'mods'
		_state['message'] = u''
		_state['modLook'] = ([i for i, (name, folder) in enumerate(_mods() or []) if folder == _loadedMod()] or [0])[0]
		if not _mods():
			_askMods()
	elif function == 'MenuPageMod': # (its number apart: its details are shown, beside or on a page of their own)
		_state['modLook'] = args[3]
		if not _modsWide(screen.getXResolution()):
			_state['page'] = 'modinfo'
	elif function == 'MenuModLoad':
		folder = _mods()[_state['modLook']][1]
		if folder != _loadedMod():
			_state['choice'] = ('mod', folder.encode('utf-8'))
			return 1
	elif function == 'MenuInstallGo':
		for i, m in enumerate(_state['installable']):
			if screen.isRowSelected('MenuInstallList', i):
				_state['message'] = u'Installing %s ...' % m[1]
				_ask(_installed, u'install', m[0])
				_draw()
		return 1
	elif function == 'MenuInstallZip':
		_state['message'] = u'Choose a mod\'s zip ...'
		_ask(_installed, u'installzip')
		_draw()
		return 1
	elif function == 'MenuModRight': # (its number apart)
		m = _modRows()[_state['modRow']]
		folder, yes = m['may'][args[3]]
		_state['message'] = yes and u'It may save there no more from the next start of the mod.' or u''
		_ask(_permission, yes and u'forbid' or u'allow', m['name'], folder)
		_draw()
		return 1
	elif function == 'MenuModGo':
		mods = _hasStarter() and [(m['name'], m['note'].replace('g', '')) for m in _modRows()] or _state['mods']
		for i, (folder, note) in enumerate(mods):
			if screen.isRowSelected('MenuModList', i):
				if note == '32' and not _hasStarter() and _state['warned'] != folder: # (the starter asks in a window of its own)
					# (once: it plays on the game's own core, which its XML may not fit)
					_state['warned'] = folder
					_state['message'] = (u'%s has only the original\'s 32-bit game core: it plays on the game\'s own core and may not work. '
						u'Load a Mod again to play it.') % _modName(folder)
					_draw()
					return 1
				_state['choice'] = ('mod', _u(folder).encode('utf-8'))
		return 1
	elif function in ('MenuHostNew', 'MenuHostLoad'):
		_keepPatience(screen)
		_state['host'] = max(2, _state['humans'])
		_state['page'] = 'new' if function == 'MenuHostNew' else 'load'
	elif function == 'MenuWaitCopy':
		room = _state.get('room') or {}
		try:
			import oc4host
			oc4host.copy_text(room.get('address', u'').encode('utf-8'))
			room['copied'] = True
		except Exception:
			pass
	elif function == 'MenuWaitSignIn':
		try:
			import oc4host
			oc4host.open_page((_state.get('room') or {}).get('address', u'').encode('utf-8'))
		except Exception:
			pass
	elif function == 'MenuTailscale':
		_state['address'] = _u(screen.getEditBoxString('MenuAddress')).strip()
		_keepPatience(screen)
		_state['tailscale'] = not _state['tailscale']
		_keep()
	elif function == 'MenuReport':
		_state['address'] = _u(screen.getEditBoxString('MenuAddress')).strip()
		_keepPatience(screen)
		_state['message'] = _state['told'] = _own(u'Writing the report...', u'\xc9criture du rapport...')
		_ask(_reported, u'report')
	elif function == 'MenuWaitCancel':
		_state['choice'] = ('exit',)
	elif function == 'MenuJoin':
		_state['address'] = _u(screen.getEditBoxString('MenuAddress')).strip()
		if _state['address']:
			_keep()
			_state['choice'] = ('join', _state['address'].encode('utf-8'))
		return 1
	elif function == 'MenuBack':
		_state['message'] = u''
		_keepPicks()
		_keepCustom()
		_state['page'] = _state['page'] == 'modinfo' and 'mods' or _state['page'] == 'more' and _state['before'] or 'main'
	elif function == 'MenuLaunch':
		_launch()
		return 1
	elif function == 'MenuLoadFiles':
		_saveFiles(True)
		return 1
	elif function == 'MenuLoadGo':
		for i, s in enumerate(_state['saves']):
			if screen.isRowSelected('MenuSaves', i):
				_state['choice'] = ('load', _u(s[0]).encode('utf-8'), _state.get('host', 0))
				return 1
		return 1
	else:
		return 0
	_draw()
	return 1
