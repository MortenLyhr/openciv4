## openciv4: a mod that wants to save files, in a game that is locked in (apps/oc4start).
##
## There a mod's folder is read only. When one of its scripts is refused as it opens a file to write,
## the player is asked, by the program that started the game, whether the mod may write in that folder.
## The script gets its error as ever: the folder is open when the game is started again, which is done
## at once when nothing has been played yet. It gets that error once for each file: BUG tries its settings
## again at every event of the game, with a message on the screen each time. What it writes after that goes
## nowhere.

import __builtin__
import errno
import os

_open = __builtin__.open
_asked = {}
_told = {}


def _closed(name, mode, error):
	return (isinstance(name, basestring) and [c for c in mode if c in 'wa+']
		and getattr(error, 'errno', None) in (errno.EACCES, errno.EPERM, errno.EROFS))


# Whether the script was told already that this file cannot be written. (not one it also wants to read)
def _again(name, mode):
	if '+' in mode:
		return False
	name = os.path.abspath(name)
	if name in _told:
		return True
	_told[name] = True
	return False


def _refused(name, mode, error):
	if not _closed(name, mode, error):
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
			if _closed(name, mode, e) and _again(name, mode):
				return _open(os.devnull, mode, buffering)
		except Exception:
			pass
		raise e


def install():
	__builtin__.open = open
