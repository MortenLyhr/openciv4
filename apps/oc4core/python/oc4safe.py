## openciv4: saved Python data, read without running what it says.
##
## A save carries Python data of the game's scripts (what CvAppInterface.onSave gives, and the script
## data of the game, players, cities, units and plots), written with pickle. Reading a pickle can
## start any function of Python by name, so a save made for it could run a program on the computer
## that loads it; and who joins a multiplayer game loads the host's save unasked. Here pickle and
## cPickle read plain data, and objects of the game's own scripts; anything else is refused.
##
## What a pickle may have done for it:
##  - call the entries of _PLAIN, with plain values only (a set from a list, a deque, ...);
##  - have an object of a script's class made: without its constructor (and without a __new__ of the
##    script), its attributes put in place as they were saved. Not of a class whose objects can be
##    called: BUG's BugUtil.Function is one, and calling it runs any function by name.
## Nothing it has built is ever called, and a script's class is given to it only to make objects of.
## (A __setstate__ of the class is still run, as the script wrote it for its own saved state.)

import os
import pickle as _pickle
import cPickle as _cPickle
import sys
import types
import collections
import copy_reg
from StringIO import StringIO

# (what Python itself needs to make plain objects again; copy_reg._reconstructor is done here, _rebuild)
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
# (the types of plain values: all a _PLAIN entry is ever called with, so that no method of a script runs for it)
_VALUES = (types.NoneType, bool, int, long, float, complex, str, unicode, list, tuple, dict, set, frozenset,
	collections.deque, collections.defaultdict, collections.OrderedDict)
# (what an object of a script's class may be built on)
_BASES = (object, list, dict, tuple, str, unicode, int, long, float, complex, set, frozenset)
_Error = _pickle.UnpicklingError


class _Script(object):
	"""A script's class, as the pickle holds it: to make objects of, nothing else."""
	__slots__ = ('made',)

	def __init__(self, made):
		self.made = made


def _gamesOwn(module, found):
	"""A class made in a script of the game or a mod: not Python's, nor one a script has imported."""
	if not isinstance(found, (type, types.ClassType)) or getattr(found, '__module__', None) != module.__name__:
		return False
	name = getattr(module, '__file__', None)
	return bool(name) and not os.path.normcase(os.path.realpath(name)).startswith(_library)


def _lineage(cls):
	if isinstance(cls, type):
		return cls.__mro__
	found = [cls]
	for base in cls.__bases__:
		found.extend(_lineage(base))
	return found


def _defines(cls, name):
	"""The class, or one it is built on, that has this method (Python's own types are not looked at)."""
	for c in _lineage(cls):
		if c.__module__ != '__builtin__' and name in c.__dict__:
			return c
	return None


def _plain(values):
	for v in values:
		if type(v) not in _VALUES:
			raise _Error('saved data gives %s to a function: refused' % type(v).__name__)


def _empty(script):
	"""An object of a script's class, its constructor not run."""
	if not isinstance(script, _Script):
		raise _Error('saved data makes an object of what is not a script\'s class: refused')
	cls = script.made
	if not isinstance(cls, type):
		made = _pickle._EmptyClass()
		made.__class__ = cls
		return made
	for base in cls.__mro__:
		if base in _BASES:
			return base.__new__(cls)
	raise _Error('saved data makes a %s, built on a type that is not plain data: refused' % cls.__name__)


def _rebuild(script, base, state):
	"""copy_reg._reconstructor: an object of a script's class built on a plain type, with that type's value."""
	if not isinstance(script, _Script) or not isinstance(script.made, type) or base not in _BASES or not issubclass(script.made, base):
		raise _Error('saved data rebuilds what is not a script\'s object: refused')
	if base is object or state is None:
		return _empty(script)
	if type(state) is not base:
		raise _Error('saved data rebuilds a %s from a %s: refused' % (base.__name__, type(state).__name__))
	made = base.__new__(script.made, state)
	if base.__init__ is not object.__init__:
		base.__init__(made, state)
	return made


class _Unpickler(_pickle.Unpickler):
	dispatch = dict(_pickle.Unpickler.dispatch)

	def find_class(self, module, name):
		if (module, name) == ('copy_reg', '_reconstructor'):
			return _rebuild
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
			if _defines(found, '__call__'):
				raise _Error('saved data names %s.%s, whose objects can be called: refused' % (module, name))
			return _Script(found)
		raise _Error('saved data names %s.%s, which is not data: refused' % (module, name))

	def load_reduce(self):
		args = self.stack.pop()
		function = self.stack[-1]
		if type(args) is not tuple:
			raise _Error('saved data calls with what is not a list of values: refused')
		if function is _rebuild:
			if len(args) != 3:
				raise _Error('saved data rebuilds an object wrongly: refused')
			self.stack[-1] = _rebuild(*args)
			return
		if not isinstance(function, type) or (function.__module__, function.__name__) not in _PLAIN:
			raise _Error('saved data calls what it may not call: refused')
		if function is collections.defaultdict and args:
			# (what makes a missing value is called later, by the scripts: a plain type or nothing)
			if args[0] is not None and not (isinstance(args[0], type) and args[0] in _VALUES):
				raise _Error('saved data has a defaultdict that calls what is not plain: refused')
			_plain(args[1:])
		else:
			_plain(args)
		self.stack[-1] = function(*args)
	dispatch[_pickle.REDUCE] = load_reduce

	def _make(self, script, k):
		if self.stack[k + 1:]:
			raise _Error('saved data runs a constructor: refused')
		del self.stack[k:]
		self.append(_empty(script))

	def load_inst(self):
		module = self.readline()[:-1]
		name = self.readline()[:-1]
		self._make(self.find_class(module, name), self.marker())
	dispatch[_pickle.INST] = load_inst

	def load_obj(self):
		k = self.marker()
		self._make(self.stack.pop(k + 1), k)
	dispatch[_pickle.OBJ] = load_obj

	def load_newobj(self):
		args = self.stack.pop()
		if args != ():
			raise _Error('saved data runs a constructor: refused')
		self.stack[-1] = _empty(self.stack[-1])
	dispatch[_pickle.NEWOBJ] = load_newobj

	def load_build(self):
		state = self.stack.pop()
		made = self.stack[-1]
		cls = getattr(made, '__class__', None)
		module = sys.modules.get(getattr(cls, '__module__', None))
		if module is None or not _gamesOwn(module, getattr(module, getattr(cls, '__name__', ''), None)) or getattr(module, cls.__name__) is not cls:
			raise _Error('saved data sets the state of what is not a script\'s object: refused')
		owner = _defines(cls, '__setstate__')
		if owner is not None:
			getattr(cls, '__setstate__')(made, state)
			return
		slots = None
		if isinstance(state, tuple) and len(state) == 2:
			state, slots = state
		if state:
			if type(state) is not dict or not isinstance(getattr(made, '__dict__', None), dict):
				raise _Error('saved data has a state that is not plain: refused')
			for k, v in state.iteritems():
				if type(k) is not str:
					raise _Error('saved data has an attribute without a name: refused')
				made.__dict__[intern(k)] = v
		if slots:
			if type(slots) is not dict:
				raise _Error('saved data has a state that is not plain: refused')
			for k, v in slots.iteritems():
				# (a slot of the class only: setting anything else could run a script's own setter)
				where = type(k) is str and _defines(cls, k)
				if not where or type(where.__dict__[k]) is not types.MemberDescriptorType:
					raise _Error('saved data sets what is not a slot: refused')
				where.__dict__[k].__set__(made, v)
	dispatch[_pickle.BUILD] = load_build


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
