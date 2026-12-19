## openciv4: the turn log (Ctrl+Tab, the button by the minimap).
##
## The original engine draws it itself: the active player's messages of the last turns (the
## game core keeps them, CvPlayer::getGameMessages, and drops the old ones), each with its
## date, the newest last. Here it is a screen on oc4screens' widgets; a click on a message
## that has a plot looks there.

import CvPythonExtensions as _cpe
import oc4host
import oc4screens

TURN_LOG = 31001 # its python file id (none of the game's screens has it)

_state = {'shown': False, 'messages': [], 'tab': 0, 'target': -2, 'typed': u''}

# The window as Wine shows it at 1600 x 900 (wine-films/ev/pics/fm-ev01-eventlog-hold18.png, the
# game's pixels, measured on its edges): at the top left under the top bar, the theme's standard
# window (as oc4options draws it), its frame's light edges at x 9 and 430 and its bottom at 434, a
# title bar 27 high from y 91 with no title and its x; four tabs, their tops at 129, on a baseline
# at 156-158; under them an inset box from (20, 167) to (411, 417); in that the list from (39, 177)
# to (400, 391), its rows dark and light by turns, long lines wrapped. Here each as a rectangle
# (x, y, width, height) of the game's pixels, the skins drawn in it as the theme has them. (Its
# size and place at other resolutions were not seen: kept the same.) The title bar moves it, its
# edges and grip resize it: the list takes what the window gains, and it stays so when closed and
# opened again (Wine, testgames/shots/adv-select, p5 to p7).
_WINDOW = (8, 91, 424, 350)
_TITLE_H = 27
_TAB_X, _TAB_Y, _TAB_HEIGHT = 20, 127, 32 # (the tab skin is drawn 2 inside its rectangle at the top and sides)
_TAB_PAD = 22 # (a tab as wide as its word and this: Wine's 86, 78, 98 and 63, 2 apart, from x 22)
_BASELINE = (20, 157, 400, 7)
_BOX = (20, 167, 392, 251)
_LIST = (39, 177, 362, 215)
# The Chat Log tab (seen so in Wine, testgames/shots/combatlog/pics/cl4-chat.png): its list shorter,
# to 328; under it a pull down of whom to say it to, 40..399 x 341..365, "Say to All:" chosen; under
# that the box to type into, its frame at x 41 and 398, y 380 and 404.
_CHAT_LIST_H = 152
_CHAT_TARGET = (38, 338, 364) # (the theme's combo box is 31 high, its stone 25 from 3 below its top and 2 in at the sides)
_CHAT_EDIT = (38, 377, 364, 31) # (the border skin's light line is 3 inside its rectangle)
_EDIT_INNER = '@GFC_Control_StandardEdit_Style|GFC_CtrlTheme_Bitmap_Control_Edit_Skin_Inner_Default'
_EDIT_BORDER = '@SF_CtrlTheme_Civ4_Control_Edit_Standard_Border_Style|GFC_CtrlTheme_Bitmap_Control_Border_Skin_Full_Inactive' # (no focus glow: as Wine shows it unclicked)
# (the game core's ChatTargetTypes, CvEnums.h)
_TO_ALL, _TO_TEAM = -2, -3
_WINDOW_INNER = '@GFC_Control_DefaultWindow_Style|GFC_CtrlTheme_Bitmap_Control_Window_Skin_Inner_Default'
_WINDOW_TITLE = '@|SF_CtrlTheme_Civ4_Control_Window_Skin_Standard_TitleBar_Full_Default'
_WINDOW_FRAME = '@SF_CtrlTheme_Civ4_Control_Window_NoTitleBarResize_InFrameBorder_Normal_Style|GFC_CtrlTheme_Bitmap_Control_Border_Skin_Full_Default'
_CLOSE_STYLE = 'SF_CtrlTheme_Civ4_Control_TitleBar_Standard_CloseButton_Normal_Style'
_TAB_SKIN = '@GFC_CtrlTheme_Bitmap_Control_Tab_SkinStyle_Top_Begin_BaseLevel_Single|GFC_CtrlTheme_Bitmap_Control_Tab_Skin_Full_'
_TAB_BASELINE = '@GFC_CtrlTheme_Bitmap_Control_Tab_SkinStyle_Top_Begin_BaseLevel_Single|GFC_CtrlTheme_Bitmap_Control_Tab_Skin_Baseline_Default'
_FONT = u'<font=3>'

