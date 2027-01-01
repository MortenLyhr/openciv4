// oc4core: the x64 engine for the Civ4 BtS game DLL.
//
//   oc4core [--civ4 <root>] [--mod <Mods\\Name> | <name> | <mod folder>] [--python-home <dir>] [--log-dir <dir>]
//           [--turns N [--map Continents] [--size SMALL] [--players N] [--seed N]]
//           [--option GAMEOPTION_X[=0|1]]... [--victories VICTORY_A,VICTORY_B | none] [--map-option N=V]...
//           [--slot N=human|ai|closed[:CIV[:LEADER[:TEAM]]]]... [--advanced-start-points N]
//           [--load <file.CivBeyondSwordSave>] [--save <file.CivBeyondSwordSave> [--save-at TURN]]
//           [--profile] [--profile-out <stacks.folded>] [--rand-log] [--exec <script.py>] [--exec-first <script.py>]
//           [--menu | --view | --play [--screenshot <file.png>] [--view-size WxH] [--ui-scale PERCENT] [--show-fps] [--wasd-pan] [--auto-end-turn] [--no-edge-scroll] [--look X,Y[,distance in plots]] [--keys <window keys>]
//            [--view-seconds S]]
//           [--host PORT [--humans N] [--free-port] [--tailscale | --open-router] | --join HOST:PORT]
//
// A new game's setup beyond the world: --option turns a game option on (=0: off; else the
// XML's default), --victories the only victory conditions (else all), --map-option sets the
// map script's option N to its value V (both from 0), --slot changes a player slot (0 the
// human's, the others AI; an empty part is random, the team its own; with 0=ai every player is
// an AI, and --play watches them: Watch.h, oc4watch.py), --advanced-start-points
// the points of Advanced Start (when it is on; else 600, as the original's). The prefixes
// GAMEOPTION_, VICTORY_, CIVILIZATION_ and LEADER_ may be left out. The menu's new game
// takes those the menu does not choose.
//
// --log-dir enables the DLL's logs (xml.log, ...), like LoggingEnabled = 1 in CivilizationIV.ini;
// --rand-log adds every synchronised random number to MessageControl.log there.
//
// --view shows the game's map in a window; the AI plays when Space is pressed (N: one turn),
// --turns N of them right away. With --screenshot it plays --turns first, renders the map
// offscreen into the file and exits. --play lets you play the active player's side: click
// to select, right click to go there; the unit's actions are buttons along the bottom and
// the game's own hotkeys (B found a city, Space skip, Enter next unit / end of the turn,
// Shift+Enter end it anyway, ...); the game's popups ask what to build and research. The
// interface is the game's own (CvMainInterface.py and its city screen: a click on your city
// opens it, Esc closes it), or with --own-interface the window's simple one.
// --keys are typed in on your turns then (letters and Space as keys, '^', '@' and '+' before
// one hold Ctrl, Alt and Shift ('&' Cmd, as the option Mac keys has it), '>' ends the turn, '~' is Esc, "(x,y)" right clicks that plot,
// "[x,y]" left clicks it ("+[x,y]" with Shift held: '^', '@' and '+' as for keys), "%u", "%d", "%l", "%r", "%e", "%t", "%b", "%h", "%i", "%p", "%," and "%." type an arrow, Return, Tab, Backspace, Home, Insert, comma or period into the window ("^%l" with Ctrl held, as a game hotkey), "<x,y>" clicks that pixel of the window (a figure there: its unit; '^', '@' and '+' before it as for keys), "<x,y:x2,y2>" drags from one to the other with the left button, "#n" picks the n-th button of the popup up (OK if it has none), a
// popup nothing answers gets its first, 'text' goes into its next edit box, "{Name}" or
// "{Name/part}" clicks the interface's widget so named, "^{Name}" with Ctrl held, "?{Name}" rests
// the mouse on it); a '|' before one types it at once, while the others move too; with
// --screenshot and --view-seconds that game is played offscreen. OC4_PLAY_LOG=1 prints the
// popups as they come, the actions the keys run and the widgets clicked; OC4_UI_DUMP=<file>
// writes the interface's widgets there when they change.
// In --keys, "?<x,y>" also moves the mouse to that pixel of the window, "/<x,y>" presses the
// right button there and holds it, "\<x,y>" lets it go there (a drag, as the mouse's), "!<x,y>"
// and ";<x,y>" do the same with the left button, and "%x" types Esc into the window (where '~'
// is the game's Esc). The mouse's ("?<x,y>", "<x,y>", "!<x,y>", ";<x,y>") reaches a popup up.
//
// --menu (and no options at all) opens the window on a temporary main menu: a new game, with
// the leader, map script, world and difficulty to choose, or a saved one, played as with
// --play then (its leading "{Name}" --keys click the menu's widgets: MenuNew, MenuLaunch, ...;
// "{MenuLeader}{MenuLeader/3}" opens a pull down and picks its 4th item; "<x,y>" clicks that
// pixel, 'text' types into the edit box clicked).
//
// Starts Python, publishes the DLL to it, initialises CvGlobals and loads all XML the
// way the original engine does. With --turns it then starts a new game on a map
// script and lets the AI play N turns.

#include "AutoEndTurn.h"
#include "AutoSaveStem.h"
#include "CrashHandler.h"
#include "Development.h"
#include "EngineClasses.h"
#include "GameCoreImports.h"
#include "GameFont.h"
#include "GameSession.h"
#include "HostVote.h"
#include "Times.h"
#include "LostPlayers.h"
#include "Door.h"
#include "Server.h"
#include "Net.h"
#include "SafeWords.h"
#include "PlayedBefore.h"
#include "PortMap.h"
#include "RulesMark.h"
#include "Starter.h"
#include "TailLink.h"
#include "MapCapture.h"
#include "Profiler.h"
#include "PythonHost.h"
#include "SaveFile.h"
#include "Screens.h"
#include "TurnWorker.h"
#include "Unimplemented.h"
#include "Updates.h"
#include "Utility.h"
#include "Xml.h"

#include "ArtPacks.h"
#include "core/AssetResolver.h"
#include "core/FileUtil.h"
#include "mods/ModList.h"
#include "mods/ModMark.h"
#include "mods_ini.h"
#include "render/Input.h"
#include "render/KeyMap.h"
#include "render/MapWindow.h"

#include "CvGameCoreDLL.h"
#include "CvArtFileMgr.h"
#include "CvEventReporter.h"
#include "CvGameAI.h"
#include "CvPopupInfo.h"
#include "CvGameTextMgr.h"
#include "CvGlobals.h"
#include "CyArgsList.h"
#include "CvInitCore.h"
#include "CvMap.h"
#include "CvSelectionGroup.h"
#include "FInputDevice.h"
#include "CvPlayerAI.h"
#include "CvPlot.h"
#include "CvUnit.h"
#include "CvXMLLoadUtility.h"
#include "CvDLLFAStarIFaceBase.h"
#include "FAStarNode.h"

#ifndef _WIN32
#include <unistd.h>
#endif
#include <pybind11/pybind11.h>

#include <windows.h>
#include <fstream>
#include <shlobj.h>
#ifdef __EMSCRIPTEN__
#include <emscripten/em_asm.h>
#elif !defined(_WIN32)
#include <spawn.h>
#include <unistd.h>
extern char** environ;
#endif

#include <array>
#include <cctype>
#include <cstdlib>
#include <chrono>
#include <format>
#include <future>
#include <cstdio>
#include <cwctype>
#include <filesystem>
#include <deque>
#include <functional>
#include <mutex>
#include <optional>
#include <random>
#include <set>
#include <sstream>
#include <tuple>
#include <unordered_map>
#include <string>

namespace fs = std::filesystem;
using namespace oc4;

#ifdef __EMSCRIPTEN__
#include <emscripten/emscripten.h>
#include <emscripten/threading.h>
// The page says what is being done (tools/wasm/start.js); it can draw only when the program waits a moment.
EM_JS_DEPS(oc4_step_words, "$UTF8ToString");
EM_ASYNC_JS(void, oc4_step_page, (const char* name), {
	if (!Module['oc4Step'])
		return;
	Module['oc4Step'](UTF8ToString(name));
	await new Promise(go => {
		const late = setTimeout(go, document.hidden ? 0 : 100);
		requestAnimationFrame(() => { clearTimeout(late); setTimeout(go); });
	});
});
static void oc4_step(const char* name)
{
	if (emscripten_is_main_runtime_thread()) // (the program for Node, a referee's, runs in another thread, has no page and cannot wait for one)
		oc4_step_page(name);
}
// The page's notice of a new version (tools/wasm/notice.js): where the player is, and the name of a save it wants made, or null.
EM_JS_DEPS(oc4_notice_words, "free,$UTF8ToString,$stringToNewUTF8");
EM_JS(char*, oc4_notice, (int shared, int covered), {
	const notice = parent.oc4Page?.notice;
	notice?.standing(shared ? 'shared' : 'alone', !!covered);
	return notice?.wanted ? stringToNewUTF8(notice.wanted) : 0;
});
EM_JS(void, oc4_notice_saved, (const char* path, double size), {
	const notice = parent.oc4Page?.notice;
	if (notice) {
		notice.wanted = '';
		notice.saved(UTF8ToString(path), size);
	}
});
#else
static void oc4_step(const char*) {}
#endif

namespace
{
	using host::documentsFolder;

	// What the program runs as next (a new multiplayer game, hosted from its save): these
	// options with the install's and the mod's of this run.
	std::optional<std::vector<std::wstring>> g_relaunch;
	std::string g_relay; // the server's game being played (Options::relay), chosen in the menu too
	// What comes after a game the player leaves (the game menu's main menu or load, a quick
	// load): the main menu (on that page) or that save, in the same window, as the original.
	struct NextGame
	{
		bool menu = false;
		std::string menuPage;
		fs::path load;
	};
	std::optional<NextGame> g_next;
	fs::path multiplayerFolder();
	fs::path multiplayerFile(const wchar_t* kind); // (where a multiplayer game's start is kept: below)

	struct Options
	{
		fs::path startDir = fs::current_path(); // (the engine then works in the Beyond the Sword folder)
		fs::path civ4Root;
		std::optional<fs::path> mod;
		fs::path pythonHome = OC4_DEFAULT_PYTHON_HOME;
		fs::path logDir; // DLL logs (xml.log, ...) are written only when set
		int turns = 0; // > 0: start a new game and let the AI play this many turns
		fs::path probeSave; // development: report how a save's parts line up
		fs::path load; // continue a saved game instead of starting a new one
		fs::path save; // save the game when done (or at --save-at, during autoplay)
		int saveAt = -1;
		fs::path exec; // development: run a Python file at the end (after the game, if any)
		fs::path execFirst; // ... or once the game is loaded or started (to set a test up)
		bool randLog = false; // log every synchronised random number to MessageControl.log (needs --log-dir)
		bool profile = false; // sample the autoplay and print where the time goes
		fs::path profileOut;  // also write folded stacks for flame graphs
		bool where = false;   // say where the game's files are (for oc4start) and end
		bool menu = false;    // the main menu first, then the game chosen there is played
		bool update = false;  // --update: install a newer release (an installed release build), then stop
		int updateFor = 0;    // --update-for: ... once the program of this process id has ended (oc4start's)
		bool updateCheck = false; // --update-check: say whether there is a newer release (for oc4start), then stop
		std::string menuPage; // ... opened on that page ("load")
		fs::path art;         // the art pack's folder (ArtPacks.h), given by the starter
		std::vector<std::wstring> kept; // the options a relaunch keeps: the install's, the mod's, Python's, the logs', the window's
		bool view = false;    // the map in a window
		bool play = false;    // ... where the active player gives the orders
		bool ownInterface = false; // ... with the host's interface instead of the game's
		fs::path screenshot;  // ... or rendered into a file
		unsigned viewWidth = 1600, viewHeight = 900;
		bool showFps = false; // the frame rate in the corner from the start
		bool wasdPan = false; // W A S D pan the map from the start (whatever the profile says)
		bool autoEndTurn = false; // idle turns end by themselves from the start (the same)
		bool noEdgeScroll = false; // the mouse at the window's edge does not scroll the map (the same)
		int uiScale = -1; // the interface's, in percent, 0 the window's density (-1: the profile's)
		int lookX = -1, lookY = -1;
		float lookDistance = -1; // (below 0: the game's start distance)
		double viewSeconds = 0; // development: close the window after this long
		std::string viewKeys;   // window keys pressed at the start (G grid, V fog of war, ...)
		int helpX = -1, helpY = -1; // development: print the plot help of this plot
		host::NewGameSettings game;
		// Multiplayer: host on this port, for this many humans in all; or join a host ("name:port").
		int hostPort = 0;
		bool serverLists = false; // what a server's game can be made with, printed
		std::vector<int> vacant; // a server's: the seats nobody has
		std::string relay; // a server's lobby (Door::relay): it says whether this player hosts the game, and links the players
		std::map<int, std::string> names; // ... the players' names, by their seat
		std::string referee; // a server's lobby and the key there (Server.h)
		bool secret = false; // a hidden game: the players are shown only what they may know (Net::hides)
		bool serve = false; // a server's game: hostPort for `humans` players and none here (Server.h)
		fs::path serveSave;  // ... kept in this file, turn by turn
		bool freePort = false; // hosting: the next free port when this one is taken (another game hosted here)
		bool noHeal = false; // hosting: healing failed in this game before: parted games start again instead
		int resynced = -1, resyncs = 0; // hosting: the turn this game was last started again at, as the games had parted; how often
		bool tailscale = false; // hosting: for friends on Tailscale (TailLink.h), nobody else
		bool openRouter = false; // hosting: the home router asked (UPnP) to let the Internet in
		int humans = 2;
		std::string join;
		int seat = -1; // (the seat this player had in the game before, to get it again: joining, or hosting it once more)
		host::Net::Patience patience; // hosting: how long a lost player is awaited, how many votes end it
		std::string menuJoin; // (the menu: joins the game at this address at once, from its waiting room)
	};

	// (what it remembers of multiplayer games, beside the profile)
	host::PlayedBefore playedBefore()
	{
		const fs::path folder = documentsFolder() / L"My Games" / L"openciv4";
		std::error_code ec;
		fs::create_directories(folder, ec);
		return host::PlayedBefore(folder);
	}

	// The key this player has to the game at an address, and its seat, if it was in that game last (0: none).
	uint64_t keyTo(const std::string& address, int& seat)
	{
		const auto last = playedBefore().last(); // (its address may be several: Net::addresses)
		if (!last || (last->address != address && (',' + last->address + ',').find(',' + address + ',') == std::string::npos) || (seat >= 0 && seat != last->seat))
			return 0;
		seat = last->seat;
		return last->key;
	}

	std::string g_playedMod; // (the mod's folder, for the game to return to)

	// This player's way to go on as the host should the host be lost (Net::setTakeOver): a port of its own, and
	// for a game over Tailscale the name there. Asked when it comes to that: the starter's question whether others
	// may join, the helper's door.
	void standBy(const std::string& name)
	{
		if (host::Net::relayed()) // (the lobby finds the others the way)
		{
			host::Net::get().setTakeOver(1, {}, [](uint16_t at) { return at == 0 || host::Net::get().open(at, false); });
			return;
		}
		const char* given = std::getenv("OC4_MP_PORT"); // (development: several copies on a computer)
		const uint16_t port = given ? uint16_t(std::atoi(given)) : uint16_t(2057 + std::random_device()() % 100);
		const bool friends = !name.empty();
		host::Net::get().setTakeOver(port, name.substr(0, name.find(':')), [friends](uint16_t at) {
			try
			{
				if (at == 0) // (not needed any more)
				{
					if (friends)
						host::TailLink::unhost();
					return true;
				}
				const bool here = std::getenv("OC4_MP_HERE") && !host::Starter::get();
				if (!host::Net::get().open(at, friends || here))
					return false;
				std::string why;
				if (friends && host::TailLink::host(at, why).empty())
					throw std::runtime_error("multiplayer: " + why);
				return true;
			}
			catch (const std::exception& e)
			{
				std::printf("  %s\n", e.what());
				std::fflush(stdout);
				return false;
			}
		});
	}

	std::wstring wideOf(const std::string& utf8)
	{
		std::wstring w(static_cast<size_t>(std::max(0, MultiByteToWideChar(CP_UTF8, 0, utf8.data(), int(utf8.size()), nullptr, 0))), L'\0');
		MultiByteToWideChar(CP_UTF8, 0, utf8.data(), int(utf8.size()), w.data(), int(w.size()));
		return w;
	}

	fs::path exeFolder()
	{
		wchar_t path[MAX_PATH]{};
		GetModuleFileNameW(nullptr, path, MAX_PATH);
		return fs::path(path).parent_path();
	}

	// A game in a window is played locked in: started by itself, this program starts the starter beside it with
	// the same options, and that starts this one again. (Tests without the lock: OC4_UNLOCKED=1. A picture
	// without a window, --screenshot, and turns without one need no starter.)
	[[noreturn]] void handToStarter(int argc, wchar_t** argv)
	{
#ifdef _WIN32
		const fs::path starter = exeFolder() / L"oc4start.exe";
#else
		wchar_t path[MAX_PATH]{};
		GetModuleFileNameW(nullptr, path, MAX_PATH);
		std::error_code ec;
		const fs::path here = fs::canonical(path, ec).parent_path(), starter = (ec ? exeFolder() : here) / "oc4start"; // (not a link's folder)
#endif
		if (!fs::exists(starter))
			throw std::runtime_error("OpenCiv4's starter is missing: " + utf8Path(starter) + ". It starts the game so that mods, saves and other players cannot reach the rest of the computer");
#ifdef _WIN32
		// (the rest of the command line as it came: its quotes stay right)
		const wchar_t* rest = GetCommandLineW();
		for (bool quoted = false; *rest && (quoted || (*rest != L' ' && *rest != L'\t')); ++rest)
			if (*rest == L'"')
				quoted = !quoted;
		(void)argc, (void)argv;
		std::wstring line = L"\"" + starter.wstring() + L"\"" + rest;
		STARTUPINFOW si{ sizeof(si) };
		PROCESS_INFORMATION pi{};
		if (CreateProcessW(starter.c_str(), line.data(), nullptr, nullptr, TRUE, 0, nullptr, nullptr, &si, &pi))
			std::exit(0);
#else
		std::vector<std::string> strings{ starter.string() };
		for (int i = 1; i < argc; ++i)
			strings.push_back(fs::path(argv[i]).string());
		std::vector<char*> args;
		for (std::string& a : strings)
			args.push_back(a.data());
		args.push_back(nullptr);
		execv(args[0], args.data());
#endif
		throw std::runtime_error("OpenCiv4's starter does not start: " + utf8Path(starter));
	}

	// Where Beyond the Sword is installed, when nothing says: the folder the game's installer
	// records (Firaxis' registry key, INSTALLDIR its Beyond the Sword folder), else a Steam
	// library that has it, else a GOG install or a folder of games. A Civ4 root holds Assets
	// and "Beyond the Sword". Wine prefixes (inside .app bundles, drive_c) are never searched.
	// hint: set when Steam lists the game as installed but its folder holds no game files.
	fs::path findCiv4(std::string& hint)
	{
		const auto isRoot = [](const fs::path& p) {
			std::error_code ec;
			return !p.empty() && fs::is_directory(p / "Assets", ec) && fs::is_directory(p / "Beyond the Sword", ec);
		};
		const auto readValue = [](HKEY root, const wchar_t* key, const wchar_t* value) -> std::wstring {
			wchar_t data[1024]{};
			DWORD size = sizeof(data);
			if (RegGetValueW(root, key, value, RRF_RT_REG_SZ, nullptr, data, &size) != ERROR_SUCCESS)
				return {};
			return data;
		};
		for (const wchar_t* key : { L"SOFTWARE\\WOW6432Node\\Firaxis Games\\Sid Meier's Civilization 4 - Beyond the Sword",
				 L"SOFTWARE\\Firaxis Games\\Sid Meier's Civilization 4 - Beyond the Sword" })
			if (const std::wstring dir = readValue(HKEY_LOCAL_MACHINE, key, L"INSTALLDIR"); !dir.empty())
			{
				fs::path p = fs::path(dir);
				if (!p.has_filename())
					p = p.parent_path();
				for (const fs::path& candidate : { p, p.parent_path() })
					if (isRoot(candidate))
						return candidate;
			}
		// GOG's installer records its folder under its game ID (1760534591, from GOG's offline
		// installer: innoextract --gog-game-id); the game files are in Civ4 inside it.
		for (const wchar_t* key : { L"SOFTWARE\\WOW6432Node\\GOG.com\\Games\\1760534591", L"SOFTWARE\\GOG.com\\Games\\1760534591" })
			if (const std::wstring dir = readValue(HKEY_LOCAL_MACHINE, key, L"path"); !dir.empty())
				for (const fs::path& candidate : { fs::path(dir), fs::path(dir) / "Civ4" })
					if (isRoot(candidate))
						return candidate;
		// Steam: its own folder, then the libraries libraryfolders.vdf lists ("path" "D:\\SteamLibrary").
		std::vector<fs::path> steams, libraries;
		if (const std::wstring steam = readValue(HKEY_CURRENT_USER, L"Software\\Valve\\Steam", L"SteamPath"); !steam.empty())
			steams.push_back(fs::path(steam));
		const char* homeEnv = std::getenv("HOME");
		const fs::path home = homeEnv ? fs::path(homeEnv) : fs::path();
#ifndef _WIN32
		if (!home.empty())
		{
#ifdef __APPLE__
			steams.push_back(home / "Library" / "Application Support" / "Steam");
#else
			// (Steam for Linux: its own link, the default folder, Flatpak, Snap)
			steams.push_back(home / ".steam" / "steam");
			steams.push_back(home / ".local" / "share" / "Steam");
			steams.push_back(home / ".var" / "app" / "com.valvesoftware.Steam" / ".local" / "share" / "Steam");
			steams.push_back(home / "snap" / "steam" / "common" / ".local" / "share" / "Steam");
#endif
		}
#endif
		for (const fs::path& steam : steams)
		{
			libraries.push_back(steam);
			std::ifstream vdf(steam / "steamapps" / "libraryfolders.vdf");
			for (std::string line; std::getline(vdf, line);)
				if (const size_t key = line.find("\"path\""); key != std::string::npos)
				{
					const size_t a = line.find('"', key + 6), b = a == std::string::npos ? a : line.rfind('"');
					if (a != std::string::npos && b > a)
					{
						std::string path = line.substr(a + 1, b - a - 1), unescaped;
						for (size_t i = 0; i < path.size(); ++i)
							if (path[i] == '\\' && i + 1 < path.size() && path[i + 1] == '\\')
								unescaped += '\\', ++i;
							else
								unescaped += path[i];
						libraries.push_back(fs::u8path(unescaped));
					}
				}
		}
		for (const fs::path& library : libraries)
			if (const fs::path p = library / "steamapps" / "common" / "Sid Meier's Civilization IV Beyond the Sword"; isRoot(p))
				return p;
		// Steam for macOS and Linux has no files for the game (app 8800): it marks it installed and
		// leaves its folder empty (seen 2026-12-13 in Steam for Mac's content_log: "0 mounted depots").
		std::error_code ec;
		for (const fs::path& library : libraries)
			if (fs::exists(library / "steamapps" / "appmanifest_8800.acf", ec))
			{
				hint = "Steam lists Beyond the Sword as installed in " + (library / "steamapps" / "common").string()
					+ ", but no game files are there: Steam has the game for Windows only. Download its Windows files there with steamcmd (+@sSteamCmdForcePlatformType windows +force_install_dir <that folder>/\"Sid Meier's Civilization IV Beyond the Sword\" +login <account> +app_update 8800 validate), or unpack GOG's offline installer with innoextract into ~/Games";
				break;
			}
		// A GOG install or a folder of games: each folder in these, and in it Civ4 (GOG's own
		// layout) or game/Civ4 (GOG's offline installer unpacked by innoextract, seen 2026-12-13).
		std::vector<fs::path> bases;
#ifdef _WIN32
		bases.push_back("C:\\GOG Games");
#endif
		if (!home.empty())
			for (const char* name : { "Games", "GOG Games", "Applications" })
				bases.push_back(home / name);
#ifdef __APPLE__
		bases.push_back("/Applications");
#endif
		for (const fs::path& base : bases)
		{
			if (!fs::is_directory(base, ec))
				continue;
			for (fs::directory_iterator it(base, fs::directory_options::skip_permission_denied, ec), end; !ec && it != end; it.increment(ec))
			{
				const fs::path folder = it->path();
				if (folder.extension() == ".app" || !it->is_directory(ec))
					continue;
				for (const fs::path& candidate : { folder, folder / "Civ4", folder / "game" / "Civ4" })
					if (isRoot(candidate))
						return candidate;
			}
		}
		return {};
	}

	Options parseArgs(int argc, wchar_t** argv)
	{
		Options o;
		if (wchar_t env[MAX_PATH]; GetEnvironmentVariableW(L"OC4_CIV4_DIR", env, MAX_PATH) > 0)
			o.civ4Root = env;
		// (a copy shipped with its Python: the standard library in "python" beside it, Lib/ on
		// Windows, lib/python2.7/ elsewhere; in a macOS app, Contents/Resources/python)
		for (const fs::path& home : { exeFolder() / "python", exeFolder().parent_path() / "Resources" / "python" })
			if (std::error_code ec; fs::exists(home / "Lib" / "os.py", ec) || fs::exists(home / "lib" / "python2.7" / "os.py", ec))
			{
				o.pythonHome = home;
				break;
			}
		for (int i = 1; i < argc; ++i)
		{
			const std::wstring a = argv[i];
			const auto next = [&]() -> fs::path {
				if (i + 1 >= argc)
					throw std::runtime_error("missing value for an option");
				return argv[++i];
			};
			if (a == L"--civ4" || a == L"--mod" || a == L"--python-home" || a == L"--log-dir" || a == L"--view-size" || a == L"--ui-scale" || a == L"--art")
				if (i + 1 < argc)
					o.kept.insert(o.kept.end(), { a, argv[i + 1] });
			if (a == L"--civ4")
				o.civ4Root = next();
			else if (a == L"--mod")
				o.mod = next();
			else if (a == L"--python-home")
				o.pythonHome = next();
			else if (a == L"--log-dir")
				o.logDir = next();
			else if (a == L"--art")
				o.art = next();
			else if (a == L"--menu-page")
				o.menuPage = next().string();
			else if (a == L"--turns")
				o.turns = std::stoi(next().wstring());
			else if (a == L"--map")
				o.game.mapScript = next().string();
			else if (a == L"--difficulty")
				o.game.handicap = "HANDICAP_" + next().string();
			else if (a == L"--server-lists")
				o.serverLists = true;
			else if (a == L"--vacant") // (seats, 1,2)
				for (const std::string& seat : host::setup::splitList(next().string()))
					o.vacant.push_back(std::stoi(seat));
			else if (a == L"--speed")
				o.game.gameSpeed = "GAMESPEED_" + next().string();
			else if (a == L"--size")
				o.game.worldSize = "WORLDSIZE_" + next().string();
			else if (a == L"--climate")
				o.game.climate = next().string();
			else if (a == L"--sea")
				o.game.seaLevel = next().string();
			else if (a == L"--era")
				o.game.era = next().string();
			else if (a == L"--players")
				o.game.players = std::stoi(next().wstring());
			else if (a == L"--option")
				o.game.options.push_back(host::setup::parseOption(next().string()));
			else if (a == L"--advanced-start-points")
				o.game.advancedStartPoints = host::setup::number(next().string(), "--advanced-start-points");
			else if (a == L"--victories")
				o.game.victories = host::setup::parseVictories(next().string());
			else if (a == L"--map-option")
			{
				const auto [option, value] = host::setup::parseMapOption(next().string());
				o.game.mapOptions.insert_or_assign(option, value);
			}
			else if (a == L"--slot")
			{
				auto [slot, set] = host::setup::parseSlot(next().string());
				o.game.slots.insert_or_assign(slot, std::move(set));
			}
			else if (a == L"--load")
				o.load = next();
			else if (a == L"--host")
				o.hostPort = std::stoi(next().wstring());
			else if (a == L"--serve") // (port, the file the game is kept in)
			{
				o.serve = true;
				o.hostPort = std::stoi(next().wstring());
				o.serveSave = next();
			}
			else if (a == L"--seat-name") // (a server's: 1=Anna)
			{
				const std::string said = fs::path(next()).string();
				if (const size_t cut = said.find('='); cut != said.npos)
					o.names[std::atoi(said.c_str())] = said.substr(cut + 1);
			}
			else if (a == L"--relay") // (a server's lobby, ws://...)
				o.relay = next().string();
			else if (a == L"--referee") // (a server's lobby, ws://..., the key in OC4_REFEREE_KEY or, a page's, after it: hosts a game there without a seat)
			{
				const char* key = std::getenv("OC4_REFEREE_KEY");
				o.serve = true;
				o.referee = next().string();
				if (o.referee.find(' ') == o.referee.npos)
					o.referee += std::string(" ") + (key ? key : "");
			}
			else if (a == L"--secret") // (with --serve or --referee: the players are shown only what they may know)
				o.secret = true;
			else if (a == L"--free-port")
				o.freePort = true;
			else if (a == L"--no-heal")
				o.noHeal = true;
			else if (a == L"--resynced")
			{
				o.resynced = std::stoi(next().wstring());
				o.resyncs = std::stoi(next().wstring());
			}
			else if (a == L"--tailscale")
				o.tailscale = true;
			else if (a == L"--away") // (minutes, 0 for ever; the votes needed, in percent of those still there)
			{
				o.patience.minutes = std::clamp(std::stoi(next().wstring()), 0, 24 * 60);
				o.patience.percent = std::clamp(std::stoi(next().wstring()), 1, 100);
			}
			else if (a == L"--turn-timer") // (the turns' time limit, of CIV4TurnTimerInfo.xml; -1 none)
				o.patience.timer = std::stoi(next().wstring());
			else if (a == L"--open-router")
				o.openRouter = true;
			else if (a == L"--humans")
				o.humans = std::stoi(next().wstring());
			else if (a == L"--join")
				o.join = next().string();
			else if (a == L"--seat")
				o.seat = std::stoi(next().wstring());
			else if (a == L"--menu-join")
			{
				o.menuJoin = next().string();
				o.menu = true;
			}
			else if (a == L"--save")
				o.save = next();
			else if (a == L"--exec-first")
				o.execFirst = next();
			else if (a == L"--exec")
				o.exec = next();
			else if (a == L"--rand-log")
				o.randLog = true;
			else if (a == L"--profile")
				o.profile = true;
			else if (a == L"--profile-out")
			{
				o.profile = true;
				o.profileOut = next();
			}
			else if (a == L"--save-at")
				o.saveAt = std::stoi(next().wstring());
			else if (a == L"--probe-save")
				o.probeSave = next();
			else if (a == L"--civ")
				o.game.civilization = next().string(); // (the human's: CIVILIZATION_..., a scenario's player of it)
			else if (a == L"--leader")
				o.game.leader = next().string();
			else if (a == L"--seed")
				o.game.seed = static_cast<unsigned>(std::stoul(next().wstring()));
			else if (a == L"--view")
				o.view = true;
			else if (a == L"--where")
				o.where = true;
			else if (a == L"--menu")
				o.menu = true;
			else if (a == L"--update")
				o.update = true;
			else if (a == L"--update-for")
			{
				o.update = true;
				o.updateFor = std::stoi(next().wstring());
			}
			else if (a == L"--update-check")
				o.updateCheck = true;
			else if (a == L"--play")
				o.view = o.play = true;
			else if (a == L"--own-interface")
				o.ownInterface = true;
			else if (a == L"--screenshot")
			{
				o.view = true;
				o.screenshot = next();
			}
			else if (a == L"--view-size")
			{
				if (std::swscanf(next().wstring().c_str(), L"%ux%u", &o.viewWidth, &o.viewHeight) != 2)
					throw std::runtime_error("--view-size takes WxH");
			}
			else if (a == L"--show-fps")
				o.showFps = true;
			else if (a == L"--wasd-pan")
				o.wasdPan = true;
			else if (a == L"--auto-end-turn")
				o.autoEndTurn = true;
			else if (a == L"--no-edge-scroll")
				o.noEdgeScroll = true;
			else if (a == L"--ui-scale")
				o.uiScale = std::stoi(next().wstring());
			else if (a == L"--plot-help")
			{
				if (std::swscanf(next().wstring().c_str(), L"%d,%d", &o.helpX, &o.helpY) != 2)
					throw std::runtime_error("--plot-help takes X,Y");
			}
			else if (a == L"--keys")
				o.viewKeys = next().string();
			else if (a == L"--view-seconds")
				o.viewSeconds = std::stod(next().wstring());
			else if (a == L"--look")
			{
				if (std::swscanf(next().wstring().c_str(), L"%d,%d,%f", &o.lookX, &o.lookY, &o.lookDistance) < 2)
					throw std::runtime_error("--look takes X,Y[,distance]");
			}
			else
				throw std::runtime_error("unknown option");
		}
		if (argc <= 1)
			o.menu = true; // (started as a game is: its menu)
#ifndef _WIN32
		if (o.mod)
		{
			std::string native = utf8Path(*o.mod);
			std::replace(native.begin(), native.end(), '\\', '/');
			o.mod = fs::u8path(native);
		}
#endif
#ifndef __EMSCRIPTEN__ // (in a browser the page itself is the lock: it reaches the folder the player chose and its own storage, and no program)
		if ((o.view || o.menu) && o.screenshot.empty() && !o.where && !o.update && !o.updateCheck && !host::Starter::get() && !std::getenv("OC4_UNLOCKED"))
			handToStarter(argc, argv);
#endif
		o.humans = std::max(o.hostPort && !o.serve ? 2 : 1, o.humans); // (through a server one may play alone)
		if (o.serve)
			o.game.humans = o.humans;
		std::string hint;
		if (o.civ4Root.empty() && !o.update && !o.updateCheck)
			o.civ4Root = findCiv4(hint);
		if (o.civ4Root.empty() && o.where)
			std::printf("hint\t%s\n", hint.c_str()); // (the starter asks the player for its folder)
		else if (o.civ4Root.empty() && !o.update && !o.updateCheck)
			throw std::runtime_error("Beyond the Sword not found: pass --civ4 <folder with Assets, Warlords, Beyond the Sword> or set OC4_CIV4_DIR" + (hint.empty() ? std::string() : ". " + hint));
		if (const auto first = o.game.slots.find(0); o.hostPort && first != o.game.slots.end() && first->second.status == host::SlotSetting::Status::AI)
			throw std::runtime_error("--slot 0=ai (watching the AI play) is for a single player game, not with --host");
		// The engine works in the Beyond the Sword folder: resolve command line paths first.
		for (fs::path* p : { &o.civ4Root, &o.pythonHome, &o.logDir, &o.probeSave, &o.load, &o.save, &o.exec, &o.execFirst, &o.profileOut, &o.screenshot, &o.serveSave })
			if (!p->empty())
				*p = fs::absolute(*p);
		// (--map is a map script's name, or a scenario's file: a file here is resolved too)
		if (std::error_code ec; !o.game.mapScript.empty() && fs::is_regular_file(o.game.mapScript, ec))
			o.game.mapScript = fs::absolute(o.game.mapScript).string();
		return o;
	}

	// A save that cannot be played, as main()'s cannotLoad tells it ("\t<why>\t<the file>[\t<its mod>]"), in English: the menu's words
	// in oc4menu.py's _said, for the log and for a program that has no menu to say it in.
	std::string saidInEnglish(const std::string& why)
	{
		std::vector<std::string> part;
		for (size_t at = 1, end; at <= why.size(); at = end + 1)
			part.push_back(why.substr(at, (end = std::min(why.find('\t', at), why.size())) - at));
		const std::string name = part.size() > 1 ? part[1] : std::string(), kind = part.empty() ? std::string() : part[0];
		if (kind == "missing")
			return "Load Failed. " + name + ": The specified file does not exist.";
		if (kind == "version")
			return "Load Failed. " + name + " is from another version of the game, which cannot be read here.";
		if (kind == "mod")
		{
			std::string mod = part.size() > 2 ? part[2] : std::string(); // (Mods\Name\: its name)
			while (!mod.empty() && (mod.back() == '\\' || mod.back() == '/'))
				mod.pop_back();
			return "Load Failed. " + name + " needs the mod " + mod.substr(mod.find_last_of("\\/") + 1) + ", which is not here.";
		}
		if (kind == "damaged")
			return "Load Failed. " + name + " cannot be read: it is damaged, or it is not a saved game.";
		return why;
	}

	bool stage(const char* name, const std::function<bool()>& fn)
	{
		const auto t0 = std::chrono::steady_clock::now();
		const bool ok = fn();
		const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
		std::printf("  %-34s %s %8.1f ms\n", name, ok ? "ok    " : "FAILED", ms);
		return ok;
	}

	// The game's code (FInputDevice::KB_..., as its hotkeys have it) of a Windows key; -1 none.
	unsigned scriptedKey(char c)
	{
		// ("%1" ... "%9", "%0", "%-", "%=": F1 ... F12, the advisors' keys and F11 the globe)
		if (c >= '1' && c <= '9')
			return render::key::F1 + unsigned(c - '1');
		if (c == '0' || c == '-' || c == '=')
			return render::key::F1 + (c == '0' ? 9u : c == '-' ? 10u : 11u);
		switch (c)
		{
		case 'u': return render::key::Up;
		case 'd': return render::key::Down;
		case 'l': return render::key::Left;
		case 'r': return render::key::Right;
		case 'e': return render::key::Return;
		case 't': return render::key::Tab;
		case 'b': return render::key::Back;
		case 'x': return render::key::Escape; // (into the window: what holds the right button sees it first)
		case 'h': return render::key::Home;
		case 'i': return render::key::Insert;
		case 'p': return render::key::Pause;
		case ',': return render::key::Comma;
		case '.': return render::key::Period;
		default: return 0;
		}
	}

