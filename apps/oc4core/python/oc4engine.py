## openciv4: the engine-side classes of CvPythonExtensions.
##
## In the original game Civ4BeyondSword.exe adds these to the module the DLL publishes
## into. CyFractal wraps a DLL object and is registered from C++ (EngineClasses.cpp);
## everything here is plain Python. Classes the headless host has no use for yet are
## stubs: each method returns 0, and outside graphics/UI also logs its first call (with
## OC4_STUB_LOG set, the graphics and UI ones too: what the scripts still miss).

import re
import sys
import oc4host
import CvPythonExtensions as _cpe


# Like the original engine: print goes to PythonDbg.log, errors also to PythonErr.log.
class _LogWriter(object):
	def __init__(self, logName, echo=None):
		self.logName = logName
		self.echo = echo

	def write(self, text):
		oc4host.log(self.logName, text)
		if self.echo:
			self.echo.write(text)

	def flush(self):
		pass

sys.stdout = _LogWriter('PythonDbg.log')
sys.stderr = _LogWriter('PythonErr.log', sys.__stderr__)


# The original writes CivilizationIV.ini in My Games, Beyond the Sword as it first runs, and mods know the
# folder of the saves by it (BUG's BugPath.setRootDir). Where only openciv4 has run there is the
# folder and no such file: BUG said "Cannot find CivilizationIV.ini" and "Could not find Saves
# directory", and its own saves (a game's start, end and exit) were not made. So a script that asks
# whether the file is there is told yes; none is written, the folder is the original's.
def _knowOriginalsFolder(path):
	isfile = path.isfile

	def there(name):
		if isfile(name):
			return True
		try:
			folder, last = path.split(name)
			if last.lower() != 'civilizationiv.ini' or not path.isdir(folder):
				return False
			above, own = path.split(folder)
			return own.lower() == 'beyond the sword' and path.basename(above).lower() == 'my games'
		except Exception:
			return False
	path.isfile = there

	# Locked in on Windows (apps/oc4start) the game may look into Beyond the Sword, but not at My Games
	# round it: BUG asks for that one first, was told no and looked no further. It is there when the
	# folder in it is.
	isdir = path.isdir

	def folderThere(name):
		if isdir(name):
			return True
		try:
			return path.basename(path.normpath(name)).lower() == 'my games' and isdir(path.join(name, 'Beyond the Sword'))
		except Exception:
			return False
	path.isdir = folderThere

_knowOriginalsFolder(__import__('os').path)


# On a Mac BUG looks for that folder where the old Mac edition had it, "~/Documents/Civilization IV
# Beyond the Sword" (BugPath.initRootFolder), not where openciv4 keeps the saves. It takes the folder
# from a script CvAltRoot first, if there is one (BUG's Info/CvAltRoot.py says how): this one, when
# neither the mod nor the player has their own (asked last, after the game's own importer).
class _AltRoot(object):
	def _folder(self):
		import os
		folder = os.path.join(os.path.dirname(os.path.dirname(oc4host.profile_path())), 'Beyond the Sword')
		return os.path.isdir(folder) and folder or None

	def find_module(self, fullname, path=None):
		return fullname == 'CvAltRoot' and self._folder() and self or None

	def load_module(self, fullname):
		import imp
		module = sys.modules.setdefault(fullname, imp.new_module(fullname))
		module.__loader__ = self
		module.rootDir = self._folder()
		return module

if sys.platform == 'darwin':
	sys.meta_path.append(_AltRoot())


# The original event scripts sort (value, city) tuples. On a tie Python 2 compares the objects
# by memory address, so a game's outcome would depend on where they happen to live (Influenza
# picks the cities it hits this way). Ties go by the game's own ids instead.
def _orderBy(cls, key):
	# (scripts also test `None == city`: anything else keeps Python's own comparison)
	def compare(a, b):
		if isinstance(a, cls) and isinstance(b, cls):
			return cmp(key(a), key(b))
		return cmp(id(a), id(b))
	cls.__cmp__ = compare

_orderBy(_cpe.CyCity, lambda c: (c.getOwner(), c.getID()))
_orderBy(_cpe.CyPlot, lambda p: (p.getX(), p.getY()))
_orderBy(_cpe.CyPlayer, lambda p: p.getID())


class _Stub(object):
	_silent = False
	_logAll = __import__('os').environ.get('OC4_STUB_LOG') is not None

	def __init__(self, *args, **kwargs):
		pass

	def __getattr__(self, name):
		if name.startswith('__'):
			raise AttributeError(name)
		what = type(self).__name__ + '.' + name
		silent = self._silent and not self._logAll
		def method(*args, **kwargs):
			if not silent:
				oc4host.unimplemented(what)
			return 0
		return method


