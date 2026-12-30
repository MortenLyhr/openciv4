#pragma once

// CvDLLInterfaceIFaceBase without a screen of its own: no screen is up and there are no
// splashes. The units the player has selected are kept as the original's interface keeps
// them (the DLL gives orders to that list: CvGame::selectionListMove and friends, and picks
// the next unit to move with it). Void methods are no-ops in the generated base.

#include "Told.h"

#include <atomic>
#include <chrono>
#include <bitset>
#include <chrono>
#include <deque>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>
#include "generated/IFaceStubs.h"

#include "LinkedList.h"
#include "Sounds.h"

namespace oc4::host
{
	class Interface : public stubs::InterfaceIFace
	{
	public:
		// Selection
		CvPlot* getSelectionPlot() override;
		CvUnit* getSelectionUnit(int iIndex) override;
		CvUnit* getHeadSelectedUnit() override;
		void selectUnit(CvUnit* pUnit, bool bClear, bool bToggle, bool bSound) override;
		void selectGroup(CvUnit* pUnit, bool bShift, bool bCtrl, bool bAlt) override;
		void selectAll(CvPlot* pPlot) override;
		bool removeFromSelectionList(CvUnit* pUnit) override;
		bool mirrorsSelectionGroup() override;
		CvSelectionGroup* getSelectionList() override;
		void clearSelectionList() override
		{
			m_selection.clear();
			selectionChanged();
			leaveInterfaceMode();
		}
		void insertIntoSelectionList(CvUnit* pUnit, bool bClear, bool bToggle, bool bGroup, bool bSound, bool bMinimalChange) override;
		CLLNode<IDInfo>* deleteSelectionListNode(CLLNode<IDInfo>* pNode) override { return m_selection.deleteNode(pNode); }
		CLLNode<IDInfo>* nextSelectionListNode(CLLNode<IDInfo>* pNode) override { return m_selection.next(pNode); }
		int getLengthSelectionList() override { return m_selection.getLength(); }
		CLLNode<IDInfo>* headSelectionListNode() override { return m_selection.head(); }
		CvUnit* getLastSelectedUnit() override { return m_lastSelected; }
		void setLastSelectedUnit(CvUnit* pUnit) override { m_lastSelected = pUnit; }
		CvPlot* getOriginalPlot() override { return nullptr; }
		int getOriginalPlotCount() override { return 0; }
		bool canSelectionListFound() override;
		void lookAtSelectionPlot(bool bRelease) override;
		// The camera to a point of the map (the DLL's lookAt: a city, a battle, a mod's viewport
		// moved to the selected unit).
		void lookAt(NiPoint3 pt3Target, CameraLookAtTypes type, NiPoint3 attackDirection) override;
		// Cities: one selected is the city screen (more, with addSelectedCity, only a selection).
		void selectCity(CvCity* pNewValue, bool bTestProduction) override;
		void addSelectedCity(CvCity* pNewValue, bool bToggle) override;
		void clearSelectedCities() override;
		// Next or Previous City (Home, End) with no city selected: the active player's city nearest
		// where the camera looks (seen in Wine: from 40,38 Roma, from 66,40 Cumae, from 86,72 Rome;
		// Next and Previous alike), selected on the map as CvGame::cycleCities selects (bAdd) or
		// with its screen.
		void selectLookAtCity(bool bAdd) override;
		// The plot the window's camera looks at (main.cpp sets it each frame; -1: none yet)
		std::atomic<int> cameraPlotX = -1, cameraPlotY = -1;
		bool isCitySelected(CvCity* pCity) override;
		CvCity* getHeadSelectedCity() override;
		bool isCitySelection() override { return getHeadSelectedCity() != nullptr; }
		bool isCityScreenUp() override { return m_cityScreen && isCitySelection(); }
		// A screen of its own up that holds the input (a new tech's window, an advisor): set once a
		// frame by the window's thread. New messages wait for the screen to go (seen in Wine), but
		// for the forced ones.
		std::atomic<bool> screensHoldInput = false;
		std::atomic<bool> screenQueued = false; // (and a script's screen queued, set with it)
		// The spaceship screen (the scripts' SPACE_SHIP_SCREEN) is shown: Home and End don't
		// change the city then (CvGame::canDoControl's CONTROL_NEXTCITY, CONTROL_PREVCITY).
		bool isSpaceshipScreenUp() const override;
		std::function<bool()> spaceshipScreenUp;
		// Such a screen, a popup or a talk is up, set with it: the lines' time stands still.
		std::atomic<bool> messagesStopped = false;
		std::atomic<bool> messagesCleared = false; // (a city's screen is up)
		CLLNode<IDInfo>* headSelectedCitiesNode() override { return m_cities.head(); }
		CLLNode<IDInfo>* nextSelectedCitiesNode(CLLNode<IDInfo>* pNode) override { return m_cities.next(pNode); }