	int gameKey(unsigned vk)
	{
		if (vk >= 'A' && vk <= 'Z')
			return FInputDevice::KB_A + int(vk - 'A');
		if (vk >= '0' && vk <= '9')
			return FInputDevice::KB_0 + int(vk - '0');
		if (vk >= render::key::F1 && vk <= render::key::F12)
			return FInputDevice::KB_F1 + int(vk - render::key::F1);
		if (vk >= render::key::Numpad0 && vk <= render::key::Numpad9)
			return FInputDevice::KB_NUMPAD0 + int(vk - render::key::Numpad0);
		switch (vk)
		{
		case render::key::Escape: return FInputDevice::KB_ESCAPE;
		case render::key::Return: return FInputDevice::KB_RETURN;
		case render::key::Space: return FInputDevice::KB_SPACE;
		case render::key::Tab: return FInputDevice::KB_TAB;
		case render::key::Back: return FInputDevice::KB_BACKSPACE;
		case render::key::Minus: return FInputDevice::KB_MINUS;
		case render::key::Plus: return FInputDevice::KB_EQUALS;
		case render::key::Comma: return FInputDevice::KB_COMMA;
		case render::key::Period: return FInputDevice::KB_PERIOD;
		case render::key::Semicolon: return FInputDevice::KB_SEMICOLON;
		case render::key::Slash: return FInputDevice::KB_SLASH;
		case render::key::Grave: return FInputDevice::KB_GRAVE;
		case render::key::LBracket: return FInputDevice::KB_LBRACKET;
		case render::key::Backslash: return FInputDevice::KB_BACKSLASH;
		case render::key::RBracket: return FInputDevice::KB_RBRACKET;
		case render::key::Apostrophe: return FInputDevice::KB_APOSTROPHE;
		case render::key::Insert: return FInputDevice::KB_INSERT;
		case render::key::Delete: return FInputDevice::KB_DELETE;
		case render::key::End: return FInputDevice::KB_END;
		case render::key::Home: return FInputDevice::KB_HOME; // (Next City; Fn+Left on a Mac)
		case render::key::Prior: return FInputDevice::KB_PGUP;
		case render::key::Next: return FInputDevice::KB_PGDN;
		case render::key::Up: return FInputDevice::KB_UP;
		case render::key::Down: return FInputDevice::KB_DOWN;
		case render::key::Left: return FInputDevice::KB_LEFT;
		case render::key::Right: return FInputDevice::KB_RIGHT;
		default: return -1;
		}
	}

	// The other civilizations' moves shown (Show Enemy Moves / Show Friendly Moves): a group whose
	// move ends where the player sees it gets a mission timer (CvSelectionGroup::updateMissionTimer,
	// 4 game updates and one more a plot moved), the camera is told to look at it, and its owner
	// moves nothing else while it is busy (CvPlayerAI::AI_unitUpdate waits for !hasBusyUnit): one
	// group at a time, a stack as one. The timer counts game updates, so these run a slice of time
	// apart while one is on, as the original's engine does; with nothing shown they run flat out.
	// (Measured in the original under Wine: a game update every 0.26 s, a shown move every 4 updates.)
	constexpr std::chrono::milliseconds kShownMoveSlice{ 250 };
	// (OpenCiv4's own option Quick enemy moves: 0.6 s a move instead of 1 s; the camera still goes to
	// each and the unit's walk ends before the next starts, so the player can follow them)
	constexpr std::chrono::milliseconds kQuickShownMoveSlice{ 150 };
	bool shownMoveOn()
	{
		for (int p = 0; p < MAX_PLAYERS; ++p)
			if (const CvPlayerAI& player = CvPlayerAI::getPlayerNonInl(static_cast<PlayerTypes>(p));
				player.isAlive() && player.isTurnActive() && !player.isHuman() && player.hasBusyUnit())
				return true;
		return false;
	}

	// Of the game's controls, those the host can do: all but the multiplayer game's (chat,
	// pings, its administration) and the map's signs.
	// The controls that open a screen of the game's: the advisors, the Civilopedia, Victory, Info.
	bool screenControl(int control)
	{
		switch (control)
		{
		case CONTROL_DOMESTIC_SCREEN:
		case CONTROL_FINANCIAL_SCREEN:
		case CONTROL_CIVICS_SCREEN:
		case CONTROL_FOREIGN_SCREEN:
		case CONTROL_MILITARY_SCREEN:
		case CONTROL_TECH_CHOOSER:
		case CONTROL_RELIGION_SCREEN:
		case CONTROL_CORPORATION_SCREEN:
		case CONTROL_ESPIONAGE_SCREEN:
		case CONTROL_VICTORY_SCREEN:
		case CONTROL_INFO:
		case CONTROL_CIVILOPEDIA:
			return true;
		default:
			return false;
		}
	}

	bool playableControl(int control)
	{
		switch (control)
		{
		case CONTROL_PING:
		case CONTROL_SIGN:
		case CONTROL_CHAT_ALL:
		case CONTROL_CHAT_TEAM:
		case CONTROL_DIPLOMACY:
		case CONTROL_ORTHO_CAMERA:
		case CONTROL_CYCLE_CAMERA_FLYING_MODES:
		case CONTROL_FLYING_CAMERA:
		case CONTROL_MOUSE_FLYING_CAMERA:
			return false;
		default:
			return true;
		}
	}

	// (the play log: the map as the engine sees it, a mod's viewport's coordinates, and what the
	// active team knows of it)
	void logMapKnown(const char* when)
	{
		CvMap& map = GC.getMap();
		const TeamTypes team = GC.getGame().getActiveTeam();
		int revealed = 0, placed = 0;
		for (int i = 0; i < map.numPlots(); ++i)
			if (CvPlot* plot = map.plotByIndex(i))
			{
				revealed += team != NO_TEAM && plot->isRevealed(team, false);
				placed += plot->getX() >= 0 && plot->getX() < map.getGridWidth() && plot->getY() >= 0 && plot->getY() < map.getGridHeight();
			}
		std::printf("  the map %s: %d plots of %dx%d, %d with their place on it, %d revealed to team %d\n", when, map.numPlots(), map.getGridWidth(),
			map.getGridHeight(), placed, revealed, int(team));
	}

	// The way the selected units would take to a plot of the window, as the original engine
	// draws it while the right button is held: the game core's interface pathfinder (the turn
	// each plot is reached in is its nodes' m_iData2). Its plots are the window's: a mod's
	// viewport callbacks look them up in GC.getMapExternal().
	render::MapWindow::PathView findPath(host::Interface& ui, std::pair<int, int> target)
	{
		render::MapWindow::PathView way;
		CvUnit* head = ui.getHeadSelectedUnit();
		CvSelectionGroup* group = ui.getSelectionList();
		const CvPlot* from = head ? head->plot() : nullptr;
		if (!from || !group || head->getOwner() != GC.getGame().getActivePlayer())
			return way;
		const int startX = from->getX(), startY = from->getY();
		const auto [destX, destY] = target;
		if (destX < 0 || (startX == destX && startY == destY))
			return way;
		FAStar* finder = &GC.getInterfacePathFinder();
		gDLL->getFAStarIFace()->SetData(finder, group);
		const bool found = head->getDomainType() != DOMAIN_AIR &&
			gDLL->getFAStarIFace()->GeneratePath(finder, startX, startY, destX, destY, false, MOVE_DECLARE_WAR, true);
		if (!found)
		{
			// (no way there: a red line straight to it)
			way.reachable = false;
			way.points = { { from->getX(), from->getY(), 1 }, { target.first, target.second, 1 } };
			return way;
		}
		for (const FAStarNode* n = gDLL->getFAStarIFace()->GetLastNode(finder); n; n = n->m_pParent)
			way.points.push_back({ n->m_iX, n->m_iY, n->m_iData2 });
		std::ranges::reverse(way.points);
		// (an enemy the units see there: the move ends in an attack, its ring red; a worker's road
		// there, Route To: its rings green)
		way.attack = GC.getMap().plot(destX, destY)->isVisibleEnemyUnit(head->getOwner());
		way.route = ui.getInterfaceMode() == INTERFACEMODE_ROUTE_TO;
		return way;
	}

	// The selected units' own way, as the original draws it while they are selected with no button
	// held (seen in Wine, testgames/shots/wine-gopath): the Go To orders their group already has
	// (MISSION_MOVE_TO from the head of its mission queue on), each a leg from where the one
	// before ends. The first has its turns' rings; those queued after it (Shift) are dots to a
	// green ring without a number. The key says what it was found for.
	using MissionKey = std::vector<int>;
	MissionKey missionKey(host::Interface& ui)
	{
		MissionKey key;
		const CvUnit* head = ui.getHeadSelectedUnit();
		const CvSelectionGroup* group = head ? head->getGroup() : nullptr;
		if (!group || head->getOwner() != GC.getGame().getActivePlayer() || !group->plot())
			return key;
		key = { group->plot()->getX(), group->plot()->getY(), GC.getGame().getGameTurn() };
		for (CLLNode<MissionData>* n = group->headMissionQueueNode(); n && n->m_data.eMissionType == MISSION_MOVE_TO; n = group->nextMissionQueueNode(n))
			key.insert(key.end(), { n->m_data.iData1, n->m_data.iData2 });
		return key.size() > 3 ? key : MissionKey{};
	}
	render::MapWindow::PathView missionPath(host::Interface& ui, const MissionKey& key)
	{
		render::MapWindow::PathView way;
		way.mission = true;
		CvUnit* head = ui.getHeadSelectedUnit();
		CvSelectionGroup* group = head ? head->getGroup() : nullptr;
		if (key.size() < 5 || !group)
			return way;
		FAStar* finder = &GC.getInterfacePathFinder();
		gDLL->getFAStarIFace()->SetData(finder, group);
		int x = key[0], y = key[1];
		way.points.push_back({ x, y, 1 });
		for (size_t i = 3; i + 1 < key.size(); i += 2)
		{
			const int toX = key[i], toY = key[i + 1];
			if (toX == x && toY == y)
				continue;
			// (a leg the pathfinder finds no way for ends the way there)
			if (!gDLL->getFAStarIFace()->GeneratePath(finder, x, y, toX, toY, false, MOVE_DECLARE_WAR, true))
				break;
			// (the orders queued after the first: their plots without turns, turn 0; the window draws
			// them as dots to a green ring without a number)
			const bool queued = !way.legEnds.empty();
			std::vector<render::MapWindow::PathView::Point> leg;
			for (const FAStarNode* n = gDLL->getFAStarIFace()->GetLastNode(finder); n && n->m_pParent; n = n->m_pParent)
				leg.push_back({ n->m_iX, n->m_iY, queued ? 0 : n->m_iData2 });
			std::ranges::reverse(leg);
			way.points.insert(way.points.end(), leg.begin(), leg.end());
			way.legEnds.push_back(way.points.size() - 1);
			x = toX, y = toY;
		}
		if (way.points.size() < 2)
			way.points.clear();
		else
			way.legEnds.pop_back(); // (the last is the way's end)
		return way;
	}

