## openciv4: the options screen's controls and the player's profile.
##
## The game's options screen (CvOptionsScreen.py) is a CyGTabCtrl: a window of tabs whose
## forms are boxes of controls (vertical and horizontal boxes, panels, labels, check boxes,
## pull downs, sliders, buttons, edit boxes), each control calling back into the script's
## callback module (CvOptionsScreenCallbackInterface) when it is used. Here the boxes are laid
## out (each box's children one under / beside another, the space shared) onto a screen of
## oc4screens' widgets, a tab at a time.
##
## CyUserProfile is the player's profile those callbacks read and set: the volumes (the sounds
## play as loud), the graphic and player options, the clock; kept in the profile file the host
## names (Documents\My Games\openciv4\profile.ini). It also keeps the map's toggles by the minimap
## that the original keeps in its profile (Profiles\<name>.pfl, written at each click): the plot
## grid, the bare map, the yields and the scores (grid=, map=, yields=, scores=); every game, new,
## loaded or after a restart, starts with them as the profile has them. The unit and resource
## icon layers are not kept (nor in the original).

import os
import sys
import time
import CvPythonExtensions as _cpe
import oc4host
import oc4screens

OPTIONS = 31002 # its python file id (none of the game's screens has it)
W, H = 800, 600

# ---------------------------------------------------------------- the profile

_VOLUME_STOPS = 20
# The speaker setups the original offers (Miles': its names, the first four by text key, as the
# original's getSpeakerConfigFromList gives them). On macOS the sound goes out as the system has
# it set; Mono makes both sides the same.
_SPEAKERS = ('TXT_KEY_OPTION_SOUND_MONO', 'TXT_KEY_OPTION_SOUND_STEREO', 'TXT_KEY_OPTION_SOUND_SYSTEM_CONFIG', 'TXT_KEY_OPTION_SOUND_HEADPHONES',
	'Dolby Surround', 'SRS Circle Surround', '4.0 Discrete', '5.1 Discrete', '6.1 Discrete', '7.1 Discrete', '8.1 Discrete', 'DirectSound 3D',
	'EAX 2.0', 'EAX Advanced HD 3.0', 'EAX Advanced HD 4.0')
_SPEAKERS_DEFAULT = 'TXT_KEY_OPTION_SOUND_SYSTEM_CONFIG'
# The voice chat's controls: the original's is GameSpy's multiplayer voice, which OpenCiv4 has not;
# they show as the original's, the system's own devices in them, but cannot be used.
_VOICE_CONTROLS = ('VoiceChatCheckbox', 'CaptureDeviceDropdownBox', 'PlaybackDeviceDropdownBox', 'CaptureVolumeSlider', 'PlaybackVolumeSlider')
_VOICE_TIP = u'OpenCiv4 does not implement voice chat.'
_VOLUMES = ('Master', 'Music', 'SoundEffects', 'Speech', 'Ambience', 'Interface')
_UI_SCALES = (0, 100, 125, 150, 200) # the resolution's choices: the interface's scale, 0 the window's own


def _scales():
	"""The scales the resolution offers at this window's size: one per size (a small window
	cannot scale up as far, so several come out the same), the player's own kept among them."""
	out, seen = [0], {}
	for scale in _UI_SCALES[1:]:
		size = tuple(oc4host.ui_size_at(scale))
		if size not in seen:
			seen[size] = scale
			out.append(scale)
		elif scale == _profile['uiScale']:
			out[out.index(seen[size])] = seen[size] = scale
	return out

# CivilizationIV.ini's settings the original's options screen has not, on the OpenCiv4 tab with
# the ini's defaults: NoTechSplash, NoEventMessages, AutoSaveInterval, MaxAutoSaves (and
# openciv4's own autosaves), FIELD_OF_VIEW (0: GlobalDefines.xml's), SetMaxFrameRate (0: none).
# And its Language, which the options' Game tab chooses: English 0, French 1, German 2, Italian 3,
# Spanish 4 (the ini's own comment). The game's callback sets it, and the texts change at once.
_LANGUAGE_CONTROL = 'LanguagesDropdownBox' # (CvOptionsScreen.py's)
_INI_FLAGS = ('noTechSplash', 'noEventMessages', 'openciv4AutoSaves', 'cheatMode')
_INI_NUMBERS = (('autoSaveInterval', 4), ('autoSavesKept', 5), ('fieldOfView', 0), ('maxFrameRate', 0))
# What saves the computer's work: each option off is the saving on, as a new profile has it.
# drawHidden: the browser version draws every picture though its page is hidden (off: one a second).
_SPEED_FLAGS = ('drawHidden',)
# Map resolution (renderScale, the choice's index): the map drawn at this part of the window's
# width and height, in per cent, and stretched over the window; the interface keeps the window's
# own pixels. Fewer pixels for a slow graphics card, the window and full screen as they are.
_RENDER_SCALES = (100, 50, 25)
_RENDER_SCALE_NAMES = (u'Full', u'1/2', u'1/4')
RENDER_SCALE_DROPDOWN = 'Oc4RenderScaleDropdown'
# Textures at half size, a group each (profile.ini's keys, 1: half; the host's bits, render::Renderer's
# TextureGroup), on the OpenCiv4 tab. The original's Low Resolution Textures (seen on Windows: the
# terrain, water, units, buildings and the 3D leaders softer; its 2D interface not) is the three
# _LOWRES_GROUPS: ticked, it sets them to half; it is ticked while all three are half.
_TEXTURE_GROUPS = (
	('halfTerrain', 1, u'Terrain and water', u'The ground, the water, roads and rivers.'),
	('halfUnits', 2, u'Units and buildings', u'Units, cities\' buildings, wonders, improvements, trees and effects.'),
	('halfInterface', 4, u'Interface', u'The interface\'s larger pictures: panels and backgrounds of 256 pixels or more. Buttons and icons stay sharp.'),
	('halfLeaders', 8, u'Leaders and screens', u'The leaders\' 3D heads, and the menus\' and loading screens\' pictures.'),
)
_LOWRES_GROUPS = ('halfTerrain', 'halfUnits', 'halfLeaders')
_TEXTURE_NAMES = (u'Full', u'1/2')
_sentHalf = [0] # (the groups the host has: the loading screen's line says which way they go)


# The parts of the art pack Blue Marble (ArtPacks.h, by the same names): what the player reads of each. Off
# until turned on, and kept in profile.ini for every game.
ART_PARTS = (
	('artGround', u'Ground and sea', u'The land and the sea, made from NASA\'s pictures of the Earth.'),
	('artRivers', u'Rivers and oases', u'The rivers and oases in the colours of Blue Marble\'s ground.'),
	('artDetails', u'Trees, farms, resources and railroads', u'The trees, the farms\' crops, some resources, the aqueduct and the railroads.'),
	('artClouds', u'Clouds', u'The clouds of the globe view.'),
	('artBackgrounds', u'Menu, loading and Civilopedia backgrounds', u'The pictures behind the main menu, the loading '
		u'screens and the Civilopedia. A screen that is open shows them when it is opened again.'),
	('artLeaders', u'Leaders', u'The leaders in twice the detail, and their small pictures.'),
	('artCursors', u'Mouse pointer', u'Blue Marble\'s own mouse pointer, in a game.'),
	('artTheme', u'Fonts and colours', u'The interface in another font, with light text and olive windows. A mod with an '
		u'interface theme of its own keeps that one.'),
)
_ART_KEYS = tuple(p[0] for p in ART_PARTS)


def _fresh():
	"""A new profile's options."""
	fresh = {
		'name': 'openciv4',
		'volume': dict((v, _VOLUME_STOPS) for v in _VOLUMES),
		'nosound': dict((v, False) for v in _VOLUMES),
		'graphic': {},
		'player': {},
		'clock': False, 'hours24': False,
		'graphicsLevel': 0, 'renderQuality': 0, 'globeView': 0, 'movieQuality': 0, 'mainMenu': 0, 'antiAliasing': 0, 'uiScale': 0,
		'speakers': '', 'musicPath': '', 'voice': False, 'captureVolume': 67, 'playbackVolume': 67,
		'wasdPan': False, 'leftDragPan': False, 'autoEndTurn': False, 'edgeScroll': True, 'cityOneClick': False, 'keepAttacker': False, 'quickEnemyMoves': False, 'fightCameraAttack': False, 'fightCameraDefence': False,
		'macKeys': sys.platform == 'darwin', # (the option Mac keys: on by default on macOS)
		'grid': False, 'map': False, 'yields': False, 'scores': True,
		'language': 0,
	}
	for k in _INI_FLAGS + _SPEED_FLAGS:
		fresh[k] = False
	for k, v in _INI_NUMBERS:
		fresh[k] = v
	fresh['renderScale'] = 0
	for g in _TEXTURE_GROUPS:
		fresh[g[0]] = 0
	for k in _ART_KEYS:
		fresh[k] = False
	return fresh

_profile = _fresh()
_TOGGLES = ('grid', 'map', 'yields', 'scores') # (CyUserProfile's getGrid, getMap, getYields, getScores)


def _path():
	try:
		return oc4host.profile_path()
	except Exception:
		return ''


try:
	_unicode = unicode
except NameError: # (Python 3, as the tests run it: str is text)
	_unicode = None


def _utf8(s):
	"""Text as UTF-8 bytes, as the profile keeps it (Python 2's str(u'...') fails on what isn't ASCII).
	Bytes that aren't UTF-8 are taken as latin-1: the game's CvOptionsScreenCallbackInterface.py gives a
	new profile's name so."""
	if _unicode is None:
		return str(s)
	if isinstance(s, _unicode):
		return s.encode('utf-8')
	s = str(s)
	try:
		s.decode('utf-8')
		return s
	except UnicodeDecodeError:
		return s.decode('latin-1').encode('utf-8')


def _fs(path):
	"""A path as the file system calls take it: unicode, so that Windows opens it by its wide name,
	not in the system's code page (bytes that aren't UTF-8 are latin-1)."""
	if _unicode is None or isinstance(path, _unicode):
		return path
	try:
		return path.decode('utf-8')
	except UnicodeDecodeError:
		return path.decode('latin-1')


def _bytes(text):
	"""Text as the files keep it: UTF-8, whatever the system's code page."""
	return text if _unicode is not None and not isinstance(text, _unicode) else text.encode('utf-8')


def _textLine(line):
	"""A line read from a file (bytes) as the profile keeps text: Python 2's UTF-8 str as it is,
	Python 3's str decoded."""
	return line if _unicode is not None else line.decode('utf-8', 'replace')


def _write(path, text):
	"""Writes the file whole or not at all: to a file beside it first, then over it (a crash while
	writing leaves the old file). In UTF-8, not the system's code page."""
	path = _fs(path)
	tmp = path + '.tmp'
	f = open(tmp, 'wb')
	try:
		f.write(_bytes(text))
	finally:
		f.close()
	try:
		os.rename(tmp, path)
	except OSError:
		# (Windows: no rename over a file that is there)
		os.remove(path)
		os.rename(tmp, path)


# The profile's form: 2 since the player options are the player's choices (before, the options
# screen wrote every player option it had shown, those it had never read as off).
_VERSION = 2
# (the options CIV4PlayerOptionInfos.xml has on: advisor pop-ups, Sid's tips, Wait at End of Turn)
_DEFAULTS_ON = (0, 1, 2)


# ---------------------------------------------------------------- the profiles

# As the original keeps its profiles, one file each (Profiles\<name>.pfl) and the one loaded at
# start named by CivilizationIV.ini's UserProfile: Profiles/<name>.ini beside profile.ini, each
# with the options the original keeps in a profile (the Game, Graphics, Audio and Other tabs' and
# the minimap's toggles). profile.ini keeps the rest, the same whichever profile is loaded:
# UserProfile=<name> and OpenCiv4's own options (the keys in _GLOBAL; the ini's settings too). A
# profile.ini from before (every option in it) is the profile "openciv4"'s first file.
_GLOBAL = ('UserProfile', 'wasdPan', 'leftDragPan', 'autoEndTurn', 'edgeScroll', 'cityOneClick', 'keepAttacker', 'quickEnemyMoves', 'fightCameraAttack', 'fightCameraDefence', 'macKeys', 'language') + _INI_FLAGS + _SPEED_FLAGS + tuple(k for k, v in _INI_NUMBERS) + _ART_KEYS + ('renderScale',) + tuple(g[0] for g in _TEXTURE_GROUPS)
_DEFAULT_NAME = 'openciv4'
_BAD = '\\/:*?"<>|'


def _isGlobal(key):
	return key.split('.')[0] in _GLOBAL


def _profilesDir():
	path = _fs(_path())
	return os.path.join(os.path.dirname(path), u'Profiles') if path else u''


def _fileName(name):
	"""The profile's file (a name the file system cannot have: None)."""
	name = _utf8(name).strip()
	if not name or name in ('.', '..') or [c for c in name if c in _BAD or ord(c) < 32]:
		return None
	folder = _profilesDir()
	return os.path.join(folder, _fs(name) + u'.ini') if folder else None


def _profileNames():
	"""The profiles there are (their files'), sorted as the original lists them."""
	folder = _profilesDir()
	try:
		names = [_utf8(f[:-4]) for f in os.listdir(folder) if f.lower().endswith('.ini') and os.path.isfile(os.path.join(folder, f))]
	except OSError:
		names = []
	return sorted(names, key=lambda n: n.lower())


def _resetProfile():
	"""The profile's options as a new profile has them (the global ones kept)."""
	keep = dict((k, _profile[k]) for k in _GLOBAL if k in _profile)
	_profile.clear()
	_profile.update(_fresh())
	_profile.update(keep)


def _load():
	"""At start: profile.ini, then the profile it names (an older profile.ini's own options over it)."""
	path = _path()
	if not path:
		return
	_computer['firstStart'] = not os.path.isfile(path)
	legacy = _read(path, _isGlobal, True)
	name = _profile.get('UserProfile') or legacy.get('name') or _DEFAULT_NAME
	_profile['name'] = name
	own = _fileName(name)
	if own and os.path.isfile(own):
		_read(own, lambda key: not _isGlobal(key))
		_profile['name'] = name
	if legacy:
		_read(path, lambda key: not _isGlobal(key))
		_profile['name'] = name
		_save()


def _read(path, which, others=False):
	"""Reads the options in the file for which which(key) holds; with others, returns the rest's
	(key: value) without taking them."""
	rest = {}
	try:
		f = open(_fs(path), 'rb')
	except IOError:
		return rest
	version = 1
	player = False
	try:
		for line in f:
			line = _textLine(line)
			if '=' not in line:
				continue
			key, value = line.strip().split('=', 1)
			parts = key.split('.')
			if key == 'version':
				try:
					version = int(value)
				except ValueError:
					pass
				continue
			if not which(key):
				if others:
					rest[key] = value
				continue
			player = player or parts[0] == 'player'
			try:
				if parts[0] == 'UserProfile':
					_profile['UserProfile'] = value
				elif parts[0] in ('volume',) and parts[1] in _VOLUMES:
					_profile['volume'][parts[1]] = max(0, min(_VOLUME_STOPS, int(value)))
				elif parts[0] == 'nosound' and parts[1] in _VOLUMES:
					_profile['nosound'][parts[1]] = value == '1'
				elif parts[0] in ('graphic', 'player'):
					_profile[parts[0]][int(parts[1])] = value == '1'
				elif parts[0] in ('clock', 'hours24', 'voice', 'wasdPan', 'leftDragPan', 'autoEndTurn', 'edgeScroll', 'cityOneClick', 'keepAttacker', 'quickEnemyMoves', 'fightCameraAttack', 'fightCameraDefence', 'macKeys') + _TOGGLES:
					_profile[parts[0]] = value == '1'
				elif parts[0] in ('graphicsLevel', 'renderQuality', 'globeView', 'movieQuality', 'mainMenu', 'antiAliasing', 'uiScale', 'captureVolume', 'playbackVolume'):
					_profile[parts[0]] = int(value)
				elif parts[0] in ('name', 'speakers', 'musicPath'):
					_profile[parts[0]] = value
				elif parts[0] in _INI_FLAGS + _SPEED_FLAGS + _ART_KEYS:
					_profile[parts[0]] = value == '1'
				elif parts[0] in [g[0] for g in _TEXTURE_GROUPS]:
					_profile[parts[0]] = 1 if value == '1' else 0
				elif parts[0] == 'renderScale':
					_profile['renderScale'] = max(0, min(len(_RENDER_SCALES) - 1, int(value)))
				elif parts[0] == 'language' or parts[0] in dict(_INI_NUMBERS):
					_profile[parts[0]] = max(0, int(value))
			except (ValueError, IndexError):
				pass
	finally:
		f.close()
	# A profile the old options screen wrote: an option that is on by default and off there was
	# most likely never chosen (the screen showed it off), so it is the default again, once. (With
	# Wait at End of Turn off the game core ends a turn by itself after a unit moved.)
	if player and version < _VERSION:
		for i in _DEFAULTS_ON:
			if _profile['player'].get(i) is False:
				del _profile['player'][i]
	return rest