		// Where the DLL asked the camera to go (lookAtSelectionPlot, lookAtCityOffset), for the
		// window; -1 none.
		int lookAtX = -1, lookAtY = -1;
		// The plot the camera looks at now (the window's, each frame); -1 none.
		int cameraX = -1, cameraY = -1;
		// The same for a point between plots (lookAt with a point of the map: a battle's, half way
		// from the attacker's plot to the defender's), in plots (10.5 the middle of the plot 10).
		float lookAtPointX = -1, lookAtPointY = -1;
		// ... and with the original's Combat Zoom (CAMERALOOKAT_BATTLE_ZOOM_IN: the active player's attack,
		// No Combat Zoom off): close in, turned towards the attack (its east-west share); then let go
		// at the battle's end (releaseLockedCamera).
		bool lookAtBattleZoom = false;
		// OpenCiv4's options to look at fights with Quick Combat on: a quick fight that is to be shown
		// (noteQuickFight), told to the main loop as it begins, before the game core has its result:
		// the point (in plots) the camera is to travel to. The main loop takes the map's picture then,
		// shows it until the camera is there, and only then the fight's result (main.cpp, FightShow).
		std::function<void(float x, float y)> quickFightBegins;
		// ... and the last one told was shown as a battle after all: the game core's own camera.
		std::function<void()> quickFightWasBattle;
		// How long the fight's result stays before the game goes on (the user's choice, 2026-12-29:
		// half a second to see who won), and the longest the camera's travel is waited for.
		static constexpr std::chrono::milliseconds kFightHoldAfter{ 500 }, kFightTravelAtMost{ 700 };
		// ... and jumping there at this eye distance (plots; -1: none): a wonder's or religion's
		// movie screen looking at its city (lookAtCityBuilding).
		float lookAtJumpDistance = -1;
		float lookAtBattleDirX = 0;
		bool releaseCamera = false;
		void releaseLockedCamera() override { releaseCamera = true; }
		// The whole game replaced in place while it is played (GameSession::heal): what is open and
		// selected stays, but for units and cities that are no longer there; all is drawn anew.
		void beforeReplaced();
		void afterReplaced();
		// A referee who watches (Utility::Hosts): the game carries out a player's order as if that player were at the screen, and what
		// it does to the screen for them is taken back here.
		struct Aside
		{
			int lookAtX, lookAtY, endTurnCounter, cycleSelectionCounter;
			float lookAtPointX, lookAtPointY, lookAtJumpDistance;
			bool lookAtBattleZoom, releaseCamera, endTurnMessage, forcePopup, hasMovedUnit, combatFocus, cityScreen;
			InterfaceModeTypes mode;
			InterfaceVisibility show;
			std::vector<IDInfo> cities;
			bool heldFight;
		};
		Aside aside();
		void takeBack(const Aside& before);
		PlayerTypes watched = NO_PLAYER; // (whose messages the referee is shown)
		std::atomic<bool> refereeMenu = false, refereeStops = false; // (asked for: the referee's window, python/oc4watch.py; to host no more)
		bool isSelected(const CvUnit* pUnit) const { return selected(pUnit); }
		void lookAtCityOffset(int iCity) override;
		// The scripts' CyInterface.lookAtCityBuilding (CvWonderMovieScreen, before a wonder's,
		// religion's or project's movie): the camera jumps close to the city, which shows to the
		// left of the movie's window.
		void lookAtCityBuilding(int iCity);

		// Actions as the original's interface asks the game about them (its action buttons and
		// hotkeys run CvGame::handleAction), and the interface mode that waits for a plot (go
		// to, air strike, ...: the host takes the click).
		bool canHandleAction(int iAction, CvPlot* pPlot, bool bTestVisible) override;
		bool canDoInterfaceMode(InterfaceModeTypes eInterfaceMode, CvSelectionGroup* pSelectionGroup) override;
		// (the action buttons again: the main interface shows none in a mode that picks a plot, Route To, Go To, ...)
		void setInterfaceMode(InterfaceModeTypes eNewValue) override
		{
			if (std::exchange(m_interfaceMode, eNewValue) != eNewValue)
				m_dirty[SelectionButtons_DIRTY_BIT] = true;
		}
		InterfaceModeTypes getInterfaceMode() override { return m_interfaceMode; }
		// The selection changed (a unit selected, even the same one again, one let go, the list
		// cleared, a city selected): out of the interface mode, as the original's Go To, Route To,
		// Ping, ... end when W selects the next unit or the unit bar another.
		void leaveInterfaceMode()
		{
			if (m_interfaceMode != INTERFACEMODE_SELECTION)
				setInterfaceMode(INTERFACEMODE_SELECTION);
		}