	// Playing the active player's side: the window's clicks and keys become the orders the
	// original's interface gives: units selected and moved through the DLL's selection list,
	// the game's actions (CvActionInfo: missions, commands, builds, promotions, controls) from
	// their buttons and hotkeys through CvGame::handleAction, a plot for the interface mode one
	// asks for; the AI plays its turns in between.
	// (keys: --keys, those still to come; what this game leaves of them goes on to the menu)
	void runPlay(const Options& opt, render::MapWindow& window, host::MapCapture& capture, host::GameSession& session, host::Utility& utility,
		std::string& keys, const host::HostingStep* hosting = nullptr) // (hosting: a referee's, who watches the game of others and has no part in it)
	{
		using Clock = std::chrono::steady_clock;
		host::Interface& ui = utility.gameInterface();
		CvGame& game = GC.getGame();
		window.setPlaying(true);
		ui.minimapTerrainColors = window.terrainColors(); // (for the replays the saves keep; before the game's thread starts)
		// Sound in a game played by hand (OC4_SOUND: 1 in a scripted one too, mute to run it
		// unheard, 0 none); what plays is around the camera, the music the active player's era's.
		host::Sounds& sounds = utility.sounds();
		if (const char* s = std::getenv("OC4_SOUND"); s ? std::string_view(s) != "0" : opt.viewSeconds <= 0)
			sounds.start(s && std::string_view(s) == "mute");
		window.setSoundHandler([&sounds](const std::string& tag, float x, float y) { sounds.play(tag, host::Sounds::Place{ x, y }); });
		window.setMovieSound([&sounds](std::shared_ptr<const audio::Pcm> pcm) { return sounds.playMovie(std::move(pcm)); },
			[&sounds](uint64_t voice) { sounds.stopMovie(voice); });
		std::string era;
		// (before each frame: what is heard there, and the game's messages to the player)
		// The camera's distances (GlobalDefines, world units) in plots, as window.look() gives
		// them: the closest zoom, the start's, the farthest before the map view.
		const float plotSize = std::max(GC.getPLOT_SIZE(), 1.0f);
		const auto cameraPlots = [&](const char* define, float fallback) {
			const float v = GC.getDefineFLOAT(define);
			return (v > 0 ? v : fallback) / plotSize;
		};
		const float cameraNearest = cameraPlots("CAMERA_MIN_DISTANCE", 700), cameraStart = cameraPlots("CAMERA_START_DISTANCE", 2200),
			cameraTop = std::max(cameraPlots("CAMERA_SMALLEST_MAX_DISTANCE", 7000), cameraNearest + 1);
		// (busy: the game and Python are the worker's. Only a map with viewports of a mod's own needs Python for
		// a plot's place in the window: its pictures then stay as they were until the worker is done.)
		const bool viewports = host::plotsTranslated();
		std::pair<bool, uint64_t> unitPlacesFor{};
		Clock::time_point unitPlacesAt{};
		const auto hear = [&](bool busy) {
			const auto look = window.look();
			ui.cameraPlotX = static_cast<int>(std::floor(look.x)); // (for Home and End with no city selected)
			ui.cameraPlotY = static_cast<int>(std::floor(look.y));
			// (the original's zoom against its camera's distance: CyCamera.GetZoom and
			// GetCurrentPosition in Wine, 0 to 1 in six steps, are within 1% of this)
			const float zoom = std::sqrt(std::max(0.0f, look.distance - cameraNearest) * plotSize / 21754.0f);
			sounds.update({ look.x, look.y, look.distance, zoom, look.eyeX, look.eyeY, look.eyeZ }, era);
			std::vector<render::MapWindow::Message> lines;
			// (under a talk's window, as the original's: seen on Windows, testgames/shots/pn50-cheat b3 to b5)
			for (const auto& m : ui.shownMessages())
				lines.push_back({ host::gameMarkup(m.text.c_str()), { m.color.r, m.color.g, m.color.b } });
			window.setMessages(std::move(lines));
			if (!viewports || !busy)
			{
				std::vector<render::MapWindow::MessagePlace> places;
				for (auto& p : ui.messagePlaces())
				{
					const auto [x, y] = viewports ? host::windowPlot({ p.x, p.y }) : std::pair{ p.x, p.y };
					places.push_back({ std::move(p.icon), { p.color.r, p.color.g, p.color.b }, x, y, p.offScreen, p.onScreen });
				}
				window.setMessagePlaces(std::move(places));
			}
			// The unit layer's bubbles: the game core says which units (the option chosen) and whether one out of
			// view has one at the edge. "Enemies in Territory" is its one option that leaves the choice to the
			// engine (m_bTestEnemyVisibility, every army given): by its name, the enemies' on our team's land.
			// (four times a second: the core looks at every plot for every player)
			if (const auto layer = std::pair(utility.engine().unitLayer.load(), utility.engine().globeVersion.load()); layer != unitPlacesFor)
				unitPlacesFor = layer, unitPlacesAt = {};
			if (!busy && utility.engine().unitLayer && game.getActivePlayer() != NO_PLAYER && Clock::now() - unitPlacesAt > std::chrono::milliseconds(250))
			{
				unitPlacesAt = Clock::now();
				const CvPlayerAI& us = CvPlayerAI::getPlayerNonInl(game.getActivePlayer());
				std::vector<NiColorA> colors;
				std::vector<CvPlotIndicatorData> indicators;
				us.getGlobeLayerColors(GLOBE_LAYER_UNIT, utility.engine().unitOption, colors, indicators);
				std::vector<render::MapWindow::MessagePlace> places;
				for (const CvPlotIndicatorData& i : indicators)
				{
					const CvPlot* at = i.m_pUnit ? i.m_pUnit->plot() : nullptr;
					if (!at || (i.m_bTestEnemyVisibility && !(at->getOwner() != NO_PLAYER && CvPlayerAI::getPlayerNonInl(at->getOwner()).getTeam() == us.getTeam() && CvTeamAI::getTeamNonInl(us.getTeam()).isAtWar(i.m_pUnit->getTeam()))))
						continue;
					const auto [x, y] = host::windowPlot({ at->getX(), at->getY() });
					NiColor color = i.m_kColor;
					if (i.m_bTestEnemyVisibility) // (the core's code for this option sets no whole colour: the owner's, as the others')
					{
						const NiColorA& own = GC.getColorInfo(ColorTypes(GC.getPlayerColorInfo(CvPlayerAI::getPlayerNonInl(i.m_pUnit->getVisualOwner()).getPlayerColor()).getColorTypePrimary())).getColor();
						color.r = own.r, color.g = own.g, color.b = own.b;
					}
					places.push_back({ i.m_strIcon.GetCString(), { color.r, color.g, color.b }, x, y, i.m_eVisibility == PLOT_INDICATOR_VISIBLE_ALWAYS, true });
				}
				window.setUnitPlaces(std::move(places));
			}
			// (and what the game's controls show of the map)
			window.setLayers({ ui.showYields || ui.foundYields, utility.engine().resourceLayer, utility.engine().unitLayer, ui.bareMap, utility.engine().grid });
			const auto option = [&](const char* type) {
				const int i = GC.getInfoTypeForString(type, true);
				return i >= 0 && utility.getGraphicOption(static_cast<GraphicOptionTypes>(i));
			};
			window.setGraphics({ option("GRAPHICOPTION_HEALTH_BARS"), option("GRAPHICOPTION_FROZEN_ANIMATIONS"), !option("GRAPHICOPTION_EFFECTS_DISABLED"),
				utility.graphicOptionChosen(GC.getInfoTypeForString("GRAPHICOPTION_FULLSCREEN", true)), !option("GRAPHICOPTION_GLOBE_VIEW_BUILDINGS_DISABLED"),
				utility.movieQuality() >= 2, utility.antiAliasing(),
				utility.highDetailTerrain(GC.getInfoTypeForString("GRAPHICOPTION_HIRES_TERRAIN", true)), utility.globeQuality() });
			window.setArtParts(utility.artParts());
		};
		{
			std::array<std::string, 3> symbols;
			const wchar_t* const tags[3] = { L"ICON_FOOD", L"ICON_PRODUCTION", L"ICON_COMMERCE" };
			for (size_t i = 0; i < 3; ++i)
				if (std::wstring sym; host::resolveTextTag(tags[i], sym))
					symbols[i] = host::gameMarkup(sym.c_str());
			window.setYieldSymbols(symbols);
		}
		const bool playLog = std::getenv("OC4_PLAY_LOG") != nullptr;
		int loggedUnit = -1; // (the play log names each unit selected)
		ui.setCycleSelectionCounter(1); // (a loaded game too starts with a unit waiting for orders)
		if (std::getenv("OC4_PLAY_LOG"))
			logMapKnown("at the start");
		// The game's own interface (CvMainInterface.py and the screens), unless asked not to.
		host::Screens screens(utility);
		// The soundscape where the camera looks: the city's whose screen is up (its era's, its
		// size's), else the plot's feature's, improvement's or terrain's; none unexplored or
		// from far up.
		const host::SoundscapePlaces scapes = sounds.started() ? host::soundscapePlaces(utility) : host::SoundscapePlaces{};
		if (playLog && sounds.started())
		{
			const auto count = [](const std::vector<int>& v) { return std::count_if(v.begin(), v.end(), [](int s) { return s >= 0; }); };
			std::printf("  soundscapes: %zd of %zu terrains, %zd of %zu features, %zd of %zu improvements, the first era's cities %d %d %d\n",
				count(scapes.terrain), scapes.terrain.size(), count(scapes.feature), scapes.feature.size(), count(scapes.improvement),
				scapes.improvement.size(), scapes.city.empty() ? -1 : scapes.city[0][0], scapes.city.empty() ? -1 : scapes.city[0][1],
				scapes.city.empty() ? -1 : scapes.city[0][2]);
			std::printf("  camera (plots): closest %.1f, start %.1f, farthest %.1f, now %.1f\n", cameraNearest, cameraStart, cameraTop, window.look().distance);
		}
		const auto soundscapeHere = [&]() -> int {
			const auto look = window.look();
			CvMap& map = GC.getMap();
			const TeamTypes team = game.getActiveTeam();
			const auto of = [](const std::vector<int>& table, int i) { return i >= 0 && size_t(i) < table.size() ? table[size_t(i)] : -1; };
			// (a city's own, its dogs and talk, only while its screen is up: the original's; from
			// whatever distance the city screen looks)
			if (const CvCity* city = ui.isCityScreenUp() ? ui.getHeadSelectedCity() : nullptr)
			{
				const EraTypes era = CvPlayerAI::getPlayerNonInl(city->getOwner()).getCurrentEra();
				if (era >= 0 && size_t(era) < scapes.city.size())
					if (const int s = of(scapes.city[size_t(era)], int(city->getCitySizeType())); s >= 0)
						return s;
			}
			const CvPlot* plot = map.plot(int(std::floor(look.x)), int(std::floor(look.y)));
			if (look.distance > cameraTop || !plot || team == NO_TEAM || !plot->isRevealed(team, false))
				return -1;
			if (const int s = of(scapes.feature, plot->getFeatureType()); s >= 0)
				return s;
			if (const int s = of(scapes.improvement, plot->getImprovementType()); s >= 0)
				return s;
			return of(scapes.terrain, plot->getTerrainType());
		};
		// The leaders' music where the camera looks, in the game's first era (the original's):
		// each civilization's share of the land around (the plots its borders hold as the
		// player knows them, the nearer the more), its leader's peace music of its era; heard
		// only from close by: full at the closest zoom, gone just past the start's (at the start
		// the soundtrack alone, all but).
		const auto territoryMusicHere = [&]() {
			std::vector<std::pair<int, float>> music;
			const PlayerTypes active = game.getActivePlayer();
			const TeamTypes team = game.getActiveTeam();
			if (active == NO_PLAYER || team == NO_TEAM || CvPlayerAI::getPlayerNonInl(active).getCurrentEra() != 0)
				return music;
			const auto look = window.look();
			const float silentFrom = cameraNearest + 1.1f * std::max(cameraStart - cameraNearest, 1.0f);
			const float zoom = std::clamp((silentFrom - look.distance) / (silentFrom - cameraNearest), 0.0f, 1.0f);
			if (zoom <= 0)
				return music;
			CvMap& map = GC.getMap();
			const int radius = 2;
			const int cx = int(std::floor(look.x)), cy = int(std::floor(look.y));
			float total = 0;
			for (int dy = -radius; dy <= radius; ++dy)
				for (int dx = -radius; dx <= radius; ++dx)
				{
					const float d = std::hypot(float(cx + dx) + 0.5f - look.x, float(cy + dy) + 0.5f - look.y);
					const float w = std::max(0.0f, 1 - d / float(radius + 1));
					const CvPlot* p = w > 0 ? map.plot(cx + dx, cy + dy) : nullptr;
					if (!p)
						continue;
					total += w;
					const PlayerTypes owner = p->getRevealedOwner(team, false);
					if (owner == NO_PLAYER)
						continue;
					const CvPlayerAI& player = CvPlayerAI::getPlayerNonInl(owner);
					const LeaderHeadTypes leader = player.getLeaderType();
					const EraTypes era = player.getCurrentEra();
					if (leader < 0 || size_t(leader) >= scapes.leaderPeaceMusic.size() || era < 0)
						continue;
					const auto& eras = scapes.leaderPeaceMusic[size_t(leader)];
					const int script = size_t(era) < eras.size() ? eras[size_t(era)] : -1;
					if (script < 0)
						continue;
					auto it = std::find_if(music.begin(), music.end(), [&](const auto& m) { return m.first == script; });
					if (it == music.end())
						music.push_back({ script, w });
					else
						it->second += w;
				}
			for (auto& m : music)
				m.second *= zoom / std::max(total, 1.0f);
			return music;
		};
		host::Screens::setTextWidth([&window](const std::string& markup, int font) { return window.textWidth(markup, font); });
		host::Screens::setTextHeight([&window](const std::string& markup, int width, int font) { return window.textHeight(markup, width, font); });
		host::Screens::setTableRow([&window](const std::string& style) { return window.tableRow(style); });
		host::Screens::setPanelLayout([&window](const std::string& style) { return window.panelLayout(style); });
		window.setUiWheel([&screens](int x, int y, int delta) { return screens.wheel(x, y, delta); });
		struct ForgetWheel
		{
			render::MapWindow& window;
			~ForgetWheel() { window.setUiWheel({}); } // (the screens go first)
		} forgetWheel{ window };
		if (opt.uiScale >= 0)
			utility.forceUiScale(opt.uiScale);
		if (opt.showFps)
			window.setFrameRateShown(true);
		if (opt.wasdPan)
			utility.forceWasdPan();
		window.setWasdPan(utility.wasdPan());
		if (opt.autoEndTurn)
			utility.forceAutoEndTurn();
		window.setAutoEndTurn(utility.autoEndTurn());
		if (opt.noEdgeScroll || opt.viewSeconds > 0) // (scripted runs: never)
			utility.forceNoEdgeScroll();
		utility.engine().scripted = opt.viewSeconds > 0;
		window.setEdgeScroll(utility.edgeScroll());
		window.setUiScale(utility.uiScale());
		if (!opt.ownInterface && !screens.start(int(window.width()), int(window.height())))
			std::printf("  the game's interface did not start: the host's own\n");
		int preparedTurn = -1;
		uint64_t shownPopup = 0;
		render::MapWindow::PopupView popupView;
		std::vector<int> popupItems; // the popup's item for each one the window shows
		window.setPopupHelp([&](int i) {
			const host::Interface::Popup* p = ui.shownPopup();
			return p && i >= 0 && size_t(i) < popupItems.size() ? capture.popupHelp(*p, popupItems[size_t(i)]) : std::string();
		});
		auto last = Clock::now(), captured = last, ticked = last, typed = last;
		// (the option Keep the camera on a unit after it attacks: the unit, the window's inputs then,
		// whether the camera went to it after the battle)
		struct KeptAttacker
		{
			IDInfo unit;
			unsigned inputs = 0;
			bool looked = false;
		};
		std::optional<KeptAttacker> keptAttacker;
		// OpenCiv4's options to look at quick fights (the OpenCiv4 tab). The user's report, 2026-12-30:
		// "dont start the combat before the map has moved and centered". The game core resolves a
		// quick fight in the call that begins it (CvUnit::updateCombat), so the camera cannot get there
		// first; what waits is the picture: the map is taken as each fight begins (Interface::
		// quickFightBegins, on the game's thread), shown while the camera travels to the fight, and the
		// fight's result only once it is there, for half a second. Several fights in a row (a stack
		// attack, the AI's turn) one after the other. The game's updates wait meanwhile, but not over the
		// network, where only the picture is behind.
		struct FightShow
		{
			render::MapSnapshot before; // (the map as the fight began, its result not yet in)
			float x = 0, y = 0;
		};
		std::mutex fightShowsMutex;
		std::mutex mapTakenMutex; // (the capture's own copy, while the window reads it: mapTaken below)
		std::deque<FightShow> fightShows;
		enum class FightStage { None, Travel, Hold } fightStage = FightStage::None;
		Clock::time_point fightStageAt{};
		float fightX = 0, fightY = 0;
		ui.quickFightBegins = [&](float x, float y) {
			if (hosting)
				return;
			std::lock_guard taking(mapTakenMutex);
			std::lock_guard lock(fightShowsMutex);
			// (over the network the game goes on meanwhile: the picture at most two fights behind)
			if (host::Net::get().active() && fightShows.size() >= 2)
				fightShows.pop_front();
			fightShows.push_back({ capture.capture(ui.worldBuilder() ? nullptr : &ui), x, y });
			host::Entities::setFightShowing(true), host::Entities::setFightTravelling(true);
		};
		ui.quickFightWasBattle = [&] {
			std::lock_guard lock(fightShowsMutex);
			if (!fightShows.empty())
				fightShows.pop_back();
			if (fightShows.empty() && fightStage == FightStage::None)
				host::Entities::setFightShowing(false);
			if (fightShows.empty() && fightStage != FightStage::Travel)
				host::Entities::setFightTravelling(false);
		};
		struct FightHooksOff
		{
			host::Interface& ui;
			~FightHooksOff()
			{
				ui.quickFightBegins = nullptr, ui.quickFightWasBattle = nullptr;
				host::Entities::setFightShowing(false), host::Entities::setFightTravelling(false);
			}
		} fightHooksOff{ ui };
		host::AutoEndTurn autoEndTurn; // (the option: idle turns end by themselves)
		const auto start = last;
		long long frames = 0;
		double longestFrame = 0; // seconds between two frames, the longest (a window that stood still)
		auto frameStart = last;
		// --keys are typed in while it is our turn, a few a second ('>' is Enter, '~' Esc, '^@+'
		// Ctrl, Alt, Shift with the next key, "(x,y)" a right click on that plot, "[x,y]" a left
		// click, "#n" the n-th button of the popup up, 'text' for its next edit box, "{Name}" a
		// click on the screens' widget so named, "{Name/part}" on its part): a scripted game.
		std::string& script = keys;
		int waited = 0;
		std::pair<int, int> cityScreen{ -1, -1 }; // the city whose screen is up
		long long cityFrames = 0; // frames when the city screen last opened or closed
		auto cityToggled = start;
		std::vector<std::wstring> scriptEdits; // 'text' in the script: for the next popup's edit boxes

		std::vector<int> actionIds; // the action of each button the window shows
		std::optional<std::pair<int, int>> pathShown; // where the way the window shows leads
		std::optional<std::vector<IDInfo>> selectedBeforeClick; // (the units selected before the last left click on the map)
		bool heldSeen[2] = {};       // (the mouse buttons a frame saw held, for the scripts' isLeftMouseDown, ...)
		bool riverToolWas = false;   // the WorldBuilder's river chosen the frame before (oc4rivers)
		int riverMarks = -1, riverFrames = 0; // (the version of its marks the window has; its frames)
		std::tuple<int, int, int> highlighted{ -2, -2, -2 }; // (the plot the interface mode outlines, and the mode)
		bool pickPress = false;      // (a press begun while a script picks a plot, still held)
		std::pair<const void*, int> pathFrom{};        // (the unit it starts from and its plot: the gamepad's plot cursor shows it all the while)
		int pathFoundIn = NO_INTERFACEMODE;            // (the interface mode it was found in: Route To's rings are green)
		MissionKey pathMission;                        // (with none pointed at: the selected units' orders it shows)
		std::tuple<const void*, const void*, int, int> coloredFor{}; // what was selected when the plots were last coloured
		uint64_t marksShown = ~0ull; // the marks the window has
		uint64_t cameraShown = 0;     // the game's camera turn and tilt the window has (engine.cameraVersion)
		uint64_t globeShown = 0;      // ... and the globe's state it shows (engine.globeVersion)
		uint64_t fogShown = ~0ull;    // ... and the fog of war's mode (engine.fogVersion)
		int globeTurn = -1;
		std::vector<render::MapWindow::PlotMarks::Mark> globeMarks;
		uint64_t greatWallShown = 0; // the Great Wall the capture has (engine.greatWallVersion)
		int shownCursor = -2; // the game's cursor the window has
		uint32_t cursorArt = 0; // (the art pack's parts it was looked up with)
		window.setActionHelp([&](int i) { return i >= 0 && size_t(i) < actionIds.size() ? capture.widgetHelp(WIDGET_ACTION, actionIds[size_t(i)], -1) : std::string(); });
		const auto held = render::keyHeld;
		const bool log = std::getenv("OC4_PLAY_LOG") != nullptr;
		const auto usable = [&](int action) {
			const int control = GC.getActionInfo(action).getControlType();
			if (hosting && !screenControl(control) && control != CONTROL_NEXTCITY && control != CONTROL_PREVCITY)
				return false; // (Retire ends the game of all; the units' are held anyway)
			return (control == NO_CONTROL || playableControl(control)) && game.canHandleAction(action);
		};
		// An action as the original's interface runs it, with the keys held (Shift queues a
		// mission, Alt gives it to the whole stack).
		const auto act = [&](int action, bool shift, bool ctrl, bool alt) {
			utility.setModifierKeys(shift, ctrl, alt);
			if (usable(action))
				game.handleAction(action);
			utility.setModifierKeys(false, false, false);
		};
		// A key: the action it is the hotkey of that can be done now (the highest priority of
		// them); Esc leaves the interface mode, the city screen or the screen on top.
		// The action a key is the hotkey of that can be done now (the highest priority of them), -1
		// none; only the screens' (the advisors, the Civilopedia) when asked.
		const auto hotkeyAction = [&](const render::MapWindow::KeyPress& k, int code, bool screensOnly, bool screenHolds = false) {
			int best = -1, bestPriority = 0;
			utility.setModifierKeys(k.shift, k.ctrl, k.alt);
			for (int i = 0; code >= 0 && i < GC.getNumActionInfos(); ++i)
			{
				const CvActionInfo& a = GC.getActionInfo(i);
				if (screensOnly && !screenControl(a.getControlType()))
					continue;
				// (under a screen that holds the input: not the units' orders, nor selecting, cycling or ending the turn)
				if (screenHolds && a.getControlType() <= CONTROL_AUTOMOVES)
					continue;
				const bool first = a.getHotKeyVal() == code && a.isShiftDown() == k.shift && a.isCtrlDown() == k.ctrl && a.isAltDown() == k.alt;
				const bool second = a.getHotKeyValAlt() == code && a.isShiftDownAlt() == k.shift && a.isCtrlDownAlt() == k.ctrl && a.isAltDownAlt() == k.alt;
				const int priority = first ? a.getHotKeyPriority() : a.getHotKeyPriorityAlt();
				if ((first || second) && (best < 0 || priority > bestPriority) && usable(i))
				{
					best = i;
					bestPriority = priority;
				}
			}
			utility.setModifierKeys(false, false, false);
			return best;
		};
		int pausedBy = -1; // (multiplayer: who has paused the game, -1 nobody)
		const auto press = [&](const render::MapWindow::KeyPress& k) {
			// (the WorldBuilder's river chosen: Ctrl+Z takes back its last stroke, Ctrl+Y or
			// Ctrl+Shift+Z does it again; oc4rivers)
			if (riverToolWas && k.ctrl && !k.alt && (k.key == 'Z' || (k.key == 'Y' && !k.shift)))
			{
				try
				{
					pybind11::module_::import("oc4rivers").attr("undo")(k.key == 'Y' || k.shift);
				}
				catch (pybind11::error_already_set& e)
				{
					std::fprintf(stderr, "[oc4core] river undo: %s\n", e.what());
				}
				riverMarks = -1;
				return;
			}
			// The Pause key in a multiplayer game: the game paused for everyone (or going on), as the original's.
			if (k.key == render::key::Pause && host::Net::get().active())
			{
				if (!hosting)
					host::Net::get().requestPause(pausedBy < 0);
				return;
			}
			// (the screen on top hears it first, down and up: the Civilopedia's leaders move at 1 to 7)
			const int heard = gameKey(k.key);
			screens.character(heard, true, k.shift, k.ctrl, k.alt);
			screens.character(heard, false, k.shift, k.ctrl, k.alt);
			// In a talk the advisors' and the Civilopedia's keys still open them, over it, as the
			// original's do (seen in Wine: F1, F5, F6, F8, F9, F12 from an AI's talk); the talk
			// stays under them and has its keys back when they close.
			if (utility.diplomacy().active() && k.key != render::key::Escape && k.key != render::key::Return)
				if (const int a = hotkeyAction(k, gameKey(k.key), true); a >= 0)
				{
					if (log)
						std::printf("  key %u: screen action %d in a talk\n", k.key, a);
					act(a, k.shift, k.ctrl, k.alt);
					return;
				}
			// (Enter with a screen of its own over a talk closes that screen; the talk stays unanswered, seen in Wine)
			if (k.key == render::key::Return && !k.shift && !k.ctrl && !k.alt && utility.diplomacy().active() && screens.closeTop())
			{
				if (log)
					std::printf("  key %u: closes the screen over the talk\n", k.key);
				return;
			}
			if (screens.diploKey(k.key))
				return;
			// (on the city screen Return leaves it, as Esc does: seen in Wine; the core's Return
			// actions, Cycle Units and End Turn, wait while a screen has the focus, isFocused)
			const bool cityReturn = k.key == render::key::Return && !k.shift && !k.ctrl && !k.alt && ui.isCityScreenUp();
			if (k.key == render::key::Escape || cityReturn)
			{
				if (ui.getInterfaceMode() != INTERFACEMODE_SELECTION)
					ui.setInterfaceMode(INTERFACEMODE_SELECTION);
				else if (screens.escape())
					;
				else if (ui.isCitySelection())
					ui.clearSelectedCities();
				// Nothing else to leave: the game's menu (the DLL's BUTTONPOPUP_MAIN_MENU), as the
				// original's Esc.
				else if (!ui.shownPopup() && !ui.isDiploOrPopupWaiting())
					ui.addPopup(new CvPopupInfo(BUTTONPOPUP_MAIN_MENU), game.getActivePlayer(), true, false);
				return;
			}
			// (a screen that holds the input, as the original's: Enter closes it; the map's and units' keys do nothing)
			const bool screenHolds = screens.holdsInput();
			if (screenHolds && k.key == render::key::Return && !k.shift && !k.ctrl && !k.alt)
			{
				screens.escape();
				if (log)
					std::printf("  key %u: closes the screen up\n", k.key);
				return;
			}
			const int code = gameKey(k.key);
			// The scripts see it first (BUG's shortcuts: Alt+M a reminder, ...); one they take goes no further.
			if (code >= 0)
			{
				const auto [mx, my] = window.mousePosition();
				const auto [plotX, plotY] = window.hoveredPlot();
				if (screens.keyEvent(code, k.shift, k.ctrl, k.alt, std::max(mx, 0), std::max(my, 0), plotX, plotY))
				{
					if (log)
						std::printf("  key %u: taken by the scripts\n", k.key);
					return;
				}
			}
			// Ctrl+I: the interface small; Alt+I: none at all; the same again: back ("Press [CTRL + I] to
			// play with a minimized interface. Press [ALT-I] to play with no interface.",
			// CIV4GameText_Strategy.xml; CyInterface().getShowInterface in the original on Windows:
			// INTERFACE_HIDE, INTERFACE_HIDE_ALL, INTERFACE_SHOW).
			if (k.key == 'I' && !k.shift && k.ctrl != k.alt && !screenHolds)
			{
				ui.toggleInterface(k.ctrl ? INTERFACE_HIDE : INTERFACE_HIDE_ALL);
				return;
			}
			// The cheat mode's own keys (CivilizationIV.ini's CheatCode = chipotle; seen in the original on
			// Windows 11): Ctrl+Z debug mode, Ctrl+D the Debug Menu, in debug mode Ctrl+U the Unit Debug Menu.
			if (k.ctrl && !k.shift && !k.alt && !screenHolds && !hosting && utility.getChtLvl() > 0 && !ui.worldBuilder() &&
				(k.key == 'Z' || k.key == 'D' || (k.key == 'U' && game.isDebugMode())))
			{
				if (k.key == 'Z')
					game.toggleDebugMode();
				else
					screens.debugWindow(k.key == 'U');
				if (log)
					std::printf("  key %u: the debug mode's\n", k.key);
				return;
			}
			// Ctrl+Shift+X, no key of the game's (as in BUG's and other mods' AI AutoPlay): the AI plays for the player.
			if (k.key == 'X' && k.ctrl && k.shift && !k.alt && !screenHolds && !ui.worldBuilder())
			{
				screens.watchKey();
				return;
			}
			// The numpad's digits move the selected units a plot that way, as the original's do (its
			// engine's own keys, no action's hotkey; the gamepad's stick flicked sends them, PadMap.h).
			if (!screenHolds && !k.shift && !k.ctrl && !k.alt && k.key > render::key::Numpad0 && k.key <= render::key::Numpad9 && k.key != render::key::Numpad0 + 5)
				if (CvUnit* unit = ui.getHeadSelectedUnit())
				{
					// (not under the city screen: the units stay selected there but take no orders, as
					// the original's, seen in Wine; the game core refuses their actions while a city is
					// selected, CvGame::canHandleAction, and this move is the host's own)
					if (ui.isCitySelection())
						return;
					const int d = int(k.key - render::key::Numpad0) - 1;
					if (CvPlot* to = plotXY(unit->getX(), unit->getY(), d % 3 - 1, d / 3 - 1))
					{
						ui.unitSound(unit, true);
						game.selectionListMove(to, false, false, false);
					}
					return;
				}
			// On the city screen Left and Right go to the previous and the next city, as the
			// original's do (seen in Wine on the TestMap: Left went from Roma to Antium, Right from
			// Roma to Cumae, the core's Previous and Next City; Up and W A S D did nothing). No action
			// has them as its hotkey (CIV4ControlInfos.xml: Home and End, the numpad's + and -), so
			// they run those two here; Up and Down stay nothing.
			if (ui.isCityScreenUp() && !k.shift && !k.ctrl && !k.alt && (k.key == render::key::Left || k.key == render::key::Right))
			{
				const ControlTypes control = k.key == render::key::Right ? CONTROL_NEXTCITY : CONTROL_PREVCITY;
				for (int i = 0; i < GC.getNumActionInfos(); ++i)
					if (GC.getActionInfo(i).getControlType() == control)
					{
						if (log)
							std::printf("  key %u: action %d %s (the city screen)\n", k.key, i, host::gameText(GC.getActionInfo(i).getDescription()).c_str());
						act(i, false, false, false);
						break;
					}
				return;
			}
			const int best = hotkeyAction(k, code, false, screenHolds);
			if (log)
				std::printf("  key %u%s%s%s: action %d %s\n", k.key, k.shift ? "+shift" : "", k.ctrl ? "+ctrl" : "", k.alt ? "+alt" : "", best,
					best >= 0 ? host::gameText(GC.getActionInfo(best).getDescription()).c_str() : "(none)");
			// (the key of the mode one is in leaves it: G twice, Go To and back, seen in the original on
			// Windows, testgames/shots/pn50-feedback2/b1, b2)
			if (best >= 0 && ui.getInterfaceMode() != INTERFACEMODE_SELECTION && ui.getInterfaceMode() != NO_INTERFACEMODE &&
				GC.getActionInfo(best).getInterfaceModeType() == ui.getInterfaceMode())
				ui.setInterfaceMode(INTERFACEMODE_SELECTION);
			else if (best >= 0)
				act(best, k.shift, k.ctrl, k.alt);
		};
		// The buttons: what the selected units can do (shown when the game would show it, dimmed
		// when it cannot be done now), in the game's order.
		const auto updateActions = [&](CvPlayerAI& player) {
			std::vector<std::pair<int, int>> order; // (order priority, action)
			const CvUnit* head = ui.getHeadSelectedUnit();
			if (player.isTurnActive() && !utility.watch().on() && !ui.shownPopup() && ui.getInterfaceMode() == INTERFACEMODE_SELECTION && head && head->getOwner() == player.getID())
				for (int i = 0; i < GC.getNumActionInfos(); ++i)
				{
					const CvActionInfo& a = GC.getActionInfo(i);
					if (a.isVisible() && a.getControlType() == NO_CONTROL && game.canHandleAction(i, nullptr, true))
						order.push_back({ a.getOrderPriority(), i });
				}
			std::stable_sort(order.begin(), order.end(), [](const auto& a, const auto& b) { return a.first > b.first; });
			std::vector<render::MapWindow::ActionButton> buttons;
			actionIds.clear();
			for (const auto& [priority, i] : order)
			{
				actionIds.push_back(i);
				const char* art = GC.getActionInfo(i).getButton();
				buttons.push_back({ art ? art : "", game.canHandleAction(i) });
			}
			window.setActions(buttons);
		};
		// The others' turns run on a thread of their own; meanwhile the window draws the map as
		// it was and stays live (the camera moves, the figures move), and nothing here touches
		// the game.
		host::TurnWorker worker;
		const render::MapSnapshot* mapTaken = nullptr; // (captured this frame, for the window: below)
		bool hdtTaken = true; // (High Detail Terrain, read with it)
		// (the others' next game update while a move of theirs is shown: shownMoveOn)
		Clock::time_point nextShownMoveUpdate{};
		// A game played by hand is saved as the original saves it, or openciv4's own way
		// (AutoSaves.h, the options' OpenCiv4 tab); a scripted game is not.
		// (multiplayer: every player's own, every turn, in the same frame of all games; only written to the disk beside it)
		std::future<void> sharedWritten;
		std::future<void> autoWritten; // (an autosave packed and written: onAutoSave)
		const auto shared = [&] {
			if (host::Net::get().shown()) // (the referee keeps that game)
				return;
			const auto begin = Clock::now();
			try
			{
				const fs::path documents = documentsFolder();
				if (documents.empty())
					return;
				const fs::path folder = documents / L"My Games" / L"Beyond the Sword" / L"Saves" / L"multi" / L"auto";
				fs::create_directories(folder);
				const std::wstring stem = host::autoSaveStem(game);
				if (sharedWritten.valid())
					sharedWritten.wait();
				auto save = std::make_shared<const host::SaveFile>(session.gameToSave());
				sharedWritten = std::async(std::launch::async, [save, folder, stem, turn = game.getGameTurn()] {
					try
					{
						save->write(folder / host::sharedSaveName(stem, turn));
						for (const fs::path& old : host::sharedSavesBeyond(folder, stem, host::kSharedSavesKept))
							fs::remove(old);
					}
					catch (const std::exception& e)
					{
						std::printf("  the shared game's save failed: %s\n", e.what());
						std::fflush(stdout);
					}
				});
				std::printf("  shared game saved: turn %d, %.0f ms\n", game.getGameTurn(), std::chrono::duration<double, std::milli>(Clock::now() - begin).count());
			}
			catch (const std::exception& e)
			{
				std::printf("  the shared game's save failed: %s\n", e.what());
			}
		};
		// (development: OC4_MP_SAVES=1 saves a multiplayer game played by a script too)
		if (opt.viewSeconds > 0 && std::getenv("OC4_MP_SAVES"))
			utility.engine().onAutoSave = [&shared](bool) {
				if (host::Net::get().active())
					shared();
			};
		if (opt.viewSeconds <= 0 && !hosting)
			utility.engine().onAutoSave = [&session, &game, &ui, &utility, &shared, &autoWritten, &engine = utility.engine()](bool initial) {
				if (host::Net::get().active())
					return shared();
				const host::Utility::PlayersSlot slot(utility); // (named after the player's civilization)
				const host::AutoSaveSettings how = engine.autoSave.get();
				const int turn = game.getGameTurn();
				if (!host::autoSaveDue(how, turn, initial))
					return;
				// (no Documents folder: no autosave, rather than one beside the working directory)
				const fs::path documents = documentsFolder();
				if (documents.empty())
				{
					std::printf("  autosave skipped: no Documents folder\n");
					return;
				}
				// (the last one written first: what is in the folders, and the list of openciv4's own below, is then as it left them)
				if (autoWritten.valid())
					autoWritten.wait();
				const auto save = [&](const fs::path& folder, const fs::path& path, std::function<void()> after = {}) {
					fs::create_directories(folder);
					// (the game's state taken here, on the game's thread; packed and written on a thread of their own, as
					// the shared game's saves are: the packing is most of a save's time, 0.1 to 0.3 s on a late huge map
					// in the browser, measured. SaveFile::write renames a whole file into place, so a save loaded
					// meanwhile is the last one. What depends on the file written is done after it there.)
					auto taken = std::make_shared<const host::SaveFile>(session.gameToSave());
					autoWritten = std::async(std::launch::async, [taken, path, after = std::move(after)] {
						try
						{
							taken->write(path);
							if (after)
								after();
						}
						catch (const std::exception& e)
						{
							std::printf("  autosave failed: %s\n", e.what());
							std::fflush(stdout);
						}
					});
					std::printf("  autosaved turn %d: %s\n", turn, utf8Path(path).c_str());
					// (seen in Wine: "Autosaving..." among the event messages at the top whenever an
					// autosave is written, the first one included; TXT_KEY_AUTOSAVING)
					ui.addMessage(game.getActivePlayer(), true, -1, gDLL->getText("TXT_KEY_AUTOSAVING"), nullptr, MESSAGE_TYPE_DISPLAY_ONLY,
						nullptr, NO_COLOR, -1, -1, false, false);
				};
				try
				{
					if (how.openciv4)
					{
						// (Documents\My Games\openciv4\Saves\auto; the active civilization and the
						// game's map in the name, AutoSaveStem.h; one save in 25 turns kept for good)
						const fs::path folder = documents / L"My Games" / L"openciv4" / L"Saves" / L"auto";
						const std::wstring stem = host::autoSaveStem(game);
						const fs::path path = folder / host::openciv4AutoSaveName(stem, how, turn);
						save(folder, path, [path, kept = host::openciv4KeepsForGood(how, turn) ? folder / std::format(L"{}_turn{}.CivBeyondSwordSave", stem, turn) : fs::path()] {
							if (!kept.empty())
								fs::copy_file(path, kept, fs::copy_options::overwrite_existing);
						});
						return;
					}
					const fs::path folder = documents / L"My Games" / L"Beyond the Sword" / L"Saves" / L"single" / L"auto";
					// (the year through the scripts' CyGame: the game core does not export getGameTurnYear)
					int year;
					{
						namespace py = pybind11;
						py::gil_scoped_acquire gil;
						year = py::module_::import("CvPythonExtensions").attr("CyGame")().attr("getGameTurnYear")().cast<int>();
					}
					// (the original's own autosaves are in this folder too: never deleted, never written over)
					// (on the list once written: its size and time are what tell openciv4's own from the original's)
					auto own = std::make_shared<host::OwnAutoSaves>(documents / L"My Games" / L"openciv4" / L"autosaves.txt", folder);
					const std::wstring name = own->freeName(host::autoSaveName(initial, year));
					save(folder, folder / name, [own, name, kept = how.kept] {
						own->add(name);
						for (const fs::path& old : own->beyond(kept))
							fs::remove(old);
					});
				}
				catch (const std::exception& e)
				{
					std::printf("  autosave failed: %s\n", e.what());
				}
			};
		struct ForgetAutoSave
		{
			host::Utility& utility;
			~ForgetAutoSave()
			{
				utility.engine().onAutoSave = {};
				utility.engine().onScriptSave = {};
			}
		} forgetAutoSave{ utility };
		utility.engine().onScriptSave = [&session](const std::string& name) {
			try
			{
				const fs::path file = host::scriptSavePath(name);
				if (!file.is_absolute()) // (not into the game's own folder, where the program works)
					throw std::runtime_error("no full path");
				fs::create_directories(file.parent_path());
				session.saveGame(file);
				std::printf("  a script saved %s\n", utf8Path(file).c_str());
			}
			catch (const std::exception& e)
			{
				std::printf("  a script's save failed: %s\n", e.what());
			}
		};
		// The game menu's and the controls' saves (Ctrl+S, Shift+F5) into the original's folders,
		// said in a message; loading another game, the main menu and the way out leave this
		// game: the program starts again for what comes next (Shift+F8: the quick save).
		bool leave = false;
		// (multiplayer: the host's, the players who are gone and awaited, and those whose civilization the
		// AI plays meanwhile; a player's, the host gone or its link broken, and the player asked what to do)
		host::LostPlayers lost({ opt.patience.minutes, opt.patience.percent });
		std::set<int> retired;
		std::vector<int> board; // (what the players were last told of them: Net::Notice::Waiting)
		bool hostLost = false, awayShown = false, gatherShown = false, patienceTold = false;
		std::optional<Clock::time_point> awaySince;
		// (another player to host, by a vote: in the game's menu while more than one plays)
		host::HostVote hostVote;
		std::vector<int> voteShown;
		const auto couldHost = [&] {
			std::vector<int> seats;
			const host::Net& net = host::Net::get();
			for (int p = 0; net.active() && p < GC.getMAX_CIV_PLAYERS(); ++p)
				if (p != net.hostSeat() && CvPlayerAI::getPlayerNonInl(static_cast<PlayerTypes>(p)).isAlive() && GC.getInitCore().getSlotStatus(static_cast<PlayerTypes>(p)) == SS_TAKEN)
					seats.push_back(p);
			return seats;
		};
		ui.menuExtra = [&]() -> std::wstring {
			if (hostLost || host::Net::get().shown() || host::Net::get().away() || host::Net::get().moving() || couldHost().empty())
				return {};
			return utility.getCurrentLanguage() == 1 ? L"Changer d'h\u00e9bergeur..." : L"Let another player host...";
		};
		ui.onMenuExtra = [&] {
			if (board.empty() && voteShown.empty())
				screens.showNetDialog("movepick", couldHost());
		};
		// (how the players are linked: oc4net.py's 'stats')
		ui.menuExtra2 = [&]() -> std::wstring {
			if (hostLost || !host::Net::get().active())
				return {};
			return wideOf(screens.netWords("stats-item"));
		};
		ui.onMenuExtra2 = [&] {
			if (board.empty() && voteShown.empty())
				screens.showNetDialog("stats");
		};
		std::vector<int> suggested; // (the lobby's: another player could be the better host; shown when no other window is)
		int hostKnown = host::Net::get().hostSeat(), hostPort = opt.hostPort;
		Clock::time_point returnKept{}, playingTold{};
		auto pausedSince = host::LostPlayers::Time{};
		bool sharedGoes = false; // (a multiplayer game that is not over)
		std::string returnTo;
		size_t backShown = 0;
		const fs::path saves = documentsFolder() / L"My Games" / L"Beyond the Sword" / L"Saves" / L"single";
		const auto saved = [&](const fs::path& path) {
			if (hosting)
				return;
			try
			{
				fs::create_directories(path.parent_path());
				session.saveGame(path);
				ui.addMessage(game.getActivePlayer(), true, -1, CvWString((L"Game saved: " + path.stem().wstring()).c_str()), "AS2D_GAMESAVED",
					MESSAGE_TYPE_DISPLAY_ONLY, nullptr, NO_COLOR, -1, -1, false, false);
				std::printf("  saved %s\n", utf8Path(path).c_str());
			}
			catch (const std::exception& e)
			{
				std::printf("  saving failed: %s\n", e.what());
				if (host::Net::get().shown())
					ui.addMessage(game.getActivePlayer(), true, 10, CvWString(utility.getCurrentLanguage() == 1 ? L"L'arbitre garde cette partie\u00a0: elle ne se sauvegarde pas ici." : L"The referee keeps this game. It cannot be saved here."),
						nullptr, MESSAGE_TYPE_DISPLAY_ONLY, nullptr, NO_COLOR, -1, -1, false, false);
			}
		};
		utility.session.save = [&](SaveGameTypes) {
			// (named as the original names one: the leader and the date)
			const CvPlayerAI& p = CvPlayerAI::getPlayerNonInl(utility.seat());
			CvWString date; // ("BC-4000", the game's date as saves name it)
			CvGameTextMgr::GetInstance().setYearStr(date, game.getGameTurn(), true, game.getCalendar(), GC.getDefineINT("START_YEAR"), game.getGameSpeedType());
			std::string name = host::gameText(p.getName()) + " " + host::gameText(date.c_str());
			for (char& c : name)
				if (c && std::strchr("\\/:*?\"<>|", c))
					c = '_';
			saved(saves / fs::path(std::u8string(name.begin(), name.end()) + u8".CivBeyondSwordSave"));
		};
		const fs::path quick = saves / L"quick" / L"QuickSave.CivBeyondSwordSave";
		utility.session.quickSave = [&] { saved(quick); };
		utility.session.quickLoad = [&] {
			if (std::error_code ec; !hosting && fs::exists(quick, ec))
				g_next = NextGame{ .load = quick }, leave = true;
		};
		if (!hosting)
			utility.session.load = [&] { g_next = NextGame{ .menu = true, .menuPage = "load" }, leave = true; };
		utility.session.quit = [&] { leave = true; };
		ui.onExitToMainMenu = [&](const std::string& load) {
			g_next = load.empty() ? NextGame{ .menu = true } : NextGame{ .load = fs::path(load) };
			leave = true;
		};
		struct ForgetSession
		{
			host::Utility& utility;
			~ForgetSession()
			{
				utility.session = {};
				utility.gameInterface().onExitToMainMenu = {};
				utility.gameInterface().menuExtra = {};
				utility.gameInterface().onMenuExtra = {};
				utility.gameInterface().menuExtra2 = {};
				utility.gameInterface().onMenuExtra2 = {};
			}
		} forgetSession{ utility };
		// (development: OC4_SHOT_EVERY=s with --screenshot saves a frame each s seconds beside it, <name>_<n>.png)
		const double shotEvery = std::getenv("OC4_SHOT_EVERY") && !opt.screenshot.empty() ? std::atof(std::getenv("OC4_SHOT_EVERY")) : 0;
		int shots = 0;
		bool toldApart = false;
		bool healWanted = false, healLost = false; // (healLost: a player left right after one: it could not take the host's state)
		int healsShown = session.healed().times, healsInVain = 0;
		Clock::time_point healedAt{}, healNext{};
		// (development: OC4_MP_HEAL_AT_ONCE=1 heals each time at once, however often)
		const bool healAtOnce = std::getenv("OC4_MP_HEAL_AT_ONCE") != nullptr;
		// Whether it is the player's turn, and whether the game goes on by itself (the others' turns, or
		// everyone's while the AI plays for the player).
		const auto mine = [&utility](const CvPlayerAI& p) { return p.isTurnActive() && !utility.watch().on(); };
		const auto othersMove = [&utility, &game] {
			return utility.watch().on() ? utility.watch().runs() : !CvPlayerAI::getPlayerNonInl(game.getActivePlayer()).isTurnActive();
		};
		// (a server's game this player hosts: nobody else is there yet; the lobby is given each turn's save and how the game stands)
		int savedTurn = game.getGameTurn(), framesHosted = 0;
		Clock::time_point hostRested{}, hostDrawn{};
		std::string told;
		Clock::time_point toldAt{};
		std::map<int, std::string> cameNames;
		host::Door* const lobby = opt.relay.empty() ? nullptr : host::Door::get();
		// (the server itself away, for an update of it or for a broken way there: what the player is told, and since when)
		bool serverAway = false, serverUpdate = false, serverBack = false, saveOwed = false;
		std::vector<int> serverShown;
		host::LostPlayers::Time serverHeld{};
		Clock::time_point serverBackAt{};
		if (lobby)
			session.setBeforeState([&] {
				for (const auto& [seat, name] : std::exchange(cameNames, {}))
					GC.getInitCore().setLeaderName(static_cast<PlayerTypes>(seat), CvWString(wideOf(name).c_str()));
			});
		struct ForgetNames
		{
			host::GameSession& session;
			~ForgetNames() { session.setBeforeState({}); }
		} forgetNames{ session };
		const auto vacate = [&](const std::vector<int>& which) {
			host::Net& net = host::Net::get();
			std::vector<int> now;
			for (const int seat : which)
				if (seat != int(game.getActivePlayer()) && seat >= 0 && seat < MAX_CIV_PLAYERS && !retired.contains(seat) && CvPlayerAI::getPlayerNonInl(static_cast<PlayerTypes>(seat)).isHuman())
				{
					lost.back(seat);
					utility.sendMakeAI(static_cast<PlayerTypes>(seat));
					now.push_back(seat);
				}
			if (now.empty())
				return;
			net.retire(now);
			retired.insert(now.begin(), now.end());
			net.notify(host::Net::Notice::Retired, now);
		};
		const auto giveSave = [&] {
			const auto from = Clock::now();
			const auto save = session.saveBytes();
			saveOwed = !lobby->giveSave(savedTurn, save.data(), save.size()); // (the server away: it gets the save when it is back)
			std::printf("  save for the server: turn %d, %zu bytes, %.0f ms\n", savedTurn, save.size(), std::chrono::duration<double, std::milli>(Clock::now() - from).count());
		};
		if (lobby && host::Net::get().isHost())
		{
			vacate(opt.vacant);
			for (int p = 0; p < opt.humans; ++p)
				if (p != int(game.getActivePlayer()) && !retired.contains(p) && CvPlayerAI::getPlayerNonInl(static_cast<PlayerTypes>(p)).isAlive())
					lost.lost(p, host::LostPlayers::Time::clock::now());
			lobby->stand("hosting " + std::to_string(lobby->role().hosting)); // (first: only a host's save is taken)
			lobby->tell(std::string("watchable ") + (host::Net::hides() ? "0" : "1")); // (this host can show the game to watchers: watch.go)
			giveSave();
		}
		while (!leave && window.pump() && (opt.viewSeconds <= 0 || std::chrono::duration<double>(Clock::now() - start).count() < opt.viewSeconds))
		{
			++frames;
			// (spike, docs/referee-plan.md: what the WorldBuilder shows, though a game of many players refuses it)
			if (static bool open = host::forTests("OC4_SPIKE_WB") != nullptr; open && std::chrono::duration<double>(Clock::now() - start).count() > 5)
				gDLL->getInterfaceIFace()->setWorldBuilder(true), open = false;
			if (shotEvery > 0 && std::chrono::duration<double>(Clock::now() - start).count() >= shotEvery * (shots + 1))
			{
				fs::path shot = opt.screenshot;
				shot.replace_filename(opt.screenshot.stem().wstring() + L"_" + std::to_wstring(++shots) + L".png");
				window.saveScreenshot(shot);
			}
			{
				const auto now = Clock::now();
				longestFrame = std::max(longestFrame, std::chrono::duration<double>(now - frameStart).count());
				frameStart = now;
			}
			if (worker.running())
			{
				if (!worker.finish())
				{
					const auto now = Clock::now();
					hear(true);
					window.frame(std::min(std::chrono::duration<float>(now - last).count(), 0.1f));
					last = now;
					continue;
				}
				// (done: what they did, shown now)
				window.setBusy(false);
				window.askHelp();
				captured = {};
			}
#ifdef __EMSCRIPTEN__
			// A new version of the page: told in the game where nothing covers it, and before it is loaded the game is saved
			// in a file of its own, at the player's turn, if they want that (alone only: others go on in a shared game).
			{
				const bool shared = lobby || host::Net::get().active() || hostLost;
				char* const wanted = oc4_notice(shared, screens.menuUp() || ui.isPopupUp() || ui.isCityScreenUp());
				if (wanted && !shared && CvPlayerAI::getPlayerNonInl(game.getActivePlayer()).isTurnActive())
				{
					try
					{
						fs::create_directories(saves);
						fs::path file = saves / (std::string(wanted) + ".CivBeyondSwordSave");
						for (int n = 2; fs::exists(file); ++n)
							file = saves / (std::string(wanted) + " (" + std::to_string(n) + ").CivBeyondSwordSave");
						session.saveGame(file);
						std::printf("  saved before the update: %s\n", utf8Path(file).c_str());
						oc4_notice_saved(file.string().c_str(), double(fs::file_size(file)));
					}
					catch (const std::exception& e)
					{
						std::printf("  the save before the update failed: %s\n", e.what());
						oc4_notice_saved("", 0);
					}
				}
				std::free(wanted);
			}
#endif
			// Multiplayer, as the original when a link breaks: the game stands still and the players are
			// told who is awaited. Each lost player has a time to come back, then the AI plays on for
			// them, or sooner when enough of the others vote for it (LostPlayers.h). Who comes back, at
			// once or turns later, gets the civilization as it is then: only their game loads, the
			// others go on after a moment (Net::letIn). A player who has lost the host is linked to it
			// again as soon as it is there, and may meanwhile choose to go on alone or to save and stop.
			if (hosting)
			{
				// (all that has come, but for the pictures' sake no longer than this; a page behind others draws none, and hosts on)
				const auto until = Clock::now() + std::chrono::milliseconds(12);
				auto went = host::Hosting::Idle;
				for (;;)
				{
					went = (*hosting)();
					framesHosted += went == host::Hosting::On;
					if (went == host::Hosting::Over || (!host::unseen() && (went == host::Hosting::Idle || Clock::now() >= until)))
						break;
					if (host::unseen() && (went == host::Hosting::Idle || Clock::now() - hostRested > std::chrono::milliseconds(50)))
					{
						host::rest(went == host::Hosting::Idle ? 3 : 0);
						hostRested = Clock::now();
					}
				}
				if (went == host::Hosting::Over || ui.refereeStops.exchange(false))
					break;
				// (the game core draws anew what it changes for the player at the screen; here there was none)
				if (framesHosted > 0 && Clock::now() - hostDrawn > std::chrono::milliseconds(500))
				{
					framesHosted = 0;
					hostDrawn = Clock::now();
					ui.makeInterfaceDirty();
				}
			}
			else if (host::Net& net = host::Net::get(); net.active() || hostLost)
			{
				const auto multiSave = [&](const wchar_t* name) {
					const fs::path file = saves.parent_path() / L"multi" / name;
					saved(file);
					return file;
				};
				const auto humansNow = [&] {
					std::vector<int> seats;
					for (int p = 0; p < GC.getMAX_CIV_PLAYERS(); ++p)
						if (GC.getInitCore().getSlotStatus(static_cast<PlayerTypes>(p)) == SS_TAKEN)
							seats.push_back(p);
					return seats;
				};
				const auto tell = [&](const CvWString& text) {
					std::printf("  multiplayer told: %s\n", host::gameText(text.c_str()).c_str());
					ui.addMessage(game.getActivePlayer(), true, 10, text, nullptr, MESSAGE_TYPE_INFO, nullptr, NO_COLOR, -1, -1, false, false);
				};
				const auto tellOf = [&](const char* key, const std::vector<int>& seats) {
					for (const int seat : seats)
						if (seat != game.getActivePlayer() && seat >= 0 && seat < GC.getMAX_CIV_PLAYERS())
							tell(gDLL->getText(key, CvPlayerAI::getPlayerNonInl(static_cast<PlayerTypes>(seat)).getName()));
				};
				// The host lost: this player goes on as host, or, hosting no more, follows another (Net::setTakeOver).
				if (net.active() && !leave && net.change() != host::Net::Change::None)
				{
					const bool over = net.change() == host::Net::Change::TakeOver;
					over ? net.takeOver() : net.follow();
					if (!over && !net.ownName().empty())
						host::TailLink::unhost();
					lost = host::LostPlayers({ net.patience().minutes, net.patience().percent });
					const std::vector<int> theAIs = net.retired();
					retired = over ? std::set<int>(theAIs.begin(), theAIs.end()) : std::set<int>();
					hostPort = net.ownPort();
					board.clear();
					hostVote.close();
					voteShown.clear();
					healWanted = false;
					awaySince.reset();
					awayShown = false;
					gatherShown = over;
					if (over)
						screens.showNetDialog(net.moved() ? "moved" : "gather");
					else
						screens.closeNetDialog();
				}
				if (const int seat = net.active() ? net.hostSeat() : hostKnown; seat != hostKnown && seat >= 0 && !(net.isHost() && net.gathering()))
				{
					if (hostKnown >= 0)
					{
						const bool french = utility.getCurrentLanguage() == 1;
						const bool mine = seat == game.getActivePlayer();
						const std::wstring name = CvPlayerAI::getPlayerNonInl(static_cast<PlayerTypes>(seat)).getName();
						tell(CvWString((mine ? (french ? std::wstring(L"Tu h\u00e9berges la partie \u00e0 partir de maintenant.") : std::wstring(L"You host the game from now on."))
											 : name + (french ? L" h\u00e9berge la partie \u00e0 partir de maintenant." : L" hosts the game from now on.")).c_str()));
					}
					hostKnown = seat;
				}
				// The server itself is away: an update of it, which it said before, or the way there is broken. Every link of the
				// game goes through it, so the game stands still for all, and nobody can do anything about it but wait: the players
				// are told that, and what becomes of their game. Nobody counts as lost meanwhile. The link is made again by itself
				// (Door::stayLinked), and the game goes on as it was. One who plays alone is not held up: a line says it.
				serverBack = false;
				if (lobby && net.active() && !leave)
				{
					const host::Door::Lobby at = lobby->lobby();
					const std::vector<int> humans = humansNow();
					const bool alone = net.isHost() && std::ranges::none_of(humans, [&](int seat) { return seat != int(game.getActivePlayer()) && !retired.contains(seat); });
					if (at.away && (at.update || at.seconds >= 2)) // (a link that blinks needs no window)
					{
						if (!serverAway)
						{
							serverAway = true;
							serverUpdate = at.update;
							std::printf("  multiplayer: the server %s\n", at.update ? "is being updated" : "does not answer");
							if (alone)
								tell(CvWString(wideOf(screens.netWords(at.update ? "update-alone" : "away-alone")).c_str()));
						}
						// (what is shown: an update, for a minute; then, and without the server's word, that it does not answer)
						const std::vector<int> shown{ int(at.update && at.seconds < 60), at.seconds, int(at.offline), int(net.isHost()), int(at.update) };
						if (!alone && shown != serverShown && !hostLost)
						{
							serverShown = shown;
							screens.showNetDialog("server", shown);
						}
					}
					else if (!at.away && serverAway)
					{
						serverAway = false;
						serverBack = true;
						serverBackAt = Clock::now();
						std::printf("  multiplayer: the server is back\n");
						if (!std::exchange(serverShown, {}).empty() && !hostLost)
							screens.closeNetDialog();
						tell(CvWString(wideOf(screens.netWords(serverUpdate ? "updated" : "back")).c_str()));
						awaySince.reset(); // (a player's link to the host is made again in a moment: no window for that)
						awayShown = false;
					}
				}
				if (lobby && net.active() && net.change() == host::Net::Change::None)
				{
					const host::Door::Role role = lobby->role();
					const bool hosting = net.isHost() && role.mine();
					lobby->stand(hosting ? "hosting " + std::to_string(role.hosting) : "playing");
					while (const auto order = lobby->takeOrder())
						if (order->starts_with("vacant ") && net.isHost())
							vacate({ std::atoi(order->c_str() + 7) });
						else if (order->starts_with("vote ") && !net.isHost())
						{
							// (the host is gone: "vote <seconds> <seat>:<votes> ... mine:<seat>")
							std::istringstream words(order->substr(5));
							std::vector<int> shown(2, -1);
							words >> shown[0];
							for (std::string word; words >> word;)
								if (const size_t cut = word.find(':'); word.starts_with("mine:"))
									shown[1] = std::atoi(word.c_str() + 5);
								else if (cut != word.npos)
									shown.insert(shown.end(), { std::atoi(word.c_str()), std::atoi(word.c_str() + cut + 1) });
							awayShown = true;
							screens.showNetDialog("newhost", shown);
						}
						else if ((*order == "waits" || *order == "substitutes") && !net.isHost())
						{
							awayShown = true;
							screens.showNetDialog("waitref"); // (with who stands by, and the votes: python/oc4net.py)
						}
						else if (order->starts_with("substituted ") && !net.isHost())
						{
							awayShown = true;
							screens.showNetDialog("waitref", { 1 }); // (a substitute is the referee now: their page hosts in a moment)
						}
						else if (order->starts_with("suggest "))
						{
							// ("suggest <seat> <seat>,<seat>...": who could host instead, and who could then be linked directly)
							suggested = { std::atoi(order->c_str() + 8) };
							if (const size_t at = order->find(' ', 8); at != order->npos)
							{
								std::istringstream seats(order->substr(at + 1));
								for (std::string seat; std::getline(seats, seat, ',');)
									suggested.push_back(std::atoi(seat.c_str()));
							}
						}
						else if (*order == "end")
						{
							hostLost = true;
							net.stop();
							screens.showNetDialog("hostquit");
						}
					// (asked once by the lobby; the vote itself is the game's own, and nothing changes without it)
					if (!suggested.empty() && board.empty() && voteShown.empty() && !awayShown && !hostLost && !net.moving() && !net.away())
					{
						std::printf("  multiplayer: the lobby asks whether seat %d should host\n", suggested.front());
						screens.showNetDialog("suggest", std::exchange(suggested, {}));
					}
					if (lobby->takeFell())
						tell(CvWString(wideOf(screens.netWords("fell")).c_str()));
					if (hosting && !session.broken())
					{
						if (game.getGameTurn() != savedTurn || (saveOwed && !lobby->lobby().away))
						{
							savedTurn = game.getGameTurn();
							giveSave();
						}
						std::vector<int> seats;
						for (int p = 0; p < opt.humans; ++p)
							seats.push_back(p);
						const std::string say = host::gameStatus(seats, pausedBy >= 0, [&](int p) { return retired.contains(p) ? "ai" : lost.has(p) ? "free" : "here"; });
						if (say != told || Clock::now() - toldAt > std::chrono::seconds(10))
						{
							told = say;
							toldAt = Clock::now();
							lobby->tell("status " + say);
						}
						net.letGo();
					}
				}
				if (net.active() && !net.isHost())
					net.watchOrders(); // (how long a player's orders take to come back, for their statistics)
				// (where to find this game again after a crash, the host's program too: PlayedBefore::last)
				if (net.active() && !lobby && !leave && Clock::now() - returnKept > std::chrono::seconds(1))
				{
					returnKept = Clock::now();
					std::string all;
					for (const std::string& address : net.addresses())
						all += (all.empty() ? "" : ",") + address;
					if (!all.empty() && std::exchange(returnTo, all) != all)
						playedBefore().joined({ all, net.seat(), net.key(), g_playedMod });
				}
				if (!std::exchange(patienceTold, true) && net.active())
				{
					const host::Net::Patience p = net.patience();
					const bool french = utility.getCurrentLanguage() == 1;
					tell(CvWString(p.minutes == 0
						? (french ? L"Un joueur d\u00e9connect\u00e9 est attendu jusqu'\u00e0 son retour, ou jusqu'\u00e0 un vote des autres."
								  : L"A player who drops out is awaited until they are back, or until the others vote.")
						: std::format(L"{}", french ? std::format(L"Un joueur d\u00e9connect\u00e9 est attendu {} min, puis l'ordinateur joue pour lui.", p.minutes)
													: std::format(L"A player who drops out is awaited for {} min, then the AI plays for them.", p.minutes)).c_str()));
				}
				// (the menu of another OpenCiv4 offers no update meanwhile, and later says that this game is not over)
				if (net.active() && !leave && Clock::now() - playingTold > std::chrono::seconds(30))
				{
					playingTold = Clock::now();
					sharedGoes = game.getGameState() == GAMESTATE_ON;
					if (sharedGoes)
						playedBefore().playing(true);
					else
						playedBefore().finished();
				}
				const auto pausedIs = [&](bool on, int seat) {
					if (on == (pausedBy >= 0))
						return;
					pausedBy = on ? std::max(seat, 0) : -1;
					ui.makeInterfaceDirty();
					if (seat >= 0 && seat < GC.getMAX_CIV_PLAYERS())
						tell(gDLL->getText(on ? "SYSTEM_GAME_PAUSED" : "TXT_KEY_SYSTEM_GAME_RESUMED", CvPlayerAI::getPlayerNonInl(static_cast<PlayerTypes>(seat)).getName()));
				};
				// (the players, for the interface's corner)
				{
					host::Screens::NetPlayers shown;
					const std::vector<host::Net::Ping> pings = net.active() ? net.pings() : std::vector<host::Net::Ping>();
					const int me = int(game.getActivePlayer());
					const auto own = std::ranges::find(pings, me, &host::Net::Ping::seat);
					for (const int seat : net.active() ? humansNow() : std::vector<int>())
					{
						const CvPlayerAI& p = CvPlayerAI::getPlayerNonInl(static_cast<PlayerTypes>(seat));
						if (!p.isAlive())
							continue;
						const auto it = std::ranges::find(pings, seat, &host::Net::Ping::seat);
						const bool known = it != pings.end() && it->ms >= 0 && own != pings.end() && own->ms >= 0 && !net.away();
						shown.rows.push_back({ seat, known ? it->ms + own->ms : -1, seat == net.hostSeat(), it != pings.end() && it->waited, p.isTurnActive() });
					}
					shown.paused = pausedBy;
					shown.seconds = net.active() ? session.turnSecondsLeft() : -1;
					screens.setNetPlayers(std::move(shown));
				}
				// (what the players say to each other, between two frames)
				for (const host::Net::Said& said : net.takeSaid())
					ui.chat(static_cast<PlayerTypes>(said.from), static_cast<ChatTargetTypes>(said.target), CvWString(wideOf(said.text).c_str()));
				// (everyone from the same file again, as a hosted game begins)
				const auto startAgainForAll = [&](host::Net::Notice what, const char* dialog) {
					const fs::path file = multiplayerFile(L"host-start");
					if (const auto& state = session.brokenState(); !state.empty())
						std::ofstream(file, std::ios::binary).write(reinterpret_cast<const char*>(state.data()), std::streamsize(state.size()));
					else
						session.saveGame(file);
					net.notify(what);
					if (!session.broken()) // (no picture is drawn of such a game)
						screens.showNetDialog(dialog);
					g_relaunch = std::vector<std::wstring>{ L"--play", L"--host", std::to_wstring(hostPort), L"--humans",
						std::to_wstring(std::max<size_t>(2, humansNow().size())), L"--load", file.wstring(), L"--seat", std::to_wstring(int(game.getActivePlayer())), L"--away",
						std::to_wstring(net.patience().minutes), std::to_wstring(net.patience().percent), L"--turn-timer", std::to_wstring(net.patience().timer) };
					if (!net.ownName().empty())
						g_relaunch->push_back(L"--tailscale");
					if (session.broken() || healLost || opt.noHeal)
						g_relaunch->push_back(L"--no-heal");
					if (what == host::Net::Notice::Resync || opt.noHeal || healLost)
						g_relaunch->insert(g_relaunch->end(), { L"--resynced", std::to_wstring(game.getGameTurn()), std::to_wstring(opt.resyncs + 1) });
					leave = true;
				};
				// (why the hosting stays where it is)
				const auto tellNotMoved = [&](const std::vector<int>& said) {
					if (said.size() < 2)
						return;
					const bool french = utility.getCurrentLanguage() == 1;
					const auto name = [&](int seat) {
						return seat >= 0 && seat < GC.getMAX_CIV_PLAYERS() ? std::wstring(CvPlayerAI::getPlayerNonInl(static_cast<PlayerTypes>(seat)).getName()) : std::wstring();
					};
					std::wstring who, why;
					for (size_t i = 2; i < said.size(); ++i)
						who += (who.empty() ? L"" : L", ") + name(said[i]);
					using End = host::Net::MoveEnd;
					using State = host::HostVote::State;
					const std::wstring to = name(said[0]);
					if (said[1] == int(End::CannotOpen))
						why = to + (french ? L" ne peut pas h\u00e9berger." : L"'s computer cannot host.");
					else if (said[1] == int(End::CannotReach))
						why = french ? who + L" : impossible de joindre l'ordinateur de " + to + L"." : to + L"'s computer cannot be reached by: " + who + L".";
					else if (said[1] == 100 + int(State::Refused))
						why = to + (french ? L" ne veut pas h\u00e9berger." : L" does not want to host.");
					else if (said[1] == 100 + int(State::Against))
						why = french ? L"pas assez de votes." : L"not enough votes.";
					else if (said[1] == int(End::Left) || said[1] == 100 + int(State::Left))
						why = french ? L"un joueur est parti." : L"a player left.";
					else
						why = french ? L"pas de r\u00e9ponse \u00e0 temps." : L"no answer in time.";
					tell(CvWString(((french ? L"L'h\u00e9bergeur ne change pas : " : L"The host stays the same: ") + why).c_str()));
				};
				const auto tellApart = [&] {
					const bool french = utility.getCurrentLanguage() == 1;
					ui.addMessage(game.getActivePlayer(), true, 20,
						CvWString(french ? L"La partie n'est plus la m\u00eame chez tous les joueurs : sauvegardez, puis h\u00e9bergez la sauvegarde."
										 : L"The game is no longer the same for all players: save it, then host the save."),
						nullptr, MESSAGE_TYPE_INFO, nullptr, NO_COLOR, -1, -1, false, false);
				};
				const auto healed = session.healed();
				if (healed.back.size() != backShown)
				{
					// (the server was away, and all are linked again: nobody had left, so nobody is said to have joined)
					if (Clock::now() - serverBackAt > std::chrono::seconds(20))
						tellOf("TXT_KEY_CONN_UPDATE_JOINED", { healed.back.begin() + ptrdiff_t(backShown), healed.back.end() });
					backShown = healed.back.size();
				}
				if (healed.times != healsShown)
				{
					healsShown = healed.times;
					healedAt = Clock::now();
					const bool french = utility.getCurrentLanguage() == 1;
					ui.addMessage(game.getActivePlayer(), true, 10,
						CvWString(french ? L"La partie n'\u00e9tait plus la m\u00eame chez tous les joueurs. Elle l'est de nouveau."
										 : L"The game was no longer the same for all players. It is again."),
						nullptr, MESSAGE_TYPE_INFO, nullptr, NO_COLOR, -1, -1, false, false);
				}
				if (net.active() && net.isHost())
				{
					// A player's game has become another than the host's: they would play on in two
					// different games. All take the host's state in place, at once (Net::requestHeal).
					// Should they part again within 20 s: 5 s later, then 15 s later; should that not
					// hold either, all programs start again from the host's game, the first time at
					// once, then only after 3, 12, 27 ... turns. Until then it is healed once a minute,
					// and the players are told.
					if (!net.healing() && net.takeApart() && !healWanted)
					{
						healWanted = true;
						const auto now = Clock::now();
						healsInVain = !healAtOnce && healsShown > 0 && now - healedAt < std::chrono::seconds(20 + 15 * healsInVain) ? healsInVain + 1 : 0;
						healNext = now + std::chrono::seconds(healsInVain == 0 ? 0 : healsInVain == 1 ? 5 : healsInVain == 2 ? 15 : 60);
					}
					if (session.broken() && !leave)
						startAgainForAll(host::Net::Notice::Resync, "resync");
					else if (healWanted && !leave)
					{
						if ((healsInVain > 2 || opt.noHeal) && (opt.resyncs == 0 || game.getGameTurn() >= opt.resynced + 3 * opt.resyncs * opt.resyncs))
							startAgainForAll(host::Net::Notice::Resync, "resync");
						else
						{
							if ((healsInVain > 2 || opt.noHeal) && !std::exchange(toldApart, true))
							{
								net.notify(host::Net::Notice::Apart);
								tellApart();
							}
							if (!opt.noHeal && Clock::now() >= healNext)
							{
								healWanted = false;
								net.requestHeal();
							}
						}
					}
					// Who came to the port, and whose link broke.
					const auto now = host::LostPlayers::Time::clock::now();
					const int me = int(game.getActivePlayer());
					const auto came = leave ? std::nullopt : net.pollReturning();
					for (const int seat : net.takeLostSeats())
						if (!retired.contains(seat))
						{
							lost.lost(seat, now);
							healLost = healLost || (healsShown > 0 && Clock::now() - healedAt < std::chrono::seconds(5));
						}
					if (came && !came->watcher)
						lost.loading(came->seat, now);
					if (came && !came->watcher && !came->name.empty())
						cameNames[came->seat] = came->name;
					if (came && came->watcher) // (docs/spectator-plan.md: the game as it is, then a frame of its own; nobody else is healed)
						net.welcomeWatchers(humansNow(), session.stateBytes());
					else if (came && came->needsGame)
					{
						std::vector<int> humans = humansNow();
						if (std::ranges::find(humans, came->seat) == humans.end())
							humans.push_back(came->seat);
						net.welcomeBack(came->seat, humans, session.stateBytes());
					}
					if (const std::vector<int> ready = net.takeReady(); !ready.empty())
					{
						net.notify(host::Net::Notice::Paused, { int(pausedBy >= 0), pausedBy });
						for (const int seat : ready)
						{
							lost.back(seat);
							retired.erase(seat);
						}
						net.letIn(ready);
					}
					// The votes, the host's own among them, and whose time is up.
					for (const auto& [from, seat] : net.takeVotes())
						lost.vote(from, seat);
					const std::string choice = screens.takeNetChoice();
					if (choice.starts_with("vote:") && !serverAway)
						lost.vote(me, std::atoi(choice.c_str() + 5));
					std::vector<int> present = net.present();
					present.push_back(me);
					for (const auto& [seat, on] : net.takePauseAsked())
						if (on != (pausedBy >= 0))
						{
							pausedIs(on, seat);
							net.notify(host::Net::Notice::Paused, { int(on), seat });
						}
					if (pausedBy >= 0 && pausedSince != host::LostPlayers::Time{})
						lost.hold(now - pausedSince);
					// (the server away: every player's link broke at once, and none of them can come back before it is there
					// again. Their time does not run, and they count as gone from the moment it is back.)
					if (serverAway && serverHeld != host::LostPlayers::Time{} && pausedBy < 0)
						lost.hold(now - serverHeld);
					serverHeld = serverAway ? now : host::LostPlayers::Time{};
					if (serverBack)
						lost.fresh(now);
					pausedSince = pausedBy >= 0 ? now : host::LostPlayers::Time{};
					const bool timed = (!net.gathering() || lost.enough(present)) && pausedBy < 0 && !serverAway;
					if (const std::vector<int> due = lost.takeDue(now, present, timed); !due.empty() && !leave)
					{
						multiSave(L"Multiplayer.CivBeyondSwordSave");
						for (const int seat : due)
							utility.sendMakeAI(static_cast<PlayerTypes>(seat));
						net.retire(due);
						retired.insert(due.begin(), due.end());
						net.notify(host::Net::Notice::Retired, due);
						tellOf("TXT_KEY_CONN_UPDATE_RETIRED", due);
					}
					// (a game with a new host counts from its first frame on: that one is made though the game is paused)
					net.setPaused(!lost.empty() || (pausedBy >= 0 && !net.gathering()));
					if (choice == "pause")
						net.requestPause(pausedBy < 0);
					// Who hosts: one vote at a time, then the move (Net::beginMove). Not while somebody is awaited.
					if (choice.starts_with("move:"))
						net.askMove(std::atoi(choice.c_str() + 5));
					else if (choice == "moveyes" || choice == "moveno")
						net.answerMove(choice == "moveyes");
					else if (choice == "moveclose")
						screens.closeNetDialog();
					if (net.change() == host::Net::Change::None && !leave)
					{
						using State = host::HostVote::State;
						const auto stays = [&](int seat, int why, const std::vector<int>& who) {
							std::vector<int> said{ seat, why };
							said.insert(said.end(), who.begin(), who.end());
							net.notify(host::Net::Notice::NoMove, said);
							tellNotMoved(said);
							hostVote.close();
						};
						for (const auto& said : net.takeMoveSaid())
							if (said.seat < 0)
								hostVote.say(said.from, said.yes);
							else if (lost.empty() && !net.moving() && said.seat != me && std::ranges::find(present, said.seat) != present.end())
								hostVote.start(said.from, said.seat, now);
						const int to = hostVote.seat();
						if (hostVote.open() && !net.moving())
						{
							const State state = lost.empty() ? hostVote.state(now, present, lost.rules().percent) : State::Left;
							if (state == State::Passed)
								net.beginMove(to);
							else if (state != State::Open)
								stays(to, 100 + int(state), {});
						}
						if (const auto not_ = net.stepMove())
							stays(to, int(not_->why), not_->seats);
						std::vector<int> vote;
						if (hostVote.open())
						{
							vote = { to, hostVote.by(), host::HostVote::needed(int(present.size()), lost.rules().percent), net.moving() ? 0 : hostVote.seconds(now),
								int(net.moving()), hostVote.count(present, true) };
							const std::vector<int> answered = hostVote.answered();
							vote.insert(vote.end(), answered.begin(), answered.end());
						}
						if (vote != voteShown)
						{
							voteShown = vote;
							net.notify(host::Net::Notice::Vote, vote);
							if (vote.empty())
								screens.closeNetDialog();
							else
								screens.showNetDialog("movevote", vote);
						}
					}
					// (a link that blinks needs no window)
					std::vector<int> shown;
					for (const auto& row : lost.board(now, present, std::chrono::seconds(net.gathering() ? 6 : 3), timed))
					{
						if (shown.empty())
							shown.push_back(host::LostPlayers::needed(int(present.size()), lost.rules().percent));
						shown.insert(shown.end(), { row.seat, int(row.loading), row.seconds, row.votes });
					}
					if (gatherShown && (lost.empty() || !shown.empty()))
					{
						gatherShown = false;
						screens.closeNetDialog();
					}
					if ((shown != board || came) && !leave && !serverAway)
					{
						board = shown;
						net.notify(host::Net::Notice::Waiting, board);
						if (gatherShown)
							;
						else if (board.empty())
							screens.closeNetDialog();
						else
							screens.showNetDialog("board", board);
					}
					if (choice == "quit")
					{
						multiSave(L"Multiplayer.CivBeyondSwordSave");
						if (!lobby) // (the others go on, with another host)
							net.notify(host::Net::Notice::HostQuit);
						playedBefore().over();
						g_relaunch = std::vector<std::wstring>{ L"--menu", L"--menu-page", L"multi" };
						leave = true;
					}
				}
				else
				{
					// (before what the host tells: the window about the link makes room for the host's)
					if (!hostLost && net.active() && net.away())
					{
						if (!awaySince)
							awaySince = Clock::now();
						if (net.hopeless() && !net.hasNotice()) // (one that is there anew has said so)
						{
							hostLost = true;
							net.stop();
							screens.showNetDialog(net.shown() ? "waitref" : "hostlost");
						}
						else if (!awayShown && !serverAway && Clock::now() - *awaySince > std::chrono::seconds(3))
						{
							awayShown = true;
							screens.showNetDialog("away");
						}
					}
					else if (awaySince)
					{
						awaySince.reset();
						if (std::exchange(awayShown, false) && !hostLost)
							screens.closeNetDialog();
					}
					for (;;)
					{
						const std::optional<host::Net::Told> told = net.active() ? net.takeNotice() : std::nullopt;
						if (!told)
							break;
						switch (told->what)
						{
						case host::Net::Notice::Waiting:
							board = told->seats;
							if (told->seats.empty())
								screens.closeNetDialog();
							else
								screens.showNetDialog("board", told->seats);
							break;
						case host::Net::Notice::Retired:
							tellOf("TXT_KEY_CONN_UPDATE_RETIRED", told->seats);
							break;
						case host::Net::Notice::Vote:
							voteShown = told->seats;
							if (told->seats.empty())
								screens.closeNetDialog();
							else
								screens.showNetDialog("movevote", told->seats);
							break;
						case host::Net::Notice::Paused:
							if (told->seats.size() == 2)
								pausedIs(told->seats[0] != 0, told->seats[1]);
							break;
						case host::Net::Notice::NoMove:
							tellNotMoved(told->seats);
							break;
						case host::Net::Notice::HostQuit:
							hostLost = true;
							playedBefore().over();
							net.stop();
							screens.showNetDialog("hostquit");
							break;
						case host::Net::Notice::Apart:
							tellApart();
							break;
						case host::Net::Notice::Resync:
						case host::Net::Notice::Rehost:
							// (the host starts the game again: joined again from the menu's waiting
							// room, for the same seat)
							hostLost = true;
							screens.showNetDialog(told->what == host::Net::Notice::Resync ? "resync" : "rehost");
							g_relaunch = std::vector<std::wstring>{ L"--menu-join", fs::path(net.address()).wstring(), L"--seat",
								std::to_wstring(int(game.getActivePlayer())) };
							leave = true;
							break;
						}
					}
					// (the host's state could not be put in place: joined again, as after a lost link)
					if (session.broken() && !leave)
					{
						hostLost = true;
						net.stop();
						g_relaunch = std::vector<std::wstring>{ L"--menu-join", fs::path(net.address()).wstring(), L"--seat",
							std::to_wstring(int(game.getActivePlayer())) };
						leave = true;
					}
					if (!leave)
					{
						const std::string choice = screens.takeNetChoice();
						if (choice.starts_with("newhost:") && lobby)
							lobby->tell("vote " + choice.substr(8));
						else if (choice.starts_with("substitute:") && lobby) // (the referee gone: who is to be the referee, or "wait". subs.go)
							lobby->tell("substitute " + choice.substr(11));
						else if (choice.starts_with("vote:") && net.active())
							net.vote(std::atoi(choice.c_str() + 5));
						else if (choice.starts_with("move:") && net.active())
						{
							net.askMove(std::atoi(choice.c_str() + 5));
							screens.closeNetDialog();
						}
						else if ((choice == "moveyes" || choice == "moveno") && net.active())
							net.answerMove(choice == "moveyes");
						else if (choice == "moveclose")
							screens.closeNetDialog();
						else if (choice == "pause" && net.active())
							net.requestPause(pausedBy < 0);
						else if (choice == "alone" && !net.shown()) // (what a player is shown is no whole game)
						{
							if (lobby)
								lobby->quit();
							net.stop();
							pausedBy = -1;
							screens.setNetPlayers({});
							sharedGoes = false;
							playedBefore().finished();
							awayShown = false;
							awaySince.reset();
							playedBefore().over();
							for (int p = 0; p < GC.getMAX_CIV_PLAYERS(); ++p)
								if (p != game.getActivePlayer() && GC.getInitCore().getSlotStatus(static_cast<PlayerTypes>(p)) == SS_TAKEN)
								{
									GC.getInitCore().setSlotStatus(static_cast<PlayerTypes>(p), SS_COMPUTER);
									CvPlayerAI::getPlayerNonInl(static_cast<PlayerTypes>(p)).updateHuman();
								}
							screens.closeNetDialog();
							hostLost = false;
						}
						else if (choice == "quit" || choice == "menu" || choice == "alone")
						{
							if (choice == "quit" && !net.shown())
								multiSave(L"Multiplayer.CivBeyondSwordSave");
							g_relaunch = std::vector<std::wstring>{ L"--menu", L"--menu-page", L"multi" };
							leave = true;
						}
					}
				}
			}
			// (only half of the host's state is in place: nothing may look at that game any more)
			if (session.broken())
			{
				if (!std::exchange(leave, true))
					g_relaunch = std::vector<std::wstring>{ L"--menu", L"--menu-page", L"multi" };
				continue;
			}
			bool changed = false;
			const PlayerTypes me = game.getActivePlayer();
			CvPlayerAI& player = CvPlayerAI::getPlayerNonInl(me);
			if (me != NO_PLAYER && player.getCurrentEra() != NO_ERA)
				era = GC.getEraInfo(player.getCurrentEra()).getType();
			// (while the AI plays for the player no turn is the player's: they watch, as while the others move)
			utility.watchLiving();
			if (mine(player))
			{
				if (preparedTurn != game.getGameTurn())
				{
					preparedTurn = game.getGameTurn();
					std::printf("  your turn %d: %d cities, %d units\n", game.getGameTurn(), player.getNumCities(), player.getNumUnits());
					// (for scripted games: which of our units have an enemy next to them)
					if (playLog)
					{
						int loop = 0;
						for (CvUnit* u = player.firstUnit(&loop); u; u = player.nextUnit(&loop))
							for (int dy = -1; dy <= 1; ++dy)
								for (int dx = -1; dx <= 1; ++dx)
									if (const CvPlot* p = GC.getMap().plot(u->getX() + dx, u->getY() + dy); (dx || dy) && p && p->isVisibleEnemyUnit(me))
										std::printf("  unit %d at %d,%d has an enemy at %d,%d\n", u->getID(), u->getX(), u->getY(), p->getX(), p->getY());
					}
					changed = true;
				}
				// As the original's interface does a few times a second: the popups (the DLL's
				// questions; what to research is asked only by the DLL, at the turn's end, so the
				// question comes with the next turn: as in the original, not at a turn's start nor
				// after the first city); once the units that moved are done, the next one that waits for orders (the
				// DLL holds it back with the cycle counter); then whether the turn is over (its "press
				// Enter", or ending it).
				// OpenCiv4's option (Keep the camera on a unit after it attacks): the active player's
				// attacker stays selected, and the camera goes to it when the battle is over, until the
				// player clicks or types; the next unit waits till then. (Off, as the original: the next unit
				// is chosen as soon as the battle ends, with Combat Zoom or without.)
				if (const std::optional<IDInfo> attacker = ui.takeFocusAttacker(); attacker && utility.keepAttacker())
					keptAttacker = KeptAttacker{ *attacker, window.inputCount(), false };
				if (keptAttacker)
				{
					CvUnit* unit = CvPlayerAI::getPlayerNonInl(keptAttacker->unit.eOwner).getUnit(keptAttacker->unit.iID);
					if (!utility.keepAttacker() || !unit || window.inputCount() != keptAttacker->inputs || ui.isDiploOrPopupWaiting())
						keptAttacker.reset();
					// (a quick fight the camera went to: once the game has waited after it)
					else if (!unit->isFighting() && !keptAttacker->looked && !host::Entities::fightHeld())
					{
						keptAttacker->looked = true;
						if (opt.lookX < 0 || opt.viewSeconds <= 0 || std::getenv("OC4_FOLLOW_CAMERA"))
							window.centerOn(unit->getX(), unit->getY());
						if (!ui.isSelected(unit))
							ui.selectUnit(unit, true, false, false);
					}
				}
				if (const auto now = Clock::now(); now - ticked > std::chrono::milliseconds(150))
				{
					ticked = now;
					ui.updatePopups(me);
					// (not while a popup waits, as the game core's own calls: a new city's name is
					// asked with the camera on the city, not on the next unit; nor while the option keeps
					// the attacker; nor while a city's screen is up: the next unit would take the
					// selection and close it, as when the turn's "what to build" popup is answered with
					// Examine City. It comes once the screen is left, after the question the city asks again.)
					// (nor while the camera stays on a quick fight: OpenCiv4's options to look at them)
					if (ui.getCycleSelectionCounter() > 0 && !ui.isDiploOrPopupWaiting() && !keptAttacker && !ui.isCityScreenUp() && !host::Entities::fightHeld())
					{
						ui.changeCycleSelectionCounter(-1);
						if (ui.getCycleSelectionCounter() == 0)
							game.updateSelectionList();
					}
					// (nothing selected in one's own turn: the next unit that needs orders is picked
					// at once, whatever emptied the selection. Seen in Wine, the films of backlog #132:
					// a deselect from the scripts (st06, st14) left nothing selected for one frame, then
					// the plot's worker was selected, 0.2 s later. The same guards as above, and none
					// with a city selected or in the World Builder.)
					else if (ui.getCycleSelectionCounter() == 0 && !ui.getHeadSelectedUnit() && !ui.getHeadSelectedCity() && player.isTurnActive() &&
						!ui.worldBuilder() && !ui.isDiploOrPopupWaiting() && !keptAttacker && !ui.isCityScreenUp())
						game.updateSelectionList();
					// (no end of turn in Advanced Start: the original asks for none there, seen on Windows)
					if (!ui.isDiploOrPopupWaiting() && !ui.isInAdvancedStart())
						game.updateTestEndTurn();
					// Ending idle turns (the option): the "press Enter" lasting, nothing up over the map.
					const host::AutoEndTurnView idle{
						.on = utility.autoEndTurn(),
						.turnActive = player.isTurnActive(),
						.endTurnMessage = ui.isEndTurnMessage(),
						.blocked = ui.isInAdvancedStart() || ui.isDiploOrPopupWaiting() || ui.shownPopup() || ui.isCitySelection() || screens.menuUp() || game.isHotSeat() || game.isPbem(),
						.turn = game.getGameTurn(),
						.inputs = window.inputCount(),
					};
					if (autoEndTurn.update(idle, now))
					{
						if (log)
							std::printf("  turn %d: idle, ended by itself\n", game.getGameTurn());
						// As Enter does it, through the action: CvGame::doControl is not exported.
						for (int i = 0; i < GC.getNumActionInfos(); ++i)
							if (GC.getActionInfo(i).getControlType() == CONTROL_ENDTURN)
							{
								act(i, false, false, false);
								break;
							}
					}
					changed = true;
				}
			}
			// The game over (won, lost: the player's turns are no more): its popups all the same,
			// the defeat or victory, the replay, one more turn or the main menu.
			// (and while the player watches the AI play: the game's menu)
			else if (game.getGameState() == GAMESTATE_OVER || (me != NO_PLAYER && !player.isAlive()) || utility.watch().on())
			{
				if (const auto now = Clock::now(); now - ticked > std::chrono::milliseconds(150))
				{
					ticked = now;
					ui.updatePopups(me);
					changed = true;
				}
			}
			// The game's cursor: the interface mode's (go to, air strike, ...), else its pointer.
			{
				int cursor = GC.getInfoTypeForString("CURSOR_DEFAULT");
				if (const InterfaceModeTypes mode = ui.getInterfaceMode(); mode != INTERFACEMODE_SELECTION && mode != NO_INTERFACEMODE)
					if (const int c = GC.getInterfaceModeInfo(mode).getCursorIndex(); c >= 0 && c < GC.getNumCursorInfos())
						cursor = c;
				if (const uint32_t art = utility.assets().artParts(); cursor != shownCursor || art != cursorArt)
				{
					shownCursor = cursor, cursorArt = art;
					fs::path file;
					if (cursor >= 0 && cursor < GC.getNumCursorInfos())
						if (const char* path = GC.getCursorInfo(CursorTypes(cursor)).getPath(); path && *path)
							if (const auto loc = utility.assets().locate(path); loc && !loc->file.empty())
								file = loc->file;
					window.setCursorFile(file);
					if (log)
						std::printf("  cursor %d: %s\n", cursor, file.string().c_str());
				}
			}
			// The popup up and the player's answer to it.
			const host::Interface::Popup* shown = ui.shownPopup();
			if ((shown ? shown->serial : 0) != shownPopup)
			{
				shownPopup = shown ? shown->serial : 0;
				if (shown)
				{
					popupView = capture.popupView(*shown, popupItems);
					window.setPopup(&popupView);
				}
				else
					window.setPopup(nullptr);
			}
			if (auto answer = window.takePopupAnswer(); answer && shown)
			{
				const auto item = [&](int i) { return i >= 0 && size_t(i) < popupItems.size() ? popupItems[size_t(i)] : -1; };
				if (answer->dismissed)
					ui.dismissPopup();
				else
				{
					std::vector<int> radio, checked;
					for (const int i : answer->radio)
						radio.push_back(item(i));
					for (const int i : answer->checked)
						checked.push_back(item(i));
					std::vector<std::pair<int, std::wstring>> edits;
					for (const auto& [i, text] : answer->edits)
					{
						std::wstring w(text.size(), L'\0');
						w.resize(size_t(MultiByteToWideChar(CP_UTF8, 0, text.data(), int(text.size()), w.data(), int(w.size()))));
						edits.push_back({ item(i), std::move(w) });
					}
					ui.answerPopup(item(answer->item), radio, checked, edits);
				}
				changed = true;
			}
			// (the plot the camera looks at, for the game's getLookAtPlot: next/previous city with
			// no city selected picks the city nearest it)
			{
				const auto look = window.look();
				ui.cameraX = int(std::floor(look.x)), ui.cameraY = int(std::floor(look.y));
			}
			auto clicks = window.takeClicks();
			// (a screen of its own up keeps the map's clicks: one beside it goes nowhere, as the original's)
			if (!clicks.empty() && screens.holdsInput())
				clicks.clear();
			// (a scripted game answers what it does not expect with the popup's first button)
			// (the mouse on the popup, "?<x,y>", "<x,y>", "!<x,y>" and ";<x,y>", goes to it as it is)
			const auto onPopup = [&] { return script.front() == '#' || script.front() == '\'' || script.front() == '%' ||
				((script.front() == '?' || script.front() == '<' || script.front() == '!' || script.front() == ';') && script.size() > 1 && script[1] != '{'); };
			if (!script.empty() && !onPopup() && ui.shownPopup() && Clock::now() - typed > std::chrono::milliseconds(1500))
				script.insert(0, "#0");
			if (const auto now = Clock::now(); (player.isTurnActive() || utility.watch().on() || (script.starts_with('|') && script.size() > 1)) && !script.empty() &&
				now - typed > std::chrono::milliseconds(400) &&
				(onPopup() || script.front() == '|' || !ui.shownPopup())) // (the rest waits for the popup's answer)
			{
				typed = now;
				if (script.front() == '|')
					script.erase(0, 1); // (typed at once, the others moving or not)
				render::MapWindow::PlotClick click;
				int button = -1;
				if (script.front() == '%' && script.size() > 1)
				{
					// "%u", "%d", "%l", "%r", "%e", "%t": an arrow, Return or Tab typed into the window, as a player's.
					if (const unsigned k = scriptedKey(script[1]))
						window.pressKey(k);
					script.erase(0, 2);
				}
				else if (script.front() == '\'')
				{
					// 'text': what the popup's next edit box gets when it is answered; with no popup up,
					// typed into the screens' edit box that has the keys (the Event Log's chat box)
					const size_t end = script.find('\'', 1);
					const std::string text = script.substr(1, end == std::string::npos ? std::string::npos : end - 1);
					std::wstring w(text.size(), L'\0');
					w.resize(size_t(MultiByteToWideChar(CP_UTF8, 0, text.data(), int(text.size()), w.data(), int(w.size()))));
					if (!ui.shownPopup())
						window.typeText(text);
					else
						scriptEdits.push_back(std::move(w));
					script.erase(0, end == std::string::npos ? script.size() : end + 1);
				}
				else if (script.front() == '#' && std::sscanf(script.c_str() + 1, "%d", &button) == 1)
				{
					// Answers the popup up (when there is one; else it waits, a few seconds at most):
					// its n-th button, or OK when it has no such button.
					const host::Interface::Popup* p = ui.shownPopup();
					if (p && shownPopup == p->serial)
					{
						std::vector<std::pair<int, std::wstring>> edits;
						for (size_t j = 0, k = 0; j < p->items.size() && k < scriptEdits.size(); ++j)
							if (p->items[j].kind == host::Interface::Popup::Item::Kind::Edit)
								edits.push_back({ int(j), scriptEdits[k++] });
						int chosen = -2;
						for (size_t i = 0; i < popupView.items.size(); ++i)
							if (popupView.items[i].kind == render::MapWindow::PopupView::Item::Kind::Button && button-- == 0)
							{
								std::printf("  popup \"%s\": %s\n", popupView.header.c_str(), popupView.items[i].text.c_str());
								chosen = popupItems[i];
								break;
							}
						if (chosen == -2 && p->okButton)
						{
							std::printf("  popup \"%s\": OK\n", popupView.header.c_str());
							chosen = -1;
						}
						if (chosen != -2)
						{
							ui.answerPopup(chosen, {}, {}, edits);
							changed = true;
						}
						scriptEdits.clear();
					}
					if (p || ++waited >= 8)
					{
						waited = 0;
						script.erase(0, std::min(script.find_first_not_of("0123456789", 1), script.size()));
					}
				}
				else if (const size_t at = script.find_first_not_of("^@+"), close = script.find_first_of(")]");
						 at != std::string::npos && (script[at] == '(' || script[at] == '[') && close != std::string::npos &&
						 std::sscanf(script.c_str() + at + 1, "%d,%d", &click.x, &click.y) == 2)
				{
					// ('^', '@' and '+' before it hold Ctrl, Alt and Shift)
					const std::string held = script.substr(0, at);
					click.right = script[at] == '(';
					click.shift = held.find('+') != std::string::npos, click.ctrl = held.find('^') != std::string::npos, click.alt = held.find('@') != std::string::npos;
					clicks.push_back(click);
					script.erase(0, close + 1);
				}
				else if (int px = 0, py = 0; (script.front() == '?' || script.front() == '/' || script.front() == '\\' || script.front() == '!' || script.front() == ';') &&
					script.size() > 1 && script[1] == '<' && script.find('>') != std::string::npos && std::sscanf(script.c_str() + 2, "%d,%d", &px, &py) == 2)
				{
					// "?<x,y>": the mouse moved to that pixel; "/<x,y>" the right button pressed there and
					// held, "\<x,y>" let go there (a drag, as the mouse's); "!<x,y>" and ";<x,y>" the same
					// with the left button.
					if (script.front() == '?')
						window.mouseMove(px, py);
					else
						window.mouseButton(px, py, script.front() == '!' || script.front() == ';', script.front() == '/' || script.front() == '!');
					script.erase(0, script.find('>') + 1);
				}
				else if (int px = 0, py = 0, qx = 0, qy = 0; script.front() == '<' && script.find('>') != std::string::npos &&
						 std::sscanf(script.c_str() + 1, "%d,%d:%d,%d", &px, &py, &qx, &qy) == 4)
				{
					// "<x,y:x2,y2>": the left button pressed at x,y, the mouse moved to x2,y2 and let go (a drag).
					if (log)
						std::printf("  drag %d,%d to %d,%d\n", px, py, qx, qy);
					window.mouseDrag(px, py, qx, qy);
					script.erase(0, script.find('>') + 1);
				}
				else if (int px = 0, py = 0, twice = script.starts_with("*<"), n = twice ? 0 : int(script.find_first_not_of("^@+"));
					n >= 0 && (script[size_t(n)] == '<' || twice) && script.find('>') != std::string::npos &&
					std::sscanf(script.c_str() + n + 1 + twice, "%d,%d", &px, &py) == 2)
				{
					// ('^', '@' and '+' before it hold Ctrl, Alt and Shift)
					const std::string held = script.substr(0, size_t(n));
					// "<x,y>": a left click at that pixel of the window, on what is there (a popup, the
					// screens, a unit's figure, a city's bar, a plot), as the mouse's; "*<x,y>" a double click.
					if (log)
						if (const auto c = window.clickAt(px, py, false))
							std::printf("  %s at %d,%d: plot %d,%d%s\n", twice ? "double click" : "click", px, py, c->x, c->y,
								c->onFigure ? " (a unit's figure)" : c->onCityBar ? " (a city's bar)" : "");
					window.mouseClick(px, py, twice, { held.find('+') != std::string::npos, held.find('^') != std::string::npos, held.find('@') != std::string::npos });
					script.erase(0, script.find('>') + 1);
				}
				else if (const size_t mods = script.find_first_not_of("^@+"), end = script.find('}');
						 mods != std::string::npos && (script[mods] == '{' || script.compare(mods, 2, "?{") == 0) && end != std::string::npos)
				{
					// "{Name}" or "{Name/part}": a click on the screens' widget so named ('^', '@' and '+'
					// before it hold Ctrl, Alt and Shift); "?{Name}" the mouse resting on it.
					const std::string held = script.substr(0, mods);
					script.erase(0, mods);
					const size_t close = end - mods;
					const bool hover = script.front() == '?';
					std::string name = script.substr(hover ? 2 : 1, close - (hover ? 2 : 1));
					int part = -1;
					if (const size_t slash = name.find('/'); slash != std::string::npos)
					{
						part = std::atoi(name.c_str() + slash + 1);
						name.resize(slash);
					}
					const bool shift = held.find('+') != std::string::npos, ctrl = held.find('^') != std::string::npos, alt = held.find('@') != std::string::npos;
					if (!(hover ? screens.hover(window, name, part) : screens.click(name, part, shift, ctrl, alt)))
						std::printf("  no widget %s/%d to %s\n", name.c_str(), part, hover ? "hover" : "click");
					script.erase(0, close + 1);
					changed = true;
				}
				else
				{
					// '>' ends the turn whatever is left (Shift+Enter), '~' is Esc, '.' waits; '^', '@'
					// and '+' before a key hold Ctrl, Alt and Shift.
					// ('&' holds Cmd: the option Mac keys makes it Ctrl or another key, KeyMap.h's macKey)
					size_t n = 0;
					bool shift = false, ctrl = false, alt = false, cmd = false;
					for (; n < script.size() && (script[n] == '^' || script[n] == '@' || script[n] == '+' || script[n] == '&'); ++n)
						(script[n] == '^' ? ctrl : script[n] == '@' ? alt : script[n] == '&' ? cmd : shift) = true;
					const auto typed = [&](unsigned k) {
						if (const auto m = render::macKey({ k, shift, ctrl, alt }, cmd, utility.macKeys()))
							press({ m->key, m->shift, m->ctrl, m->alt });
					};
					const char c = n < script.size() ? script[n] : '.';
					if (c == '>')
						press({ render::key::Return, true, false, false });
					else if (c == '~')
						press({ render::key::Escape, false, false, false });
					else if (std::isalnum(static_cast<unsigned char>(c)) || c == ' ')
						typed(unsigned(std::toupper(static_cast<unsigned char>(c))));
					else if (c == '%' && n + 1 < script.size())
					{
						// ("^%l": an arrow, Return or Tab with Ctrl held, as the game's hotkeys have them:
						// Ctrl+Left turns the camera)
						if (const unsigned k = scriptedKey(script[n + 1]))
							typed(k);
						++n;
					}
					script.erase(0, std::min(n + 1, script.size()));
					changed = true;
				}
			}
			// The WorldBuilder: the mouse over the map is its screen's (where it is, its buttons held,
			// its clicks: CvScreensInterface's mouseOverPlot, leftMouseDown, rightMouseDown), and the
			// plot its brush is on outlined (WorldBuilderGetHighlightPlot); the game's clicks wait.
			// Out of it, the mouse over the map as the original engine keeps it for the scripts
			// (CyInterface's getMouseOverPlot, isLeftMouseDown, isRightMouseDown; BUG's dot map editor
			// reads them every frame and draws its city where the mouse is): the plot under it, the
			// screens over the map told when it moves to another, and its buttons held. A click
			// whose press no frame saw (a scripted one, or one quicker than a frame) is held for this
			// frame, so that it is seen once.
			if (!ui.worldBuilder() && !opt.ownInterface)
			{
				const auto [hx, hy] = window.hoveredPlot();
				ui.mouseOverMap = hx >= 0 && window.uiHovered() < 0;
				int px = ui.mouseOverMap ? hx : ui.mouseX, py = ui.mouseOverMap ? hy : ui.mouseY;
				bool clicked[2] = {};
				for (const auto& click : clicks)
					if (!click.clear && !click.either)
					{
						clicked[click.right ? 1 : 0] = true;
						px = click.x, py = click.y;
					}
				if (px != ui.mouseX || py != ui.mouseY)
				{
					ui.mouseX = px, ui.mouseY = py;
					if (px >= 0)
						screens.mouseOverPlot();
				}
				bool down[2];
				for (int b = 0; b < 2; ++b)
				{
					const bool held = render::mouseHeld(b == 0);
					down[b] = (ui.mouseOverMap && held) || (clicked[b] && !heldSeen[b]);
					heldSeen[b] = held || (heldSeen[b] && !clicked[b]);
				}
				ui.mouseLeft = down[0], ui.mouseRight = down[1];
			}
			// An interface mode that outlines the plot under the mouse (its InterfaceModeInfo's
			// bHighlightPlot: Python's pick plot, ping, sign, the air missions), in the game core's
			// colour for it (CvGame::getNewHighlightPlot, getPlotHighlightColor: green; dark grey where
			// the units can't go; none where it isn't known or the script can't pick it), as the
			// WorldBuilder's brush (Wine: BUG's dot map editor, a green plot under the mouse).
			// Asked again only when the mode or the plot changes (pick plot asks the scripts).
			if (ui.worldBuilder())
				highlighted = { -2, -2, -2 }; // (the WorldBuilder's brush is drawn in that layer meanwhile)
			else
			{
				const InterfaceModeTypes mode = ui.getInterfaceMode();
				CvPlot* h = ui.mouseOverMap && !opt.ownInterface && mode != NO_INTERFACEMODE && mode != INTERFACEMODE_SELECTION
					? game.getNewHighlightPlot() : nullptr;
				if (const std::tuple<int, int, int> now{ h ? h->getX() : -1, h ? h->getY() : -1, int(mode) }; now != highlighted)
				{
					highlighted = now;
					utility.engine().clear(AREA_BORDER_LAYER_HIGHLIGHT_PLOT, true);
					if (const ColorTypes color = h ? game.getPlotHighlightColor(h) : NO_COLOR; color != NO_COLOR)
					{
						const NiColorA c = GC.getColorInfo(color).getColor();
						utility.engine().mark({ h->getX(), h->getY(), c.r, c.g, c.b, 0.9f, AREA_BORDER_LAYER_HIGHLIGHT_PLOT, true, false });
					}
					changed = true;
				}
			}
			window.setWorldBuilder(ui.worldBuilder() && !ui.isInAdvancedStart()); // (the fog stays in Advanced Start)
			// (CvMainInterface.updateHelpStrings: none with INTERFACE_HIDE_ALL; none in the WorldBuilder either, seen in Wine)
			window.setHelpHidden(ui.getShowInterface() == INTERFACE_HIDE_ALL || ui.getShowInterface() == INTERFACE_MINIMAP_ONLY);
			window.setTalking(utility.diplomacy().active());
			std::vector<std::pair<int, int>> selectedCities;
			for (CLLNode<IDInfo>* n = ui.headSelectedCitiesNode(); n; n = ui.nextSelectedCitiesNode(n))
				if (const CvCity* city = CvPlayerAI::getPlayerNonInl(n->m_data.eOwner).getCity(n->m_data.iID))
					selectedCities.emplace_back(city->getX(), city->getY());
			window.setSelectedCities(std::move(selectedCities));
			if (!ui.worldBuilder() && std::exchange(riverToolWas, false))
			{
				// (the WorldBuilder closed with the river chosen: its marks go)
				window.setGroundLines(0, {}, {});
				window.setGroundLines(1, {}, {});
				riverMarks = -1;
				try
				{
					pybind11::module_::import("oc4rivers").attr("stop")(true);
				}
				catch (pybind11::error_already_set&)
				{
				}
			}
			if (ui.worldBuilder())
			{
				namespace py = pybind11;
				try
				{
					py::module_ si = py::module_::import("CvScreensInterface");
					const int wbScreen = py::module_::import("CvScreenEnums").attr("WORLDBUILDER_SCREEN").cast<int>();
					const auto [hx, hy] = window.hoveredPlot();
					ui.mouseOverMap = hx >= 0 && window.uiHovered() < 0;
					ui.mouseLeft = ui.mouseOverMap && render::mouseHeld(true);
					ui.mouseRight = ui.mouseOverMap && render::mouseHeld(false);
					// The river chosen: the mouse is on the plots' edges, oc4rivers' (the script's own
					// clicks with Shift, Ctrl or Alt, its menus and edit screens, as ever).
					py::module_ rivers = py::module_::import("oc4rivers");
					const bool riverTool = rivers.attr("chosen")().cast<bool>();
					if (riverTool)
					{
						const auto at = ui.mouseOverMap ? window.hoveredPoint() : std::nullopt;
						// (Shift, Ctrl or Alt and a click: the script's, its menu)
						const auto mods = render::heldModifiers();
						rivers.attr("frame")(at ? (*at)[0] : -1.0f, at ? (*at)[1] : -1.0f, ui.mouseLeft, ui.mouseRight, mods.shift, mods.ctrl || mods.alt);
						changed = true;
					}
					else if (std::exchange(riverToolWas, false))
					{
						rivers.attr("stop")();
						window.setGroundLines(0, {}, {});
						window.setGroundLines(1, {}, {});
						riverMarks = -1;
					}
					if (ui.mouseOverMap && (hx != ui.mouseX || hy != ui.mouseY || ui.mouseLeft || ui.mouseRight))
					{
						ui.mouseX = hx, ui.mouseY = hy;
						si.attr("mouseOverPlot")(py::make_tuple(wbScreen));
						changed = true;
					}
					for (const auto& click : clicks)
					{
						ui.mouseX = click.x, ui.mouseY = click.y;
						si.attr("mouseOverPlot")(py::make_tuple(wbScreen));
						if (riverTool && !click.shift && !click.ctrl && !click.alt)
							rivers.attr("click")(click.fx, click.fy, click.right);
						else if (click.right)
							si.attr("rightMouseDown")(py::make_tuple(wbScreen));
						else
							si.attr("leftMouseDown")(py::make_tuple(wbScreen, click.shift, click.ctrl, click.alt));
						changed = true;
					}
					clicks.clear();
					if (riverTool)
					{
						// (the map read again now and then: another tool may have put water by a river)
						if (!std::exchange(riverToolWas, true) || ++riverFrames % 120 == 0)
							rivers.attr("refresh")();
						const py::tuple m = rivers.attr("marks")();
						const auto lines = [](const py::list& from) {
							std::vector<render::MapWindow::GroundLine> out;
							out.reserve(py::len(from));
							for (const py::handle h : from)
							{
								const py::tuple t = py::reinterpret_borrow<py::tuple>(h);
								out.push_back({ t[0].cast<float>(), t[1].cast<float>(), t[2].cast<float>(), t[3].cast<float>(),
									{ t[4].cast<float>(), t[5].cast<float>(), t[6].cast<float>() }, t[7].cast<float>(), t[8].cast<float>(),
									t[9].cast<bool>(), t[10].cast<bool>() });
							}
							return out;
						};
						if (const int version = m[0].cast<int>(); version != riverMarks)
						{
							riverMarks = version;
							std::vector<render::MapWindow::GroundRing> rings;
							for (const py::handle h : m[2].cast<py::list>())
							{
								const py::tuple t = py::reinterpret_borrow<py::tuple>(h);
								rings.push_back({ t[0].cast<float>(), t[1].cast<float>(), t[2].cast<float>(),
									{ t[3].cast<float>(), t[4].cast<float>(), t[5].cast<float>() }, t[6].cast<float>(), t[7].cast<float>() });
							}
							window.setGroundLines(0, lines(m[1].cast<py::list>()), std::move(rings));
						}
						window.setGroundLines(1, lines(m[3].cast<py::list>()), {});
					}
					utility.engine().clear(AREA_BORDER_LAYER_HIGHLIGHT_PLOT, true);
					// (in green, as the original's and the script's own big brush, COLOR_GREEN; none
					// with the river, whose edge under the mouse shows instead)
					if (const py::object h = si.attr("WorldBuilderGetHighlightPlot")(py::make_tuple(wbScreen)); !riverTool && py::len(h) >= 2)
					{
						const ColorTypes green = ColorTypes(GC.getInfoTypeForString("COLOR_GREEN"));
						const NiColorA c = green >= 0 ? GC.getColorInfo(green).getColor() : NiColorA(0, 1, 0, 1);
						utility.engine().mark({ h[py::int_(0)].cast<int>(), h[py::int_(1)].cast<int>(), c.r, c.g, c.b, 0.9f, AREA_BORDER_LAYER_HIGHLIGHT_PLOT, true, false });
					}
				}
				catch (py::error_already_set& e)
				{
					std::fprintf(stderr, "[oc4core] world builder: %s\n", e.what());
				}
			}
			// (while the others move, the map takes no clicks, as the original's: no city screen, no
			// selection and no orders then, seen in Wine)
			// (who watches the AI play looks into any city they see, with a double click: as its own player
			// sees it, and nothing they click in it is done)
			if (utility.watch().on())
			{
				for (const auto& click : clicks)
				{
					CvPlot* plot = GC.getMap().plot(click.x, click.y);
					if (!plot)
						continue;
					changed = true;
					if (CvCity* city = ui.isCityScreenUp() ? ui.getHeadSelectedCity() : nullptr)
					{
						if (click.twice)
							game.handleCityScreenPlotDoublePicked(city, plot, false, false, false);
						else if (!click.right)
							game.handleCityScreenPlotPicked(city, plot, false, false, false);
					}
					else if (CvCity* city = plot->getPlotCity(); click.twice && city && city->isRevealed(game.getActiveTeam(), true))
					{
						if (utility.viewAs(city->getOwner()))
							ui.selectCity(city, true);
					}
					else if (!click.right && (opt.lookX < 0 || opt.viewSeconds <= 0))
						window.centerOn(plot->getX(), plot->getY());
				}
				clicks.clear();
			}
			if (!player.isTurnActive() && !ui.worldBuilder() && !clicks.empty())
			{
				if (log)
					std::printf("  %zu map click(s) while the others move: dropped\n", clicks.size());
				clicks.clear();
			}
			for (auto click : clicks)
			{
				CvPlot* plot = GC.getMap().plot(click.x, click.y);
				if (!plot)
					continue;
				changed = true;
				// The gamepad's B pressed: out of an interface mode, else nothing selected any more.
				if (click.clear)
				{
					if (ui.getInterfaceMode() != INTERFACEMODE_SELECTION)
						ui.setInterfaceMode(INTERFACEMODE_SELECTION);
					else
						ui.clearSelectionList();
					continue;
				}
				// A mouse button on the map, heard by the scripts first, as the original's (they may take
				// it: the event manager's cheats, Ctrl+Alt on a city, Ctrl+Shift on a plot).
				if (!click.either && screens.active())
				{
					screens.hideFlyout(); // (any click on the map closes the plot's menu)
					const auto [mx, my] = window.mousePosition();
					if (screens.mouseEvent(click.right ? 3 : 1, mx, my, click.x, click.y, false, click.shift, click.ctrl, click.alt))
						continue;
				}
				// The city screen up: the clicks are the game core's, as the original engine hands them
				// over. A plot the city can work is worked or let go (CvCity::alterWorkingPlot: the
				// city's own plot gives its citizens back to the governor); a right click takes away
				// the forced choice; a click outside closes the screen (CITY_SCREEN_CLICK_WILL_EXIT),
				// as does a double click on the city.
				if (CvCity* city = ui.isCityScreenUp() ? ui.getHeadSelectedCity() : nullptr)
				{
					if (log)
						std::printf("  city screen %s at %d,%d\n", click.right && !click.either ? "right click" : click.twice ? "double click" : "click", plot->getX(), plot->getY());
					if (click.right && !click.either)
						game.handleCityScreenPlotRightPicked(city, plot, click.alt, click.shift, click.ctrl);
					else if (click.twice)
						game.handleCityScreenPlotDoublePicked(city, plot, click.alt, click.shift, click.ctrl);
					else
						game.handleCityScreenPlotPicked(city, plot, click.alt, click.shift, click.ctrl);
					continue;
				}
				// The gamepad's plot cursor: one's own units or city there are selected, as a left click;
				// anywhere else the selected units go there, as a right one (an interface mode's plot is a left click).
				if (click.either)
				{
					const CvUnit* head = ui.getHeadSelectedUnit();
					bool own = false;
					for (int i = 0; i < plot->getNumUnits() && !own; ++i)
						if (const CvUnit* u = plot->getUnitByIndex(i); u && u->getOwner() == me)
							own = true;
					if (const CvCity* city = plot->getPlotCity(); city && city->getOwner() == me)
						own = true;
					click.right = ui.getInterfaceMode() == INTERFACEMODE_SELECTION && head && !own;
				}
				// The interface mode wants a plot: its mission there (a right click leaves it).
				// Python's pick plot is the scripts': a left click on a plot they can pick (the game
				// core's highlight colour for it: revealed, CvGameInterface.canPickPlot) ends the mode
				// and gives them the plot (CvEventReporter::plotPicked, their onPlotPicked), as the
				// shipped mods' scripts expect (Gods of Old's prophets set the mode and never end it);
				// the selected units get no order. BUG's dot map editor reads the mouse itself (a city
				// placed with the left button, taken away with the right) and sets the mode again
				// after each click, later in the frame (its screen's update), so it stays on there, as
				// in the original under Wine.
				if (const InterfaceModeTypes mode = ui.getInterfaceMode(); mode == INTERFACEMODE_PYTHON_PICK_PLOT)
				{
					const bool pick = !click.right && game.getPlotHighlightColor(plot) != NO_COLOR;
					if (log)
						std::printf("  %s at %d,%d: %s\n", GC.getInterfaceModeInfo(mode).getType(), plot->getX(), plot->getY(),
							click.right ? "cancelled" : pick ? "picked" : "not to be picked");
					if (click.right || pick)
						ui.setInterfaceMode(INTERFACEMODE_SELECTION);
					if (pick)
						CvEventReporter::getInstance().plotPicked(plot);
					continue;
				}
				else if (mode != INTERFACEMODE_SELECTION)
				{
					CvSelectionGroup* group = ui.getSelectionList();
					if (log)
						std::printf("  %s at %d,%d: %s\n", GC.getInterfaceModeInfo(mode).getType(), plot->getX(), plot->getY(),
							click.right ? "cancelled" : group && group->canDoInterfaceModeAt(mode, plot) ? "done" : "not there");
					if (!click.right && group && group->canDoInterfaceModeAt(mode, plot))
						if (const int m = GC.getInterfaceModeInfo(mode).getMissionType(); m != NO_MISSION)
						{
							utility.setModifierKeys(click.shift, click.ctrl, click.alt);
							game.selectionListGameNetMessage(GAMEMESSAGE_PUSH_MISSION, m, plot->getX(), plot->getY(), 0, false, click.shift);
							utility.setModifierKeys(false, false, false);
						}
					if (click.right || (group && group->canDoInterfaceModeAt(mode, plot)))
						ui.setInterfaceMode(INTERFACEMODE_SELECTION);
					continue;
				}
				// One's city, as the original's: a double click on it or its name bar opens its screen
				// (the units there are in the plot list then), one click on the bar selects the city
				// (what it builds in the bottom panel); one click on its plot is any plot's (its
				// units). One click on one of the figures in it is, as anywhere, its unit's; a double
				// click there opens the city too (Wine). OpenCiv4's option opens the
				// screen with one click on the city or its bar.
				// The first click of a double click is a click (it selects the units there); the city's
				// screen then opens with the units selected before it, the ones Esc gives back (Wine:
				// on its plot, its bar or a figure in it).
				CvCity* ownCity = plot->getPlotCity() && plot->getPlotCity()->getOwner() == me ? plot->getPlotCity() : nullptr;
				const auto before = std::exchange(selectedBeforeClick, std::nullopt);
				if (!click.right && !click.twice)
				{
					selectedBeforeClick.emplace();
					for (CLLNode<IDInfo>* n = ui.headSelectionListNode(); n; n = ui.nextSelectionListNode(n))
						selectedBeforeClick->push_back(n->m_data);
				}
				// (Shift with a left click is the plot's menu, a city's too: seen in Wine, backlog #113)
				const bool plotMenu = !click.right && click.shift && !click.ctrl && !click.alt;
				if (!click.right && (!plotMenu || click.onCityBar) && (!click.onFigure || click.twice) && !opt.ownInterface && screens.active())
					if (CvCity* city = ownCity)
					{
						// (with Shift, Ctrl or Alt it selects cities, below)
						if (click.twice || (utility.cityOneClick() && !click.shift && !click.ctrl && !click.alt))
						{
							if (click.twice && before)
							{
								ui.clearSelectionList();
								for (const IDInfo& id : *before)
									if (CvUnit* u = CvPlayerAI::getPlayerNonInl(id.eOwner).getUnit(id.iID); u && u->getOwner() == me)
										ui.insertIntoSelectionList(u, false, false, false, false, true);
							}
							ui.selectCity(city, true);
							continue;
						}
						// (the game core's: Ctrl all one's cities on the continent, Alt all of them, as the
						// bar's help says, Shift one more or one less; the units keep their selection
						// meanwhile and have it back when the cities are let go. Shift with no city selected
						// is the plot's menu. Seen in the original on Windows.)
						if (click.onCityBar && (!click.shift || ui.isCitySelection()))
						{
							game.selectCity(city, click.ctrl, click.alt, click.shift);
							continue;
						}
					}
				// Cities selected by their bars: a click elsewhere lets them go and does nothing more, with
				// either button, but on one's own units it selects those (seen in the original on Windows).
				const bool cityLetGo = ui.isCitySelection();
				if (cityLetGo)
					ui.clearSelectedCities();
				if (!click.right)
				{
					// The unit the plot shows (CvPlot::updateCenterUnit's first choices): one of yours
					// there that is selected, else your best defender there. Seen in Wine (backlog #113):
					// a click on a stack with its Worker selected keeps the Worker; Ctrl and Alt then take
					// its type or the whole stack (CvGame::selectGroup).
					CvUnit* own = nullptr;
					for (int i = 0; i < plot->getNumUnits() && !own; ++i)
						if (CvUnit* u = plot->getUnitByIndex(i); u && u->getOwner() == me && u->IsSelected())
							own = u;
					if (!own)
						own = plot->getBestDefender(me, NO_PLAYER, nullptr, false, false, true);
					if (!own)
						own = plot->getBestDefender(me);
					for (int i = 0; i < plot->getNumUnits() && !own; ++i)
						if (CvUnit* u = plot->getUnitByIndex(i); u && u->getOwner() == me)
							own = u;
					// Shift with a left click: the plot's menu at the mouse (CvGame::startFlyoutMenu), the
					// selection and the camera as they are (seen in Wine, backlog #113).
					const bool menu = plotMenu;
					if (menu)
					{
						const auto [mx, my] = window.mousePosition();
						screens.showFlyout(*plot, mx, my);
					}
					// (a double click selects the whole stack, as Alt does, and so groups it: "Double
					// clicking on a stack of units will group them together", TXT_KEY_HINT_INTERFACE_6;
					// seen in Wine, backlog #113)
					// (none of one's units there: the selection stays, as the original's, seen in Wine)
					else if (own)
						ui.selectGroup(own, click.shift, click.ctrl, click.alt || click.twice);
					// (as the original's: the camera goes to the plot clicked, another's units there or
					// not. It stays for one's own units, seen on Windows with a click on the figures
					// and beside them, and for one's own city, its plot or a figure in it (Wine: so a
					// double click's second click lands where the first did); a scripted game told where
					// to look keeps looking there)
					if (!menu && !ownCity && !own && !cityLetGo && (opt.lookX < 0 || opt.viewSeconds <= 0 || std::getenv("OC4_FOLLOW_CAMERA")))
						window.centerOn(plot->getX(), plot->getY());
				}
				else if (ui.getHeadSelectedUnit() && !cityLetGo)
				{
					utility.setModifierKeys(click.shift, click.ctrl, click.alt);
					// (the order's: moves have none of the DLL's; none for the units' own plot, where
					// they go nowhere, as the original's: a right button let go back on it is silent)
					if (const CvUnit* head = ui.getHeadSelectedUnit(); head->plot() != plot)
						ui.unitSound(head, true);
					game.selectionListMove(plot, click.alt, click.shift, click.ctrl);
					utility.setModifierKeys(false, false, false);
				}
			}
			for (const auto& key : window.takeKeys())
			{
				// (Ctrl+Shift+X while the AI plays for the player: theirs again. Esc is the game's menu then too, and
				// in a city's screen the next one's arrows)
				if (utility.watch().on() && key.key == 'X' && key.ctrl && key.shift && !key.alt)
					screens.watchKey();
				// (Enter is the end turn button's then too: one turn, not under a screen or a menu)
				else if (utility.watch().on() && key.key == render::key::Return && !key.ctrl && !key.alt && !ui.isCityScreenUp() && !ui.isDiploOrPopupWaiting() && !screens.holdsInput())
					utility.watch().step();
				else if (utility.watch().on() ? key.key == render::key::Escape || (ui.isCityScreenUp() && (key.key == render::key::Return || key.key == render::key::Left ||
						 key.key == render::key::Right)) : player.isTurnActive() || utility.diplomacy().active())
					press(key);
				// (the Pause key of a multiplayer game whenever, as the original's)
				else if (key.key == render::key::Pause && host::Net::get().active())
					press(key);
				// (out of its turn Esc still closes the screen on top: an advisor opened while the
				// others move)
				else if (key.key == render::key::Escape)
					screens.escape();
				// (and the advisors' and the Civilopedia's keys still open them, as the original's: F1
				// while the others move, seen in Wine; the map's and the units' keys do nothing)
				else if (const int a = hotkeyAction(key, gameKey(key.key), true); a >= 0)
				{
					if (log)
						std::printf("  key %u: screen action %d while the others move\n", key.key, a);
					act(a, key.shift, key.ctrl, key.alt);
				}
				changed = true;
			}
			if (const auto a = window.takeActionClick(); a && size_t(*a) < actionIds.size())
			{
				act(actionIds[size_t(*a)], held(render::key::Shift), held(render::key::Control), held(render::key::Menu));
				changed = true;
			}
			// The right button held: the way the selected units would take there, as the original
			// shows it (the game core's interface pathfinder, the turns each plot is reached in).
			// (none with a city selected: the button lets the city go)
			const CvUnit* pathHead = ui.isCitySelection() ? nullptr : ui.getHeadSelectedUnit();
			const std::pair<const void*, int> from{ pathHead, pathHead ? pathHead->getX() * 4096 + pathHead->getY() : -1 };
			// The go-to modes (G, a worker's road to there: Alt+R, ...: those the XML marks bGotoPlot)
			// show it for the plot under the mouse without the button, as the original does. (none in
			// the WorldBuilder, where the right button takes away what is on a plot)
			const bool playing = mine(player) && !ui.worldBuilder();
			const InterfaceModeTypes pathMode = ui.getInterfaceMode();
			window.setGoingTo(playing && pathMode > NO_INTERFACEMODE && pathMode < NUM_INTERFACEMODE_TYPES && GC.getInterfaceModeInfo(pathMode).getGotoPlot() &&
				pathHead && pathHead->getOwner() == me);
			// None while a script picks a plot (BUG's dot map editor, whose right button takes a city
			// away): there the original shows no way to it, neither with the button held nor for a
			// press begun in that mode and still held after the mode ends.
			std::optional<std::pair<int, int>> pointed = playing ? window.pathTarget() : std::nullopt;
			if (!pointed)
				pickPress = false;
			else if (ui.getInterfaceMode() == INTERFACEMODE_PYTHON_PICK_PLOT)
				pickPress = true;
			if (pickPress)
				pointed.reset();
			if (const auto target = pointed; target != pathShown || (target && (from != pathFrom || pathMode != pathFoundIn)))
			{
				pathShown = target;
				pathFrom = from;
				pathFoundIn = ui.getInterfaceMode();
				ui.setGotoPlot(target ? GC.getMap().plot(target->first, target->second) : nullptr);
				window.setPath(target ? findPath(ui, *target) : render::MapWindow::PathView{});
				pathMission.clear();
			}
			// (no plot pointed at: the selected units' own Go To orders, if they have any)
			if (!pathShown)
				if (auto key = playing ? missionKey(ui) : MissionKey{}; key != pathMission)
				{
					pathMission = std::move(key);
					window.setPath(missionPath(ui, pathMission));
				}
			// (development: OC4_MP_MOUSE=<seed> rests the mouse on another plot each frame, as far as the
			// game core can tell: the plot's help, and the selected units' way there)
			if (const char* wander = std::getenv("OC4_MP_MOUSE"))
			{
				static std::minstd_rand plots(unsigned(std::atoi(wander)) + 1);
				const int x = int(plots() % unsigned(GC.getMap().getGridWidth())), y = int(plots() % unsigned(GC.getMap().getGridHeight()));
				capture.plotHelp(x, y, false);
				findPath(ui, { x, y });
			}
			// The plots the game core colours for what is selected (the city's worked plots, the
			// recommended city sites, a ranged unit's reach, ...), when it says they changed, as
			// the original engine asks it for them (CvGame::updateColoredPlots).
			host::Engine& engine = utility.engine();
			const CvUnit* head = ui.getHeadSelectedUnit();
			const CvCity* headCity = ui.getHeadSelectedCity();
			const std::tuple<const void*, const void*, int, int> selected{ head, headCity, head ? head->getX() : -1, head ? head->getY() : -1 };
			if (ui.isDirty(ColoredPlots_DIRTY_BIT) || selected != coloredFor)
			{
				ui.setDirty(ColoredPlots_DIRTY_BIT, false);
				game.updateColoredPlots();
			}
			// The selected settler's founding border, as the engine draws it: the plots a city
			// founded there would claim (its own and the eight next to it: CvCity::init's free
			// culture), in the player's colour.
			if (engine.foundingDirty.exchange(false) || selected != coloredFor)
			{
				engine.clear(AREA_BORDER_LAYER_FOUNDING_BORDER, true);
				// (with a unit that can found a city selected the original shows every plot's
				// yields, as with the yields toggle on: seen in Wine, the films of backlog #132,
				// a settler selected and not a warrior or a worker)
				ui.foundYields = head && head->getOwner() == me && ui.canSelectionListFound();
				bool founds = false;
				for (int i = 0; head && head->getOwner() == me && i < GC.getNumActionInfos() && !founds; ++i)
					// (where it can found now: none next to a city, as in the original)
					founds = GC.getActionInfo(i).getMissionType() == MISSION_FOUND && game.canHandleAction(i, nullptr, false);
				if (founds)
				{
					const NiColorA& c = GC.getColorInfo(static_cast<ColorTypes>(GC.getPlayerColorInfo(CvPlayerAI::getPlayerNonInl(me).getPlayerColor()).getColorTypePrimary())).getColor();
					for (int dy = -1; dy <= 1; ++dy)
						for (int dx = -1; dx <= 1; ++dx)
							if (const CvPlot* p = GC.getMap().plot(head->getX() + dx, head->getY() + dy))
								engine.mark({ p->getX(), p->getY(), c.r, c.g, c.b, 0.9f, AREA_BORDER_LAYER_FOUNDING_BORDER, true, false });
				}
			}
			coloredFor = selected;
			if (const uint64_t c = engine.cameraVersion; c != cameraShown)
			{
				cameraShown = c;
				window.setCameraAngles(engine.baseTurn, engine.basePitch, engine.satellite);
			}
			// The globe: up while the camera is out past where it starts (wheeled out or in there
			// too, seen in Wine), F11 taking it out or back in.
			if (engine.globeVersion == globeShown && window.globeShown() != engine.globeUp)
			{
				engine.setGlobeviewUp(window.globeShown());
			}
			// The fog of war's mode on top of the engine's stack: none in debug mode (CvGame::toggleDebugMode).
			if (const uint64_t f = engine.fogVersion; f != fogShown)
			{
				fogShown = f;
				window.setFogOfWarOff(engine.fogMode == FOGOFWARMODE_OFF);
			}
			// The globe: its view, and its layer's plots coloured (the game core's colours for the
			// active player, again each turn).
			if (const uint64_t g = engine.globeVersion; g != globeShown || (engine.globeLayer >= 0 && game.getGameTurn() != globeTurn))
			{
				globeShown = g;
				globeTurn = game.getGameTurn();
				window.setGlobeView(engine.globeUp);
				globeMarks.clear();
				std::vector<CvGlobeLayerData> layers;
				game.getGlobeLayers(layers);
				if (const int l = engine.globeLayer; l >= 0 && size_t(l) < layers.size() && layers[size_t(l)].m_eType != GLOBE_LAYER_UNIT &&
					layers[size_t(l)].m_eType != GLOBE_LAYER_RESOURCE && me != NO_PLAYER)
				{
					std::vector<NiColorA> colors;
					std::vector<CvPlotIndicatorData> indicators;
					CvPlayerAI::getPlayerNonInl(me).getGlobeLayerColors(layers[size_t(l)].m_eType, engine.globeOption, colors, indicators);
					// (some layers give a plot several colours, the culture its owners' shares: mixed)
					CvMap& map = GC.getMap();
					const size_t per = std::max<size_t>(1, colors.size() / size_t(std::max(map.numPlots(), 1)));
					for (int i = 0; i < map.numPlots() && (size_t(i) + 1) * per <= colors.size(); ++i)
					{
						float r = 0, gr = 0, b = 0, a = 0, n = 0;
						for (size_t k = 0; k < per; ++k)
							if (const NiColorA& c = colors[size_t(i) * per + k]; c.a > 0.01f)
								r += c.r, gr += c.g, b += c.b, a = std::max(a, c.a), ++n;
						if (n > 0)
							if (const CvPlot* p = map.plotByIndex(i))
								globeMarks.push_back({ p->getX(), p->getY(), 1000, { r / n, gr / n, b / n }, std::min(a, 1.0f) * 0.55f, false, true });
					}
				}
				marksShown = ~0ull; // (shown with the others)
			}
			if (const uint64_t version = engine.marksVersion; version != marksShown)
			{
				marksShown = version;
				render::MapWindow::PlotMarks shownMarks;
				std::vector<host::Engine::PlotMark> marks;
				std::vector<host::Engine::Sign> signs;
				{
					std::lock_guard lock(engine.marksMutex);
					marks = engine.marks;
					signs = engine.signs;
				}
				for (const auto& m : marks)
				{
					const auto [x, y] = m.core ? host::windowPlot({ m.x, m.y }) : std::pair{ m.x, m.y };
					// (the WorldBuilder's plot and brush, a settler's founding border, a settler's view of the
					// cities' plots (Show City Radius), and the layers past the game's own that scripts draw
					// (BUG's dot map's cities), in the original's area border style)
					const bool hatched = m.border && (m.layer == AREA_BORDER_LAYER_HIGHLIGHT_PLOT || m.layer == AREA_BORDER_LAYER_WORLD_BUILDER ||
						m.layer == AREA_BORDER_LAYER_FOUNDING_BORDER || m.layer == AREA_BORDER_LAYER_CITY_RADIUS || m.layer >= NUM_AREA_BORDER_LAYERS);
					shownMarks.marks.push_back({ x, y, m.layer, { m.r, m.g, m.b }, m.a, m.border, false, hatched, m.style });
				}
				for (const auto& s : signs)
				{
					const auto [x, y] = s.core ? host::windowPlot({ s.x, s.y }) : std::pair{ s.x, s.y };
					shownMarks.signs.push_back({ x, y, host::gameMarkup(s.caption.c_str()), { 1, 0.95f, 0.75f } });
				}
				shownMarks.marks.insert(shownMarks.marks.end(), globeMarks.begin(), globeMarks.end());
				window.setPlotMarks(std::move(shownMarks));
			}
			// The effects the game core set off: at their plots, as they look.
			for (const auto& e : engine.takeEffects())
			{
				const auto [path, scale, rate] = host::effectArt(e.type);
				if (path.empty())
					continue;
				// (at the window's plots already: the game core gives their places in its viewport's
				// coordinates, CvPlot::getPoint, as the map is captured)
				window.triggerEffect(path, e.x, e.y, e.fx, e.fy, e.rotation, scale, rate);
			}
			// The game's screens: their input, then their update (and redraw) for this frame.
			screens.input(window);
			screens.frame(window, int(window.width()), int(window.height()));
			// (asked here, on this thread, once a frame: the game core asks isFocused on the worker too)
			// (not the Event Log's: its key closes it again, and the flag and the menu button stay beside it,
			// seen in the original on Windows, testgames/shots/pn50-feedback2/e1, e2)
			if (const bool focus = ui.screenUp && ui.screenUp() && !screens.onlyTurnLog(); focus != ui.screenFocus)
			{
				// (the flag, the help and the menu button go while a screen is up: seen in Wine)
				ui.screenFocus = focus;
				ui.setDirty(MiscButtons_DIRTY_BIT, true);
			}
			ui.screensHoldInput = screens.holdsMessages();
			ui.screenQueued = ui.screenPopupQueued();
			ui.messagesCleared = ui.isCityScreenUp();
			ui.messagesStopped = ui.screensHoldInput || ui.isPopupUp() || ui.messagesCleared || utility.diplomacy().active();
			// The game: the orders sent (the others' turns after ours: on the worker, below).
			// (on the worker too: the update that ends our turn does the turn's work, half a
			// second and more in a big mod; one that takes longer than a frame leaves the window
			// live until it is done, and this frame's rest waits for it)
			const int turn = game.getGameTurn();
			// (OpenCiv4's options to look at quick fights: the game waits for the camera, but never over
			// the network, where every player's game would wait for this one)
			host::Entities::setFightCamera(utility.fightCameraAttack(), utility.fightCameraDefence(), !host::Net::get().active() && !hosting);
			// (a battle shown: the game goes on a battle slice at a time, as its animation)
			// (not in the WorldBuilder, but in Advanced Start: what is bought there is carried out by the game)
			if (mine(player) && !host::Entities::battleWait() && (!ui.worldBuilder() || ui.isInAdvancedStart()))
			{
				worker.start([&session] {
					session.update();
					// (multiplayer: the host waits for the slowest player, so a computer that draws
					// fewer pictures a second than the game has frames would slow everyone down: it
					// runs a few of those that wait between two pictures)
					// (not past the end of the game: the others' games stop at the update that ends it, below, and the
					// player who was defeated last would play on alone, a turn with each update, since no human has a turn)
					const host::Net& net = host::Net::get();
					for (int more = 0; more < 4 && net.active() && net.framesWaiting() > 1 && !host::Entities::battleWait() &&
						GC.getGame().getGameState() != GAMESTATE_OVER; ++more)
						session.update();
				});
				if (!worker.finishWithin(std::chrono::milliseconds(20)))
				{
					window.setBusy(true);
					continue;
				}
				if (session.broken())
					continue;
			}
			changed = changed || game.getGameTurn() != turn;
			// The city screen flies down to look straight down at the city; closed, back out to
			// where the camera was. (the next city's screen flies over to that one)
			if (const CvCity* city = ui.isCityScreenUp() ? ui.getHeadSelectedCity() : nullptr;
				city ? std::pair{ city->getX(), city->getY() } != cityScreen : cityScreen.first >= 0)
			{
				const bool toggled = (city != nullptr) != (cityScreen.first >= 0);
				if (city)
				{
					cityScreen = { city->getX(), city->getY() };
					window.enterCityView(cityScreen.first, cityScreen.second);
				}
				else
				{
					window.leaveCityView();
					cityScreen = { -1, -1 };
				}
				if (log && toggled)
				{
					const auto at = Clock::now();
					std::printf("  city screen %s after %lld frames in %.2f s\n", city ? "up" : "closed", frames - cityFrames, std::chrono::duration<double>(at - cityToggled).count());
					cityFrames = frames, cityToggled = at;
				}
			}
			if (ui.lookAtX >= 0)
			{
				// (a scripted game told where to look keeps looking there; development: OC4_FOLLOW_CAMERA=1
				// lets the game move it, as in play)
				if (opt.lookX < 0 || opt.viewSeconds <= 0 || std::getenv("OC4_FOLLOW_CAMERA"))
					window.centerOn(ui.lookAtX, ui.lookAtY);
				if (playLog && !player.isTurnActive())
					std::printf("  others' move shown: the camera to %d,%d at %.2fs\n", ui.lookAtX, ui.lookAtY,
						std::chrono::duration<double>(Clock::now() - start).count());
				ui.lookAtX = ui.lookAtY = -1;
			}
			if (ui.lookAtPointX >= 0)
			{
				if (opt.lookX < 0 || opt.viewSeconds <= 0 || std::getenv("OC4_FOLLOW_CAMERA"))
				{
					if (ui.lookAtJumpDistance > 0)
						window.lookAtPoint(ui.lookAtPointX, ui.lookAtPointY, ui.lookAtJumpDistance);
					else if (ui.lookAtBattleZoom)
						window.enterBattleView(ui.lookAtPointX, ui.lookAtPointY, ui.lookAtBattleDirX);
					else
						window.panToBattle(ui.lookAtPointX, ui.lookAtPointY);
				}
				ui.lookAtPointX = ui.lookAtPointY = -1;
				ui.lookAtJumpDistance = -1;
			}
			// The quick fights told (FightShow), one at a time: the map as the fight began while the
			// camera travels to it (none when it is well in view already: nothing waits then), then as
			// it ended, for half a second.
			{
				std::lock_guard lock(fightShowsMutex);
				const auto at = Clock::now();
				const auto showResult = [&] {
					window.setMap(fightShows.empty() ? capture.capture(ui.worldBuilder() ? nullptr : &ui) : fightShows.front().before);
					fightStage = FightStage::Hold, fightStageAt = at;
					host::Entities::setFightTravelling(false);
					if (playLog)
						std::printf("  quick fight shown: the camera to %.1f,%.1f at %.2fs\n", fightX, fightY, std::chrono::duration<double>(at - start).count());
				};
				if (fightStage == FightStage::None && !fightShows.empty())
				{
					fightX = fightShows.front().x, fightY = fightShows.front().y;
					window.setMap(fightShows.front().before);
					fightShows.pop_front();
					const bool inView = window.pointInView(fightX, fightY, 0.2f);
					if (playLog)
						std::printf("  quick fight begins at %.1f,%.1f at %.2fs%s\n", fightX, fightY, std::chrono::duration<double>(at - start).count(),
							inView ? ", in view" : "");
					if (inView)
						showResult();
					else
					{
						if (opt.lookX < 0 || opt.viewSeconds <= 0 || std::getenv("OC4_FOLLOW_CAMERA"))
							window.centerOnPoint(fightX, fightY);
						fightStage = FightStage::Travel, fightStageAt = at;
						host::Entities::setFightTravelling(true);
					}
				}
				else if (fightStage == FightStage::Travel)
				{
					const render::MapWindow::Look look = window.look();
					// (within half a plot: the camera's last ease the fight's result shows in, as the original's battle
					// begins while its pan to it ends, about 0.45 s, seen on Windows, pn50-films-qc03)
					const bool there = std::abs(look.x - fightX) < 0.5f && std::abs(look.y - fightY) < 0.5f;
					if (there || !window.travelling() || at - fightStageAt >= host::Interface::kFightTravelAtMost)
						showResult();
				}
				else if (fightStage == FightStage::Hold && at - fightStageAt >= host::Interface::kFightHoldAfter)
				{
					fightStage = FightStage::None;
					if (fightShows.empty())
						host::Entities::setFightShowing(false);
				}
			}
			if (std::exchange(ui.releaseCamera, false))
				window.leaveBattleView();
			const auto now = Clock::now();
				changed = session.takeShown() || changed; // (a hidden game's view: drawn at once)
				if (changed || now - captured > std::chrono::milliseconds(200))
				{
				// (the Great Wall asked for since, along the borders as they are now; a save without
				// it: laid for the city with the wonder)
				engine.layGreatWalls([] { return host::greatWallCities(); });
				if (const uint64_t v = engine.greatWallVersion; v != greatWallShown)
				{
					greatWallShown = v;
					std::vector<render::MapSnapshot::WallChain> chains;
					for (const host::GreatWall& w : engine.greatWalls())
					{
						// (in the window's plots: a viewport moves them all alike)
						const auto [wx, wy] = host::windowPlot({ w.cityX, w.cityY });
						for (const host::GreatWallChain& c : w.chains)
						{
							auto& out = chains.emplace_back();
							out.closed = c.closed;
							for (const auto& p : c.corners)
								out.corners.push_back({ p[0] + wx - w.cityX, p[1] + wy - w.cityY });
						}
					}
					capture.setGreatWall(std::move(chains));
				}
				// (in the WorldBuilder no unit shows as selected, as the original's)
				// (handed to the window below, once the others' next slice has started: it reads only this copy; High Detail
				// Terrain read here, on the game's thread, and set there before the map: else built twice)
				hdtTaken = utility.highDetailTerrain(GC.getInfoTypeForString("GRAPHICOPTION_HIRES_TERRAIN", true));
				// (while quick fights are shown: their pictures, above)
				if (fightStage == FightStage::None && !host::Entities::fightHeld())
					mapTaken = &capture.capture(ui.worldBuilder() ? nullptr : &ui);
				if (sounds.started())
				{
					sounds.setSoundscape(host::Sounds::worldSounds() ? soundscapeHere() : -1);
					sounds.setTerritoryMusic(territoryMusicHere());
				}
				std::string state = game.getGameState() == GAMESTATE_OVER ? "the game is over" : !player.isAlive() ? "you have been defeated"
					: host::Net::get().watcher() ? "you are watching" : hosting ? "you are the referee" : utility.watch().on() ? (utility.watch().paused() ? "the AI plays: paused" : "the AI plays") : !player.isTurnActive() ? "the other civilizations move" : ui.isEndTurnMessage() ? "press Enter to end the turn" : "your turn";
				if (const InterfaceModeTypes mode = ui.getInterfaceMode(); mode != INTERFACEMODE_SELECTION && mode != NO_INTERFACEMODE)
					state = host::gameText(GC.getInterfaceModeInfo(mode).getDescription()) + ": click the plot (right click, Esc: cancel)";
				if (const host::Net& net = host::Net::get(); net.active())
					state += "  -  " + net.status();
				window.setStatus(capture.caption() + "  -  " + state);
				if (const CvUnit* unit = ui.getHeadSelectedUnit(); playLog && unit && unit->getID() != loggedUnit)
				{
					loggedUnit = unit->getID();
					std::printf("  selected unit %d (type %d) at %d,%d\n", unit->getID(), int(unit->getUnitType()), unit->getX(), unit->getY());
				}
				if (!screens.active())
				{
					window.setInfo(capture.selectionInfo(ui));
					updateActions(player);
				}
				captured = now;
			}
			hear(false);
			const float frameSeconds = std::min(std::chrono::duration<float>(now - last).count(), 0.1f);
			// (a multiplayer state shown: stamped once drawn, below; taken here, before the others' slice can set it again)
			const bool newShown = captured == now && std::exchange(host::timesShown, false);
			last = now;
			// Not our turn: the others move, a tenth of a second of the game at a time (or one of
			// its updates, however long), then the map is captured again.
			// (a leader talking to the player holds them until the talk is over, as the original's; not
			// in a multiplayer game, where every player's game waits for this one's frames)
			// (the AI in the player's place: all of them, unless it is paused or something is up that the player
			// reads: a screen, a city, the game's menu)
			if (!hosting && othersMove() && (!utility.watch().on() || (!ui.isDiploOrPopupWaiting() && !ui.isCityScreenUp() && !ui.worldBuilder() && !screens.holdsInput())) &&
				game.getGameState() != GAMESTATE_OVER &&
				(!utility.diplomacy().active() || host::Net::get().active()))
			{
				// (a move shown: the next update a slice after the last, the window live meanwhile)
				if (Clock::now() >= nextShownMoveUpdate)
				{
					window.setBusy(true);
					const auto slice = utility.quickEnemyMoves() ? kQuickShownMoveSlice : kShownMoveSlice;
					host::Entities::setQuickShownMoves(utility.quickEnemyMoves());
					worker.start([&session, &game, &nextShownMoveUpdate, &othersMove, slice] {
						const auto until = Clock::now() + std::chrono::milliseconds(100);
						do
							if (host::Entities::battleWait())
								Sleep(5);
							else
							{
								// (the update that ends a timer too: the next group's move a slice later)
								const bool wasShown = shownMoveOn();
								session.update();
								if (wasShown || shownMoveOn())
								{
									nextShownMoveUpdate = Clock::now() + slice;
									break;
								}
							}
						while (othersMove() && Clock::now() < until &&
							game.getGameState() != GAMESTATE_OVER);
					});
				}
			}
			// The map's new copy and the picture: after the others' slice has started, so that the game goes on meanwhile
			// on its own thread. Both read only what was captured, as the window does above while the worker is busy.
			// (on a late huge map the copy and the picture take long beside the slice, most on a weak computer:
			// measured, the computer players' turns 7 to 36 % shorter in the browser, 10 % in the Mac program)
			if (const render::MapSnapshot* taken = std::exchange(mapTaken, nullptr))
			{
				window.setHighDetailTerrain(hdtTaken);
				std::lock_guard taking(mapTakenMutex);
				window.setMap(*taken);
			}
			window.frame(frameSeconds);
			if (newShown)
				host::stamp("drawn");
		}
		// (the shared game goes on another day: PlayedBefore::playing)
		if (sharedGoes)
			playedBefore().playing(false);
		// (the game is ours again before anything else looks at it)
		while (!worker.finish())
			Sleep(5);
		window.setBusy(false);
		if (host::Net& net = host::Net::get(); net.active() && !hosting)
		{
			std::printf("  %s, turn %d\n", net.status().c_str(), game.getGameTurn());
			net.stop();
		}
		const double seconds = std::chrono::duration<double>(Clock::now() - start).count();
		std::printf("  map view: %lld frames in %.1fs (%.0f per second), the longest %.0f ms\n", frames, seconds, double(frames) / std::max(seconds, 0.001),
			longestFrame * 1000);
		if (log)
		{
			std::printf("  %s\n", window.cameraText().c_str());
			logMapKnown("at the end");
		}
	}

