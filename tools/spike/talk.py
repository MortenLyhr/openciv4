# A player's script in a hidden game (OC4_MP_CHECK_SCRIPT): talks with a leader, reads what the program shows of them, and tries to have a deal
# nobody agreed to. Notes in OC4_PLAY_LOG2.
import os, sys, traceback
from CvPythonExtensions import *
def _note(*what):
	f = open(os.environ["OC4_PLAY_LOG2"], "a"); f.write(" ".join([(isinstance(w, unicode) and w.encode("utf-8") or str(w)).replace("\n", " / ") for w in what]) + "\n"); f.close()
def _run():
	import oc4host
	st = sys.modules.setdefault("_talktest", type(sys)("_talktest")).__dict__
	gc = CyGlobalContext(); me = gc.getGame().getActivePlayer(); player = gc.getPlayer(me)
	st["n"] = n = st.get("n", 0) + 1
	others = [p for p in range(gc.getMAX_CIV_PLAYERS()) if p != me and player.canContact(p) and not gc.getPlayer(p).isHuman()]
	if not others or not player.isTurnActive(): return
	who = others[0]
	if oc4host.diplo_who() < 0:
		if "asked" not in st or n > st["asked"] + 6:
			st["asked"] = n
			_note("attitudes", [(p, q, int(gc.getPlayer(p).AI_getAttitude(q))) for p in others for q in others + [me] if p != q])
			_note("civics", [gc.getPlayer(who).getCivics(o) for o in range(gc.getNumCivicOptionInfos())])
			_note("help", oc4host.widget_help(int(WidgetTypes.WIDGET_LEADERHEAD), who, me))
			_note("contact help", oc4host.widget_help(int(WidgetTypes.WIDGET_CONTACT_CIV), who, -1))
			player.contact(who)
		return
	if "done" in st: return
	st["done"] = 1
	oc4host.diplo_start_trade(False)
	for theirs in (True, False):
		_note(theirs and "theirs" or "ours", [(i[0], i[1], i[2], i[4], i[5]) for i in oc4host.diplo_items(theirs, False)], "gold", oc4host.diplo_max_gold(theirs, False))
	wanted = [i for i in oc4host.diplo_items(True, False) if i[0] not in (0, 1, 5) and not i[4]]
	if wanted:
		_note("trade help", oc4host.widget_help(int(WidgetTypes.WIDGET_TRADE_ITEM), wanted[0][0], wanted[0][1]))
		oc4host.diplo_toggle(True, False, wanted[0][0], wanted[0][1], 0)
		_note("offer", oc4host.diplo_items(True, True))
		oc4host.diplo_implement() # (as a changed program would: without asking them)
	oc4host.diplo_close()
try:
	_run()
except:
	_note("ERROR", traceback.format_exc())
try:
	if "OC4_ADVICE" in os.environ:
		execfile(os.environ["OC4_SPIKE_DIR"] + "/advice.py")
except:
	_note("ERROR", traceback.format_exc())