# Globals the scripts use unqualified (from CvPythonExtensions import *).
true = True
false = False

def NiTextOut(text):
	pass

# The game's own CvUtil.shuffle calls this for its map scripts ("implemented in C for speed"): the
# list filled with 0..num-1 in random order. The steps are the SDK's shuffleArray (CvGameCoreUtils.cpp);
# that the original's own function takes the same random numbers is not known.
def shuffleList(num, rand, shuffled):
	shuffled[:] = range(num)
	for i in xrange(num):
		j = rand.get(num - i, "shuffleList") + i
		shuffled[i], shuffled[j] = shuffled[j], shuffled[i]


# The cheat level, 0 without cheats and in a game with others: the game's own CvEventManager asks it in its debug
# popups, and K-Mod's kind of BUG (AdvCiv) at every key, with an error on the screen each time where it is missing.
def getChtLvl():
	return oc4host.cheat_level()


class CyPythonMgr(object):
	def allowDefaultImpl(self):
		oc4host.allow_default_impl()

	# CvAppInterface.init() points sys.stdout/stderr at these (CvUtil.RedirectDebug/Error).
	def debugMsg(self, msg):
		oc4host.log('PythonDbg.log', msg)

	def errorMsg(self, msg):
		oc4host.log('PythonErr.log', msg)
		sys.__stderr__.write(msg.encode('utf-8', 'replace') if isinstance(msg, unicode) else msg)

	debugMsgWide = debugMsg
	errorMsgWide = errorMsg


class CyTranslator(object):
	_tags = re.compile(r'<[^>]*>')

	def getText(self, key, args=()):
		return oc4host.get_text(key, args)

	def getObjectText(self, key, form):
		return oc4host.get_object_text(key, form)

	def getColorText(self, key, args, color):
		return self.changeTextColor(self.getText(key, args), color)

	def changeTextColor(self, text, color):
		# The DLL's SETCOLR/ENDCOLR markup with the colour info's RGBA in 0..255.
		c = _cpe.CyGlobalContext().getColorInfo(color).getColor()
		return u"<color=%d,%d,%d,%d>%s</color>" % (int(c.r * 255), int(c.g * 255), int(c.b * 255), int(c.a * 255), text)

	def stripHTML(self, text):
		return self._tags.sub(u'', text)


class FracVals(object):
	FRAC_WRAP_X = 0x0001
	FRAC_WRAP_Y = 0x0002
	FRAC_PERCENT = 0x0004
	FRAC_POLAR = 0x0008
	FRAC_CENTER_RIFT = 0x0010
	FRAC_INVERT_HEIGHTS = 0x0020
	DEFAULT_FRAC_X_EXP = 7
	DEFAULT_FRAC_Y_EXP = 6

_cpe.CyFractal.FracVals = FracVals


# The engine's own lists, their values as the original's scripts see them (printed from its Python,
# int(NotifyCode.NOTIFY_CHARACTER) and so on, in the running game): mods compare with numbers, and
# BUG's scripts have them in dictionaries.
class NotifyCode(object):
	NOTIFY_CLICKED = 0; NOTIFY_DBL_CLICKED = 1; NOTIFY_FOCUS = 2; NOTIFY_UNFOCUS = 3; NOTIFY_CURSOR_MOVE_ON = 4
	NOTIFY_CURSOR_MOVE_OFF = 5; NOTIFY_CHARACTER = 6; NOTIFY_SCROLL_UP = 7; NOTIFY_SCROLL_DOWN = 8; NOTIFY_NEW_HORIZONTAL_STOP = 9
	NOTIFY_NEW_VERTICAL_STOP = 10; NOTIFY_LISTBOX_ITEM_SELECTED = 11; NOTIFY_FLYOUT_ITEM_SELECTED = 12; NOTIFY_MOUSEMOVE = 12
	NOTIFY_MOUSEWHEELUP = 14; NOTIFY_MOUSEWHEELDOWN = 15; NOTIFY_LINKEXECUTE = 18; NOTIFY_MOVIE_DONE = 19; NOTIFY_SLIDER_NEWSTOP = 20
	NOTIFY_TABLE_HEADER_SELECTED = 21