def _save(name=None):
	"""The options kept: the profile's in its file (the loaded one's, or under name), the rest in
	profile.ini. A profile with no name (while one is deleted) is not written, as the original's."""
	path = _path()
	if not path:
		return False
	if name is None:
		name = _profile['name']
	lines = _lines()
	own = _fileName(name)
	ok = False
	if own:
		try:
			if not os.path.isdir(os.path.dirname(own)):
				os.makedirs(os.path.dirname(own))
			_write(own, '\n'.join(['version=%d' % _VERSION] + [l for l in lines if not _isGlobal(l.split('=', 1)[0])]) + '\n')
			ok = True
		except (IOError, OSError):
			pass
	if name == _profile['name']:
		_profile['UserProfile'] = name
	try:
		_write(path, '\n'.join(['version=%d' % _VERSION, 'UserProfile=%s' % _profile.get('UserProfile', '')] +
			[l for l in lines if _isGlobal(l.split('=', 1)[0])]) + '\n')
	except (IOError, OSError):
		pass
	return ok


def _lines():
	lines = []
	for key in ('name', 'speakers', 'musicPath'):
		lines.append('%s=%s' % (key, _profile[key]))
	for key in ('clock', 'hours24', 'voice', 'wasdPan', 'leftDragPan', 'autoEndTurn', 'edgeScroll', 'cityOneClick', 'keepAttacker', 'quickEnemyMoves', 'fightCameraAttack', 'fightCameraDefence', 'macKeys') + _TOGGLES:
		lines.append('%s=%d' % (key, 1 if _profile[key] else 0))
	for key in ('graphicsLevel', 'renderQuality', 'globeView', 'movieQuality', 'mainMenu', 'antiAliasing', 'uiScale', 'captureVolume', 'playbackVolume'):
		lines.append('%s=%d' % (key, _profile[key]))
	for v in _VOLUMES:
		lines.append('volume.%s=%d' % (v, _profile['volume'][v]))
		lines.append('nosound.%s=%d' % (v, 1 if _profile['nosound'][v] else 0))
	for kind in ('graphic', 'player'):
		for i, on in sorted(_profile[kind].items()):
			lines.append('%s.%d=%d' % (kind, i, 1 if on else 0))
	for key in _INI_FLAGS + _SPEED_FLAGS + _ART_KEYS:
		lines.append('%s=%d' % (key, 1 if _profile[key] else 0))
	for key in ('language', 'renderScale') + tuple(g[0] for g in _TEXTURE_GROUPS) + tuple(k for k, v in _INI_NUMBERS):
		lines.append('%s=%d' % (key, _profile[key]))
	return lines


def _applyGraphics():
	"""The graphic options the profile has, to the host (the game core and the window ask it)."""
	_applyIniOptions()
	try:
		oc4host.reset_graphic_options()
		for i, on in _profile['graphic'].items():
			oc4host.set_graphic_option(int(i), bool(on))
	except Exception:
		pass
	_applyPlayerOptions()
	# (each on its own: a host without one of them, or one that fails, still gets the rest)
	for call, args in (('set_ui_scale', (_profile['uiScale'],)),
			('set_graphic_levels', (_profile['movieQuality'], _AA_SAMPLES[min(max(_profile['antiAliasing'], 0), len(_AA_SAMPLES) - 1)])),
			('set_globe_quality', (min(max(_profile['globeView'], 0), 2),)),
			('set_wasd_pan', (_profile['wasdPan'],)), ('set_auto_end_turn', (_profile['autoEndTurn'],)),
			('set_edge_scroll', (_profile['edgeScroll'],)), ('set_city_one_click', (_profile['cityOneClick'],)),
			('set_left_drag_pan', (_profile['leftDragPan'],)), ('set_keep_attacker', (_profile['keepAttacker'],))):
		try:
			getattr(oc4host, call)(*args)
		except Exception:
			pass
	try:
		oc4host.set_quick_enemy_moves(_profile['quickEnemyMoves'])
	except Exception:
		pass
	try:
		oc4host.set_fight_camera(_profile['fightCameraAttack'], _profile['fightCameraDefence'])
	except Exception:
		pass
	try:
		oc4host.set_mac_keys(_profile['macKeys']) # (on its own: a host without one of the above still gets it)
	except Exception:
		pass
	_applyArt()


# ---------------------------------------------------------------- Blue Marble

ART_FORM = 'Oc4ArtForm'


def _artThere():
	"""The parts of the art pack that is installed; none without it."""
	try:
		there = [str(p) for p in oc4host.art_parts()]
	except Exception:
		return ()
	return tuple(p for p in ART_PARTS if p[0] in there)


def _applyArt():
	try:
		oc4host.set_art_parts([k for k in _ART_KEYS if _profile[k]])
	except Exception:
		pass


def artOn():
	return [k for k in _ART_KEYS if _profile[k]]


def setArt(on):
	"""These parts on, the others off (the main menu's Blue Marble page)."""
	for k in _ART_KEYS:
		_profile[k] = k in on
	_save()
	_applyArt()


def handleArtClicked(args):
	"""A part's check box: the map shows it at once."""
	_profile[str(args[1])] = bool(args[0])
	_save()
	_applyArt()
	return 1


def _setArt(on):
	for key, label, tip in _artThere():
		_profile[key] = on
		if _state['ctrl'] is not None:
			_state['ctrl'].setValue('Oc4Art' + key, on)
	_save()
	_applyArt()
	return 1


def handleArtAll(args): return _setArt(True)
def handleArtReset(args): return _setArt(False)


def _applyToggles():
	"""The minimap's toggles as the profile has them, to the host (a new game, a loaded one and
	the next start of the program all take them so)."""
	try:
		oc4host.load_map_toggles(*[bool(_profile[k]) for k in _TOGGLES])
	except Exception:
		pass


def setMapToggles(grid, bareMap, yields, scores):
	"""A toggle by the minimap switched (its button or its key; the host tells): kept at once."""
	now = dict(zip(_TOGGLES, (bool(grid), bool(bareMap), bool(yields), bool(scores))))
	if [_profile[k] for k in _TOGGLES] != [now[k] for k in _TOGGLES]:
		_profile.update(now)
		_save()


def _toggle(i):
	"""A minimap toggle as it is now (the profile's, without the host)."""
	try:
		return bool(oc4host.map_toggles()[i])
	except Exception:
		return bool(_profile[_TOGGLES[i]])


# W A S D panning (openciv4's own option, no game's): its check box on the options' Game tab,
# above the language; while it is on, Ctrl+Shift+W in the window turns it off (the host calls setWasdPan).
WASD_PAN_CHECKBOX = 'Oc4WasdPanCheckBox'
OC4_FORM = 'Oc4Form' # (the options' OpenCiv4 tab: openciv4's own options are there now, not on the Game tab)


def setWasdPan(on):
	"""Ctrl+Shift+W: the player's choice, kept."""
	_profile['wasdPan'] = bool(on)
	_save()
	ctrl = _state['ctrl']
	if ctrl is not None:
		ctrl.setValue(WASD_PAN_CHECKBOX, bool(on))


def handleWasdPanClicked(args):
	on = bool(args[0])
	_profile['wasdPan'] = on
	_save()
	try:
		oc4host.choose_wasd_pan(on)
	except Exception:
		pass
	return 1


def _wasdPanOn():
	try:
		return bool(oc4host.wasd_pan())
	except Exception:
		return _profile['wasdPan']


# Ending idle turns (openciv4's own option too): its check box under W A S D's; Ctrl+Shift+E in
# the window changes it as well (the host calls setAutoEndTurn).
AUTO_END_TURN_CHECKBOX = 'Oc4AutoEndTurnCheckBox'


def setAutoEndTurn(on):
	"""Ctrl+Shift+E: the player's choice, kept."""
	_profile['autoEndTurn'] = bool(on)
	_save()
	ctrl = _state['ctrl']
	if ctrl is not None:
		ctrl.setValue(AUTO_END_TURN_CHECKBOX, bool(on))


def handleAutoEndTurnClicked(args):
	on = bool(args[0])
	_profile['autoEndTurn'] = on
	_save()
	try:
		oc4host.choose_auto_end_turn(on)
	except Exception:
		pass
	return 1


def _autoEndTurnOn():
	try:
		return bool(oc4host.auto_end_turn())
	except Exception:
		return _profile['autoEndTurn']


# Edge scrolling (openciv4's own option, on by default as in the original): its check box under
# the others on the OpenCiv4 tab.
EDGE_SCROLL_CHECKBOX = 'Oc4EdgeScrollCheckBox'


def handleEdgeScrollClicked(args):
	on = bool(args[0])
	_profile['edgeScroll'] = on
	_save()
	try:
		oc4host.choose_edge_scroll(on)
	except Exception:
		pass
	return 1


def _edgeScrollOn():
	try:
		return bool(oc4host.edge_scroll())
	except Exception:
		return _profile['edgeScroll']


# Opening a city with one click (openciv4's own option, off: the original opens a city with a double
# click on it or its name bar, and one click on the bar selects it).
CITY_ONE_CLICK_CHECKBOX = 'Oc4CityOneClickCheckBox'


def handleCityOneClickClicked(args):
	on = bool(args[0])
	_profile['cityOneClick'] = on
	_save()
	try:
		oc4host.set_city_one_click(on)
	except Exception:
		pass
	return 1


def _cityOneClickOn():
	try:
		return bool(oc4host.city_one_click())
	except Exception:
		return _profile['cityOneClick']


# After an attack, the camera and the selection stay on the unit that attacked (openciv4's own
# option, off by default: the original selects the next unit and looks at it as soon as the
# battle ends): its check box on the OpenCiv4 tab.
KEEP_ATTACKER_CHECKBOX = 'Oc4KeepAttackerCheckBox'


def handleKeepAttackerClicked(args):
	on = bool(args[0])
	_profile['keepAttacker'] = on
	_save()
	try:
		oc4host.set_keep_attacker(on)
	except Exception:
		pass
	return 1


def _keepAttackerOn():
	try:
		return bool(oc4host.keep_attacker())
	except Exception:
		return _profile['keepAttacker']


# The left mouse button alone drags the map (openciv4's own option, off by default: the original's
# map is dragged with both buttons held): its check box on the OpenCiv4 tab.
LEFT_DRAG_PAN_CHECKBOX = 'Oc4LeftDragPanCheckBox'


def handleLeftDragPanClicked(args):
	on = bool(args[0])
	_profile['leftDragPan'] = on
	_save()
	try:
		oc4host.set_left_drag_pan(on)
	except Exception:
		pass
	return 1


def _leftDragPanOn():
	try:
		return bool(oc4host.left_drag_pan())
	except Exception:
		return _profile['leftDragPan']


# Quick enemy moves (openciv4's own option, off as the original has none): the other civilizations'
# moves the Show Enemy / Friendly Moves options show come at about half the time, the camera still
# on each.
QUICK_ENEMY_MOVES_CHECKBOX = 'Oc4QuickEnemyMovesCheckBox'


def handleQuickEnemyMovesClicked(args):
	on = bool(args[0])
	_profile['quickEnemyMoves'] = on
	_save()
	try:
		oc4host.set_quick_enemy_moves(on)
	except Exception:
		pass
	return 1


def _quickEnemyMovesOn():
	try:
		return bool(oc4host.quick_enemy_moves())
	except Exception:
		return _profile['quickEnemyMoves']


# The camera pans to a quick fight (openciv4's own options, both off as in the original: with Quick
# Combat on, CvUnit::updateCombat looks at no fight): one for your attacks, one for attacks on you,
# the user's choice 2026-12-29 (Interface::lookAtQuickFight). Their words in the five languages of
# the Game tab's Language (English, French, German, Italian, Spanish), each with its tooltip; the
# original's names of the two Quick Combat options as its CIV4GameTextInfos.xml has them.
FIGHT_CAMERA_ATTACK_CHECKBOX = 'Oc4FightCameraAttackCheckBox'
FIGHT_CAMERA_DEFENCE_CHECKBOX = 'Oc4FightCameraDefenceCheckBox'
_FIGHT_CAMERA_WORDS = {
	'attack': (
	(u'With Quick Combat (Offense), pan the camera to the fight',
		u'When your unit attacks with Quick Combat (Offense) on, the camera moves to the fight without zooming in, and stays half a second after it so you see who won. Off, as in the original game, the camera does not go to quick fights.'),
	(u'Avec Combat rapide (Attaque), centrer la cam\u00e9ra sur le combat',
		u'Quand votre unit\u00e9 attaque avec Combat rapide (Attaque), la cam\u00e9ra se d\u00e9place sur le combat sans zoomer et y reste une demi-seconde pour que vous voyiez le vainqueur. D\u00e9sactiv\u00e9, comme dans le jeu original, la cam\u00e9ra ne va pas aux combats rapides.'),
	(u'Bei Schneller Kampf (Offensive) die Kamera zum Kampf schwenken',
		u'Wenn Ihre Einheit mit Schneller Kampf (Offensive) angreift, schwenkt die Kamera ohne Zoom zum Kampf und bleibt eine halbe Sekunde dort, damit Sie den Sieger sehen. Aus, wie im Originalspiel, geht die Kamera nicht zu schnellen K\u00e4mpfen.'),
	(u'Con Combattimento rapido (Offensivo), sposta la visuale sul combattimento',
		u'Quando la tua unit\u00e0 attacca con Combattimento rapido (Offensivo), la visuale si sposta sul combattimento senza zoom e ci resta mezzo secondo, cos\u00ec vedi chi ha vinto. Disattivato, come nel gioco originale, la visuale non va ai combattimenti rapidi.'),
	(u'Con Combate r\u00e1pido (ataque), centrar la c\u00e1mara en el combate',
		u'Cuando tu unidad ataca con Combate r\u00e1pido (ataque), la c\u00e1mara se mueve al combate sin acercarse y se queda medio segundo para que veas qui\u00e9n gan\u00f3. Desactivado, como en el juego original, la c\u00e1mara no va a los combates r\u00e1pidos.'),
	),
	'defence': (
	(u'With Quick Combat (Defense), pan the camera to the fight',
		u'When another civilization attacks your units with Quick Combat (Defense) on, the camera moves to the fight without zooming in, and its turn waits half a second so you see who won. In multiplayer nothing waits. Off, as in the original game, the camera does not go to quick fights.'),
	(u'Avec Combat rapide (D\u00e9fense), centrer la cam\u00e9ra sur le combat',
		u'Quand une autre civilisation attaque vos unit\u00e9s avec Combat rapide (D\u00e9fense), la cam\u00e9ra se d\u00e9place sur le combat sans zoomer et son tour attend une demi-seconde pour que vous voyiez le vainqueur. En multijoueur, rien n\'attend. D\u00e9sactiv\u00e9, comme dans le jeu original, la cam\u00e9ra ne va pas aux combats rapides.'),
	(u'Bei Schneller Kampf (Defensive) die Kamera zum Kampf schwenken',
		u'Wenn eine andere Zivilisation Ihre Einheiten mit Schneller Kampf (Defensive) angreift, schwenkt die Kamera ohne Zoom zum Kampf, und ihr Zug wartet eine halbe Sekunde, damit Sie den Sieger sehen. Im Mehrspielermodus wartet nichts. Aus, wie im Originalspiel, geht die Kamera nicht zu schnellen K\u00e4mpfen.'),
	(u'Con Combattimento rapido (Difensivo), sposta la visuale sul combattimento',
		u'Quando un\'altra civilt\u00e0 attacca le tue unit\u00e0 con Combattimento rapido (Difensivo), la visuale si sposta sul combattimento senza zoom e il suo turno attende mezzo secondo, cos\u00ec vedi chi ha vinto. In multigiocatore non si attende nulla. Disattivato, come nel gioco originale, la visuale non va ai combattimenti rapidi.'),
	(u'Con Combate r\u00e1pido (defensa), centrar la c\u00e1mara en el combate',
		u'Cuando otra civilizaci\u00f3n ataca tus unidades con Combate r\u00e1pido (defensa), la c\u00e1mara se mueve al combate sin acercarse y su turno espera medio segundo para que veas qui\u00e9n gan\u00f3. En multijugador no se espera nada. Desactivado, como en el juego original, la c\u00e1mara no va a los combates r\u00e1pidos.'),
	),
}


