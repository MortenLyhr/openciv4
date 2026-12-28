# (OC4_MP_CHECK_SCRIPT of a player, rounds.sh) plays rounds as fast as the game lets them go: one move, then the turn's end
from CvPythonExtensions import *
def _go():
	gc = CyGlobalContext(); g = gc.getGame(); me = g.getActivePlayer(); p = gc.getPlayer(me)
	if g.isPaused() or not p.isAlive() or not p.isTurnActive(): return
	import oc4referee as mem
	turn = g.getGameTurn()
	if getattr(mem, 'roundsMoved', -1) != turn:
		mem.roundsMoved = turn
		(u, it) = p.firstUnit(False); n = 0
		while u and n < 300:
			if u.canMove() and not u.isFortress() if hasattr(u, 'isFortress') else u.canMove():
				for (dx, dy) in ((1, 0), (0, 1), (-1, 0), (0, -1), (1, 1), (-1, -1)):
					at = CyMap().plot(u.getX() + dx, u.getY() + dy)
					if not at.isNone() and at.isRevealed(p.getTeam(), False) and u.canMoveInto(at, False, False, False):
						CyInterface().selectUnit(u, True, False, True)
						g.selectionListMove(at, False, False, False); return
			(u, it) = p.nextUnit(it, False); n += 1
		return
	if getattr(mem, 'roundsEnded', -1) != turn:
		mem.roundsEnded = turn
		CyMessageControl().sendTurnComplete()
_go()