class MouseFlags(object):
	MOUSE_LBUTTON = 1; MOUSE_STATE = 1; MOUSE_RBUTTON = 2; MOUSE_SHIFT = 4; MOUSE_CONTROL = 8; MOUSE_MBUTTON = 16; MOUSE_XBUTTON1 = 32
	MOUSE_XBUTTON2 = 64; MOUSE_EVENT = 4096; MOUSE_MOUSEMOVE = 4096; MOUSE_LBUTTONDOWN = 8192; MOUSE_LBUTTONUP = 16384
	MOUSE_LBUTTONDBLCLK = 32768; MOUSE_RBUTTONDOWN = 65536; MOUSE_RBUTTONUP = 131072; MOUSE_RBUTTONDBLCLK = 262144
	MOUSE_MBUTTONDOWN = 524288; MOUSE_MBUTTONUP = 1048576; MOUSE_MBUTTONDBLCLK = 2097152; MOUSE_XBUTTONDOWN = 8388608
	MOUSE_CLICKED = 8986624; MOUSE_XBUTTONUP = 16777216; MOUSE_RELEASED = 17973248; MOUSE_XBUTTONDBLCLK = 33554432
	MOUSE_DBLCLICKED = 35946496; MOUSE_MOUSEWHEELUP = 67108864; MOUSE_MOUSEWHEELDOWN = 134217728


class WidgetAnim(object):
	WA_IDLE = 0; WA_FOCUS = 1; WA_UNFOCUS = 2; WA_LMB_CLICKED = 3; WA_LMB_RELEASED = 4; WA_RMB_CLICKED = 5; WA_RMB_RELEASED = 6
	WA_MOUSE_OVER = 7; WA_MOUSE_OFF = 8; WA_DISABLED = 9


class CheckBoxStates(object):
	OFF = 0; ON = 1


class InputTypes(object):
	pass

# The SDK's FInputDevice::InputType, the codes kbdEvent hands the scripts.
for _i, _name in enumerate(['ESCAPE'] + [str(d) for d in range(10)] + ['MINUS'] + [chr(c) for c in range(ord('A'), ord('Z') + 1)] + (
		'EQUALS BACKSPACE TAB LBRACKET RBRACKET RETURN LCONTROL SEMICOLON APOSTROPHE GRAVE LSHIFT BACKSLASH COMMA PERIOD SLASH '
		'RSHIFT NUMPADSTAR LALT SPACE CAPSLOCK F1 F2 F3 F4 F5 F6 F7 F8 F9 F10 F11 F12 NUMLOCK SCROLL NUMPAD0 NUMPAD1 NUMPAD2 '
		'NUMPAD3 NUMPAD4 NUMPAD5 NUMPAD6 NUMPAD7 NUMPAD8 NUMPAD9 NUMPADMINUS NUMPADPLUS NUMPADPERIOD NUMPADEQUALS AT UNDERLINE COLON '
		'NUMPADENTER RCONTROL VOLUMEDOWN VOLUMEUP NUMPADCOMMA NUMPADSLASH SYSRQ RALT PAUSE HOME UP PGUP LEFT RIGHT END DOWN PGDN '
		'INSERT DELETE').split()):
	setattr(InputTypes, 'KB_' + _name, _i + 1)
InputTypes.NUM_INPUT_TYPE = 116


# Engine classes the host does not implement yet. Graphics and UI have nothing to do
# headless; the others log their first use.
for _name in ['CyAudioGame', 'CyCamera', 'CyEngine', 'CyGFlyoutMenu', 'CyGInterfaceScreen', 'CyGTabCtrl', 'CyGlobeLayerManager',
		'CyInterface', 'CyInterfaceScreen', 'CyPopup', 'CyPopupInfo', 'CyUnitEntity']:
	globals()[_name] = type(_name, (_Stub,), {'_silent': True})
for _name in ['CyDiplomacy', 'CyMessageControl', 'CyPitboss', 'CyUserProfile', 'CyVariableSystem', 'CyGet']:
	globals()[_name] = type(_name, (_Stub,), {})


