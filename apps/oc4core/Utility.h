#pragma once

// CvDLLUtilityIFaceBase: the engine services the game DLL calls through gDLL.

#include "Audio.h"
#include "AutoSaves.h"
#include "Asked.h"
#include "Diplomacy.h"
#include "FAStar.h"
#include "GreatWall.h"
#include "Interface.h"
#include "OrderCheck.h"
#include "OrderRules.h"
#include "PythonHost.h"
#include "Text.h"
#include "Told.h"
#include "Watch.h"
#include "Xml.h"
#include "generated/IFaceStubs.h"

#include <mutex>
#include <vector>

#include "core/AssetResolver.h"
#include "render/EdgeScroll.h"

#include <filesystem>
#include <fstream>
#include <array>
#include <atomic>
#include <functional>
#include <mutex>
#include <map>
#include <string>

namespace oc4::host
{
	// The engine's heap as the game DLL sees it (mods route their operator new through it).
	class EngineMemory : public stubs::UtilityIFace
	{
	public:
		void delMem(void* p) override { std::free(p); }
		void* newMem(size_t size) override { return std::malloc(size); }
		void delMem(void* p, const char*, int) override { std::free(p); }
		void* newMem(size_t size, const char*, int) override { return std::malloc(size); }
		void delMemArray(void* p, const char*, int) override { std::free(p); }
		void* newMemArray(size_t size, const char*, int) override { return std::malloc(size); }
		void* reallocMem(void* a, unsigned int uiBytes, const char*, int) override { return std::realloc(a, uiBytes); }
		unsigned int memSize(void* a) override { return static_cast<unsigned int>(_msize(a)); }
	};

	// The game core's interface once the engine is gone: its static destructors still free
	// memory through it when the process exits (AND2's operator delete). Never destroyed.
	CvDLLUtilityIFaceBase& engineMemoryAfterShutdown();

	// The engine's landscape as the game core asks for it: the map's plots of PLOT_SIZE, the map's
	// middle at 0,0 (CvMap::plotXToPointX, AND2's viewports place their points by it), flat
	// ground.
	class Engine : public stubs::EngineIFace
	{
	public:
		void GetLandscapeDimensions(float& fWidth, float& fHeight) override;
		void GetLandscapeGameDimensions(float& fWidth, float& fHeight) override;
		float GetHeightmapZ(const NiPoint3&, bool) override { return 0; }
		// The game's autosave (each turn's start, and the game's first): whoever plays saves it.
		void AutoSave(bool bInitial) override
		{
			if (onAutoSave)
				onAutoSave(bInitial);
		}
		std::function<void(bool initial)> onAutoSave;
		// (the end of CvGame::doTurn, before its autosave: the new turn begun, none of its units moved)
		void DoTurn() override
		{
			if (onNewTurn)
				onNewTurn();
		}
		std::function<void()> onNewTurn;
		// A save a script names the file of (CyGame.saveGame: BUG's own saves).
		void SaveGame(CvString& szFilename, SaveGameTypes) override
		{
			if (onScriptSave)
				onScriptSave(szFilename);
		}
		std::function<void(const std::string& file)> onScriptSave;
		// How it saves (AutoSaves.h; the options' OpenCiv4 tab).
		SharedAutoSaveSettings autoSave;
		// At most this many frames a second (the ini's SetMaxFrameRate; 0: as many as the display shows).
		std::atomic<int> maxFrameRate = 0;
		// The browser version, its page hidden: every picture drawn all the same (off: one a second, MapWindow::setDrawHidden).
		std::atomic<bool> drawHidden = false;
		// Map resolution (the options' OpenCiv4 tab): the map drawn at this per cent of the window's
		// width and height (100, 50, 25), the interface at the window's own (MapWindow::setRenderScale).
		std::atomic<int> renderScale = 100;
		// A scripted run (--view-seconds): the first start's recommended settings are not taken, so its
		// pictures do not change with the computer that takes them.
		std::atomic<bool> scripted = false;
		// Low Resolution Textures (the options): the texture groups at half size (render::Renderer::TextureGroup
		// bits), and the loading screen's picture and line while they are loaded again (MapWindow::setHalfTextures).
		struct HalfTextures
		{
			uint32_t groups = 0;
			std::string picture, line;
		};
		HalfTextures halfTextures() const
		{
			std::lock_guard lock(m_halfMutex);
			return m_half;
		}
		void setHalfTextures(HalfTextures h)
		{
			std::lock_guard lock(m_halfMutex);
			m_half = std::move(h);
		}
		mutable std::mutex m_halfMutex;
		HalfTextures m_half;
		// The game's replay, asked for by the replay screen at the game's end (the original's
		// CvScreensInterface.showReplay calls CyGame::saveReplay): the game core's CvReplayInfo,
		// in its own bytes (CvReplayInfo::write), as a file in this folder. The Hall of Fame reads
		// them back (Utility::loadReplays).
		void SaveReplay(PlayerTypes ePlayer) override;
		std::filesystem::path replays;

