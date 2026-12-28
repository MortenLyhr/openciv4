# What the advisers would show of the leaders each player knows, as lines: on the referee (the truth) and at a player (OC4_ADVICE names the file).
import os
from CvPythonExtensions import *
gc = CyGlobalContext(); game = gc.getGame(); me = game.getActivePlayer()
f = open(os.environ["OC4_ADVICE"], "w")
for m in (me >= 0 and [me] or [p for p in range(gc.getMAX_CIV_PLAYERS()) if gc.getPlayer(p).isAlive() and gc.getPlayer(p).isHuman()]):
	mine = gc.getPlayer(m)
	for p in range(gc.getMAX_CIV_PLAYERS()):
		o = gc.getPlayer(p); team = gc.getTeam(o.getTeam())
		if p == m or not mine.canContact(p) or o.isHuman(): continue
		out = ["gold %d %d connected %s attitude %d trades %s %s" % (o.AI_maxGoldTrade(m), o.AI_maxGoldPerTurnTrade(m), mine.canTradeNetworkWith(p), int(o.AI_getAttitude(m)), team.isTechTrading(), team.isGoldTrading())]
		for (a, b) in ((mine, p), (o, m)):
			for (kind, n) in ((TradeableItems.TRADE_TECHNOLOGIES, gc.getNumTechInfos()), (TradeableItems.TRADE_RESOURCES, gc.getNumBonusInfos()), (TradeableItems.TRADE_MAPS, 1), (TradeableItems.TRADE_OPEN_BORDERS, 1), (TradeableItems.TRADE_PEACE_TREATY, 1)):
				t = TradeData(); t.ItemType = kind
				for i in range(n):
					t.iData = i
					if a.canTradeItem(b, t, False):
						out.append("%d>%d %d:%d %d %s" % (a.getID(), b, int(kind), i, int(a.getTradeDenial(b, t)), a.canTradeItem(b, t, True)))
		out.append("theirs to research " + str([i for i in range(gc.getNumTechInfos()) if team.isHasTech(i) and mine.canResearch(i, False)]))
		out.append("resources " + str([o.getNumTradeableBonuses(i) for i in range(gc.getNumBonusInfos()) if mine.canTradeNetworkWith(p)]))
		for line in out: f.write("%d %d turn %d %s\n" % (m, p, game.getGameTurn(), line))
f.close()
