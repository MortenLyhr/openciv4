# Changes one kind of thing player 0 cannot know (SECRET=...), just before the view is made: the view must stay the same to the byte.
# "seen ..." kinds are the counter-test: they change something player 0 does know, and the view must change.
import os, sys
from CvPythonExtensions import *
gc = CyGlobalContext(); game = gc.getGame(); map = CyMap(); me = int(os.environ.get("ME", "0")); mine = gc.getPlayer(me).getTeam()
kind = os.environ.get("SECRET", "none"); done = 0
# (CASE=...: first what lets a player know more than their own units do)
case = os.environ.get("CASE", ""); first = 0
rivals = [gc.getPlayer(p) for p in range(gc.getMAX_CIV_PLAYERS()) if gc.getPlayer(p).isAlive() and gc.getPlayer(p).getTeam() != mine and gc.getPlayer(p).getNumCities() > 0]
if case == "ally": gc.getTeam(mine).meet(rivals[0].getTeam(), False); gc.getTeam(mine).addTeam(rivals[0].getTeam()); first = rivals[0].getID()
elif case == "vassal": gc.getTeam(mine).meet(rivals[0].getTeam(), False); gc.getTeam(rivals[0].getTeam()).assignVassal(mine, False); first = rivals[0].getID()
elif case == "maps":
	for i in range(0, map.numPlots(), 3): map.plotByIndex(i).setRevealed(mine, True, False, -1); first += 1
elif case == "spy":
	for r in rivals[:2]:
		gc.getTeam(mine).meet(r.getTeam(), False); gc.getTeam(mine).changeEspionagePointsAgainstTeam(r.getTeam(), 100000)
		(c, it) = r.firstCity(False)
		while c: first += c.getEspionageVisibility(mine); (c, it) = r.nextCity(it, False)
if case: os.write(1, "CASE %s %s\n" % (case, first))
others = [gc.getPlayer(p) for p in range(gc.getMAX_PLAYERS()) if gc.getPlayer(p).isAlive() and gc.getPlayer(p).getTeam() != mine]
plots = [map.plotByIndex(i) for i in range(map.numPlots())]
dark = [p for p in plots if not p.isRevealed(mine, False)]
fog = [p for p in plots if p.isRevealed(mine, False) and not p.isVisible(mine, False)]
def units(pl):
	(u, it) = pl.firstUnit(False); out = []
	while u: out.append(u); (u, it) = pl.nextUnit(it, False)
	return out
def cities(pl):
	(c, it) = pl.firstCity(False); out = []
	while c: out.append(c); (c, it) = pl.nextCity(it, False)
	return out
far = [u for p in others for u in units(p) if not u.plot().isVisible(mine, False)]
if kind == "dice":
	for i in range(7): game.getSorenRandNum(100, "x"); game.getMapRand().get(100, "x"); done += 1
elif kind == "gold":
	for p in others: p.changeGold(137); done += 1
elif kind == "research":
	for p in others:
		t = p.getCurrentResearch()
		if t >= 0: gc.getTeam(p.getTeam()).changeResearchProgress(t, 1, p.getID()); done += 1
elif kind == "plans":
	for p in others:
		p.setCommercePercent(CommerceTypes.COMMERCE_GOLD, 30); done += 1
		for c in cities(p): c.changeProduction(3); c.setFood(c.getFood() + 1); done += 1
elif kind == "attitude":
	for p in others:
		for q in others: p.AI_changeAttitudeExtra(q.getID(), 3); done += 1
elif kind == "espionage":
	for p in others: gc.getTeam(p.getTeam()).changeEspionagePointsAgainstTeam(mine, 50); done += 1
elif kind == "damage":
	for u in far: u.setDamage(20, -1); u.changeExperience(3, -1, False, False, False); done += 1
elif kind == "terrain":
	for p in dark:
		if not p.isWater() and not p.isCity() and p.getNumUnits() == 0:
			p.setTerrainType(gc.getInfoTypeForString("TERRAIN_SNOW"), False, False); p.setFeatureType(-1, -1); p.setBonusType(gc.getInfoTypeForString("BONUS_GOLD")); done += 1
