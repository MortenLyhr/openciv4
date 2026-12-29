## Letters the game's scripts have no room for.
##
## The scripts turn a text into bytes in Latin-1 (CvUtil.convertToStr and a few lines of their own),
## which stops with an error at any other letter, as in Ukrainian or Polish: a game's start was left
## half done, a sign or a new profile was not there. Here such a text becomes UTF-8 instead, which the
## engine's side takes everywhere. A text Latin-1 can hold gives what it always gave.
##
## No script's code is changed, a mod's neither: the function is put in when the script is loaded.

import sys


def fits(text):
	"""True where Latin-1 holds the text (as bytes it is one already)."""
	if isinstance(text, unicode):
		try:
			text.encode('latin-1')
		except UnicodeError:
			return False
	return True


class Letters(unicode):
	"""A text whose encode gives UTF-8 where the encoding asked for can't hold it, for a script that
	does the encoding itself. Only handed to such a script: never kept, it must not get into a save."""
	def encode(self, *args):
		try:
			return unicode.encode(self, *args)
		except UnicodeEncodeError:
			return unicode.encode(self, 'utf-8')


def safe(text):
	return text if fits(text) else Letters(text)


_patches = {}  # a script's name: what is done to it when it is loaded


def onLoad(name, patch):
	_patches[name] = patch


def _cvUtil(module):
	convert = module.convertToStr
	def convertToStr(s):
		"if the string is unicode, convert it to str: Latin-1, or UTF-8 where that can't hold it"
		if fits(s):
			return convert(s)
		return s.encode('utf-8')
	module.convertToStr = convertToStr


def _bugUtil(module):
	"""BUG's log: a message with such a letter was left out of it."""
	log = module.logToFile
	def logToFile(message):
		if not fits(message):
			message = message.encode('utf-8')
		return log(message)
	module.logToFile = logToFile


def _eventSigns(module):
	"""BUG's signs on the map. The script keeps their texts in the save: those stay as they are."""
	get = module.PlotSigns.getSign.im_func
	def getSign(self, ePlayer):
		return safe(get(self, ePlayer))
	module.PlotSigns.getSign = getSign


onLoad('CvUtil', _cvUtil)
onLoad('BugUtil', _bugUtil)
onLoad('EventSigns', _eventSigns)


# Asked before the game's own importer, which then loads the module.
class _Hook(object):
	def find_module(self, fullname, path=None):
		if fullname not in _patches:
			return None
		for finder in sys.meta_path:
			if finder is not self:
				loader = finder.find_module(fullname, path)
				if loader is not None:
					return _Loader(loader)
		return None


class _Loader(object):
	def __init__(self, loader):
		self._loader = loader

	def load_module(self, fullname):
		known = fullname in sys.modules
		module = self._loader.load_module(fullname)
		if not known:
			try:
				_patches[fullname](module)
			except AttributeError:
				pass  # (a mod's script built another way: as it is)
		return module


sys.meta_path.insert(0, _Hook())
