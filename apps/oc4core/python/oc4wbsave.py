## Names in a WorldBuilder save that its file has no letters for.
##
## The game's script (pyWB/CvWBDesc.py) writes the file in Latin-1 (its fileencoding), so a name with
## any other letter, as in Ukrainian or Polish, stopped it halfway and left a file cut off. Here:
##
## * A name of the game's own (a leader, a civilization, a city of its list) that Latin-1 can't hold is
##   written as its text key, as the game's own scenarios have it ("CityName=TXT_KEY_CITY_NAME_..."):
##   each game then shows it in its own language. Beyond the Sword's script writes the key always; the
##   older game's, and mods built on it, write the text on the screen.
## * Any other such name, one a player typed, keeps its line, each letter outside Latin-1 as a number
##   (&#1050;). That way of writing is OpenCiv4's own; it is read back here.
## * What Latin-1 can hold is written as ever, byte for byte.
## * The file gets its name when it is whole: a save that fails leaves the one before it as it was.
##
## The script's own fileencoding and file are set, not its code changed, so a mod's CvWBDesc works too.

import __builtin__
import codecs
import os
import re

import oc4letters

ENCODING = 'oc4_wb'
_PART = '.part'
_CODE = re.compile(r'&#(\d{3,7});')


def encode(text, errors='strict'):
	if isinstance(text, str):
		return text, len(text)
	return text.encode('latin-1', 'xmlcharrefreplace'), len(text)


def _letter(match):
	n = int(match.group(1))
	# (up to 255 the file has the letter itself: such a code is somebody's own text)
	if n < 256 or n > 0x10FFFF or 0xD800 <= n < 0xE000:
		return match.group(0)
	return ('\\U%08x' % n).decode('unicode-escape')  # (two units on Windows for one past 0xFFFF)


def decode(data, errors='strict'):
	if isinstance(data, unicode):
		text = data
	else:
		text = str(data).decode('latin-1')
	return _CODE.sub(_letter, text), len(data)


def _asRead(text):
	"""A text the script takes as the file has it: changed only if it holds such a letter."""
	if isinstance(text, str) and '&#' in text:
		name = decode(text)[0]
		if name != text.decode('latin-1'):
			return name
	return text


def _search(name):
	if name == ENCODING:
		return codecs.CodecInfo(encode, decode, name=ENCODING)
	return None


codecs.register(_search)


class _Writer(object):
	"""The save being written, under another name until it is whole."""
	def __init__(self, path, mode, buffering, opened):
		self._path, self._part = path, path + _PART
		self._file = __builtin__.file(self._part, mode, buffering)
		self.closed = False
		opened.append(self)

	def write(self, text):
		self._file.write(encode(text)[0])

	def writelines(self, lines):
		for line in lines:
			self.write(line)

	def flush(self):
		self._file.flush()

	def close(self):
		if self.closed:
			return
		self.closed = True
		self._file.close()
		if os.name == 'nt' and os.path.exists(self._path):  # (Windows does not rename over a file)
			os.remove(self._path)
		os.rename(self._part, self._path)

	def drop(self):
		"""Failed: nothing is left of it."""
		if not self.closed:
			self.closed = True
			self._file.close()
			os.remove(self._part)


def _orKey(get, getKey):
	"""get, or the text's key where Latin-1 can't hold the text and it has one."""
	def name(self, *args):
		text = get(self, *args)
		if isinstance(text, unicode) and not oc4letters.fits(text):
			key = getKey(self)
			if key.startswith('TXT_KEY_'):
				return key
		return text
	return name


def _named(cpe):
	"""The game core's names a save has: class, function, the function of its key."""
	return ((cpe.CyPlayer, 'getName', 'getNameKey'), (cpe.CyPlayer, 'getCivilizationDescription', 'getCivilizationDescriptionKey'),
		(cpe.CyPlayer, 'getCivilizationShortDescription', 'getCivilizationShortDescriptionKey'),
		(cpe.CyPlayer, 'getCivilizationAdjective', 'getCivilizationAdjectiveKey'), (cpe.CyCity, 'getName', 'getNameKey'))


def patch(module):
	"""A CvWBDesc, the game's or a mod's, made to write and read such names."""
	import CvPythonExtensions as cpe
	opened = []
	module.fileencoding = ENCODING

	def opener(real):
		def open_(path, mode='r', buffering=-1):
			if mode[:1] == 'w' and path.endswith(cpe.getWBSaveExtension()):
				return _Writer(path, mode, buffering, opened)
			return real(path, mode, buffering)
		return open_
	module.file, module.open = opener(__builtin__.file), opener(__builtin__.open)

	write = module.CvWBDesc.write.im_func
	def writeWhole(self, *args):
		kept = [(cls, name, getattr(cls, name)) for cls, name, key in _named(cpe)]
		for cls, name, key in _named(cpe):
			setattr(cls, name, _orKey(getattr(cls, name), getattr(cls, key)))
		try:
			return write(self, *args)
		finally:
			for cls, name, get in kept:
				setattr(cls, name, get)
			for f in opened:
				f.drop()
			del opened[:]
	module.CvWBDesc.write = writeWhole

	# (these two the script takes from the file as they are, not through fileencoding)
	sign = module.CvSignDesc.read.im_func
	def readSign(self, f):
		result = sign(self, f)
		self.szCaption = _asRead(self.szCaption)
		return result
	module.CvSignDesc.read = readSign

	player = module.CvPlayerDesc.read.im_func
	def readPlayer(self, f):
		result = player(self, f)
		self.aszCityList = [_asRead(name) for name in self.aszCityList]
		return result
	module.CvPlayerDesc.read = readPlayer


oc4letters.onLoad('CvWBDesc', patch)