		// The map's display the game's controls switch (Ctrl+R, the unit icons, Ctrl+T): the
		// window shows them so.
		std::atomic<bool> resourceLayer = false, unitLayer = false, grid = false;
		void toggleResourceLayer() override { resourceLayer = !resourceLayer; }
		void setResourceLayer(bool bOn) override { resourceLayer = bOn; }
		void toggleUnitLayer() override
		{
			unitLayer = !unitLayer;
			globeOption = unitLayer ? unitOption.load() : 0;
			++globeVersion;
		}
		// Which units the unit layer shows (GlobeLayerUnitOptionTypes), as last chosen: at first those of
		// the enemies in one's own land, as the original has it (testgames/shots/pn50-feedback2/j3).
		std::atomic<int> unitOption = SHOW_ENEMIES_IN_TERRITORY;

		// The globe view (CONTROL_GLOBELAYER toggles it: the camera back over the whole map) and
		// the globe's layer shown (CvGame::getGlobeLayers' index, -1 none) with its option: the
		// units' and resources' are the icon layers above, the others colour the plots
		// (CvPlayer::getGlobeLayerColors). version changes with any of them.
		std::atomic<bool> globeUp = false;
		std::atomic<int> globeLayer = -1, globeOption = 0;
		std::atomic<uint64_t> globeVersion = 0;
		void toggleGlobeview() override;
		bool isGlobeviewUp() override { return globeUp; }
		// (the camera went in or out past where the globe starts: the wheel's, or F11's glide)
		void setGlobeviewUp(bool up);
		// The camera's turn and tilt the game's controls and scripts set (Ctrl+Left/Right turn
		// it 45 degrees, Alt+F looks straight down; CyCamera's Get/SetBaseTurn and BasePitch),
		// in the original's degrees; cameraVersion changes with any of them.
		std::atomic<float> baseTurn = 0, basePitch = 0;
		std::atomic<bool> satellite = false;
		std::atomic<uint64_t> cameraVersion = 0;
		void MoveBaseTurnLeft(float increment) override;
		void MoveBaseTurnRight(float increment) override;
		void setBaseTurn(float degrees);
		void setBasePitch(float degrees);
		void SetSatelliteMode(bool value) override;
		bool GetSatelliteMode() override { return satellite; }
		bool GetGridMode() override { return grid; }
		void SetGridMode(bool bVal) override { grid = bVal; }

		// The fog of war's stack (CvDLLEngineIFaceBase's PushFogOfWar, PopFogOfWar,
		// setFogOfWarFromStack): CvGame::toggleDebugMode pushes FOGOFWARMODE_OFF when debug mode
		// goes on and pops it when it goes off, then shows the mode on top. The game core never
		// calls them otherwise. Under the stack, the game's own mode: as the active team sees
		// the map (FOGOFWARMODE_NOVIS). fogMode is the mode shown; fogVersion changes with it.
		std::atomic<int> fogMode = FOGOFWARMODE_NOVIS;
		std::atomic<uint64_t> fogVersion = 0;
		void PushFogOfWar(FogOfWarModeTypes eNewMode) override;
		FogOfWarModeTypes PopFogOfWar() override;
		void setFogOfWarFromStack() override;
		void resetFogOfWar(); // a new game's: the stack empty, the mode shown again
	private:
		std::mutex m_fogMutex;
		std::vector<FogOfWarModeTypes> m_fogStack;
	public:

		// The plots the game core and the scripts mark on the map, by layer: coloured
		// (addColoredPlot: a circle on the plot, the recommended city sites, the city's worked
		// plots) or bordered (fillAreaBorderPlot: the outline round a set of plots, a city's
		// radius, a ranged unit's reach), and the signs and landmarks with their captions.
		// The game core's plots are in its own coordinates (core: a mod's viewport moves
		// them in the window). Any thread; version changes with them.
		struct PlotMark
		{
			int x = 0, y = 0;
			float r = 1, g = 1, b = 1, a = 1;
			int layer = 0;
			bool border = false, core = true;
			int style = -1; // (coloured plots: PlotStyles, the picture of plottexture.dds drawn)
		};
		struct Sign
		{
			int x = 0, y = 0, player = -1;
			std::wstring caption;
			bool core = true;
		};
		void addColoredPlot(int plotX, int plotY, const NiColorA& color, PlotStyles style, PlotLandscapeLayers layer) override
		{
			mark({ plotX, plotY, color.r, color.g, color.b, color.a, int(layer), false, true, int(style) });
		}
		void clearColoredPlots(PlotLandscapeLayers layer) override { clear(int(layer), false); }
		void fillAreaBorderPlot(int plotX, int plotY, const NiColorA& color, AreaBorderLayers layer) override
		{
			mark({ plotX, plotY, color.r, color.g, color.b, color.a, int(layer), true });
		}
		void clearAreaBorderPlots(AreaBorderLayers layer) override { clear(int(layer), true); }
		void updateFoundingBorder() override { foundingDirty = true; }
		std::atomic<bool> foundingDirty = false; // (the selected settler's city radius: whoever plays draws it again)
		void addLandmark(CvPlot* plot, const wchar* caption) override;
		void clearSigns() override
		{
			std::lock_guard lock(marksMutex);
			signs.clear();
			++marksVersion;
		}
		void mark(const PlotMark& m)
		{
			// (a plot marked again in its layer takes the new colour, as the original's: BUG's dot
			// map erases a dot so, with a colour of alpha 0)
			std::lock_guard lock(marksMutex);
			const auto same = std::find_if(marks.begin(), marks.end(), [&m](const PlotMark& o) {
				return o.x == m.x && o.y == m.y && o.layer == m.layer && o.border == m.border && o.core == m.core;
			});
			// (a coloured plot of PLOT_STYLE_NONE is no picture: it takes away what the plot had in
			// that layer and draws nothing. BUG's dot map erases a dot so on Windows, eraseDot in its
			// CvStrategyOverlay.py: addColoredPlotAlt(x, y, PLOT_STYLE_NONE, layer, "COLOR_BLACK", a);
			// drawn as a circle, it left a black ring the size of a plot, a tester's report of 0.11.0)
			if (!m.border && m.style == PLOT_STYLE_NONE)
			{
				if (same != marks.end())
					marks.erase(same);
			}
			else if (same != marks.end())
				*same = m;
			else
				marks.push_back(m);
			++marksVersion;
		}
		void clear(int layer, bool border)
		{
			std::lock_guard lock(marksMutex);
			std::erase_if(marks, [&](const PlotMark& m) { return m.border == border && (layer < 0 || m.layer == layer); });
			++marksVersion;
		}
		void addSign(Sign s)
		{
			std::lock_guard lock(marksMutex);
			std::erase_if(signs, [&](const Sign& o) { return o.x == s.x && o.y == s.y && o.player == s.player && o.core == s.core; });
			signs.push_back(std::move(s));
			++marksVersion;
		}
		// The effects the game core sets off (TriggerEffect: a battle's smoke, an explosion, a
		// feature's birds): at a plot of its own coordinates (and where in it, 0..1), for whoever
		// draws the map to take. Any thread.
		struct Effect
		{
			int type = -1, x = 0, y = 0;
			float fx = 0.5f, fy = 0.5f, rotation = 0;
		};
		void TriggerEffect(int iEffect, NiPoint3 pt3Point, float rotation) override;
		std::vector<Effect> takeEffects()
		{
			std::lock_guard lock(marksMutex);
			return std::exchange(effects, {});
		}
		std::vector<Effect> effects;
		// The Great Wall (GreatWall.h): asked for by the game core, laid at the engine's next
		// update (layGreatWalls: before the map is next captured), along the borders
		// as they are then, and kept as laid. (A scenario sets its cities' buildings before
		// their borders are drawn: the original's wall follows the borders it starts with.)
		void AddGreatWall(CvCity* city) override;
		void RemoveGreatWall(CvCity* city) override;
		// The walls of a new game (none) or of a loaded one (fromWonders: saves don't keep
		// OpenCiv4's wall, so it is laid again for a city with the wonder).
		void resetGreatWalls(std::vector<GreatWall> walls, bool fromWonders);
		// On the game's thread, while the game core stands still. wonderCities: the cities
		// with the wonder, game core plots (asked only for a save without walls).
		void layGreatWalls(const std::function<std::vector<std::pair<int, int>>()>& wonderCities = {});
		std::vector<GreatWall> greatWalls() const
		{
			std::lock_guard lock(greatWallMutex);
			return m_greatWalls;
		}
		std::atomic<uint64_t> greatWallVersion = 1;
	private:
		mutable std::mutex greatWallMutex;
		std::vector<GreatWall> m_greatWalls;
		std::vector<std::pair<std::array<int, 2>, bool>> m_greatWallAsked; // city plot, built (or lost)
		bool m_greatWallFromWonders = false;
	public:
		// The game is over: its marks, signs, effects, globe and camera turn go; the layers the
		// player chose (grid, resources, unit icons) stay.
		void endGame()
		{
			{
				std::lock_guard lock(marksMutex);
				marks.clear();
				signs.clear();
				effects.clear();
				++marksVersion;
			}
			globeUp = false;
			globeLayer = -1;
			globeOption = 0;
			++globeVersion;
			baseTurn = 0;
			basePitch = 0;
			satellite = false;
			++cameraVersion;
			foundingDirty = false;
			++greatWallVersion;
		}
		std::mutex marksMutex;
		std::vector<PlotMark> marks;
		std::vector<Sign> signs;
		std::atomic<uint64_t> marksVersion = 0;
	};

	class Utility : public EngineMemory
	{
	public:
		Utility(const AssetResolver& assets, PythonHost& python, Xml& xml, std::filesystem::path logDir);

		TextManager& text() { return m_text; }
		const AssetResolver& assets() const { return m_assets; }
		Engine& engine() { return m_engine; }

		// Interfaces
		CvDLLEntityIFaceBase* getEntityIFace() override { return &m_entity; }
		CvDLLInterfaceIFaceBase* getInterfaceIFace() override { return &m_interface; }
		Interface& gameInterface() { return m_interface; }
		CvDLLEngineIFaceBase* getEngineIFace() override { return &m_engine; }
		CvDLLIniParserIFaceBase* getIniParserIFace() override { return &m_iniParser; }
		CvDLLSymbolIFaceBase* getSymbolIFace() override { return &m_symbol; }
		CvDLLFeatureIFaceBase* getFeatureIFace() override { return &m_feature; }
		CvDLLRouteIFaceBase* getRouteIFace() override { return &m_route; }
		CvDLLPlotBuilderIFaceBase* getPlotBuilderIFace() override { return &m_plotBuilder; }
		CvDLLRiverIFaceBase* getRiverIFace() override { return &m_river; }
		CvDLLFAStarIFaceBase* getFAStarIFace() override { return &m_faStar; }
		CvDLLXmlIFaceBase* getXMLIFace() override { return &m_xml; }
		CvDLLFlagEntityIFaceBase* getFlagEntityIFace() override { return &m_flagEntity; }
		CvDLLPythonIFaceBase* getPythonIFace() override { return &m_python; }