elif kind == "hills":
	for p in dark:
		if not p.isWater() and not p.isCity() and p.getNumUnits() == 0: p.setPlotType(PlotTypes.PLOT_HILLS, False, False); done += 1
elif kind == "roads":
	for p in dark + fog:
		if not p.isWater() and not p.isCity(): p.setRouteType(gc.getInfoTypeForString("ROUTE_RAILROAD")); done += 1
elif kind == "farms":
	for p in dark + fog:
		if not p.isWater() and not p.isCity(): p.setImprovementType(gc.getInfoTypeForString("IMPROVEMENT_FORT")); done += 1
elif kind == "culture":
	for p in dark + fog:
		if not p.isCity():
			for q in others[:1]: p.setCulture(q.getID(), p.getCulture(q.getID()) + 1, False); done += 1
elif kind == "moved":
	for u in far:
		at = [p for p in dark if p.isWater() == u.plot().isWater() and p.getNumUnits() == 0 and not p.isCity()]
		if at and not u.isCargo() and not u.hasCargo(): u.setXY(at[0].getX(), at[0].getY(), False, False, False); done += 1
elif kind == "grown":
	for p in others:
		for c in cities(p):
			if not c.isRevealed(mine, False): c.changePopulation(1); done += 1
elif kind == "founded":
	for p in others:
		at = [q for q in dark if p.canFound(q.getX(), q.getY())]
		if at: p.found(at[0].getX(), at[0].getY()); done += 1
elif kind == "bonus": # (a resource this player lacks the technology to see, on plots it does see)
	for b in range(gc.getNumBonusInfos()):
		t = gc.getBonusInfo(b).getTechReveal()
		if t >= 0 and not gc.getTeam(mine).isHasTech(t):
			for p in plots:
				if p.isRevealed(mine, False) and p.getBonusType(-1) == -1 and not p.isWater(): p.setBonusType(b); done += 1; break
elif kind[:9] == "privateer": # (one in sight of this player, of the first or the second of the others: the two views must be alike)
	at = [p for p in plots if p.isVisible(mine, False) and p.isWater() and p.getNumUnits() == 0 and p.getOwner() == -1] or [p for p in plots if p.isVisible(mine, False) and p.isWater()]
	two = [p for p in others if not p.isBarbarian()][:2]; owner = two[int(kind[-1])]
	for p in two: gc.getTeam(mine).meet(p.getTeam(), False) # (the game's own rule: whoever sees one meets its owner)
	u = owner.initUnit(gc.getInfoTypeForString("UNIT_PRIVATEER"), at[0].getX(), at[0].getY(), UnitAITypes.NO_UNITAI, DirectionTypes.NO_DIRECTION); done = 1
	os.write(1, "PRIVATEER of %d at %d,%d hidden %s\n" % (owner.getID(), u.getX(), u.getY(), u.isInvisible(mine, False)))
elif kind == "found by": # (who else has found this player's cities)
	for c in cities(gc.getPlayer(me)):
		for p in others: c.setRevealed(p.getTeam(), not c.isRevealed(p.getTeam(), False)); done += 1
elif kind == "razed":
	for p in others:
		c = [c for c in cities(p) if not c.isRevealed(mine, False)]
		if len(c) > 1: p.disband(c[-1]); done += 1
elif kind == "seen gold": gc.getPlayer(me).changeGold(1); done = 1
elif kind == "seen terrain":
	p = [p for p in plots if p.isVisible(mine, False) and not p.isWater() and not p.isCity()][0]; p.setRouteType(gc.getInfoTypeForString("ROUTE_RAILROAD")); done = 1
elif kind == "seen unit": units(gc.getPlayer(me))[0].setDamage(20, -1); done = 1
os.write(1, "SECRET %s: %d changes, %d dark plots, %d in fog, %d others, %d of their units unseen" % (kind, done, len(dark), len(fog), len(others), len(far)) + ", player %d: %d cities, %d units, turn %d\n" % (me, gc.getPlayer(me).getNumCities(), gc.getPlayer(me).getNumUnits(), game.getGameTurn()))