def _fightCameraWords(kind):
	words = _FIGHT_CAMERA_WORDS[kind]
	return words[min(max(int(_profile.get('language', 0)), 0), len(words) - 1)]


def _setFightCamera():
	try:
		oc4host.set_fight_camera(_profile['fightCameraAttack'], _profile['fightCameraDefence'])
	except Exception:
		pass


def handleFightCameraAttackClicked(args):
	_profile['fightCameraAttack'] = bool(args[0])
	_save()
	_setFightCamera()
	return 1


def handleFightCameraDefenceClicked(args):
	_profile['fightCameraDefence'] = bool(args[0])
	_save()
	_setFightCamera()
	return 1


def _fightCameraOn(index, key):
	try:
		return bool(oc4host.fight_camera()[index])
	except Exception:
		return _profile[key]


# Mac keys (openciv4's own option, on by default on macOS): the game's keys macOS takes first or a Mac
# keyboard has not, moved to keys a Mac sends (src/render/KeyMap.h). Its tab, Mac keys, shows only on
# macOS: the check box, and those keys with what to press instead.
MAC_KEYS_FORM = 'Oc4MacKeysForm'
MAC_KEYS_CHECKBOX = 'Oc4MacKeysCheckBox'
# (the game's key, what it does, what to press on a Mac, and why; True: only with the option on)
MAC_KEYS = (
	(u'F11', u'globe view', u'Cmd+Shift+G', u'macOS has F11 for Show Desktop', True),
	(u'Ctrl+Left / Right', u'turn the camera', u'Cmd+Left / Right', u'macOS has them for Spaces', True),
	(u'Ctrl+key', u'save, World Builder, ...', u'Cmd or Ctrl', u'Cmd+Q, H and M stay macOS\'s', True),
	(u'Insert', u'select the city', u'Cmd+I', u'A Mac has no Insert key', True),
	(u'Numpad 8 2 4 6', u'move the units', u'Option+arrows', u'No diagonals', True),
	(u'F1 ... F12', u'advisors, Civilopedia', u'Fn+F1 ... F12', u'Without Fn: the media keys', False),
	(u'Alt+key', u'go to all, BUG\'s dot map, ...', u'Option+key', u'', False),
	(u'Home / End', u'next / previous city', u'Fn+Left / Fn+Right', u'', False),
	(u'Delete', u'delete the unit', u'Fn+Delete', u'Delete alone is Backspace: cancel orders', False),
	(u'/ and \\', u'cycle workers, last unit', u'their US places', u'Danish: - and \'', False),
)


def handleMacKeysClicked(args):
	on = bool(args[0])
	_profile['macKeys'] = on
	_save()
	try:
		oc4host.set_mac_keys(on)
	except Exception:
		pass
	return 1


def handleMacKeysReset(args):
	"""Restore Defaults on the Mac keys tab: Mac keys as a new profile has it (on on macOS), as the
	game's button does for its own tab (CvOptionsScreenCallbackInterface: resetOptions, refresh,
	saveProfile)."""
	_profile['macKeys'] = _fresh()['macKeys']
	_save()
	try:
		oc4host.set_mac_keys(_profile['macKeys'])
	except Exception:
		pass
	ctrl = _state['ctrl']
	if ctrl is not None:
		ctrl.setValue(MAC_KEYS_CHECKBOX, bool(_profile['macKeys']))
	return 1


def _macKeysOn():
	try:
		return bool(oc4host.mac_keys())
	except Exception:
		return _profile['macKeys']


# CivilizationIV.ini's settings (see _INI_FLAGS): check boxes and number boxes on the OpenCiv4 tab.
NO_TECH_SPLASH_CHECKBOX = 'Oc4NoTechSplashCheckBox'
NO_EVENT_MESSAGES_CHECKBOX = 'Oc4NoEventMessagesCheckBox'
OPENCIV4_AUTOSAVES_CHECKBOX = 'Oc4AutoSavesCheckBox'
CHEAT_MODE_CHECKBOX = 'Oc4CheatModeCheckBox'
DRAW_HIDDEN_CHECKBOX = 'Oc4DrawHiddenCheckBox'
_xmlFieldOfView = [None] # (GlobalDefines.xml's, before the profile's replaced it)


def _applyIniOptions():
	try:
		oc4host.set_ini_options(_profile['noTechSplash'], _profile['noEventMessages'], _profile['autoSaveInterval'],
			_profile['autoSavesKept'], _profile['openciv4AutoSaves'], _profile['maxFrameRate'])
		oc4host.set_cheat_mode(_profile['cheatMode'])
	except Exception:
		pass
	try:
		oc4host.set_speed_options(_profile['drawHidden'])
	except Exception:
		pass
	try:
		oc4host.set_render_scale(_RENDER_SCALES[_profile['renderScale']])
	except Exception:
		pass
	_applyHalfTextures()
	if _gameStarted[0]:
		_applyFieldOfView()


_gameStarted = [False] # (before, the game core has no defines to read)


def gameStarted():
	"""The host: a game has started (GlobalDefines.xml read); the profile's field of view now."""
	_gameStarted[0] = True
	_applyFieldOfView()
	if _computer['note']:
		note, _computer['note'] = _computer['note'], u''
		try:
			_cpe.CyInterface().addImmediateMessage(note, '')
		except Exception:
			pass


def _applyFieldOfView():
	"""FIELD_OF_VIEW: a non-zero one replaces GlobalDefines.xml's, as the ini's does (BUG's slider
	on the map may change it again later)."""
	try:
		gc = _cpe.CyGlobalContext()
		fov = _profile['fieldOfView']
		if fov > 0:
			if _xmlFieldOfView[0] is None:
				_xmlFieldOfView[0] = gc.getDefineFLOAT('FIELD_OF_VIEW')
			gc.setDefineFLOAT('FIELD_OF_VIEW', float(fov))
		elif _xmlFieldOfView[0] is not None:
			gc.setDefineFLOAT('FIELD_OF_VIEW', float(_xmlFieldOfView[0]))
			_xmlFieldOfView[0] = None
	except Exception:
		pass


# The OpenCiv4 tab's options: its check boxes with their profile keys, then its number boxes'
# (Oc4Edit<key>), which Restore Defaults on that tab sets back to a new profile's.
_OC4_TAB_CHECKBOXES = ((WASD_PAN_CHECKBOX, 'wasdPan'), (LEFT_DRAG_PAN_CHECKBOX, 'leftDragPan'), (AUTO_END_TURN_CHECKBOX, 'autoEndTurn'), (EDGE_SCROLL_CHECKBOX, 'edgeScroll'),
	(CITY_ONE_CLICK_CHECKBOX, 'cityOneClick'), (KEEP_ATTACKER_CHECKBOX, 'keepAttacker'), (QUICK_ENEMY_MOVES_CHECKBOX, 'quickEnemyMoves'),
	(FIGHT_CAMERA_ATTACK_CHECKBOX, 'fightCameraAttack'), (FIGHT_CAMERA_DEFENCE_CHECKBOX, 'fightCameraDefence'),
	(NO_TECH_SPLASH_CHECKBOX, 'noTechSplash'), (NO_EVENT_MESSAGES_CHECKBOX, 'noEventMessages'), (OPENCIV4_AUTOSAVES_CHECKBOX, 'openciv4AutoSaves'),
	(CHEAT_MODE_CHECKBOX, 'cheatMode'), (DRAW_HIDDEN_CHECKBOX, 'drawHidden'))


def handleOc4Reset(args):
	"""Restore Defaults on the OpenCiv4 tab: OpenCiv4's options as a new profile has them, as the
	game's button does for its own tab's (CvOptionsScreenCallbackInterface: resetOptions, refresh,
	saveProfile); the other tabs' are kept."""
	fresh = _fresh()
	for name, key in _OC4_TAB_CHECKBOXES:
		_profile[key] = fresh[key]
	for key, default in _INI_NUMBERS:
		_profile[key] = fresh[key]
	_profile['renderScale'] = fresh['renderScale']
	for g in _TEXTURE_GROUPS:
		_profile[g[0]] = fresh[g[0]]
	_profile['graphic'][_lowResIndex()] = False
	_save()
	_applyGraphics()
	ctrl = _state['ctrl']
	if ctrl is not None:
		for name, key in _OC4_TAB_CHECKBOXES:
			ctrl.setValue(name, bool(_profile[key]))
		for key, default in _INI_NUMBERS:
			ctrl.setText('Oc4Edit' + key, str(_profile[key]))
		ctrl.setValue(RENDER_SCALE_DROPDOWN, _profile['renderScale'])
		for g in _TEXTURE_GROUPS:
			ctrl.setValue('Oc4Texture' + g[0], _profile[g[0]])
	return 1


def handleIniFlagClicked(args):
	"""One of the ini's check boxes (its argument the profile's key)."""
	_profile[str(args[1])] = bool(args[0])
	_applyIniOptions()
	return 1


def _lowResIndex():
	try:
		return _graphicOption('LOWRES_TEXTURES')
	except Exception:
		return 9 # (its place in CIV4GraphicOptionInfos.xml)


def _lowResOn():
	# (off when the profile has none: CIV4GraphicOptionInfos.xml's bDefault 0. The XML itself is not
	# asked: this runs as the module loads, before the game core has read it)
	return bool(_profile['graphic'].get(_lowResIndex(), False))


def _followLowRes(before):
	"""After the Graphics tab or its level changed Low Resolution Textures: its three groups with it."""
	now = _lowResOn()
	if now != before:
		for key in _LOWRES_GROUPS:
			_profile[key] = 1 if now else 0


def _keepLowRes():
	"""The check box ticked while its three groups are all half, and its three half while it is
	ticked (a profile loaded with it ticked sets them)."""
	allHalf = all(_profile[key] for key in _LOWRES_GROUPS)
	if _lowResOn() and not allHalf:
		for key in _LOWRES_GROUPS:
			_profile[key] = 1
	elif allHalf and not _lowResOn():
		_profile['graphic'][_lowResIndex()] = True


def _loadingPicture():
	"""The game's loading screen's picture (as the main menu shows it: oc4menu._background), or ''."""
	for tag in ('MAINMENU_LOAD_BTS', 'MAINMENU_LOAD'):
		try:
			info = _cpe.CyArtFileMgr().getInterfaceArtInfo(tag)
			if info and info.getPath():
				return str(info.getPath())
		except Exception:
			pass
	return ''


def _applyHalfTextures():
	"""The texture groups at half size, to the host, with the loading screen's picture and line."""
	try:
		_keepLowRes()
		mask = 0
		for key, bit, name, tip in _TEXTURE_GROUPS:
			if _profile[key]:
				mask |= bit
		if mask == _sentHalf[0]:
			line = u''
		elif mask & ~_sentHalf[0]:
			line = u'Loading textures at half size...'
		else:
			line = u'Loading textures at full size...'
		oc4host.set_half_textures(mask, _loadingPicture() if line else '', line)
		_sentHalf[0] = mask
	except Exception:
		pass


def handleTextureChosen(args):
	"""One of the texture groups' drop-downs (its argument the profile's key): Full or 1/2. The
	original's check box follows its three groups."""
	key = str(args[1])
	_profile[key] = 1 if int(args[0]) else 0
	_profile['graphic'][_lowResIndex()] = all(_profile[k] for k in _LOWRES_GROUPS)
	_save()
	_applyGraphics()
	ctrl = _state['ctrl']
	if ctrl is not None:
		ctrl.setValue('GraphicOptionCheckbox_%d' % _lowResIndex(), _lowResOn())
	return 1


# ---------------------------------------------------------------- the computer's check

# What the graphics card and the screen are (the host's computerSeen, once the window has its card),
# the settings recommended for them, and whether this is OpenCiv4's first start here (no profile.ini
# yet): then they are taken, and the first game says so.
_computer = {'firstStart': False, 'seen': False, 'kind': 'unknown', 'name': u'', 'threads': 0, 'screenWidth': 0,
	'recommended': None, 'note': u''}
RECOMMEND_LABEL = 'Oc4ComputerLabel'
_KIND_NAMES = {'software': u'drawn by the processor, no graphics card', 'integrated': u'integrated graphics',
	'dedicated': u'a graphics card of its own', 'unknown': u'the browser does not say which card'}
_LEVEL_NAMES = (u'High', u'Medium', u'Low')


def _gpuKind(name, vendor, architecture, fallback):
	"""software, integrated, dedicated or unknown, by what the card says of itself. Our own rule: SDL's
	names (its SDL_PROP_GPU_DEVICE_NAME_STRING list) and WebGPU's vendors and architectures, read as
	names, not measured; a name it does not know is 'unknown'."""
	n, v, a = (name or '').lower(), (vendor or '').lower(), (architecture or '').lower()
	words = n.replace('(', ' ').replace(')', ' ').split()
	if fallback or any(w in n for w in ('llvmpipe', 'swiftshader', 'softpipe', 'microsoft basic render', 'basic display')):
		return 'software'
	if v == 'apple' or 'apple' in words:
		return 'dedicated' # (Apple's own chips share the memory, but draw as a card of their own does)
	if v == 'nvidia' or any(w in n for w in ('nvidia', 'geforce', 'quadro', 'rtx')):
		return 'dedicated'
	if 'arc' in words or (v == 'intel' and a.startswith('xe-hp')):
		return 'dedicated' # (Intel's Arc cards)
	if v == 'intel' or 'intel' in words:
		return 'integrated'
	if v in ('qualcomm', 'arm', 'imagination', 'apple-m') or any(w in n for w in ('adreno', 'mali', 'powervr')):
		return 'integrated'
	if v == 'amd' or 'amd' in words or 'radeon' in words:
		if 'rx' in words or any(w in n for w in (' pro w', 'firepro', 'vega 56', 'vega 64', 'radeon vii', 'r9 ')):
			return 'dedicated'
		if 'graphics' in words: # ("AMD Radeon(TM) Graphics", "Radeon Vega 8 Graphics": the processor's own)
			return 'integrated'
	return 'unknown'


def _recommend(kind, threads, screenWidth):
	"""The settings for such a computer: (Graphics Level 0 High, 1 Medium, 2 Low; Map resolution's
	index; anti-aliasing's index; the frame cap, 0 none). Our own rule (docs/potato-graphics-plan.md):
	a weak card or few threads lower the level; a large screen without a known strong card draws the
	map at half, which on the PN50's card at 3840 wide took 30.7 to 56.4 frames a second."""
	few = 0 < threads <= 4
	if kind == 'software':
		return (2, 2, 0, 30)
	if kind == 'integrated' or few:
		return (1, 1 if screenWidth > 1920 else 0, 0, 30 if few else 0)
	if kind == 'unknown':
		return (0, 1 if screenWidth > 2560 else 0, 0, 0)
	return (0, 0, 0, 0)


def _terrainOff(kind):
	"""High Detail Terrain off in the recommendation: for a computer with no graphics card of its own
	(drawn by the processor, or the processor's own graphics). Our own rule (the user's choice,
	2026-12-30): with it off the ground's mesh has a 16th of the points (docs/high-detail-terrain-plan.md)."""
	return kind in ('software', 'integrated')


def _recommendedText():
	r = _computer['recommended']
	if not r:
		return u''
	level, scale, aa, cap = r
	parts = [u'%s graphics' % _LEVEL_NAMES[level], u'the map at %s' % _RENDER_SCALE_NAMES[scale]]
	if cap:
		parts.append(u'at most %d frames a second' % cap)
	if _terrainOff(_computer['kind']):
		parts.append(u'High Detail Terrain off')
	return u', '.join(parts)


def _computerText():
	"""The tab's first line: what was seen."""
	if not _computer['seen']:
		return u'This computer: not checked yet.'
	card = _computer['name'] or u'graphics card'
	bits = [u'%s (%s)' % (card, _KIND_NAMES[_computer['kind']])]
	if _computer['threads']:
		bits.append(u'%d threads' % _computer['threads'])
	if _computer['screenWidth']:
		bits.append(u'a screen %d pixels wide' % _computer['screenWidth'])
	return u'This computer: %s.' % u', '.join(bits)