		// Memory (and EngineMemory)
		void clearVector(std::vector<int>& vec) override { std::vector<int>().swap(vec); }
		void clearVector(std::vector<byte>& vec) override { std::vector<byte>().swap(vec); }
		void clearVector(std::vector<float>& vec) override { std::vector<float>().swap(vec); }

		// Session / lobby: a local single-player engine
		int getAssignedNetworkID(int) override { return -1; }
		bool isConnected(int) override { return false; }
		bool isGameActive() override { return m_gameActive; }
		int GetLocalNetworkID() override { return -1; }
		bool IsPitbossHost() const override { return false; } // (Server.h: the game core would only send mails)
		bool IsModem() override { return false; } // (the options screen's network settings: no dial-up)
		// The cheat level: the Game Details popup's "Allow Debug Tools" box sets it (BUTTONPOPUP_ADMIN,
		// single player only), or the option Cheat mode (CivilizationIV.ini's CheatCode = chipotle, with
		// which it is 1 from the start in the original); the game core shows its debug help while it is
		// above 0. None in a game with others, whatever is chosen.
		int getChtLvl() override
		{
			if (Told::looking()) // (a referee who watches, also a game of many)
				return m_wholeMap ? 1 : 0;
			// (the whole map shown to who watches is the game core's debug mode, which wants a level above 0)
			const int level = m_wholeMap ? std::max(m_chtLvl, 1) : m_chtLvl;
			return level > 0 && GC.getGamePointer() && !GC.getGame().isGameMultiPlayer() ? level : 0;
		}
		void setChtLvl(int iLevel) override { m_chtLvl = iLevel; }
		// The passwords the game core keeps hashed (CvInitCore's admin and civ passwords): a plain
		// MD5 in lowercase hex here. (Whether the original's is the same is not known: a password
		// set in the original may not match here.)
		char* md5String(char* szString) override;
		// The details popups' answers (BUTTONPOPUP_DETAILS, BUTTONPOPUP_ADMIN): the game core sends
		// them to every player; with no one else here, the init core takes them as they are.
		void sendPlayerInfo(PlayerTypes eActivePlayer) override;
		void sendGameInfo(const CvWString& szGameName, const CvWString& szAdminPassword) override;
		bool isFMPMgrPublic() override { return false; } // (no internet game)
		// Whether the loaded save's checksum check was skipped (CyGame.hasSkippedSaveChecksum; BUG's
		// Victory screen warns, from BUFFY). The original rejects a save whose checksum doesn't
		// match ("corrupt save file", seen in Wine) and skips no check: a game in it says no (seen
		// in Wine, OC4Shots log, backlog #121). OpenCiv4 can't check the original's checksum (its
		// salt is only in the executable), so it loads saves as the original loads a good one.
		bool hasSkippedSaveChecksum() const override { return false; }
		bool GetWorldBuilderMode() override { return m_interface.worldBuilder(); }
		int getCurrentLanguage() const override { return m_language; }
		void setCurrentLanguage(int iNewLanguage) override;
		bool isModularXMLLoading() const override { return false; }
		// True while the game moves with the AI in the player's place: the game core then goes on
		// without a human alive and after a victory (CvGame::update, setWinner, testVictory).
		bool GetAutorun() override { return m_watch.on() && m_updating; }

		// The AI plays the player's civilization while the player watches (Watch.h): its slot is a
		// computer player's meanwhile, all the game core asks (CvInitCore::getHuman). In single
		// player games only. canWatch: whether it can begin now; why gets the reason if not.
		bool canWatch(const char** why = nullptr);
		bool startWatching(int turns); // (0: until stopWatching)
		void stopWatching();
		// A new game whose player is an AI from the start (its slot is one already).
		void watchNewGame();
		Watch& watch() { return m_watch; }
		const Watch& watch() const { return m_watch; }
		// A civilization that is gone is no longer looked at, and the player's place (what a save is of, and what
		// they take over) goes to the one they look at then.
		void watchLiving();
		// After a game update: a game won or lost meanwhile ends as it does for a player, with the
		// original's last screens and its "one more turn".
		void watchEnd();
		// The game as another civilization's player sees it: its map, research, cities and advisors. The
		// interface shows the game core's active player, so that is the one changed; the game itself
		// does not ask it. Read only, as the player's orders go nowhere meanwhile (ordersHeld).
		bool viewAs(PlayerTypes player);
		// The player's own civilization, whoever is being watched.
		PlayerTypes seat() const { return m_watch.on() ? m_seat : GC.getGame().getActivePlayer(); }
		// The whole map, with everything on it, for who watches; gone when they take over.
		void setWholeMap(bool on);
		bool wholeMap() const { return m_wholeMap; }
		// A referee whose program shows the game (Server.h): they look at it as who watches the AI play does, as any civilization or at the
		// whole map, and that is all: every order from this screen is held, and none of the game is paused, hurried or saved here.
		void beginRefereeing(PlayerTypes as);
		void endRefereeing();
		bool refereeing() const { return m_refereeing; }
		// Around a step of the hosting: the game has nobody at the screen then, as in a referee's program without one.
		class Hosts
		{
		public:
			explicit Hosts(Utility& utility);
			~Hosts();
			Hosts(const Hosts&) = delete;
			Hosts& operator=(const Hosts&) = delete;

