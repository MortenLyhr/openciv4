#pragma once

// The game's Python screens as the original engine runs them: the main interface comes up
// when a game starts (CvScreensInterface.showMainInterface), is updated every frame and
// redrawn when the DLL marks parts of it dirty (forceScreenUpdate / forceScreenRedraw);
// what the screens' widgets draw (python/oc4screens.py keeps them) goes to the window, and
// the input comes back: a click runs the widget's action in the DLL
// (CvDLLWidgetData::executeAction, as the original's widgets) and reaches the script
// (CvScreensInterface.handleInput); the help for the widget under the mouse is the DLL's
// (CvDLLWidgetData::parseHelp) or the script's.

#include "GameSession.h"
#include "render/MapWindow.h"

#include <array>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <map>
#include <memory>
#include <optional>
#include <functional>
#include <string>
#include <utility>
#include <vector>

class CvPlot;

class CyReplayInfo;

namespace oc4::host
{
	class Utility;

	// A graph widget's layers drawn (the replay's score), kept until they change.
	struct GraphPicture
	{
		int version = 0, width = 0, height = 0;
		std::shared_ptr<const std::vector<uint8_t>> pixels;
	};

	// A plot of the window in the game core's coordinates and back: the same but for a mod's
	// viewport (AND2's), which only its scripts' CyMap translates (getMapXFromViewportX, ...).
	bool plotsTranslated(); // (a mod's map has viewports: else both are as given)
	std::pair<int, int> gameCorePlot(std::pair<int, int> window);
	std::pair<int, int> windowPlot(std::pair<int, int> gameCore);
	// An effect's art (CvEffectInfo: its NIF and scale), through the scripts' view of the infos
	// (the mod's layout of them is its own). Cached; an unknown one: no path.
	// An effect's art: its NIF, its scale and its update rate (CIV4EffectInfos.xml: fUpdateRate,
	// how much faster than its NIF's own time it plays; EFFECT_CREATION_BIG_FAST is
	// fx_creation_bright.nif at 6.6).
	struct EffectArt
	{
		std::string path;
		float scale = 1, rate = 1;
	};
	EffectArt effectArt(int effect);
	// The cities with a building that is an area border obstacle (the Great Wall), their plots
	// in the game core's coordinates: through the scripts (the infos' layout is the mod's).
	std::vector<std::pair<int, int>> greatWallCities();

	// The oc4host functions CyInterface (oc4screens.py) is built on; before the scripts load.
	void registerScreenFunctions(Utility& utility);
	// The minimap's toggles the player's profile keeps: the plot grid, the bare map, the yields,
	// the scores (CyUserProfile's getGrid, getMap, getYields, getScores).
	std::array<bool, 4> mapToggles(Utility& utility);

	// Which soundscape (an index of the soundscape table; -1: none) each terrain, feature and
	// improvement type has, and each era's cities by size (small, medium, large): the types
	// by the scripts' infos, their soundscapes from the XML (the DLL keeps them unexported).
	// While the game is idle.
	struct SoundscapePlaces
	{
		std::vector<int> terrain, feature, improvement;
		std::vector<std::vector<int>> city;
		std::vector<std::vector<int>> leaderPeaceMusic; // [leader][era]: a 2D script, -1: none
	};
	SoundscapePlaces soundscapePlaces(Utility& utility);

	// What the main menu (python/oc4menu.py) was left with.
	struct MenuChoice
	{
		enum class Kind
		{
			NewGame, Load, Join, Mod, Relay, Exit
		};
		Kind kind = Kind::Exit;
		NewGameSettings game;
		std::filesystem::path save;
		int host = 0;     // a multiplayer game hosted for this many humans (port 2056), 0 none
		std::string join; // ... or the one at this address joined (Relay: a server's game, "ws://... key")
		bool tailscale = false; // ... hosted for friends on Tailscale
		int turnTimer = -1; // ... the turns' time limit (of CIV4TurnTimerInfo.xml; -1 none)
		int awayMinutes = 5, awayVotes = 50; // ... how long it awaits a player who drops out, the votes that end it (percent)
		std::string mod;  // ... or this mod played instead ("Mods\Name\" as saves have it; empty: none)
		std::string menuPage; // ... its menu opened on this page (empty: the first)
		std::vector<std::string> addOns; // ... the new game with these add-ons of BUG, "<name>=<level>" (the browser version: tools/wasm/start.js)
	};

	class Screens
	{
	public:
		explicit Screens(Utility& utility) : m_utility(utility) {}