def _useRecommended():
	"""The recommended settings, taken: Graphics Level's preset (as the Graphics tab sets it), then the
	map's resolution, the anti-aliasing and the frame cap."""
	r = _computer['recommended']
	if not r:
		return
	level, scale, aa, cap = r
	_UserProfile().setGraphicsLevel(level)
	if _terrainOff(_computer['kind']):
		try:
			_profile['graphic'][_graphicOption('HIRES_TERRAIN')] = False
		except Exception:
			pass
	_profile['renderScale'] = scale
	_profile['antiAliasing'] = aa
	_profile['maxFrameRate'] = cap
	_save()
	_applyGraphics()


def computerSeen(name, vendor, architecture, fallback, threads, screenWidth, scripted=False):
	"""The host, once the window has its graphics card: what it and the screen are. On the first start
	the recommended settings are taken, and the first game says so; not in a scripted run (its pictures
	stay the same on every computer)."""
	try:
		u = lambda s: s.decode('utf-8', 'replace') if isinstance(s, bytes) and not isinstance(s, type(u'')) else s
		desc = u(name) or u' '.join(x for x in (u(vendor), u(architecture)) if x)
		_computer.update(seen=True, name=desc, threads=int(threads), screenWidth=int(screenWidth),
			kind=_gpuKind(u(name), u(vendor), u(architecture), bool(fallback)))
		_computer['recommended'] = _recommend(_computer['kind'], _computer['threads'], _computer['screenWidth'])
		if _computer['firstStart'] and not scripted:
			_computer['firstStart'] = False
			_useRecommended()
			_computer['note'] = u'OpenCiv4 chose settings for this computer: %s. Options, Graphics and OpenCiv4 tabs, to change them.' % _recommendedText()
	except Exception:
		pass


def handleUseRecommended(args):
	"""The OpenCiv4 tab's Use These button."""
	_useRecommended()
	ctrl = _state['ctrl']
	if ctrl is not None:
		ctrl.setValue(RENDER_SCALE_DROPDOWN, _profile['renderScale'])
		ctrl.setText('Oc4EditmaxFrameRate', str(_profile['maxFrameRate']))
		for g in _TEXTURE_GROUPS:
			ctrl.setValue('Oc4Texture' + g[0], _profile[g[0]])
	return 1


def handleRenderScaleChosen(args):
	"""Map resolution's drop-down: its choice's index."""
	_profile['renderScale'] = max(0, min(len(_RENDER_SCALES) - 1, int(args[0])))
	_applyIniOptions()
	return 1


def handleIniNumberTyped(args):
	"""One of the ini's number boxes, typed into (its argument the profile's key): digits only, an
	empty box 0."""
	digits = ''.join([c for c in u'%s' % (args[0],) if c in u'0123456789'])
	_profile[str(args[1])] = int(digits[:6]) if digits else 0
	_applyIniOptions()
	return 1


def _editTyped(w):
	"""oc4screens: an edit box typed into; one of the tab's, its callback with the text."""
	ctrl = _state['ctrl']
	if ctrl is None or not w.name.startswith('OptW'):
		return
	try:
		n = ctrl._nodes.get(int(w.name[4:]))
	except ValueError:
		return
	if n is None or n.kind != 'edit':
		return
	n.text = w.text
	_call(n, (w.text, n.callback[2] if n.callback else n.name))


def _applyPlayerOptions():
	"""The player options the profile has, to the host: the game core sends them to the active
	player at the start of every game, new or loaded, as the original's profile (a save's own are
	overwritten)."""
	try:
		oc4host.reset_player_options()
		for i, on in _profile['player'].items():
			oc4host.set_player_option(int(i), bool(on))
	except Exception:
		pass


def _syncPlayerOptions():
	"""The player options as the host has them now (a choice on the options screen goes to the
	game core, CyMessageControl().sendPlayerOption, and into the profile there), for the file."""
	try:
		for i in range(64):
			state = oc4host.player_option_state(i)
			if state:
				_profile['player'][i] = state == 2
	except Exception:
		pass


def _playerDefault(i):
	try:
		return bool(_cpe.CyGlobalContext().getPlayerOptionsInfoByIndex(int(i)).getDefault())
	except Exception:
		return False


# What the original's Graphics Level sets (CyUserProfile.setGraphicsLevel, measured in Wine): the
# graphic options it switches on and off, the render, globe and movie quality (0 high, 1 medium,
# 2 low) and the anti-aliasing (an index into 0, 2, 4, 8 samples; None: as it is).
_LEVEL_PRESETS = {
	0: ((), ('SINGLE_UNIT_GRAPHICS', 'FROZEN_ANIMATIONS', 'EFFECTS_DISABLED', 'GLOBE_VIEW_BUILDINGS_DISABLED', 'LOWRES_TEXTURES'), 0, None),
	1: (('SINGLE_UNIT_GRAPHICS', 'GLOBE_VIEW_BUILDINGS_DISABLED'), ('FROZEN_ANIMATIONS', 'EFFECTS_DISABLED', 'LOWRES_TEXTURES'), 1, 1),
	2: (('SINGLE_UNIT_GRAPHICS', 'FROZEN_ANIMATIONS', 'EFFECTS_DISABLED', 'GLOBE_VIEW_BUILDINGS_DISABLED', 'LOWRES_TEXTURES'), ('HIRES_TERRAIN',), 2, 0),
}


# The original's options OpenCiv4 does not do, by their controls' names on the options screen
# (CvOptionsScreen.py): Render Quality, which made no visible difference in the original either
# (each level alone, after a restart, on the PN50). (High Detail Terrain is done: the ground's mesh,
# a height every 1/16 plot or every 1/4. Globe Quality is done: the far ground's picture, MapView.)
_AA_SAMPLES = (0, 2, 4, 8) # the anti-aliasing drop-down's choices (CvOptionsScreen: 0, 2, 4, 8, 16), as the renderer does them
_NOT_DONE_TIP = u'OpenCiv4 does not implement this option.'


def _notDone():
	return set(('GraphicsQualityLabel', 'RenderQualityDropdownBox'))


def _graphicOption(name):
	return int(getattr(_cpe.GraphicOptionTypes, 'GRAPHICOPTION_' + name))


def _graphicDefault(i):
	"""The XML's default (CIV4GraphicOptionInfos), but full screen: OpenCiv4 starts in a window
	until it is chosen (the host's graphicOptionChosen); and High Detail Terrain, on as the
	original's High graphics level leaves it and as OpenCiv4 always drew the ground (our own
	choice; the XML says off)."""
	try:
		if int(i) == int(_cpe.GraphicOptionTypes.GRAPHICOPTION_FULLSCREEN):
			return False
		if int(i) == int(_cpe.GraphicOptionTypes.GRAPHICOPTION_HIRES_TERRAIN):
			return True
		return bool(_cpe.CyGlobalContext().getGraphicOptionsInfoByIndex(int(i)).getDefault())
	except Exception:
		return False


def _applyVolumes():
	"""The sounds as loud as the profile says (a kind without sound, or the master: none)."""
	gains = []
	for v in _VOLUMES:
		g = float(_profile['volume'][v]) / _VOLUME_STOPS
		if _profile['nosound'][v]:
			g = 0.0
		gains.append(g)
	try:
		oc4host.set_volumes(gains)
		oc4host.set_mono(_profile['speakers'] == _SPEAKERS[0])
		oc4host.set_music_folder(_profile['musicPath'])
	except Exception:
		pass


_deviceCache = {}


def _devices(recording):
	"""The system's microphones or outputs, by name (asked once a showing of the screen)."""
	if recording not in _deviceCache:
		try:
			_deviceCache[recording] = [n.decode('utf-8', 'replace') if isinstance(n, str) else n for n in oc4host.audio_devices(recording)]
		except Exception:
			_deviceCache[recording] = []
	return _deviceCache[recording]


def _deviceName(recording, i):
	names = _devices(recording)
	return names[int(i)] if 0 <= int(i) < len(names) else u''


def folderChosen(path):
	"""The folder the player chose in the system's dialog (Browse...): in the path box with Custom
	Music Folder ticked (the game's own updateMusicPath), and kept: their music plays from there."""
	if not path:
		return
	try:
		import CvScreensInterface
		CvScreensInterface.updateMusicPath((path.decode('utf-8', 'replace') if isinstance(path, str) else path,))
	except Exception:
		import traceback
		traceback.print_exc()
	_profile['musicPath'] = _utf8(path)
	_save()
	_applyVolumes()


_names = [] # (the profiles listed, loadProfileFileNames)
_clock = {'justOn': False}


class _UserProfile(object):
	"""CyUserProfile: the player's options (one profile, the host's file)."""

	def __getattr__(self, name):
		if name.startswith('__'):
			raise AttributeError(name)
		return lambda *args, **kwargs: 0

	# the profiles (Profiles/<name>.ini): the Other tab's list, Create New Profile, Delete Profile
	def getProfileName(self): return _profile['name']
	def setProfileName(self, s): _profile['name'] = _utf8(s)
	def loadProfileFileNames(self): _names[:] = _profileNames() or [_profile['name']]
	def getNumProfileFiles(self): return len(_names)
	def getProfileFileName(self, i):
		# (as the original's, a path the screen cuts the name from: after PROFILES\ and before the extension)
		i = int(i)
		return 'PROFILES\\%s.pfl' % (_names[i] if 0 <= i < len(_names) else _profile['name'])
	def isProfileFileExist(self, s):
		own = _fileName(s)
		return bool(own and os.path.isfile(own))
	def readFromFile(self, s):
		"""Loads the profile s (its file): its options, to the sounds, the map and the game core."""
		own = _fileName(s)
		if not own or not os.path.isfile(own):
			return False
		_resetProfile()
		_read(own, lambda key: not _isGlobal(key))
		_profile['name'] = _utf8(s)
		_save()
		_clock['justOn'] = True
		_applyVolumes()
		_applyGraphics()
		_applyPlayerOptions()
		toggles = globals().get('_applyToggles') # (the minimap's toggles, where they are kept)
		if toggles:
			toggles()
		return True
	def writeToFile(self, s): return _save(_utf8(s))
	def deleteProfileFile(self, s):
		"""Deletes the profile s's file; not the last one (a profile is always loaded)."""
		own = _fileName(s)
		if not own or not os.path.isfile(own) or len(_profileNames()) < 2:
			return False
		try:
			os.remove(own)
		except OSError:
			return False
		return True
	def resetOptions(self, eTab):
		if eTab == _cpe.TabGroupTypes.TABGROUP_GRAPHICS:
			_profile['graphic'].clear()
			_applyGraphics()
		elif eTab == _cpe.TabGroupTypes.TABGROUP_AUDIO:
			for v in _VOLUMES:
				_profile['volume'][v], _profile['nosound'][v] = _VOLUME_STOPS, False
			_applyVolumes()
		elif eTab == _cpe.TabGroupTypes.TABGROUP_GAME:
			# (the XML's defaults, to the profile and to the player in a game)
			_profile['player'].clear()
			_applyPlayerOptions()
			try:
				gc = _cpe.CyGlobalContext()
				for i in range(gc.getNumPlayerOptionInfos()):
					_cpe.CyMessageControl().sendPlayerOption(i, _playerDefault(i))
			except Exception:
				pass
		elif eTab == _cpe.TabGroupTypes.TABGROUP_CLOCK:
			_profile['clock'] = _profile['hours24'] = False

	# graphics
	def getGraphicOption(self, i): return _profile['graphic'].get(int(i), _graphicDefault(i))
	def setGraphicOption(self, i, b):
		before = _lowResOn()
		_profile['graphic'][int(i)] = bool(b)
		_followLowRes(before)
		_save()
		_applyGraphics()
	def getGraphicsLevel(self): return _profile['graphicsLevel']
	def setGraphicsLevel(self, i):
		# (the original's level is a preset of the others, as measured in it: see _LEVEL_PRESETS)
		before = _lowResOn()
		_profile['graphicsLevel'] = int(i)
		preset = _LEVEL_PRESETS.get(int(i))
		if preset:
			on, off, level, aa = preset
			for name in on:
				_profile['graphic'][_graphicOption(name)] = True
			for name in off:
				_profile['graphic'][_graphicOption(name)] = False
			_profile['renderQuality'] = _profile['globeView'] = _profile['movieQuality'] = level
			if aa is not None:
				_profile['antiAliasing'] = aa
		_followLowRes(before)
		_save()
		_applyGraphics()
	def getRenderQualityLevel(self): return _profile['renderQuality']
	def setRenderQualityLevel(self, i): _profile['renderQuality'] = int(i)
	# (the globe's, the movies' and the anti-aliasing's take effect at once; the original's globe
	# quality only after a restart)
	def getGlobeViewRenderLevel(self): return _profile['globeView']
	def setGlobeViewRenderLevel(self, i): _profile['globeView'] = int(i); _save(); _applyGraphics()
	def getMovieQualityLevel(self): return _profile['movieQuality']
	def setMovieQualityLevel(self, i): _profile['movieQuality'] = int(i); _save(); _applyGraphics()
	def getMainMenu(self): return _profile['mainMenu']
	def setMainMenu(self, i): _profile['mainMenu'] = int(i)
	def getAntiAliasing(self): return _profile['antiAliasing']
	def setAntiAliasing(self, i): _profile['antiAliasing'] = int(i); _save(); _applyGraphics()
	def getAntiAliasingMaxMultiSamples(self): return len(_AA_SAMPLES) - 1
	# (the map keeps the window's pixels: the resolution's choices are the interface's, which
	# takes effect at once)
	def getResolution(self):
		scale = _profile['uiScale']
		scales = _scales()
		return scales.index(scale) if scale in scales else 0
	def setResolution(self, i):
		scales = _scales()
		scale = scales[int(i)] if 0 <= int(i) < len(scales) else 0
		if scale != _profile['uiScale']:
			_profile['uiScale'] = scale
			_save()
			oc4host.set_ui_scale(scale)
	def getResolutionMaxModes(self): return len(_scales())
	def getResolutionString(self, i):
		scales = _scales()
		scale = scales[int(i)] if 0 <= int(i) < len(scales) else 0
		w, h = oc4host.ui_size_at(scale)
		return '%dx%d (%s)' % (w, h, '%d%%' % scale if scale else 'Auto')

	# the player's options (the profile's, the same in every game: the game core sends them to the
	# active player when a game starts or is loaded, and a choice sent from the screen comes back here)
	def getPlayerOption(self, i):
		try:
			state = oc4host.player_option_state(int(i))
			if state:
				return state == 2
		except Exception:
			pass
		return _profile['player'].get(int(i), _playerDefault(i))
	def setPlayerOption(self, i, b):
		_profile['player'][int(i)] = bool(b)
		try:
			oc4host.set_player_option(int(i), bool(b))
		except Exception:
			pass

	# sounds
	def getVolumeStops(self): return _VOLUME_STOPS
	def recalculateAudioSettings(self): _applyVolumes()
	def getMusicPath(self): return _profile['musicPath']
	def setMusicPath(self, s): _profile['musicPath'] = _utf8(s); _save(); _applyVolumes()
	def musicPathDialogBox(self):
		# (the system's folder dialog; the folder chosen comes back to folderChosen)
		try:
			import os
			oc4host.choose_folder(_profile['musicPath'] or os.path.expanduser('~/Music'))
		except Exception:
			pass
	def getSpeakerConfig(self): return _profile['speakers'] or _SPEAKERS_DEFAULT
	def setSpeakerConfig(self, s):
		if str(s) in _SPEAKERS:
			_profile['speakers'] = str(s)
			_save()
			_applyVolumes()
	def getSpeakerConfigFromList(self, i): return _SPEAKERS[int(i)] if 0 <= int(i) < len(_SPEAKERS) else ''
	def useVoice(self): return False
	def setUseVoice(self, b): pass
	def getNumCaptureDevices(self): return len(_devices(True))
	def getNumPlaybackDevices(self): return len(_devices(False))
	def getCaptureDeviceIndex(self): return 0
	def getPlaybackDeviceIndex(self): return 0
	def getCaptureDeviceDesc(self, i): return _deviceName(True, i)
	def getPlaybackDeviceDesc(self, i): return _deviceName(False, i)
	def setCaptureDevice(self, i): pass
	def setPlaybackDevice(self, i): pass
	def getCaptureVolume(self): return _profile['captureVolume']
	def getPlaybackVolume(self): return _profile['playbackVolume']
	def setCaptureVolume(self, i): _profile['captureVolume'] = max(0, min(100, int(i)))
	def setPlaybackVolume(self, i): _profile['playbackVolume'] = max(0, min(100, int(i)))
	def getMaxCaptureVolume(self): return 100
	def getMaxPlaybackVolume(self): return 100

	# the clock
	# (the original marks the clock just turned on at every setClockOn, on or off, and at a profile's
	# load; BUG's clock starts its time-and-turn alternation over then and clears the mark)
	def isClockOn(self): return _profile['clock']
	def setClockOn(self, b): _profile['clock'] = bool(b); _clock['justOn'] = True
	def is24Hours(self): return _profile['hours24']
	def set24Hours(self, b): _profile['hours24'] = bool(b)
	def wasClockJustTurnedOn(self): return _clock['justOn']
	def setClockJustTurnedOn(self, b): _clock['justOn'] = bool(b)

	# the map's toggles by the minimap (the profile keeps them as they are switched)
	def getGrid(self): return _toggle(0)
	def getMap(self): return _toggle(1)
	def getYields(self): return _toggle(2)
	def getScores(self): return _toggle(3)