		private:
			Utility& m_utility;
			Watch m_watch;
			Interface::Aside m_aside;
			PlayerTypes m_viewed = NO_PLAYER;
			bool m_wholeMap = false;
		};
		// How the hosting stands, for the referee's window: each seat 0 there, 1 awaited, 2 the AI's.
		struct Hosted
		{
			bool paused = false;
			std::vector<std::pair<int, int>> seats;
		} hosted;
		void setUpdating(bool updating) { m_updating = updating; }
		// The slot the player's own again, and they the active player, while it lives, for a save: it is then the save of any
		// other game, in which the player plays.
		class PlayersSlot
		{
		public:
			explicit PlayersSlot(Utility& utility);
			~PlayersSlot();
			PlayersSlot(const PlayersSlot&) = delete;
			PlayersSlot& operator=(const PlayersSlot&) = delete;

		private:
			void restore(PlayerTypes active, SlotStatus status);
			PlayerTypes m_player = NO_PLAYER, m_viewed = NO_PLAYER;
			SlotStatus m_status = SS_COMPUTER;
		};
		void callUpdater() override {}
		void openSlot(PlayerTypes) override {}
		// Length of a turn slice; the DLL scales mission animations with it.
		int getMillisecsPerTurn() override { return 1000; }
		float getSecsPerTurn() override
		{
			Told::fightBegins();
			return 1.0f;
		}
		int getTurnsPerMinute() override { return 60000 / getMillisecsPerTurn(); } // turn slices; CvGame divides by it
		void reportStatistics() override {} // online stat reporting
		CvWString getMapScriptName() override { return CvWString(std::string(m_python.getMapScriptModule())); }
		bool getTransferredMap() override { return false; }
		void stripSpecialCharacters(CvWString&) override {}