		// Popups as the original's interface runs them: the DLL queues them (addPopup, or the
		// player's own list the host pulls with CvPlayer::popFrontPopup); the next one is launched
		// through CvDLLButtonPopup::launchButtonPopup, which fills it with the popup* calls below
		// (the CvPopup it is given is a Popup); the player's answer goes back through the clicked
		// button's widget (CvDLLWidgetData::executeAction: what to build, what to research) and
		// CvDLLButtonPopup::OnOkClicked. While one is up, OnFocus may cancel it (the city has
		// chosen meanwhile). The scripts' own popups (CyPopup) come filled, without a CvPopupInfo:
		// their answer goes to onPythonAnswer.
		struct Popup
		{
			struct Item
			{
				enum class Kind : uint8_t // (in the window's order)
				{
					Text, Button, Radio, Check, Separator, Image, Edit
				};
				enum class Control : uint8_t // what a radio item is one of
				{
					RadioButtons, PullDown, ListBox
				};
				Kind kind = Kind::Text;
				std::wstring text, help; // (an edit box: its text)
				std::string icon;     // button art: a DDS, or ",<file>,<atlas>,<column>,<row>"
				int id = -1;          // the button's id; the radio button's or checkbox's index; a pulldown entry's id
				int group = 0;        // radio buttons, checkboxes, edit boxes, pulldowns, list boxes
				Control control = Control::RadioButtons;
				CvWidgetDataStruct widget{ -1, -1, false, WIDGET_GENERAL };
				bool checked = false; // checkbox; the radio item chosen
				int width = 0, height = 0; // a picture (popupAddDDS): the size it is asked at
				unsigned int flags = 0;    // a button: its text's DLL_FONT_* (the game menu's are centred)
				int spinStep = 0, spinMin = 0, spinMax = 0; // an edit box that is a spin box (CyPopup.createSpinBox): its step, bounds
			};
			CvPopupInfo* info = nullptr; // owned (deleted through its virtual destructor, in the DLL)
			int python = -1;             // a script's popup: its number there
			PlayerTypes player = NO_PLAYER;
			std::wstring header;
			std::vector<Item> items;
			bool launched = false, okButton = false, cancelled = false;
			std::string style; // popupSetStyle's: "Window_NoTitleBar_Style" for the game menu
			uint64_t serial = 0; // tells one popup from the next
		};
		// The answer to a script's popup: the button clicked (0 for OK), per pulldown, list box
		// and set of radio buttons the id chosen, per group of checkboxes the bits ticked, per edit
		// box its text.
		struct PopupAnswer
		{
			int button = 0;
			std::map<std::pair<Popup::Item::Control, int>, int> chosen;
			std::map<int, int> checked;
			std::map<int, std::wstring> edits;
		};
		std::function<void(const Popup&, const PopupAnswer&)> onPythonAnswer;
		// Whether a script's screen is up (an advisor, a wonder's movie): the next of the DLL's
		// screens to show (BUTTONPOPUP_PYTHON_SCREEN) waits for it to close.
		std::function<bool()> screenUp;
		// A script's popup, filled: shown when its turn comes (first when it is to be shown at once).
		void queuePopup(Popup popup, bool front);
		void addPopup(CvPopupInfo* pInfo, PlayerTypes ePlayer, bool bImmediate, bool bFront) override;
		void getDisplayedButtonPopups(CvPopupQueue& infos) override;
		void clearQueuedPopups() override;
		bool isPopupUp() override { return m_popup != nullptr; }
		void popupSetStyle(CvPopup* pPopup, const char* styleId) override
		{
			if (pPopup && styleId)
				popupOf(pPopup)->style = styleId;
		}
		bool isPopupQueued() override;
		bool isDiploOrPopupWaiting() override { return isPopupUp() || isPopupQueued() || (diplomacyWaiting && diplomacyWaiting()); }
		// A talk is up or waits (the host's diplomacy).
		std::function<bool()> diplomacyWaiting;
		// The player retires or opens the WorldBuilder from the game's menu: the AI that played for them (Watch.h) stops first.
		std::function<void()> beforeRetire;
		std::function<void(CvDiploParameters*, PlayerTypes)> diplomacyAsked; // (a talk the player asked for)
		// The player's contact with a leader (CvPlayer::contact): the talk waits in the player's
		// queue for the screen, as the AI's do.
		void setDiploQueue(CvDiploParameters* pDiploParams, PlayerTypes ePlayer) override;
		void popupSetHeaderString(CvPopup* pPopup, CvWString szText, uint uiFlags) override;
		void popupSetBodyString(CvPopup* pPopup, CvWString szText, uint uiFlags, char* szName, CvWString szHelpText) override;
		void popupLaunch(CvPopup* pPopup, bool bCreateOkButton, PopupStates bState, int iNumPixelScroll) override;
		void popupAddDDS(CvPopup* pPopup, const char* szIconFilename, int iWidth, int iHeight, CvWString szHelpText) override;
		void popupAddSeparator(CvPopup* pPopup, int iSpace) override;
		void popupCreateEditBox(CvPopup* pPopup, CvWString szDefaultString, WidgetTypes eWidgetType, CvWString szHelpText, int iGroup,
			PopupControlLayout ctrlLayout, unsigned int preferredCharWidth, unsigned int maxCharCount) override;
		void popupAddGenericButton(CvPopup* pPopup, CvWString szText, const char* szIcon, int iButtonId, WidgetTypes eWidgetType, int iData1, int iData2,
			bool bOption, PopupControlLayout ctrlLayout, unsigned int textJustifcation) override;
		void popupCreateRadioButtons(CvPopup* pPopup, int iNumButtons, int iGroup, WidgetTypes eWidgetType, PopupControlLayout ctrlLayout) override;
		void popupSetRadioButtonText(CvPopup* pPopup, int iRadioButtonID, CvWString szText, int iGroup, CvWString szHelpText) override;
		void popupCreateCheckBoxes(CvPopup* pPopup, int iNumBoxes, int iGroup, WidgetTypes eWidgetType, PopupControlLayout ctrlLayout) override;
		void popupSetCheckBoxText(CvPopup* pPopup, int iCheckBoxID, CvWString szText, int iGroup, CvWString szHelpText) override;
		void popupSetCheckBoxState(CvPopup* pPopup, int iCheckBoxID, bool bChecked, int iGroup) override;
		void popupSetAsCancelled(CvPopup* pPopup) override;
		bool popupIsDying(CvPopup* pPopup) override;