		// How wide a text is in the window (CyInterface.determineWidth answers with it).
		static void setTextWidth(std::function<int(const std::string& markup, int font)> width);
		// How high a text is when it wraps at a width, in a widget's font (FontTypes).
		// The game is over: its screens close (the main interface too) and forget their widgets.
		static void endGame();
		static void setTextHeight(std::function<int(const std::string& markup, int width, int font)> height);
		// How much lower than its place a panel of a style is drawn when it has no title.
		static void setPanelLayout(std::function<std::array<float, 6>(const std::string& style)> layout);
		static void setTableRow(std::function<std::array<float, 8>(const std::string& style)> row);
		// The main interface up; false if the scripts failed (the host keeps its own then).
		bool start(int width, int height);
		bool active() const { return m_active; }
		// The temporary main menu instead (the original's is the engine's own, no script's):
		// a title, the map scripts to choose from and the folders with saved games (each with a
		// label). Its choice, once made, from takeMenuChoice; closeMenu takes it down.
		// The opening menu's music the options chose (its 2D sound script: AS2D_OPENING_MENU...).
		std::string menuSoundtrack();
		bool startMenu(int width, int height, const std::string& title, const std::vector<std::string>& mapScripts,
			const std::vector<std::pair<std::filesystem::path, std::string>>& saveFolders, const std::vector<std::string>& mods,
			const std::string& message = {}, const std::string& page = {});
		std::optional<MenuChoice> takeMenuChoice();
		// A multiplayer game's dialog over the game (python/oc4net.py): "gone" (the host's: these
		// seats' players are gone; its choices "continue" and "quit"), "await" (another player's:
		// the same, without a choice), "hostlost" ("alone", "quit"), "hostquit" ("menu"),
		// "rehost". The choice clicked, "" none yet.
		void showNetDialog(const std::string& kind, const std::vector<int>& seats = {});
		void closeNetDialog();
		std::string takeNetChoice();
		// openciv4's own words for a line in the game about the server (oc4net.py's words), in the game's language, as UTF-8.
		std::string netWords(const std::string& which);
		// A multiplayer game's players, in the interface's corner (oc4net.py's players), four times a second: of each the
		// seat, the milliseconds to them and back (-1 not known), whether they host, whether their computer is waited
		// for, whether their turn goes on; who has paused the game (-1 nobody); the seconds left of the turn (-1 no limit).
		struct NetPlayers
		{
			std::vector<std::array<int, 5>> rows;
			int paused = -1, seconds = -1;
		};
		void setNetPlayers(NetPlayers players) { m_netPlayers = std::move(players); }
		// The menu's waiting page (startMenu with the page "wait"), a multiplayer game's room: the
		// host's ("host": the address to give, how many of the players are here) or a joining
		// player's ("join"). Its Cancel is the menu's Exit choice.
		void setWaiting(const std::string& role, const std::string& headline, const std::vector<std::string>& lines, const std::string& address,
			int here, int players);
		void closeMenu();
		// Every frame: the screens' update, their redraw when something is dirty, and what
		// they draw for the window when it changed.
		void frame(render::MapWindow& window, int width, int height);
		// The window's input on the screens' widgets.
		void input(render::MapWindow& window);
		// Esc: closes the screen on top that closes so (not the main interface); true if one did.
		bool escape();
		// The newest screen up that closes on Esc closes, stopping at a talk (none over it: false).
		bool closeTop();
		// A screen of its own is up that keeps the map's input (a new tech's splash, an advisor):
		// the map takes no clicks and the units no keys; Enter closes it, as Esc does.
		// The debug mode's windows, opened or closed (oc4debug): the Unit Debug Menu, or the Debug Menu.
		void debugWindow(bool unit);
		// Ctrl+Shift+X (oc4watch): asks for how many turns the AI plays for the player, or ends it.
		void watchKey();
		bool holdsInput();
		// ... one that new messages wait for too (all but the Event Log's window).
		bool holdsMessages();
		bool onlyTurnLog(); // the Event Log's window up, and no other screen of its own
		bool diploKey(unsigned key); // a key while a talk is up: the talk's (Enter, 1 to 9, Esc)
		// A left click on the widget so named (its part `part`, or the first), as from the
		// window (a scripted game); false if no such widget is shown.
		bool click(const std::string& name, int part = -1, bool shift = false, bool ctrl = false, bool alt = false);
		// The mouse on the widget so named, for its help (a scripted game); false if none is shown.
		bool hover(render::MapWindow& window, const std::string& name, int part = -1);
		// The mouse wheel at (x, y): scrolls the table, list or panel there; false if nothing
		// there scrolls.
		bool wheel(int x, int y, int delta);
		// A key (InputTypes) as the original engine gives it to the scripts first: the event
		// manager's kbdEvent, down and up, with the mouse and the plot under it (BUG's shortcuts
		// are there). True if they took it (it goes no further then).
		// A key down or up, heard by the script of the screen on top (its handleInput's
		// NOTIFY_CHARACTER), as the original's screens hear it; the main interface does not.
		void character(int key, bool down, bool shift, bool ctrl, bool alt);
		// Shift, Ctrl and Alt as they are held now: their own keys down and up for the same.
		void modifiers(bool shift, bool ctrl, bool alt);
		bool keyEvent(int key, bool shift, bool ctrl, bool alt, int mouseX, int mouseY, int plotX, int plotY);
		// The mouse onto another plot of the map: CvScreensInterface's mouseOverPlot for each screen
		// shown over the main interface, as the original engine tells them (BUG's dot map editor
		// draws the city it would place there).
		void mouseOverPlot();
		// A mouse button pressed (1 the left, 2 its double click, 3 the right; the event manager's
		// EventLButtonDown, EventLcButtonDblClick, EventRButtonDown), as the original engine reports it
		// to the scripts (CvDllPythonEvents::reportMouseEvent): with the plot under it (-1 for
		// none), whether the interface took it, the screens up and the modifier keys. True if the
		// scripts took it (it goes no further then).
		bool mouseEvent(int type, int mouseX, int mouseY, int plotX, int plotY, bool interfaceConsumed, bool shift, bool ctrl, bool alt);
		// The plot's menu (Shift and a left click on the map): the game core's items for the plot
		// (CvGame::startFlyoutMenu) at the mouse; false if it has none. A row clicked does it
		// (CvGame::applyFlyoutMenu); any other click or Esc closes it (hideFlyout: true if it was up).
		bool showFlyout(const CvPlot& plot, int mouseX, int mouseY);
		bool hideFlyout();

