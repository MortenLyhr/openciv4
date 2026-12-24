"""python/oc4grant.py, with Python 2.7: locked in, a mod with K-Mod's change to BUG's BugPath (AdvCiv, Realism
Invictus) keeps its settings in its own folder, and makes a folder beside them in it, and a mod without that folder
is as ever; BUG's own BugPath makes a folder in its settings only when it is refused beside them."""
import errno
import imp
import os
import shutil
import sys
import tempfile

grant = imp.load_source('oc4grant', sys.argv[1])
SOURCE = '''
import os, shutil
join, isdir = os.path.join, os.path.isdir
INFO_FOLDER, ROOT, MOD = 'Info', %r, %r
_dataDir = _settingsDir = _infoDir = None
_dataFolderInitDone = False
def getModDir(): return MOD
def initDataFolder():
	global _dataFolderInitDone
	if _dataFolderInitDone: return
	%s
	for d in (ROOT, MOD):
		if setDataDir(d): break
	_dataFolderInitDone = True
def setDataDir(d):
	global _dataDir, _settingsDir
	if not isdir(join(d, 'Settings')): return False
	_dataDir, _settingsDir = d, join(d, 'Settings')
	return True
def getDataDir():
	initDataFolder()
	return _dataDir
def getSettingsDir():
	initDataFolder()
	return _settingsDir
def findDir(name):
	path = join(getDataDir(), name)
	return isdir(path) and path or None
def makeDir(name):
	os.makedirs(join(getDataDir(), name))
	return join(getDataDir(), name)
def findOrMakeDir(name): return findDir(name) or makeDir(name)
'''
KMOD = "if not isdir(join(ROOT, 'Settings')): shutil.copytree(join(MOD, 'Settings'), join(ROOT, 'Settings'))"
top = tempfile.mkdtemp()


class Importer(object):
	def find_module(self, name, path=None):
		return name == 'BugPath' and self or None

	def load_module(self, name):
		module = sys.modules[name] = imp.new_module(name)
		exec self.source in module.__dict__
		return module


importer = Importer()
sys.meta_path.append(importer)
grant.install()


def load(name, change, settings=True):
	root, mod = os.path.join(top, name, 'root'), os.path.join(top, name, 'mod')
	os.makedirs(root)
	os.makedirs(settings and os.path.join(mod, 'Settings') or mod)
	importer.source = SOURCE % (root, mod, change)
	sys.modules.pop('BugPath', None)
	import BugPath
	return BugPath, root, mod

try:
	# a new player: nothing is copied, and the Autolog's folder is in Settings
	m, root, mod = load('new', KMOD)
	assert m.getDataDir() == mod and m._settingsDir == os.path.join(mod, 'Settings')
	assert os.listdir(root) == []
	assert m.findDir('Autolog') is None
	log = m.findOrMakeDir('Autolog')
	assert log == os.path.join(mod, 'Settings', 'Autolog') and os.path.isdir(log)
	assert m.findOrMakeDir('Autolog') == log
	# one with the folder from the original game
	m, root, mod = load('old', KMOD)
	os.makedirs(os.path.join(root, 'Settings'))
	assert m.getDataDir() == mod
	# (asked for a folder first of all)
	m, root, mod = load('first', KMOD)
	assert m.makeDir('Autolog') == os.path.join(mod, 'Settings', 'Autolog')
	# a K-Mod kind without Settings of its own: as ever
	m, root, mod = load('none', KMOD, settings=False)
	os.makedirs(os.path.join(root, 'Settings'))
	assert m.getDataDir() == root and m.findOrMakeDir('Autolog') == os.path.join(root, 'Autolog')
	# BUG's own
	m, root, mod = load('bug', 'pass')
	os.makedirs(os.path.join(root, 'Settings'))
	assert m.getDataDir() == root and m.findOrMakeDir('Autolog') == os.path.join(root, 'Autolog')
	# refused beside the settings: in them. (refused by name, as folder rights are not the same on Windows)
	m, root, mod = load('locked', 'pass')
	settings, closed, error = os.path.join(mod, 'Settings'), [mod], [errno.EACCES]
	makedirs = os.makedirs
	def refuse(path):
		if os.path.dirname(path) in closed:
			raise OSError(error[0], 'refused', path)
		makedirs(path)
	os.makedirs = refuse
	try:
		closed.append(settings)
		assert m.findDir('Autolog') is None and m.findOrMakeDir('Autolog') == settings
		closed.remove(settings)
		log = m.findOrMakeDir('Autolog')
		assert log == os.path.join(settings, 'Autolog') and os.path.isdir(log)
		assert m.findDir('Autolog') == log and m.findOrMakeDir('Autolog') == log
		# one that is there already goes first
		makedirs(os.path.join(mod, 'Autolog'))
		assert m.findOrMakeDir('Autolog') == os.path.join(mod, 'Autolog')
		# another error is the script's own
		error[0] = errno.ENOSPC
		try:
			m.findOrMakeDir('Other')
		except OSError, e:
			assert e.errno == errno.ENOSPC
		else:
			assert False
	finally:
		os.makedirs = makedirs
finally:
	shutil.rmtree(top)
print 'ok'