# The tabs, their words (CIV4GameText's) and the messages each lists, by the game core's
# MessageTypes: chat, combat and quest messages in their own tabs, the rest in the first. (Not in
# the data; the event and combat tabs as seen in Wine, below; chat and quests from their names.)
# (the game core's MessageTypes, CvEnums.h: this file loads before CvPythonExtensions has them).
# Seen in Wine after two battles (testgames/shots/combatlog): the Event Log lists their results
# (MESSAGE_TYPE_INFO, with dates), the Combat Log the record CvEventManager.py sends with
# CyInterface.addCombatMessage (hits, modifiers, odds), newest first.
_CHAT, _COMBAT, _QUEST = 4, 5, 6
_TABS = (
	('TXT_KEY_EVENT_LOG', None),
	('TXT_KEY_CHAT_LOG', (_CHAT,)),
	('TXT_KEY_COMBAT_MESSAGE_LOG', (_COMBAT,)),
	('TXT_KEY_QUEST_MESSAGE_LOG', (_QUEST,)),
)


_place = [_WINDOW] # (where it was dragged to, and how big)
_LEAST = (340, 290) # (the smallest it goes here: its four tabs, and the Chat Log's controls under some of the list)


def _moved(rect):
	_place[0] = rect
	refresh()


def _listed(kind, tab):
	kinds = _TABS[tab][1]
	if kinds is None:
		return int(kind) not in (_CHAT, _COMBAT, _QUEST)
	return int(kind) in kinds


def _width(text):
	try:
		return oc4screens._textWidth(_FONT + text + u'</font>', _cpe.FontTypes.GAME_FONT)
	except Exception:
		return 8 * len(text)


def _screen():
	return oc4screens.CyGInterfaceScreen('OpenCiv4TurnLog', TURN_LOG)


def isShown():
	return _state['shown']


def toggle():
	if _state['shown']:
		hide()
	else:
		show()


def hide():
	if _state['shown']:
		_state['shown'] = False
		oc4screens.reset(TURN_LOG)
		oc4screens.hide(TURN_LOG)


def show(target=-1):
	"""(target: a ChatTargetTypes the game core asks for, showTurnLog: the Chat Log tab with it chosen;
	CONTROL_CHAT_ALL / _TEAM, or Shift and a click on a human player's name)"""
	_state['shown'] = True
	if target != -1:
		_state['tab'], _state['target'] = 1, target
	refresh()


