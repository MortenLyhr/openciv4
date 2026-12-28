# A player's program in a hidden game (docs/referee-plan.md). The other leaders are empty here but for what the player may know, so what
# the advisers and BUG ask the game core about them, what they would trade and for how much, is asked of the referee (oc4host.referee_table).
import oc4host
import CvPythonExtensions as _cpe

_class = _cpe.CyPlayer
_gc = _cpe.CyGlobalContext()

def _between(player, other):
	"""(The leader to ask about, whether `player` is that leader) for a question of one of them about the other; None if it isn't one of ours."""
	me = _gc.getGame().getActivePlayer()
	a, b = player.getID(), other
	if a == b or me not in (a, b) or min(a, b) < 0:
		return None
	who = a == me and b or a != me and a or b
	if who >= _gc.getMAX_CIV_PLAYERS() or _gc.getPlayer(who).isHuman() or not _gc.getPlayer(me).canContact(who):
		return None
	return who, a != me

def _fact(player, other, kind, data):
	at = _between(player, other)
	# (the treaty that ends a war is no item of the trade table's lists)
	if at is None or kind == _cpe.TradeableItems.TRADE_PEACE_TREATY:
		return False, None
	return True, oc4host.referee_table(at[0])[0].get((at[1], int(kind), int(data)))

# (put on CyPlayer only in a hidden game's player program, by update(): in every other game the game core answers, as in the original.
# Put on at once, they said no to every trade of every game: nothing was ever for trade in the Foreign Advisor)
_trade = []
def _wrap(name):
	def around(function):
		_trade.append((name, function))
		return function
	return around

def _wrapTrade():
	for name, function in _trade:
		def wrap(own, function):
			def exact(self, *args):
				answered, value = function(self, *args)
				if answered:
					return value
				return own(self, *args)
			exact.__name__ = name
			return exact
		setattr(_class, name, wrap(getattr(_class, name), function))

def _data(item):
	# (gold is one item, whatever its amount)
	return item.ItemType not in (_cpe.TradeableItems.TRADE_GOLD, _cpe.TradeableItems.TRADE_GOLD_PER_TURN) and item.iData or 0

@_wrap('canTradeItem')
def _canTradeItem(self, other, item, test):
	known, fact = _fact(self, other, item.ItemType, _data(item))
	return known, fact is not None and (not test or fact[1] == int(_cpe.DenialTypes.NO_DENIAL))

@_wrap('getTradeDenial')
def _getTradeDenial(self, other, item):
	known, fact = _fact(self, other, item.ItemType, _data(item))
	return known and fact is not None, fact is not None and _cpe.DenialTypes(fact[1])

@_wrap('getNumTradeableBonuses')
def _getNumTradeableBonuses(self, bonus):
	me = _gc.getGame().getActivePlayer()
	if self.getID() == me:
		return False, 0
	known, fact = _fact(self, me, _cpe.TradeableItems.TRADE_RESOURCES, bonus)
	return known, fact is not None and fact[0] or 0

def _gold(name, perTurn):
	@_wrap(name)
	def most(self, other):
		at = _between(self, other)
		return at is not None, at is not None and oc4host.referee_table(at[0])[1][at[1]][perTurn]

_gold('AI_maxGoldTrade', 0)
_gold('AI_maxGoldPerTurnTrade', 1)

@_wrap('canTradeNetworkWith')
def _canTradeNetworkWith(self, other):
	at = _between(self, other)
	return at is not None, at is not None and oc4host.referee_table(at[0])[2]

@_wrap('canDoEspionageMission')
def _canDoEspionageMission(self, mission, other, plot, data):
	# (whether another's graphs may be seen: what it costs hangs on their points too. The referee has sent the graphs or has not)
	if mission < 0 or self.getID() != _gc.getGame().getActivePlayer() or not _gc.getEspionageMissionInfo(mission).isSeeDemographics():
		return False, None
	them, turn = _gc.getPlayer(other), _gc.getGame().getGameTurn()
	for t in range(turn, max(turn - 3, _gc.getGame().getStartTurn()) - 1, -1):
		if them.getScoreHistory(t) or them.getPowerHistory(t):
			return True, True
	return True, False