	std::string lowerAscii(std::string s)
	{
		for (char& c : s)
			c = char(std::tolower(static_cast<unsigned char>(c)));
		return s;
	}

	fs::path thisProgram()
	{
		wchar_t exe[MAX_PATH]{};
		GetModuleFileNameW(nullptr, exe, MAX_PATH);
		return exe;
	}

	// Where the mods the menu installs go: openciv4's own folder, never the game's Mods.
	fs::path installedModsFolder() { return documentsFolder() / L"My Games" / L"openciv4" / L"Mods"; }

	// The mods that can be installed: mods.ini beside the program, or in a macOS app's Resources (a
	// release build's, with the checksums of its BULL cores), else the list built into it
	// (apps/oc4core/mods.ini).
	std::vector<mods::ModEntry> modList()
	{
		std::string text(reinterpret_cast<const char*>(kOc4ModsIni));
		for (const fs::path& file : { exeFolder() / "mods.ini", exeFolder().parent_path() / "Resources" / "mods.ini" })
			if (std::ifstream in(file, std::ios::binary); in)
			{
				text.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
				break;
			}
		try
		{
			return mods::parseManifest(text);
		}
		catch (const std::exception& e)
		{
			std::printf("  %s\n", e.what());
			return {};
		}
	}

	// The game core of this system that a mod brings in its Assets folder.
	std::string modCoreFile()
	{
#if defined(_WIN32)
		return std::string(OC4_GAME_CORE_NAME_STR) + ".dll";
#elif defined(__APPLE__)
		return std::string("lib") + OC4_GAME_CORE_NAME_STR + ".dylib";
#else
		return std::string("lib") + OC4_GAME_CORE_NAME_STR + ".so";
#endif
	}