def _volumeAccessors():
	for v in _VOLUMES:
		def get(self, v=v): return _profile['volume'][v]
		def set(self, i, v=v):
			_profile['volume'][v] = max(0, min(_VOLUME_STOPS, int(i)))
			_applyVolumes()
		def isNo(self, v=v): return _profile['nosound'][v]
		def setNo(self, b, v=v):
			_profile['nosound'][v] = bool(b)
			_applyVolumes()
		setattr(_UserProfile, 'get%sVolume' % v, get)
		setattr(_UserProfile, 'set%sVolume' % v, set)
		setattr(_UserProfile, 'is%sNoSound' % v, isNo)
		setattr(_UserProfile, 'set%sNoSound' % v, setNo)


_volumeAccessors()


# ---------------------------------------------------------------- the tab control

class _Node(object):
	__slots__ = ('id', 'kind', 'name', 'children', 'text', 'value', 'items', 'callback', 'flags', 'style', 'minimum', 'maximum', 'tip', 'disabled', 'offset', 'inside', 'width', 'tight', 'over', 'rowHeight', 'columns', 'rows')

	def __init__(self, id, kind, name):
		self.id, self.kind, self.name = id, kind, name
		self.children, self.text, self.value, self.items, self.callback = [], u'', 0, (), None
		self.flags, self.style, self.minimum, self.maximum, self.tip = set(), '', 0, 0, u''
		self.disabled = self.tight = False
		self.offset, self.inside, self.width, self.over = 0, False, None, 0 # (a scroll panel: how far it is scrolled; being laid out inside)


_state = {'ctrl': None, 'dirty': False, 'scrolling': 0}


def _translate(key, fallback):
	"""The game's text for a key (CyTranslator), or the fallback without one."""
	try:
		text = _cpe.CyTranslator().getText(key, ())
		if text and text != key:
			return text
	except Exception:
		pass
	return fallback


def _text(s):
	try:
		return oc4screens._text(s)
	except Exception:
		return u'%s' % (s,)


class CyGTabCtrl(object):
	"""A window of tabs, its forms boxes of controls; at most one up (the options screen's)."""

	def __init__(self, szName='', bStatic=False, bCloseButton=False):
		self._title = _text(szName)
		_deviceCache.clear() # (the system's sound devices asked again, as the screen is made)
		self._nodes = {}   # id: node
		self._byName = {}  # name: the last node so named (some names are used again in other forms)
		self._tabs = []    # (form node, label)
		self._tab = 0
		self._next = 1
		self._shown = True
		self._modal = False
		self._size = (W, H)
		self._rect = None  # (where it was dragged to, else in the middle)
		self._first = 0    # (the first tab shown, when they do not all fit)
		self._close = None # (the node its title bar's x button stands for, or what it does, if it has one)
		self._noTabs = False    # (a window of one form: the Unit Debug Menu)
		self._passInput = False # (the map under it still takes clicks and keys: the debug mode's windows)
		self._keepOnEscape = False # (Esc is not for it: the window of who watches the AI play)
		_state['ctrl'] = self
		_schedule()

	def __getattr__(self, name):
		if name.startswith('__'):
			raise AttributeError(name)
		return lambda *args, **kwargs: None

	# the window
	def setModal(self, i):
		self._modal = bool(i)
		_schedule()
	def setSize(self, w, h):
		# (the window's size: the game's options 800 x 600, BUG's 950 x 715 for its 14 tabs)
		self._size = (max(400, int(w)), max(300, int(h)))
		self._rect = None
		_schedule()
	def setControlsExpanding(self, b):
		pass
	def setColumnLength(self, i): pass
	def destroy(self):
		self._shown = False
		if _state['ctrl'] is self:
			_state['ctrl'] = None
		oc4screens.reset(OPTIONS)
		oc4screens.hide(OPTIONS)

	def _node(self, kind, parent, name):
		n = _Node(self._next, kind, str(name))
		# (the original's options OpenCiv4 does not do: greyed, with a tool tip saying so)
		if n.name in _notDone():
			n.disabled, n.tip = True, _NOT_DONE_TIP
		self._next += 1
		self._nodes[n.id] = n
		self._byName[n.name] = n
		p = self._byName.get(str(parent))
		if p is not None:
			p.children.append(n)
		_schedule()
		return n

	def _callback(self, n, module, function, arg):
		n.callback = (str(module), str(function), arg)

	def attachTabItem(self, szName, szLabel):
		n = _Node(self._next, 'form', str(szName))
		self._next += 1
		self._nodes[n.id] = n
		self._byName[n.name] = n
		self._tabs.append((n, _text(szLabel)))
		_schedule()
		# (the game's own options screen: openciv4's own options on a tab of their own, after Other)
		if str(szName) == 'OtherForm':
			self._attachOpenCiv4Tab()

	def _attachOpenCiv4Tab(self):
		"""OpenCiv4's options, none of the original's: W A S D panning, ending idle turns, edge
		scrolling, opening a city with one click, keeping the camera on an attacker (kept in the profile as
		wasdPan, leftDragPan, autoEndTurn, edgeScroll, cityOneClick, keepAttacker)."""
		self.attachTabItem(OC4_FORM, u'OpenCiv4')
		self.attachVBox(OC4_FORM, 'Oc4VBox')
		# (as the game's tabs: the options in a scroll panel, then a line and Restore Defaults and Exit)
		self.attachScrollPanel('Oc4VBox', 'Oc4Scroll')
		self.setLayoutFlag('Oc4Scroll', 'LAYOUT_SIZE_HEXPANDING')
		self.setLayoutFlag('Oc4Scroll', 'LAYOUT_SIZE_VEXPANDING')
		self._attachLowerButtons('Oc4VBox', 'Oc4', 'handleOc4Reset')
		parent = 'Oc4Panel'
		self.attachPanel('Oc4Scroll', parent)
		self.setStyle(parent, 'Panel_Tan15_Style')
		self.setLayoutFlag(parent, 'LAYOUT_SIZE_HEXPANDING')
		self.setLayoutFlag(parent, 'LAYOUT_SIZE_VEXPANDING')
		self.attachCheckBox(parent, WASD_PAN_CHECKBOX, u'Pan the map with W A S D (Ctrl+Shift+W turns it off)', 'oc4options', 'handleWasdPanClicked',
			WASD_PAN_CHECKBOX, _wasdPanOn())
		self.setToolTip(WASD_PAN_CHECKBOX, u'Holding W, A, S or D on its own moves the map, as the arrows do. Their own hotkeys '
			u'(S Sentry, A Automate, W next unit, D destroy) then need the unit\'s buttons; with Shift, Ctrl or Alt they are the '
			u'game\'s as ever, and in menus and screens they are letters.')
		self.attachCheckBox(parent, LEFT_DRAG_PAN_CHECKBOX, u'Drag the map with the left mouse button', 'oc4options', 'handleLeftDragPanClicked',
			LEFT_DRAG_PAN_CHECKBOX, _leftDragPanOn())
		self.setToolTip(LEFT_DRAG_PAN_CHECKBOX, u'Holding the left mouse button and moving the mouse drags the map; handy on a '
			u'trackpad. Off, as in the original game, the map is dragged with both mouse buttons held.')
		self.attachCheckBox(parent, AUTO_END_TURN_CHECKBOX, u'End idle turns automatically (Ctrl+Shift+E)', 'oc4options', 'handleAutoEndTurnClicked',
			AUTO_END_TURN_CHECKBOX, _autoEndTurnOn())
		self.setToolTip(AUTO_END_TURN_CHECKBOX, u'When no unit needs orders and nothing is open, the turn ends after 2 seconds '
			u'even if you did nothing in it. Press a key or click while it waits to stay on that turn. Popups, the city '
			u'screen and other screens pause it. Pair with Automate Production and automated workers to let the game run.')
		self.attachCheckBox(parent, EDGE_SCROLL_CHECKBOX, u'Scroll the map at the screen edge', 'oc4options', 'handleEdgeScrollClicked',
			EDGE_SCROLL_CHECKBOX, _edgeScrollOn())
		self.setToolTip(EDGE_SCROLL_CHECKBOX, u'Moving the mouse to the edge of the screen or window moves the map that way. '
			u'Turn it off to pan only with the arrow keys (or W A S D) and the mouse.')
		self.attachCheckBox(parent, CITY_ONE_CLICK_CHECKBOX, u'Open a city with a single click', 'oc4options', 'handleCityOneClickClicked',
			CITY_ONE_CLICK_CHECKBOX, _cityOneClickOn())
		self.setToolTip(CITY_ONE_CLICK_CHECKBOX, u'One click on your city or its name bar opens the city screen. Off, as in the '
			u'original: a click on the name bar selects the city, a double click on the city or its bar opens it.')
		self.attachCheckBox(parent, KEEP_ATTACKER_CHECKBOX, u'Keep the camera on a unit after it attacks', 'oc4options', 'handleKeepAttackerClicked',
			KEEP_ATTACKER_CHECKBOX, _keepAttackerOn())
		self.setToolTip(KEEP_ATTACKER_CHECKBOX, u'After your unit attacks, the camera stays on it and it stays selected until you '
			u'click or press a key, so you see how the battle ended. Off, as in the original game, the next unit that needs '
			u'orders is selected and the camera goes to it as soon as the battle is over.')
		self.attachCheckBox(parent, QUICK_ENEMY_MOVES_CHECKBOX, u'Quick enemy moves', 'oc4options', 'handleQuickEnemyMovesClicked',
			QUICK_ENEMY_MOVES_CHECKBOX, _quickEnemyMovesOn())
		self.setToolTip(QUICK_ENEMY_MOVES_CHECKBOX, u'With Show Enemy Moves or Show Friendly Moves on, the other civilizations\' '
			u'units move about twice as fast. The camera still goes to each unit and stays a moment after it arrives. '
			u'The original has no such option: its Quick Moves speeds up only your own units.')
		for name, kind, handler, index, key in ((FIGHT_CAMERA_ATTACK_CHECKBOX, 'attack', 'handleFightCameraAttackClicked', 0, 'fightCameraAttack'),
				(FIGHT_CAMERA_DEFENCE_CHECKBOX, 'defence', 'handleFightCameraDefenceClicked', 1, 'fightCameraDefence')):
			label, tip = _fightCameraWords(kind)
			self.attachCheckBox(parent, name, label, 'oc4options', handler, name, _fightCameraOn(index, key))
			self.setToolTip(name, tip)
		self._attachIniOptions(parent)
		if _artThere():
			self._attachArtTab()
		if sys.platform == 'darwin':
			self._attachMacKeysTab()

	def _attachArtTab(self):
		"""Blue Marble, only while it is installed: a switch for each of its parts."""
		self.attachTabItem(ART_FORM, u'Blue Marble')
		self.attachVBox(ART_FORM, 'Oc4ArtVBox')
		self.attachScrollPanel('Oc4ArtVBox', 'Oc4ArtScroll')
		self.setLayoutFlag('Oc4ArtScroll', 'LAYOUT_SIZE_HEXPANDING')
		self.setLayoutFlag('Oc4ArtScroll', 'LAYOUT_SIZE_VEXPANDING')
		self._attachLowerButtons('Oc4ArtVBox', 'Oc4Art', 'handleArtReset')
		parent = 'Oc4ArtPanel'
		self.attachPanel('Oc4ArtScroll', parent)
		self.setStyle(parent, 'Panel_Tan15_Style')
		self.setLayoutFlag(parent, 'LAYOUT_SIZE_HEXPANDING')
		self.setLayoutFlag(parent, 'LAYOUT_SIZE_VEXPANDING')
		self.attachLabel(parent, 'Oc4ArtAbout', u'Blue Marble 4.50, by ColdFever (Kai Fiebach). Each part shows at once, in every game.')
		self.attachHSeparator(parent, 'Oc4ArtSeparator')
		for key, label, tip in _artThere():
			self.attachCheckBox(parent, 'Oc4Art' + key, label, 'oc4options', 'handleArtClicked', key, _profile[key])
			self.setToolTip('Oc4Art' + key, tip)
		self.attachButton(parent, 'Oc4ArtAll', u'Turn All On', 'oc4options', 'handleArtAll', 'Oc4ArtAll')

	def _attachMacKeysTab(self):
		"""The option Mac keys and the keys macOS takes or a Mac has not (MAC_KEYS)."""
		self.attachTabItem(MAC_KEYS_FORM, u'Mac keys')
		self.attachVBox(MAC_KEYS_FORM, 'Oc4MacVBox')
		# (as the OpenCiv4 tab: a scroll panel, then the game's line, Restore Defaults and Exit under it)
		self.attachScrollPanel('Oc4MacVBox', 'Oc4MacScroll')
		self.setLayoutFlag('Oc4MacScroll', 'LAYOUT_SIZE_HEXPANDING')
		self.setLayoutFlag('Oc4MacScroll', 'LAYOUT_SIZE_VEXPANDING')
		self._attachLowerButtons('Oc4MacVBox', 'Oc4Mac', 'handleMacKeysReset')
		parent = 'Oc4MacPanel'
		self.attachPanel('Oc4MacScroll', parent)
		self.setStyle(parent, 'Panel_Tan15_Style')
		self.setLayoutFlag(parent, 'LAYOUT_SIZE_HEXPANDING')
		self.setLayoutFlag(parent, 'LAYOUT_SIZE_VEXPANDING')
		self.attachCheckBox(parent, MAC_KEYS_CHECKBOX, u'Mac keys: the keys macOS takes first, on keys a Mac sends', 'oc4options',
			'handleMacKeysClicked', MAC_KEYS_CHECKBOX, _macKeysOn())
		self.setToolTip(MAC_KEYS_CHECKBOX, u'On, the keys marked * below work as shown, and Cmd is Ctrl too (the others are how a Mac sends the game\'s keys). Off, as in the '
			u'original game: Cmd does nothing, F11 and Ctrl+Left / Right do not reach the game while macOS has them.')
		self.attachHSeparator(parent, 'Oc4MacSeparator')
		for i, (key, does, mac, why, remapped) in enumerate(MAC_KEYS):
			self.attachLabel(parent, 'Oc4MacKey%d' % i, u'%s%s (%s): %s%s' % (u'* ' if remapped else u'', key, does, mac, u'. ' + why if why else u''))
		self.attachHSeparator(parent, 'Oc4MacSeparator2')
		self.attachLabel(parent, 'Oc4MacNote', u'* Only with Mac keys on. The others are how a Mac sends the game\'s keys.')

	def _attachLowerButtons(self, vbox, prefix, reset):
		"""A tab's foot as the game's tabs have it (CvOptionsScreen.py): a line, then Restore Defaults
		(oc4options' reset) and Exit (the game's own handleExitButtonInput) centred under it."""
		self.attachHSeparator(vbox, prefix + 'ExitSeparator')
		row = prefix + 'LowerHBox'
		self.attachHBox(vbox, row)
		self.setLayoutFlag(row, 'LAYOUT_HCENTER')
		self.attachButton(row, prefix + 'OptionsResetButton', _translate('TXT_KEY_OPTIONS_RESET', u'Restore Defaults'),
			'oc4options', reset, prefix + 'OptionsResetButton')
		name = prefix + 'OptionsExitButton'
		self.attachButton(row, name, _translate('TXT_KEY_PEDIA_SCREEN_EXIT', u'Exit'),
			'CvOptionsScreenCallbackInterface', 'handleExitButtonInput', name)
		self.setLayoutFlag(name, 'LAYOUT_HCENTER')

	def _attachIniOptions(self, parent):
		"""CivilizationIV.ini's settings the original sets only in its ini (see _INI_FLAGS)."""
		self.attachHSeparator(parent, 'Oc4IniSeparator')
		self.attachLabel(parent, 'Oc4IniLabel', u'From CivilizationIV.ini')
		for name, key, text, tip in (
				(NO_TECH_SPLASH_CHECKBOX, 'noTechSplash', u'No tech splash screens',
					u'A new technology is not shown on its own screen with its quote (the ini\'s NoTechSplash).'),
				(NO_EVENT_MESSAGES_CHECKBOX, 'noEventMessages', u'No event messages on the screen',
					u'The messages are not shown at the top of the map; they are still in the turn log (Ctrl+Tab) and '
					u'their sounds play (the ini\'s NoEventMessages).')):
			self.attachCheckBox(parent, name, text, 'oc4options', 'handleIniFlagClicked', key, _profile[key])
			self.setToolTip(name, tip)
		for key, before, after, tip in (
				('autoSaveInterval', u'Autosave every', u'turns (0: never)',
					u'The game is saved at the start of every this many turns, and at its first, into Saves\\single\\auto '
					u'(the ini\'s AutoSaveInterval, 4).'),
				('autoSavesKept', u'Keep', u'autosaves',
					u'OpenCiv4\'s oldest autosaves beyond this many are deleted (the ini\'s MaxAutoSaves, 5). The original '
					u'game\'s own autosaves are never deleted.')):
			self._attachNumber(parent, key, before, after, tip)
		self.attachCheckBox(parent, OPENCIV4_AUTOSAVES_CHECKBOX, u'OpenCiv4\'s autosaves: each game its own, one in 25 turns kept',
			'oc4options', 'handleIniFlagClicked', 'openciv4AutoSaves', _profile['openciv4AutoSaves'])
		self.setToolTip(OPENCIV4_AUTOSAVES_CHECKBOX, u'Autosaves go to My Games\\openciv4\\Saves\\auto, named by the civilization '
			u'and the map, the kept ones in turn, and one save in each 25 turns is kept for good. Autosave every 1 turn and keep 10 '
			u'is how OpenCiv4 saved before.')
		for key, before, after, tip in (
				('fieldOfView', u'Field of view', u'degrees (0: the game\'s, 42)',
					u'How wide the camera sees; more shows more of the map at once (the ini\'s FIELD_OF_VIEW). BUG\'s slider '
					u'on the map changes it too.'),
				('maxFrameRate', u'At most', u'frames a second (0: no limit)',
					u'Fewer frames save battery (the ini\'s SetMaxFrameRate).')):
			self._attachNumber(parent, key, before, after, tip)
		self.attachLabel(parent, RECOMMEND_LABEL, _computerText())
		if _computer['recommended']:
			self.attachHBox(parent, 'Oc4RowComputer')
			self.attachLabel('Oc4RowComputer', 'Oc4RecommendedLabel', u'Recommended: %s.' % _recommendedText())
			self.attachButton('Oc4RowComputer', 'Oc4UseRecommended', u'Use These', 'oc4options', 'handleUseRecommended', 'Oc4UseRecommended')
			self.setToolTip('Oc4UseRecommended', u'Sets the Graphics tab\'s Graphics Level and the anti-aliasing, the map\'s resolution '
				u'and the frame cap as recommended. OpenCiv4 does this by itself the first time it starts on a computer.')
		self.attachHBox(parent, 'Oc4RowRenderScale')
		self.attachLabel('Oc4RowRenderScale', 'Oc4RowRenderScaleBefore', u'Map resolution')
		self.attachDropDown('Oc4RowRenderScale', RENDER_SCALE_DROPDOWN, u'', _RENDER_SCALE_NAMES, 'oc4options', 'handleRenderScaleChosen',
			'renderScale', _profile['renderScale'])
		self.setToolTip(RENDER_SCALE_DROPDOWN, u'The map is drawn with fewer pixels and stretched over the window, which helps a slow '
			u'graphics card, most of all on a large screen. 1/2 is half the width and half the height. The interface and its '
			u'text stay sharp, and the window or full screen keeps its size. Full: every pixel, as before.')
		for key, bit, name, tip in _TEXTURE_GROUPS:
			row = 'Oc4RowTexture' + key
			self.attachHBox(parent, row)
			self.attachLabel(row, row + 'Before', u'Textures, ' + name)
			self.attachDropDown(row, 'Oc4Texture' + key, u'', _TEXTURE_NAMES, 'oc4options', 'handleTextureChosen', key, _profile[key])
			self.setToolTip('Oc4Texture' + key, tip + u' 1/2: half the width and height, a quarter of the memory. They are '
				u'loaded again at once. The Graphics tab\'s Low Resolution Textures sets the terrain, the units and the leaders together.')
		self.attachCheckBox(parent, DRAW_HIDDEN_CHECKBOX, u'Draw every frame while the game is hidden', 'oc4options', 'handleIniFlagClicked',
			'drawHidden', _profile['drawHidden'])
		self.setToolTip(DRAW_HIDDEN_CHECKBOX, u'In the browser: while the game\'s tab is behind another or its window is minimised, it '
			u'draws one frame a second and plays on, which keeps the computer cool and quiet. Ticked, it draws them all, as before.')
		self.attachCheckBox(parent, CHEAT_MODE_CHECKBOX, u'Cheat mode (the ini\'s CheatCode = chipotle)', 'oc4options', 'handleIniFlagClicked',
			'cheatMode', _profile['cheatMode'])
		self.setToolTip(CHEAT_MODE_CHECKBOX, u'For trying things out and for mod makers, in single player only. Ctrl+Z: debug mode, the whole map '
			u'seen. In it Ctrl+U: a selected unit\'s animations. Ctrl+D: what the map shows. Shift+T: technologies and gold. Ctrl+Alt and a click on a city: edit it.')

	def _attachNumber(self, parent, key, before, after, tip):
		row = 'Oc4Row' + key
		self.attachHBox(parent, row)
		self.attachLabel(row, row + 'Before', before)
		name = 'Oc4Edit' + key
		self.attachEdit(row, name, str(_profile[key]), 'oc4options', 'handleIniNumberTyped', key)
		self._byName[name].flags.add('OC4_DIGITS')
		self.setToolTip(name, tip)
		self.attachLabel(row, row + 'After', after)

	def attachVBox(self, parent, name): self._node('vbox', parent, name)
	def attachHBox(self, parent, name):
		self._node('hbox', parent, name)
	def attachPanel(self, parent, name): self._node('panel', parent, name)
	def attachScrollPanel(self, parent, name): self._node('scroll', parent, name)
	def attachSpacer(self, parent): self._node('spacer', parent, '')
	def attachHSeparator(self, parent, name): self._node('hsep', parent, name)
	def attachVSeparator(self, parent, name): self._node('vsep', parent, name)

	def attachLabel(self, parent, name, text):
		self._node('label', parent, name).text = _text(text)

	def attachImage(self, parent, name, path):
		self._node('image', parent, name).text = str(path)

	def attachCheckBox(self, parent, name, text, module, function, arg, bValue):
		n = self._node('checkbox', parent, name)
		n.text, n.value = _text(text), bool(bValue)
		self._callback(n, module, function, arg)

	def attachRadioButton(self, parent, name, text, module, function, arg, bValue):
		n = self._node('radio', parent, name)
		n.text, n.value = _text(text), bool(bValue)
		self._callback(n, module, function, arg)
		if str(name) in _NETWORK:
			# (the connection speed: what the original's multiplayer sends, CivilizationIV.ini's
			# Bandwidth; OpenCiv4 has no multiplayer)
			n.disabled, n.tip = True, _NETWORK_TIP

	def attachButton(self, parent, name, text, module, function, arg):
		n = self._node('button', parent, name)
		n.text = _text(text)
		self._callback(n, module, function, arg)

	def attachEdit(self, parent, name, text, module, function, arg):
		n = self._node('edit', parent, name)
		n.text = _text(text)
		self._callback(n, module, function, arg)

	def attachDropDown(self, parent, name, desc, items, module, function, arg, iValue):
		n = self._node('dropdown', parent, name)
		n.items, n.value = tuple(_text(i) for i in items), int(iValue)
		self._callback(n, module, function, arg)

	def _slider(self, kind, parent, name, module, function, arg, iMin, iMax, iValue):
		n = self._node(kind, parent, name)
		n.minimum, n.maximum, n.value = int(iMin), int(iMax), int(iValue)
		self._callback(n, module, function, arg)

	def setSliderWidth(self, name, width):
		# (a slider's own width: the World Builder's diplomacy window's AI attitude, 100)
		n = self._byName.get(str(name))
		if n is not None:
			n.width = int(width)
			_schedule()

	def attachHSlider(self, parent, name, module, function, arg, iMin, iMax, iValue):
		self._slider('hslider', parent, name, module, function, arg, iMin, iMax, iValue)

	def attachVSlider(self, parent, name, module, function, arg, iMin, iMax, iValue):
		self._slider('vslider', parent, name, module, function, arg, iMin, iMax, iValue)

	# what the script sets and reads
	def setLayoutFlag(self, name, flag):
		n = self._byName.get(str(name))
		if n is not None:
			n.flags.add(str(flag))

	def setControlFlag(self, name, flag): self.setLayoutFlag(name, flag)

	def setStyle(self, name, style):
		n = self._byName.get(str(name))
		if n is not None:
			n.style = str(style)

	def setToolTip(self, name, text):
		n = self._byName.get(str(name))
		if n is not None and n.name not in _notDone():
			n.tip = _text(text)

	def setValue(self, name, value):
		n = self._byName.get(str(name))
		if n is not None:
			n.value = value
			_schedule()

	def getValue(self, name):
		n = self._byName.get(str(name))
		return n.value if n is not None else 0

	def setText(self, name, text):
		n = self._byName.get(str(name))
		if n is not None:
			n.text = _text(text)
			if n.kind == 'edit':
				# (the box as shown too: a redraw keeps what was typed into it)
				try:
					w = _screen()._s.get('OptW%d' % n.id)
					if w is not None:
						w.text = n.text
				except Exception:
					pass
			_schedule()

	def getText(self, name):
		n = self._byName.get(str(name))
		if n is None:
			return u''
		if n.kind == 'edit':
			# (as typed in)
			w = _screen()._s.get('OptW%d' % n.id)
			if w is not None:
				n.text = w.text
			if name == 'ProfileNameEditBox':
				# (the script turns a new profile's name into Latin-1 itself)
				import oc4letters
				return oc4letters.safe(n.text)
		return n.text

	def changeDropdownContents(self, name, items):
		n = self._byName.get(str(name))
		if n is not None:
			n.items = tuple(_text(i) for i in items)
			_schedule()

	def setFocus(self, *args): pass

	def setActiveTab(self, i):
		if 0 <= int(i) < len(self._tabs):
			self._tab = int(i)
			_schedule()

	def getActiveTab(self): return self._tab
	def setEnabled(self, name, bEnabled=True):
		n = self._byName.get(str(name))
		if n is not None:
			n.disabled = not bEnabled
			_schedule()


