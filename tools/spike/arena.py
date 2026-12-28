# The referee's script (OC4_MP_CHECK_SCRIPT) for a war in a hidden game: gives what tools/mp/play.py's harder game gives in every copy.
import os, sys
from CvPythonExtensions import *
def _run():
	_src = open(os.environ["OC4_ARENA_FROM"]).read()
	_ns = {"__name__": "arena"}
	exec _src[_src.index("import os, sys"):_src.index("# The diplomacy screen's talk")] in _ns
	gc = CyGlobalContext(); game = gc.getGame(); turn = game.getGameTurn()
	if CyMap().plot(0, 0).getScriptData() != "arena %d" % turn:
		CyMap().plot(0, 0).setScriptData("arena %d" % turn)
		humans = [p for p in range(gc.getMAX_CIV_PLAYERS()) if gc.getPlayer(p).isHuman()]
		_ns["_arena"](gc, game, humans)
		for p in humans: # (they know each other: the war begins at once)
			for q in humans:
				if p != q:
					team = gc.getTeam(gc.getPlayer(p).getTeam())
					team.meet(gc.getPlayer(q).getTeam(), False)
					if turn > game.getStartTurn() and not team.isAtWar(gc.getPlayer(q).getTeam()):
						team.declareWar(gc.getPlayer(q).getTeam(), False, WarPlanTypes.NO_WARPLAN)
try:
	_run()
except:
	import traceback
	sys.stderr.write("ERROR " + traceback.format_exc() + "\n")
if "OC4_ADVICE" in os.environ:
	execfile(os.environ["OC4_SPIKE_DIR"] + "/advice.py")