	// The mods of the list for this system, a line each for the starter, which installs them (--where;
	// apps/oc4start/install.go reads it): section, id, name, version, url, sha256, strip, target, writes,
	// parts and the lines of its ini (these apart by 0x1f), its core's mark, its kind (art, part, or none).
	void printListedMods()
	{
		const auto together = [](const std::vector<std::string>& list) {
			std::string out;
			for (const std::string& s : list)
				out += (out.empty() ? "" : "\x1f") + s;
			return out;
		};
		for (const mods::ModEntry& e : mods::forThisPlatform(modList()))
			std::printf("listed\t%s\t%s\t%s\t%s\t%s\t%s\t%d\t%s\t%s\t%s\t%s\t%s\t%s\n", e.section.c_str(), e.id.c_str(), e.name.c_str(), e.version.c_str(),
				e.url.c_str(), e.sha256.c_str(), e.strip, e.target.c_str(), e.writes.c_str(), together(e.parts).c_str(), together(e.modIni).c_str(), e.core.c_str(), e.art ? "art" : e.part ? "part" : "");
	}

	struct KnownMod;
	void rememberMod(const KnownMod& mod);

	// A mod played from the menu here before: its name as saves have it ("Mods\Name\"; empty: the
	// game without one), its --mod and the program that ran it (each has the game core of its mods).
	struct KnownMod
	{
		std::string folder;
		fs::path mod, exe;
	};

