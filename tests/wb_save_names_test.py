# -*- coding: utf-8 -*-
"""python/oc4wbsave.py, with Python 2.7: a stand-in for the game's CvWBDesc writes and reads names
Latin-1 has no letters for; one that fails leaves the save before it."""
import imp
import os
import sys
import tempfile

KYIV, KOELN, TYPED = u'\u041a\u0438\u0457\u0432', u'K\xf6ln', u'\u0490\u0430\u043d\u043e\u043a \U0001F600'
EXT = '.CivBeyondSwordWBSave'


class City(object):
	def __init__(self, text, key=None): self.text, self.key = text, key or text
	def getName(self): return self.text
	def getNameKey(self): return self.key


class Player(City):
	getCivilizationDescription = getCivilizationShortDescription = getCivilizationAdjective = lambda self, form: self.text
	getCivilizationDescriptionKey = getCivilizationShortDescriptionKey = getCivilizationAdjectiveKey = City.getNameKey


cpe = imp.new_module('CvPythonExtensions')
cpe.CyCity, cpe.CyPlayer, cpe.getWBSaveExtension = City, Player, lambda: EXT
sys.modules['CvPythonExtensions'] = cpe
folder = tempfile.mkdtemp()
open(os.path.join(folder, 'CvWBDesc.py'), 'w').write('''
fileencoding = "latin_1"
class CvSignDesc:
	def read(self, f): self.szCaption = f.readline().strip().split("=")[1]
class CvPlayerDesc:
	def read(self, f):
		self.szLeaderName = f.readline().strip().split("=")[1].decode(fileencoding)
		self.aszCityList = [f.readline().strip().split("=")[1]]
class CvWBDesc:
	def write(self, path, player, cities, caption):
		f = file(path, "w")
		f.write("LeaderName=%s\\n" % player.getCivilizationDescription(0).encode(fileencoding))
		f.write("CityList=%s\\n" % cities[0].getNameKey())
		f.write("caption=%s\\n" % caption)
		for c in cities:
			f.write("CityName=%s\\n" % (c.getName().encode(fileencoding),))
		f.close()
		return 0
''')


class Finder(object):  # (as the game's own importer, in sys.meta_path)
	def find_module(self, name, path=None):
		if name == 'CvWBDesc':
			return self
	def load_module(self, name):
		module = imp.load_source(name, os.path.join(folder, name + '.py'))
		sys.modules[name] = module
		return module


sys.dont_write_bytecode = True
sys.meta_path.append(Finder())
sys.path.insert(0, sys.argv[1])
import oc4wbsave as names
import CvWBDesc

path = os.path.join(folder, 'a' + EXT)
city = City.__dict__['getName']
cities = [City(TYPED), City(KYIV, u'TXT_KEY_CITY_NAME_KIEV'), City(KOELN, u'TXT_KEY_CITY_NAME_COLOGNE')]
assert CvWBDesc.CvWBDesc().write(path, Player(KYIV, u'TXT_KEY_CIV_X_DESC'), cities, KYIV) == 0
lines = open(path, 'rb').read().replace('\r', '').split('\n')
assert lines[0] == 'LeaderName=TXT_KEY_CIV_X_DESC', lines
assert lines[4] == 'CityName=TXT_KEY_CITY_NAME_KIEV', lines
assert lines[5] == 'CityName=K\xf6ln', lines  # (as ever, though it has a key)
assert max(map(ord, lines[1] + lines[2] + lines[3])) < 128 and ',' not in lines[3] and lines[3].count('=') == 1, lines
assert lines[3].split('=')[1].decode(CvWBDesc.fileencoding) == TYPED
assert City(KYIV, u'TXT_KEY_X').getName() == KYIV  # (only while a save is written)

f = open(path)
p, s = CvWBDesc.CvPlayerDesc(), CvWBDesc.CvSignDesc()
p.read(f), s.read(f)
assert (p.szLeaderName, p.aszCityList, s.szCaption) == (u'TXT_KEY_CIV_X_DESC', [TYPED], KYIV)
for same in ('&#39;', '&#200;', '&#1234567890;', 'a & b', 'K\xf6ln'):
	assert same.decode(names.ENCODING) == same.decode('latin-1'), same

for same in ('Here', 'K\xf6ln', '&#39;'):  # (taken as the file has them: still a str)
	assert names._asRead(same) is same

# A save that fails: the one before it stays, and nothing else is left.
whole = open(path, 'rb').read()
try:
	CvWBDesc.CvWBDesc().write(path, Player(KOELN), [City(KOELN), None], u'')
	assert False, 'did not fail'
except AttributeError:
	pass
assert open(path, 'rb').read() == whole
assert [n for n in os.listdir(folder) if n.startswith('a')] == ['a' + EXT]
assert City(KYIV, u'TXT_KEY_X').getName() == KYIV
print 'ok'
