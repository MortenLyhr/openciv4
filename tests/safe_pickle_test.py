"""python/oc4safe.py, with Python 2.7: plain data and the game's own objects are read as ever; a pickle
that names one of Python's functions is refused, and does not run it; nor does one run a script's
constructor, or call what it has built (as an object of BUG's BugUtil.Function, here Function)."""
import collections
import imp
import os
import pickle
import cPickle
import sys
import tempfile

real = pickle.dumps
samples = [None, 1, -5L, 1.5, 'a', u'\xe9', [1, [2]], (1, 2, 3), {'a': {'b': [1]}}, set([1, 2]), True, {1: 'x', 'units': [(1, 2), (3, 4)]},
	frozenset([3]), collections.deque([1, 2], 5), collections.defaultdict(list, {'a': [1]}), collections.OrderedDict([(2, 'b'), (1, 'a')]), 2 + 3j]
folder = tempfile.mkdtemp()
mark = os.path.join(folder, 'ran')
open(os.path.join(folder, 'GameScript.py'), 'w').write('''import os
from os import system
MARK = %r
def ran(*a, **k): open(MARK, 'w')
class Old:
	def __init__(self): self.a = 1
class New(object):
	def __init__(self): self.a = 2
class Box(dict):
	pass
class Slots(object):
	__slots__ = ('a',)
class Kept(object):
	def __getstate__(self): return {'b': self.a}
	def __setstate__(self, state): self.a = state['b']
class Loud:
	def __init__(self, *a): ran()
class LoudNew(object):
	def __new__(cls, *a):
		ran()
		return object.__new__(cls)
	def __init__(self, *a): ran()
class Setter(object):
	a = property(lambda s: 1, ran)
class Function:
	def __init__(self, module, name, *args): self.where, self.args = (module, name), args
	def __call__(self): return getattr(__import__(self.where[0]), self.where[1])(*self.args)
class Sub(Function):
	pass
''' % mark)
sys.path.insert(0, folder)
import GameScript


class Bad(object):
	def __init__(self, function, *args):
		self.call = (function, args)

	def __reduce__(self):
		return self.call


def made():
	box, slots, kept = GameScript.Box(x=1), GameScript.Slots(), GameScript.New()
	box.a, slots.a = 3, 4
	kept.__class__, kept.a = GameScript.Kept, 5
	return [GameScript.Old(), GameScript.New(), box, slots, kept]


shell = 'echo x > "%s"' % mark
bad = {
	'os.system': real(Bad(os.system, shell)),
	'eval': real(Bad(eval, 'open(%r, "w")' % mark)),
	'subprocess': "csubprocess\ncall\n(S'true'\ntR.",
	'the game script\'s import': "cGameScript\nsystem\n(S'true'\ntR.",
	'the game script\'s function': "cGameScript\nran\n(tR.",
	'getattr': "c__builtin__\ngetattr\n(cGameScript\nOld\nS'__init__'\ntR.",
	'a file': real(Bad(open, mark, 'w')),
	'INST': "(S'true'\nios\nsystem\n.",
	'an object that can be called': real(GameScript.Function('os', 'system', shell)),
	'... of a class built on it': real(GameScript.Sub('os', 'system', shell), 2),
	'a call of a built object': "(iGameScript\nOld\n(tR.",
	'a call of a script\'s class': "cGameScript\nLoud\n(tR.",
	'a constructor, INST': "(S'x'\niGameScript\nLoud\n.",
	'a constructor, OBJ': "(cGameScript\nLoud\nS'x'\no.",
	'a constructor, NEWOBJ': "\x80\x02cGameScript\nLoudNew\n(S'x'\nt\x81.",
	'a defaultdict that makes a script\'s objects': "ccollections\ndefaultdict\n(cGameScript\nLoud\ntR.",
	'a script\'s object turned into text': "c__builtin__\nstr\n((iGameScript\nOld\ntR.",
	'a script\'s setter': "\x80\x02cGameScript\nSetter\n)\x81N}U\x01aK\x01s\x86b.",
	'a rebuild on a script\'s class': "ccopy_reg\n_reconstructor\n(cGameScript\nNew\ncGameScript\nLoudNew\nNtR.",
	'a state for plain data': "(dp0\n(dp1\nS'a'\nI1\nsb.",
}
quiet = {  # (read, but nothing of the script may have run: the mark stays away)
	'__new__ of a script': "\x80\x02cGameScript\nLoudNew\n)\x81}U\x01aK\x07sb.",
	'__init__ of a script': "(iGameScript\nLoud\n(dS'a'\nI7\nsb.",
}
good = [real(s, p) for s in samples for p in (0, 1, 2)]
objects = [real(o, isinstance(o, GameScript.Slots) and 2 or p) for o in made() for p in (0, 1, 2)]  # (slots: the newest form only)
imp.load_source('oc4safe', sys.argv[1])
failed = 0
for module in (pickle, cPickle):
	for i, text in enumerate(good):
		got, want = module.loads(text), samples[i // 3]
		if got != want or type(got) is not type(want):
			failed += 1
			print 'read wrongly:', repr(want)
	for i, text in enumerate(objects):
		got, want = module.loads(text), made()[i // 3]
		if got.__class__ is not want.__class__ or got.a != want.a or (isinstance(want, dict) and dict(got) != dict(want)):
			failed += 1
			print 'an object read wrongly', i
	for name, text in quiet.items():
		if module.loads(text).a != 7:
			failed += 1
			print 'an object read wrongly:', name
	for name, text in bad.items():
		try:
			module.loads(text)
			failed += 1
			print 'let through:', name
		except pickle.UnpicklingError:
			pass
		if os.path.exists(mark):
			failed += 1
			print 'ran something:', name
			os.remove(mark)
print failed and 'FAILED' or 'saved data read as it should be'
sys.exit(failed and 1 or 0)
