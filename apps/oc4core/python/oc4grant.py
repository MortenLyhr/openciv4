## openciv4: a mod that wants to save files, in a game that is locked in (apps/oc4start).
##
## There a mod's folder is read only. When one of its scripts is refused as it opens a file to write,
## the player is asked, by the program that started the game, whether the mod may write in that folder.
## The script gets its error as ever: the folder is open when the game is started again, which is done
## at once when nothing has been played yet. It gets that error once for each file: BUG tries its settings
## again at every event of the game, with a message on the screen each time. What it writes after that goes
## nowhere.

import __builtin__
import errno
import os
import sys

_open = __builtin__.open
_CLOSED = (errno.EACCES, errno.EPERM, errno.EROFS)
_asked = {}
_told = {}


def _closed(name, mode, error):
	return (isinstance(name, basestring) and [c for c in mode if c in 'wa+']
		and getattr(error, 'errno', None) in _CLOSED)


# Whether the script was told already that this file cannot be written. (not one it also wants to read)
def _again(name, mode):
	if '+' in mode:
		return False
	name = os.path.abspath(name)
	if name in _told:
		return True
	_told[name] = True
	return False


def _refused(name, mode, error):
	if not _closed(name, mode, error):
		return
	folder = os.path.realpath(os.path.dirname(os.path.abspath(name)))
	if folder in _asked:
		return
	_asked[folder] = True
	if isinstance(folder, unicode):
		folder = folder.encode('utf-8')
	import oc4host
	oc4host.ask_folder(folder)


def open(name, mode='r', buffering=-1):
	try:
		return _open(name, mode, buffering)
	except IOError, e:
		try:
			_refused(name, mode, e)
			if _closed(name, mode, e) and _again(name, mode):
				return _open(os.devnull, mode, buffering)
		except Exception:
			pass
		raise e


# K-Mod's change to BUG's BugPath.initDataFolder, which AdvCiv and Realism Invictus have too, keeps the settings
# in "My Games/Beyond the Sword/<mod>/Settings", copied there from the mod's own Settings (read in the mods'
# Python). Locked in no mod writes there: a new player got messages at every start, and one with that folder
# from the original game could not save a setting. So there such a mod is pointed at its own folder, the one the
# player is asked about. The folder in My Games is left as it is, and not read.
def _ownSettings(m):
	first = m.initDataFolder
	if 'copytree' not in first.func_code.co_names:
		_besideSettings(m)
		return
	findDir, makeDir = m.findDir, m.makeDir
	own = []

	def initDataFolder():
		if not m._dataFolderInitDone and m.setDataDir(m.getModDir()):
			own.append(m._settingsDir)
			info = m.join(m._dataDir, m.INFO_FOLDER)
			if m.isdir(info):
				m._infoDir = info
			m._dataFolderInitDone = True
		return first() # (nothing more to do, or no Settings in the mod's folder: as ever)

	# A folder a script wants beside Settings (the Autolog's): in it, the only place that may be written in.
	def find(name):
		path = findDir(name)
		if path is None and own and m.isdir(m.join(own[0], name)):
			path = m.join(own[0], name)
		return path

	def make(name):
		m.initDataFolder()
		if own:
			path = m.join(own[0], name)
			try:
				if not m.isdir(path):
					os.makedirs(path)
				return path
			except OSError:
				pass
		return makeDir(name)

	m.initDataFolder, m.findDir, m.makeDir = initDataFolder, find, make


# BUG's own BugPath keeps the settings in UserSettings in the mod's folder, and makes the Autolog's folder beside it,
# as the scripts are loaded. Locked in that is refused, and BUG expects another error there (IOError, where
# os.makedirs raises OSError): the autolog and the reminders were not loaded. So the folder is then made in
# UserSettings. One that is there already is used as ever.
def _besideSettings(m):
	findDir, makeDir, settingsDir = m.findDir, m.makeDir, m.getSettingsDir

	def find(name):
		path = findDir(name)
		if path is None:
			path = m.join(settingsDir(), name)
			if not m.isdir(path):
				path = None
		return path

	def make(name):
		try:
			return makeDir(name)
		except OSError, e:
			settings = settingsDir()
			if e.errno not in _CLOSED or not settings:
				raise
		path = m.join(settings, name)
		try:
			if not m.isdir(path):
				os.makedirs(path)
			return path
		except OSError:
			return settings # (not open yet: the player is asked when a file is written there)

	m.findDir, m.makeDir = find, make


# Asked before the game's own importer, which then loads the module.
class _BugPath(object):
	def find_module(self, fullname, path=None):
		if fullname != 'BugPath':
			return None
		for finder in sys.meta_path:
			if finder is not self:
				self._loader = finder.find_module(fullname, path)
				if self._loader is not None:
					return self
		return None

	def load_module(self, fullname):
		known = fullname in sys.modules
		module = self._loader.load_module(fullname)
		if not known:
			try:
				_ownSettings(module)
			except AttributeError:
				pass # (another BugPath than the ones known: as it is)
		return module


def install():
	__builtin__.open = open
	sys.meta_path.insert(0, _BugPath())