# ---- the Info screen (F9), which looks at every player there is (CvInfoScreen.py). What it shows of them is worked out by the referee.
_DEMOGRAPHICS, _CITIES, _WONDERS, _WONDERS_BUG = range(4)
_MODES = ('World Wonders', 'National Wonders', 'Projects')
_yields = _cpe.YieldTypes
# What the page of demographics compares (drawTextChart, getHappyValue, getHealthValue): how each of its numbers is made of what it asks.
_ONE, _LESS, _SHARE = range(3) # (a; a - b; a in a hundred of a + b)
_NUMBERS = ((_ONE, ('calculateTotalCommerce',)), (_ONE, ('calculateTotalYield', _yields.YIELD_PRODUCTION)), (_ONE, ('calculateTotalYield', _yields.YIELD_FOOD)),
	(_ONE, ('getPower',)), (_ONE, ('getTotalLand',)), (_ONE, ('getRealPopulation',)), (_SHARE, ('calculateTotalCityHappiness',), ('calculateTotalCityUnhappiness',)),
	(_SHARE, ('calculateTotalCityHealthiness',), ('calculateTotalCityUnhealthiness',)),
	(_LESS, ('calculateTotalExports', _yields.YIELD_COMMERCE), ('calculateTotalImports', _yields.YIELD_COMMERCE)))

def _number(p, how):
	values = [int(getattr(_gc.getPlayer(p), one[0])(*one[1:])) for one in how[1:]]
	if how[0] == _SHARE:
		return values[0] * 100 / max(1, values[0] + values[1])
	return how[0] == _LESS and values[0] - values[1] or how[0] == _ONE and values[0] or 0

def _alike(others):
	"""Other numbers with the same best, worst and average, which is all the page shows of them."""
	best, worst, left = max(others), min(others), sum(others)
	made = len(others) == 1 and [best] or [best, worst] + [worst] * (len(others) - 2)
	left -= sum(made)
	for i in range(2, len(made)):
		more = min(left, best - worst)
		made[i] += more
		left -= more
	return made

