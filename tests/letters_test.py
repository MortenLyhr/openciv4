# -*- coding: utf-8 -*-
"""python/oc4letters.py, with Python 2.7: stand-ins for the game's CvUtil and BUG's scripts, as they
write Latin-1. Every text it holds gives what the script alone gives; any other one UTF-8."""
import imp
import os
import pickle
import sys
import tempfile

sys.dont_write_bytecode = True
KYIV = u'\u041a\u0438\u0457\u0432'
folder = tempfile.mkdtemp()
scripts = {
	'CvUtil': '''
def convertToStr(s):
	if (isinstance(s, unicode)):
		return s.encode("latin_1")
	return s
def addIcon(s): return convertToStr(s)
''', 'BugUtil': '''
written = []
def logToFile(message):
	if isinstance(message, unicode):
		message = message.encode("iso8859")
	written.append(message)
def log(message): logToFile("INFO " + message)
''', 'EventSigns': '''
class PlotSigns:
	def __init__(self): self.signDict = {}
	def getSign(self, p): return self.signDict.get(p, "")
	def setSign(self, p, s): self.signDict[p] = s
''', 'Other': 'x = 1\n'}
for name in scripts:
	open(os.path.join(folder, name + '.py'), 'w').write(scripts[name])


class Finder(object):  # (as the game's own importer, in sys.meta_path)
	def find_module(self, name, path=None):
		if name in scripts:
			return self
	def load_module(self, name):
		return imp.load_source(name, os.path.join(folder, name + '.py'))


sys.meta_path.append(Finder())
alone = {}
exec scripts['CvUtil'] in alone
sys.path.insert(0, sys.argv[1])
import oc4letters
import CvUtil, BugUtil, EventSigns, Other

for text in [unichr(i) for i in range(256)] + [chr(i) for i in range(256)] + [u'K\xf6ln', '\xd0\x9a', u'', '', None, 7]:
	was, now = alone['convertToStr'](text), CvUtil.convertToStr(text)
	assert was == now and type(was) is type(now), repr(text)
assert CvUtil.convertToStr(KYIV) == CvUtil.addIcon(KYIV) == KYIV.encode('utf-8')

BugUtil.log(u'K\xf6ln'), BugUtil.log(KYIV), BugUtil.log('a')
assert BugUtil.written == ['INFO K\xf6ln', 'INFO ' + KYIV.encode('utf-8'), 'INFO a'], BugUtil.written

signs = EventSigns.PlotSigns()
signs.setSign(0, KYIV), signs.setSign(1, u'K\xf6ln')
assert signs.getSign(0).encode('latin_1') == KYIV.encode('utf-8') and signs.getSign(0) == KYIV
assert signs.getSign(1).encode('latin_1') == 'K\xf6ln' and type(signs.getSign(1)) is unicode
assert type(signs.signDict[0]) is unicode and 'oc4letters' not in pickle.dumps(signs)  # (what BUG saves)
assert signs.getSign(2) == ''
print 'ok'
