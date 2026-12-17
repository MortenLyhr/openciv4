## openciv4: saved Python data, read without running what it says.
##
## A save carries Python data of the game's scripts (what CvAppInterface.onSave gives, and the script
## data of the game, players, cities, units and plots), written with pickle. Reading a pickle can
## start any function of Python by name, so a save made for it could run a program on the computer
## that loads it; and who joins a multiplayer game loads the host's save unasked. Here pickle and
## cPickle read plain data, and objects of the game's own scripts; anything else is refused.

import os
import pickle as _pickle
import cPickle as _cPickle
import sys
import types
from StringIO import StringIO

# (what Python itself needs to make plain objects again)
_PLAIN = {
	('copy_reg', '_reconstructor'): True,
	('__builtin__', 'object'): True, ('__builtin__', 'set'): True, ('__builtin__', 'frozenset'): True,
	('__builtin__', 'list'): True, ('__builtin__', 'dict'): True, ('__builtin__', 'tuple'): True,
	('__builtin__', 'str'): True, ('__builtin__', 'unicode'): True, ('__builtin__', 'int'): True,
	('__builtin__', 'long'): True, ('__builtin__', 'float'): True, ('__builtin__', 'bool'): True,
	('__builtin__', 'complex'): True, ('collections', 'deque'): True, ('collections', 'defaultdict'): True,
	('collections', 'OrderedDict'): True,
}
_library = os.path.normcase(os.path.realpath(os.path.dirname(os.__file__)))


def _gamesOwn(module, found):
	"""A class made in a script of the game or a mod: not Python's, nor one a script has imported."""
	if not isinstance(found, (type, types.ClassType)) or getattr(found, '__module__', None) != module.__name__:
		return False
	name = getattr(module, '__file__', None)
	return bool(name) and not os.path.normcase(os.path.realpath(name)).startswith(_library)


class _Unpickler(_pickle.Unpickler):
	def find_class(self, module, name):
		if (module, name) in _PLAIN:
			__import__(module)
			return getattr(sys.modules[module], name)
		# (as the original: a script not loaded yet is, but only one of the game's: Python's are refused first)
		there = sys.modules.get(module)
		if there is None and _isScript(module):
			__import__(module)
			there = sys.modules.get(module)
		found = getattr(there, name, None)
		if there is not None and _gamesOwn(there, found):
			return found
		raise _pickle.UnpicklingError('saved data names %s.%s, which is not data: refused' % (module, name))


def _isScript(module):
	for finder in sys.meta_path:
		try:
			if finder.find_module(module) is not None:
				return True
		except Exception:
			pass
	return False


def load(file):
	return _Unpickler(file).load()


def loads(text):
	return _Unpickler(StringIO(text)).load()


for _module in (_pickle, _cPickle):
	_module.load = load
	_module.loads = loads
	_module.Unpickler = _Unpickler
