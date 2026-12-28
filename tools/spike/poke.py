# (OC4_LOOK_SCRIPT, live.sh) a referee who only watches tries every way the interface has to change the game: the checks after it say whether one did
import CvPythonExtensions as c
g, gc, i, m = c.CyGame(), c.CyGlobalContext(), c.CyInterface(), c.CyMessageControl()
import oc4host
tried, failed = 0, []
def t(f, *a):
	global tried
	tried += 1
	try:
		if type(f) is str: f = getattr(m, f) # (an order, sent as the interface sends it)
		f(*a)
	except Exception, e: failed.append('%s: %s' % (str(f), e))
oc4host.poked = getattr(oc4host, 'poked', -1) + 1 # (the first times one control after the other, then everything)
me = g.getActivePlayer(); p = gc.getPlayer(me); team = gc.getTeam(p.getTeam())
for n in range(c.ControlTypes.NUM_CONTROL_TYPES):
	t(g.doControl, c.ControlTypes(n))
t('sendResearch', 5, False); t('sendTurnComplete'); t('sendUpdateCivics', [1, 1, 1, 1, 1]); t('sendConvert', 0); t('sendPlayerOption', c.PlayerOptionTypes(3), True)
city = p.getCapitalCity()
if city and not city.isNone():
	t(i.selectCity, city, True); t(g.cityPushOrder, city, c.OrderTypes.ORDER_TRAIN, 1, False, False, False); t('sendPushOrder', city.getID(), c.OrderTypes.ORDER_TRAIN, 1, False, False, False); t('sendDoTask', city.getID(), c.TaskTypes.TASK_WHIP if hasattr(c.TaskTypes, 'TASK_WHIP') else c.TaskTypes(5), 0, -1, False, False, False, False); t(i.clearSelectedCities)
u, it = p.firstUnit(False)
if u:
	t('sendModNetMessage', 1, 2, 3, 4, 5)
	t(i.selectUnit, u, True, False, True); t(g.selectionListGameNetMessage, 0, 1, u.getX() + 1, u.getY(), 0, False, False); t(g.selectionListMove, gc.getMap().plot(u.getX() + 1, u.getY()), False, False, False); t(i.clearSelectionList)
for o in range(gc.getMAX_CIV_PLAYERS()):
	if o != me and gc.getPlayer(o).isAlive(): t(p.contact, o)
info = c.CyPopupInfo(); info.setButtonPopupType(c.ButtonPopupTypes.BUTTONPOPUP_CHOOSETECH); t(info.addPopup, me)
import Popup as PyPopup
q = PyPopup.PyPopup(999, c.EventContextTypes.EVENTCONTEXT_SELF); q.setBodyString('hi'); t(q.launch)
t(i.setWorldBuilder, True)
for f, a in (('watch_pause', (True,)), ('watch_fast', (True,)), ('watch_stop', ()), ('watch_start', (5,)), ('turnlog_chat', (0, u'hello'))): t(getattr(oc4host, f), *a)
others = [o for o in range(gc.getMAX_CIV_PLAYERS()) if gc.getPlayer(o).isAlive()]
t(oc4host.watch_as, others[(others.index(me) + 1) % len(others)])
t(oc4host.watch_whole_map, not oc4host.watch_state()[3])
import os
open(os.path.join(os.environ['OC4_DOCUMENTS'], 'poke.txt'), 'a').write('POKE %d ways tried, as %d, whole map %s, refused outright: %s\n' % (tried, me, oc4host.watch_state()[3], failed))
