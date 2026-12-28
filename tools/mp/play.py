# For tools/mp-two-copies.sh: plays this copy's own player, as OC4_MP_CHECK_SCRIPT (run at every
# check, every 31 frames, between frames). Every order goes the way the interface sends it (a
# selection's or CyMessageControl's net message), so it reaches the games in the host's frames:
# each copy decides for its own player only, and only the frames can make the games the same.
#
# OC4_PLAY_SEED   what this copy's choices are drawn from (its own generator: Python's random
#                 module is the mods', the same in every game)
# OC4_PLAY_BREAK  a turn: from it on this copy gets 1 gold a check, behind the others' backs (the
#                 counter-test: the checksums must part)
# OC4_PLAY_SPOIL  <what>: instead of the gold, this one thing is changed once, at that turn (_SPOIL below)
# OC4_PLAY_SPOIL_EVERY  <checks>: ... and again after so many checks, until OC4_PLAY_BREAK_TO
# OC4_PLAY_BREAK_TO  ... until this turn only (whether the game mends itself)
# OC4_PLAY_IDLE   a turn: from it on this copy orders nothing, so its turn never ends
# OC4_PLAY_ANSWER  vote: ... when a player is gone, for the AI to play on for them, after a second
# OC4_PLAY_MOVE   <turn>:<seat>[,...]: at that turn this copy asks that this seat hosts the game
# OC4_PLAY_MOVE_SAY  yes or no: what it answers when others ask (no answer without it)
# OC4_PLAY_PRESS  a file: each line written into it is pressed in the multiplayer windows (a choice of oc4net.py's, as
#                 'pause'), also while the game stands still
# OC4_PLAY_CHAT   1: this copy says which turn it is, once a turn, and notes what it hears in OC4_PLAY_LOG2
# OC4_PLAY_CITY   1: the city screen of the first city is kept open
# OC4_PLAY_FACTS  a file for what the game is at each check: every player's gold, power, research,
#                 cities and units. (The game's own checksum looks at one of four parts at each
#                 check, so it may notice a difference some checks later than these do.)
# OC4_PLAY_LOG2   a file for what was ordered
# OC4_PLAY_HARD   1: the harder game. Every copy first gives the players the same armies (each
#                 human's next to the other's start, again every 8 turns; guards in their cities
#                 each turn), techs and gold. The humans go to war by the game's own question and
#                 attack each other at the same moments; they trade with the computer players in
#                 the diplomacy screen's own talks, change civics, promote, hurry
# OC4_PLAY_NO_ARENA  1: ... but nobody is given anything here (a hidden game: only the referee can, tools/spike/arena.py)
# OC4_PLAY_RANKS  1: the player who joins asks for the cities' rankings at each check, which the
#                 game core then remembers in this copy alone (the interface does so too), and logs
#                 one that is no longer true as an ERROR
# OC4_PLAY_CHOP   1: every copy first gives each human a worker on a forest, and each player has its own
#                 clear it, once. With BULL the option Pre Chop Forests stops the worker a turn before the
#                 end, so players who have it set otherwise part here unless one setting counts for all
#                 ("chop ... forest" in OC4_PLAY_LOG2 each turn)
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
		tm = gc.getTeam(pl.getTeam())
		out.append("techs %d wars %s civics %s deals %d" % (len([1 for k in range(gc.getNumTechInfos()) if tm.isHasTech(k)]),
			[k for k in range(gc.getMAX_TEAMS()) if tm.isAtWar(k)], [pl.getCivics(k) for k in range(gc.getNumCivicOptionInfos())], game.getNumDeals()))
		(unit, it) = pl.firstUnit(False)
		while unit:
			out.append("unit %d type %d at %d,%d damage %d exp %d moves %d" % (unit.getID(), unit.getUnitType(), unit.getX(), unit.getY(), unit.getDamage(),
				unit.getExperience(), unit.getMoves()))
			(unit, it) = pl.nextUnit(it, False)
	f.write("slice %d turn %d: %s\n" % (game.getTurnSlice(), game.getGameTurn(), "; ".join(out)))
	f.close()