		// Messages: single player executes them locally, in order, before the next game update.
		void sendMessageData(CvMessageData* pData) override;
		void sendPlayerOption(PlayerOptionTypes eOption, bool bValue) override;
		bool getPlayerOption(PlayerOptionTypes ePlayerOption) override;
		// The XML defaults: there is no options screen.
		bool getGraphicOption(GraphicOptionTypes eGraphicOption) override;
		// The profile's (oc4options); the XML's default for one it does not have.
		void setGraphicOption(int option, bool on)
		{
			if (option >= 0 && size_t(option) < m_graphicOptions.size())
				m_graphicOptions[size_t(option)] = on ? 2 : 1;
		}
		// Whether the profile has it on (not the XML's default: the window is not full screen
		// until asked).
		// High Detail Terrain: on unless the profile turned it off (OpenCiv4 starts as the original's
		// High graphics level; the XML's default is off). Our own choice, as it looked before.
		bool highDetailTerrain(int option) const { return !(option >= 0 && size_t(option) < m_graphicOptions.size() && m_graphicOptions[size_t(option)] == 1); }
		bool graphicOptionChosen(int option) const { return option >= 0 && size_t(option) < m_graphicOptions.size() && m_graphicOptions[size_t(option)] == 2; }
		// The interface's scale in percent (the profile's; 0: the window's density). A forced
		// one (--ui-scale) stays whatever the profile says.
		int uiScale() const { return m_forcedUiScale >= 0 ? m_forcedUiScale : m_uiScale; }
		void setUiScale(int percent) { m_uiScale = percent; }
		void forceUiScale(int percent) { m_forcedUiScale = percent; }
		// The options screen's quality choices the window follows: the movies' (0 high .. 2 low)
		// and the anti-aliasing's samples (0, 2, 4, 8).
		int movieQuality() const { return m_movieQuality; }
		// Globe Quality (0 high .. 2 low): the far ground's picture (MapView::Options::globeQuality).
		int globeQuality() const { return m_globeQuality; }
		void setGlobeQuality(int level) { m_globeQuality = level; }
		int antiAliasing() const { return m_antiAliasing; }
		void setGraphicLevels(int movieQuality, int samples) { m_movieQuality = movieQuality, m_antiAliasing = samples; }
		// W A S D pan the map (the profile's, or --wasd-pan's for the session until the player
		// chooses: the options' check box, or Ctrl+Shift+W to turn it off).
		bool wasdPan() const { return m_forcedWasdPan || m_wasdPan; }
		void setWasdPan(bool on) { m_wasdPan = on; }
		void forceWasdPan() { m_forcedWasdPan = true; }
		void chooseWasdPan(bool on) { m_forcedWasdPan = false; m_wasdPan = on; }
		// One click on one's city (or its name bar) opens its screen (the profile's; off, as the
		// original's: a double click opens it, one on the bar selects the city).
		bool cityOneClick() const { return m_cityOneClick; }
		void setCityOneClick(bool on) { m_cityOneClick = on; }
		// End idle turns by themselves (AutoEndTurn.h; the profile's, or --auto-end-turn's for the
		// session until the player chooses: Ctrl+Shift+E or the options' check box).
		bool autoEndTurn() const { return m_forcedAutoEndTurn || m_autoEndTurn; }
		void setAutoEndTurn(bool on) { m_autoEndTurn = on; }
		void forceAutoEndTurn() { m_forcedAutoEndTurn = true; }
		void chooseAutoEndTurn(bool on) { m_forcedAutoEndTurn = false; m_autoEndTurn = on; }
		// The other civilizations' shown moves at about half the time (OpenCiv4's own option, off).
		bool quickEnemyMoves() const { return m_quickEnemyMoves; }
		// The parts of the art pack the player has on (the profile's; ArtPacks.h's bits).
		uint32_t artParts() const { return m_artParts; }
		void setArtParts(uint32_t parts) { m_artParts = parts; }
		void setQuickEnemyMoves(bool on) { m_quickEnemyMoves = on; }
		// The camera pans to a quick fight (Quick Combat on: the original shows it nowhere) when the
		// player attacks, and when the player is attacked (OpenCiv4's own options, both off).
		bool fightCameraAttack() const { return m_fightCameraAttack; }
		bool fightCameraDefence() const { return m_fightCameraDefence; }
		void setFightCameraAttack(bool on) { m_fightCameraAttack = on; }
		void setFightCameraDefence(bool on) { m_fightCameraDefence = on; }
		// The option Mac keys (render/KeyMap.h; the options' Mac keys tab): on by default on macOS.
		bool macKeys() const { return m_macKeys; }
		void setMacKeys(bool on) { m_macKeys = on; }
		// The mouse at the window's edge scrolls the map (render/EdgeScroll.h; on unless the profile
		// says off, or --no-edge-scroll / a scripted run for the session until the player chooses).
		bool edgeScroll() const { return m_edgeScroll.on(); }
		void setEdgeScroll(bool on) { m_edgeScroll.set(on); }
		void forceNoEdgeScroll() { m_edgeScroll.forceOff(); }
		void chooseEdgeScroll(bool on) { m_edgeScroll.choose(on); }
		// The left mouse button alone drags the map (an option, off: the original's needs both buttons).
		bool leftDragPan() const { return m_leftDragPan; }
		void setLeftDragPan(bool on) { m_leftDragPan = on; }
		// After the active player's unit attacks, the camera and the selection stay on it until the
		// player clicks or types (OpenCiv4's option, off: the original selects the next unit).
		bool keepAttacker() const { return m_keepAttacker; }
		void setKeepAttacker(bool on) { m_keepAttacker = on; }
		void resetGraphicOptions()
		{
			for (auto& o : m_graphicOptions)
				o = 0;
		}
		bool ChangeINIKeyValue(const char*, const char*, const char*) override { return false; } // the engine writes no INI
		// The user profile's player options (wait at end of turn, quick combat, ...): the profile's
		// (oc4options, profile.ini), the XML's default for one it does not have. As in the original,
		// the game core sends them to the active player at the start of every game, new or loaded
		// (CvGame::sendPlayerOptions; a save's own are overwritten), and a choice on the options
		// screen (sendPlayerOption) goes into the profile too.
		void setProfilePlayerOption(int option, bool on)
		{
			if (option >= 0 && size_t(option) < m_playerOptions.size())
				m_playerOptions[size_t(option)] = on ? 2 : 1;
		}
		// 0 the XML's default (none chosen), 1 off, 2 on.
		int profilePlayerOptionState(int option) const { return option >= 0 && size_t(option) < m_playerOptions.size() ? m_playerOptions[size_t(option)] : 0; }
		void resetProfilePlayerOptions() { m_playerOptions.fill(0); }
		void pumpMessages();
		// Multiplayer (Net): a frame's command run, and a player who left made an AI player.
		// What the numbers in an order may be (OrderCheck), known once the game's data is read.
		const OrderLimits& orderLimits() const { return m_orderLimits; }
		void setOrderLimits(const OrderLimits& limits) { m_orderLimits = limits; }
		void runCommand(const std::vector<std::byte>& command);
		void sendMakeAI(PlayerTypes ePlayer);
		void dropMessages(); // those not run yet (pumpMessages)

		// Diplomacy (the screen: Diplomacy; no multiplayer one)
		void beginDiplomacy(CvDiploParameters* pDiploParams, PlayerTypes ePlayer) override
		{
			noteTalk(pDiploParams, ePlayer);
			m_diplomacy.begin(pDiploParams, ePlayer);
		}
		// What the game core handed players to answer with an order (OrderRules.h): a leader's talk;
		// a popup; and all that wait in the players' lists, when a multiplayer game begins.
		void noteTalk(const CvDiploParameters* talk, PlayerTypes player);
		void noteOwed();
		std::function<void()> onTurnBegan; // (in CvGame::doTurn: the new turn begun, and none of the others' units moved)
		static Owed::Talk talkOf(const CvDiploParameters* talk, PlayerTypes player);
		static void owedLists(int player, CvPopupQueue& popups, CvDiploQueue& talks, std::vector<CvPopupInfo*>& madePopups, std::vector<CvDiploParameters*>& madeTalks);
		std::string_view ruled(const std::vector<std::byte>& command);
		bool isDiplomacy() override { return m_diplomacy.active() || g_askedInTalk; }
		int getDiplomacyPlayer() override { return g_diplomacyPlayerOverride >= 0 ? g_diplomacyPlayerOverride : m_diplomacy.who(); }

