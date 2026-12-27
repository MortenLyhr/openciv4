# A player's script in a hidden game (OC4_MP_CHECK_SCRIPT): the Info screen, page OC4_INFO (0 graph, 1 demographics, 2 cities and wonders) or the Victory
# screen (9), and in OC4_PLAY_LOG2 what the game's own scripts would draw there. On the referee (OC4_INFO_TRUE names the file): the same, from the truth.
import os, sys, traceback
from CvPythonExtensions import *
def _numbers(me):
	import CvInfoScreen
	gc = CyGlobalContext(); out = []
	met = [p for p in range(gc.getMAX_CIV_PLAYERS()) if gc.getPlayer(p).isAlive() and gc.getTeam(gc.getPlayer(me).getTeam()).isHasMet(gc.getPlayer(p).getTeam())]
	turn = gc.getGame().getGameTurn()
	for p in met:
		o = gc.getPlayer(p); t = gc.getTeam(o.getTeam())
		out.append("met %d land %d people %d score %s power %s culture %s" % (p, t.getTotalLand(), t.getTotalPopulation(), [o.getScoreHistory(i) for i in range(0, turn, 10)], [o.getPowerHistory(i) for i in range(0, turn, 10)], [o.getCultureHistory(i) for i in range(0, turn, 10)]))
	out.append("world %d" % gc.getGame().getTotalPopulation())
	return out
def _run():
	import oc4host, oc4referee
	st = sys.modules.setdefault("_infotest", type(sys)("_infotest")).__dict__
	st["n"] = n = st.get("n", 0) + 1
	me = CyGame().getActivePlayer()
	if os.environ.get("OC4_INFO_TRUE"):
		if n % 40 == 1:
			for p in range(2):
				if CyGlobalContext().getPlayer(p).isAlive():
					f = open("%s.%d" % (os.environ["OC4_INFO_TRUE"], p), "w"); f.write("\n".join(_numbers(p)) + "\n"); f.close()
		return
	if n == 12:
		f = open(os.environ["OC4_PLAY_LOG2"], "w")
		f.write("\n".join(_numbers(me)) + "\n")
		for what in ((0, 0), (1, 0), (2, 0), (2, 1), (2, 2)):
			f.write(repr(what) + " " + repr(oc4referee._asked(*what)) + "\n")
		f.close()
	if n == 13:
		import CvScreensInterface
		tab = int(os.environ.get("OC4_INFO", 1))
		if tab == 9: CvScreensInterface.showVictoryScreen()
		else: CvScreensInterface.showInfoScreen([tab, 0])
try:
	_run()
except:
	sys.stderr.write("ERROR " + traceback.format_exc() + "\n")
