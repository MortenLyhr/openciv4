## openciv4: a mod that wants to save files, in a game that is locked in (apps/oc4start).
##
## There a mod's folder is read only. When one of its scripts is refused as it opens a file to write,
## the player is asked, by the program that started the game, whether the mod may write in that folder.
## The script gets its error as ever: the folder is open when the game is started again, which is done
## at once when nothing has been played yet.

import __builtin__
import errno
import os

_open = __builtin__.open
_asked = {}


def _refused(name, mode, error):
	if not isinstance(name, basestring) or not [c for c in mode if c in 'wa+']:
		return
	if getattr(error, 'errno', None) not in (errno.EACCES, errno.EPERM, errno.EROFS):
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
		except Exception:
			pass
		raise


def install():
	__builtin__.open = open