# The Other tab's connection speed: no sense in OpenCiv4 (shown as the original's, greyed, with why).
_NETWORK = ('BroadbandSelection', 'ModemSelection')
_NETWORK_TIP = (u'OpenCiv4 has no multiplayer games, so there is no connection to set the speed of: '
	u'this choice (the original\'s CivilizationIV.ini Bandwidth) does nothing here.')
_GREY = u'<color=150,150,150>'
_SEPARATOR = '@GFC_Control_StandardSeparator_Style|GFC_CtrlTheme_Bitmap_Control_Separator_Skin_%s_Default'
# (a panel of no style of its own is only its border, GFC_Control_DefaultPanel_Style's)
_PANEL = '@GFC_Control_StandardBorder_Style|GFC_CtrlTheme_Bitmap_Control_Border_Skin_Full_Default'
# (the page under the tabs, as oc4wb's: the theme's FrameMargin 8 and FrameExtent 1 over it)
_TAB_FRAME = '@GFC_CtrlTheme_Bitmap_Control_Tab_SkinStyle_Top_Begin_BaseLevel_Single|GFC_CtrlTheme_Bitmap_Control_Tab_Skin_Frame_Default'


def _schedule():
	_state['dirty'] = True
	oc4screens._changed()


def _screen():
	return oc4screens.CyGInterfaceScreen('OpenCiv4Options', OPTIONS)


# ---------------------------------------------------------------- laying it out

# The boxes laid out as the original's GFC does it, measured in Wine on test windows of one control to a
# framed panel (docs/NEXT.md, 2026-12-17): a control is the theme's default 31 high (GSize(64, 31)), a label
# without CF_LABEL_DEFAULTSIZE as high as its text, a separator 2 (HThickness, VThickness). Between a box's
# children the theme's 8 (Layout Size_VSpacing, Size_HSpacing), nothing with LAYOUT_SPACING_NONE or in a box
# that stands in a scroll panel with no panel between. A framed panel's inside is 10 in (its line 2, its
# margin 8), the tan one's 8. A box's children are as wide as they need, and what is left goes to those that
# expand (LAYOUT_SIZE_HEXPANDING); a row with LAYOUT_HCENTER is centred (Restore Defaults and Exit).
_ROW, _LABEL, _LINE = 31, 22, 2
_GAP = 8
_PAD, _FRAMED = 8, 10
_SLIDER = (143, 28)
_SLIDER_LEAST = 60 # (one that takes the height left over: the volumes', 94 high in Wine as they share the page)
_IMAGE = {'SoundBlasterLogo': (256, 128)} # (an attached picture is as large as its file)
_EDIT_WIDTH = 170 # (164 drawn and its margins, seen in the original on Windows 11 at 1600 x 900; 185 in Wine)
_FONT = u'<font=3>' # (the controls' text: the theme's SF_CtrlTheme_Civ4_Control_Font_Size3_Normal, 16 px)
_BOX = 20 # (a check box's picture; its mark is 14 across inside it)
_OVER = 16 # (a scrolled panel's bar over its right edge)
_BOX_TEXT = 30 # (from the control's left to its text's, and 4 after it)


def _width(text):
	try:
		return oc4screens._textWidth(_FONT + text + u'</font>', _cpe.FontTypes.GAME_FONT)
	except Exception:
		return 8 * len(text)


def _pad(n):
	"""How far in a box's inside is."""
	if n.kind == 'panel':
		return _PAD if n.style else _FRAMED
	return 0


def _gap(n):
	return 0 if n.tight or 'LAYOUT_SPACING_NONE' in n.flags else _GAP


def _hgrow(n):
	"""(it takes of what is left over, or something in it does: BUG's tabs, whose columns are of
	LAYOUT_SIZE_HMIN and still fill the page where they hold an edit box, seen in Wine)"""
	return 'LAYOUT_SIZE_HEXPANDING' in n.flags or 'LAYOUT_SIZE_HPREFERREDEXPANDING' in n.flags or 'LAYOUT_SIZE_HFIXEDEXPANDING' in n.flags or \
		any(_hgrow(c) for c in n.children)


def _vgrow(n):
	return 'LAYOUT_SIZE_VEXPANDING' in n.flags or 'LAYOUT_SIZE_VPREFERREDEXPANDING' in n.flags


def _tighten(n):
	"""Marks the boxes that stand in a scroll panel, and the boxes in them, until a panel."""
	for c in n.children:
		# (a box that asks for its own spacing, the Other tab's columns, has it: seen in Wine)
		c.tight = c.kind in ('vbox', 'hbox') and (n.kind == 'scroll' or n.tight) and 'LAYOUT_SPACING_INNERFORM' not in c.flags
		_tighten(c)


def _shown(n):
	"""(a spacer takes room only in a row)"""
	return [c for c in n.children if c.kind != 'spacer' or n.kind == 'hbox']


def _natural(n):
	"""How wide a control is of itself."""
	k = n.kind
	if k == 'label':
		return _width(n.text)
	if k in ('checkbox', 'radio'):
		return _BOX_TEXT + _width(n.text) + 4
	if k == 'button':
		return max(64, _width(n.text) + 20)
	if k == 'dropdown':
		return max([_width(i) for i in n.items] or [40]) + 45
	if k == 'spacer':
		return 8
	if k == 'vsep':
		return _LINE
	if k == 'edit':
		return 64 if 'OC4_DIGITS' in n.flags else _EDIT_WIDTH
	if k == 'hslider':
		return getattr(n, 'width', None) or _SLIDER[0]
	if k == 'vslider':
		return _SLIDER[1]
	if k == 'image':
		return _IMAGE.get(n.name, (0, 0))[0]
	if k == 'hsep':
		return 0
	widths = [_natural(c) for c in _shown(n)]
	if k == 'panel' and not widths:
		return 2 * _LINE
	if k == 'hbox':
		return sum(widths) + _gap(n) * max(0, len(widths) - 1)
	return max(widths or [0]) + 2 * _pad(n)


