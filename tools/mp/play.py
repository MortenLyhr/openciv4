# For tools/mp-two-copies.sh: plays this copy's own player, as OC4_MP_CHECK_SCRIPT (run at every
# check, every 30 frames, between frames). Every order goes the way the interface sends it (a
# selection's or CyMessageControl's net message), so it reaches the games in the host's frames:
# each copy decides for its own player only, and only the frames can make the games the same.
#
# OC4_PLAY_SEED   what this copy's choices are drawn from (its own generator: Python's random
#                 module is the mods', the same in every game)
# OC4_PLAY_BREAK  a turn: from it on this copy gets 1 gold a check, behind the others' backs (the
#                 counter-test: the checksums must part)
# OC4_PLAY_FACTS  a file for what the game is at each check: every player's gold, power, research,
#                 cities and units. (The game's own checksum looks at a quarter of its subjects by
#                 the turn slice, and a check each 30 frames always meets the same two quarters.)
# OC4_PLAY_LOG2   a file for what was ordered
import os, sys
import random as _random
from CvPythonExtensions import *

def _facts(gc, game):
	f = open(os.environ["OC4_PLAY_FACTS"], "a")
	out = ["rand %d" % game.getSorenRand().getSeed()] if hasattr(game.getSorenRand(), "getSeed") else []
	for p in range(gc.getMAX_PLAYERS()):
		pl = gc.getPlayer(p)
		if not pl.isEverAlive():
			continue
		t = pl.getCurrentResearch()
		out.append("p%d gold %d assets %d power %d score %d research %d/%d pop %d land %d" % (p, pl.getGold(), pl.getAssets(), pl.getPower(),
			game.getPlayerScore(p), t, t >= 0 and gc.getTeam(pl.getTeam()).getResearchProgress(t) or 0, pl.getTotalPopulation(), pl.getTotalLand()))
		(city, it) = pl.firstCity(False)
		while city:
			out.append("city %d at %d,%d pop %d food %d production %d culture %d buildings %d" % (city.getID(), city.getX(), city.getY(), city.getPopulation(),
				city.getFood(), city.getProduction(), city.getCulture(p), city.getNumBuildings()))
			(city, it) = pl.nextCity(it, False)
		(unit, it) = pl.firstUnit(False)
		while unit:
			out.append("unit %d type %d at %d,%d damage %d exp %d moves %d" % (unit.getID(), unit.getUnitType(), unit.getX(), unit.getY(), unit.getDamage(),
				unit.getExperience(), unit.getMoves()))
			(unit, it) = pl.nextUnit(it, False)
	f.write("slice %d turn %d: %s\n" % (game.getTurnSlice(), game.getGameTurn(), "; ".join(out)))
	f.close()

def _play():
	st = sys.__dict__.setdefault("_mpplay", {"turn": -1, "rng": _random.Random(int(os.environ.get("OC4_PLAY_SEED", "1")))})
	gc, game, ui, net = CyGlobalContext(), CyGame(), CyInterface(), CyMessageControl()
	turn, me = game.getGameTurn(), game.getActivePlayer()
	player, rng = gc.getPlayer(me), st["rng"]
	done = []

	if int(os.environ.get("OC4_PLAY_BREAK", "-1")) >= 0 and turn >= int(os.environ["OC4_PLAY_BREAK"]):
		player.changeGold(1)

	if os.environ.get("OC4_PLAY_FACTS"):
		_facts(gc, game)
	if not player.isAlive() or not player.isTurnActive():
		return
	if st["turn"] == turn:
		# (a check after the orders: they have been run by now)
		net.sendTurnComplete()
		return
	st["turn"] = turn

	def selected(message, a, b, c):
		game.selectionListGameNetMessage(message, a, b, c, 0, False, False)

	(unit, it) = player.firstUnit(False)
	units = []
	while unit:
		units.append(unit.getID())
		(unit, it) = player.nextUnit(it, False)
	for i in units:
		unit = player.getUnit(i)
		if unit.isNone() or unit.isAutomated() or not unit.canMove():
			continue
		ui.selectUnit(unit, True, False, False)
		if unit.canFound(unit.plot(), False):
			selected(GameMessageTypes.GAMEMESSAGE_PUSH_MISSION, MissionTypes.MISSION_FOUND, -1, -1)
			done.append("found")
		elif unit.canAutomate(AutomateTypes.AUTOMATE_BUILD):
			selected(GameMessageTypes.GAMEMESSAGE_DO_COMMAND, CommandTypes.COMMAND_AUTOMATE, AutomateTypes.AUTOMATE_BUILD, -1)
			done.append("work")
		elif unit.canAutomate(AutomateTypes.AUTOMATE_EXPLORE) and rng.random() < 0.1:
			selected(GameMessageTypes.GAMEMESSAGE_DO_COMMAND, CommandTypes.COMMAND_AUTOMATE, AutomateTypes.AUTOMATE_EXPLORE, -1)
			done.append("explore")
		else:
			# a walk to a plot nearby (an enemy there is attacked)
			x, y = unit.getX() + rng.randint(-2, 2), unit.getY() + rng.randint(-2, 2)
			plot = CyMap().plot(x, y)
			if plot and not plot.isNone() and (unit.canMoveInto(plot, False, False, False) or unit.canMoveInto(plot, True, False, False)):
				selected(GameMessageTypes.GAMEMESSAGE_PUSH_MISSION, MissionTypes.MISSION_MOVE_TO, plot.getX(), plot.getY())
				done.append("move")

	(city, it) = player.firstCity(False)
	while city:
		if not city.isProduction():
			can = [(OrderTypes.ORDER_TRAIN, u) for u in range(gc.getNumUnitInfos()) if city.canTrain(u, False, False)]
			can += [(OrderTypes.ORDER_CONSTRUCT, b) for b in range(gc.getNumBuildingInfos()) if city.canConstruct(b, False, False, False)]
			if can:
				(order, what) = rng.choice(can)
				net.sendPushOrder(city.getID(), order, what, False, False, False)
				done.append("produce")
		if rng.random() < 0.1:
			net.sendDoTask(city.getID(), TaskTypes.TASK_SET_EMPHASIZE, rng.randint(0, gc.getNumEmphasizeInfos() - 1), -1, True, False, False, False)
			done.append("emphasize")
		(city, it) = player.nextCity(it, False)

	if player.getCurrentResearch() == -1:
		can = [t for t in range(gc.getNumTechInfos()) if player.canResearch(t, False)]
		if can:
			net.sendResearch(rng.choice(can), False)
			done.append("research")

	if os.environ.get("OC4_PLAY_LOG2"):
		f = open(os.environ["OC4_PLAY_LOG2"], "a")
		f.write("turn %d player %d: %s\n" % (turn, me, " ".join(done)))
		f.close()

try:
	_play()
except:
	import traceback
	f = open(os.environ.get("OC4_PLAY_LOG2") or os.devnull, "a")
	f.write("ERROR " + traceback.format_exc() + "\n")
	f.close()