class CyStatistics(object):
	"""A player's game statistics as the game core records them from its events (CvStatistics, saved
	with the game): units built, killed and lost by type, buildings built, cities built and razed,
	religions founded, golden ages. Players never alive have none (asking would make a record)."""

	def _get(self, iPlayer, index):
		"""Value number index of the game core's report (oc4host.player_statistics): 0 victory, 1 time
		played, 2 leader, 3 cities built, 4 razed, 5 golden ages, then built, killed, lost for each
		unit, built for each building, founded for each religion."""
		gc = _cpe.CyGlobalContext()
		iPlayer = int(iPlayer)
		if index < 0 or iPlayer < 0 or iPlayer >= gc.getMAX_PLAYERS() or not gc.getPlayer(iPlayer).isEverAlive():
			return 0
		values = oc4host.player_statistics(iPlayer)
		if len(values) != 6 + 3 * gc.getNumUnitInfos() + gc.getNumBuildingInfos() + gc.getNumReligionInfos():
			return 0
		return values[index] if index < len(values) else 0

	def _unit(self, iUnit, offset):
		return 6 + 3 * int(iUnit) + offset if 0 <= int(iUnit) < _cpe.CyGlobalContext().getNumUnitInfos() else -1

	def getPlayerNumUnitsBuilt(self, iPlayer, iUnit):
		return self._get(iPlayer, self._unit(iUnit, 0))

	def getPlayerNumUnitsKilled(self, iPlayer, iUnit):
		return self._get(iPlayer, self._unit(iUnit, 1))

	def getPlayerNumUnitsLost(self, iPlayer, iUnit):
		return self._get(iPlayer, self._unit(iUnit, 2))

	def getPlayerNumBuildingsBuilt(self, iPlayer, iBuilding):
		gc = _cpe.CyGlobalContext()
		if not 0 <= int(iBuilding) < gc.getNumBuildingInfos():
			return 0
		return self._get(iPlayer, 6 + 3 * gc.getNumUnitInfos() + int(iBuilding))

	def getPlayerNumCitiesBuilt(self, iPlayer):
		return self._get(iPlayer, 3)

	def getPlayerNumCitiesRazed(self, iPlayer):
		return self._get(iPlayer, 4)

	def getPlayerNumGoldenAges(self, iPlayer):
		return self._get(iPlayer, 5)

	def getPlayerReligionFounded(self, iPlayer, iReligion):
		gc = _cpe.CyGlobalContext()
		if not 0 <= int(iReligion) < gc.getNumReligionInfos():
			return False
		return self._get(iPlayer, 6 + 3 * gc.getNumUnitInfos() + gc.getNumBuildingInfos() + int(iReligion)) != 0

	def getPlayerTimePlayed(self, iPlayer):
		return self._get(iPlayer, 1)

# No tech splash popups without a screen.
CyInterface.noTechSplash = lambda self: True


for _name in ['true', 'false', 'NiTextOut', 'shuffleList', 'getChtLvl', 'CyPythonMgr', 'CyStatistics', 'CyTranslator', 'NotifyCode', 'MouseFlags', 'WidgetAnim', 'CheckBoxStates', 'InputTypes'] +[n for n, v in globals().items() if isinstance(v, type) and issubclass(v, _Stub) and v is not _Stub]:
	if not hasattr(_cpe, _name):
		setattr(_cpe, _name, globals()[_name])


# CyMap.rebuild as the WorldBuilder's scripts call it (CvWBDesc.applyMap): the wraps as 0 or 1,
# no custom map options as None; the binding takes bools and an int there.
if hasattr(_cpe, 'CyMap') and hasattr(_cpe.CyMap, 'rebuild'):
	_cyMapRebuild = _cpe.CyMap.rebuild
	def _rebuild(self, iGridW, iGridH, iTop, iBottom, bWrapX, bWrapY, eWorldSize, eClimate, eSeaLevel, iNumCustom=0, aeCustom=None):
		return _cyMapRebuild(self, int(iGridW), int(iGridH), int(iTop), int(iBottom), bool(bWrapX), bool(bWrapY), int(eWorldSize), int(eClimate),
			int(eSeaLevel), int(iNumCustom or 0) if aeCustom is not None else 0, 0)
	_cpe.CyMap.rebuild = _rebuild


# The game core's members its library on Windows does not export to the engine, asked through its own Python API
# (PythonHost::askCore): the same member, called here. Each takes the call's arguments as one tuple.
def core_getNumTechInfos(argsList):
	return _cpe.CyGlobalContext().getNumTechInfos()

def core_getNumCivicInfos(argsList):
	return _cpe.CyGlobalContext().getNumCivicInfos()

def core_getNumReligionInfos(argsList):
	return _cpe.CyGlobalContext().getNumReligionInfos()

def core_isHiddenNationality(argsList):
	return _cpe.CyGlobalContext().getUnitInfo(argsList[0]).isHiddenNationality()

def core_isVassal(argsList):
	return _cpe.CyGlobalContext().getTeam(argsList[0]).isVassal(argsList[1])

def core_getSecretaryGeneral(argsList):
	return _cpe.CyGlobalContext().getGame().getSecretaryGeneral(argsList[0])

def core_isTeamAlive(argsList):
	return int(_cpe.CyGlobalContext().getTeam(argsList[0]).isAlive())