	const fs::path& knownModsFile()
	{
		static const fs::path file = documentsFolder() / L"My Games" / L"openciv4" / L"mods.txt";
		return file;
	}

	fs::path utf8ToPath(const std::string& s) { return fs::path(std::u8string(s.begin(), s.end())); }

	std::vector<KnownMod> readKnownMods()
	{
		std::vector<KnownMod> mods;
		std::ifstream in(knownModsFile());
		for (std::string line; std::getline(in, line);)
		{
			const size_t a = line.find('\t'), b = a == std::string::npos ? a : line.find('\t', a + 1);
			if (b != std::string::npos)
				mods.push_back({ line.substr(0, a), utf8ToPath(line.substr(a + 1, b - a - 1)), utf8ToPath(line.substr(b + 1)) });
		}
		std::error_code ec;
		std::erase_if(mods, [&](const KnownMod& m) { return !fs::exists(m.exe, ec); });
		return mods;
	}

	void rememberMod(const KnownMod& mod)
	{
		auto mods = readKnownMods();
		std::erase_if(mods, [&](const KnownMod& m) { return _stricmp(m.folder.c_str(), mod.folder.c_str()) == 0; });
		mods.push_back(mod);
		std::error_code ec;
		fs::create_directories(knownModsFile().parent_path(), ec);
		std::ofstream out(knownModsFile(), std::ios::trunc);
		for (const KnownMod& m : mods)
			out << m.folder << '\t' << utf8Path(m.mod) << '\t' << utf8Path(m.exe) << '\n';
	}

	// Every mod the menu can start: the folders in openciv4's Mods folder, then those in the game's
	// Mods folder (by their full path: the save names them "Mods\Name\" all the same; the first of
	// one name wins), then the others played here before. A mod folder dropped in is there at once.
	std::vector<KnownMod> availableMods(const fs::path& btsDir)
	{
		std::vector<KnownMod> out;
		const auto add = [&](const KnownMod& m) {
			if (std::none_of(out.begin(), out.end(), [&](const KnownMod& o) { return _stricmp(o.folder.c_str(), m.folder.c_str()) == 0; }))
				out.push_back(m);
		};
#ifdef __EMSCRIPTEN__
		add({ "", {}, thisProgram() }); // (the game without a mod is always there: its page is beside the mods')
		const fs::path roots[] = { installedModsFolder(), "/mods" }; // (tools/wasm/mods.js)
#else
		const fs::path roots[] = { installedModsFolder(), btsDir / "Mods" };
#endif
		for (const fs::path& root : roots)
			for (const fs::path& f : mods::modFolders(root))
				add({ "Mods\\" + utf8Path(f.filename()) + "\\", fs::absolute(f), thisProgram() });
		for (const KnownMod& m : readKnownMods())
			add(m);
		return out;
	}

	// The menu's lines for them: "folder<TAB>note" (note: "g" for one in the game's own Mods folder,
	// "32" for a mod with only the original's 32-bit game core, which plays on the game's own core here).
	std::vector<std::string> modLines(const fs::path& btsDir, const std::string& except)
	{
		std::vector<std::string> out;
		for (const KnownMod& m : availableMods(btsDir))
			if (m.folder != except)
			{
				const fs::path dir = m.mod.empty() ? fs::path() : m.mod.is_absolute() ? m.mod : btsDir / m.mod;
				std::error_code ec;
				const bool games = !dir.empty() && fs::equivalent(dir.parent_path(), btsDir / "Mods", ec);
				out.push_back(m.folder + '\t' + (games ? "g" : "") + (!dir.empty() && mods::needs64BitCore(dir, modCoreFile()) ? "32" : ""));
			}
		return out;
	}

	// (false: the player does not want the mod it is to be started with, and this game goes on)
	bool startAgain(const fs::path& startDir, const fs::path& program, const std::vector<std::wstring>& args)
	{
		// (locked in: the starter does it, always with its own program)
		if (host::Starter* starter = host::Starter::get())
		{
			std::vector<std::string> parts{ "restart" };
			for (const std::wstring& a : args)
				parts.push_back(utf8Path(fs::path(a)));
			const std::string answer = starter->ask(parts.begin(), parts.end());
			std::printf("\nstarting again: %s\n", answer.c_str());
			return answer == "yes";
		}
#ifdef _WIN32
		const std::wstring exe = program.wstring();
		std::wstring line = L"\"" + exe + L"\"";
		for (const std::wstring& a : args)
			line += L" " + host::quotedForWindows(a);
		STARTUPINFOW si{ sizeof(si) };
		PROCESS_INFORMATION pi{};
		std::wprintf(L"\nstarting again: %s\n", line.c_str());
		if (CreateProcessW(exe.c_str(), line.data(), nullptr, nullptr, FALSE, 0, nullptr, startDir.c_str(), &si, &pi))
		{
			CloseHandle(pi.hThread);
			CloseHandle(pi.hProcess);
		}
#elif defined(__EMSCRIPTEN__)
		std::string lines;
		for (const std::wstring& a : args)
		{
			if (a.find_first_of(L"\r\n") != a.npos) // (one argument a line)
				return false;
			lines += (lines.empty() ? "" : "\n") + fs::path(a).string();
		}
		EM_ASM({ Module['startAgain']?.(UTF8ToString($0).split('\n')); }, lines.c_str());
#else
		std::error_code ec;
		fs::current_path(startDir, ec);
		std::vector<std::string> strings{ program.string() };
		for (const std::wstring& a : args)
			strings.push_back(fs::path(a).string());
		std::vector<char*> argv;
		for (std::string& a : strings)
			argv.push_back(a.data());
		argv.push_back(nullptr);
		pid_t child = 0;
		if (posix_spawn(&child, argv[0], nullptr, nullptr, argv.data(), environ) != 0)
			std::fprintf(stderr, "cannot start %s\n", argv[0]);
#endif
		return true;
	}

	// The program of another mod (its install's, logs' and window's options kept).
	bool startAgain(const Options& opt, const KnownMod& mod, const std::vector<std::wstring>& then)
	{
		std::vector<std::wstring> args;
		for (size_t i = 0; i + 1 < opt.kept.size(); i += 2)
			if (opt.kept[i] != L"--mod" && opt.kept[i] != L"--python-home")
				args.insert(args.end(), { opt.kept[i], opt.kept[i + 1] });
		if (!mod.mod.empty())
			args.insert(args.end(), { L"--mod", mod.mod.wstring() });
		args.insert(args.end(), then.begin(), then.end());
		return startAgain(opt.startDir, mod.exe, args);
	}

#ifdef __EMSCRIPTEN__
	// Whether a program started for that ("--menu", "--load") would have other add-ons of BUG than this one (tools/wasm/mods.js).
	bool otherAddOns(const char* what)
	{
		return EM_ASM_INT({ return Module['oc4OtherAddOns']?.(UTF8ToString($0)) ? 1 : 0; }, what);
	}
#endif

	// Where a multiplayer game's start is kept (the host's save, the one a player got).
	fs::path multiplayerFolder()
	{
		const fs::path folder = documentsFolder() / L"My Games" / L"openciv4" / L"Saves" / L"multi";
		fs::create_directories(folder);
		return folder;
	}

	// A start file of this program's own: two games at once on one computer (hosted, joined or one
	// of each) must not write over each other's.
	fs::path multiplayerFile(const wchar_t* kind)
	{
#ifdef _WIN32
		const unsigned long me = GetCurrentProcessId();
#else
		const unsigned long me = static_cast<unsigned long>(getpid());
#endif
		return multiplayerFolder() / std::format(L"{}-{}.CivBeyondSwordSave", kind, me);
	}

	// ... gone once every player has it.
	void forgetMultiplayerFile(const fs::path& file)
	{
		const std::wstring name = file.filename().wstring();
		std::error_code ec;
		if (file.parent_path() == multiplayerFolder() && (name.starts_with(L"host-start-") || name.starts_with(L"joined-")))
			fs::remove(file, ec);
	}

	// The temporary main menu (python/oc4menu.py; the original's is the engine's own): the
	// game to play, before there is one. Its leading "{Name}" keys click its widgets, a few a
	// second; with --view-seconds it gives up after that long (and saves --screenshot).
	std::optional<host::MenuChoice> runMenu(const Options& opt, render::MapWindow& window, host::Utility& utility, const std::string& title,
		const std::vector<std::string>& mapScripts, const std::vector<std::string>& mods, std::string& keys, const std::string& message)
	{
		using Clock = std::chrono::steady_clock;
		window.setPlaying(true); // (the keys are the menu's)
		host::Screens screens(utility);
		host::Screens::setTextWidth([&window](const std::string& markup, int font) { return window.textWidth(markup, font); });
		host::Screens::setTextHeight([&window](const std::string& markup, int width, int font) { return window.textHeight(markup, width, font); });
		host::Screens::setTableRow([&window](const std::string& style) { return window.tableRow(style); });
		host::Screens::setPanelLayout([&window](const std::string& style) { return window.panelLayout(style); });
		window.setUiWheel([&screens](int x, int y, int delta) { return screens.wheel(x, y, delta); });
		std::vector<std::pair<fs::path, std::string>> saveFolders;
		if (const fs::path documents = documentsFolder(); !documents.empty())
		{
			const fs::path bts = documents / L"My Games" / L"Beyond the Sword" / L"Saves";
			saveFolders = { { bts / L"single", "single" }, { bts / L"single" / L"auto", "auto" }, { bts / L"single" / L"quick", "quick" }, { bts / L"multi", "multi" }, { bts / L"multi" / L"auto", "multi auto" },
				{ documents / L"My Games" / L"openciv4" / L"Saves" / L"auto", "openciv4 auto" } };
		}
		if (opt.uiScale >= 0)
			utility.forceUiScale(opt.uiScale);
		if (opt.showFps)
			window.setFrameRateShown(true);
		if (opt.wasdPan)
			utility.forceWasdPan();
		window.setWasdPan(utility.wasdPan());
		if (opt.autoEndTurn)
			utility.forceAutoEndTurn();
		window.setAutoEndTurn(utility.autoEndTurn());
		window.setUiScale(utility.uiScale());
		if (!screens.startMenu(int(window.width()), int(window.height()), title, mapScripts, saveFolders, mods, message, opt.menuPage))
			throw std::runtime_error("the main menu did not start");
		// Its music (the mod's, if it has its own), unless sound is off.
		host::Sounds& sounds = utility.sounds();
		if (const char* s = std::getenv("OC4_SOUND"); s ? std::string_view(s) != "0" : opt.viewSeconds <= 0)
			sounds.start(s && std::string_view(s) == "mute");
		// (the opening menu's the options chose: Options -> Graphics -> Opening Menu)
		sounds.setTalkMusic(-1, utility.audioScripts().index(screens.menuSoundtrack().c_str(), AUDIOTAG_2DSCRIPT));
		std::optional<host::MenuChoice> choice;
		auto last = Clock::now(), typed = last;
		const auto start = last;
		while (!choice && window.pump())
		{
			const auto now = Clock::now();
			if (opt.viewSeconds > 0 && std::chrono::duration<double>(now - start).count() > opt.viewSeconds)
				break;
			screens.frame(window, int(window.width()), int(window.height()));
			screens.input(window);
			for (const auto& k : window.takeKeys())
				if (k.key == render::key::Escape)
					screens.escape();
			window.takeClicks(); // (no map under it)
			// (a scripted menu: "%d" and the like are keys, as in a game)
			if (keys.starts_with('%') && keys.size() > 1 && now - typed > std::chrono::milliseconds(400))
			{
				if (const unsigned k = scriptedKey(keys[1]))
					window.pressKey(k);
				keys.erase(0, 2);
				typed = now;
			}
			// (a scripted menu: "<x,y>" clicks that pixel as the mouse does; 'text' is typed)
			if (int px = 0, py = 0; keys.starts_with('<') && now - typed > std::chrono::milliseconds(400) &&
				keys.find('>') != std::string::npos && std::sscanf(keys.c_str() + 1, "%d,%d", &px, &py) == 2)
			{
				window.mouseClick(px, py);
				keys.erase(0, keys.find('>') + 1);
				typed = now;
			}
			if (keys.starts_with('\'') && now - typed > std::chrono::milliseconds(400))
				if (const size_t end = keys.find('\'', 1); end != std::string::npos)
				{
					window.typeText(keys.substr(1, end - 1));
					keys.erase(0, end + 1);
					typed = now;
				}
			// (a scripted menu: "{Name}" clicks that widget)
			if (keys.starts_with('{') && now - typed > std::chrono::milliseconds(400))
				if (const size_t end = keys.find('}'); end != std::string::npos)
				{
					// ("{Name/part}": a part of it, as an item of an open pull down)
					std::string name = keys.substr(1, end - 1);
					int part = -1;
					if (const size_t slash = name.find('/'); slash != std::string::npos)
					{
						part = std::atoi(name.c_str() + slash + 1);
						name.resize(slash);
					}
					if (!screens.click(name, part))
						std::printf("  menu: no widget %s\n", name.c_str());
					keys.erase(0, end + 1);
					typed = now;
				}
			choice = screens.takeMenuChoice();
			// (full screen as in a game, when the profile says so; the options' box too)
			window.setFullscreen(utility.graphicOptionChosen(GC.getInfoTypeForString("GRAPHICOPTION_FULLSCREEN", true)));
			window.setArtParts(utility.artParts());
			sounds.update({}, "");
			window.frame(std::min(std::chrono::duration<float>(now - last).count(), 0.1f));
			last = now;
		}
		if (!choice && !opt.screenshot.empty())
		{
			window.saveScreenshot(opt.screenshot);
			std::printf("  saved %s\n", opt.screenshot.string().c_str());
		}
		screens.closeMenu();
		window.setUi({});
		window.setUiWheel({});
		sounds.setTalkMusic(-1, -1);
		return choice;
	}

	// A multiplayer game's waiting room: the menu's waiting page in the window (the game's own
	// look: its picture, a panel, buttons), live while the host waits for the others or a player
	// for the host.
	class WaitingRoom
	{
	public:
		WaitingRoom(const Options& opt, render::MapWindow& window, host::Utility& utility, const std::string& title)
			: m_opt(opt), m_window(window), m_utility(utility), m_screens(utility)
		{
			window.setPlaying(true); // (the keys are the page's)
			window.setStatus({});
			host::Screens::setTextWidth([&window](const std::string& markup, int font) { return window.textWidth(markup, font); });
			host::Screens::setTextHeight([&window](const std::string& markup, int width, int font) { return window.textHeight(markup, width, font); });
			window.setUiWheel([this](int x, int y, int delta) { return m_screens.wheel(x, y, delta); });
			if (opt.uiScale >= 0)
				utility.forceUiScale(opt.uiScale);
			window.setUiScale(utility.uiScale());
			if (!m_screens.startMenu(int(window.width()), int(window.height()), title, {}, {}, {}, {}, "wait"))
				throw std::runtime_error("the waiting room did not start");
		}
		WaitingRoom(const WaitingRoom&) = delete;
		WaitingRoom& operator=(const WaitingRoom&) = delete;
		~WaitingRoom()
		{
			m_screens.closeMenu();
			m_window.setUi({});
			m_window.setUiWheel({});
		}

		// What it says: see host::Screens::setWaiting.
		void set(const std::string& role, const std::string& headline, const std::vector<std::string>& lines = {}, const std::string& address = {},
			int here = 0, int players = 0)
		{
			m_screens.setWaiting(role, headline, lines, address, here, players);
		}

		// One frame of it; false once the player cancels (its button, Esc) or closes the window.
		bool frame()
		{
			if (!m_window.pump())
			{
				m_closed = true;
				return false;
			}
			const auto now = std::chrono::steady_clock::now();
			m_screens.frame(m_window, int(m_window.width()), int(m_window.height()));
			m_screens.input(m_window);
			for (const auto& k : m_window.takeKeys())
				if (k.key == render::key::Escape)
					m_screens.escape();
			m_window.takeClicks(); // (no map under it)
			const bool cancelled = m_screens.takeMenuChoice().has_value();
			m_window.setFullscreen(m_utility.graphicOptionChosen(GC.getInfoTypeForString("GRAPHICOPTION_FULLSCREEN", true)));
			m_window.frame(std::min(std::chrono::duration<float>(now - m_last).count(), 0.1f));
			m_last = now;
			// (scripted, as the menu: given up after --view-seconds, with a --screenshot of it)
			if (!m_opt.screenshot.empty() && m_opt.viewSeconds > 0 && std::chrono::duration<double>(now - m_start).count() > m_opt.viewSeconds)
			{
				m_window.saveScreenshot(m_opt.screenshot);
				std::printf("  saved %s\n", m_opt.screenshot.string().c_str());
				return false;
			}
			return !cancelled;
		}

		// The player closed the window (not the page's Cancel): OpenCiv4 ends, no menu again.
		bool closed() const { return m_closed; }

	private:
		bool m_closed = false;
		const Options& m_opt;
		render::MapWindow& m_window;
		host::Utility& m_utility;
		host::Screens m_screens;
		const std::chrono::steady_clock::time_point m_start = std::chrono::steady_clock::now();
		std::chrono::steady_clock::time_point m_last = m_start;
	};

	// Signed in to Tailscale, through the helper: the first time the player signs in in a browser,
	// at the address shown meanwhile. False when it cannot (why) or the player gives up (no why).
	bool tailscaleReady(WaitingRoom* room, bool french, std::string& why)
	{
		std::string told;
		for (;;)
		{
			auto asked = std::async(std::launch::async, [] { return host::TailLink::status(); });
			do
				if (room && !room->frame())
					return false;
			while (asked.wait_for(std::chrono::milliseconds(16)) != std::future_status::ready);
			const host::TailLink::Status s = asked.get();
			if (s.state == "running")
				return true;
			if (s.state == "refused")
			{
				std::printf("  multiplayer: Tailscale was not allowed\n");
				why = french ? "Tailscale n'a pas été autorisé." : "Tailscale was not allowed.";
				return false;
			}
			if (s.state == "error")
			{
				std::printf("  multiplayer: Tailscale: %s\n", s.error.c_str());
				why = french ? "Tailscale ne démarre pas :\n" + s.error : "Tailscale does not start:\n" + s.error;
				return false;
			}
			if (s.state == "login" && !s.login.empty())
			{
				if (room)
					room->set("signin", french ? "Connecte-toi à Tailscale, une seule fois" : "Sign in to Tailscale, this once",
						french ? std::vector<std::string>{ "La page s'ouvre dans ton navigateur. Reviens ici ensuite : la partie continue toute seule." }
							   : std::vector<std::string>{ "The page opens in your browser. Come back here after it: the game goes on by itself." }, s.login);
				if (told != s.login)
					std::printf("  multiplayer: sign in to Tailscale at %s\n", s.login.c_str());
				told = s.login;
			}
			else if (room)
				room->set("link", s.state == "download" ? (french ? "Téléchargement du programme d'aide pour Tailscale…" : "Downloading the Tailscale helper…")
									: s.state == "approval" ? (french ? "Ton réseau Tailscale doit accepter cet ordinateur…" : "Your Tailscale network has to approve this computer…")
														: (french ? "Démarrage de Tailscale…" : "Starting Tailscale…"));
			std::fflush(stdout);
			const auto until = std::chrono::steady_clock::now() + std::chrono::milliseconds(700);
			while (std::chrono::steady_clock::now() < until)
			{
				if (room && !room->frame())
					return false;
				std::this_thread::sleep_for(std::chrono::milliseconds(16));
			}
		}
	}

	// BULL's options that its game core asks BUG for while a turn runs, in every player's game (its sources,
	// BULL-x64: CvSelectionGroup.cpp doTurn and groupBuild, CvUnit.cpp convert): as this player has them.
	std::map<std::string, bool> sharedOptions(host::PythonHost& python)
	{
		std::map<std::string, bool> out;
		if (!python.moduleExists("BugOptions", false))
			return out;
		for (const char* id : { "Actions__SentryHealing", "Actions__SentryHealingOnlyNeutral", "Actions__PreChopForests", "Actions__PreChopImprovements", "MiscHover__UpdateUnitNameOnUpgrade" })
		{
			CyArgsList args;
			args.add(id);
			args.add(true);
			if (long value = 0; python.callFunction("CvAppInterface", "getOptionBOOL", args.makeFunctionArgs(), &value))
				out[id] = value != 0;
		}
		return out;
	}

	// Why the host does not let this game in (Net::refusal), for the player to read; empty: it did not say no.
	std::string whyRefused(const std::string& error, bool french)
	{
		const size_t at = error.find("refused: ");
		if (at == std::string::npos)
			return {};
		std::vector<std::string> lines;
		std::stringstream in(error.substr(at + 9));
		for (std::string line; std::getline(in, line);)
			lines.push_back(line.substr(0, 200));
		lines.resize(3);
		const size_t space = lines[0].find(' ');
		const std::string kind = lines[0].substr(0, space);
		std::string mod = space == std::string::npos ? "" : lines[0].substr(space + 1); // ("Mods\\Name\\")
		if (mod.ends_with('\\'))
			mod.pop_back();
		mod.erase(0, mod.rfind('\\') + 1);
		if (kind == "copy")
		{
			const std::string mine = host::Net::get().modFiles().coreVersion, theirs = lines[2];
			std::string what;
			bool unknown = false;
			std::stringstream parts(lines[1]);
			for (std::string part; std::getline(parts, part, ',');)
			{
				std::string name;
				if (part == "core" || part == "core unknown")
				{
					name = french ? "le cœur du jeu" : "the game core";
					if (!mine.empty() || !theirs.empty())
						name += french ? " (hôte : " + (theirs.empty() ? "inconnu" : theirs) + ", toi : " + (mine.empty() ? "inconnu" : mine) + ")"
									   : " (host: " + (theirs.empty() ? "unknown" : theirs) + ", you: " + (mine.empty() ? "unknown" : mine) + ")";
					unknown = unknown || part == "core unknown";
				}
				else if (part == "scripts")
					name = french ? "les scripts" : "the scripts";
				else if (part == "data")
					name = french ? "les données (XML)" : "the data (XML)";
				else
					continue;
				what += (what.empty() ? "" : ", ") + name;
			}
			if (unknown)
				return french ? "Impossible de savoir si vos deux copies du mod " + mod + " sont les mêmes.\nÀ vérifier : " + what + ".\nInstallez-le tous les deux depuis « Installer un mod », puis rejoins sa partie."
							  : "Your copy of the mod " + mod + " may not be the host's.\nCannot be compared: " + what + ".\nBoth of you: install it with Install a Mod, then join again.";
			return french ? "Ta copie du mod " + mod + " n'est pas celle de la partie.\nDifférent : " + what + ".\nInstallez la même version tous les deux, puis rejoins sa partie."
						  : "Your copy of the mod " + mod + " is not the same as the host's.\nDifferent: " + what + ".\nInstall the same version on both computers, then join again.";
		}
		if (kind == "full")
			return french ? "La partie est d\u00e9j\u00e0 en cours, et toutes ses places sont prises." : "The game is being played already, and every seat in it is taken.";
		if (kind == "mod" && mod.empty())
			return french ? "Celui qui héberge joue sans mod.\nPasse au jeu sans mod, puis rejoins sa partie." : "The host plays without a mod.\nSwitch to the game without one, then join again.";
		if (kind == "mod")
			return french ? "Celui qui héberge joue avec le mod " + mod + ".\nPasse à ce mod, puis rejoins sa partie."
						  : "The host plays the mod " + mod + ".\nSwitch to that mod, then join again.";
		return french ? "Celui qui héberge a une autre version du jeu.\nIl faut la même version d'OpenCiv4 des deux côtés."
					  : "The host has another version of the game.\nBoth of you need the same version of OpenCiv4.";
	}