		// The host's side: take the active player's popups, show the next one; the one up.
		void updatePopups(PlayerTypes active);
		const Popup* shownPopup() const { return m_popup.get(); }
		// The player chose: a button (index into items), or OK (-1), with the radio buttons and
		// checkboxes as they are set (the items chosen, the items ticked) and the edit boxes'
		// texts (item, text).
		void answerPopup(int item, const std::vector<int>& radioItems, const std::vector<int>& checkedItems,
			const std::vector<std::pair<int, std::wstring>>& edits = {});
		// Esc: closed without an answer.
		void dismissPopup();

		// The plot list (the units on the selection's plot, as the main interface lists them):
		// its rows fill from the bottom (on the city screen only its last is used), so its first
		// unit is on the button after the offset; its units are those the active team sees, in
		// the plot's order. The main interface says how many buttons a row has.
		int getPlotListColumn() override { return 0; }
		int getPlotListOffset() override;
		CvUnit* getInterfacePlotUnit(const CvPlot* pPlot, int iIndex) override;
		std::function<int()> plotListButtonsPerRow;

		// Screens and widgets
		static constexpr int kDirtyBits = Advanced_Start_DIRTY_BIT + 1; // (the count is the DLL's own)
		// What the Python interface redraws: the DLL sets the bits, CvMainInterface.redraw reads
		// and clears them; selections set theirs as the original's interface does.
		bool isDirty(InterfaceDirtyBits eDirtyItem) override { return eDirtyItem >= 0 && eDirtyItem < kDirtyBits && m_dirty[eDirtyItem]; }
		void setDirty(InterfaceDirtyBits eDirtyItem, bool bNewValue) override
		{
			if (eDirtyItem >= 0 && eDirtyItem < kDirtyBits)
				m_dirty[eDirtyItem] = bNewValue;
		}
		void makeInterfaceDirty() override { m_dirty.set(); }
		// Which part of the city screen's production buttons comes first: units, buildings or wonders,
		// by its three tabs or by the last thing ordered (the DLL's CvDLLWidgetData sets it). It stays
		// from city to city, and setting it redraws the buttons (both seen in Wine).
		void setCityTabSelectionRow(CityTabTypes eTabType) override
		{
			m_cityTab = eTabType;
			m_dirty[SelectionButtons_DIRTY_BIT] = true;
		}
		int cityTab() const { return m_cityTab; }
		bool anyDirty() const { return m_dirty.any(); }
		InterfaceVisibility getShowInterface() override { return m_show; }
		void setShowInterface(InterfaceVisibility eInterfaceVisibility) { m_show = eInterfaceVisibility; } // (CyInterface only)
		void toggleInterface(InterfaceVisibility eHidden); // Ctrl+I, Alt+I: so much hidden, or shown again

		// The WorldBuilder (CONTROL_WORLD_BUILDER, the scripts' setWorldBuilder): its screen up
		// (CvScreensInterface.showWorldBuilderScreen), the main interface away, the game still.
		// The mouse as its screen asks for it: the plot under it (the game core's coordinates,
		// -1 none), its buttons, whether it is over the map rather than a widget.
		void setWorldBuilder(bool bTurnOn) override;
		// The game menu's Your Details and Game Details (CONTROL_DETAILS, CONTROL_ADMIN_DETAILS):
		// the game core's popups for them, BUTTONPOPUP_DETAILS (with the password alone when
		// asked) and BUTTONPOPUP_ADMIN.
		void showDetails(bool bPasswordOnly) override;
		void showAdminDetails() override;
		bool worldBuilder() const { return m_worldBuilder; }
		int mouseX = -1, mouseY = -1;
		bool mouseLeft = false, mouseRight = false, mouseOverMap = false;
		CvPlot* getMouseOverPlot() override;
		bool updateCursorType() override { return false; }
		bool isFocusedWidget() override { return false; }
		// The main interface has lost the focus to a screen: the city screen, or a script's screen
		// of its own (an advisor, the Civilopedia, a wonder's movie; screenFocus, set by the host
		// each frame). The game core then holds back the map's controls (CvGame::canDoControl: the
		// unit cycles, the camera, quick save and load, the globe, ending the turn), as its own
		// note in CvDLLWidgetData::doUnitModel says ("if a screen is up"). The city screen counts:
		// CvMainInterface.py asks "not isFocused() or isCityScreenUp()" for its own keys there,
		// and in the original W (Cycle Units, Alt) does nothing on the city screen (seen in Wine).
		// Popups and the diplomacy screen are not counted (the core asks isDiploOrPopupWaiting
		// for them).
		bool isFocused() override { return screenFocus || isCityScreenUp(); }
		bool screenFocus = false;
		bool isDebugMenuCreated() const override { return false; } // (the options screen asks; there is no debug menu)
		// The scores by the minimap (CONTROL_SCORES), shown as the player's profile has them.
		std::atomic<bool> scores = true;
		bool isScoresVisible() override { return scores; }
		void toggleScoresVisible() override
		{
			scores = !scores;
			setDirty(Score_DIRTY_BIT, true);
		}
		// A battle the active player's unit fights (or one it is attacked in) has the camera's focus:
		// CvUnit::setCombatUnit tells it so, and only then the game core looks at the battle
		// (CvInterface::lookAt with CAMERALOOKAT_BATTLE(_ZOOM_IN)) and lets go of it at the end
		// (releaseLockedCamera).
		bool isCombatFocus() override { return m_combatFocus; }
		void setCombatFocus(bool bNewValue) override;
		// The active player's unit that attacked last (it had the focus: quick combat too), once.
		std::optional<IDInfo> takeFocusAttacker() { return std::exchange(m_focusAttacker, std::nullopt); }
		// The tech splash (the scripts' CvTechSplashScreen, with the tech's quote): only with the
		// game's screens up (Screens::start); without them the game core plays the short sound instead.
		bool techSplash = false;
		bool screenPopupQueued() const;
		bool noTechSplash() override { return !techSplash || noTechSplashOption; }
		// CivilizationIV.ini's NoTechSplash and NoEventMessages (the options' OpenCiv4 tab): no tech
		// splash; the messages not shown on the screen (still in the turn log, their sound played).
		bool noTechSplashOption = false, noEventMessages = false;
		// Advanced Start's buying screen (CvGame::update turns it on for a player with points): the
		// WorldBuilder's screen, but the player's own map and interface, and the game goes on, so that what is
		// bought is carried out.
		bool isInAdvancedStart() const override { return m_advancedStart; }
		void setInAdvancedStart(bool bAdvancedStart) override;
		CvPlot* getLookAtPlot() override;
		CvPlot* getGotoPlot() override { return m_gotoPlot; }
		// Where the right button held would send the selection (the game core's plot help then gives the odds of an attack there).
		// (the action buttons again: the main interface's recommend what to do there, CvUnit::isActionRecommended)
		void setGotoPlot(CvPlot* plot)
		{
			if (std::exchange(m_gotoPlot, plot) != plot)
				m_dirty[SelectionButtons_DIRTY_BIT] = true;
		}

