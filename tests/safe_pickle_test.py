"""python/oc4safe.py, with Python 2.7: plain data and the game's own objects are read as ever; a pickle
that names one of Python's functions is refused, and does not run it."""
import imp
import os
import pickle
import cPickle
import sys
import tempfile

real = pickle.dumps
samples = [None, 1, -5L, 1.5, 'a', u'\xe9', [1, [2]], (1, 2, 3), {'a': {'b': [1]}}, set([1, 2]), True, {1: 'x', 'units': [(1, 2), (3, 4)]}]
folder = tempfile.mkdtemp()
open(os.path.join(folder, 'GameScript.py'), 'w').write(
	'import os\nfrom os import system\nclass Old:\n\tdef __init__(self): self.a = 1\nclass New(object):\n\tdef __init__(self): self.a = 2\n')
sys.path.insert(0, folder)
import GameScript
mark = os.path.join(folder, 'ran')


class Bad(object):
	def __init__(self, function, *args):
		self.call = (function, args)

	def __reduce__(self):
		return self.call


bad = {
	'os.system': real(Bad(os.system, 'echo x > "%s"' % mark)),
	'eval': real(Bad(eval, 'open(%r, "w")' % mark)),
	'subprocess': "csubprocess\ncall\n(S'true'\ntR.",
	'the game script\'s import': "cGameScript\nsystem\n(S'true'\ntR.",
	'getattr': "c__builtin__\ngetattr\n(cGameScript\nOld\nS'__init__'\ntR.",
	'a file': real(Bad(open, mark, 'w')),
	'INST': "(S'true'\nios\nsystem\n.",
}
good = [real(s, p) for s in samples for p in (0, 1, 2)]
objects = [real(o, p) for o in (GameScript.Old(), GameScript.New()) for p in (0, 1, 2)]
imp.load_source('oc4safe', sys.argv[1])
failed = 0
for module in (pickle, cPickle):
	for i, text in enumerate(good):
		if module.loads(text) != samples[i // 3]:
			failed += 1
			print 'read wrongly:', repr(samples[i // 3])
	for i, text in enumerate(objects):
		if module.loads(text).a != 1 + i // 3:
			failed += 1
			print 'an object read wrongly', i
	for name, text in bad.items():
		try:
			module.loads(text)
			failed += 1
			print 'let through:', name
		except pickle.UnpicklingError:
			pass
if os.path.exists(mark):
	failed += 1
	print 'a pickle ran something'
print failed and 'FAILED' or 'saved data read as it should be'
sys.exit(failed and 1 or 0)