		// The game menu's and the controls' saving, loading and leaving (CONTROL_SAVE_NORMAL,
		// CONTROL_QUICK_SAVE, ...): for whoever plays the game to do (nothing without one).
		struct Session
		{
			std::function<void(SaveGameTypes)> save;
			std::function<void()> quickSave, quickLoad, load, quit;
		} session;
		void SaveGame(SaveGameTypes eSaveGame) override
		{
			if (session.save)
				session.save(eSaveGame);
		}
		void LoadGame() override
		{
			if (session.load)
				session.load();
		}
		void QuickSave() override
		{
			if (session.quickSave)
				session.quickSave();
		}
		void QuickLoad() override
		{
			if (session.quickLoad)
				session.quickLoad();
		}
		void SetDone(bool bDone) override
		{
			m_done = bDone;
			if (bDone && session.quit)
				session.quit();
		}
		bool GetDone() override { return m_done; }
		void updateDiplomacyAttitude(bool) override {} // (the screen reads it when it is drawn)
		bool isMPDiplomacy() override { return false; }
		bool isMPDiplomacyScreenUp() override { return false; }
		void endDiplomacy() override { m_diplomacy.end(); }
		void endMPDiplomacy() override {}
		Diplomacy& diplomacy() { return m_diplomacy; }
		// A globe layer's button clicked (again: none), or one of its options.
		void chooseGlobeLayer(bool layer, int index);
		// The game's messages of a talk, as the original sends them over the network: run for
		// the active player at once.
		void sendDiploEvent(PlayerTypes eWhoTradingWith, DiploEventTypes eDiploEvent, int iData1, int iData2) override;
		void sendImplementDealMessage(PlayerTypes eOtherWho, CLinkList<TradeData>* pOurList, CLinkList<TradeData>* pTheirList) override;
		void sendKillDeal(int iDealID, bool bFromDiplomacy) override;
		// A single player game: everyone is connected.
		PlayerTypes getFirstBadConnection() override { return NO_PLAYER; }
		int getConnState(PlayerTypes) override { return 0; }
		// The modifier keys: those of the player's input being handled (set by the host around
		// it, a script's too; the game's actions read them: Shift queues a mission, Alt applies to
		// the whole stack), and those held now. Every Python event carries them
		// (CvDllPythonEvents::postEvent), and BUG's plot list reads the last event's.
		bool altKey() override;
		bool shiftKey() override;
		bool ctrlKey() override;
		void setModifierKeys(bool shift, bool ctrl, bool alt)
		{
			m_shift = shift;
			m_ctrl = ctrl;
			m_alt = alt;
		}
		bool scrollLock() override { return false; }
		bool capsLock() override { return false; }
		bool numLock() override { return false; }

		// Text
		CvWString getText(CvWString szIDTag, ...) override;
		CvWString getObjectText(CvWString szIDTag, uint uiForm, bool bNoSubs) override;
		void addText(const TCHAR* szIDTag, const wchar* szString, const wchar* szGender, const wchar* szPlural) override;
		uint getNumForms(CvWString szIDTag) override;
		int getSymbolID(int iID) override { return Interface::symbolID(iID); } // (see Interface)
		void setSymbolID(int iID, int iValue) override
		{
			if (iID < 0)
				return;
			if (size_t(iID) >= Interface::s_symbols.size())
				Interface::s_symbols.resize(size_t(iID) + 1, 0);
			Interface::s_symbols[size_t(iID)] = iValue;
		}

		// Files
		bool fileManagerEnabled() override { return true; }
		void enumerateFiles(std::vector<CvString>& files, const char* szPattern) override;
		// "Mods\Name\" (relative to the Beyond the Sword folder) or the full path of a mod that
		// is not installed; just "Name" without bFullPath.
		const char* getModName(bool bFullPath) const override { return bFullPath ? m_modFolder.c_str() : m_modName.c_str(); }
		// With a trailing backslash; empty without a mod.
		void setModFolder(const std::string& folder);
		bool isDescFileName(const char* szFileName) override;
		bool pythonMapExists(const char* szMapName) override { return szMapName && m_python.findScript(szMapName); }

		// Audio: the script ids resolve with or without a device (the eras' soundtracks are only
		// looked up when audio is not disabled); what plays, plays where a window has started
		// the sounds.
		bool getAudioDisabled() override { return false; }
		int getAudioTagIndex(const TCHAR* szTag, int iScriptType) override { return szTag ? m_audio.index(szTag, iScriptType) : -1; }
		void DoSound(int iScriptId) override { m_sounds.play(AudioScripts::Script2D, iScriptId); }
		void Do3DSound(int iScriptId, NiPoint3 vPosition) override;
		Sounds& sounds() { return m_sounds; }
		AudioScripts& audioScripts() { return m_audio; }