def _height(n, w):
	k = n.kind
	if k == 'label':
		return _ROW if 'CF_LABEL_DEFAULTSIZE' in n.flags else _LABEL
	if k == 'hsep':
		return _LINE
	if k == 'image':
		return _IMAGE.get(n.name, (0, 0))[1]
	if k in ('spacer', 'vsep', 'table'):
		return 0
	if k == 'vslider':
		return _SLIDER_LEAST if _vgrow(n) else _SLIDER[0]
	if k == 'hslider':
		return _SLIDER[1]
	if k in ('checkbox', 'radio', 'dropdown', 'button', 'edit'):
		return getattr(n, 'rowHeight', _ROW)
	if k == 'hbox':
		start, widths = _shares(n, w)
		return max([_height(c, cw) for c, cw in zip(_shown(n), widths)] or [0])
	if k == 'panel' and not n.children:
		return 0 # (an empty one: the resolution's screen picture, none here)
	if k == 'scroll' and not n.inside and not _state['scrolling']:
		# (a scroll panel: as high as its box is given, what it holds scrolls in it; one inside
		# another, the Audio tab's volume sliders in its panel, as high as what it holds)
		return 0
	inner = w - 2 * _pad(n)
	shown = _shown(n)
	return sum(_height(c, inner) for c in shown) + _gap(n) * max(0, len(shown) - 1) + 2 * _pad(n)


def _shares(n, w):
	"""Where an horizontal box's children start (from its left) and their widths: each as wide
	as it needs, the rest shared by those that expand, else the row centred (LAYOUT_HCENTER) or
	left as it is; the row stretched evenly (LAYOUT_HEVENSTRETCH): all alike."""
	shown = _shown(n)
	gaps = _gap(n) * max(0, len(shown) - 1)
	natural = [_natural(c) for c in shown]
	extra = max(0, w - sum(natural) - gaps)
	if 'LAYOUT_HEVENSTRETCH' in n.flags and shown:
		# (each as wide as the widest of them, at the left of its even share: the Audio tab's six volumes
		# stand 9 left of their shares' middles in Wine)
		return 0, [min((w - gaps) / len(shown), max(natural))] * len(shown)
	grow = [i for i, c in enumerate(shown) if _hgrow(c)]
	if not grow and 'LAYOUT_SIZE_HFIXEDEXPANDING' in n.flags:
		# (its box to type in takes the rest: the music folder's, seen in Wine)
		grow = [i for i, c in enumerate(shown) if c.kind == 'edit']
	for i in grow:
		natural[i] += extra / len(grow)
	return ((extra + 1) / 2 if 'LAYOUT_HCENTER' in n.flags and not grow else 0), natural


def _place(screen, n, x, y, w, h):
	k = n.kind
	name = 'OptW%d' % n.id
	general = _cpe.WidgetTypes.WIDGET_GENERAL
	font = _cpe.FontTypes.GAME_FONT
	if k == 'hbox':
		start, widths = _shares(n, w)
		shown = _shown(n)
		even = 'LAYOUT_HEVENSTRETCH' in n.flags
		for i, (c, cw) in enumerate(zip(shown, widths)):
			cx = x + i * w / len(shown) if even else x + start + sum(widths[:i]) + i * _gap(n)
			_place(screen, c, cx, y, cw, h)
		return
	if k == 'scroll' and not n.inside:
		_scrollPanel(screen, n, name, x, y, w, h)
		return
	if k in ('vbox', 'form', 'panel', 'scroll'):
		pad = _pad(n)
		if k == 'panel' and h > 0:
			screen.addOwnPanel(name, u'', u'', True, False, x, y, w, h, _cpe.PanelStyles.PANEL_STYLE_IN)
			screen.setStyle(name, n.style or _PANEL)
		inner = w - 2 * pad - n.over
		shown = _shown(n)
		heights = [_height(c, inner) for c in shown]
		# (the height left over: to the children that expand downwards; a tab's form fills the window)
		left = h - 2 * pad - sum(heights) - _gap(n) * max(0, len(heights) - 1)
		if left > 0 and shown:
			grow = [i for i, c in enumerate(shown) if _vgrow(c)] or ([0] if k in ('form', 'scroll') else [])
			for i in grow:
				heights[i] += left / len(grow)
		cy = y + pad
		for c, ch in zip(shown, heights):
			cx, cw = x + pad, inner
			# (one that is centred (LAYOUT_HCENTER) and does not expand is as wide as it needs, in the
			# middle, a label also when it expands; a column so centred is as wide as its widest, and the
			# others in it as that one: the diplomacy window's Restore Defaults and Exit, one under
			# the other and alike, its leaders' names, seen in Wine)
			if 'LAYOUT_HCENTER' in c.flags and (c.kind == 'label' or c.kind in ('button', 'dropdown', 'checkbox', 'vslider', 'vbox') and not _hgrow(c)):
				nat = _natural(c)
				if nat < inner:
					cx, cw = x + pad + (inner - nat) / 2, nat
			_place(screen, c, cx, cy, cw, ch)
			cy += ch + _gap(n)
		return
	# (a control OpenCiv4 does not do: greyed, takes no clicks, its tool tip says why)
	grey, ungrey = (_GREY, u'</color>') if n.disabled else (u'', u'')
	if k == 'label':
		screen.setLabel(name, 'Background', _FONT + grey + n.text + ungrey + u'</font>', 1 << 0, x, y + (h - _LABEL + 1) / 2, 0, font, general, -1, -1)
		if n.tip:
			_tip(screen, name, n.tip)
	elif k in ('checkbox', 'radio'):
		# (the theme's check box, as the custom game screen's: GFC_Control_StandardCheckBox_Style)
		y += (h - _ROW) / 2
		screen.addCheckBoxGFC(name, '', '', x + 6, y + 6, _BOX, _BOX, general, -1, -1, _cpe.ButtonStyles.BUTTON_STYLE_STANDARD)
		screen.setStyle(name, 'GFC_Control_StandardCheckBox_Style' if k == 'checkbox' else 'GFC_Control_StandardRadioButton_Style')
		w_ = screen._s.get(name)
		if w_ is not None:
			w_.state = bool(n.value)
		text = n.text if not n.disabled else _GREY + n.text + u'</color>'
		screen.setText(name + 'L', 'Background', _FONT + text + u'</font>', 1 << 0, x + _BOX_TEXT - 2, y + 2, 0, font, general, -1, -1)
		# (a click on the text turns the box, and so does one anywhere in the control's row, to its
		# right edge: the original's Options screen on Windows, testgames/shots/pn50-checkbox-text)
		screen.setLabelFor(name + 'L', name)
		w_ = screen._s.get(name + 'L')
		if w_ is not None:
			w_.w = max(0, w - _BOX_TEXT)
		for part in (name, name + 'L'):
			w_ = screen._s.get(part)
			if w_ is not None:
				if n.tip:
					w_.help = n.tip
				if n.disabled and part == name:
					w_.enabled = False
	elif k == 'button':
		screen.setButtonGFC(name, n.text, '', x, y + (h - _ROW) / 2, w, _ROW, general, -1, -1, _cpe.ButtonStyles.BUTTON_STYLE_STANDARD)
	elif k == 'edit':
		screen.addEditBoxGFC(name, x + 3, y + (h - _ROW) / 2 + 3, w - 6, 25, general, -1, -1, font)
		screen.setEditBoxString(name, n.text)
		if 'OC4_DIGITS' in n.flags: # (a number box: digits only)
			screen.setEditBoxCharacters(name, u'0123456789')
			screen.setEditBoxMaxCharCount(name, 4)
		if n.disabled:
			screen.enable(name, False)
	elif k == 'dropdown':
		# (one that is not stretched, LAYOUT_LEFT, LAYOUT_RIGHT, LAYOUT_HCENTER, is as wide as it needs)
		dw = w if not n.flags & set(('LAYOUT_LEFT', 'LAYOUT_RIGHT', 'LAYOUT_HCENTER')) else min(w, _natural(n))
		x += (w - dw) / 2 if 'LAYOUT_HCENTER' in n.flags else w - dw if 'LAYOUT_RIGHT' in n.flags else 0
		screen.addDropDownBoxGFC(name, x, y + (h - _ROW) / 2, dw, general, -1, -1, font)
		for i, item in enumerate(n.items):
			screen.addPullDownString(name, item, i, i, i == int(n.value))
		if n.tip:
			_tip(screen, name, n.tip)
		if n.disabled:
			screen.enable(name, False)
	elif k in ('hslider', 'vslider'):
		# (the theme's slider: its fill on the side its control flag names, CF_SLIDER_FILL_UP / _DOWN)
		if getattr(n, 'width', None):
			w = min(w, n.width)
		if k == 'vslider':
			y, h = y + 5, max(20, h - 9) # (its track between the label and the box under it, as in Wine)
		else:
			x, w = x + 1, w - 1
		screen.addSlider(name, x, y, w, h, int(n.value), n.minimum, n.maximum, general, -1, -1, k == 'vslider', own=True)
		if n.disabled:
			screen.enable(name, False)
		screen.setSliderFill(name, 'down' if 'CF_SLIDER_FILL_DOWN' in n.flags else 'up' if 'CF_SLIDER_FILL_UP' in n.flags else '')
	elif k == 'table':
		# (a list with a row of headings: the Unit Debug Menu's)
		screen.addTableControlGFC(name, len(n.columns), x, y, w, h, True, False, 22, 22, _cpe.TableStyles.TABLE_STYLE_STANDARD)
		for i, (head, cw) in enumerate(n.columns):
			screen.setTableColumnHeader(name, i, _FONT + head + u'</font>', cw or w - sum([c[1] for c in n.columns]))
		for row in n.rows:
			at = screen.appendTableRow(name)
			for i, text in enumerate(row):
				screen.setTableText(name, i, at, _FONT + text + u'</font>', '', general, -1, -1, 1 << 0)
	elif k == 'image':
		if n.name in _IMAGE:
			screen.addDDSGFC(name, n.text, x, y, _IMAGE[n.name][0], _IMAGE[n.name][1], general, -1, -1)
	elif k in ('hsep', 'vsep'):
		# (its line one pixel thick, the second of its two, in Wine)
		if k == 'hsep':
			y, h = y + 1, 1
		else:
			x, w = x + 1, 1
		screen.addOwnPanel(name, u'', u'', True, False, x, y, w, h, _cpe.PanelStyles.PANEL_STYLE_MAIN)
		screen.setStyle(name, _SEPARATOR % ('HBar' if k == 'hsep' else 'VBar'))
	if n.name in _VOICE_CONTROLS:
		# (voice chat: shown as the original's, not to be used)
		for part in (name, name + 'L'):
			w_ = screen._s.get(part)
			if w_ is not None:
				w_.enabled, w_.help = False, _VOICE_TIP


def _scrollPanel(screen, n, name, x, y, w, h):
	"""A scroll panel (attachScrollPanel): what it holds clipped to its box and, when longer,
	scrolled there by the wheel and the scroll bar on its right, as the original's (BUG's City
	Screen and Advisors tabs; the bar over the right edge of the tan panel, which keeps its width).
	Its controls are placed as usual, then moved into an engine scroll panel at the same place."""
	screen.addScrollPanel(name, u'', x, y, w, h, _cpe.PanelStyles.PANEL_STYLE_EMPTY)
	panel = screen._s.get(name)
	if panel is None:
		return
	panel.inset, panel.view = 0, False
	# (where it was scrolled to: the screen is laid out again after every click)
	panel.offset = n.offset
	first = len(screen._s.order)
	n.inside = True
	_state['scrolling'] += 1
	try:
		# (longer than its box: the bar over the panel's right edge, what the panel holds 16 narrower, its
		# edit boxes and lines in Wine)
		high = _height(n, w) > h
		for c in n.children:
			c.over = _OVER if high and c.kind == 'panel' else 0
		_place(screen, n, x, y, w, h)
	finally:
		n.inside = False
		_state['scrolling'] -= 1
	for c in screen._s.order[first:]:
		cw = screen._s.widgets.get(c)
		if cw is None:
			continue
		cw.parent, cw.mode = name, 'rel'
		cw.x, cw.y = cw.x - x, cw.y - y
		panel.children.append(c)
	del screen._s.order[first:]


def _tip(screen, name, text):
	w = screen._s.get(name)
	if w is not None:
		w.help = text


def resized():
	"""Another size: the window laid out again for it, as it would not be otherwise."""
	if _state['ctrl'] is not None:
		_schedule()


def relayout():
	"""(before the screens are drawn: the tab control laid out again if it changed)"""
	if not _state['dirty']:
		return
	_state['dirty'] = False
	ctrl = _state['ctrl']
	if ctrl is not None:
		# (what was typed into the edit boxes stays: they are made again)
		for n in ctrl._nodes.values():
			if n.kind == 'scroll':
				# (and how far each scroll panel was scrolled)
				w_ = _screen()._s.get('OptW%d' % n.id)
				if w_ is not None:
					n.offset = w_.offset
			if n.kind == 'edit':
				w_ = _screen()._s.get('OptW%d' % n.id)
				if w_ is not None:
					n.text = w_.text
	oc4screens.reset(OPTIONS)
	if ctrl is None or not ctrl._shown or not ctrl._tabs:
		oc4screens.hide(OPTIONS)
		return
	screen = _screen()
	RW, RH = screen.getXResolution(), screen.getYResolution()
	screen.setDimensions(0, 0, RW, RH)
	screen.showScreen(_cpe.PopupStates.POPUPSTATE_IMMEDIATE, ctrl._passInput)
	screen.setCloseOnEscape(not ctrl._keepOnEscape)
	# (the size the script asked for, setSize, kept on the display)
	w, h = min(ctrl._size[0], RW), min(ctrl._size[1], RH)
	x0, y0 = (RW - w) / 2, max(0, (RH - h + 1) / 2) # (a half pixel is rounded up: BUG's window, 715 high)
	if ctrl._rect is not None:
		x0, y0, w, h = ctrl._rect
	# (the window as the original's: the theme's standard window under its title bar, the title on
	# the bar at the left, the tabs under it as wide as their words, then the tab's form)
	# (the glass inside the border's margin, 12, 8, 12 and 15: GFC_Control_Border_Size_Margin of its style)
	if ctrl._modal:
		# (everything behind a modal window is darkened: the theme's Modal colour, black at 89 of 255, and
		# so measured in Wine)
		screen.addOwnPanel('OptModal', u'', u'', True, False, 0, 0, RW, RH, _cpe.PanelStyles.PANEL_STYLE_MAIN)
		screen.setStyle('OptModal', '@SF_CtrlTheme_Civ4_Control_Panel_Modal_Style|GFC_CtrlTheme_Bitmap_Control_Panel_Skin_Inner_Default')
	for name, side, top, height, style in (('OptBack', 12, _TITLE_H + 8, h - _TITLE_H - 23, _WINDOW_INNER),
			('OptFrame', 0, _TITLE_H, h - _TITLE_H, _WINDOW_FRAME), ('OptTitleBar', 0, 0, _TITLE_H, _WINDOW_TITLE)):
		screen.addOwnPanel(name, u'', u'', True, False, x0 + side, y0 + top, w - 2 * side, height, _cpe.PanelStyles.PANEL_STYLE_MAIN)
		screen.setStyle(name, style)
	screen._s.get('OptFrame').clipRect = (x0, y0, x0 + w, y0 + h - 1) # (its last row does not show in Wine)
	screen.setLabel('OptTitle', 'Background', u'<font=3b>' + ctrl._title + u'</font>', 1 << 0, x0 + 12, y0 + 2, 0,
		_cpe.FontTypes.TITLE_FONT, _cpe.WidgetTypes.WIDGET_GENERAL, -1, -1)
	screen.setStyle('OptTitle', '__stone')
	oc4screens.windowDrags(screen, 'Opt', x0, y0, w, h, _TITLE_H, _SMALLEST, lambda rect: _moved(ctrl, rect))
	if ctrl._close is not None:
		# (the title bar's x, as Wine shows it on the World Builder's diplomacy window)
		screen.setButtonGFC('OptClose', u'', '', x0 + w - 15 - 12, y0 + 5, 15, 16, _cpe.WidgetTypes.WIDGET_GENERAL, -1, -1,
			_cpe.ButtonStyles.BUTTON_STYLE_STANDARD)
		screen.setStyle('OptClose', _CLOSE_STYLE)
	if ctrl._noTabs:
		form = ctrl._tabs[0][0]
		_tighten(form)
		_place(screen, form, x0 + 12, y0 + _TITLE_H + 8, w - 24, h - _TITLE_H - 24)
		return
	top = _TAB_Y + _TAB_HEIGHT
	if h > top + 14:
		screen.addOwnPanel('OptPage', u'', u'', True, False, x0 + 12, y0 + top, w - 24, h - top - 14, _cpe.PanelStyles.PANEL_STYLE_MAIN)
		screen.setStyle('OptPage', _TAB_FRAME)
	y = _tabRows(screen, ctrl, x0 + 12, y0 + _TAB_Y, w - 24)
	form = ctrl._tabs[min(ctrl._tab, len(ctrl._tabs) - 1)][0]
	if w > 60 and h > y + 17 - y0 + 30:
		_tighten(form)
		_place(screen, form, x0 + 28, y + 17, w - 56, h - (y + 17 - y0) - 31)