def answer(args):
	"""The referee's: for the active player (Told::As), as the text of plain Python values."""
	what, which = args
	me = _gc.getGame().getActivePlayer()
	if what == _DEMOGRAPHICS:
		others = [p for p in range(_gc.getMAX_PLAYERS()) if p != me and _gc.getPlayer(p).isAlive() and not _gc.getPlayer(p).isBarbarian()]
		rows = []
		for how in _NUMBERS:
			values = [_number(p, how) for p in others]
			# (one's place: of two who are alike the later player is before, getRank)
			place = 1 + len([p for p, v in zip(others, values) if (v, p) > (_number(me, how), me)])
			rows.append((_number(me, how), values and _alike(values) or [], place))
		return repr(rows)
	screen = _infoScreen()
	if what == _CITIES:
		screen.iCityValues, screen.pCityPointers, screen.szCityNames, screen.szCityDescs, screen.iCitySizes = [0] * 5, [0] * 5, [''] * 5, [''] * 5, [-1] * 5
		screen.aaCitiesXY = [[-1, -1] for i in range(5)]
		screen.calculateTopCities()
		screen.determineCityData()
		team, cities = _gc.getGame().getActiveTeam(), []
		for i in range(screen.iNumCities):
			city = screen.pCityPointers[i]
			city = hasattr(city, 'GetCy') and city.GetCy() or city # (PyHelpers.PyCity has not all of it)
			wonders = [b for b in range(_gc.getNumBuildingInfos()) if _cpe.isWorldWonderClass(_gc.getBuildingInfo(b).getBuildingClassType()) and city.getNumBuilding(b) > 0]
			cities.append((screen.szCityNames[i], screen.szCityDescs[i], screen.iCitySizes[i], city.isRevealed(team, False) and tuple(screen.aaCitiesXY[i]) or None, wonders))
		return repr(cities)
	if what == _WONDERS and 0 <= which < len(_MODES):
		screen.szWonderDisplayMode, screen.iActivePlayer = _MODES[which], me
		screen.calculateWondersList()
		return repr((screen.aaWondersBeingBuilt, screen.aaWondersBuilt, screen.iNumWonders))
	if what == _WONDERS_BUG and 0 <= which < len(_MODES) and hasattr(screen, 'calculateWondersList_BUG'):
		# (BUG's own list, with the cities in it: of those this player has never seen, only that there is one)
		screen.szWonderDisplayMode, screen.iActivePlayer, screen.pActivePlayer = _MODES[which], me, _gc.getPlayer(me)
		screen.iActiveTeam = team = screen.pActivePlayer.getTeam()
		screen.pActiveTeam, screen.iInvestigateCityMission = _gc.getTeam(team), -1
		if not _gc.getGame().isOption(_cpe.GameOptionTypes.GAMEOPTION_NO_ESPIONAGE):
			for m in range(_gc.getNumEspionageMissionInfos()):
				if _gc.getEspionageMissionInfo(m).isInvestigateCity():
					screen.iInvestigateCityMission = m
		screen.calculateWondersList_BUG()
		def plain(x):
			x = hasattr(x, 'GetCy') and x.GetCy() or x
			if hasattr(x, 'isRevealed'):
				return x.isRevealed(team, False) and ('city', x.getOwner(), x.getID()) or ('city', -1, -1)
			return x
		return repr(([map(plain, row) for row in screen.aaWondersBeingBuilt_BUG], [map(plain, row) for row in screen.aaWondersBuilt_BUG], screen.iNumWonders))
	return ''

def _infoScreen():
	"""An Info screen that is not shown."""
	import CvInfoScreen, CvScreensInterface, copy, new
	of = CvInfoScreen.CvInfoScreen
	if isinstance(getattr(CvScreensInterface, 'infoScreen', None), of):
		return copy.copy(CvScreensInterface.infoScreen)
	try:
		return new.instance(of)
	except TypeError: # (a mod's, of the other kind of class)
		return of.__new__(of)

def _asked(what, which=0):
	from ast import literal_eval
	said = oc4host.referee_screen(what, which)
	return said and literal_eval(said) or None

class _City(object):
	"""A city among the five largest that this player's program does not know."""
	def __init__(self, city):
		self.city = city
	def isRevealed(self, *args): return False
	def getPopulation(self): return self.city[2]
	def hasBuilding(self, building): return building in self.city[4]
	isHasBuilding = getNumBuilding = hasBuilding

def _demographics(own, screen):
	numbers = _asked(_DEMOGRAPHICS)
	if not numbers:
		return own(screen)
	me, count = _gc.getGame().getActivePlayer(), len(numbers[0][1]) + 1
	places = [me] + [p for p in range(_gc.getMAX_PLAYERS()) if p != me][:count - 1]
	places = dict([(p, i) for i, p in enumerate(places)])
	kept = {}
	def instead(name, function):
		kept[name] = _class.__dict__[name]
		setattr(_class, name, function)
	def number(name, group, at):
		before = _class.__dict__[name]
		def value(player, *args):
			i = places.get(player.getID())
			if i is None or args and args != wanted:
				return before(player, *args)
			if i: shown = numbers[group][1][i - 1]
			else: shown = numbers[group][0]
			if at == 1: # (of two the first has all of it: the page makes the same number of them)
				return _NUMBERS[group][0] == _SHARE and 100 - shown or 0
			return shown
		wanted = _NUMBERS[group][1 + at][1:]
		return value
	try:
		instead('isAlive', lambda player: player.getID() in places)
		instead('isBarbarian', lambda player: player.getID() not in places)
		for group in range(len(_NUMBERS)):
			for at, one in enumerate(_NUMBERS[group][1:]):
				first = kept.get(one[0])
				instead(one[0], number(one[0], group, at))
				if first is not None: # (the same call for another yield)
					kept[one[0]] = first
		ranks = [row[2] for row in numbers]
		screen.getRank = lambda group: ranks and ranks.pop(0) or 0 # (asked for each row, from the first to the last)
		return own(screen)
	finally:
		screen.__dict__.pop('getRank', None)
		for name, function in kept.items():
			setattr(_class, name, function)