# The cities' rankings (by population, yields, commerce) as remembered, against counted anew.
def _ranks(gc, done):
	for p in range(gc.getMAX_PLAYERS()):
		(city, it) = gc.getPlayer(p).firstCity(False)
		cities = []
		while city:
			cities.append(city)
			(city, it) = gc.getPlayer(p).nextCity(it, False)
		asked = [("population", lambda c: c.findPopulationRank(), lambda c: c.getPopulation())]
		for y in range(YieldTypes.NUM_YIELD_TYPES):
			asked.append(("base yield %d" % y, lambda c, y=y: c.findBaseYieldRateRank(y), lambda c, y=y: c.getBaseYieldRate(y)))
			asked.append(("yield %d" % y, lambda c, y=y: c.findYieldRateRank(y), lambda c, y=y: c.getYieldRate(y)))
		for k in range(CommerceTypes.NUM_COMMERCE_TYPES):
			asked.append(("commerce %d" % k, lambda c, k=k: c.findCommerceRateRank(k), lambda c, k=k: c.getCommerceRateTimes100(k)))
		for (what, rank, value) in asked:
			for c in cities:
				true = 1 + len([d for d in cities if value(d) > value(c) or (value(d) == value(c) and d.getID() < c.getID())])
				if rank(c) != true:
					done.append("ERROR-stale player %d city %d %s: %d, is %d" % (p, c.getID(), what, rank(c), true))

# The harder game's start and its reinforcements: run in every copy at the same check, drawing
# only from what is the same in them all.
def _arena(gc, game, humans):
	turn, map = game.getGameTurn(), CyMap()
	rng = _random.Random(1000 + turn)
	if turn == game.getStartTurn():
		alive = [p for p in range(gc.getMAX_CIV_PLAYERS()) if gc.getPlayer(p).isAlive()]
		old = [t for t in range(gc.getNumTechInfos()) if gc.getTechInfo(t).getEra() <= 1]
		needed = ("TECH_ALPHABET", "TECH_WRITING", "TECH_CURRENCY")
		for p in alive:
			team = gc.getTeam(gc.getPlayer(p).getTeam())
			for q in alive:
				if q != p:
					team.meet(gc.getPlayer(q).getTeam(), False)
			for t in old:
				if gc.getTechInfo(t).getType() in needed or rng.random() < 0.5:
					team.setHasTech(t, True, p, False, False)
			gc.getPlayer(p).changeGold(300)
	kinds = [gc.getInfoTypeForString("UNIT_" + u) for u in ("AXEMAN", "SPEARMAN", "SWORDSMAN", "ARCHER", "HORSE_ARCHER", "CATAPULT")]
	for (p, q) in (turn - game.getStartTurn()) % 8 == 0 and zip(humans, humans[1:] + humans[:1]) or []:
		home = gc.getPlayer(q).getStartingPlot()
		near = []
		for dx in range(-4, 5):
			for dy in range(-4, 5):
				plot = map.plot(home.getX() + dx, home.getY() + dy)
				if max(abs(dx), abs(dy)) >= 2 and plot and not plot.isNone() and not plot.isWater() and not plot.isPeak() and not plot.isCity() and plot.getArea() == home.getArea() \
					and (not plot.isUnit() or plot.getUnit(0).getOwner() == p):
					near.append(plot)
		if gc.getPlayer(p).isAlive() and near:
			for k in rng.sample(kinds, 4):
				plot = rng.choice(near)
				gc.getPlayer(p).initUnit(k, plot.getX(), plot.getY(), UnitAITypes.UNITAI_ATTACK, DirectionTypes.NO_DIRECTION)
	# (and each turn a human's cities get their guard back, so that the war lasts the game)
	for p in humans:
		player = gc.getPlayer(p)
		if not player.isAlive():
			continue
		plots = []
		(city, it) = player.firstCity(False)
		while city:
			plots.append(city.plot())
			(city, it) = player.nextCity(it, False)
		if turn == game.getStartTurn():
			plots = [player.getStartingPlot()]
			for u in ("UNIT_SETTLER", "UNIT_SETTLER", "UNIT_WORKER", "UNIT_WORKER"):
				player.initUnit(gc.getInfoTypeForString(u), plots[0].getX(), plots[0].getY(), UnitAITypes.NO_UNITAI, DirectionTypes.NO_DIRECTION)
		for plot in plots:
			for n in range(plot.getNumDefenders(p), 6):
				player.initUnit(kinds[(1, 3)[n % 2]], plot.getX(), plot.getY(), UnitAITypes.UNITAI_CITY_DEFENSE, DirectionTypes.NO_DIRECTION)