# The theme's window, title bar and tabs (as oc4wb draws the WorldBuilder's tool window).
_WINDOW_INNER = '@GFC_Control_DefaultWindow_Style|GFC_CtrlTheme_Bitmap_Control_Window_Skin_Inner_Default'
_WINDOW_TITLE = '@|SF_CtrlTheme_Civ4_Control_Window_Skin_Standard_TitleBar_Full_Default'
# (the resizable one, its grip's dots at the bottom right: seen so in Wine on the options window
# and the World Builder's diplomacy window)
_WINDOW_FRAME = '@SF_CtrlTheme_Civ4_Control_Window_StandardResize_InFrameBorder_Normal_Style|GFC_CtrlTheme_Bitmap_Control_Border_Skin_Full_Default'
_CLOSE_STYLE = 'SF_CtrlTheme_Civ4_Control_TitleBar_Standard_CloseButton_Normal_Style' # (15 x 16, win_glyphs.tga's x)
_TAB_SKIN = '@GFC_CtrlTheme_Bitmap_Control_Tab_SkinStyle_Top_Begin_BaseLevel_Single|GFC_CtrlTheme_Bitmap_Control_Tab_Skin_Full_'
_TAB_BASELINE = '@GFC_CtrlTheme_Bitmap_Control_Tab_SkinStyle_Top_Begin_BaseLevel_Single|GFC_CtrlTheme_Bitmap_Control_Tab_Skin_Baseline_Default'
# (measured in Wine on BUG's options window, testgames/shots/wine-bugopts/opt-bug-popup.png: the bar, the
# tabs, a dark line apart, and their words, dark on the stone with its light shadow, as oc4wb's)
_TITLE_H = 28
_TAB_Y = 36
_TAB_HEIGHT = 31
_TAB_ROOM, _TAB_OVER, _TAB_WORD = 23, 3, 5
# (the tabs that do not fit: the theme's two arrows at the end in the 30 kept for them, the tab there
# torn, Civ4Theme_Tab.thm's End_Arrow_Indent and EndCut skin, as oc4wb's palettes; seen so in Wine)
_TAB_CUT = '@GFC_CtrlTheme_Bitmap_Control_Tab_SkinStyle_Top_Begin_BaseLevel_Single|GFC_CtrlTheme_Bitmap_Control_Tab_Skin_EndCut_'
_TAB_ARROWS = ('SF_CtrlTheme_Civ4_Control_Tab_Arrow_LeftButton_Style', 'SF_CtrlTheme_Civ4_Control_Tab_Arrow_RightButton_Style')
_ARROW_INDENT = 30
_TAB_LEAST = 12 # (SkinMinCutSize: less of a tab than this is not shown)
_SMALLEST = (166, 110) # (the window dragged as small as it goes, measured in Wine)


def _moved(ctrl, rect):
	ctrl._rect = rect
	_schedule()


def _tabWidth(label):
	return _width(label) + _TAB_ROOM


def _tabRows(screen, ctrl, x, y, width):
	"""The tabs in one row, each as wide as its word, from the left; when they do not all fit (BUG's
	14), from the first one scrolled to, with an arrow to each side at the end: a click moves the row
	by one tab, until the last fits (seen in Wine). Returns where what is under them starts."""
	tabs = [(i, label, _tabWidth(label)) for i, (form, label) in enumerate(ctrl._tabs)]
	end = x + width
	whole = lambda first: sum(tw - _TAB_OVER for i, label, tw in tabs[first:]) + _TAB_OVER
	scrolls = whole(0) > width
	if scrolls:
		end -= _ARROW_INDENT
		last = 0
		while last < len(tabs) - 1 and whole(last) > end - x:
			last += 1
		ctrl._first = max(0, min(ctrl._first, last))
	else:
		ctrl._first = last = 0
	places, cx = [], x
	for i, label, tw in tabs[ctrl._first:]:
		if cx >= end - _TAB_LEAST:
			break
		places.append((i == ctrl._tab, i, label, tw, cx))
		cx += tw - _TAB_OVER
	for on, i, label, tw, cx in sorted(places): # (the one open over its neighbours)
		cut = cx + tw > end
		back, skin = 'OptTabBack%d' % i, _TAB_CUT if cut else _TAB_SKIN
		screen.addOwnPanel(back, u'', u'', True, False, cx, y + on, end - cx if cut else tw, _TAB_HEIGHT, _cpe.PanelStyles.PANEL_STYLE_MAIN)
		screen.setStyle(back, skin + ('Select' if on else 'Default'))
		screen.setText('OptTab%d' % i, 'Background', _FONT + label + u'</font>', 1 << 0, cx + _TAB_ROOM / 2 - 1, y + _TAB_WORD, 0,
			_cpe.FontTypes.GAME_FONT, _cpe.WidgetTypes.WIDGET_GENERAL, -1, -1)
		screen.setStyle('OptTab%d' % i, '__stone')
		if cut:
			screen._s.get('OptTab%d' % i).clipRect = (cx, y, end - 6, y + _TAB_HEIGHT) # (EndCut_ClipMargin)
	y += _TAB_HEIGHT
	screen.addOwnPanel('OptTabBaseline', u'', u'', True, False, x, y, width, 7, _cpe.PanelStyles.PANEL_STYLE_MAIN)
	screen.setStyle('OptTabBaseline', _TAB_BASELINE)
	if scrolls:
		for k, more in enumerate((ctrl._first > 0, ctrl._first < last)):
			name = 'OptTabScroll%d' % k
			screen.setButtonGFC(name, u'', '', end + 3 + 12 * k, y - _TAB_HEIGHT + 6, 14, 25, _cpe.WidgetTypes.WIDGET_GENERAL, -1, -1,
				_cpe.ButtonStyles.BUTTON_STYLE_STANDARD)
			screen.setStyle(name, _TAB_ARROWS[k])
			screen.enable(name, more)
	return y


def _reveal(ctrl, i, width):
	"""(a tab cut at the end moves the row until it shows whole when it is clicked, as in Wine)"""
	used = lambda: sum(_tabWidth(label) - _TAB_OVER for form, label in ctrl._tabs[ctrl._first:i + 1]) + _TAB_OVER
	if sum(_tabWidth(label) - _TAB_OVER for form, label in ctrl._tabs) + _TAB_OVER > width:
		while ctrl._first < i and used() > width - _ARROW_INDENT:
			ctrl._first += 1


def handleInput(args):
	notify, data, ident, function = args[0], args[1], args[3], args[5]
	ctrl = _state['ctrl']
	if ctrl is None:
		return 0
	if function == 'OptTab' and notify == 0:
		ctrl._tab = ident
		_reveal(ctrl, ident, (ctrl._rect[2] if ctrl._rect else min(ctrl._size[0], _screen().getXResolution())) - 24)
		_schedule()
		return 1
	if function == 'OptTabScroll' and notify == 0:
		ctrl._first += 1 if ident else -1
		_schedule()
		return 1
	if function == 'OptClose' and notify == 0 and ctrl._close is not None:
		if callable(ctrl._close):
			ctrl._close()
			return 1
		n = ctrl._byName.get(ctrl._close)
		if n is not None:
			_call(n, n.callback[2] if n.callback else n.name)
			_schedule()
		return 1
	if function != 'OptW':
		return 0
	n = ctrl._nodes.get(ident)
	if n is None:
		return 0
	if n.disabled:
		return 1
	if n.kind in ('checkbox', 'radio') and notify == 0:
		w = _screen()._s.get('OptW%d' % n.id)
		n.value = bool(w.state) if w is not None else not n.value
		if n.kind == 'radio':
			n.value = True
		_call(n, (n.value, n.callback[2] if n.callback else n.name))
		_schedule()
	elif n.kind == 'button' and notify == 0:
		_call(n, n.callback[2] if n.callback else n.name)
		_schedule()
	elif n.kind in ('hslider', 'vslider') and notify == 20: # NOTIFY_SLIDER_NEWSTOP
		# (NOTIFY_SLIDER_NEWSTOP: the slider pressed or dragged to another stop; it shows it already)
		n.value = int(data)
		_call(n, (int(data), n.callback[2] if n.callback else n.name))
	elif n.kind == 'dropdown' and notify == 11:
		n.value = int(data)
		_call(n, (int(data), n.callback[2] if n.callback else n.name))
		_schedule()
	return 1


def _noRestart(bForceShowing=False):
	"""CvOptionsScreenCallbackInterface.restartPopup: the original's resolution, graphics level,
	single unit graphics, full screen, terrain detail and speakers took a restart; here none does."""
	pass


def _call(n, args):
	if not n.callback:
		return
	module, function = n.callback[0], n.callback[1]
	try:
		m = __import__(module)
		# (no "Program must be restarted" popup: every option here takes effect at once)
		if hasattr(m, 'restartPopup'):
			m.restartPopup = _noRestart
		getattr(m, function)(args)
	except Exception:
		import traceback
		traceback.print_exc()
	if n.name == _LANGUAGE_CONTROL:
		_profile['language'] = max(0, int(args[0]))
	# (every choice kept at once, as the original writes its profile: a player option too)
	_syncPlayerOptions()
	_save()


def language():
	return _profile['language']


def chooseLanguage(number):
	"""From the main menu: what the Game tab's list does."""
	_cpe.CyGame().setCurrentLanguage(int(number))
	_profile['language'] = max(0, int(number))
	_save()


# ---------------------------------------------------------------- in place

# ---------------------------------------------------------------- the clock and the alarm

# The engine's alarm clock (CvPythonExtensions' toggleAlarm and its getters), as in the original:
# set to go off in so many hours and minutes from this minute (Alarm On on the Other tab, with the
# boxes' hours and minutes), with a popup saying when; the interface clock has a * before it while
# it is set; at that minute it rings (its sound and a popup) and is off again. Not in the profile:
# kept until the program ends.
_alarm = {'at': None} # (the minute it goes off, in seconds since the epoch)


def _minuteNow():
	return int(time.time()) // 60 * 60


def _hhmm(t, hours24):
	"""A time as the alarm's popups write it: 6:53, or 6:53 AM with the 12-hour clock."""
	lt = time.localtime(t)
	if hours24:
		return u'%d:%02d' % (lt.tm_hour, lt.tm_min)
	ampm = _cpe.CyTranslator().getText('TXT_KEY_MISC_PM_AFTERNOON' if lt.tm_hour >= 12 else 'TXT_KEY_MISC_AM_MORNING', ())
	return u'%d:%02d%s' % ((lt.tm_hour + 11) % 12 + 1, lt.tm_min, ampm)


def _alarmPopup(key, t):
	try:
		popup = oc4screens.CyPopup(-1, _cpe.EventContextTypes.NO_EVENTCONTEXT, True)
		tr = _cpe.CyTranslator()
		popup.setHeaderString(tr.getText('TXT_KEY_POPUP_ALARM_TITLE', ()), 1 << 2)
		popup.setBodyString(tr.getText(key, (_hhmm(t, _profile['hours24']),)), 1 << 0)
		popup.launch(True, _cpe.PopupStates.POPUPSTATE_IMMEDIATE)
	except Exception:
		import traceback
		traceback.print_exc()


def _toggleAlarm(bOn, iHour=0, iMin=0):
	if bOn:
		_alarm['at'] = _minuteNow() + 60 * (60 * int(iHour) + int(iMin))
		_alarmPopup('TXT_KEY_MISC_ALARM_WILL_GO_OFF', _alarm['at'])
	else:
		_alarm['at'] = None


def _alarmLeft():
	"""Minutes till it goes off (0 when off)."""
	return max(0, (_alarm['at'] - _minuteNow()) // 60) if _alarm['at'] is not None else 0


def _alarmTime(i):
	return time.localtime(_alarm['at'])[i] if _alarm['at'] is not None else -1


def _checkAlarm():
	"""(every frame) The alarm's minute come: it rings."""
	if _alarm['at'] is not None and time.time() >= _alarm['at']:
		_alarm['at'] = None
		try:
			oc4host.audio_play('AS2D_ALARM')
		except Exception:
			pass
		_alarmPopup('TXT_KEY_MISC_ALARM_GOES_OFF', time.time())


_PATTERN = []


def clockText():
	"""getClockText: the time of day as the user's system writes it (the original takes Windows'),
	in 24 hours with the options' 24 Hour Clock; a * before it while the alarm is set."""
	if not _PATTERN:
		try:
			_PATTERN.append(str(oc4host.clock_pattern()))
		except Exception:
			_PATTERN.append('HH:mm')
	pattern = _PATTERN[0]
	if _profile['hours24'] and ('h' in pattern or 'a' in pattern or 't' in pattern):
		sep = ([c for c in pattern if c not in 'Hhm \'at'] or [':'])[0]
		pattern = 'HH%smm' % sep
	lt = time.localtime()
	out, i = [], 0
	while i < len(pattern):
		c = pattern[i]
		n = 1
		while i + n < len(pattern) and pattern[i + n] == c:
			n += 1
		if c == 'H':
			out.append('%02d' % lt.tm_hour if n > 1 else '%d' % lt.tm_hour)
		elif c in 'hK':
			h = (lt.tm_hour + 11) % 12 + 1 if c == 'h' else lt.tm_hour % 12
			out.append('%02d' % h if n > 1 else '%d' % h)
		elif c == 'm':
			out.append('%02d' % lt.tm_min if n > 1 else '%d' % lt.tm_min)
		elif c == 's':
			out.append('%02d' % lt.tm_sec if n > 1 else '%d' % lt.tm_sec)
		elif c in 'at':
			out.append('PM' if lt.tm_hour >= 12 else 'AM')
		elif c == "'":
			n = 1
		else:
			out.append(c * n)
		i += n
	text = u''.join(out).strip()
	return (u'*' if _alarm['at'] is not None else u'') + text


_cpe.isAlarmOn = lambda: _alarm['at'] is not None
_cpe.getAlarmHour = lambda: _alarmTime(3)
_cpe.getAlarmMin = lambda: _alarmTime(4)
_cpe.getAlarmHourLeft = lambda: _alarmLeft() // 60
_cpe.getAlarmMinLeft = lambda: _alarmLeft() % 60
_cpe.toggleAlarm = _toggleAlarm
_cpe.getClockText = clockText
if isinstance(getattr(oc4screens, '_clockText', None), list):
	oc4screens._clockText[0] = clockText
oc4screens.beforeDisplay.append(_checkAlarm)
_cpe.CyGTabCtrl = CyGTabCtrl
_cpe.CyUserProfile = _UserProfile
oc4screens.beforeDisplay.append(relayout)
if isinstance(getattr(oc4screens, 'editTyped', None), list): # (a test's stand-in may not have it)
	oc4screens.editTyped.append(_editTyped)
_load()
if os.environ.get('OC4_LANGUAGE', '').isdigit():
	_profile['language'] = int(os.environ['OC4_LANGUAGE']) # (chosen on the browser version's page, or kept there from here: start.js)
try:
	oc4host.set_language(_profile['language']) # (before the game core reads its texts)
except Exception:
	pass
_applyVolumes()
_applyGraphics()
_applyToggles()