def _topCities(own, screen):
	import CvInfoScreen
	cities = _asked(_CITIES)
	if cities is None:
		return own(screen)
	theirMap = CvInfoScreen.CyMap
	class Plot(object):
		def __init__(self, city): self.city = city
		def getPlotCity(self): return self.city
	class Map(object): # (a city out of sight has no place here: -1 - its number)
		def plot(self, x, y):
			if x < 0:
				return Plot(_City(cities[-1 - x]))
			plot = theirMap().plot(x, y)
			return plot.isCity() and plot or Plot(_City([c for c in cities if c[3] == (x, y)][0]))
	def nothing(): pass
	def fill():
		screen.iNumCities = len(cities)
		for i in range(5):
			city = i < len(cities) and cities[i] or ('', '', -1, None, [])
			screen.szCityNames[i], screen.szCityDescs[i], screen.iCitySizes[i] = city[:3]
			screen.aaCitiesXY[i] = city[3] and list(city[3]) or [-1 - i, -1]
			screen.pCityPointers[i] = i < len(cities) and _City(city) or 0
	try:
		CvInfoScreen.CyMap = Map
		screen.calculateTopCities, screen.determineCityData = nothing, fill
		return own(screen)
	finally:
		CvInfoScreen.CyMap = theirMap
		del screen.calculateTopCities, screen.determineCityData

def _wonders(own, screen):
	said = screen.szWonderDisplayMode in _MODES and _asked(_WONDERS, _MODES.index(screen.szWonderDisplayMode))
	if not said:
		return own(screen)
	screen.pActivePlayer = _gc.getPlayer(_gc.getGame().getActivePlayer())
	screen.aaWondersBeingBuilt, screen.aaWondersBuilt, screen.iNumWonders = said

def _wondersBUG(own, screen):
	said = screen.szWonderDisplayMode in _MODES and _asked(_WONDERS_BUG, _MODES.index(screen.szWonderDisplayMode))
	if not said:
		return own(screen)
	from PyHelpers import PyCity # (the kind that list has)
	def city(x):
		if type(x) == tuple and x[:1] == ('city',):
			return x[1] >= 0 and PyCity(x[1], x[2]) or None
		return x
	screen.aaWondersBeingBuilt_BUG, screen.aaWondersBuilt_BUG = [[map(city, row) for row in rows] for rows in said[:2]]
	screen.iNumWonders = said[2]

_shown = []
def _wrapScreens():
	import CvInfoScreen
	for name, function in (('drawTextChart', _demographics), ('drawTopCities', _topCities), ('calculateWondersList', _wonders), ('calculateWondersList_BUG', _wondersBUG)):
		if name in CvInfoScreen.CvInfoScreen.__dict__:
			def wrap(own, function):
				return lambda screen: function(own, screen)
			setattr(CvInfoScreen.CvInfoScreen, name, wrap(CvInfoScreen.CvInfoScreen.__dict__[name], function))
	_shown.append(True)

def update():
	"""The scripts' event at each update of the game, which this program does not run (CvGame::update, CvDllPythonEvents::postEvent)."""
	import CvEventInterface
	if not _shown:
		_wrapTrade()
		_wrapScreens()
	CvEventInterface.onEvent(('gameUpdate', ((_gc.getGame().getTurnSlice(),),), False, False, False, False, False, False))