		bool menuUp(); // the main menu, a talk or a screen over the map: the arrows are its

	private:
		struct Item
		{
			int screen = -1;
			std::string name;
			std::string kind; // as the display list has it ("cell", "dropdown", "option", ...)
			int part = -1;
			int widget = -1, data1 = -1, data2 = -1;
			bool option = false;
			bool checkbox = false;
			bool enabled = true;
			std::string labelFor; // a check box's text (setLabelFor): the box a left click on it turns
			float x0 = 0, y0 = 0, x1 = 0, y1 = 0; // (where it is drawn: a tooltip goes beside it)
			std::string movie; // (a movie's file)
		};
		void rebuild(render::MapWindow& window);
		void screenMinimap(render::MapWindow& window);
		std::map<std::string, GraphPicture> m_graphs;
		void replayPicture(CyReplayInfo& replay, render::MapWindow::ScreenMinimap& s);
		std::shared_ptr<const std::vector<uint8_t>> m_replayPicture; // (the replay's shown last)
		const void* m_replayShown = nullptr;
		uint64_t m_replayPictures = 0;
		void click(const Item& item, bool right, bool shift, bool ctrl, bool alt);
		void moveOnOff(render::MapWindow& window); // NOTIFY_CURSOR_MOVE_ON/_OFF as the mouse goes onto a widget and off it
		// The script's handleInput for the item (a NotifyCode, its data).
		void scriptInput(const Item& item, int notify, int data, int column, bool right, bool shift, bool ctrl, bool alt, int id = -1);
		std::string help(const Item& item) const;

		Utility& m_utility;
		bool m_active = false;
		bool m_menu = false; // the main menu, not the game's screens
		bool m_menuCovered = false; // (one of the game's screens is up over it)
		int m_mainId = -1, m_failures = 0;
		std::optional<NetPlayers> m_netPlayers;
		int m_techChooserId = -1;
		std::string m_research; // the active player's research when the tech advisor was last told (empty: not up)
		long long m_version = -1;
		std::pair<int, int> m_laidOut{ -1, -1 }, m_seenSize{ -1, -1 }; // the size the screens were made for; the window's
		std::filesystem::path m_themeFile; // the art pack's fonts and colours the screens were made with
		bool themeChanged(); // since the last time asked; what was measured is then forgotten
		std::string m_updateShown; // the newer release the menu was last drawn with (Updates.h)
		std::chrono::steady_clock::time_point m_sizeChanged;
		std::vector<Item> m_items;
		int m_hovered = -1;
		std::array<bool, 3> m_modifiers{}; // Shift, Ctrl and Alt as the screens last heard them
		std::optional<Item> m_movedOn; // the widget the scripts were told the mouse is on
		std::pair<int, int> m_mouse{ -1, -1 }; // where the mouse was at the clicks taken
		bool m_held = false;                   // (and whether it was moved there with the button held)
		unsigned m_diploVersion = 0;           // the talk the diplomacy screen shows
		std::vector<std::pair<int, std::wstring>> m_talkAnswers; // the player's answers in it, last frame
		long long m_minimapVersion = 0;        // the screen minimap the window has
		std::chrono::steady_clock::time_point m_lastUpdate; // when the screens were last updated
		std::chrono::steady_clock::time_point m_nextMainUpdate; // when the main interface's next update is due
		bool m_diploActive = false;
	};
}
