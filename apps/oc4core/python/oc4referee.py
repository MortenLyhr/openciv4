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

def _wrap(name):
	own = getattr(_class, name)
	def around(function):
		def exact(self, *args):
			answered, value = function(self, *args)
			if answered:
				return value
			return own(self, *args)
		exact.__name__ = name
		setattr(_class, name, exact)
		return function
	return around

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

def update():
	"""The scripts' event at each update of the game, which this program does not run (CvGame::update, CvDllPythonEvents::postEvent)."""
	import CvEventInterface
	CvEventInterface.onEvent(('gameUpdate', ((_gc.getGame().getTurnSlice(),),), False, False, False, False, False, False))