def refresh():
	"""(again, when the game core says the log changed)"""
	if not _state['shown']:
		return
	screen = _screen()
	if _state['tab'] == 1:
		# (what was typed so far stays when the log is drawn again)
		_state['typed'] = screen.getEditBoxString('TurnLogChatEdit')
	oc4screens.reset(TURN_LOG)
	W, H = screen.getXResolution(), screen.getYResolution()
	screen.setDimensions(0, 0, W, H)
	screen.showScreen(_cpe.PopupStates.POPUPSTATE_IMMEDIATE, False)
	screen.setCloseOnEscape(True)
	x0, y0, w, h = _place[0]
	# (how far it was moved, and how much wider and higher it was made)
	mx, my, gw, gh = x0 - _WINDOW[0], y0 - _WINDOW[1], w - _WINDOW[2], h - _WINDOW[3]
	# (the frame from the window's top, its upper edge under the title bar, as in Wine)
	# (and the glass inside the border's margin, 12, 13, 12 and 15: GFC_Control_Border_Size_Margin of its style)
	for name, side, top, height, style in (('TurnLogBack', 12, _TITLE_H, h - _TITLE_H - 15, _WINDOW_INNER), ('TurnLogFrame', 0, 0, h, _WINDOW_FRAME),
			('TurnLogTitleBar', 0, 0, _TITLE_H, _WINDOW_TITLE)):
		screen.addOwnPanel(name, u'', u'', True, False, x0 + side, y0 + top, w - 2 * side, height, _cpe.PanelStyles.PANEL_STYLE_MAIN)
		screen.setStyle(name, style)
	oc4screens.windowDrags(screen, 'turnlog', x0, y0, w, h, _TITLE_H, _LEAST, _moved)
	screen.setButtonGFC('TurnLogClose', u'', '', x0 + w - 15 - 9, y0 + 5, 15, 16, _cpe.WidgetTypes.WIDGET_GENERAL, -1, -1,
		_cpe.ButtonStyles.BUTTON_STYLE_STANDARD)
	screen.setStyle('TurnLogClose', _CLOSE_STYLE)
	tr = _cpe.CyTranslator()
	tab = _state['tab']
	cx, ty = _TAB_X + mx, _TAB_Y + my
	for i, (key, kinds) in enumerate(_TABS):
		label = tr.getText(key, ())
		tw = _width(label) + _TAB_PAD
		back = 'TurnLogTabBack%d' % i
		screen.addOwnPanel(back, u'', u'', True, False, cx, ty, tw, _TAB_HEIGHT, _cpe.PanelStyles.PANEL_STYLE_MAIN)
		screen.setStyle(back, _TAB_SKIN + ('Select' if i == tab else 'Default'))
		screen.setText('TurnLogTab%d' % i, 'Background', _FONT + label + u'</font>', 1 << 2, cx + tw / 2, ty + 5, 0,
			_cpe.FontTypes.GAME_FONT, _cpe.WidgetTypes.WIDGET_GENERAL, -1, -1)
		screen.setStyle('TurnLogTab%d' % i, '__stone')
		cx += tw - 2
	screen.addOwnPanel('TurnLogTabBaseline', u'', u'', True, False, _BASELINE[0] + mx, _BASELINE[1] + my, _BASELINE[2] + gw, _BASELINE[3], _cpe.PanelStyles.PANEL_STYLE_MAIN)
	screen.setStyle('TurnLogTabBaseline', _TAB_BASELINE)
	screen.addOwnPanel('TurnLogBox', u'', u'', True, False, _BOX[0] + mx, _BOX[1] + my, _BOX[2] + gw, _BOX[3] + gh, _cpe.PanelStyles.PANEL_STYLE_IN)
	screen.addListBoxGFC('TurnLogList', u'', _LIST[0] + mx, _LIST[1] + my, _LIST[2] + gw, (_CHAT_LIST_H if tab == 1 else _LIST[3]) + gh, _cpe.TableStyles.TABLE_STYLE_STANDARD)
	if tab == 1:
		_chatControls(screen, tr, mx, my + gh, gw)
	box = screen._s.get('TurnLogList')
	if box is not None:
		box.wrap = True
		screen.enableSelect('TurnLogList', False) # (no line of it is lit, the first neither: Wine)
	game = _cpe.CyGame()
	gc = _cpe.CyGlobalContext()
	texts = _cpe.CyGameTextMgr()
	messages = oc4host.turnlog_messages()
	_state['messages'] = messages
	# (the newest first, each line with its date in the message's own colour, as on the map;
	# colours in its text stay: seen in Wine, wine-films/ev/fm-ev01-eventlog-hold18)
	for i in range(len(messages) - 1, -1, -1):
		turn, text, px, py, kind, colour, sender = messages[i]
		if not _listed(kind, tab):
			continue
		if kind == _CHAT and sender >= 0:
			# (a chat line: its sender's name and ">" in the sender's colour, the words white, no date:
			# seen in Wine, testgames/shots/chatsend/pics/ch1-typed.png)
			# (the name in the player's primary colour, not its text colour: Wine's Rome (196, 86, 255),
			# COLOR_PLAYER_PURPLE; the line on the screen is in the text colour, (216, 165, 255))
			pl = gc.getPlayer(sender)
			c = gc.getColorInfo(gc.getPlayerColorInfo(pl.getPlayerColor()).getColorTypePrimary()).getColor()
			byte = lambda v: max(0, min(255, int(v * 255 + 0.5)))
			line = u'<color=%d,%d,%d,%d>%s></color> %s' % (byte(c.r), byte(c.g), byte(c.b), byte(c.a), pl.getName(), text)
		elif kind == _COMBAT:
			# (the battles' record, CvEventManager's combat log, with no date: seen in Wine,
			# testgames/shots/combatlog/pics/r3-combat.png)
			line = u'<color=%d,%d,%d,%d>%s</color>' % (colour + (text,))
		else:
			date = texts.getDateStr(turn, False, game.getCalendar(), game.getStartYear(), game.getGameSpeedType())
			line = u'<color=%d,%d,%d,%d>%s: %s</color>' % (colour + (date, text))
		screen.appendListBoxString('TurnLogList', line, _cpe.WidgetTypes.WIDGET_GENERAL, i, -1, 1 << 0)