# The diplomacy screen's talk, when one is up: an item of each side's offered (the leader accepts
# or not), a deal of old ended, a computer player's own offer taken, or war.
def _talk(rng):
	import oc4host
	did = []
	_asked = sys.__dict__.setdefault("_mpplay_asked", [])  # (the leader, and how often it remembered a demand before this one; kept as "st" is)
	# (a talk's event is the leader's, about the player: the leader has to remember the help that was asked for.
	# Seen a turn later, when every game has run it. A leader forgets by chance as turns pass, so one "event-lost"
	# among many remembered says nothing; none remembered says the event went to the wrong player.)
	gc = CyGlobalContext()
	me = CyGame().getActivePlayer()
	for who, before, turn in _asked:
		did.append(gc.getPlayer(who).AI_getMemoryCount(me, MemoryTypes.MEMORY_MADE_DEMAND_RECENT) > before and "event-remembered" or "event-lost")
	del _asked[:]
	if oc4host.diplo_who() < 0:
		return did
	if not oc4host.diplo_is_ai_offer() and not oc4host.diplo_at_war() and rng.random() < 0.3:
		who = oc4host.diplo_who()
		_asked.append((who, gc.getPlayer(who).AI_getMemoryCount(me, MemoryTypes.MEMORY_MADE_DEMAND_RECENT), CyGame().getGameTurn()))
		oc4host.diplo_event(int(DiploEventTypes.DIPLOEVENT_ASK_HELP), -1, -1)
		did.append("asked-help")
	if oc4host.diplo_is_ai_offer():
		if rng.random() < 0.7:
			oc4host.diplo_implement()
			did.append("took-offer")
		else:
			did.append("declined-offer")
	elif oc4host.diplo_at_war():
		did.append("talk-at-war")
	elif rng.random() < 0.03:
		oc4host.diplo_declare_war()
		did.append("war-on-ai")
	else:
		if rng.random() < 0.2 and oc4host.diplo_annual():
			oc4host.diplo_start_trade(True)
			for i in oc4host.diplo_items(False, True) + oc4host.diplo_items(True, True):
				if not i[4] and oc4host.diplo_cancel(i[0], i[1])[0]:
					did.append("ended-deal")
					break
			oc4host.diplo_end_trade()
		for i in range(4):
			oc4host.diplo_start_trade(False)
			for theirs in (True, False):
				items = [i for i in oc4host.diplo_items(theirs, False) if not i[4] and not i[5]]
				if items and rng.random() < 0.8:
					item = rng.choice(items)
					oc4host.diplo_toggle(theirs, False, item[0], item[1], max(1, oc4host.diplo_max_gold(theirs, False) // 2))
			if oc4host.diplo_offer() or (oc4host.diplo_counter() and oc4host.diplo_offer()):
				did.append("traded")
				break
			did.append("refused")
			oc4host.diplo_end_trade()
	oc4host.diplo_close()
	return did

# What else a player does in the harder game: the war (its question is answered by the window's
# scripted keys: the first button), civics, espionage, and a talk for the next check.
def _statecraft(gc, game, ui, net, player, humans, rng, done):
	me, team = player.getID(), gc.getTeam(player.getTeam())
	for p in humans:
		other = gc.getPlayer(p)
		if p != me and other.isAlive() and not team.isAtWar(other.getTeam()) and team.canDeclareWar(other.getTeam()):
			info = CyPopupInfo()
			info.setButtonPopupType(ButtonPopupTypes.BUTTONPOPUP_DECLAREWARMOVE)
			info.setData1(other.getTeam())
			info.setFlags(1) # (the war alone, no move with it)
			info.addPopup(me)
			done.append("ask-war")
	if rng.random() < 0.15 and player.canRevolution(0):
		civics = [player.getCivics(k) for k in range(gc.getNumCivicOptionInfos())]
		can = [c for c in range(gc.getNumCivicInfos()) if player.canDoCivics(c) and c not in civics]
		if can:
			c = rng.choice(can)
			civics[gc.getCivicInfo(c).getCivicOptionType()] = c
			net.sendUpdateCivics(civics)
			done.append("civics")
	others = [p for p in range(gc.getMAX_CIV_PLAYERS()) if p not in humans and gc.getPlayer(p).isAlive() and player.canContact(p)]
	if others:
		if rng.random() < 0.1:
			net.sendEspionageSpendingWeightChange(gc.getPlayer(rng.choice(others)).getTeam(), 1)
			done.append("espionage")
		if rng.random() < 0.6:
			player.contact(rng.choice(others))
			done.append("contact")

# An enemy to go for: the nearest unit or city of a human at war with us.
def _target(gc, player, humans, unit):
	best, team = None, gc.getTeam(player.getTeam())
	for p in humans:
		other = gc.getPlayer(p)
		if p == player.getID() or not team.isAtWar(other.getTeam()):
			continue
		(u, it) = other.firstUnit(False)
		while u:
			d = (plotDistance(unit.getX(), unit.getY(), u.getX(), u.getY()), u.getX(), u.getY())
			if best is None or d < best:
				best = d
			(u, it) = other.nextUnit(it, False)
		(c, it) = other.firstCity(False)
		while c:
			d = (plotDistance(unit.getX(), unit.getY(), c.getX(), c.getY()), c.getX(), c.getY())
			if best is None or d < best:
				best = d
			(c, it) = other.nextCity(it, False)
	return best

# (in every copy, at the same check) A worker on a forest near each human's start.
def _foresters(gc, humans):
	workers, map, forest = {}, CyMap(), gc.getInfoTypeForString("FEATURE_FOREST")
	for p in humans:
		player = gc.getPlayer(p)
		home = player.getStartingPlot()
		gc.getTeam(player.getTeam()).setHasTech(gc.getInfoTypeForString("TECH_BRONZE_WORKING"), True, p, False, False)
		plots = [map.plotByIndex(i) for i in range(map.numPlots())]
		plots = [(plotDistance(home.getX(), home.getY(), t.getX(), t.getY()), t.getX(), t.getY()) for t in plots
			if t.getFeatureType() == forest and t.getArea() == home.getArea() and not t.isUnit() and not t.isCity()]
		if plots:
			(d, x, y) = min(plots)
			workers[p] = (player.initUnit(gc.getInfoTypeForString("UNIT_WORKER"), x, y, UnitAITypes.UNITAI_WORKER, DirectionTypes.NO_DIRECTION).getID(), x, y)
	return workers

# One thing of the game changed in this copy alone: each has to be noticed (but a city's name, which
# is in each player's own language: it must not be).
def _rival(gc, me):
	return [p for p in range(gc.getMAX_CIV_PLAYERS()) if gc.getPlayer(p).isAlive() and not gc.getPlayer(p).isHuman()][0]

def _land(gc, me):
	home = gc.getPlayer(me).getStartingPlot()
	for d in range(2, 12):
		for dx in range(-d, d + 1):
			plot = CyMap().plot(home.getX() + dx, home.getY() + d)
			if plot and not plot.isNone() and not plot.isWater() and not plot.isPeak() and not plot.isCity() and not plot.isUnit():
				return plot

# (a unit and a city only this copy has, selected: what the interface does when healing takes them away)
def _unitExtra(gc, me, player, city, unit):
	u = player.initUnit(gc.getInfoTypeForString("UNIT_WARRIOR"), city.getX(), city.getY(), UnitAITypes.NO_UNITAI, DirectionTypes.NO_DIRECTION)
	CyInterface().selectUnit(u, True, False, False)

def _cityExtra(gc, me, player, city, unit):
	m = CyMap()
	for i in range(m.numPlots()):
		p = m.plotByIndex(i)
		if player.canFound(p.getX(), p.getY()) and not p.isRevealed(player.getTeam(), False):
			c = player.initCity(p.getX(), p.getY())
			CyInterface().selectCity(c, False)
			return
	raise RuntimeError("no plot for a city")

_SPOIL = {
	"unitextra": _unitExtra,
	"cityextra": _cityExtra,
	"gold": lambda gc, me, pl, city, unit: pl.changeGold(1),
	"rivalgold": lambda gc, me, pl, city, unit: gc.getPlayer(_rival(gc, me)).changeGold(1),
	"unitmoved": lambda gc, me, pl, city, unit: unit.setXY(_land(gc, me).getX(), _land(gc, me).getY(), False, False, False),
	"unitgone": lambda gc, me, pl, city, unit: unit.kill(False, -1),
	"unitdamage": lambda gc, me, pl, city, unit: unit.setDamage(1, me),
	"unitpromotion": lambda gc, me, pl, city, unit: unit.setHasPromotion(0, True),
	"unitscript": lambda gc, me, pl, city, unit: unit.setScriptData("x"),
	"citysize": lambda gc, me, pl, city, unit: city.changePopulation(1),
	"cityfood": lambda gc, me, pl, city, unit: city.changeFood(1),
	"cityculture": lambda gc, me, pl, city, unit: city.changeCulture(me, 1, False),
	"citybuilding": lambda gc, me, pl, city, unit: city.setNumRealBuilding(gc.getInfoTypeForString("BUILDING_GRANARY"), 1),
	"gamescript": lambda gc, me, pl, city, unit: gc.getGame().setScriptData("mine"),
	"cityname": lambda gc, me, pl, city, unit: city.setName("Elsewhere", False),
	"road": lambda gc, me, pl, city, unit: _land(gc, me).setRouteType(0),
	"improvement": lambda gc, me, pl, city, unit: _land(gc, me).setImprovementType(gc.getInfoTypeForString("IMPROVEMENT_FARM")),
	"sign": lambda gc, me, pl, city, unit: _land(gc, me).setScriptData("x"),
	"random": lambda gc, me, pl, city, unit: gc.getGame().getSorenRandNum(10, "spoil"),
	"research": lambda gc, me, pl, city, unit: gc.getTeam(pl.getTeam()).changeResearchProgress(gc.getInfoTypeForString("TECH_ASTRONOMY"), 1, me),
	"tech": lambda gc, me, pl, city, unit: gc.getTeam(pl.getTeam()).setHasTech(gc.getInfoTypeForString("TECH_SAILING"), True, me, False, False),
	"attitude": lambda gc, me, pl, city, unit: gc.getPlayer(_rival(gc, me)).AI_changeAttitudeExtra(me, 1),
	"espionage": lambda gc, me, pl, city, unit: gc.getTeam(pl.getTeam()).changeEspionagePointsEver(1),
}

def _answer(choice):
	import threading, time
	import oc4net
	def wait():
		while 1:
			time.sleep(1)
			if choice == "vote" and oc4net._state["kind"] == "board":
				gone = [r[0] for r in oc4net._rows() if r[0] not in oc4net._state["voted"]]
				if gone:
					oc4net._state["choice"] = "vote:%d" % gone[0]
					oc4net._state["voted"] = oc4net._state["voted"] + gone[:1]
	t = threading.Thread(target=wait)
	t.setDaemon(True)
	t.start()

def _pressing(path):
	import threading, time
	import oc4net
	def wait():
		at = 0
		while 1:
			time.sleep(0.2)
			try:
				lines = open(path).read().split("\n")[:-1]
			except IOError:
				continue
			if len(lines) > at and oc4net._state["choice"] is None:
				oc4net._state["choice"] = lines[at]
				at += 1
	t = threading.Thread(target=wait)
	t.setDaemon(True)
	t.start()

def _play():
	st = sys.__dict__.setdefault("_mpplay", {"turn": -1, "rng": _random.Random(int(os.environ.get("OC4_PLAY_SEED", "1")))})
	gc, game, ui, net = CyGlobalContext(), CyGame(), CyInterface(), CyMessageControl()
	turn, me = game.getGameTurn(), game.getActivePlayer()
	player, rng = gc.getPlayer(me), st["rng"]
	done = []

	spoil = os.environ.get("OC4_PLAY_SPOIL")
	every = int(os.environ.get("OC4_PLAY_SPOIL_EVERY", "0"))
	st["checks"] = st.get("checks", 0) + 1
	if every and st["checks"] % every == 0 and turn <= int(os.environ.get("OC4_PLAY_BREAK_TO", "9999")):
		st["spoiled"] = False
	if spoil and turn >= int(os.environ["OC4_PLAY_BREAK"]) >= 0 and not st.get("spoiled") and player.getNumCities():
		if spoil == "any":
			kinds = [k for k in _SPOIL if k not in ("cityname", "gamescript")]
			kinds.sort()
			spoil = rng.choice(kinds)
		(city, it) = player.firstCity(False)
		(unit, it) = player.firstUnit(False)
		if unit or not spoil.startswith("unit"):
			st["spoiled"] = True
			_SPOIL[spoil](gc, me, player, city, unit)
			f = open(os.environ["OC4_PLAY_LOG2"], "a")
			f.write("spoiled %s at frame %d turn %d\n" % (spoil, game.getTurnSlice() - 1, turn))
			f.close()
	elif not spoil and 0 <= int(os.environ.get("OC4_PLAY_BREAK", "-1")) <= turn <= int(os.environ.get("OC4_PLAY_BREAK_TO", "9999")):
		player.changeGold(1)

	if os.environ.get("OC4_PLAY_CITY") == "1" and player.getNumCities() and not ui.isCityScreenUp():
		(city, it) = player.firstCity(False)
		ui.selectCity(city, False)
		f = open(os.environ["OC4_PLAY_LOG2"], "a")
		f.write("city screen opened at frame %d turn %d\n" % (game.getTurnSlice() - 1, turn))
		f.close()
	if os.environ.get("OC4_PLAY_FACTS"):
		_facts(gc, game)
	hard = os.environ.get("OC4_PLAY_HARD") == "1"
	humans = [p for p in range(gc.getMAX_CIV_PLAYERS()) if gc.getPlayer(p).isHuman()]
	# (noted in the game itself: a program that comes into the running game must not do it once more)
	if hard and not os.environ.get("OC4_PLAY_NO_ARENA") and CyMap().plot(0, 0).getScriptData() != "arena %d" % turn:
		CyMap().plot(0, 0).setScriptData("arena %d" % turn)
		_arena(gc, game, humans)
	if os.environ.get("OC4_PLAY_RANKS") == "1" and me != humans[0]:
		stale = []
		_ranks(gc, stale)
		if stale:
			f = open(os.environ["OC4_PLAY_LOG2"], "a")
			f.write("".join(["%s (turn %d)\n" % (x, turn) for x in stale]))
			f.close()
	if os.environ.get("OC4_PLAY_CHOP") == "1" and "chop" not in st:
		st["chop"] = _foresters(gc, humans)
	if os.environ.get("OC4_PLAY_CHAT"):
		import oc4host
		if st.get("said") != turn:
			st["said"] = turn
			oc4host.turnlog_chat(ChatTargetTypes.CHATTARGET_ALL, u"turn %d of player %d \xe6\xf8" % (turn, me))
		heard = len([m for m in oc4host.turnlog_messages() if m[4] == int(InterfaceMessageTypes.MESSAGE_TYPE_CHAT) and m[6] != me])
		if heard != st.get("heard") and os.environ.get("OC4_PLAY_LOG2"):
			st["heard"] = heard
			f = open(os.environ["OC4_PLAY_LOG2"], "a")
			f.write("heard %d\n" % heard)
			f.close()
	for one in os.environ.get("OC4_PLAY_MOVE", "").split(","):
		if one and turn >= int(one.split(":")[0]) and one not in st.setdefault("moves", []):
			import oc4net
			st["moves"].append(one)
			oc4net._state["choice"] = "move:" + one.split(":")[1]
	if os.environ.get("OC4_PLAY_MOVE_SAY"):
		import oc4net
		if oc4net._state["kind"] == "movevote" and oc4net._content()[2]:
			oc4net._state["choice"] = "move" + os.environ["OC4_PLAY_MOVE_SAY"]
	if os.environ.get("OC4_PLAY_ANSWER") and "answer" not in st:
		st["answer"] = True
		_answer(os.environ["OC4_PLAY_ANSWER"])
	if os.environ.get("OC4_PLAY_PRESS") and "press" not in st:
		st["press"] = True
		_pressing(os.environ["OC4_PLAY_PRESS"])
	if not player.isAlive() or not player.isTurnActive() or turn >= int(os.environ.get("OC4_PLAY_IDLE", "9999")):
		return
	def log():
		if os.environ.get("OC4_PLAY_LOG2"):
			f = open(os.environ["OC4_PLAY_LOG2"], "a")
			f.write("turn %d player %d: %s\n" % (turn, me, " ".join(done)))
			f.close()
	if st["turn"] == turn:
		# (a check after the orders: they have been run by now)
		if hard:
			done = _talk(rng)
			if done:
				log()
		net.sendTurnComplete()
		return
	st["turn"] = turn

	def selected(message, a, b, c):
		game.selectionListGameNetMessage(message, a, b, c, 0, False, False)

	mine = st.get("chop", {}).get(me)
	if mine:
		plot = CyMap().plot(mine[1], mine[2])
		done.append("chop %s" % (plot.getFeatureType() == gc.getInfoTypeForString("FEATURE_FOREST") and "forest" or "cleared"))
		if not st.get("told to"):
			st["told to"] = True
			ui.selectUnit(player.getUnit(mine[0]), True, False, False)
			selected(GameMessageTypes.GAMEMESSAGE_PUSH_MISSION, MissionTypes.MISSION_BUILD, gc.getInfoTypeForString("BUILD_REMOVE_FOREST"), -1)
	(unit, it) = player.firstUnit(False)
	units = []
	while unit:
		if not mine or unit.getID() != mine[0]:
			units.append(unit.getID())
		(unit, it) = player.nextUnit(it, False)
	for i in units:
		unit = player.getUnit(i)
		if unit.isNone() or unit.isAutomated() or not unit.canMove():
			continue
		ui.selectUnit(unit, True, False, False)
		if hard and unit.isPromotionReady():
			can = [k for k in range(gc.getNumPromotionInfos()) if unit.canPromote(k, -1)]
			if can:
				selected(GameMessageTypes.GAMEMESSAGE_DO_COMMAND, CommandTypes.COMMAND_PROMOTION, rng.choice(can), -1)
				done.append("promote")
		at = None
		if hard and unit.canAttack():
			at = _target(gc, player, humans, unit)
			if unit.plot().isCity() and at and at[0] > 1 and rng.random() < 0.9:
				continue # (the city's guard)
		if unit.canFound(unit.plot(), False):
			selected(GameMessageTypes.GAMEMESSAGE_PUSH_MISSION, MissionTypes.MISSION_FOUND, -1, -1)
			done.append("found")
		elif at and at[0] <= 12:
			selected(GameMessageTypes.GAMEMESSAGE_PUSH_MISSION, MissionTypes.MISSION_MOVE_TO, at[1], at[2])
			if at[0] <= 1:
				done.append("attack")
			else:
				done.append("advance")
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
		if hard and rng.random() < 0.1:
			for h in range(gc.getNumHurryInfos()):
				if city.canHurry(h, False):
					net.sendDoTask(city.getID(), TaskTypes.TASK_HURRY, h, -1, False, False, False, False)
					done.append("hurry")
					break
		if rng.random() < 0.1:
			net.sendDoTask(city.getID(), TaskTypes.TASK_SET_EMPHASIZE, rng.randint(0, gc.getNumEmphasizeInfos() - 1), -1, True, False, False, False)
			done.append("emphasize")
		(city, it) = player.nextCity(it, False)

	if player.getCurrentResearch() == -1:
		can = [t for t in range(gc.getNumTechInfos()) if player.canResearch(t, False)]
		if can:
			net.sendResearch(rng.choice(can), False)
			done.append("research")

	if hard:
		_statecraft(gc, game, ui, net, player, humans, rng, done)
	log()

try:
	_play()
except:
	import traceback
	f = open(os.environ.get("OC4_PLAY_LOG2") or os.devnull, "a")
	f.write("ERROR " + traceback.format_exc() + "\n")
	f.close()
