# The referee's script (ARENA=): each turn a privateer of the last other player next to a warship of each player who is there, and it attacks: at the players it is the barbarians' (Told.cpp, unitFor)
import os, sys
from CvPythonExtensions import *
gc = CyGlobalContext(); game = gc.getGame(); map = CyMap(); turn = game.getGameTurn()
if map.plot(0, 0).getScriptData() != "privateer %d" % turn:
	map.plot(0, 0).setScriptData("privateer %d" % turn)
	humans = [p for p in range(gc.getMAX_CIV_PLAYERS()) if gc.getPlayer(p).isHuman() and gc.getPlayer(p).isAlive()]
	other = [p for p in range(gc.getMAX_CIV_PLAYERS()) if gc.getPlayer(p).isAlive() and p not in humans][-1]
	ship, pirate = gc.getInfoTypeForString("UNIT_FRIGATE"), gc.getInfoTypeForString("UNIT_PRIVATEER")
	for h in humans:
		team = gc.getPlayer(h).getTeam(); gc.getTeam(team).meet(gc.getPlayer(other).getTeam(), False)
		sea = [p for p in [map.plotByIndex(i) for i in range(map.numPlots())] if p.isVisible(team, False) and p.isWater() and p.getNumUnits() == 0]
		pair = [(p, q) for p in sea for q in sea if p.getArea() == q.getArea() and abs(p.getX() - q.getX()) == 1 and p.getY() == q.getY()]
		if pair:
			p, q = pair[0]
			mine = gc.getPlayer(h).initUnit(ship, p.getX(), p.getY(), UnitAITypes.NO_UNITAI, DirectionTypes.NO_DIRECTION)
			his = gc.getPlayer(other).initUnit(pirate, q.getX(), q.getY(), UnitAITypes.NO_UNITAI, DirectionTypes.NO_DIRECTION)
			os.write(1, "PIRATE turn %d: %d.%d (called %d) attacks %d.%d\n" % (turn, other, his.getID(), his.getVisualOwner(), h, mine.getID()))
			his.getGroup().pushMission(MissionTypes.MISSION_MOVE_TO, p.getX(), p.getY(), 0, False, True, MissionAITypes.NO_MISSIONAI, map.plot(p.getX(), p.getY()), his)