	// Joins the multiplayer game at an address, from the waiting room (asking for the seat this
	// player had in it before, if any): true with the host's welcome; false when it cannot (why, for the player to read) or the player cancels (no why).
	bool joinFromRoom(const Options& opt, render::MapWindow& window, host::Utility& utility, const std::string& title, const std::string& address,
		int wantedSeat, host::Net::Welcome& welcome, std::string& why)
	{
		const bool french = utility.getCurrentLanguage() == 1;
		WaitingRoom room(opt, window, utility, title);
		host::Net& net = host::Net::get();
		const bool friends = host::TailLink::isName(address) && host::TailLink::present();
		if (friends && !tailscaleReady(&room, french, why))
			return false;
		// (a game it was in before and left, or fell out of: its own seat there, by the key it has for it)
		const uint64_t key = keyTo(address, wantedSeat);
		standBy(friends ? host::TailLink::status().name : std::string());
		const std::string shown = address.substr(0, address.find(','));
		std::atomic<int> stage = 0; // (1 linked, 2 welcomed, -1 failed)
		std::string error;
		std::thread joining([&] {
			try
			{
				// (a host that starts its game again from a save, for a player who came back, says
				// so: it is joined again once it is up)
				for (;;)
				{
					net.join(address, wantedSeat, key);
					stage = 1;
					try
					{
						welcome = net.awaitWelcome();
						break;
					}
					catch (const std::runtime_error& e)
					{
						net.stop();
						if (std::string_view(e.what()).find("rehost") == std::string_view::npos)
							throw;
						stage = 0;
						std::this_thread::sleep_for(std::chrono::seconds(2));
					}
				}
				stage = 2;
			}
			catch (const std::exception& e)
			{
				error = e.what();
				stage = -1;
			}
		});
		bool cancelled = false;
		while (stage >= 0 && stage < 2 && !cancelled)
		{
			if (stage == 0)
				room.set("join", french ? "Connexion à " + shown + "…" : "Reaching " + shown + "…");
			else
				room.set("join", french ? "Connecté. La partie commence dès que tous les joueurs sont là." : "Linked. The game starts once all the players are here.");
			cancelled = !room.frame();
			std::this_thread::sleep_for(std::chrono::milliseconds(16));
		}
		if (cancelled)
			net.cancelJoin();
		joining.join();
		if (stage == 2 && !cancelled)
			return true;
		net.stop();
		if (cancelled)
			return false;
		std::printf("  %s\n", error.c_str());
		if (const std::string no = whyRefused(error, french); !no.empty())
			why = no;
		else if (error.find("closed the link") != std::string::npos)
			why = french ? "Celui qui héberge a fermé sa partie." : "The host closed its game.";
		else
			why = french ? "Impossible de joindre " + address + ".\nVérifie l'adresse, et que l'autre joueur attend bien dans sa partie."
						 : "Cannot reach " + address + ".\nCheck the address, and that the other player is waiting in its game.";
		return false;
	}
	// What a server's lobby gives a game to begin from: options as the command line's, only those of the game itself.
	void setGame(Options& played, const std::vector<std::string>& made)
	{
		static const std::set<std::string> known{ "--map", "--size", "--speed", "--difficulty", "--players", "--seed", "--slot", "--humans", "--away", "--turn-timer", "--vacant", "--seat-name", "--secret",
			"--climate", "--sea", "--era", "--option", "--victories", "--map-option", "--advanced-start-points" };
		std::vector<std::wstring> args{ L"oc4core", L"--civ4", played.civ4Root.wstring() };
		for (const std::string& word : made)
		{
			if (word.starts_with("--") && !known.contains(word))
				throw std::runtime_error("multiplayer: the server asks for " + word);
			// (a map's name is a file's in the game's folder of maps: a name and no path)
			if (args.back() == L"--map" && !host::plainName(word))
				throw std::runtime_error("multiplayer: the server names a map that is no map's name");
			if (word.size() > 4096)
				throw std::runtime_error("multiplayer: the server's game cannot be read");
			args.push_back(wideOf(word));
		}
		std::vector<wchar_t*> argv;
		for (std::wstring& arg : args)
			argv.push_back(arg.data());
		Options o;
		try
		{
			o = parseArgs(int(argv.size()), argv.data());
		}
		catch (const std::exception&) // (a number that is none: std::stoi's own error would end the program)
		{
			throw std::runtime_error("multiplayer: the server's game cannot be read");
		}
		o.humans = std::clamp(o.humans, 0, 18);
		played.game = o.game;
		played.game.multiplayer = true;
		played.game.humans = played.humans = (std::max)(1, o.humans);
		played.patience = o.patience;
		played.vacant = o.vacant;
		played.names = o.names;
		played.secret = o.secret;
		if (o.secret) // (the referee's own: whoever knows the seed and the settings can make the same map)
			played.game.seed = std::random_device{}() | 1;
	}

	void beginFrom(Options& played, const host::Door::Begin& begin)
	{
		setGame(played, begin.made);
		if (!begin.save.empty())
		{
			played.load = multiplayerFile(L"from-server");
			std::ofstream(played.load, std::ios::binary).write(begin.save.data(), std::streamsize(begin.save.size()));
		}
	}

	// A server's game (Options::relay): waits until the lobby has said who hosts it. This player does (`hosts`): `played` is then
	// what the game is begun from, its settings or the save the server has. Another does: joined, as soon as their game is there,
	// or until they are gone and this player is to host after all. False: the player cancelled.
	bool fromLobby(Options& played, WaitingRoom* room, int language, bool& hosts, host::Net::Welcome& welcome)
	{
		const bool french = language == 1;
		// (the watcher's and substitute's words in the game's five languages, in the order of the game's text XML: English, French,
		// German, Italian, Spanish)
		const auto say = [language](const std::array<const char*, 5>& words) { return words[language >= 0 && language < 5 ? language : 0]; };
		host::Door& door = host::Door::relay(played.relay);
		host::Net& net = host::Net::get();
		const auto wait = [&](const std::string& text) {
			if (room)
				room->set("join", text);
			const bool on = !room || room->frame();
			std::this_thread::sleep_for(std::chrono::milliseconds(16));
			return on;
		};
		if (door.standingBy()) // (a substitute referee: sees nothing, and waits until the players choose them. docs/spectator-plan.md)
		{
			for (;;)
			{
				if (const std::string no = door.refused(); !no.empty())
					throw std::runtime_error("multiplayer: refused\n" + no);
				if (door.chosen()) // (the referee now: this page starts again as the referee's, and hosts from the turn's save)
				{
					std::string link = played.relay.substr(0, played.relay.find(' ')); // (as servers.js starts a referee's page: its own link, no key)
					link.replace(link.find("/api/v1/standby/"), 16, "/api/v1/play/");
					std::printf("  multiplayer: chosen as the referee\n");
					g_relaunch = std::vector<std::wstring>{ L"--play", L"--referee", fs::path(link).wstring() };
					return false;
				}
				if (!wait(say({ "You stand by as a substitute referee. The game is not shown. Keep this page open: if the referee is gone, the players may choose you.",
								  "Tu es arbitre rempla\u00e7ant. La partie n'est pas montr\u00e9e. Garde cette page ouverte : si l'arbitre part, les joueurs peuvent te choisir.",
								  "Du stehst als Ersatz-Schiedsrichter bereit. Das Spiel wird nicht gezeigt. Lass diese Seite offen: Ist der Schiedsrichter weg, k\u00f6nnen die Spieler dich w\u00e4hlen.",
								  "Sei in attesa come arbitro sostituto. La partita non viene mostrata. Tieni aperta questa pagina: se l'arbitro se ne va, i giocatori possono sceglierti.",
								  "Est\u00e1s en espera como \u00e1rbitro suplente. La partida no se muestra. Deja esta p\u00e1gina abierta: si el \u00e1rbitro se va, los jugadores pueden elegirte." })))
					return false;
			}
		}
		if (door.watching()) // (docs/spectator-plan.md: no seat and no say, linked only directly to whoever hosts)
		{
			net.setWatcher(true);
			std::atomic<int> stage = 0; // (1 linked, 2 welcomed, -1 not)
			std::string error;
			std::thread joining([&] {
				try
				{
					net.join("lobby", -1, 0);
					stage = 1;
					welcome = net.awaitWelcome();
					stage = 2;
				}
				catch (const std::exception& e)
				{
					error = e.what();
					stage = -1;
				}
			});
			bool cancelled = false;
			while (stage >= 0 && stage < 2 && !cancelled)
				cancelled = !wait(stage == 1 ? say({ "Linked directly. The game is on its way\u2026", "Li\u00e9 directement. La partie arrive\u2026",
												   "Direkt verbunden. Das Spiel ist unterwegs\u2026", "Collegato direttamente. La partita sta arrivando\u2026",
												   "Conectado directamente. La partida est\u00e1 en camino\u2026" })
											 : say({ "Looking for a direct link to the host\u2026", "Recherche d'un lien direct avec l'h\u00f4te\u2026",
												   "Suche nach einer direkten Verbindung zum Host\u2026", "Ricerca di un collegamento diretto con l'host\u2026",
												   "Buscando un enlace directo con el anfitri\u00f3n\u2026" }));
			if (cancelled)
				net.cancelJoin();
			joining.join();
			if (stage == 2 && !cancelled)
			{
				hosts = false;
				played.join = "lobby";
				return true;
			}
			net.stop();
			if (cancelled)
				return false;
			const std::string no = door.refused(); // ("<word> <why>": watch.go)
			const std::string word = no.substr(0, no.find(' '));
			static const std::map<std::string, std::array<const char*, 5>> why{
				{ "off", { "This game can't be watched: whoever made it did not allow it.",
						"Cette partie ne peut pas \u00eatre regard\u00e9e : son auteur ne l'a pas permis.",
						"Diesem Spiel kann man nicht zuschauen: Wer es erstellt hat, hat es nicht erlaubt.",
						"Questa partita non si pu\u00f2 guardare: chi l'ha creata non lo ha permesso.",
						"Esta partida no se puede mirar: quien la cre\u00f3 no lo permiti\u00f3." } },
				{ "hidden", { "A game with a referee can't be watched.",
						"Une partie avec un arbitre ne peut pas \u00eatre regard\u00e9e.",
						"Einem Spiel mit Schiedsrichter kann man nicht zuschauen.",
						"Una partita con un arbitro non si pu\u00f2 guardare.",
						"Una partida con \u00e1rbitro no se puede mirar." } },
				{ "through", { "This game goes through the server, and watching needs a direct link to the host.",
						"Cette partie passe par le serveur, et regarder demande un lien direct avec l'h\u00f4te.",
						"Dieses Spiel l\u00e4uft \u00fcber den Server, und Zuschauen braucht eine direkte Verbindung zum Host.",
						"Questa partita passa dal server, e per guardare serve un collegamento diretto con l'host.",
						"Esta partida pasa por el servidor, y mirar necesita un enlace directo con el anfitri\u00f3n." } },
				{ "host", { "The player who hosts now can't be watched: their link goes through the server, or their version can't. Watching needs a direct link to the host.",
						"Le joueur qui h\u00e9berge ne peut pas \u00eatre regard\u00e9 : son lien passe par le serveur, ou sa version ne le peut pas. Regarder demande un lien direct avec l'h\u00f4te.",
						"Der Spieler, der gerade hostet, kann nicht angeschaut werden: Seine Verbindung l\u00e4uft \u00fcber den Server, oder seine Version kann es nicht. Zuschauen braucht eine direkte Verbindung zum Host.",
						"Il giocatore che ospita ora non pu\u00f2 essere guardato: il suo collegamento passa dal server, o la sua versione non pu\u00f2. Per guardare serve un collegamento diretto con l'host.",
						"No se puede mirar al jugador que aloja ahora: su enlace pasa por el servidor, o su versi\u00f3n no puede. Mirar necesita un enlace directo con el anfitri\u00f3n." } },
				{ "direct", { "No direct link to the host could be made from your network. Watching needs one.",
						"Aucun lien direct avec l'h\u00f4te n'a pu \u00eatre fait depuis ton r\u00e9seau. Regarder en demande un.",
						"Von deinem Netz aus lie\u00df sich keine direkte Verbindung zum Host herstellen. Zuschauen braucht eine.",
						"Dalla tua rete non \u00e8 stato possibile creare un collegamento diretto con l'host. Per guardare ne serve uno.",
						"Desde tu red no se pudo crear un enlace directo con el anfitri\u00f3n. Mirar necesita uno." } },
				{ "full", { "This game has as many watchers as it can take.",
						"Cette partie a autant de spectateurs qu'elle peut en prendre.",
						"Dieses Spiel hat so viele Zuschauer, wie es aufnehmen kann.",
						"Questa partita ha tutti gli spettatori che pu\u00f2 accogliere.",
						"Esta partida tiene todos los espectadores que puede admitir." } },
				{ "nobody", { "Nobody is playing this game now.",
						"Personne ne joue cette partie en ce moment.",
						"Gerade spielt niemand dieses Spiel.",
						"Nessuno sta giocando questa partita ora.",
						"Ahora nadie est\u00e1 jugando esta partida." } },
				{ "away", { "The players have voted you out of watching this game.",
						"Les joueurs ont vot\u00e9 pour que tu ne regardes plus cette partie.",
						"Die Spieler haben abgestimmt, dass du diesem Spiel nicht mehr zuschaust.",
						"I giocatori hanno votato perch\u00e9 tu non guardi pi\u00f9 questa partita.",
						"Los jugadores han votado que ya no mires esta partida." } },
				{ "player", { "You play in this game, so you can't watch it.",
						"Tu joues dans cette partie, tu ne peux donc pas la regarder.",
						"Du spielst in diesem Spiel mit, daher kannst du ihm nicht zuschauen.",
						"Giochi in questa partita, quindi non puoi guardarla.",
						"Juegas en esta partida, as\u00ed que no puedes mirarla." } },
				{ "seated", { "You have had a seat in this game, so you can't watch it.",
						"Tu as eu une place dans cette partie, tu ne peux donc pas la regarder.",
						"Du hattest einen Platz in diesem Spiel, daher kannst du ihm nicht zuschauen.",
						"Hai avuto un posto in questa partita, quindi non puoi guardarla.",
						"Has tenido un puesto en esta partida, as\u00ed que no puedes mirarla." } },
				{ "password", { "Give the game's password in the lobby first.",
						"Donne d'abord le mot de passe de la partie dans le salon.",
						"Gib zuerst in der Lobby das Passwort des Spiels ein.",
						"Inserisci prima nella lobby la password della partita.",
						"Primero escribe en la sala la contrase\u00f1a de la partida." } },
				{ "gone", { "This game is not here any more.",
						"Cette partie n'est plus l\u00e0.",
						"Dieses Spiel gibt es nicht mehr.",
						"Questa partita non c'\u00e8 pi\u00f9.",
						"Esta partida ya no est\u00e1." } },
				{ "updated", { "The game was updated. Load the page again.",
						"La partie a \u00e9t\u00e9 mise \u00e0 jour. Recharge la page.",
						"Das Spiel wurde aktualisiert. Lade die Seite neu.",
						"La partita \u00e8 stata aggiornata. Ricarica la pagina.",
						"La partida se ha actualizado. Vuelve a cargar la p\u00e1gina." } },
			};
			const auto known = why.find(word);
			throw std::runtime_error("multiplayer: refused\n" + (known != why.end() ? std::string(say(known->second)) : no.empty() ? error : no.substr(no.find(' ') + 1)));
		}
		for (;;)
		{
			while (!door.awaitRole(std::chrono::seconds(0)))
			{
				if (const std::string no = door.refused(); !no.empty())
					throw std::runtime_error("multiplayer: " + no);
				// (a server that is away for a moment, being updated as a rule: the link is tried every second, and the player is told to wait)
				const bool slow = door.lobby().seconds >= 4;
				if (!wait(slow ? (french ? "Le serveur ne r\u00e9pond pas encore (il est peut-\u00eatre mis \u00e0 jour). Nouvel essai chaque seconde\u2026"
										 : "The server does not answer yet (it may be being updated). Trying again every second\u2026")
							   : (french ? "Connexion au serveur\u2026" : "Reaching the server\u2026")))
					return false;
			}
			if (door.role().mine())
			{
				beginFrom(played, door.takeBegin().value_or(host::Door::Begin{}));
				if (played.secret)
					throw std::runtime_error("multiplayer: only a referee hosts this game");
				hosts = true;
				return true;
			}
			standBy({});
			std::atomic<int> stage = 0; // (1 linked, 2 welcomed, -1 not)
			std::string error;
			std::thread joining([&] {
				try
				{
					net.join("lobby", door.role().seat, 0);
					stage = 1;
					welcome = net.awaitWelcome();
					stage = 2;
				}
				catch (const std::exception& e)
				{
					error = e.what();
					stage = -1;
				}
			});
			bool cancelled = false;
			while (stage >= 0 && stage < 2 && !cancelled)
				cancelled = !wait(stage == 1 ? (french ? "Connect\u00e9. La partie arrive\u2026" : "Linked. The game is on its way\u2026")
											 : (french ? "Un autre joueur pr\u00e9pare la partie\u2026" : "Another player is getting the game ready\u2026"));
			if (cancelled)
				net.cancelJoin();
			joining.join();
			if (stage == 2 && !cancelled)
			{
				hosts = false;
				played.join = "lobby";
				return true;
			}
			net.stop();
			if (cancelled)
				return false;
			std::printf("  %s\n", error.c_str());
			if (const std::string no = whyRefused(error, french); !no.empty())
				throw std::runtime_error("multiplayer: refused\n" + no);
		}
	}


	// The game font's icons, from the game core's groups: before anything in the window measures a text
	// with one (BUG's scoreboard does as a game loads, for the widths of its columns).
	void giveFontLayout(render::MapWindow& window)
	{
		std::vector<render::ButtonArt::FontGroup> groups;
		for (const auto& [codes, rows] : host::fontSymbolGroups())
			groups.push_back({ codes, rows });
		window.setGameFontLayout(std::move(groups));
	}

	// The map in a window while the AI plays, or rendered into a file.
	void runMapView(Options& opt, const AssetResolver& assets, host::GameSession& session, host::Utility& utility, render::MapWindow* menuWindow = nullptr,
		const host::HostingStep* hosting = nullptr)
	{
		if (host::Starter* starter = host::Starter::get())
			starter->played();
		using Clock = std::chrono::steady_clock;
		const bool offscreen = !opt.screenshot.empty();
		if (offscreen && opt.play && opt.viewSeconds <= 0)
			throw std::runtime_error("--play with --screenshot needs --view-seconds");
		// (the menu's window goes on with the game chosen there)
		std::optional<render::MapWindow> ownWindow;
		render::MapWindow& window = menuWindow ? *menuWindow : ownWindow.emplace(assets, opt.viewWidth, opt.viewHeight, offscreen);
		giveFontLayout(window);
		host::MapCapture capture(assets);
		const auto t0 = Clock::now();
		const render::MapSnapshot& first = capture.capture();
		const double captureMs = std::chrono::duration<double, std::milli>(Clock::now() - t0).count();
		const auto focus = opt.lookX >= 0 ? std::pair{ opt.lookX, opt.lookY } : capture.focus();
		const auto t1 = Clock::now();
		window.setHighDetailTerrain(utility.highDetailTerrain(GC.getInfoTypeForString("GRAPHICOPTION_HIRES_TERRAIN", true))); // (before the map: else built twice)
		window.setMap(first, focus.first, focus.second, true);
		if (focus.first >= 0)
			window.lookAt(focus.first, focus.second, opt.lookDistance);
		std::printf("\nmap view: %dx%d plots of %.0f, %zu unit stacks, %zu cities, %zu models (read %.0f ms, built %.0f ms), looking at %d,%d\n",
			first.width, first.height, first.plotSize, first.units.size(), first.cities.size(), first.models.size(), captureMs,
			std::chrono::duration<double, std::milli>(Clock::now() - t1).count(), focus.first, focus.second);
		window.setStatus(capture.caption());
		if (!opt.play)
			window.pressKeys(opt.viewKeys);
		window.setPlotHelp([&](int x, int y, bool cityBar) { return capture.plotHelp(x, y, cityBar); });
		window.setScreenshotFolder(opt.startDir); // not into the game's folder
		if (opt.helpX >= 0)
			std::printf("plot %d,%d:\n%s\n", opt.helpX, opt.helpY, capture.plotHelp(opt.helpX, opt.helpY, false).c_str());

		if (opt.play)
		{
			// (offscreen: --keys played for --view-seconds, then the last frame saved)
			runPlay(opt, window, capture, session, utility, opt.viewKeys, hosting);
			if (offscreen)
			{
				window.saveScreenshot(opt.screenshot);
				std::printf("  saved %s\n", opt.screenshot.string().c_str());
			}
		}
		else if (offscreen)
		{
			window.saveScreenshot(opt.screenshot);
			std::printf("  saved %s\n", opt.screenshot.string().c_str());
		}
		else
		{
			// The AI plays while Space is on, or up to the next turn after N.
			session.beginAutoPlay(opt.turns > 0 ? opt.turns : 100000);
			window.setRunning(opt.turns > 0);
			auto last = Clock::now(), captured = last;
			const auto start = last;
			int untilTurn = -1;
			long long frames = 0;
			while (window.pump() && (opt.viewSeconds <= 0 || std::chrono::duration<double>(Clock::now() - start).count() < opt.viewSeconds))
			{
				++frames;
				if (window.takeTurnRequest())
					untilTurn = GC.getGame().getGameTurn() + 1;
				bool changed = false;
				if ((window.running() || untilTurn >= 0) && !session.autoPlayDone())
				{
					const auto budget = Clock::now() + std::chrono::milliseconds(25);
					do
						if (session.stepAutoPlay() && untilTurn >= 0 && GC.getGame().getGameTurn() >= untilTurn)
						{
							untilTurn = -1;
							changed = true;
							break;
						}
					while (Clock::now() < budget && !session.autoPlayDone());
					// Units move during a turn: show them every now and then.
					changed = changed || Clock::now() - captured > std::chrono::milliseconds(200) || session.autoPlayDone();
				}
				const auto now = Clock::now();
				if (changed)
				{
					window.setMap(capture.capture());
					window.setStatus(capture.caption());
					captured = now;
				}
				window.frame(std::min(std::chrono::duration<float>(now - last).count(), 0.1f));
				last = now;
			}
			session.endAutoPlay();
			const double seconds = std::chrono::duration<double>(Clock::now() - start).count();
			std::printf("  map view: %lld frames in %.1fs (%.0f per second)\n", frames, seconds, double(frames) / std::max(seconds, 0.001));
		}
		for (const auto& problem : window.problems())
			std::printf("  map view: %s\n", problem.c_str());
	}
}

