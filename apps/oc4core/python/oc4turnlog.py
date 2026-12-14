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

_state = {'shown': False, 'messages': [], 'tab': 0}

# The window as Wine shows it at 1600 x 900 (wine-films/ev/pics/fm-ev01-eventlog-hold18.png, the
# game's pixels, measured on its edges): at the top left under the top bar, the theme's standard
# window (as oc4options draws it), its frame's light edges at x 9 and 430 and its bottom at 434, a
# title bar 27 high from y 91 with no title and its x; four tabs, their tops at 129, on a baseline
# at 156-158; under them an inset box from (20, 167) to (411, 417); in that the list from (39, 177)
# to (400, 391), its rows dark and light by turns, long lines wrapped. Here each as a rectangle
# (x, y, width, height) of the game's pixels, the skins drawn in it as the theme has them. (Its
# size and place at other resolutions were not seen: kept the same.)
_WINDOW = (8, 91, 424, 350)
_TITLE_H = 27
_TAB_X, _TAB_Y, _TAB_HEIGHT = 20, 127, 32 # (the tab skin is drawn 2 inside its rectangle at the top and sides)
_TAB_PAD = 22 # (a tab as wide as its word and this: Wine's 86, 78, 98 and 63, 2 apart, from x 22)
_BASELINE = (20, 157, 400, 7)
_BOX = (20, 167, 392, 251)
_LIST = (39, 177, 362, 215)
_WINDOW_INNER = '@GFC_Control_DefaultWindow_Style|GFC_CtrlTheme_Bitmap_Control_Window_Skin_Inner_Default'
_WINDOW_TITLE = '@|SF_CtrlTheme_Civ4_Control_Window_Skin_Standard_TitleBar_Full_Default'
_WINDOW_FRAME = '@SF_CtrlTheme_Civ4_Control_Window_NoTitleBarResize_InFrameBorder_Normal_Style|GFC_CtrlTheme_Bitmap_Control_Border_Skin_Full_Default'
_CLOSE_STYLE = 'SF_CtrlTheme_Civ4_Control_TitleBar_Standard_CloseButton_Normal_Style'
_TAB_SKIN = '@GFC_CtrlTheme_Bitmap_Control_Tab_SkinStyle_Top_Begin_BaseLevel_Single|GFC_CtrlTheme_Bitmap_Control_Tab_Skin_Full_'
_TAB_BASELINE = '@GFC_CtrlTheme_Bitmap_Control_Tab_SkinStyle_Top_Begin_BaseLevel_Single|GFC_CtrlTheme_Bitmap_Control_Tab_Skin_Baseline_Default'
_FONT = u'<font=3>'
_DARK = u'<color=65,40,38>' # (the tabs' words: their darkest in Wine's picture, with no shadow)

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


def show():
	_state['shown'] = True
	refresh()


def refresh():
	"""(again, when the game core says the log changed)"""
	if not _state['shown']:
		return
	screen = _screen()
	oc4screens.reset(TURN_LOG)
	W, H = screen.getXResolution(), screen.getYResolution()
	screen.setDimensions(0, 0, W, H)
	screen.showScreen(_cpe.PopupStates.POPUPSTATE_IMMEDIATE, False)
	screen.setCloseOnEscape(True)
	x0, y0, w, h = _WINDOW
	# (the frame from the window's top, its upper edge under the title bar, as in Wine)
	for name, top, style in (('TurnLogBack', _TITLE_H, _WINDOW_INNER), ('TurnLogFrame', 0, _WINDOW_FRAME), ('TurnLogTitleBar', None, _WINDOW_TITLE)):
		screen.addPanel(name, u'', u'', True, False, x0, y0 + (top or 0), w, _TITLE_H if top is None else h - top, _cpe.PanelStyles.PANEL_STYLE_MAIN)
		screen.setStyle(name, style)
	screen.setButtonGFC('TurnLogClose', u'', '', x0 + w - 15 - 9, y0 + 5, 15, 16, _cpe.WidgetTypes.WIDGET_GENERAL, -1, -1,
		_cpe.ButtonStyles.BUTTON_STYLE_STANDARD)
	screen.setStyle('TurnLogClose', _CLOSE_STYLE)
	tr = _cpe.CyTranslator()
	tab = _state['tab']
	cx, ty = _TAB_X, _TAB_Y
	for i, (key, kinds) in enumerate(_TABS):
		label = tr.getText(key, ())
		tw = _width(label) + _TAB_PAD
		back = 'TurnLogTabBack%d' % i
		screen.addPanel(back, u'', u'', True, False, cx, ty, tw, _TAB_HEIGHT, _cpe.PanelStyles.PANEL_STYLE_MAIN)
		screen.setStyle(back, _TAB_SKIN + ('Select' if i == tab else 'Default'))
		screen.setText('TurnLogTab%d' % i, 'Background', _FONT + _DARK + label + u'</color></font>', 1 << 2, cx + tw / 2, ty + 5, 0,
			_cpe.FontTypes.GAME_FONT, _cpe.WidgetTypes.WIDGET_GENERAL, -1, -1)
		screen.setStyle('TurnLogTab%d' % i, '__noshadow')
		cx += tw - 2
	screen.addPanel('TurnLogTabBaseline', u'', u'', True, False, _BASELINE[0], _BASELINE[1], _BASELINE[2], _BASELINE[3], _cpe.PanelStyles.PANEL_STYLE_MAIN)
	screen.setStyle('TurnLogTabBaseline', _TAB_BASELINE)
	screen.addPanel('TurnLogBox', u'', u'', True, False, _BOX[0], _BOX[1], _BOX[2], _BOX[3], _cpe.PanelStyles.PANEL_STYLE_IN)
	screen.addListBoxGFC('TurnLogList', u'', _LIST[0], _LIST[1], _LIST[2], _LIST[3], _cpe.TableStyles.TABLE_STYLE_STANDARD)
	box = screen._s.get('TurnLogList')
	if box is not None:
		box.wrap = True
	game = _cpe.CyGame()
	texts = _cpe.CyGameTextMgr()
	messages = oc4host.turnlog_messages()
	_state['messages'] = messages
	# (the newest first, each line with its date in the message's own colour, as on the map;
	# colours in its text stay: seen in Wine, wine-films/ev/fm-ev01-eventlog-hold18)
	for i in range(len(messages) - 1, -1, -1):
		turn, text, px, py, kind, colour = messages[i]
		if not _listed(kind, tab):
			continue
		if kind == _COMBAT:
			# (the battles' record, CvEventManager's combat log, with no date: seen in Wine,
			# testgames/shots/combatlog/pics/r3-combat.png)
			line = u'<color=%d,%d,%d,%d>%s</color>' % (colour + (text,))
		else:
			date = texts.getDateStr(turn, False, game.getCalendar(), game.getStartYear(), game.getGameSpeedType())
			line = u'<color=%d,%d,%d,%d>%s: %s</color>' % (colour + (date, text))
		screen.appendListBoxString('TurnLogList', line, _cpe.WidgetTypes.WIDGET_GENERAL, i, -1, 1 << 0)


def handleInput(args):
	notify, data, function = args[0], args[1], args[5]
	if function == 'TurnLogClose' and notify == 0:
		hide()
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
