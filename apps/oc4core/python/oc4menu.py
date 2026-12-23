## openciv4: a temporary main menu.
##
## The original's main menu is the engine's own (Civ4BeyondSword.exe draws it; the scripts have
## no part in it), so this one stands in for it until it is made: a new game (the leader, the
## map script, the world, the difficulty and the speed from the XML), a saved game, or the way
## out. It is a screen like the game's (oc4screens' widgets), drawn before any game exists;
## the host reads what was chosen with takeChoice().

import os
import time
import CvPythonExtensions as _cpe
import oc4screens

MENU = 31000 # its python file id (none of the game's screens has it)

_state = {
	'page': 'main',
	'title': u'',
	'maps': [],    # map script module names
	'folders': [], # (folder, label): where saves are looked for
	'saves': [],   # (path, name, label, modified) of the load page, newest first
	'mods': [],    # (folder, note) of the other mods: in the Mods folders or played here, as saves name them ('Mods\Name\'; '': the game without one); note '32': only a 32-bit game core
	'warned': None, # the 32-bit mod picked once: picked again, it starts (without the starter, which asks itself)
	'known': None, # what the starter says of the mods there are (_knownMods), None: not yet
	'installable': [], # (section, label, from, state, the folder it saves in) of those it can install; state 'installed', 'update' or 'ready'
	'modRow': 0,   # the mods page's row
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


def _own(english, french):
	"""openciv4's own words, which the game's texts do not have: in French when the game is."""
	try:
		import oc4options
		return french if oc4options._language() == 1 else english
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
	_state['maps'] = sorted([_u(m) for m in maps], key=lambda m: m.lower())
	_state['folders'] = [(_u(f), _u(l)) for f, l in folders]
	_state['mods'] = [tuple(m.split('\t', 1)) if '\t' in m else (m, '') for m in mods]
	_state['warned'] = None
	_state['known'] = None
	_state['modRow'] = 0
	_state['updating'] = u''
	_state['choice'] = None
	_state['lists'] = {}
	_state['message'] = _u(message)
	_state['page'] = page if page in ('new', 'custom', 'load', 'mods', 'install', 'multi', 'wait') else 'load' if message else 'main'
	_state['up'] = True
	if _state['page'] in ('mods', 'install'):
		_askMods()
	_draw()


def relayout():
	_draw()


def close():
	oc4screens.reset(MENU)
	oc4screens._screens.pop(MENU, None)
	oc4screens._changed()


def takeChoice():
	"""None while the player chooses; then ('new', {settings}), ('load', utf-8 path, humans to host for or 0),
	('join', address), ('mod', its folder) or ('exit',).
	A new game's settings may also hold 'players' (a count), 'options' ({'GAMEOPTION_...': on}),
	'victories' (['VICTORY_...'], those on), 'mapOptions' ({option: value}), 'slots'
	({slot: {'status': 'human'|'ai'|'closed', 'civ', 'leader', 'team'}}) and 'advancedStartPoints';
	left out, the usual."""
	_hearStarter()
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


def escape():
	if _state['page'] == 'wait':
		# (the waiting room's way out is its Cancel)
		_state['choice'] = ('exit',)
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
	screen = _screen()
	table = screen._s.get('MenuModList')
	scrolled = table is not None and table.offset or 0
	oc4screens.reset(MENU)
	W, H = screen.getXResolution(), screen.getYResolution()
	screen.setDimensions(0, 0, W, H)
	screen.showScreen(_cpe.PopupStates.POPUPSTATE_IMMEDIATE, False)
	screen.setCloseOnEscape(False)
	art = _background()
	if art:
		# (the loading screen's picture, 4:3, over the whole window)
		scale = max(W / 1024.0, H / 768.0)
		w, h = int(1024 * scale), int(768 * scale)
		screen.addDDSGFC('MenuBackground', art, (W - w) / 2, (H - h) / 2, w, h, _cpe.WidgetTypes.WIDGET_GENERAL, -1, -1)
	screen.addOwnPanel('MenuTitleBar', u'', u'', True, False, 0, 0, W, 56, _cpe.PanelStyles.PANEL_STYLE_TOPBAR)
	screen.setLabel('MenuTitle', 'Background', u'<font=4b>' + _state['title'] + u'</font>', 1 << 2, W / 2, 14, 0,
		_cpe.FontTypes.TITLE_FONT, _cpe.WidgetTypes.WIDGET_GENERAL, -1, -1)
	screen.setLabel('MenuVersion', 'Background', u'<font=1>' + _versionText() + u'</font>', 1 << 1, W - 12, H - 24, 0,
		_cpe.FontTypes.SMALL_FONT, _cpe.WidgetTypes.WIDGET_GENERAL, -1, -1)
	{'main': _mainPage, 'new': _newPage, 'custom': _customPage, 'load': _loadPage, 'multi': _multiPage, 'mods': _modsPage, 'install': _installPage,
		'wait': _waitPage}[_state['page']](screen, W, H)
	table = screen._s.get('MenuModList')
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


def _background():
	"""The chosen opening menu's loading picture (the original shows its 3D scene), else BtS's."""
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


def _mainPage(screen, W, H):
	back = _returnAddress()
	w, h = 360, 406 + (back and 62 or 0)
	x, y = (W - w) / 2, (H - h) / 2
	_state['host'] = 0
	screen.addOwnPanel('MenuMainPanel', u'', u'', True, False, x, y, w, h, _cpe.PanelStyles.PANEL_STYLE_MAIN)
	if back:
		# (the multiplayer game this player was in, after a crash or a restart: the seat is theirs still)
		_button(screen, 'MenuReturn', _own(u'Return to the game', u'Retourner dans la partie'), x + 30, y + 20, w - 60)
		y, h = y + 62, h - 62
	screen.setLabel('MenuMainHeader', 'Background', u'<font=3b>' + _t('TXT_KEY_MAIN_MENU_SINGLE_PLAYER', u'Single Player') + u'</font>',
		1 << 2, W / 2, y + 18, 0, _cpe.FontTypes.TITLE_FONT, _cpe.WidgetTypes.WIDGET_GENERAL, -1, -1)
	_button(screen, 'MenuNew', _t('TXT_KEY_MAIN_MENU_PLAY_NOW', u'Play Now!'), x + 30, y + 60, w - 60)
	_button(screen, 'MenuCustom', _t('TXT_KEY_MAIN_MENU_CUSTOM_GAME', u'Custom Game'), x + 30, y + 112, w - 60)
	_button(screen, 'MenuLoad', _t('TXT_KEY_MAIN_MENU_LOAD_GAME', u'Load Game'), x + 30, y + 164, w - 60)
	_button(screen, 'MenuMulti', _t('TXT_KEY_MAIN_MENU_MULTIPLAYER', u'Multiplayer'), x + 30, y + 216, w - 60)
	_button(screen, 'MenuMods', _t('TXT_KEY_MAIN_MENU_LOAD_MOD', u'Load a Mod'), x + 30, y + 268, w - 60)
	_button(screen, 'MenuExit', _t('TXT_KEY_MAIN_MENU_EXIT_GAME', u'Exit Game'), x + 30, y + 336, w - 60)
	_updateNotice(screen, W, y + h)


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
	if version:
		return u'OpenCiv4 ' + version
	return u'openciv4 - temporary menu'


def _updated(answer):
	"""(a yes is never heard: the starter ends the game and installs the new one)"""
	_state['updating'] = answer != u'no' and answer.split(u' ', 1)[-1] or u''


def _updateNotice(screen, W, below):
	"""Under the main page's panel, once the host has found a newer release: a line saying so and
	a button that installs it and starts the game again (OpenCiv4's own: the original has none)."""
	version = _updateAvailable()
	_state['update'] = version
	if not version:
		return
	# (all players of a shared game need the same version: none is installed while one is played, and in the middle
	# of one that will go on later only if the player insists)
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
	w, h = 700, 560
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
	if _state['message']:
		_label(screen, 'MenuNewMessage', u'<color=255,96,96>' + _state['message'] + u'</color>', W / 2, y + h - 100, 2, 1 << 2)
	_button(screen, 'MenuLaunch', _t('TXT_KEY_MAIN_MENU_LAUNCH', u'Launch!'), x + w - 230, y + h - 64, 200)
	_button(screen, 'MenuBack', _t('TXT_KEY_MAIN_MENU_GO_BACK', u'Go Back'), x + 30, y + h - 64, 200)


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


def _checkBox(screen, name, on, x, y, size):
	screen.addCheckBoxGFC(name, '', '', x, y, size, size, _cpe.WidgetTypes.WIDGET_GENERAL, -1, -1, _cpe.ButtonStyles.BUTTON_STYLE_STANDARD)
	screen.setStyle(name, 'GFC_Control_StandardCheckBox_Style')
	screen.setState(name, on)


def _customPage(screen, W, H):
	"""As the original's: the players' rows across the top (status, team, civilization, leader,
	difficulty; a closed slot's greyed), below them Settings, Options and Victories."""
	gc = _gc()
	c = _custom()
	_state['customItems'] = items = {}
	x, y = 20, 64
	w, h = W - 40, H - 84
	screen.addOwnPanel('CGPanel', u'', u'', True, False, x, y, w, h, _cpe.PanelStyles.PANEL_STYLE_MAIN)
	_label(screen, 'CGHeader', _t('TXT_KEY_MAIN_MENU_CUSTOM_GAME', u'Custom Game').upper(), W / 2, y + 14, '3b', 1 << 2)
	random = _t('TXT_KEY_MAIN_MENU_RANDOM', u'Random')
	grey = lambda text: u'<color=160,160,160>%s</color>' % text

	# Players: the open slots and the next closed one (opening it shows the one after).
	slots = c['slots']
	lastOpen = max([p for p, s in enumerate(slots) if s['status'] != 'closed'] + [0])
	shown = min(len(slots), lastOpen + 2)
	px, pw = x + 20, w - 40
	ptop = y + 50
	# (the rows give way to the options below: their check boxes need perColumn rows)
	options = _gameOptions()
	box = 20
	perColumn = (len(options) + 1) / 2
	below = 80 + perColumn * (box + 1) + 16
	# (more rows than fit at the smallest height: as many as fit, paged with the arrows)
	fit = max(2, (y + h - 72 - 12 - ptop - below) / 26)
	first = 0
	if shown > fit:
		first = max(0, min(_state.get('customFirstRow', 0), shown - fit))
		_button(screen, 'MenuRowsUp', u'^', x + w - 96, y + 10, 36, 32)
		_button(screen, 'MenuRowsDown', u'v', x + w - 56, y + 10, 36, 32)
		screen.enable('MenuRowsUp', first > 0)
		screen.enable('MenuRowsDown', first + fit < shown)
	_state['customFirstRow'] = first
	rows = range(first, min(shown, first + fit))
	rowH = max(26, min(36, (y + h - 72 - 12 - ptop - below) / len(rows)))
	parts = [0.21, 0.14, 0.36, 0.145, 0.145] # status, team, leader, civilization, difficulty
	gap = 8
	inner = pw - 16 - gap * (len(parts) - 1)
	widths = [int(inner * f) for f in parts]
	cols = [px + 8]
	for wd in widths[:-1]:
		cols.append(cols[-1] + wd + gap)
	anyCiv = _leadAnyCiv(c)
	human, ai = _civs(True), _civs(False)
	aiHandicap = gc.getHandicapInfo(gc.getDefineINT('AI_HANDICAP')).getDescription()
	for p in rows:
		slot = slots[p]
		ry = ptop + (p - first) * rowH
		screen.addOwnPanel('CGRow%d' % p, u'', u'', True, False, px, ry, pw, rowH - 4, _cpe.PanelStyles.PANEL_STYLE_IN)
		dy = ry + (rowH - 4 - 24) / 2
		if p == 0:
			_label(screen, 'CGHuman', _t('TXT_KEY_MAIN_MENU_HUMAN', u'Human'), cols[0] + 6, dy + 3)
		else:
			_pullDown(screen, 'CGStatus%d' % p, cols[0], dy, widths[0],
				[(_t('TXT_KEY_MAIN_MENU_AI', u'AI'), 'ai'), (_t('TXT_KEY_MAIN_MENU_CLOSED', u'Closed'), 'closed')], slot['status'])
			items['CGStatus%d' % p] = ('ai', 'closed')
		if slot['status'] == 'closed':
			for k, text in ((1, u'Team %d' % (p + 1)), (2, random), (3, random), (4, aiHandicap)):
				_label(screen, 'CGClosed%d_%d' % (k, p), grey(text), cols[k] + 6, dy + 3)
			continue
		teams = [(u'Team %d' % (t + 1), t) for t in range(len(slots))]
		_pullDown(screen, 'CGTeam%d' % p, cols[1], dy, widths[1], teams, slot['team'])
		items['CGTeam%d' % p] = [d for t, d in teams]
		# (every leader the slot can have: choosing one chooses its civilization, unless any
		# leader may lead any civilization)
		leaders = [(random, '')] + (anyCiv and _civLeaders('', True) or _leadersOf([t for n, t in (p == 0 and human or ai)]))
		_pullDown(screen, 'CGLeader%d' % p, cols[2], dy, widths[2], leaders, slot['leader'])
		items['CGLeader%d' % p] = [d for t, d in leaders]
		civs = [(random, '')] + (p == 0 and human or ai)
		_pullDown(screen, 'CGCiv%d' % p, cols[3], dy, widths[3], civs, slot['civ'])
		items['CGCiv%d' % p] = [d for t, d in civs]
		if p == 0:
			handicaps = [(gc.getHandicapInfo(i).getDescription(), gc.getHandicapInfo(i).getType()) for i in range(gc.getNumHandicapInfos())]
			_pullDown(screen, 'CGhandicap', cols[4], dy, widths[4], handicaps, c['handicap'])
			items['CGhandicap'] = [d for t, d in handicaps]
		else:
			_label(screen, 'CGDifficulty%d' % p, grey(aiHandicap), cols[4] + 6, dy + 3)

	# Settings, Options, Victories.
	btop = ptop + len(rows) * rowH + 12
	bbottom = max(y + h - 72, btop + 120)
	bw = w - 40 - 2 * gap
	bwidths = [int(bw * 0.36), int(bw * 0.36)]
	bwidths.append(bw - bwidths[0] - bwidths[1])
	# (a narrow window: Options as wide as two columns of its labels need, from Victories first)
	longest = max([len(gc.getGameOptionInfo(o).getDescription()) for o in options] + [10])
	need = 2 * (40 + int(longest * 7.5)) + 16
	if bwidths[1] < need:
		take = min(need - bwidths[1], max(0, bwidths[2] - 180))
		bwidths[1] += take
		bwidths[2] -= take
		take = min(need - bwidths[1], max(0, bwidths[0] - 240))
		bwidths[1] += take
		bwidths[0] -= take
	bx = [x + 20, x + 20 + bwidths[0] + gap, x + 20 + bwidths[0] + bwidths[1] + 2 * gap]
	for k, (name, title) in enumerate((('CGSettingsPanel', _t('TXT_KEY_MAIN_MENU_SETTINGS', u'Settings')),
			('CGOptionsPanel', _t('TXT_KEY_MAIN_MENU_OPTIONS', u'Options')), ('CGVictoriesPanel', _t('TXT_KEY_MAIN_MENU_VICTORIES', u'Victories')))):
		screen.addOwnPanel(name, u'', u'', True, False, bx[k], btop, bwidths[k], bbottom - btop, _cpe.PanelStyles.PANEL_STYLE_IN)
		_label(screen, name + 'Title', title.upper(), bx[k] + 10, btop + 8, '2b')
	ctop = btop + 40

	# Settings: labels right-aligned before their pull downs, the map script's options after.
	labelX = bx[0] + max(int(bwidths[0] * 0.3), 96)
	ddX, ddW = labelX + 10, bx[0] + bwidths[0] - labelX - 22
	mapOptions, climate, sea = _mapOptions(c['map'])
	rows = [('map', u'Map:', [(m, m) for m in _state['maps']], c['map'])]
	short = {'size': u'Size:', 'climate': u'Climate:', 'sea': u'Sealevel:', 'era': u'Era:', 'speed': u'Speed:'}
	for key, label, count, get, default in _worldRows():
		if key == 'handicap' or (key == 'climate' and not climate) or (key == 'sea' and not sea):
			continue
		rows.append((key, short.get(key, label), [(get(i).getDescription(), get(i).getType()) for i in range(count)], c[key]))
	chosen = c['mapOptions'].setdefault(c['map'], {})
	for i, name, values, default, canRandom in mapOptions:
		choices = [(t, v) for v, t in values] + (canRandom and [(random, -1)] or [])
		rows.append(('MapOpt%d' % i, name, choices, chosen.get(i, default)))
	sh = max(26, min(36, (bbottom - ctop - 8) / max(1, len(rows))))
	for k, (key, label, choices, selected) in enumerate(rows):
		ry = ctop + k * sh
		name = key == 'map' and 'CGMap' or 'CG' + key
		_label(screen, name + 'Label', label, labelX, ry + 3, 2, 1 << 1)
		_pullDown(screen, name, ddX, ry, ddW, choices, selected)
		items[name] = [d for t, d in choices]

	# Options: Advanced Start's points, then the check boxes (two columns if one is too long).
	ox = bx[1] + 16
	advancedStart = 'GAMEOPTION_ADVANCED_START' in c['options']
	pointsLabel = u'Advanced Start Base Points:'
	_label(screen, 'CGStartPointsLabel', advancedStart and pointsLabel or grey(pointsLabel), bx[1] + bwidths[1] - 100, ctop + 3, 2, 1 << 1)
	screen.addEditBoxGFC('CGStartPoints', bx[1] + bwidths[1] - 90, ctop, 70, 26, _cpe.WidgetTypes.WIDGET_GENERAL, -1, -1, _cpe.FontTypes.GAME_FONT)
	screen.setEditBoxString('CGStartPoints', u'%d' % c.get('startPoints', 600))
	screen.setEditBoxMaxCharCount('CGStartPoints', 6, 6)
	screen.setEditBoxCharacters('CGStartPoints', u'0123456789')
	screen.enable('CGStartPoints', advancedStart)
	otop = ctop + 40
	avail = bbottom - otop - 8
	columns = (len(options) * (box + 6) > avail) and 2 or 1
	perColumn = (len(options) + columns - 1) / columns
	oh = max(box + 1, min(box + 16, avail / max(1, perColumn)))
	for k, o in enumerate(options):
		info = gc.getGameOptionInfo(o)
		cx = ox + (k / perColumn) * ((bwidths[1] - 24) / columns)
		cy = otop + (k % perColumn) * oh
		_checkBox(screen, 'CGOption%d' % o, info.getType() in c['options'], cx, cy, box)
		_label(screen, 'CGOptionLabel%d' % o, info.getDescription(), cx + box + 8, cy + 1, help=info.getHelp())

	# Victories: those a single player game can have (the target score's needs one set).
	vh = max(box + 1, min(box + 16, (bbottom - ctop - 8) / max(1, len(_victories()))))
	for k, v in enumerate(_victories()):
		info = gc.getVictoryInfo(v)
		cy = ctop + k * vh
		_checkBox(screen, 'CGVictory%d' % v, info.getType() in c['victories'], bx[2] + 16, cy, box)
		_label(screen, 'CGVictoryLabel%d' % v, info.getDescription(), bx[2] + 16 + box + 8, cy + 1)

	if _state['message']:
		_label(screen, 'CGMessage', u'<color=255,96,96>' + _state['message'] + u'</color>', W / 2, y + h - 52, 2, 1 << 2)
	_button(screen, 'MenuCustomLaunch', _t('TXT_KEY_MAIN_MENU_LAUNCH', u'Launch!'), x + w - 230, y + h - 60, 200)
	_button(screen, 'MenuBack', _t('TXT_KEY_MAIN_MENU_GO_BACK', u'Go Back'), x + 30, y + h - 60, 200)


def _victories():
	gc = _gc()
	return [v for v in range(gc.getNumVictoryInfos()) if not gc.getVictoryInfo(v).isTargetScore()]


def _keepCustom():
	"""The custom page's widgets into _state['custom']."""
	if _state['page'] != 'custom' or _state.get('custom') is None:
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
	if function in ('CGVictoryLabel', 'CGOptionLabel'):
		# (a click on the text turns its box)
		name = (function == 'CGVictoryLabel' and 'CGVictory%d' or 'CGOption%d') % id
		screen = _screen()
		screen.setState(name, not screen.getCheckBoxState(name))
	_keepCustom()
	if function == 'CGStatus':
		c['touched'] = True
	if c['size'] != size and not c['touched']:
		_openSlots(c, _defaultPlayers(c['size']))
	anyCiv = _leadAnyCiv(c)
	if function == 'CGLeader' and not anyCiv:
		# (a leader chosen: the leader's civilization)
		slot = c['slots'][id]
		if slot['leader']:
			slot['civ'] = _civOfLeader(slot['leader'], [t for n, t in _civs(id == 0)])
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


def _customLaunch():
	_keepCustom()
	c = _custom()
	open = [(p, s) for p, s in enumerate(c['slots']) if s['status'] != 'closed']
	problem = _customProblem(c, open)
	if problem:
		_state['message'] = problem
		_draw()
		return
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
	# (the open slots one after another, as the map scripts count their players; the teams
	# numbered in the order they first come)
	teams = {}
	slots = {}
	for k, (p, s) in enumerate(open):
		slot = {'status': p == 0 and 'human' or 'ai', 'team': teams.setdefault(s['team'], len(teams))}
		if s['civ']:
			slot['civ'] = str(s['civ'])
		if s['leader']:
			slot['leader'] = str(s['leader'])
		slots[k] = slot
	settings['slots'] = slots
	settings['players'] = len(open)
	settings['seed'] = int(time.time() * 1000) & 0x7fffffff
	settings['host'] = _state.get('host', 0)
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
	_state['choice'] = ('new', settings)


def handleInput(args):
	"""A click (the host's arguments of CvScreensInterface.handleInput)."""
	notify, data, function = args[0], args[1], args[5]
	if _state['page'] == 'custom' and function.startswith('CG'):
		# (a pull down chosen, NOTIFY_LISTBOX_ITEM_SELECTED; a check box or its text clicked)
		if notify == 11 or (notify == 0 and function in ('CGVictory', 'CGOption', 'CGVictoryLabel', 'CGOptionLabel')):
			_customChanged(function, args[3])
			return 1
		return 0
	if notify == 11 and function == 'MenuModList' and _hasStarter() and _state['known'] is not None:
		# (another mod's row: what is told below the list)
		if 0 <= data < len(_modRows()) and data != _state['modRow']:
			_state['modRow'] = data
			_draw()
		return 1
	if notify != 0: # (NOTIFY_CLICKED; a pull down's or a table's choice needs nothing now)
		return 0
	screen = _screen()
	if _state['asking'] and _state['page'] in ('mods', 'install'):
		return 1 # (the starter's answer first)
	if function == 'MenuNew':
		_state['page'] = 'new'
	elif function == 'MenuCustom':
		_state['message'] = u''
		_state['page'] = 'custom'
	elif function in ('MenuRowsUp', 'MenuRowsDown'):
		_keepCustom()
		_state['customFirstRow'] = _state.get('customFirstRow', 0) + (function == 'MenuRowsUp' and -1 or 1)
	elif function == 'MenuCustomLaunch':
		_customLaunch()
		return 1
	elif function == 'MenuLoad':
		_state['page'] = 'load'
	elif function == 'MenuExit':
		_state['choice'] = ('exit',)
		return 1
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
	elif function in ('MenuMods', 'MenuTabLoad', 'MenuTabInstall'):
		_state['page'] = function == 'MenuTabInstall' and 'install' or 'mods'
		_state['message'] = u''
		_askMods()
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
		_state['page'] = 'main'
	elif function == 'MenuLaunch':
		_launch()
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