		// The end of the player's turn as CvGame::updateTestEndTurn works it out with the
		// interface: when no unit waits for orders, it raises the "press Enter" message or, after
		// a few calls, ends the turn itself; the cycle counter holds back selecting the next unit
		// while one is still moving.
		bool isEndTurnMessage() override { return m_endTurnMessage; }
		void setEndTurnMessage(bool bNewValue) override { m_endTurnMessage = bNewValue; }
		bool isHasMovedUnit() override { return m_hasMovedUnit; }
		void setHasMovedUnit(bool bNewValue) override { m_hasMovedUnit = bNewValue; }
		bool isForcePopup() override { return m_forcePopup; }
		void setForcePopup(bool bNewValue) override { m_forcePopup = bNewValue; }
		int getEndTurnCounter() override { return m_endTurnCounter; }
		void setEndTurnCounter(int iNewValue) override { m_endTurnCounter = iNewValue; }
		void changeEndTurnCounter(int iChange) override { m_endTurnCounter += iChange; }
		int getCycleSelectionCounter() override { return m_cycleSelectionCounter; }
		void setCycleSelectionCounter(int iNewValue) override { m_cycleSelectionCounter = iNewValue; }
		void changeCycleSelectionCounter(int iChange) override { m_cycleSelectionCounter += iChange; }

		// Game font character of a FontSymbols value: the DLL places them after its own glyphs
		// when the font is assigned (CvGameTextMgr::assignFontIds tells them with setSymbolID,
		// see GameFont.h). Before that, consecutive codes from the font's first one, which keep
		// scripts that compute symbols from others (BUG's FontUtil: "ss casing" is HAPPY - 25)
		// working. Text only.
		static inline std::vector<int> s_symbols;
		static int symbolID(int iSymbol)
		{
			return iSymbol >= 0 && size_t(iSymbol) < s_symbols.size() && s_symbols[size_t(iSymbol)] ? s_symbols[size_t(iSymbol)] : 8483 + iSymbol;
		}
		int getSymbolID(int iSymbol) override { return symbolID(iSymbol); }

		// The minimap's bare map for the replay a save keeps (CvReplayInfo copies
		// MINIMAP_RENDER_SIZE² / 2 bytes of it): the terrain at MINIMAP_RENDER_SIZE pixels square,
		// north up, as DXT1 blocks. Owners are not in it: the replay screen colours them over it.
		// The window gives each terrain's colour (BGRA8, by terrain type); without one, grey land
		// and blue water.
		unsigned char* getMinimapBaseTexture() const override;