int wmain(int argc, wchar_t** argv)
{
	host::answerInstaller(argc, argv);
	std::setvbuf(stdout, nullptr, _IONBF, 0); // keep progress visible if the DLL crashes
	host::installCrashHandler();
	try
	{
		const Options opt = [&] {
			Options o = parseArgs(argc, argv);
			if (o.where || o.update || o.updateCheck)
				return o;
			// Started as a game is (no options) by a program that has only played mods: the last of them
			// (its game core reads no other).
			if (argc <= 1)
			{
				std::error_code ec;
				std::optional<KnownMod> last;
				bool unmodded = false;
				for (const KnownMod& m : readKnownMods())
					if (fs::equivalent(m.exe, thisProgram(), ec))
					{
						last = m;
						unmodded |= m.mod.empty();
					}
				if (last && !unmodded)
				{
					o.mod = last->mod;
					o.kept.insert(o.kept.end(), { L"--mod", last->mod.wstring() });
				}
			}
			// --mod <name>: the folder of that name in openciv4's Mods folder, else the game's.
			if (o.mod && o.mod->is_relative() && !o.mod->has_parent_path() && !o.mod->empty())
			{
				std::error_code ec;
				for (const fs::path& root : { installedModsFolder(), o.civ4Root / "Beyond the Sword" / "Mods" })
					if (fs::is_directory(root / *o.mod / "Assets", ec))
					{
						o.mod = fs::absolute(root / *o.mod);
						break;
					}
			}
			return o;
		}();
		if (opt.updateCheck)
			return host::updateCheck();
		if (opt.update)
			return host::updateNow(opt.updateFor);
		if (opt.where)
		{
			std::printf("civ4\t%s\npython\t%s\ndocuments\t%s\n", utf8Path(opt.civ4Root).c_str(), utf8Path(opt.pythonHome).c_str(), utf8Path(documentsFolder()).c_str());
			std::printf("release\t%s\n", host::installedVersion().c_str());
			printListedMods();
			return 0;
		}
		const fs::path btsDir = opt.civ4Root / "Beyond the Sword", exePath = btsDir / "Civ4BeyondSword.exe";

		// A mod is "Mods\Name" in the Beyond the Sword folder or, not installed, any folder by
		// its full path. Saves record "Mods\Name\" either way; the DLL gets the folder as the
		// original engine names it ("Mods\Name\", relative), or its full path.
		std::optional<fs::path> modDir;
		std::string modFolder, dllModFolder;
		if (opt.mod)
		{
			modDir = (btsDir / *opt.mod).lexically_normal().make_preferred(); // a full path replaces btsDir
			if (!modDir->has_filename())
				modDir = modDir->parent_path();
			const bool installed = opt.mod->is_relative();
			modFolder = installed ? opt.mod->lexically_normal().make_preferred().string() : "Mods\\" + modDir->filename().string();
			std::replace(modFolder.begin(), modFolder.end(), '/', '\\'); // original saves use Windows separators
			if (!modFolder.ends_with('\\'))
				modFolder += '\\';
			dllModFolder = installed ? modFolder : modDir->string() + '\\';
			// (without it a mod's game core reads the game's own XML, not its mod's, and fails)
			if (std::error_code ec; !fs::is_directory(*modDir / "Assets", ec))
				throw std::runtime_error("the mod is not there: " + modDir->string() + " (no Assets folder); pass --mod <its folder or its name>");
			if (mods::needs64BitCore(*modDir, modCoreFile()))
				std::printf("[oc4core] %s has only the original's 32-bit game core (Assets/CvGameCoreDLL.dll), no %s: it plays on the game's own core and may not work\n",
					utf8Path(modDir->filename()).c_str(), modCoreFile().c_str());
		}
#ifndef _WIN32
		// A mod's own game core, as on Windows in its Assets folder (lib<core>.dylib / .so): the
		// engine is linked to the game core, so it starts again with the mod's Assets first in the
		// library path. OC4_MOD_CORE says which mod's core this run has, and a run without one
		// (another mod, or none) takes it out again.
		{
#ifdef __APPLE__
			const char* pathVar = "DYLD_LIBRARY_PATH";
			const std::string coreFile = std::string("lib") + OC4_GAME_CORE_NAME_STR + ".dylib";
#else
			const char* pathVar = "LD_LIBRARY_PATH";
			const std::string coreFile = std::string("lib") + OC4_GAME_CORE_NAME_STR + ".so";
#endif
			std::error_code ec;
			const std::string want = modDir && fs::is_regular_file(*modDir / "Assets" / coreFile, ec) ? fs::absolute(*modDir / "Assets").string() : "";
			const char* hadEnv = std::getenv("OC4_MOD_CORE");
			const std::string had = hadEnv ? hadEnv : "";
			if (want != had)
			{
				const char* pathEnv = std::getenv(pathVar);
				std::string path = pathEnv ? pathEnv : "";
				if (!had.empty() && path.starts_with(had))
					path.erase(0, std::min(path.size(), had.size() + 1)); // (and its ':')
				if (!want.empty())
					path = path.empty() ? want : want + ":" + path;
				if (path.empty())
					unsetenv(pathVar);
				else
					setenv(pathVar, path.c_str(), 1);
				if (want.empty())
					unsetenv("OC4_MOD_CORE");
				else
					setenv("OC4_MOD_CORE", want.c_str(), 1);
				std::vector<std::string> args{ thisProgram().string() };
				for (int i = 1; i < argc; ++i)
					args.push_back(fs::path(argv[i]).string());
				std::vector<char*> cargs;
				for (std::string& a : args)
					cargs.push_back(a.data());
				cargs.push_back(nullptr);
				std::printf("[oc4core] %s: starting again with %s\n", want.empty() ? "no mod core" : "the mod's game core", want.empty() ? "the game's core" : want.c_str());
				execv(cargs[0], cargs.data());
				std::fprintf(stderr, "[oc4core] cannot start again with the mod's game core: running the game's\n");
			}
		}
#endif
		// (what the menu and the waiting room are titled: the mod played, or the game)
		const std::string gameTitle = modDir ? utf8Path(modDir->filename()) : "Civilization IV: Beyond the Sword";
		// A save of another mod (or of none) played here before: the program of that mod loads it.
		const auto otherMod = [&](const fs::path& save) -> std::optional<KnownMod> {
			const std::string folder = host::SaveFile::read(save).modFolder;
			if (_stricmp(folder.c_str(), modFolder.c_str()) == 0)
				return std::nullopt;
			// (as the menu lists them: openciv4's Mods folder first, then the game's, then those played here)
			for (const KnownMod& m : availableMods(btsDir))
				if (_stricmp(m.folder.c_str(), folder.c_str()) == 0)
					return m;
			return std::nullopt;
		};
		const auto loadElsewhere = [&](const fs::path& save, int hostPort, int humans, bool tailscale, host::Net::Patience patience) {
			const auto mod = otherMod(save);
			if (!mod)
				return false;
			std::vector<std::wstring> then{ L"--play", L"--load", save.wstring() };
			if (hostPort > 0)
				then.insert(then.end(), { L"--host", std::to_wstring(hostPort), L"--humans", std::to_wstring(humans), L"--free-port", L"--away",
					std::to_wstring(patience.minutes), std::to_wstring(patience.percent), L"--turn-timer", std::to_wstring(patience.timer) });
			if (hostPort > 0 && tailscale)
				then.push_back(L"--tailscale");
			if (!startAgain(opt, *mod, then))
				throw std::runtime_error("This save needs a mod that you did not allow.");
			return true;
		};
		// Why a save cannot be played here; empty when it can (or another mod's program plays it). Told as "\t<why>\t<the file>[\t<its mod>]",
		// which the menu says in the player's language (oc4menu.py's _said); saidInEnglish for the log and for a program without the menu.
		const auto cannotLoad = [&](const fs::path& save) -> std::string {
			const std::string name = utf8Path(save.filename());
			std::error_code ec;
			if (!fs::is_regular_file(save, ec))
				return "\tmissing\t" + name;
			try
			{
				const std::string folder = host::SaveFile::read(save).modFolder;
				if (_stricmp(folder.c_str(), modFolder.c_str()) != 0 && !otherMod(save))
					return "\tmod\t" + name + "\t" + folder;
			}
			catch (const std::exception& e)
			{
				// (another version: a number as the game's own are, 302 now; anything else at the start is no save of the game)
				const std::string said = e.what(), version = "unsupported save version ";
				const long number = said.starts_with(version) ? std::strtol(said.c_str() + version.size(), nullptr, 10) : 0;
				return (number > 0 && number < 10000 ? "\tversion\t" : "\tdamaged\t") + name;
			}
			return {};
		};
		// A save asked for at the start that cannot be played: the menu's Load page, saying why, as for one chosen there.
		std::string unplayable;
		if (!opt.load.empty() && opt.join.empty())
		{
			unplayable = cannotLoad(opt.load);
			if (!unplayable.empty() && (opt.serve || opt.turns > 0 || !opt.view)) // (no menu to go back to)
				throw std::runtime_error(saidInEnglish(unplayable));
			if (unplayable.empty() && loadElsewhere(opt.load, opt.hostPort, opt.humans, opt.tailscale, opt.patience))
				return 0;
		}
		AssetResolver laidOut = AssetResolver::forInstall(opt.civ4Root, modDir ? std::optional(*modDir / "Assets") : std::nullopt);
		// (an art pack over all of it, all its parts off until the options turn them on)
		if (!opt.art.empty())
			laidOut.addArtPack(opt.art, host::blueMarbleParts());
		const AssetResolver assets = std::move(laidOut);

		// The original engine's surroundings: it runs in the Beyond the Sword folder, where
		// mods (BUG's paths, AND2's XML) look for their files, and the game core is in the
		// Assets folder of its mod.
		if (!SetCurrentDirectoryW(btsDir.wstring().c_str()))
			throw std::runtime_error("cannot enter " + btsDir.string());
		std::shared_future<mods::ModMark> modFiles; // (for multiplayer: what is played, though it be replaced later)
		if (modDir)
			modFiles = std::async(std::launch::async, [folder = *modDir] { return mods::markMod(folder, modCoreFile()); }).share();
		const fs::path gameCore = host::loadGameCore(modDir ? std::optional(*modDir / "Assets") : std::nullopt);
		host::setGameCoreModulePaths(exePath, modDir.value_or(btsDir) / "Assets" / "CvGameCoreDLL.dll");

		host::Xml xml(assets);
		host::PythonHost python(assets);
		python.setExecutable(exePath);
		host::Utility utility(assets, python, xml, opt.logDir);
		// (replays beside the saves, in the original's folder: one Hall of Fame for both games)
		utility.engine().replays = documentsFolder() / L"My Games" / L"Beyond the Sword" / L"Replays";
		utility.setModFolder(dllModFolder);
		// Before utility goes: the game core frees memory through its interface until it unloads.
		const struct KeepGameCoreMemory
		{
			~KeepGameCoreMemory() { GC.setDLLIFace(&host::engineMemoryAfterShutdown()); }
		} keepGameCoreMemory;

		const auto t0 = std::chrono::steady_clock::now();
		std::printf("oc4core: x64 host, %zu asset layers, game core %s\n", assets.layerCount(), gameCore.string().c_str());

		std::vector<fs::path> mapDirs;
		if (modDir)
			mapDirs.push_back(*modDir / "PublicMaps");
		for (const char* layer : { "Beyond the Sword/PublicMaps", "Warlords/PublicMaps", "PublicMaps" })
			mapDirs.push_back(opt.civ4Root / layer);
		for (const fs::path& dir : mapDirs)
			python.addMapScriptDir(dir);
		// First, as the original engine does: mods build their globals here (AND2's
		// setDLLIFace constructs them) and route the DLL's allocations through the engine.
		GC.setDLLIFace(&utility);
		stage("Python 2.7 + DLLPublishToPython", [&] {
			python.start(opt.pythonHome);
			host::registerEngineClasses(utility);
			// A mod outside the game's Mods folder: BUG looks for its folder (configs, INI files)
			// under Mods by name, as the replay gives no name this early; its CvModFolder module
			// gives it the mod's own folder instead (os.path.join keeps an absolute path).
			if (modDir && opt.mod->is_absolute())
			{
				std::string path;
				for (const char c : modDir->string())
					path += c == '\\' ? std::string("\\\\") : c == '\'' ? std::string("\\'") : std::string(1, c);
				python.run("import imp, sys\nm = imp.new_module('CvModFolder')\nm.modFolder = '" + path + "'\nsys.modules['CvModFolder'] = m\ndel m\n");
			}
			python.callFunction("CvAppInterface", "init", nullptr); // script output to the engine's logs
			return true;
		});
		std::printf("  (%zu game scripts indexed)\n", python.scriptCount());

		oc4_step("rules");
		stage("CvGlobals::init", [&] {
			GC.init();
			ARTFILEMGR.Init(); // allocates the tag -> art info maps
			return true;
		});

		CvXMLLoadUtility loader;
		// The options first, as the original engine asks for them before anything else (its
		// options screen is there from the start): AND2's modular loading reads its module list
		// (MLF) there, and every load after it, the global defines too, takes the modules' files.
		stage("LoadPlayerOptions", [&] { return loader.LoadPlayerOptions(); });
		stage("LoadGraphicOptions", [&] { return loader.LoadGraphicOptions(); });
		stage("SetGlobalDefines", [&] { return loader.SetGlobalDefines(); });
		stage("SetGlobalTypes", [&] { return loader.SetGlobalTypes(); });
		stage("LoadBasicInfos", [&] { return loader.LoadBasicInfos(); });
		stage("LoadGlobalText", [&] { return loader.LoadGlobalText(); });
		stage("SetGlobalArtDefines", [&] {
			if (!loader.SetGlobalArtDefines())
				return false;
			ARTFILEMGR.buildArtFileInfoMaps(); // infos below resolve their art by tag
			return true;
		});
		stage("LoadPreMenuGlobals", [&] { return loader.LoadPreMenuGlobals(); });
		stage("SetPostGlobalsGlobalDefines", [&] { return loader.SetPostGlobalsGlobalDefines(); });
		stage("SetupGlobalLandscapeInfo", [&] { return loader.SetupGlobalLandscapeInfo(); });
		// The original engine resets the staging room between the menus: AND2 removes the
		// placeholder religions and corporations it adds for the game font there (cleanTGA),
		// before LoadPostMenuGlobals sums up the infos.
		GC.getInitCore().init(NO_GAMEMODE);
		stage("LoadPostMenuGlobals", [&] { return loader.LoadPostMenuGlobals(); });
		host::assignGameFont(); // as the original engine does when it loads the game font

		const double seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
		if (xml.filesLoaded() > 0)
			std::printf("\nloaded %zu XML files and %zu text entries in %.2fs\n", xml.filesLoaded(), utility.text().size(), seconds);
		else // the game core parses its XML itself (AND2's rapidxml)
			std::printf("\nloaded the XML (the game core's own parser) and %zu text entries in %.2fs\n", utility.text().size(), seconds);

		// The host only uses what the DLL exports (like the original engine), so
		// inspect the loaded data through the Python API the DLL published.
		std::printf("\nthrough CvPythonExtensions:\n");
		python.run(
			"import sys, CvPythonExtensions as cpe\n"
			"out = sys.__stdout__ # print itself goes to PythonDbg.log\n"
			"gc = cpe.CyGlobalContext()\n"
			"print >>out, '  units %d, buildings %d, techs %d, civilizations %d, leaders %d, promotions %d, terrains %d, events %d' % (\n"
			"    gc.getNumUnitInfos(), gc.getNumBuildingInfos(), gc.getNumTechInfos(), gc.getNumCivilizationInfos(),\n"
			"    gc.getNumLeaderHeadInfos(), gc.getNumPromotionInfos(), gc.getNumTerrainInfos(), gc.getNumEventInfos())\n"
			"u = gc.getUnitInfo(gc.getInfoTypeForString('UNIT_WARRIOR'))\n"
			"print >>out, '  UNIT_WARRIOR: %s, \"%s\", strength %d, cost %d' % (u.getType(), u.getDescription().encode('utf-8'), u.getCombat(), u.getProductionCost())\n"
			"t = gc.getTechInfo(gc.getInfoTypeForString('TECH_BRONZE_WORKING'))\n"
			"print >>out, '  TECH_BRONZE_WORKING: \"%s\", cost %d, era %s' % (t.getDescription().encode('utf-8'), t.getResearchCost(), gc.getEraInfo(t.getEra()).getType())\n"
			"print >>out, '  enums: %s = %d, %r' % (cpe.UnitAITypes.UNITAI_ATTACK, cpe.UnitAITypes.UNITAI_ATTACK, cpe.DomainTypes.DOMAIN_SEA)\n"
			"c = gc.getCivilizationInfo(gc.getInfoTypeForString('CIVILIZATION_AMERICA'))\n"
			"print >>out, '  audio script ids: America select %d, action %d' % (c.getSelectionSoundScriptId(), c.getActionSoundScriptId())\n"
			"print >>out, '  define MAX_CIV_PLAYERS = %d, START_YEAR = %d' % (gc.getMAX_CIV_PLAYERS(), gc.getDefineINT('START_YEAR'))\n");

		if (!opt.probeSave.empty())
		{
			host::GameSession session(utility, python);
			session.initEngine();
			session.probeSave(opt.probeSave);
		}

		if (opt.serverLists)
			host::printServerLists(mapDirs);

		if (opt.serve || opt.turns > 0 || !opt.load.empty() || opt.view || opt.menu || !opt.save.empty())
		{
			host::GameSession session(utility, python);
			session.setModFolder(modFolder);
			host::Net::get().setIdentity(OC4_RULES_MARK, modFolder, modFiles);
			g_playedMod = modFolder;
			host::Net::get().setPieceWords(host::GameSession::statePieceName, host::GameSession::placeOf);
			host::Net::get().setReportFolder(multiplayerFolder());
			host::Net::get().setKnownSeats(playedBefore().seats());
			session.setModGameCore(modDir && gameCore.parent_path() == *modDir / "Assets");
			if (opt.randLog)
				GC.getLogging() = GC.getRandLogging() = true;
			stage("engine init (pathfinders, Init event)", [&] {
				session.initEngine();
				return true;
			});
			// The menu first: what it chooses is played as with --play, in its window. A game left
			// for the main menu or another save goes on in the same window, as the original's.
			Options played = opt;
			std::optional<render::MapWindow> menuWindow;
			const auto openWindow = [&] { giveFontLayout(menuWindow.emplace(assets, opt.viewWidth, opt.viewHeight, !opt.screenshot.empty())); };
			std::string message = unplayable; // (a save that cannot be played here: the menu again, saying why)
			if (!unplayable.empty())
			{
				std::printf("\nmenu: %s\n", saidInEnglish(unplayable).c_str());
				played.load.clear();
				played.menu = true;
				played.menuPage = "load";
			}
			if (played.menu)
				host::checkForUpdateLater(); // (the menu's notice of a newer release, asked in the background)
			for (bool first = true;; first = false)
			{
				host::Net::Welcome joined; // (a multiplayer game joined: the host's welcome)
				bool haveJoined = false;
				if (played.menu)
				{
					if (!menuWindow)
						openWindow();
					std::vector<std::string> maps;
					std::set<std::string> seen;
					for (const fs::path& dir : mapDirs)
					{
						std::error_code ec;
						for (const auto& e : fs::directory_iterator(dir, ec))
							if (e.is_regular_file() && lowerAscii(utf8Path(e.path().extension())) == ".py" && seen.insert(lowerAscii(utf8Path(e.path().stem()))).second)
								maps.push_back(utf8Path(e.path().stem()));
							else if (e.is_regular_file() && gDLL->isDescFileName(utf8Path(e.path().filename()).c_str())) // (scenarios, with their path, by which the menu knows them)
								maps.push_back(utf8Path(e.path()));
					}
					// (the other mods' scenarios too, as the original lists them: "Mods\Name\<TAB>path")
					for (const KnownMod& m : availableMods(btsDir))
						if (!m.mod.empty() && m.folder != modFolder)
						{
							std::error_code ec;
							for (const auto& e : fs::directory_iterator((m.mod.is_absolute() ? m.mod : btsDir / m.mod) / "PublicMaps", ec))
								if (e.is_regular_file() && gDLL->isDescFileName(utf8Path(e.path().filename()).c_str()))
									maps.push_back(m.folder + '\t' + utf8Path(e.path()));
						}
					const std::string& title = gameTitle;
					rememberMod({ modFolder, opt.mod.value_or(fs::path()), thisProgram() });
					std::vector<std::string> otherMods = modLines(btsDir, modFolder);
					Options menuOpt = played;
					std::string autoJoin = first ? opt.menuJoin : std::string();
					int wantedSeat = opt.seat;
					for (;;)
					{
						// (a game to join at once: one this player was in, started again by its host)
						std::optional<host::MenuChoice> choice;
						if (!autoJoin.empty())
						{
							choice.emplace();
							choice->kind = host::MenuChoice::Kind::Join;
							choice->join = std::exchange(autoJoin, {});
						}
						else
						{
							wantedSeat = -1;
							choice = runMenu(menuOpt, *menuWindow, utility, title, maps, otherMods, played.viewKeys, message);
						}
						if (!choice || choice->kind == host::MenuChoice::Kind::Exit)
						{
							std::printf("\nmenu: %s\n", choice ? "exit" : "closed");
#ifdef __EMSCRIPTEN__
							EM_ASM({ Module['oc4Ended']?.(""); }); // (to the page's greeting)
#endif
							return 0;
						}
#ifdef __EMSCRIPTEN__
						if (choice->kind == host::MenuChoice::Kind::Relay)
						{
							played.relay = choice->join;
							played.view = played.play = true;
							played.turns = 0;
							break;
						}
#endif
						played.view = played.play = true;
						played.turns = 0;
						// (multiplayer: hosting it on the usual port, or joining one)
						played.hostPort = choice->host > 0 ? 2056 : 0;
						played.freePort = true;
						played.tailscale = choice->host > 0 && choice->tailscale;
						played.humans = std::max(2, choice->host);
						if (choice->host > 0)
							played.patience = { choice->awayMinutes, choice->awayVotes, choice->turnTimer };
						if (choice->kind == host::MenuChoice::Kind::Join)
						{
							// (back to a game that was played with another mod: with that one)
							if (const auto last = playedBefore().last(); last && last->address == choice->join && _stricmp(last->mod.c_str(), modFolder.c_str()) != 0)
							{
								std::optional<KnownMod> wanted;
								for (const KnownMod& m : availableMods(btsDir))
									if (_stricmp(m.folder.c_str(), last->mod.c_str()) == 0)
										wanted = m;
								if (last->mod.empty())
									wanted = KnownMod{ {}, {}, thisProgram() };
								if (wanted && startAgain(opt, *wanted, { L"--menu-join", fs::path(choice->join).wstring() }))
									return 0;
							}
							// (from the waiting room; a host that cannot be reached, or a join the player
							// cancels: the menu's multiplayer page again, saying why)
							std::printf("\nmultiplayer: joining %s\n", choice->join.c_str());
							message.clear();
							if (joinFromRoom(opt, *menuWindow, utility, title, choice->join, wantedSeat, joined, message))
							{
								played.join = choice->join;
								haveJoined = true;
								break;
							}
							menuOpt.menuPage = "multi";
							continue;
						}
						if (choice->kind == host::MenuChoice::Kind::NewGame)
						{
							// (what the command line chose and the menu does not: as chosen there)
							const host::NewGameSettings asked = played.game;
							played.game = choice->game;
							if (played.game.players == 0)
								played.game.players = asked.players;
							if (played.game.options.empty())
								played.game.options = asked.options;
							if (played.game.victories.empty())
								played.game.victories = asked.victories;
							if (played.game.mapOptions.empty() && played.game.mapScript == asked.mapScript)
								played.game.mapOptions = asked.mapOptions;
							if (played.game.slots.empty())
								played.game.slots = asked.slots;
							if (played.game.advancedStartPoints < 0)
								played.game.advancedStartPoints = asked.advancedStartPoints;
							// (settings the game cannot start from: the menu again, saying why)
							try
							{
								session.checkNewGame(played.game);
								// (add-ons are read as a program starts: another one begins the game)
								if (!choice->addOns.empty() && choice->host == 0)
								{
									std::vector<std::wstring> args = opt.kept;
									args.push_back(L"--play");
									for (const std::string& a : host::setup::arguments(played.game))
										args.push_back(fs::path(a).wstring());
									for (const std::string& a : choice->addOns)
										args.insert(args.end(), { L"--add-on", fs::path(a).wstring() });
									if (startAgain(opt.startDir, thisProgram(), args))
										return 0;
								}
								break;
							}
							catch (const std::exception& e)
							{
								message = e.what();
								menuOpt.menuPage = choice->game.slots.empty() ? "new" : "custom";
								std::printf("\nmenu: %s\n", message.c_str());
								continue;
							}
						}
						if (choice->kind == host::MenuChoice::Kind::Mod)
						{
							KnownMod wanted{ {}, {}, thisProgram() };
							for (const KnownMod& m : availableMods(btsDir))
								if (m.folder == choice->mod)
									wanted = m;
#ifdef __EMSCRIPTEN__
							// (start.js: the menu's from now on, however it is come back to)
							EM_ASM({ localStorage.setItem('oc4Mod', UTF8ToString($0)); }, wanted.mod.filename().string().c_str());
#endif
							std::vector<std::wstring> then{ L"--menu" };
							if (!choice->menuPage.empty())
								then.insert(then.end(), { L"--menu-page", fs::path(choice->menuPage).wstring() });
							if (startAgain(opt, wanted, then))
								return 0;
							message = "The mod was not loaded: you did not allow it.";
							menuOpt.menuPage = choice->menuPage.empty() ? "mods" : "scenarios";
							played.view = played.play = false;
							continue;
						}
						try
						{
							if (const std::string why = cannotLoad(choice->save); !why.empty())
								throw std::runtime_error(why);
							if (loadElsewhere(choice->save, played.hostPort, played.humans, played.tailscale, played.patience))
								return 0;
							session.checkSave(choice->save);
#ifdef __EMSCRIPTEN__
							// (with the add-ons that only show something: the menu has none)
							if (choice->host == 0 && otherAddOns("--load"))
							{
								std::vector<std::wstring> args = opt.kept;
								args.insert(args.end(), { L"--play", L"--load", choice->save.wstring() });
								startAgain(opt.startDir, thisProgram(), args);
								return 0;
							}
#endif
							played.load = choice->save;
							break;
						}
						catch (const std::exception& e)
						{
							message = e.what();
							menuOpt.menuPage = "load";
							std::printf("\nmenu: %s\n", saidInEnglish(message).c_str());
						}
					}
				}
				// A server's game: who hosts it, the lobby says; the first who comes, and they get what to begin it from.
				bool relayHost = false;
				if (g_relay = played.relay; !played.relay.empty())
				{
					if (!menuWindow && played.view)
						openWindow();
					std::optional<WaitingRoom> room;
					if (menuWindow)
						room.emplace(opt, *menuWindow, utility, gameTitle);
					std::string why;
					bool on = false;
					try
					{
						on = fromLobby(played, room ? &*room : nullptr, utility.getCurrentLanguage(), relayHost, joined);
					}
					catch (const std::exception& e)
					{
						if (!played.view)
							throw;
						why = e.what();
					}
					if (!on)
					{
						std::printf("  multiplayer: %s\n", why.empty() ? "the player left before the game began" : why.c_str());
#ifdef __EMSCRIPTEN__
						EM_ASM({ sessionStorage.setItem('oc4-trouble', UTF8ToString($0)); }, why.c_str()); // (servers.js says it)
#endif
						if (!g_relaunch) // (else a substitute referee who is the referee now: fromLobby)
							g_relaunch = std::vector<std::wstring>{ L"--menu", L"--menu-page", L"multi" };
						break;
					}
					haveJoined = !relayHost;
				}
				if (!played.referee.empty())
				{
					host::Door& door = host::Door::relay(played.referee);
					while (!door.awaitRole(std::chrono::seconds(0)) || !door.role().mine())
					{
						if (const std::string no = door.refused(); !no.empty())
							throw std::runtime_error("referee: " + no);
						host::rest(100);
					}
					host::Door::Begin begin = door.takeBegin().value_or(host::Door::Begin{});
					beginFrom(played, begin);
				}
				// Joining a multiplayer game: the host's save, loaded as any other.
				if (!played.join.empty())
				{
					if (!haveJoined)
					{
						std::printf("\nmultiplayer: joining %s\n", played.join.c_str());
						// (the host may be starting the game again from a save, for a player who came
						// back: it says so, and is joined again once it is up)
						for (;;)
						{
							if (std::string why; host::TailLink::isName(played.join) && host::TailLink::present() && !tailscaleReady(nullptr, false, why))
								throw std::runtime_error("multiplayer: " + why);
							const uint64_t key = keyTo(played.join, played.seat);
							standBy(host::TailLink::isName(played.join) && host::TailLink::present() ? host::TailLink::status().name : std::string());
							host::Net::get().join(played.join, played.seat, key);
							try
							{
								joined = host::Net::get().awaitWelcome();
								break;
							}
							catch (const std::runtime_error& e)
							{
								host::Net::get().stop();
								if (const std::string no = whyRefused(e.what(), false); !no.empty())
									throw std::runtime_error("multiplayer: refused\n" + no);
								if (std::string_view(e.what()).find("rehost") == std::string_view::npos)
									throw;
								std::this_thread::sleep_for(std::chrono::seconds(2));
							}
						}
					}
					const fs::path file = multiplayerFile(L"joined");
					std::ofstream(file, std::ios::binary).write(reinterpret_cast<const char*>(joined.save.data()), std::streamsize(joined.save.size()));
					std::printf("  multiplayer: seat %d, %zu humans, the game %zu bytes\n", joined.seat, joined.humans.size(), joined.save.size());
					played.load = file;
				}
				oc4_step("world");
				if (!played.load.empty())
				{
					std::printf("\nload: %s\n", utf8Path(played.load.filename()).c_str());
					stage("load game", [&] {
						session.loadGame(played.load, !played.join.empty());
						if (!played.join.empty())
							forgetMultiplayerFile(played.load);
						return true;
					});
				}
				else
				{
					std::printf("\nnew game: %s, %s, seed %u%s%s\n", played.game.mapScript.c_str(), played.game.worldSize.c_str(), played.game.seed,
						played.game.leader.empty() ? "" : ", ", played.game.leader.c_str());
					stage("start new game", [&] {
						session.startNewGame(played.game);
						return true;
					});
				}
				if (!played.execFirst.empty())
				{
					if (opt.lookX >= 0) // (the camera's plot before the first frame: where it will look)
					{
						utility.gameInterface().cameraPlotX = opt.lookX;
						utility.gameInterface().cameraPlotY = opt.lookY;
					}
					const auto bytes = readWholeFile(played.execFirst);
					python.run(std::string(reinterpret_cast<const char*>(bytes.data()), bytes.size()));
				}
				if (const char* spike = host::forTests("OC4_SPIKE_VIEW")) // (docs/referee-plan.md: <player>:<file>, the game as this player may know it)
				{
					const std::string what = spike;
					const size_t colon = what.find(':');
					session.writeView(std::stoi(what.substr(0, colon)), what.substr(colon + 1));
					return 0;
				}
				// Hosting a multiplayer game: a new one is saved and started again from its save (all
				// the players then begin from the same file); a loaded one waits for the others, gives
				// them their seats and the file, and the frames begin.
				if (played.serve)
				{
					host::ServerSettings server{ .port = played.hostPort, .humans = played.humans, .secret = played.secret, .patience = played.patience, .vacant = played.vacant, .save = played.serveSave };
					if (gameCore.parent_path() == modDir.value_or("") / "Assets")
						server.options = sharedOptions(python);
					for (const auto& [seat, name] : played.names)
						GC.getInitCore().setLeaderName(static_cast<PlayerTypes>(seat), CvWString(wideOf(name).c_str()));
					// (--play: the referee's page or window shows the game too)
					bool left = false;
					const auto watched = [&](const host::HostingStep& step) {
						if (!menuWindow)
							openWindow();
						int as = 0;
						while (as + 1 < GC.getMAX_CIV_PLAYERS() && !CvPlayerAI::getPlayerNonInl(static_cast<PlayerTypes>(as)).isAlive())
							++as;
						utility.beginRefereeing(static_cast<PlayerTypes>(as));
						// (development: OC4_CHECK_LOOK=1: watching has left the game as it was; OC4_LOOK_SCRIPT=<file.py> tries to change it now and then)
						const char* const script = host::forTests("OC4_LOOK_SCRIPT");
						const char* const wanted = std::getenv("OC4_CHECK_LOOK");
						const bool check = wanted && *wanted;
						std::vector<std::byte> before;
						size_t looked = 0, wrong = 0;
						auto went = host::Hosting::On;
						// (a leader's mind about close borders is worked out when first asked for, by the game or by anybody's screen, and kept, in the
						// save too: CvPlayerAI::AI_getCloseBordersAttitude, MAX_INT until then. That is no change of the game)
						const auto sameGame = [](const std::vector<std::byte>& a, const std::vector<std::byte>& b) {
							const auto unasked = [&](size_t i) { int v = 0; return i + 4 <= a.size() && (std::memcpy(&v, a.data() + i, 4), v == MAX_INT); };
							bool same = a.size() == b.size();
							for (size_t i = 0; same && i < a.size(); ++i)
								if (a[i] != b[i])
								{
									size_t from = i < 3 ? 0 : i - 3;
									while (from <= i && !unasked(from))
										++from;
									same = from <= i;
									i = from + 3;
								}
							return same;
						};
						const host::HostingStep hosted = [&] {
							if (script && *script && check && looked % 60 == 20)
							{
								const auto bytes = readWholeFile(script);
								session.python().run(std::string(reinterpret_cast<const char*>(bytes.data()), bytes.size()));
							}
							const host::PythonHost::EventsAs events(GC.getGame().getActivePlayer()); // (the civilization shown: the scripts' active player)
							const host::Utility::Hosts now(utility);
							if (check && (GC.getGame().isDebugMode() || GC.getGame().getActivePlayer() != NO_PLAYER))
								std::printf("ERROR: the referee's view is still on while the game goes on\n");
							if (check && !before.empty() && ++looked)
								if (auto after = session.stateToCompare(); !sameGame(before, after))
								{
									std::printf("ERROR: watching changed the game (%zu)\n", ++wrong);
									for (const auto& [name, bytes] : { std::pair{ ".before", &before }, std::pair{ ".after", &after } })
										std::ofstream(played.screenshot.string() + name, std::ios::binary).write(reinterpret_cast<const char*>(bytes->data()), std::streamsize(bytes->size()));
								}
							went = step();
							if (check)
								before = session.stateToCompare();
							return went;
						};
						runMapView(played, assets, session, utility, &*menuWindow, &hosted);
						utility.endRefereeing();
						left = went != host::Hosting::Over;
						if (check)
							std::printf("  watching: %zu looks, %zu changed the game\n", looked, wrong);
					};
					const int ended = host::serve(session, utility, server, played.play ? std::function<void(const host::HostingStep&)>(watched) : nullptr);
#ifdef __EMSCRIPTEN__
					const std::string why = played.referee.empty() ? "" : host::Door::get()->refused();
					EM_ASM({ Module['oc4Ended']?.(UTF8ToString($0)); }, left ? "" : why.empty() ? "This game is not hosted here any more." : why.c_str());
#endif
					return ended;
				}
				if (relayHost)
				{
					// (the lobby's seats are the first civilizations of the game, and stay so)
					const int me = host::Door::get()->role().seat;
					std::vector<int> humans{ me }, others;
					for (int p = 0; p < played.humans; ++p)
						if (p != me)
							humans.push_back(p), others.push_back(p);
					for (const auto& [seat, name] : played.names)
						GC.getInitCore().setLeaderName(static_cast<PlayerTypes>(seat), CvWString(wideOf(name).c_str()));
					GC.getGame().setActivePlayer(static_cast<PlayerTypes>(me));
					const unsigned mapSeed = GC.getInitCore().getMapRandSeed();
					host::Net& net = host::Net::get();
					net.setGame(mapSeed);
					net.setPatience(played.patience);
					if (gameCore.parent_path() == modDir.value_or("") / "Assets")
						net.setOptions(sharedOptions(python));
					standBy({});
					net.open(1, false);
					net.listen(1);
					net.welcome(others, humans, {});
					session.setupMultiplayer(humans, me);
					net.start();
					// (the players of the server's game come by welcome, not acceptPlayers, which starts the pings: without them
					// every link broke 8 s after the last frame, and again every 9 s, once the game was over)
					net.startPinging();
					played.hostPort = 1;
					std::printf("  multiplayer: this player hosts the server's game, seat %d of %d\n", me, played.humans);
				}
				else if (played.hostPort > 0 && played.load.empty())
				{
					const fs::path file = multiplayerFile(L"host-start");
					session.saveGame(file);
					g_relaunch = std::vector<std::wstring>{ L"--play", L"--host", std::to_wstring(played.hostPort), L"--humans",
						std::to_wstring(played.humans), L"--load", file.wstring(), L"--away", std::to_wstring(played.patience.minutes),
						std::to_wstring(played.patience.percent), L"--turn-timer", std::to_wstring(played.patience.timer) };
					if (played.freePort)
						g_relaunch->push_back(L"--free-port");
					if (played.tailscale)
						g_relaunch->push_back(L"--tailscale");
					played.view = false;
				}
				else if (played.hostPort > 0)
				{
					// (a save does not say whose it was, and loading one picks a human whose turn it is: not a
					// host who had ended the turn when the game was started again, nor one who loads another
					// player's save of a game they were in themselves)
					const unsigned mapSeed = GC.getInitCore().getMapRandSeed();
					if (const int seat = opt.seat >= 0 && opt.menuJoin.empty() ? opt.seat : playedBefore().seatIn(mapSeed); seat >= 0 && seat < GC.getMAX_CIV_PLAYERS() &&
						CvPlayerAI::getPlayerNonInl(static_cast<PlayerTypes>(seat)).isAlive())
						GC.getGame().setActivePlayer(static_cast<PlayerTypes>(seat));
					const PlayerTypes mine = GC.getGame().getActivePlayer();
					std::vector<int> humans{ int(mine) };
					for (int pass = 0; pass < 2; ++pass)
						for (int p = 0; p < GC.getMAX_CIV_PLAYERS() && int(humans.size()) < played.humans; ++p)
						{
							const CvPlayerAI& pl = CvPlayerAI::getPlayerNonInl(static_cast<PlayerTypes>(p));
							if (pl.isAlive() && !pl.isBarbarian() && std::ranges::find(humans, p) == humans.end() && (pass == 1 || pl.isHuman()))
								humans.push_back(p);
						}
					host::Net& net = host::Net::get();
					net.setGame(mapSeed);
					net.setPatience(played.patience);
					std::string cannot; // (why the others cannot come)
					const bool french = utility.getCurrentLanguage() == 1;
					for (int tries = played.freePort ? 10 : 1;; ++played.hostPort)
						try
						{
							// (development, OC4_MP_HERE=1: nobody from outside this computer, so that Windows' firewall need not ask)
							static const bool here = std::getenv("OC4_MP_HERE") && !host::Starter::get(); // (locked in: the starter's own switch)
							net.listen(static_cast<uint16_t>(played.hostPort), played.tailscale || here);
							break;
						}
						catch (const host::Net::NotAllowed&)
						{
							cannot = french ? "Tu n'as pas autorisé d'autres joueurs à te rejoindre." : "You did not allow other players to join.";
							break;
						}
						catch (const std::exception&)
						{
							if (--tries > 0)
								continue;
							cannot = french ? std::format("Le port {} est déjà pris par un autre programme.", played.hostPort) : std::format("Port {} is in use by another program.", played.hostPort);
							break;
						}
					if (cannot.empty())
					{
						std::printf("\nmultiplayer: hosting on port %d for %zu humans (seats", played.hostPort, humans.size());
						for (const int h : humans)
							std::printf(" %d", h);
						std::printf(")\n");
						std::fflush(stdout);
					}
					// (the window up and live meanwhile, as the game's waiting room; cancelling it, or
					// closing it, gives up: the menu again)
					if (!menuWindow && played.view)
						openWindow();
					std::optional<WaitingRoom> room;
					if (menuWindow)
						room.emplace(opt, *menuWindow, utility, gameTitle);
					bool gaveUp = false;
					// The way in from the Internet: the home router asked to open the port (until the
					// program ends), and the address to give the others said.
					static host::PortMap wayIn;
					host::PortMap::Result way;
					std::string friendsName;
					if (!cannot.empty())
						;
					else if (played.tailscale)
					{
						if (tailscaleReady(room ? &*room : nullptr, french, cannot))
							friendsName = host::TailLink::host(played.hostPort, cannot);
						else
							gaveUp = cannot.empty();
					}
					else
					{
						if (room && host::PortMap::asked(opt.openRouter))
							room->set("host", french ? "Ouverture du passage dans ta box…" : "Asking your router to open the way in…");
						auto asked = std::async(std::launch::async, [&] { return host::PortMap::asked(opt.openRouter) ? wayIn.open(static_cast<uint16_t>(played.hostPort)) : host::PortMap::leftAlone(); });
						while (room && !gaveUp && asked.wait_for(std::chrono::milliseconds(16)) != std::future_status::ready)
							gaveUp = !room->frame();
						way = asked.get();
					}
					if (!cannot.empty())
					{
						if (!room)
							throw std::runtime_error("multiplayer: " + cannot);
						// (said until the player leaves it; then the menu again)
						std::printf("  multiplayer: %s\n", cannot.c_str());
						std::fflush(stdout);
						const size_t cut = (std::min)(cannot.find('\n'), cannot.size());
						room->set("link", french ? "Impossible d'héberger la partie" : "The game cannot be hosted",
							cut < cannot.size() ? std::vector<std::string>{ cannot.substr(0, cut), cannot.substr(cut + 1) } : std::vector<std::string>{ cannot });
						while (room->frame())
							std::this_thread::sleep_for(std::chrono::milliseconds(16));
						gaveUp = true;
					}
					host::WayInText said;
					if (gaveUp)
						;
					else if (played.tailscale)
					{
						said.address = friendsName;
						said.headline = french ? "Donne ce nom aux autres joueurs" : "Give this name to the other players";
						said.lines = french ? std::vector<std::string>{ "Il est déjà copié : colle-le dans un message pour eux.", "Seuls tes amis sur Tailscale peuvent te rejoindre." }
											: std::vector<std::string>{ "It is copied already: paste it in a message to them.", "Only your friends on Tailscale can join." };
					}
					else
						said = host::wayInText(way, played.hostPort, french);
					if (!said.headline.empty())
						std::printf("  multiplayer: %s%s%s\n", said.headline.c_str(), said.address.empty() ? "" : ": ", said.address.c_str());
					for (const std::string& line : said.lines)
						std::printf("  multiplayer: %s\n", line.c_str());
					std::fflush(stdout);
					if (room && !said.address.empty() && opt.screenshot.empty())
						render::MapWindow::copyText(said.address);
					if (!gaveUp)
						try
						{
							net.acceptPlayers(int(humans.size()) - 1, [&](int joined) {
								if (!room)
									return true;
								room->set("host", said.headline, said.lines, said.address, joined + 1, int(humans.size()));
								gaveUp = !room->frame();
								return !gaveUp;
							});
						}
						catch (const std::exception&)
						{
							if (!gaveUp)
								throw;
						}
					const bool windowClosed = room && room->closed();
					room.reset();
					if (gaveUp)
					{
						// (the menu again, on its multiplayer page; not when the window was closed)
						std::printf("  multiplayer: the host gave up waiting for the others\n");
						wayIn.close();
						if (!friendsName.empty())
							host::TailLink::unhost();
						net.stop();
						forgetMultiplayerFile(played.load);
						if (!windowClosed)
							g_relaunch = std::vector<std::wstring>{ L"--menu", L"--menu-page", L"multi" };
						played.view = false;
					}
					else
					{
						if (gameCore.parent_path() == modDir.value_or("") / "Assets")
							net.setOptions(sharedOptions(python));
						standBy(friendsName);
						net.welcome(std::vector<int>(humans.begin() + 1, humans.end()), humans, readWholeFile(played.load));
						forgetMultiplayerFile(played.load);
						session.setupMultiplayer(humans, int(mine));
						playedBefore().remember(mapSeed, int(mine));
						net.start();
						net.startPinging(); // (as above: these players came by welcome too)
					}
				}
				else if (!played.join.empty())
				{
					session.setupMultiplayer(joined.humans, joined.seat);
					if (!host::Net::get().watcher())
						playedBefore().remember(GC.getInitCore().getMapRandSeed(), joined.seat);
					if (played.relay.empty())
						playedBefore().joined({ played.join, joined.seat, joined.key, modFolder });
					host::Net::get().setGame(GC.getInitCore().getMapRandSeed());
					host::Net::get().start();
				}
				// (in a window the AI plays them while the map shows)
				if (first && opt.turns > 0 && (!opt.view || !opt.screenshot.empty()))
				{
					std::printf("\nAI autoplay, %d turns:\n", opt.turns);
					host::SamplingProfiler profiler;
					if (opt.profile)
						profiler.start();
					const auto tPlay = std::chrono::steady_clock::now();
					const auto onTurn = [&](int turn) {
						if (turn == opt.saveAt && !opt.save.empty())
						{
							session.saveGame(opt.save);
							std::printf("  saved %s at turn %d\n", opt.save.filename().string().c_str(), turn);
						}
					};
					// (trial: OC4_TRIAL_THREAD=1 plays them on the window's turn thread)
					if (std::getenv("OC4_TRIAL_THREAD"))
					{
						host::TurnWorker worker;
						session.beginAutoPlay(opt.turns);
						while (!session.autoPlayDone())
						{
							bool stepped = false;
							worker.start([&] { stepped = session.stepAutoPlay(); });
							while (!worker.finishWithin(std::chrono::seconds(1)))
								;
							if (stepped)
								onTurn(GC.getGame().getGameTurn());
						}
						session.endAutoPlay();
						std::printf("  (played on the turn thread)\n");
					}
					else
						session.autoPlay(opt.turns, onTurn);
					std::printf("  %.2fs\n", std::chrono::duration<double>(std::chrono::steady_clock::now() - tPlay).count());
					if (opt.profile)
					{
						profiler.stop();
						profiler.report(stdout, 40);
						if (!opt.profileOut.empty())
							profiler.writeFolded(opt.profileOut);
					}
				}
				if (played.view)
				{
					// (the window stays for the games after this one)
					if (!menuWindow)
						openWindow();
					if (host::Net& net = host::Net::get(); net.watcher()) // (docs/spectator-plan.md: shown as the referee's, with the frames run between)
					{
						int as = 0;
						while (as + 1 < GC.getMAX_CIV_PLAYERS() && !CvPlayerAI::getPlayerNonInl(static_cast<PlayerTypes>(as)).isAlive())
							++as;
						utility.beginRefereeing(static_cast<PlayerTypes>(as));
						bool apart = false; // (its game is not the host's any more, or the host is gone: it comes again, and skips to now)
						const host::HostingStep watching = [&] {
							if (net.outOfStep() || !net.active() || net.away() || session.broken())
							{
								apart = true;
								return host::Hosting::Over;
							}
							const host::PythonHost::EventsAs events(GC.getGame().getActivePlayer()); // (the civilization shown: the scripts' active player)
							const host::Utility::Hosts now(utility);
							const size_t waiting = net.framesWaiting();
							session.update();
							return waiting == 0 ? host::Hosting::Idle : host::Hosting::On;
						};
						runMapView(played, assets, session, utility, &*menuWindow, &watching);
						utility.endRefereeing();
						if (apart)
						{
							std::printf("  multiplayer: watching again (%s)\n", net.outOfStep() ? "not in step with the host" : "the host is gone");
							g_relaunch = std::vector<std::wstring>{ L"--play", L"--relay", fs::path(played.relay).wstring() };
						}
						else // (Stop watching: python/oc4watch.py. The link ends, the lobby lets them go)
						{
							std::printf("  multiplayer: stopped watching\n");
							net.stop();
							g_relaunch = std::vector<std::wstring>{ L"--menu" };
						}
					}
					else
						runMapView(played, assets, session, utility, &*menuWindow);
				}
				if (!g_next)
					break;
				const NextGame next = *std::exchange(g_next, std::nullopt);
				// (a multiplayer game's connections are the program's: it starts again for the next)
				if (played.hostPort > 0 || !played.join.empty() || !played.relay.empty())
				{
					g_relaunch = next.menu ? std::vector<std::wstring>{ L"--menu" } : std::vector<std::wstring>{ L"--play", L"--load", next.load.wstring() };
					if (next.menu && !next.menuPage.empty())
						g_relaunch->insert(g_relaunch->end(), { L"--menu-page", fs::path(next.menuPage).wstring() });
					break;
				}
#ifdef __EMSCRIPTEN__
				// (after another mod's save, or a game with add-ons: the menu with the mod the player loaded there and no add-ons, start.js)
				if (next.menu && (otherAddOns("--menu") ||
					EM_ASM_INT({ return (parent.oc4Page.chosen()?.name ?? '') !== UTF8ToString($0); }, modDir ? modDir->filename().string().c_str() : "")))
				{
					g_relaunch = std::vector<std::wstring>{ L"--menu" };
					if (!next.menuPage.empty())
						g_relaunch->insert(g_relaunch->end(), { L"--menu-page", fs::path(next.menuPage).wstring() });
					break;
				}
#endif
				// The game over, the next in this window: the main menu (on its load page) or a save.
				std::printf("\nleaving the game for %s\n", next.menu ? "the main menu" : utf8Path(next.load.filename()).c_str());
				host::Screens::endGame();
				session.endGame();
				utility.endGame();
				menuWindow->clearMap();
				std::string keys = std::move(played.viewKeys);
				played = opt;
				played.viewKeys = std::move(keys);
				played.menu = next.menu;
				played.menuPage = next.menuPage;
				played.load = next.load;
				played.view = played.play = true;
				played.turns = 0;
				played.lookX = played.lookY = -1;
				played.execFirst.clear();
				message.clear();
				if (!played.load.empty())
				{
					// (another mod's save: that mod's program, as the original restarts into its mod)
					try
					{
						if (const std::string why = cannotLoad(played.load); !why.empty())
							throw std::runtime_error(why);
						if (loadElsewhere(played.load, 0, played.humans, false, played.patience))
							return 0;
						session.checkSave(played.load);
					}
					catch (const std::exception& e)
					{
						message = e.what();
						played.load.clear();
						played.menu = true;
						played.menuPage = "load";
						std::printf("\nmenu: %s\n", saidInEnglish(message).c_str());
					}
				}
				// (locked in, and the player has let the mod write in a folder since: it is open to a program
				// started after that, so the next game is another program's, in a new window)
				if (const host::Starter* starter = host::Starter::get(); starter && starter->opensNext() && message.empty())
				{
					std::printf("\nstarting again: the mod may write in its folder now\n");
					g_relaunch = played.menu ? std::vector<std::wstring>{ L"--menu" } : std::vector<std::wstring>{ L"--play", L"--load", played.load.wstring() };
					if (played.menu && !played.menuPage.empty())
						g_relaunch->insert(g_relaunch->end(), { L"--menu-page", fs::path(played.menuPage).wstring() });
					break;
				}
			}
			if (!g_relaunch && !opt.save.empty() && opt.saveAt < 0)
				stage("save game", [&] {
					session.saveGame(opt.save);
					return true;
				});
		}

		if (!opt.exec.empty())
		{
			const auto bytes = readWholeFile(opt.exec);
			python.run(std::string(reinterpret_cast<const char*>(bytes.data()), bytes.size()));
		}

		std::printf("\n");
		host::printUnimplementedSummary();
		// (another game, or the main menu: the program again, for it)
		if (g_relaunch)
		{
			// (a server's game goes on through its lobby, which says again who hosts)
			if (!g_relay.empty())
			{
				if (std::ranges::any_of(*g_relaunch, [](const std::wstring& a) { return a == L"--host" || a == L"--menu-join"; }))
					g_relaunch = std::vector<std::wstring>{ L"--play", L"--relay", fs::path(g_relay.substr(0, g_relay.find(' '))).wstring() }; // (the page adds a player's key again)
				else if (host::Door* door = host::Door::get()) // (left: for a save, or the menu, at the server's games)
				{
					door->quit();
					std::this_thread::sleep_for(std::chrono::milliseconds(100));
					if (g_relaunch->front() == L"--menu" && g_relaunch->size() == 1)
						g_relaunch->insert(g_relaunch->end(), { L"--menu-page", L"multi" });
				}
			}
#ifdef __EMSCRIPTEN__
			if (g_relaunch->front() == L"--menu")
			{
				startAgain(opt, KnownMod{ {}, {}, thisProgram() }, *g_relaunch);
				return 0;
			}
#endif
			std::vector<std::wstring> args = opt.kept;
			args.insert(args.end(), g_relaunch->begin(), g_relaunch->end());
			startAgain(opt.startDir, thisProgram(), args);
		}
#ifdef __EMSCRIPTEN__
		else
			EM_ASM({ Module['oc4Ended']?.(""); }); // (the game was left for good: the page's greeting)
#endif
		return 0;
	}
	catch (const std::exception& e)
	{
		std::fprintf(stderr, "oc4core: %s\n", e.what());
		return 1;
	}
}