		// Caches: always read the XML
		CvCacheObject* createGlobalTextCacheObject(const TCHAR*) override { return nullptr; }
		CvCacheObject* createGlobalDefinesCacheObject(const TCHAR*) override { return nullptr; }
		CvCacheObject* createTechInfoCacheObject(const TCHAR*) override { return nullptr; }
		CvCacheObject* createBuildingInfoCacheObject(const TCHAR*) override { return nullptr; }
		CvCacheObject* createUnitInfoCacheObject(const TCHAR*) override { return nullptr; }
		CvCacheObject* createLeaderHeadInfoCacheObject(const TCHAR*) override { return nullptr; }
		CvCacheObject* createCivilizationInfoCacheObject(const TCHAR*) override { return nullptr; }
		CvCacheObject* createPromotionInfoCacheObject(const TCHAR*) override { return nullptr; }
		CvCacheObject* createDiplomacyInfoCacheObject(const TCHAR*) override { return nullptr; }
		CvCacheObject* createEventInfoCacheObject(const TCHAR*) override { return nullptr; }
		CvCacheObject* createEventTriggerInfoCacheObject(const TCHAR*) override { return nullptr; }
		CvCacheObject* createCivicInfoCacheObject(const TCHAR*) override { return nullptr; }
		CvCacheObject* createHandicapInfoCacheObject(const TCHAR*) override { return nullptr; }
		CvCacheObject* createBonusInfoCacheObject(const TCHAR*) override { return nullptr; }
		CvCacheObject* createImprovementInfoCacheObject(const TCHAR*) override { return nullptr; }
		bool cacheRead(CvCacheObject*, const TCHAR*) override { return false; }
		bool cacheWrite(CvCacheObject*) override { return true; } // the DLL reports a failed write as an error
		void destroyCache(CvCacheObject*& pCache) override { pCache = nullptr; }

		// Diagnostics
		void logMsg(const TCHAR* pLogFileName, const TCHAR* pBuf, bool bWriteToConsole, bool bTimeStamp) override;
		// Appends text as is (Python's redirected stdout/stderr); dropped without a log folder.
		void logRaw(const std::string& fileName, std::string_view text);
		void logMemState(const char*) override {}
		void messageControlLog(char* s) override;
		void NiTextOut(const TCHAR* szText) override;
		void MessageBox(const TCHAR* szText, const TCHAR* szCaption) override;
		void ProfilerBegin() override {}
		void ProfilerEnd() override {}
		void BeginSample(ProfileSample*) override {}
		void EndSample(ProfileSample*) override {}

		// Globals the original engine allocated: nothing to do so far
		void initGlobals() override {}
		void uninitGlobals() override {}

		bool isGameInitializing() override { return m_gameInitializing; }
		// The Hall of Fame's games (CvHallOfFameInfo::loadReplays): every replay in the engine's
		// replays folder that the game core can read.
		int loadReplays(std::vector<CvReplayInfo*>& listReplays) override;
		void setGameActive(bool active) { m_gameActive = active; }
		// The game is over and the program goes on to the main menu or another game in the same
		// process, as the original does: what the host kept of this one goes. (The game core's
		// own state goes when the next game is set up: CvGame::init or CvGame::read reset it.)
		void endGame();
		void setGameInitializing(bool initializing) { m_gameInitializing = initializing; }

	private:
		OrderLimits m_orderLimits;
		bool m_done = false;
		const AssetResolver& m_assets;
		PythonHost& m_python;
		Xml& m_xml;
		TextManager m_text;
		std::vector<CvMessageData*> m_messages;
		std::array<int8_t, 64> m_playerOptions{}; // the profile's: 0 the XML's default, 1 off, 2 on
		int m_uiScale = 0, m_forcedUiScale = -1;
		std::atomic<int> m_movieQuality = 0, m_antiAliasing = 0, m_globeQuality = 0;
		bool m_wasdPan = false, m_forcedWasdPan = false;
		bool m_cityOneClick = false;
		bool m_autoEndTurn = false, m_forcedAutoEndTurn = false;
		bool m_quickEnemyMoves = false;
		std::atomic<uint32_t> m_artParts{ 0 }; // (set by the options, read by the window's thread)
#ifdef __APPLE__
		bool m_macKeys = true;
#else
		bool m_macKeys = false;
#endif
		render::EdgeScrollOption m_edgeScroll;
		bool m_keepAttacker = false;
		bool m_fightCameraAttack = false, m_fightCameraDefence = false;
		bool m_leftDragPan = false;
		std::array<std::atomic<int8_t>, 64> m_graphicOptions{}; // 0 the XML's default, 1 off, 2 on (set by the window's thread, read by the game's)
		AudioScripts m_audio{ m_assets };
		Sounds m_sounds{ m_assets, m_audio };
		std::filesystem::path m_logDir;
		std::map<std::string, std::ofstream> m_logs;
		std::string m_modFolder, m_modName;
		int m_language = 0;
		int m_chtLvl = 0;
		Watch m_watch;
		PlayerTypes m_seat = NO_PLAYER; // (the player's, while the AI plays it)
		bool m_wholeMap = false, m_debugForWatch = false;
		bool m_refereeing = false;
		bool m_wonBefore = false; // (the game went on after its end already when the watching began)
		std::atomic<bool> m_updating = false; // (a game update runs, GameSession::update)
		// What the player orders while the AI plays for them goes nowhere.
		bool ordersHeld() const { return (m_watch.on() && !m_updating) || Told::looking(); }
		std::string m_md5; // (md5String's answer, until the next)
		bool m_gameActive = false, m_gameInitializing = false;
		bool m_shift = false, m_ctrl = false, m_alt = false;

		Interface m_interface;
		Diplomacy m_diplomacy;
		Entities m_entity{ m_interface };
		Engine m_engine;
		stubs::IniParserIFace m_iniParser;
		stubs::SymbolIFace m_symbol;
		stubs::FeatureIFace m_feature;
		stubs::RouteIFace m_route;
		stubs::PlotBuilderIFace m_plotBuilder;
		stubs::RiverIFace m_river;
		PathFinder m_faStar;
		stubs::FlagEntityIFace m_flagEntity;
	};
}