		// Sounds: the DLL's (by tag or script id, at a point of the map or not) and those of
		// its messages to the active player. Where a point is on the map, in plot units; false
		// for a plot the active team does not see (nothing to hear there).
		Sounds* sounds = nullptr;
		// A unit of the active player's sound when picked, or (order) sent somewhere.
		void unitSound(const CvUnit* pUnit, bool order);
		static bool soundPlace(const NiPoint3& point, std::optional<Sounds::Place>& place);
		void playGeneralSound(LPCTSTR pszSound, NiPoint3 vPos) override;
		void playGeneralSound(int iSoundId, int iSoundType, NiPoint3 vPos) override;
		void addMessage(PlayerTypes ePlayer, bool bForce, int iLength, CvWString szString, LPCTSTR pszSound, InterfaceMessageTypes eType,
			LPCSTR pszIcon, ColorTypes eFlashColor, int iFlashX, int iFlashY, bool bShowOffScreenArrows, bool bShowOnScreenArrows) override;
		void addCombatMessage(PlayerTypes ePlayer, CvWString szString) override;
		// The game menu's way out to the main menu (a save to load there, or none): for whoever
		// plays the game to do.
		std::function<void(const std::string& load)> onExitToMainMenu;
		// A button of ours in the game's menu, before its last one: what it says ("" none), and what it does.
		std::function<std::wstring()> menuExtra;
		std::function<void()> onMenuExtra;
		std::function<std::wstring()> menuExtra2; // (and one more, before it)
		std::function<void()> onMenuExtra2;
		void exitingToMainMenu(const char* szLoadFile) override
		{
			if (Told::looking())
				return;
			m_exiting = true;
			if (onExitToMainMenu)
				onExitToMainMenu(szLoadFile ? szLoadFile : "");
		}
		bool isExitingToMainMenu() override { return m_exiting; }
		// The game is over and the program goes on (the main menu, another game in the same
		// window): what this interface held of it goes (selection, popups, messages, the city
		// screen, the camera's requests); the player's choices of display stay, as the original's.
		void endGame();
		// The turn log (Ctrl+Tab): the game core asks for it to come and go, to be shown, or
		// says it changed; the screens see to it (python/oc4turnlog.py). Any thread.
		void toggleTurnLog() override { turnLogRequest.store(TurnLog::Toggle); }
		void showTurnLog(ChatTargetTypes eTarget) override
		{
			turnLogTarget.store(int(eTarget));
			turnLogRequest.store(TurnLog::Show);
		}
		// A chat line from a player, as the original's Chat Log box sends it: into each recipient's
		// messages (MESSAGE_TYPE_CHAT, its sender and target in the message's own fields) and on the
		// active player's screen as "[sender to target]:  text".
		void chat(PlayerTypes from, ChatTargetTypes target, const CvWString& text);
		void dirtyTurnLog(PlayerTypes ePlayer) override
		{
			if (ePlayer == GC.getGame().getActivePlayer() && turnLogRequest.load() == TurnLog::None)
				turnLogRequest.store(TurnLog::Refresh);
		}
		// The plots' yields (Ctrl+Y) and the bare map (Ctrl+B), as the game's controls switch them.
		std::atomic<bool> showYields = false, bareMap = false;
		std::atomic<bool> foundYields = false; // (a unit that can found a city is selected: the map shows the yields too)
		bool isShowYields() override { return showYields; }
		void toggleYieldVisibleMode() override { showYields = !showYields; }
		bool isBareMapMode() override { return bareMap; }
		void toggleBareMapMode() override { bareMap = !bareMap; }
		enum class TurnLog
		{
			None, Toggle, Show, Refresh
		};
		std::atomic<TurnLog> turnLogRequest = TurnLog::None;
		std::atomic<int> turnLogTarget = -1; // (the chat target showTurnLog asked for, NO_CHATTARGET none: the Chat Log tab with it)
		void addQuestMessage(PlayerTypes ePlayer, CvWString szString, int iQuestId) override;
		void showMessage(CvTalkingHeadMessage& msg) override;
		void clearEventMessages() override;
		// The messages on the screen now (the active player's, as the original shows them at the
		// top for their length in seconds, the newest six), newest first, each in its colour (the
		// message's flash colour; white if it has none). Any thread.
		struct ShownMessage
		{
			std::wstring text;
			NiColorA color{ 1, 1, 1, 1 };
		};
		std::vector<ShownMessage> shownMessages() const;
		// The places of the messages up that have one (addMessage's plot, button and arrow flags;
		// the game core's coordinates), shown on the map for as long as their line. Any thread.
		struct MessagePlace
		{
			std::string icon;
			NiColorA color{ 1, 1, 1, 1 };
			int x = -1, y = -1;
			bool offScreen = false, onScreen = false;
			bool coloured = false; // (the message had a colour: one without is not shown)
		};
		std::vector<MessagePlace> messagePlaces() const;
		std::vector<uint32_t> minimapTerrainColors;

	private:
		void show(const std::wstring& text, int seconds, ColorTypes color, MessagePlace place, bool force = true, const std::string& sound = {});
		void show(const std::wstring& text, int seconds, ColorTypes color = NO_COLOR) { show(text, seconds, color, MessagePlace()); }
		bool m_exiting = false;
		struct Shown
		{
			std::wstring text;
			NiColorA color{ 1, 1, 1, 1 };
			std::chrono::steady_clock::time_point until;
		};
		mutable std::mutex m_shownMutex;
		mutable std::deque<Shown> m_shown;
		struct ShownPlace
		{
			MessagePlace place;
			std::chrono::steady_clock::time_point until;
		};
		mutable std::deque<ShownPlace> m_places;
		void showPlace(MessagePlace place, std::chrono::steady_clock::time_point until) const; // (m_shownMutex held)
		struct Waiting
		{
			std::wstring text;
			NiColorA color{ 1, 1, 1, 1 };
			MessagePlace place;
			int seconds = 0;
			std::string sound;
			bool forScreen = false; // (a screen's popup was queued: waits for that screen to come and go)
			std::chrono::steady_clock::time_point since;
		};
		mutable std::deque<Waiting> m_waiting;
		mutable std::deque<Waiting> m_forcedForFight; // (forced lines while the camera travels to a quick fight)
		void showLine(Waiting message, std::chrono::steady_clock::time_point now) const; // (m_shownMutex held)
		void passMessageTime() const; // (m_shownMutex held)
		std::chrono::milliseconds m_stagger{ 3300 }; // (between two that wait)
		mutable std::chrono::steady_clock::time_point m_lastLine{}; // (when the last line was shown)
		mutable std::chrono::steady_clock::time_point m_messageTime = std::chrono::steady_clock::now(); // (passMessageTime's last)
		static constexpr size_t kShownLines = 6; // (the original's box holds six)
		mutable std::vector<unsigned char> m_minimapBase;
		bool selected(const CvUnit* pUnit) const;