def _chatControls(screen, tr, mx, my, gw):
	"""The Chat Log's pull down of whom to say it to (all, the team, each other human player, as the
	game core's ChatTargetTypes and CvDLLWidgetData's Shift and click have them; the words
	CIV4GameText's TXT_KEY_MISC_SAY_TO_ALL, _TEAM, _PLAYER) and the box to type into."""
	x, y, w = _CHAT_TARGET[0] + mx, _CHAT_TARGET[1] + my, _CHAT_TARGET[2] + gw
	screen.addDropDownBoxGFC('TurnLogChatTarget', x, y, w, _cpe.WidgetTypes.WIDGET_GENERAL, -1, -1, _cpe.FontTypes.GAME_FONT)
	targets = [(_TO_ALL, tr.getText('TXT_KEY_MISC_SAY_TO_ALL', ())), (_TO_TEAM, tr.getText('TXT_KEY_MISC_SAY_TO_TEAM', ()))]
	gc = _cpe.CyGlobalContext()
	active = _cpe.CyGame().getActivePlayer()
	for p in range(gc.getMAX_CIV_PLAYERS()):
		pl = gc.getPlayer(p)
		if p != active and pl.isAlive() and pl.isHuman():
			targets.append((p, tr.getText('TXT_KEY_MISC_SAY_TO_PLAYER', (pl.getName(),))))
	# (seen in Wine, testgames/shots/chatsend/pics/ch3-pulldown.png: in a game of one human only "Say
	# to All:"; "Say to Team:" then only with another human on the team, which is inferred)
	if not [p for p in range(gc.getMAX_CIV_PLAYERS()) if p != active and gc.getPlayer(p).isAlive() and gc.getPlayer(p).isHuman() and
			gc.getPlayer(p).getTeam() == gc.getPlayer(active).getTeam()]:
		targets = [t for t in targets if t[0] != _TO_TEAM]
	if _state['target'] not in [t for t, _ in targets]:
		_state['target'] = _TO_ALL
	for target, label in targets:
		screen.addPullDownString('TurnLogChatTarget', label, -1, target, target == _state['target'])
	x, y, w, h = _CHAT_EDIT[0] + mx, _CHAT_EDIT[1] + my, _CHAT_EDIT[2] + gw, _CHAT_EDIT[3]
	# (the theme's standard edit box, Civ4Theme_Edit.thm: its inner skin and its border's)
	for name, style in (('TurnLogChatEditBack', _EDIT_INNER), ('TurnLogChatEditBorder', _EDIT_BORDER)):
		screen.addOwnPanel(name, u'', u'', True, False, x, y, w, h, _cpe.PanelStyles.PANEL_STYLE_MAIN)
		screen.setStyle(name, style)
	screen.addEditBoxGFC('TurnLogChatEdit', x, y, w, h, _cpe.WidgetTypes.WIDGET_GENERAL, -1, -1, _cpe.FontTypes.GAME_FONT)
	screen.setStyle('TurnLogChatEdit', '__bare')
	screen.setEditBoxString('TurnLogChatEdit', _state['typed'])


def send(text):
	"""(Return in the Chat Log's box: the line said to the chosen target; the box emptied, still typed
	into, as Wine's)"""
	if text.strip():
		oc4host.turnlog_chat(int(_state['target']), text)
	_state['typed'] = u''


def handleInput(args):
	notify, data, function = args[0], args[1], args[5]
	if function == 'TurnLogClose' and notify == 0:
		hide()
		return 1
	if function == 'TurnLogChatTarget' and notify == 11:
		screen = _screen()
		_state['target'] = screen.getPullDownData('TurnLogChatTarget', screen.getSelectedPullDownID('TurnLogChatTarget'))
		return 1
	if function == 'TurnLogTab' and notify == 0:
		_state['tab'] = args[3]
		refresh()
		return 1
	if function == 'TurnLogList' and notify == 11:
		messages = _state['messages']
		if 0 <= data < len(messages) and messages[data][2] >= 0:
			oc4host.turnlog_look(messages[data][2], messages[data][3])
		return 1
	return 0