		CLinkList<IDInfo> m_selection;
		// The selected units as one group, when they are not the head unit's own group (made on
		// first use; shared_ptr since CvSelectionGroup is only declared here).
		std::shared_ptr<CvSelectionGroup> m_selectionGroup;
		CvPlot* m_gotoPlot = nullptr;
		CvUnit* m_lastSelected = nullptr;
		bool m_endTurnMessage = false, m_hasMovedUnit = false, m_forcePopup = false;
		int m_endTurnCounter = 0, m_cycleSelectionCounter = 0;
		bool m_combatFocus = false;
		std::optional<IDInfo> m_focusAttacker;
		// A fight given the focus and told (noteQuickFight), until its focus is taken back.
		bool m_heldFight = false;
		void noteQuickFight();
	public:
		// (Entities::AddMission: a battle shown, so the fight told was not a quick one)
		void fightShownAsBattle();
	private:
		std::optional<IDInfo> m_lastSelectedId; // (while the game is replaced under the interface)

		Popup* popupOf(CvPopup* pPopup) { return reinterpret_cast<Popup*>(pPopup); }
		void closePopup();
		struct Queued
		{
			CvPopupInfo* info;
			PlayerTypes player;
			std::unique_ptr<Popup> ready; // a script's, filled
			bool added = false; // by addPopup, not from a save's queue
		};
		std::deque<Queued> m_queued;
		std::unique_ptr<Popup> m_popup;
		uint64_t m_popupSerial = 0;
		bool m_quietFocus = false; // re-checking the popup up: no camera moves
		InterfaceModeTypes m_interfaceMode = INTERFACEMODE_SELECTION;
		std::bitset<kDirtyBits> m_dirty;
		int m_cityTab = 0;
		InterfaceVisibility m_show = INTERFACE_SHOW;
		bool m_worldBuilder = false;
		bool m_advancedStart = false;
		InterfaceVisibility m_showBeforeWorldBuilder = INTERFACE_SHOW;
		bool m_debugForWorldBuilder = false; // (debug mode turned on for the WorldBuilder: off again on the way out)
		CLinkList<IDInfo> m_cities;
		std::vector<IDInfo> m_citiesShown; // (asked for production when the city screen closes, if idle)
		bool m_cityScreen = false;
		void selectionChanged(); // (the dirty bits a new selection sets)
		void cityScreenChanged(bool wasUp); // (what the main interface hides in the city screen is redrawn)
	};

	// CvDLLEntityIFaceBase for units: the DLL asks a unit's entity whether the unit is selected
	// (CvDLLEntity::IsSelected), and that is how it moves on to the next unit when one is done.
	// A unit's entity is the unit itself; nothing is drawn through it.
	class Entities : public stubs::EntityIFace
	{
	public:
		explicit Entities(const Interface& selection) : m_selection(selection) {}
		void createUnitEntity(CvUnit* pUnit) override;
		void destroyEntity(CvEntity*& pEntity, bool) override;
		bool IsSelected(const CvEntity* pEntity) const override;
		// The plots a unit walked through, as the original engine is told them: the DLL moves a
		// unit plot by plot (CvUnit::setXY, which tells its entity each new plot: updateEnemyGlow
		// here, QueueMove with graphics up) and ends the order's moves with ExecuteMove. A whole
		// Go To this turn happens in one game update, so the snapshots alone see only its end.
		struct Movement
		{
			IDInfo unit;
			std::vector<std::pair<int, int>> plots; // those since it was last shown, in order
			float seconds = 0; // how long the original takes to walk them (0: not told)
		};
		void updateEnemyGlow(CvUnitEntity* pEntity) override;
		void ExecuteMove(CvUnitEntity* pEntity, float fTimeToExecute, bool bCombat) override;
		// (taken: the plots of the unit's walk the snapshot has not shown yet; x, y where it is)
		static std::optional<Movement> movement(const IDInfo& unit, int x, int y);
		// The mission a unit's entity is told it does (fortify, sleep, ..., idle): how the
		// original engine knows which animation the unit plays.
		void NotifyEntity(CvUnitEntity* pEntity, MissionTypes eMission) override;
		// The siege tower an attacker on a city with walls shows while it fights (CvUnit::setCombatUnit);
		// planBattle gives a battle with one longer.
		void SetSiegeTower(CvUnitEntity* pEntity, bool show) override;
		bool GetSiegeTower(CvUnitEntity* pEntity) override;
		static bool siegeTower(const CvUnit& unit); // (any thread)
		// The era a unit's entity was made in. The original engine makes a unit's figures when its
		// entity is made (the unit's constructor, so also every unit of a loaded game; and
		// CvUnit::reloadEntity, when a general joins the unit) with its owner's era's art. When the
		// era changes (CvPlayer::setCurrentEra tells each of the player's units' entities, with the
		// old era: updateGraphicEra), the unit's own figures change, but the general riding with it
		// keeps its figure until the entity is made again (seen in Wine:
		// testgames/shots/wine-unitera-led/). entityEra: that old era if the era changed since the
		// entity was made, else era (the owner's now). (any thread)
		void updateGraphicEra(CvUnitEntity* pEntity, EraTypes eOldEra) override;
		static int entityEra(const CvUnit& unit, int era);

		// Whether a unit rests (fortified, asleep, on sentry, healing): told so last and
		// still waiting; one never told (in a loaded game) when it is waiting.
		static bool resting(const CvUnit& unit);
		// The entity event of the mission a waiting unit was last told (CvMissionInfo's
		// EntityEventType: fortify, sleep, ...), which picks its formation; -1 none.
		static int restingEvent(const CvUnit& unit);

		// A battle the game shows (MISSION_BEGIN_COMBAT, a CvBattleDefinition: the DLL sends
		// one where the active player sees it): kept while it plays, for the window.
		void AddMission(const CvMissionDefinition* pDefinition) override;
		struct Battle
		{
			uint64_t serial = 0;
			IDInfo attacker, defender;
			bool hides[2]{}; // (whether each hides whose it is: a privateer)
			int attackerX = 0, attackerY = 0, defenderX = 0, defenderY = 0;
			struct Round
			{
				bool ranged = false;
				int killed[2]{}, alive[2]{};
			};
			std::vector<Round> rounds;
			int firstStrikes[2]{}; // attacker, defender: the first strikes it had (CvBattleDefinition; ranged units only)
			int slices = 0; // the game updates it lasts (CvUnit::planBattle's turns)
			int held = 0;   // slices it is shown on after them (a lone figure's death: see addBattle)
			int collateral = 0; // the other units on the defender's plot the attacker's collateral damage hit
			// A unit that cannot defend gives itself up (MISSION_SURRENDER: a worker or a settler alone,
			// captured or killed): no rounds; the attacker steps up, it surrenders and fades out.
			bool surrender = false;
			std::chrono::steady_clock::time_point start;
			bool shown = false; // (its clock started: when first taken for drawing)
		};
		static std::vector<Battle> battles(); // those still on (any thread); starts the clock of new ones

		// A settler that founded a city where the active player sees (MISSION_FOUND; the game
		// removes it right after): its figures, kept a few seconds to play their founding.
		struct Founding
		{
			int x = 0, y = 0, owner = -1, direction = 4;
			std::vector<const CvArtInfoUnit*> figures;
			std::chrono::steady_clock::time_point at;
		};
		static std::vector<Founding> foundings();
		// A unit's action the game shows (a mission's animation, AddMission: pillaging,
		// bombarding, a ranged or an air strike, ...): the mission, the plot it aims at, the
		// effect its entity event sets off there (CIV4EffectInfos type), since when, how long.
		struct Action
		{
			IDInfo unit;
			int mission = -1, targetX = -1, targetY = -1;
			std::string effect;
			float seconds = 1;
			std::chrono::steady_clock::time_point start;
		};
		static std::vector<Action> actions();
		// A hidden game (Told.h): all of these since the last time, on the referee, and a player's program shown theirs.
		struct Seen
		{
			std::vector<Movement> walks;
			std::vector<Battle> battles;
			std::vector<Action> actions;
			std::vector<Founding> foundings;
		};
		static Seen takeSeen();
		// The referee watches: what is shown is kept apart from what the players are still to be told.
		static void setApart(bool on);
		static bool apart();
		static void show(Seen seen);
		// While one is on the game is updated once a battle slice, as its animation goes:
		// true while it is not yet time for the next update (false: go, counted).
		static bool battleWait();
		// OpenCiv4's option Quick enemy moves (the main loop's): the others' walks in half the time.
		static void setQuickShownMoves(bool on);
		// OpenCiv4's options to look at quick fights (Utility::fightCameraAttack, fightCameraDefence;
		// the main loop's): mayHold false where nothing may wait (a game over the network, a referee
		// who hosts), so only the camera goes there.
		static void setFightCamera(bool attack, bool defence, bool mayHold);
		static bool fightCameraAttack();
		static bool fightCameraDefence();
		static bool fightMayHold();
		// While quick fights are being shown (the main loop's FightShow, from a fight's beginning to
		// its result's half second): the next unit and the camera on an attacker wait (fightHeld), and
		// the game core's updates too (battleWait) where they may (fightMayHold).
		static void setFightShowing(bool on);
		static bool fightHeld();
		// ... and while the camera is still on its way to one: the messages waiting (the fight's own,
		// "... has defeated ...", and its sound) are shown with the fight's result, not before.
		static void setFightTravelling(bool on);
		static bool fightTravelling();
		// How many missions (battles, surrenders) were shown so far: a fight with none shown is a quick one.
		static unsigned shownMissions();
		// The game is over: the walks, battles, actions and foundings it was showing go.
		static void endGame();

	private:
		const Interface& m_selection;
		static std::unordered_map<const void*, MissionTypes> s_missions;
	};
}
