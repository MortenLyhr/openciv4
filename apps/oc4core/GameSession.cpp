#include "GameSession.h"
#include "Development.h"
#include "PlayerView.h"

#include "Net.h"
#include "core/FileUtil.h"

#include "DataStream.h"
#include "PythonHost.h"
#include "SaveFile.h"
#include "StateStream.h"
#include "Asked.h"
#include "Times.h"
#include "Told.h"
#include "Utility.h"

#include "CvGameCoreDLL.h"
#include "CvEventReporter.h"
#include "CvGameAI.h"
#include "CvGlobals.h"
#include "CvInfos.h"
#include "CvInitCore.h"
#include "CyArgsList.h"
#include "CvMap.h"
#include "CvMapGenerator.h"
#include "CvPlayerAI.h"
#include "CvTeamAI.h"

#include <pybind11/pybind11.h>

#include <windows.h>
#ifdef _WIN32
#include <dbghelp.h>
#else
#include <cxxabi.h>
#include <dlfcn.h>
#endif

#include <algorithm>
#include <format>
#include <fstream>
#include <chrono>
#include <cstdio>
#include <map>
#include <memory>
#include <random>
#include <stdexcept>
#include <string>
#include <vector>

namespace oc4::host
{
	namespace
	{
		// CPU time of the calling thread: steadier than wall time on a busy machine.
		double threadCpuSeconds()
		{
#ifdef _WIN32
			FILETIME created, exited, kernel, user;
			GetThreadTimes(GetCurrentThread(), &created, &exited, &kernel, &user);
			const auto ticks = [](FILETIME t) { return (ULONGLONG(t.dwHighDateTime) << 32) | t.dwLowDateTime; };
			return double(ticks(kernel) + ticks(user)) * 1e-7;
#else
			timespec t{};
			clock_gettime(CLOCK_THREAD_CPUTIME_ID, &t);
			return double(t.tv_sec) + double(t.tv_nsec) * 1e-9;
#endif
		}

		CvPlayerAI& player(int i) { return CvPlayerAI::getPlayerNonInl(static_cast<PlayerTypes>(i)); }
		CvTeamAI& team(int i) { return CvTeamAI::getTeamNonInl(static_cast<TeamTypes>(i)); }

		// Player and team counts come from the DLL: mods change them (AND2 has 50 civilizations),
		// the SDK headers the host is built with have the original 18.
		int maxPlayers() { return GC.getMAX_PLAYERS(); }
		int maxCivPlayers() { return GC.getMAX_CIV_PLAYERS(); }
		int maxTeams() { return GC.getMAX_TEAMS(); }
		PlayerTypes barbarianPlayer() { return static_cast<PlayerTypes>(GC.getBARBARIAN_PLAYER()); }
		TeamTypes barbarianTeam() { return static_cast<TeamTypes>(GC.getBARBARIAN_TEAM()); }

		int infoType(const std::string& name)
		{
			const int type = GC.getInfoTypeForString(name.c_str());
			if (type < 0)
				throw std::runtime_error("unknown type " + name);
			return type;
		}

		// A setting the loaded game may not have under the engine's default name (Realism Invictus has
		// no GAMESPEED_NORMAL): then the game's own standard one from its GlobalDefines, the setting the
		// original's setup screen starts from. A name given explicitly must exist.
		int infoTypeOrStandard(const std::string& name, const std::string& engineDefault, const char* standardDefine)
		{
			if (name != engineDefault || GC.getInfoTypeForString(name.c_str()) >= 0)
				return infoType(name);
			// (the XML loader has turned the define's type name into its index, as STANDARD_TURNTIMER)
			const int standard = GC.getDefineINT(standardDefine);
			if (standard < 0)
				throw std::runtime_error("unknown type " + name + " and no " + standardDefine);
			std::printf("  %s instead of %s (the game has no %s)\n", standardDefine, name.c_str(), name.c_str());
			return standard;
		}

		// Small deterministic generator for the staging room choices (civs, leaders).
		struct SetupRandom
		{
			unsigned long long state;
			explicit SetupRandom(unsigned int seed) : state(seed * 0x9E3779B97F4A7C15ull + 1) {}
			int next(int n)
			{
				state ^= state << 13;
				state ^= state >> 7;
				state ^= state << 17;
				return static_cast<int>(state % static_cast<unsigned long long>(n));
			}
		};
	}

	void GameSession::initEngine()
	{
		// The pathfinders belong to the engine; the DLL configures them in CvMap::setup.
		CvDLLFAStarIFaceBase& fa = *m_utility.getFAStarIFace();
		GC.setPathFinder(fa.create());
		GC.setInterfacePathFinder(fa.create());
		GC.setStepFinder(fa.create());
		GC.setRouteFinder(fa.create());
		GC.setBorderFinder(fa.create());
		GC.setAreaFinder(fa.create());
		GC.setPlotGroupFinder(fa.create());

		// Python's "Init" event: loads CvEventInterface and with it the event manager and screens.
		CvEventReporter::getInstance().init();
	}

	void GameSession::setupInitCore(const NewGameSettings& s)
	{
		CvInitCore& ic = GC.getInitCore();
		ic.init(GAMEMODE_NORMAL); // game options to their XML defaults
		ic.setType(s.multiplayer ? GAME_MP_NEW : GAME_SP_NEW);
		// The "loaded" init core describes the game being played too: a new one (AND2 asks it
		// whether the game is new before it offers to recalculate an old save's modifiers).
		GC.getLoadedInitCore().setType(ic.getType());

		// Python's own random module from the game's seed: mods' scripts draw from it (CoM's
		// natural wonders), seeded by the clock it would make each game of a seed another.
		m_python.run(std::format("import random\nrandom.seed({})\n", s.seed));
		m_python.setMapScriptModule(s.mapScript);
		ic.setMapScriptName(CvWString(s.mapScript)); // reads the script's custom options
		ic.setWorldSize(static_cast<WorldSizeTypes>(infoType(s.worldSize)));
		ic.setClimate(static_cast<ClimateTypes>(infoTypeOrStandard(s.climate, NewGameSettings{}.climate, "STANDARD_CLIMATE")));
		ic.setSeaLevel(static_cast<SeaLevelTypes>(infoTypeOrStandard(s.seaLevel, NewGameSettings{}.seaLevel, "STANDARD_SEALEVEL")));
		ic.setEra(static_cast<EraTypes>(infoTypeOrStandard(s.era, NewGameSettings{}.era, "STANDARD_ERA")));
		ic.setGameSpeed(static_cast<GameSpeedTypes>(infoTypeOrStandard(s.gameSpeed, NewGameSettings{}.gameSpeed, "STANDARD_GAMESPEED")));
		ic.setTurnTimer(static_cast<TurnTimerTypes>(GC.getDefineINT("STANDARD_TURNTIMER")));
		ic.setCalendar(static_cast<CalendarTypes>(GC.getDefineINT("STANDARD_CALENDAR")));

		// The map script's options, after setMapScriptName gave them their defaults.
		for (const auto& [option, value] : s.mapOptions)
		{
			if (option < 0 || option >= ic.getNumCustomMapOptions())
				throw std::runtime_error(std::format("{} has {} map options, not option {}", s.mapScript, ic.getNumCustomMapOptions(), option));
			CyArgsList args;
			args.add(option);
			long values = 0;
			if (m_python.callFunction(s.mapScript.c_str(), "getNumCustomMapOptionValues", args.makeFunctionArgs(), &values) &&
				(value < 0 || value >= values))
				throw std::runtime_error(std::format("{}'s map option {} has {} values, not value {}", s.mapScript, option, values, value));
			ic.setCustomMapOption(option, static_cast<CustomMapOptionTypes>(value));
		}

		for (const auto& [name, on] : s.options)
			ic.setOption(static_cast<GameOptionTypes>(infoType(name)), on);
		if (ic.getOption(GAMEOPTION_ADVANCED_START))
			ic.setNumAdvancedStartPoints(s.advancedStartPoints >= 0 ? s.advancedStartPoints : 600);

		const int numVictories = GC.getNumVictoryInfos();
		std::unique_ptr<bool[]> victories(new bool[size_t(numVictories)]);
		std::fill_n(victories.get(), numVictories, s.victories.empty());
		for (const std::string& name : s.victories)
			if (name != "NONE")
				victories[size_t(infoType(name))] = true;
		ic.setVictories(numVictories, victories.get());

		ic.setSyncRandSeed(s.seed);
		ic.setMapRandSeed(s.seed * 7919u + 13u);
		setupPlayers(s);
	}

	// The players of a game that names none itself: a new one, or one on a map file without players.
	void GameSession::setupPlayers(const NewGameSettings& s)
	{
		CvInitCore& ic = GC.getInitCore();
		// Players: 0 is the human (an AI player too when the human only watches), the rest AI with distinct playable civs; the
		// slots asked for differ from that (closed, a civilization, leader or team of their own).
		for (const auto& [slot, set] : s.slots)
		{
			if (slot < 0 || slot >= maxCivPlayers())
				throw std::runtime_error(std::format("slot {} is not one of 0 to {}", slot, maxCivPlayers() - 1));
			if (slot < s.humans ? set.status == SlotSetting::Status::Closed : set.status == SlotSetting::Status::Human)
				throw std::runtime_error(std::format("slot {}: slot 0 is the human's (or an AI's, to watch), the others are AI or closed", slot));
			if (set.team >= maxCivPlayers())
				throw std::runtime_error(std::format("slot {}: team {} is not one of 0 to {}", slot, set.team, maxCivPlayers() - 1));
		}
		SetupRandom rng(s.seed);
		const int barbarianCiv = GC.getDefineINT("BARBARIAN_CIVILIZATION");
		std::vector<int> civs;
		for (int c = 0; c < GC.getNumCivilizationInfos(); ++c)
			if (c != barbarianCiv && GC.getCivilizationInfo(static_cast<CivilizationTypes>(c)).isAIPlayable())
				civs.push_back(c);
		for (size_t i = civs.size(); i > 1; --i)
			std::swap(civs[i - 1], civs[size_t(rng.next(int(i)))]);
		const auto slotSetting = [&](int p) -> const SlotSetting* {
			const auto it = s.slots.find(p);
			return it == s.slots.end() ? nullptr : &it->second;
		};
		// (the civilizations chosen leave the random ones; the human's from --civ unless its slot says)
		std::vector<int> chosenCivs(size_t(maxCivPlayers()), -1);
		chosenCivs[0] = s.civilization.empty() ? -1 : infoType(s.civilization);
		for (const auto& [slot, set] : s.slots)
			if (!set.civilization.empty())
				chosenCivs[size_t(slot)] = infoType(set.civilization);
		for (const int civ : chosenCivs)
			if (civ >= 0)
				std::erase(civs, civ);

		const WorldSizeTypes worldSize = ic.getWorldSize();
		int numPlayers = s.players > 0 ? s.players : GC.getWorldInfo(worldSize).getDefaultPlayers();
		// (the slots: the usual ones, and beyond them those asked to be AI)
		int numSlots = numPlayers;
		for (const auto& [slot, set] : s.slots)
			if (set.status != SlotSetting::Status::Closed)
				numSlots = std::max(numSlots, slot + 1);
		const auto isOpen = [&](int p) {
			const SlotSetting* set = slotSetting(p);
			return set ? set->status != SlotSetting::Status::Closed : p < numPlayers;
		};
		int randomNeeded = 0, open = 0;
		for (int p = 0; p < numSlots; ++p)
			if (isOpen(p))
				++open, randomNeeded += chosenCivs[size_t(p)] < 0;
		if (s.slots.empty())
		{
			// (as many as there are civilizations, at least two)
			const int available = int(civs.size()) + (chosenCivs[0] >= 0 ? 1 : 0);
			numPlayers = numSlots = std::clamp(numPlayers, 2, std::min<int>(maxCivPlayers(), available));
		}
		else
		{
			if (numSlots > maxCivPlayers())
				throw std::runtime_error(std::format("{} players, but there are {} slots", numSlots, maxCivPlayers()));
			if (open < 2)
				throw std::runtime_error("a game needs the human and at least one AI");
			if (randomNeeded > int(civs.size()))
				throw std::runtime_error(std::format("{} random civilizations wanted, {} left to choose from", randomNeeded, civs.size()));
		}

		const bool leadAnyCiv = ic.getOption(GAMEOPTION_LEAD_ANY_CIV);
		const int barbarianLeader = GC.getDefineINT("BARBARIAN_LEADER");
		const HandicapTypes humanHandicap = static_cast<HandicapTypes>(infoTypeOrStandard(s.handicap, NewGameSettings{}.handicap, "STANDARD_HANDICAP"));
		const HandicapTypes aiHandicap = static_cast<HandicapTypes>(GC.getDefineINT("AI_HANDICAP"));
		// (the leaders already taken: the ones chosen, and those drawn so far, so a random leader
		// is not another player's unless the civilization has no other)
		std::vector<int> takenLeaders;
		for (int p = 0; p < numSlots; ++p)
			if (const SlotSetting* set = slotSetting(p); isOpen(p) && set && !set->leader.empty())
				takenLeaders.push_back(infoType(set->leader));
		if (!s.leader.empty() && !(slotSetting(0) && !slotSetting(0)->leader.empty()))
			takenLeaders.push_back(infoType(s.leader));
		// (the open slots become players 0, 1, 2... in their order, as the original's setup screen
		// hands them over: map scripts count the players as the first ones, so a closed slot
		// between open ones would leave one of them out)
		std::vector<int> openSlots;
		for (int p = 0; p < numSlots; ++p)
			if (isOpen(p))
				openSlots.push_back(p);
		size_t nextCiv = 0;
		for (int i = 0; i < numSlots; ++i)
		{
			const PlayerTypes id = static_cast<PlayerTypes>(i);
			if (size_t(i) >= openSlots.size())
			{
				ic.setSlotStatus(id, SS_CLOSED);
				continue;
			}
			const int p = openSlots[size_t(i)];
			const SlotSetting* set = slotSetting(p);
			const auto civ = static_cast<CivilizationTypes>(chosenCivs[size_t(p)] >= 0 ? chosenCivs[size_t(p)] : civs[nextCiv++]);
			const CvCivilizationInfo& civInfo = GC.getCivilizationInfo(civ);
			std::vector<int> leaders;
			for (int l = 0; l < GC.getNumLeaderHeadInfos(); ++l)
				if (leadAnyCiv ? l != barbarianLeader : civInfo.isLeaders(l))
					leaders.push_back(l);
			const std::string& leaderName = set && !set->leader.empty() ? set->leader : p == 0 ? s.leader : std::string();
			const int chosenLeader = leaderName.empty() ? -1 : infoType(leaderName);
			if (set && !set->leader.empty() && std::ranges::find(leaders, chosenLeader) == leaders.end())
				throw std::runtime_error(std::format("slot {}: {} does not lead {}", p, set->leader, civInfo.getType()));
			const bool human = p < s.humans && !(p == 0 && watches(s));
			ic.setSlotStatus(id, human ? SS_TAKEN : SS_COMPUTER);
			ic.setCiv(id, civ);
			const bool chosen = chosenLeader >= 0 && std::ranges::find(leaders, chosenLeader) != leaders.end();
			int leader = chosenLeader;
			if (!chosen)
			{
				std::vector<int> free;
				std::ranges::copy_if(leaders, std::back_inserter(free), [&](int l) { return std::ranges::find(takenLeaders, l) == takenLeaders.end(); });
				const std::vector<int>& from = free.empty() ? leaders : free;
				leader = from.empty() ? 0 : from[size_t(rng.next(int(from.size())))];
				takenLeaders.push_back(leader);
			}
			ic.setLeader(id, static_cast<LeaderHeadTypes>(leader));
			ic.setTeam(id, static_cast<TeamTypes>(set && set->team >= 0 ? set->team : i));
			ic.setHandicap(id, p < s.humans ? humanHandicap : aiHandicap);
			ic.setColor(id, static_cast<PlayerColorTypes>(civInfo.getDefaultPlayerColor()));
			ic.setPlayableCiv(id, civInfo.isPlayable());
		}

		const auto barbCiv = static_cast<CivilizationTypes>(barbarianCiv);
		ic.setSlotStatus(barbarianPlayer(), SS_COMPUTER);
		ic.setCiv(barbarianPlayer(), barbCiv);
		ic.setLeader(barbarianPlayer(), static_cast<LeaderHeadTypes>(GC.getDefineINT("BARBARIAN_LEADER")));
		ic.setTeam(barbarianPlayer(), barbarianTeam());
		ic.setHandicap(barbarianPlayer(), static_cast<HandicapTypes>(GC.getDefineINT("BARBARIAN_HANDICAP")));
		ic.setColor(barbarianPlayer(), static_cast<PlayerColorTypes>(GC.getCivilizationInfo(barbCiv).getDefaultPlayerColor()));

		ic.setActivePlayer(static_cast<PlayerTypes>(0));
	}

	namespace py = pybind11;

	// True if the scenario names its players.
	bool GameSession::setupScenarioInitCore(const NewGameSettings& s)
	{
		CvInitCore& ic = GC.getInitCore();
		ic.init(GAMEMODE_NORMAL);
		ic.setType(GAME_SP_SCENARIO);
		GC.getLoadedInitCore().setType(GAME_SP_SCENARIO);
		py::module_ wb = py::module_::import("CvWBInterface");
		if (wb.attr("readDesc")(py::make_tuple(s.mapScript)).cast<int>() < 0)
			throw std::runtime_error("cannot read the scenario " + s.mapScript);

		// A scenario of a mod, without its mod: its civilizations, leaders and techs are not there, and the
		// game core has no check for that.
		{
			const std::string modPath = py::str(wb.attr("getModPath")()).cast<std::string>();
			std::string missing;
			const auto check = [&](const py::handle& tag) {
				const std::string type = py::str(tag).cast<std::string>();
				if (missing.empty() && !type.empty() && type != "NONE" && GC.getInfoTypeForString(type.c_str(), true) < 0)
					missing = type;
			};
			const py::object desc = wb.attr("WBDesc");
			for (const py::handle player : desc.attr("playersDesc"))
				if (!player.is_none())
					check(player.attr("civType")), check(player.attr("leaderType"));
			for (const py::handle t : desc.attr("teamsDesc"))
				if (!t.is_none())
					for (const py::handle tech : t.attr("techTypes"))
						check(tech);
			if (!missing.empty() && !modPath.empty())
				throw std::runtime_error(std::format("the scenario needs its mod, {}: {} is not in the game", modPath, missing));
		}

		// The game: CvWBInterface.getGameData's tuple, in its order.
		const py::tuple g = wb.attr("getGameData")();
		size_t k = 0;
		const auto next = [&] { return g[k++].cast<int>(); };
		ic.setWorldSize(static_cast<WorldSizeTypes>(next()));
		ic.setClimate(static_cast<ClimateTypes>(next()));
		ic.setSeaLevel(static_cast<SeaLevelTypes>(next()));
		// (many of the game's own maps, Earth1000AD and Europe among them, name no era, some no speed. The
		// original then has the Ancient era and Normal speed, which are its standard ones: seen in the WorldBuilder
		// saves it wrote of both, Windows 11, 2026-12-24. Here the ones the game was asked for, by default the same)
		const int era = next();
		ic.setEra(static_cast<EraTypes>(era >= 0 ? era : infoTypeOrStandard(s.era, NewGameSettings{}.era, "STANDARD_ERA")));
		const int fileSpeed = next(), chosenSpeed = s.scenarioSpeed.empty() ? -1 : GC.getInfoTypeForString(s.scenarioSpeed.c_str());
		const int speed = chosenSpeed >= 0 ? chosenSpeed : fileSpeed;
		ic.setGameSpeed(static_cast<GameSpeedTypes>(speed >= 0 ? speed : infoTypeOrStandard(s.gameSpeed, NewGameSettings{}.gameSpeed, "STANDARD_GAMESPEED")));
		ic.setCalendar(static_cast<CalendarTypes>(next()));
		for (int o = 0; o < GC.getNumGameOptionInfos(); ++o)
			ic.setOption(static_cast<GameOptionTypes>(o), false);
		for (int n = next(); n > 0; --n)
			if (const int o = next(); o >= 0)
				ic.setOption(static_cast<GameOptionTypes>(o), true);
		for (int n = next(); n > 0; --n)
			if (const int o = next(); o >= 0)
				ic.setMPOption(static_cast<MultiplayerOptionTypes>(o), true);
		for (int n = next(); n > 0; --n)
			if (const int o = next(); o >= 0)
				ic.setForceControl(static_cast<ForceControlTypes>(o), true);
		std::unique_ptr<bool[]> victories(new bool[size_t(GC.getNumVictoryInfos())]());
		for (int n = next(); n > 0; --n)
			if (const int v = next(); v >= 0 && v < GC.getNumVictoryInfos())
				victories[size_t(v)] = true;
		// (a file with no victories has them all, as a new game: seen as above, on both maps. The time victory
		// then gives the last turn, CvGame::init: 340 turns on Earth1000AD and 500 on Europe, as the original's)
		if (std::none_of(victories.get(), victories.get() + GC.getNumVictoryInfos(), [](bool on) { return on; }))
			for (int v = 0; v < GC.getNumVictoryInfos(); ++v)
				victories[size_t(v)] = s.victories.empty() || std::ranges::find(s.victories, GC.getVictoryInfo(static_cast<VictoryTypes>(v)).getType()) != s.victories.end();
		ic.setVictories(GC.getNumVictoryInfos(), victories.get());
		ic.setGameTurn(next());
		ic.setMaxTurns(next());
		ic.setMaxCityElimination(next());
		ic.setNumAdvancedStartPoints(next());
		ic.setTargetScore(next());
		ic.setTurnTimer(static_cast<TurnTimerTypes>(GC.getDefineINT("STANDARD_TURNTIMER")));
		ic.setSyncRandSeed(s.seed);
		ic.setMapRandSeed(s.seed * 7919u + 13u);
		// The scenario is the map script: the game core asks getWBMapScript.
		ic.setMapScriptName(CvWString(s.mapScript.c_str()));

		// The players: nine values each, then their five texts.
		const py::tuple p = wb.attr("getPlayerData")();
		const py::tuple d = wb.attr("getPlayerDesc")();
		// (a civilization whose leader the game does not have, as LEADER_MAO_ZEDONG of Battle of the Bobs:
		// its first one. Our choice, not seen in the original)
		const auto leaderOf = [&](int i) {
			const int civ = p[size_t(i * 9)].cast<int>(), leader = p[size_t(i * 9 + 2)].cast<int>();
			if (civ >= 0 && leader < 0)
				for (int l = 0; l < GC.getNumLeaderHeadInfos(); ++l)
					if (GC.getCivilizationInfo(static_cast<CivilizationTypes>(civ)).isLeaders(l))
						return l;
			return leader;
		};
		const int wanted = s.civilization.empty() ? -1 : GC.getInfoTypeForString(s.civilization.c_str());
		// (the human: the one of the civilization asked for, else the first playable)
		int human = -1;
		for (int pass = 0; pass < 2 && human < 0; ++pass)
			for (int i = 0; i < maxCivPlayers() && size_t(i * 9 + 8) < p.size() && human < 0; ++i)
			{
				const int civ = p[size_t(i * 9)].cast<int>(), leader = leaderOf(i);
				if (civ >= 0 && leader >= 0 && (pass == 0 ? civ == wanted : p[size_t(i * 9 + 1)].cast<bool>()))
					human = i;
			}
		// (a map with no players of its own, as Europe: the original plays it with those of a new game, as many
		// random civilizations as its world size has. Seen as above: 11 on Europe, a huge map)
		const auto named = [&](int i) { return p[size_t(i * 9)].cast<int>() >= 0 && leaderOf(i) >= 0; };
		bool any = false;
		for (int i = 0; i < maxCivPlayers() && size_t(i * 9 + 8) < p.size(); ++i)
			any = any || named(i);
		if (!any)
		{
			setupPlayers(s);
			return false;
		}
		for (int i = 0; i < maxCivPlayers() && size_t(i * 9 + 8) < p.size(); ++i)
		{
			const PlayerTypes id = static_cast<PlayerTypes>(i);
			const int civ = p[size_t(i * 9)].cast<int>(), leader = leaderOf(i);
			if (civ < 0 || leader < 0)
			{
				ic.setSlotStatus(id, SS_CLOSED);
				continue;
			}
			ic.setSlotStatus(id, i == human ? SS_TAKEN : SS_COMPUTER);
			ic.setCiv(id, static_cast<CivilizationTypes>(civ));
			ic.setPlayableCiv(id, p[size_t(i * 9 + 1)].cast<bool>());
			ic.setLeader(id, static_cast<LeaderHeadTypes>(leader));
			// (the player's own is the one chosen on the scenario page, if any; the others keep the file's)
			const int chosen = i == human && !s.scenarioHandicap.empty() ? GC.getInfoTypeForString(s.scenarioHandicap.c_str()) : -1;
			const int handicap = chosen >= 0 ? chosen : p[size_t(i * 9 + 3)].cast<int>();
			ic.setHandicap(id, static_cast<HandicapTypes>(handicap >= 0 ? handicap : GC.getDefineINT("AI_HANDICAP")));
			// (no team in the file, as in a_RoadChecker: one of its own, as in a new game)
			const int team = p[size_t(i * 9 + 4)].cast<int>();
			ic.setTeam(id, static_cast<TeamTypes>(team >= 0 ? team : i));
			const int color = p[size_t(i * 9 + 5)].cast<int>();
			ic.setColor(id, static_cast<PlayerColorTypes>(color >= 0 ? color : GC.getCivilizationInfo(static_cast<CivilizationTypes>(civ)).getDefaultPlayerColor()));
			if (const int art = p[size_t(i * 9 + 6)].cast<int>(); art >= 0)
				ic.setArtStyle(id, static_cast<ArtStyleTypes>(art));
			ic.setMinorNationCiv(id, p[size_t(i * 9 + 7)].cast<bool>());
			ic.setWhiteFlag(id, p[size_t(i * 9 + 8)].cast<bool>());
			const auto text = [&](size_t j) {
				const py::object o = d[size_t(i) * 5 + j];
				if (PyUnicode_Check(o.ptr()))
					return CvWString(o.cast<std::wstring>().c_str());
				return CvWString(CvString(py::str(o).cast<std::string>().c_str()));
			};
			if (size_t(i) * 5 + 4 < d.size())
			{
				if (const CvWString t = text(0); !t.empty())
					ic.setCivDescription(id, t);
				if (const CvWString t = text(1); !t.empty())
					ic.setCivShortDesc(id, t);
				if (const CvWString t = text(2); !t.empty())
					ic.setLeaderName(id, t);
				if (const CvWString t = text(3); !t.empty())
					ic.setCivAdjective(id, t);
				if (const CvWString t = text(4); !t.empty())
					ic.setFlagDecal(id, t);
			}
			// A scenario that names neither the leader nor the civilization: the original then keeps
			// their texts as the player's own name and civilization description (not the short
			// description or the adjective). Seen in the WorldBuilder save the original writes of
			// such a scenario after Custom Scenario: "LeaderName=Julius Caesar", "CivDesc=Roman
			// Empire", but "CivShortDesc=TXT_KEY_CIV_ROME_SHORT_DESC" (testgames/shots/wbsave).
			if (ic.getLeaderName(id).empty())
				ic.setLeaderName(id, GC.getLeaderHeadInfo(static_cast<LeaderHeadTypes>(leader)).getDescription());
			if (ic.getCivDescription(id).empty())
				ic.setCivDescription(id, GC.getCivilizationInfo(static_cast<CivilizationTypes>(civ)).getDescription());
		}
		const auto barbCiv = static_cast<CivilizationTypes>(GC.getDefineINT("BARBARIAN_CIVILIZATION"));
		ic.setSlotStatus(barbarianPlayer(), SS_COMPUTER);
		ic.setCiv(barbarianPlayer(), barbCiv);
		ic.setLeader(barbarianPlayer(), static_cast<LeaderHeadTypes>(GC.getDefineINT("BARBARIAN_LEADER")));
		ic.setTeam(barbarianPlayer(), barbarianTeam());
		ic.setHandicap(barbarianPlayer(), static_cast<HandicapTypes>(GC.getDefineINT("BARBARIAN_HANDICAP")));
		ic.setColor(barbarianPlayer(), static_cast<PlayerColorTypes>(GC.getCivilizationInfo(barbCiv).getDefaultPlayerColor()));
		ic.setActivePlayer(static_cast<PlayerTypes>(std::max(human, 0)));
		return true;
	}

	void GameSession::startScenario(const NewGameSettings& settings)
	{
		m_engineData.clear();
		m_utility.setGameInitializing(true);
		m_utility.engine().resetGreatWalls({}, false);
		m_utility.engine().resetFogOfWar(); // (the fog of war's stack of the game before, its debug mode's, gone)
		m_python.run(std::format("import random\nrandom.seed({})\n", settings.seed));
		const bool ownPlayers = setupScenarioInitCore(settings);
		CvInitCore& ic = GC.getInitCore();
		CvGame& game = GC.getGame();
		py::module_ wb = py::module_::import("CvWBInterface");
		const py::object map = wb.attr("WBDesc").attr("mapDesc");

		game.init(ic.getHandicap(ic.getActivePlayer()));
		CvMapInitData data(map.attr("iGridW").cast<int>(), map.attr("iGridH").cast<int>(), map.attr("iTopLatitude").cast<int>(),
			map.attr("iBottomLatitude").cast<int>(), map.attr("bWrapX").cast<int>() != 0, map.attr("bWrapY").cast<int>() != 0);
		GC.getMap().init(&data);
		for (int t = 0; t < maxTeams(); ++t)
			team(t).init(static_cast<TeamTypes>(t));
		for (int p = 0; p < maxPlayers(); ++p)
			player(p).init(static_cast<PlayerTypes>(p));
		game.initDiplomacy();

		// As the original engine plays a scenario: its map, its starting plots, then the scenario's
		// own items (units, cities, its gold), and only then free units, for players the scenario
		// left without units or cities. No initFreeState for its own players: a scenario's teams have only the techs it
		// lists (no civilization, handicap or era free techs). CvGame::setInitialItems would give
		// free units before the scenario's are placed, so every player would get them.
		if (wb.attr("applyMapDesc")().cast<int>() < 0)
			throw std::runtime_error("cannot apply the scenario's map");
		// (the players of a new game have its free techs: on Europe, seen as in setupScenarioInitCore)
		if (!ownPlayers)
			game.initFreeState();
		wb.attr("getAssignedStartingPlots")();
		game.assignStartingPlots();
		game.normalizeStartingPlots();
		// (Europe asks for a random start for all 18 players, and the game's script looks for one for the closed
		// slots too, which the game core cannot value without a civilization. The original leaves them without)
		const py::list players = wb.attr("WBDesc").attr("playersDesc");
		for (int i = 0; i < maxCivPlayers() && size_t(i) < players.size(); ++i)
			if (!player(i).isAlive() && !players[size_t(i)].is_none())
				players[size_t(i)].attr("bRandomStartLocation") = "false";
		// (and a building the game does not have, as BUILDING_FORBIDDEN_PALACE of Battle of the Bobs: left out)
		for (const py::handle plot : wb.attr("WBDesc").attr("plotDesc"))
			if (const py::object city = plot.attr("cityDesc"); !city.is_none())
			{
				py::list known;
				for (const py::handle building : city.attr("bldgType"))
					if (GC.getInfoTypeForString(py::str(building).cast<std::string>().c_str(), true) >= 0)
						known.append(building);
				city.attr("bldgType") = known;
			}
		wb.attr("applyInitialItems")();
		game.initFreeUnits();
		// (CvPlayerAI::AI_updateFoundValues isn't exported: through its Python binding)
		if (!m_python.run("import CvPythonExtensions\n"
						  "_gc = CvPythonExtensions.CyGlobalContext()\n"
						  "for _p in range(_gc.getMAX_PLAYERS()):\n"
						  "    if _gc.getPlayer(_p).isAlive():\n"
						  "        _gc.getPlayer(_p).AI_updateFoundValues(False)\n"
						  "del _gc, _p\n"))
			throw std::runtime_error("CyPlayer.AI_updateFoundValues failed");
		game.initScoreCalculation();
		game.setFinalInitialized(true);
		game.initEvents();
		m_python.callFunction("CvAppInterface", "preGameStart", nullptr);
		CvEventReporter::getInstance().gameStart();

		m_utility.setGameInitializing(false);
		m_utility.setGameActive(true);
		m_utility.engine().layGreatWalls(); // (the engine's first update: a scenario's wall along its borders)
		activateFirstTurn();
	}

	void GameSession::startNewGame(const NewGameSettings& settings)
	{
		if (m_utility.isDescFileName(settings.mapScript.c_str()))
		{
			startScenario(settings);
			return;
		}
		m_engineData.clear();
		m_utility.setGameInitializing(true);
		m_utility.engine().resetGreatWalls({}, false);
		m_utility.engine().resetFogOfWar(); // (the fog of war's stack of the game before, its debug mode's, gone)
		setupInitCore(settings);
		if (watches(settings))
			m_utility.watchNewGame();
		CvInitCore& ic = GC.getInitCore();
		CvGame& game = GC.getGame();

		game.init(ic.getHandicap(ic.getActivePlayer()));
		GC.getMap().init(); // grid size, latitudes and wrapping from the map script
		for (int t = 0; t < maxTeams(); ++t)
			team(t).init(static_cast<TeamTypes>(t));
		for (int p = 0; p < maxPlayers(); ++p)
			player(p).init(static_cast<PlayerTypes>(p));
		game.initDiplomacy();

		CvMapGenerator& generator = CvMapGenerator::GetInstance();
		generator.generateRandomMap(); // plot types and terrain from the map script
		generator.addGameElements();   // rivers, lakes, features, bonuses, goody huts

		game.setInitialItems(); // free techs, starting plots, starting units
		game.initScoreCalculation();
		game.setFinalInitialized(true);
		game.initEvents();
		// As the original engine: CvAppInterface.preGameStart(), then the "GameStart" event (BUG
		// initialises mods' event handlers on "PreGameStart").
		m_python.callFunction("CvAppInterface", "preGameStart", nullptr);
		CvEventReporter::getInstance().gameStart();

		m_utility.setGameInitializing(false);
		m_utility.setGameActive(true);
		m_utility.engine().layGreatWalls(); // (the engine's first update: a scenario's wall along its borders)
		activateFirstTurn();
	}

	void GameSession::endGame()
	{
		m_utility.setGameActive(false);
		resetGame();
		m_autoPlay = {};
	}

	void GameSession::resetGame()
	{
		// (the players first: their units and cities stand on the map's plots)
		for (int p = 0; p < maxPlayers(); ++p)
			player(p).reset(static_cast<PlayerTypes>(p));
		for (int t = 0; t < maxTeams(); ++t)
			team(t).reset(static_cast<TeamTypes>(t));
		// (no active player: a loaded game's setActivePlayer claims its slot again, as in a new process)
		GC.getInitCore().init(NO_GAMEMODE);
		CvMapInitData none; // (no plots; and the last game's map script is not asked)
		GC.getMap().reset(&none);
		GC.getGame().reset(NO_HANDICAP);
	}

	void GameSession::activateFirstTurn()
	{
		CvGame& game = GC.getGame();
		// The HUD can read the score ranks before the first game update.
		game.updateScore(true);
		if (game.isMPOption(MPOPTION_SIMULTANEOUS_TURNS))
		{
			for (int p = 0; p < maxPlayers(); ++p)
				if (player(p).isAlive())
					player(p).setTurnActive(true);
			return;
		}
		for (int p = 0; p < maxPlayers(); ++p)
			if (player(p).isAlive())
			{
				player(p).setTurnActive(true);
				return;
			}
	}

	void GameSession::autoPlay(int turns, const std::function<void(int turn)>& onTurn)
	{
		beginAutoPlay(turns);
		while (!autoPlayDone())
			if (stepAutoPlay() && onTurn)
				onTurn(GC.getGame().getGameTurn());
		endAutoPlay();
	}

	// A game core may want to know when the engine's interface, not a game update, runs (in a
	// multiplayer game what it caches then is this game's alone): oc4_setInterfaceTime, when it has one.
	void setInterfaceTime(bool interface)
	{
		using Fn = void (*)(bool);
		static const Fn fn = reinterpret_cast<Fn>(GetProcAddress(GetModuleHandleA(OC4_GAME_CORE_DLL), "oc4_setInterfaceTime"));
		if (fn)
			fn(interface);
	}

	// What the game core's `from` is: the function that wrote, and where in it.
	std::string GameSession::placeOf(const void* from)
	{
#ifdef _WIN32
		HMODULE module = nullptr;
		GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, static_cast<const char*>(from), &module);
		static const bool ready = [] {
			SymSetOptions(SYMOPT_UNDNAME | SYMOPT_DEFERRED_LOADS);
			return SymInitialize(GetCurrentProcess(), nullptr, TRUE) != FALSE;
		}();
		alignas(SYMBOL_INFO) char buffer[sizeof(SYMBOL_INFO) + 512];
		auto* symbol = reinterpret_cast<SYMBOL_INFO*>(buffer);
		symbol->SizeOfStruct = sizeof(SYMBOL_INFO);
		symbol->MaxNameLen = 511;
		DWORD64 in = 0;
		if (ready && SymFromAddr(GetCurrentProcess(), reinterpret_cast<DWORD64>(from), &in, symbol))
			return std::format("{}+{:x}", symbol->Name, in);
		return std::format("game core+{:x}", reinterpret_cast<uintptr_t>(from) - reinterpret_cast<uintptr_t>(module));
#else
		Dl_info info{};
		if (dladdr(from, &info) && info.dli_sname)
		{
			int status = 0;
			char* plain = abi::__cxa_demangle(info.dli_sname, nullptr, nullptr, &status);
			std::string name = plain ? plain : info.dli_sname;
			std::free(plain);
			return std::format("{}+{:x}", name.substr(0, name.find('(')), static_cast<const char*>(from) - static_cast<const char*>(info.dli_saddr));
		}
		return std::format("game core+{:x}", static_cast<const char*>(from) - static_cast<const char*>(info.dli_fbase));
#endif
	}

	int GameSession::statePieces() { return 3 + maxPlayers(); }

	std::string GameSession::statePieceName(uint32_t piece)
	{
		static constexpr const char* kNames[] = { "the game", "the map", "the teams" };
		return piece < 3 ? std::string(kNames[piece]) : std::format("player {}", piece - 3);
	}

	// A piece of the whole state, the bytes a save has of it but for what is each player's own: the
	// windows and messages that wait for them, the replay's messages, the game's script text, and what
	// the game core only remembers. (Found by comparing games in step, 2026-12-18: nothing else of a save differed.)
	StatePiece GameSession::statePiece(uint32_t piece)
	{
		StateStream s;
		s.piece.index = piece;
		s.piece.turn = GC.getGame().getGameTurn();
		if (piece == 0)
		{
			GC.getGame().write(&s);
			s.piece.leaveOutScriptText();
			s.piece.leaveOutReplay();
			static_assert(sizeof(TradeData) == 12 && offsetof(TradeData, m_bHidden) == 9); // (the deals')
			s.piece.clearFiller(sizeof(TradeData), 10);
			for (int p = 0; p < maxCivPlayers(); ++p) // (who is played by whom: in a save it is in the init core)
				s.Write(int(GC.getInitCore().getSlotStatus(static_cast<PlayerTypes>(p))));
		}
		else if (piece == kMapPiece)
			GC.getMap().write(&s);
		else if (piece == 2)
			for (int t = 0; t < maxTeams(); ++t)
				team(t).write(&s);
		else if (int(piece) < statePieces())
		{
			CvPlayerAI& pl = player(int(piece) - 3);
			auto& popups = const_cast<CvPopupQueue&>(pl.getPopups());
			auto& messages = const_cast<CvMessageQueue&>(pl.getGameMessages());
			auto& talks = const_cast<CvDiploQueue&>(pl.getDiplomacy());
			CvPopupQueue noPopups;
			CvMessageQueue noMessages;
			CvDiploQueue noTalks;
			const auto swapAll = [&] {
				popups.swap(noPopups);
				messages.swap(noMessages);
				talks.swap(noTalks);
			};
			swapAll();
			pl.write(&s);
			swapAll();
			s.piece.leaveOutRemembered(uint32_t(maxPlayers()));
			static_assert(sizeof(OrderData) == 16 && offsetof(OrderData, bSave) == 12); // (the cities' orders)
			s.piece.clearFiller(sizeof(OrderData), 13);
		}
		return std::move(s.piece);
	}

	// Development: OC4_MP_STATE_LOG=<file> gets a line of every piece's mark, OC4_MP_STATE_DIR=<folder>
	// the pieces themselves as text (for diff), at each check of a multiplayer game or turn of an AI
	// autoplay.
	void GameSession::writeState(const char* kind, uint32_t number)
	{
		static const char *log = std::getenv("OC4_MP_STATE_LOG"), *dir = std::getenv("OC4_MP_STATE_DIR");
		if (!log && !dir)
			return;
		std::string line = std::format("{} {}", kind, number), took;
		std::map<const void*, std::string> places;
		const auto place = [&](const void* from) {
			std::string& name = places[from];
			return name.empty() ? name = placeOf(from) : name;
		};
		for (int i = 0; i < statePieces(); ++i)
		{
			const auto begin = std::chrono::steady_clock::now();
			const StatePiece piece = statePiece(uint32_t(i));
			line += std::format(" {:016X}", piece.mark());
			took += std::format(" {:.1f}", std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - begin).count());
			if (dir)
				std::ofstream(std::filesystem::path(dir) / std::format("{}{:05}_{:02}.txt", kind, number, i), std::ios::binary) << asText(piece, place);
		}
		if (log)
			std::ofstream(log, std::ios::app | std::ios::binary) << line << "\n";
		std::printf("  state %s %u, ms by piece:%s\n", kind, number, took.c_str());
	}

	void GameSession::update()
	{
		// A multiplayer game: the host's next frame, when it has come (its orders, then one
		// update, as in every other game), else nothing yet.
		if (Net& net = Net::get(); net.active())
		{
			Net::Frame frame;
			if (Told::referee())
				Asked::answer(m_utility.orderLimits());
			if (!m_broken && net.viewsWaiting()) // (shown as they come, whatever frames do)
				showViews();
			if (net.shown() && Diplomacy::tablesCame()) // (what the score board and the Foreign Advisor say of the leaders)
			{
				m_utility.gameInterface().setDirty(Score_DIRTY_BIT, true);
				m_utility.gameInterface().setDirty(Foreign_Screen_DIRTY_BIT, true);
			}
			if (m_broken || !net.takeFrame(frame))
				return;
			if (Net::hides() && !net.isHost())
				return viewsFrame(frame.number);
			setInterfaceTime(false);
			// A hidden game's dice: new ones from the system for each frame. The game's own have 32 bits, which could be worked out from
			// what a player sees of them, or from a save that got out.
			if (Net::hides())
			{
				std::random_device dice;
				throwDice(dice(), dice());
			}
			net.setInFrame(true);
			const bool healing = Net::isHeal(frame);
			const std::vector<int> back = Net::seatsBack(frame);
			std::vector<int> ordered; // (a hidden game's, already shown what came of it)
			// (a player who comes back into the game has another, older one: only the host's state counts there)
			if (!frame.stateOnly)
			{
				for (const int seat : back)
					if (seat >= 0 && seat < maxCivPlayers())
					{
						GC.getInitCore().setSlotStatus(static_cast<PlayerTypes>(seat), SS_TAKEN);
						player(seat).updateHuman();
					}
				for (const auto& command : frame.commands)
					if (command.empty() || command[0] != Net::kHealOrder)
					{
						const Told::As as(OrderCheck::seatOf(command));
						stamp("order kind %d seat %d%s", int(command[0]), OrderCheck::seatOf(command), command.size() >= 9 && int(command[5]) == int(GAMEMESSAGE_TURN_COMPLETE) ? " end" : "");
						m_utility.runCommand(command);
						m_utility.pumpMessages();
					}
				m_utility.pumpMessages();
				// (who gave an order sees at once what came of it: the update can take long, with the others' moves in it. Not of a turn's end, of
				// which there is nothing to see)
				if (Net::hides() && !healing)
				{
					for (const auto& command : frame.commands)
						if (!(command.size() >= 9 && command[0] == std::byte(Command::Message) && command[5] == std::byte(GAMEMESSAGE_TURN_COMPLETE)))
							ordered.push_back(OrderCheck::seatOf(command));
					if (!ordered.empty())
					{
						setInterfaceTime(true);
						sendViews(ordered);
						setInterfaceTime(false);
						for (const int seat : ordered) // (and soon again, for what the update makes of it)
							m_viewDue[seat] = {};
					}
				}
				// (as CvGame::updateTurnTimer, when the time is up: every turn under way ends)
				if (!frame.between && m_clock.frame(GC.getGame().getGameTurn(), [] { return GC.getGame().getMaxTurnLen(); }))
					for (int p = 0; p < maxPlayers(); ++p)
						if (player(p).isAlive() && player(p).isTurnActive())
							player(p).setEndTurn(true);
				const double from = timesNow();
				GC.getGame().update();
				// (a hidden game while every player waits: nobody has a frame to see, so the others' turns go on without waiting for the next one)
				while (Net::hides() && !healing && playersWait() && timesNow() - from < 100)
				{
					m_utility.pumpMessages();
					std::random_device dice;
					throwDice(dice(), dice());
					GC.getGame().update();
				}
				if (timesNow() - from > 5)
					stamp("update %.1f", timesNow() - from);
			}
			if (healing)
				heal(frame.number, back);
			if (frame.watchState && net.isHost()) // (watchers who begin with this frame: the host's state after it, as a heal's)
			{
				const std::vector<std::byte> state = makeSave().bytes();
				std::vector<std::byte> all = m_clock.bytes();
				all.insert(all.end(), state.begin(), state.end());
				net.sendWatchState(frame.number, all);
			}
			net.setInFrame(false);
			if (m_broken)
				return;
			setInterfaceTime(true);
			if (Net::hides())
			{
				std::vector<int> rest;
				for (const auto& command : frame.commands)
					if (const int seat = OrderCheck::seatOf(command); healing || !std::ranges::count(ordered, seat))
						rest.push_back(seat);
				sendViews(rest);
			}
			// (the map, the largest piece, once a turn, and once a minute should a turn last; the others in turn)
			if (frame.number % Net::kPieceEvery == 0 && !Net::hides()) // (a hidden game's players have nothing to compare them with)
			{
				const uint32_t round = frame.number / Net::kPieceEvery;
				const bool map = std::exchange(m_mapCheckedTurn, GC.getGame().getGameTurn()) != GC.getGame().getGameTurn() || round % 450 == 0;
				const uint32_t others = uint32_t(statePieces()) - 1;
				net.checkPiece(frame.number, statePiece(map ? kMapPiece : round % others == kMapPiece ? others : round % others), !m_modGameCore);
			}
			const bool check = frame.number % Net::kChecksumEvery == 0;
			net.executed(frame.number, check ? GC.getGame().calculateSyncChecksum() : 0);
			// (development, to find where the games of one out of sync part: OC4_MP_LOG=<file> gets
			// each frame's orders and each check's checksum, OC4_MP_CHECK_SCRIPT=<file.py> runs at
			// each check, OC4_MP_FRAME telling it which)
			if (static const char* path = std::getenv("OC4_MP_LOG"); path && (check || !frame.commands.empty()))
				if (FILE* f = std::fopen(path, "a"))
				{
					std::fprintf(f, "frame %u turn %d slice %d", frame.number, GC.getGame().getGameTurn(), GC.getGame().getTurnSlice());
					if (check)
						std::fprintf(f, " checksum %08X (%s)", unsigned(GC.getGame().calculateSyncChecksum()), net.status().c_str());
					for (const auto& command : frame.commands)
						std::fprintf(f, " [kind %d, %zu bytes]", int(command.empty() ? 0 : uint8_t(command[0])), command.size());
					std::fprintf(f, "\n");
					std::fclose(f);
				}
			if (static const char* script = std::getenv("OC4_MP_CHECK_SCRIPT"); script && check)
			{
				_putenv_s("OC4_MP_FRAME", std::to_string(frame.number).c_str());
				const auto bytes = readWholeFile(script);
				m_python.run(std::string(reinterpret_cast<const char*>(bytes.data()), bytes.size()));
			}
			if (check)
				writeState("f", frame.number);
			return;
		}
		m_utility.pumpMessages();
		m_utility.setUpdating(true);
		GC.getGame().update();
		m_utility.setUpdating(false);
		m_utility.watchEnd();
	}

	void GameSession::setupMultiplayer(const std::vector<int>& humans, int seat)
	{
		// (the seat is what the host said: CvGame::setActivePlayer looks it up with no check)
		if (seat < int(NO_PLAYER) || seat >= maxCivPlayers()) // (no seat: a game that only hosts, Server)
			throw std::runtime_error("multiplayer: the host gave a seat the game does not have");
		m_utility.noteOwed();
		Diplomacy::forgetTables();
		CvInitCore& ic = GC.getInitCore();
		ic.setType(GAME_MP_LOAD);
		const bool oneByOne = !ic.getMPOption(MPOPTION_SIMULTANEOUS_TURNS); // (a single player's save, a new game's too)
		for (int p = 0; p < maxCivPlayers(); ++p)
		{
			const bool human = std::ranges::find(humans, p) != humans.end();
			const SlotStatus status = ic.getSlotStatus(static_cast<PlayerTypes>(p));
			if (human)
				ic.setSlotStatus(static_cast<PlayerTypes>(p), SS_TAKEN);
			else if (status == SS_TAKEN || status == SS_OPEN)
				ic.setSlotStatus(static_cast<PlayerTypes>(p), SS_COMPUTER);
			player(p).updateHuman();
		}
		GC.getGame().setActivePlayer(static_cast<PlayerTypes>(seat));
		// (the mods' scripts draw from Python's random module too: the same numbers in every game)
		seedScripts();
		// A single player's game goes round the players one by one (CvPlayer::setTurnActive), and in its save the round is
		// at the host. With all turns at once nobody would come after them: the friends, and the computer players, would
		// miss this turn, the very first in a new game. So they get it now, beside the host's, as they would have got it in
		// their round: before the option is set, with which a turn's beginning also counts the cities' (which the end of
		// the last turn has done here).
		if (oneByOne)
		{
			int last = -1;
			for (int p = 0; p < maxPlayers(); ++p)
				if (player(p).isAlive() && player(p).isTurnActive())
					last = p;
			for (int p = last + 1; last >= 0 && p < maxPlayers(); ++p)
				if (player(p).isAlive())
					player(p).setTurnActive(true);
		}
		ic.setMPOption(MPOPTION_SIMULTANEOUS_TURNS, true);
		// The turns' time limit, the host's choice: counted here (TurnClock.h), not by the game core, whose own has
		// four slices a second in mind and would be over eight times as fast.
		ic.setMPOption(MPOPTION_TURN_TIMER, false);
		const int timer = Net::get().patience().timer;
		const bool timed = timer >= 0 && timer < GC.getNumTurnTimerInfos();
		if (timed)
			ic.setTurnTimer(static_cast<TurnTimerTypes>(timer));
		m_clock.start(timed);
		// What the others' orders are checked with, the same in every game.
		OrderLimits limits;
		limits.players = GC.getMAX_PLAYERS();
		limits.teams = GC.getMAX_TEAMS();
		limits.width = GC.getMap().getGridWidth();
		limits.height = GC.getMap().getGridHeight();
		limits.knownMessages = !m_modGameCore;
		{
			const py::object gc = py::module_::import("CvPythonExtensions").attr("CyGlobalContext")();
			const auto count = [&](const char* name) { return py::hasattr(gc, name) ? gc.attr(name)().cast<int>() : -1; };
			limits.techs = count("getNumTechInfos");
			limits.units = count("getNumUnitInfos");
			limits.buildings = count("getNumBuildingInfos");
			limits.projects = count("getNumProjectInfos");
			limits.processes = count("getNumProcessInfos");
			limits.religions = count("getNumReligionInfos");
			limits.corporations = count("getNumCorporationInfos");
			limits.victories = count("getNumVictoryInfos");
			limits.events = count("getNumEventInfos");
			limits.specialists = count("getNumSpecialistInfos");
			limits.hurries = count("getNumHurryInfos");
			limits.emphasizes = count("getNumEmphasizeInfos");
			limits.promotions = count("getNumPromotionInfos");
			limits.automates = count("getNumAutomateInfos");
			limits.builds = count("getNumBuildInfos");
			limits.espionageMissions = count("getNumEspionageMissionInfos");
			limits.civics = count("getNumCivicInfos");
			limits.civicOptions = count("getNumCivicOptionInfos");
			limits.bonuses = count("getNumBonusInfos");
			limits.options = count("getNumPlayerOptionInfos");
			limits.improvements = count("getNumImprovementInfos");
			limits.routes = count("getNumRouteInfos");
		}
		m_utility.setOrderLimits(limits);
		Net::get().setOrderCheck([limits](int from, const Net::Bytes& order) -> std::string_view {
			static_assert(Net::kHealOrder == std::byte(Command::Heal));
			if (!order.empty() && (Command(uint8_t(order[0])) == Command::MakeAI || Command(uint8_t(order[0])) == Command::Heal))
				return "only the host's to give";
			return OrderCheck::problem(order, from, limits);
		});
		setInterfaceTime(true); // (from now on, between frames)
		// A hidden game's players see the new turn, and can move, before the computer players' first moves: on a huge map those take a third
		// of a second, and are shown as they come.
		m_utility.onTurnBegan = [this] {
			if (!Net::hides() || !Net::get().isHost() || m_broken)
				return;
			setInterfaceTime(true);
			sendViews({});
			setInterfaceTime(false);
		};
	}

	void GameSession::seedScripts()
	{
		if (Net::hides()) // (nobody has to stay in step with the referee)
			return void(m_python.run(std::format("import random\nrandom.seed({})\n", std::random_device{}())));
		m_python.run(std::format("import random\nrandom.seed({})\n", GC.getInitCore().getSyncRandSeed() ^ unsigned(GC.getGame().getGameTurn())));
	}

	// After a frame with Command::Heal, in every game: the host's whole state, the bytes a save has,
	// put in place of this game's while it is played. In the host's too: then what a save does not
	// keep is alike as well. What is each player's own stays (takeGame).
	void GameSession::heal(uint32_t frame, const std::vector<int>& back)
	{
		Net& net = Net::get();
		const auto begin = std::chrono::steady_clock::now();
		std::vector<std::byte> state;
		const PlayerTypes me = GC.getGame().getActivePlayer();
		const int turn = GC.getGame().getGameTurn();
		try
		{
			if (net.isHost())
			{
				if (m_beforeState)
					m_beforeState();
				// (no OnPreSave and no script data: nothing is saved here, and the scripts play on)
				state = makeSave().bytes();
				std::vector<std::byte> all = m_clock.bytes(); // (no save has the turn's time left)
				all.insert(all.end(), state.begin(), state.end());
				if (!Net::hides())
					net.sendState(frame, all);
				else // (whoever is back gets all it may know: a change of nothing, which fits whatever it has)
					for (const int seat : back)
					{
						m_views[seat].clear();
						Told::enters(seat, false);
					}
			}
			else
			{
				state = net.takeState(frame);
				m_clock.take(state);
			}
			takeGame(state);
		}
		catch (const std::exception& e)
		{
			std::printf("  multiplayer: healing failed at frame %u: %s\n", frame, e.what());
			std::fflush(stdout);
			if (net.isHost())
				m_brokenState = std::move(state);
			// (the game starts again from these: the seat is ours, not the host's)
			GC.getInitCore().setActivePlayer(me);
			GC.getInitCore().setGameTurn(turn);
			m_broken = true;
			return;
		}
		net.healed(frame);
		const double seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - begin).count();
		std::lock_guard lock(m_healedMutex);
		m_healed.turn = GC.getGame().getGameTurn();
		m_healed.seconds = seconds;
		if (back.empty())
			++m_healed.times;
		m_healed.back.insert(m_healed.back.end(), back.begin(), back.end());
		std::printf("  multiplayer: %s at frame %u, turn %d, in %.2f s (%zu bytes)\n", back.empty() ? "healed" : "players back, all alike", frame,
			m_healed.turn, seconds, state.size());
		std::fflush(stdout);
	}

	std::vector<std::byte> GameSession::viewFor(int seat)
	{
		Told::enters(seat, true); // (first: it takes what waits for them out of the game, or they would have it twice)
		const SaveFile view = playerView(makeSave(), seat);
		m_views[seat] = flat(view);
		return view.bytes();
	}

	// Who gave an order sees at once what came of it, and everybody a turn that begins. The others follow one at a time, so that many players
	// on a large map do not hold each other up: each view takes the referee some time.
	void GameSession::sendViews(const std::vector<int>& ordered)
	{
		using Clock = std::chrono::steady_clock;
		const auto now = Clock::now();
		Told::gather();
		Asked::minds();
		std::vector<int> teams;
		for (int p = 0; p < MAX_CIV_PLAYERS; ++p)
			teams.push_back(int(CvPlayerAI::getPlayerNonInl(static_cast<PlayerTypes>(p)).getTeam()));
		Net::get().setTeams(std::move(teams));
		const bool turnBegins = std::exchange(m_viewTurn, GC.getGame().getGameTurn()) != GC.getGame().getGameTurn();
		std::vector<int> due;
		int next = -1;
		for (const int seat : Net::get().present())
			if (const auto before = m_views.find(seat); before != m_views.end())
			{
				if (!turnBegins && Net::get().framesBehind(seat) > 20) // (not yet done with what they have: later, all at once)
					m_viewDue[seat] = now;
				else if (turnBegins || before->second.empty() || std::ranges::count(ordered, seat))
					due.push_back(seat);
				else if (m_viewDue[seat] <= now && (next < 0 || m_viewDue[seat] < m_viewDue[next]))
					next = seat;
			}
		if (next >= 0)
			due.push_back(next);
		if (due.empty())
			return;
		const auto ms = [](Clock::time_point from) { return std::chrono::duration<double, std::milli>(Clock::now() - from).count(); };
		SaveFile whole; // (all that a view takes from a save: it reads the rest from the game)
		whole.modFolder = m_modFolder;
		MemoryStream init;
		GC.getInitCore().write(&init);
		whole.initCore = std::move(init.data());
		static const bool check = std::getenv("OC4_CHECK_VIEWS") != nullptr;
		const std::vector<std::byte> game = check ? flat(makeSave()) : std::vector<std::byte>();
		stamp("whole %.1f", ms(now));
		for (const int seat : due)
			if (const auto before = m_views.find(seat); before != m_views.end())
			{
				const auto at = Clock::now();
				std::vector<std::byte> view = flat(playerView(whole, seat));
				const double viewMs = ms(at);
				std::vector<std::byte> told = Told::take(seat);
				if (view == before->second && told.empty())
					continue;
				const auto change = view == before->second ? std::vector<std::byte>() : packed(stateDelta(before->second, view));
				const double all = ms(at);
				if (!Net::get().sendView(seat, ++m_viewNumber, change, told.empty() ? told : packed(told)))
				{
					Told::untake(seat, std::move(told));
					continue;
				}
				before->second = std::move(view);
				stamp("view seat %d turn %d active %d making %.1f all %.1f bytes %zu told %zu", seat, GC.getGame().getGameTurn(), int(player(seat).isTurnActive()), viewMs, ms(at), change.size(), told.size());
				std::printf("  view %u to seat %d, turn %d: %zu bytes, change %zu, %.1f ms (%.1f making it)\n", m_viewNumber, seat, GC.getGame().getGameTurn(), before->second.size(), change.size(), all, viewMs);
			}
		// (OC4_CHECK_VIEWS=1: making them has left the game as it was)
		if (check && flat(makeSave()) != game)
			std::printf("ERROR: the views changed the referee's own game\n");
		m_viewCost = ms(now) / double(due.size());
		const auto again = Clock::now() + std::chrono::milliseconds(int(100 + 4 * m_viewCost * double(m_views.size())));
		for (const int seat : due)
			m_viewDue[seat] = again;
	}

	// Whether every player there is has ended the turn.
	bool GameSession::playersWait() const
	{
		if (GC.getGame().getGameState() == GAMESTATE_OVER)
			return false;
		bool any = false;
		for (int p = 0; p < maxCivPlayers(); ++p)
			if (player(p).isAlive() && player(p).isHuman())
			{
				any = true;
				if (player(p).isTurnActive())
					return false;
			}
		return any;
	}

	void GameSession::showViews()
	{
		using Clock = std::chrono::steady_clock;
		const auto ms = [](Clock::time_point from) { return std::chrono::duration<double, std::milli>(Clock::now() - from).count(); };
		Net& net = Net::get();
		if (const auto changes = net.takeViews(); !changes.empty())
		{
			auto at = Clock::now();
			std::vector<std::byte>& mine = m_views[-1];
			size_t size = 0;
			std::vector<std::byte> told;
			bool changed = false;
			for (const auto& [change, words] : changes)
			{
				size += change.size() + words.size();
				if (!change.empty())
					mine = applyDelta(mine, unpacked(change)), changed = true;
				if (const auto more = words.empty() ? words : unpacked(words); !more.empty())
					told.insert(told.end(), more.begin(), more.end());
			}
			const double unpack = ms(at);
			at = Clock::now();
			if (changed)
			{
				// (the game core moves on to the next unit as an order is done; here it is seen by what became of the selected one)
				Interface& ui = m_utility.gameInterface();
				const auto state = [&]() -> std::vector<int> {
					const CvUnit* u = ui.getHeadSelectedUnit();
					const CvSelectionGroup* group = u ? u->getGroup() : nullptr;
					return group ? std::vector<int>{ int(u->getOwner()), u->getID(), u->getX(), u->getY(), int(u->canMove()), int(u->hasMoved()), int(u->isWaiting()), group->getLengthMissionQueue() } : std::vector<int>();
				};
				const auto before = state();
				takeGame(unflat(mine, m_modFolder));
				if (const auto now = state(); !before.empty() && now != before && ui.getCycleSelectionCounter() == 0)
					ui.setCycleSelectionCounter(1);
			}
			Told::play(told, m_utility.gameInterface(), m_utility.diplomacy());
			Asked::applyMinds();
			// (what the advisers ask the leaders the referee answers; and the scripts' own clock, which CvGame::update has: BUG's
			// reminders at the turn's start go by it)
			m_python.run("import oc4referee\noc4referee.update()\n");
			stamp("taken turn %d active %d unpack %.1f took %.1f after-order %d", GC.getGame().getGameTurn(), int(player(int(GC.getGame().getActivePlayer())).isTurnActive()), unpack, ms(at), 0);
			timesShown = m_shown = true;
			std::printf("  shown %zu views at frame %u, turn %d: %zu bytes came, %.1f ms to unpack, %.1f ms to take, %d ms after the last order\n", changes.size(), m_frameSeen, GC.getGame().getGameTurn(), size, unpack, ms(at), net.sinceOrder());
		}
		setInterfaceTime(true);
	}

	void GameSession::viewsFrame(uint32_t frame)
	{
		m_frameSeen = frame;
		Net::get().executed(frame, 0);
		if (static const char* script = std::getenv("OC4_MP_CHECK_SCRIPT"); script && frame % Net::kChecksumEvery == 0)
		{
			_putenv_s("OC4_MP_FRAME", std::to_string(frame).c_str());
			const auto bytes = readWholeFile(script);
			m_python.run(std::string(reinterpret_cast<const char*>(bytes.data()), bytes.size()));
		}
	}

	void GameSession::takeGame(const std::vector<std::byte>& state) { takeGame(SaveFile::parse(state)); }

	void GameSession::takeGame(const SaveFile& save)
	{
		const PlayerTypes me = GC.getGame().getActivePlayer();
		// (each player's windows, messages and talks that wait: this game's own)
		struct Own
		{
			CvPopupQueue popups;
			CvMessageQueue messages;
			CvDiploQueue talks;
		};
		std::vector<Own> own{ size_t(maxPlayers()) };
		const auto swapOwn = [&] {
			for (int p = 0; p < maxPlayers(); ++p)
			{
				const_cast<CvPopupQueue&>(player(p).getPopups()).swap(own[size_t(p)].popups);
				const_cast<CvMessageQueue&>(player(p).getGameMessages()).swap(own[size_t(p)].messages);
				const_cast<CvDiploQueue&>(player(p).getDiplomacy()).swap(own[size_t(p)].talks);
			}
		};
		swapOwn();
		m_utility.gameInterface().beforeReplaced();
		m_utility.dropMessages(); // (made by the game that is replaced)
		m_utility.setGameInitializing(true);
		resetGame();
		readInitCore(save);
		readGame(save, "the host's game");
		if (static const char* fail = std::getenv("OC4_MP_HEAL_FAIL"); fail) // (development)
			throw std::runtime_error("OC4_MP_HEAL_FAIL");
		GC.getInitCore().setActivePlayer(me); // (not the game's: it would clear the selection)
		m_utility.noteOwed(); // (what players are owed, as the host counts it: makeSave)
		swapOwn();
		for (Own& o : own) // (the host's)
		{
			for (CvPopupInfo* info : o.popups)
				delete info;
			for (CvDiploParameters* talk : o.talks)
				delete talk;
		}
		seedScripts();
		m_mapCheckedTurn = -1;
		m_utility.setGameInitializing(false);
		m_utility.setGameActive(true);
		m_utility.gameInterface().afterReplaced();
	}

	void GameSession::beginAutoPlay(int turns)
	{
		CvGame& game = GC.getGame();
		m_autoPlay = {};
		m_autoPlay.turn = game.getGameTurn();
		m_autoPlay.endTurn = m_autoPlay.turn + turns;

		// Nobody gives orders: other humans (hotseat saves, whose open slots count as
		// human) become AI players.
		CvInitCore& ic = GC.getInitCore();
		for (int p = 0; p < maxCivPlayers(); ++p)
			if (p != ic.getActivePlayer() && player(p).isHuman())
				ic.setSlotStatus(static_cast<PlayerTypes>(p), SS_COMPUTER);

		// Through Python, as autoplay scripts do: mods that let each player autoplay (AND2
		// and its relatives) changed the DLL function to take the player first, and the
		// Python binding follows the DLL's own signature.
		// (not when the player watches a game of AI players: nobody has to be taken out of it)
		const std::string active = std::to_string(ic.getActivePlayer()), count = std::to_string(turns);
		if (!m_utility.watch().on() && !m_python.run("import CvPythonExtensions\n"
						  "_game = CvPythonExtensions.CyGame()\n"
						  "try:\n"
						  "    _game.setAIAutoPlay(" + count + ")\n"
						  "except TypeError:\n"
						  "    _game.setAIAutoPlay(" + active + ", " + count + ")\n"
						  "del _game\n"))
			throw std::runtime_error("CyGame.setAIAutoPlay failed");

		std::printf("  turn  alive cities   pop  units  checksum     ms\n");
		m_autoPlay.turnStart = std::chrono::steady_clock::now();
		m_autoPlay.cpuStart = threadCpuSeconds();
	}

	bool GameSession::autoPlayDone() const
	{
		CvGame& game = GC.getGame();
		return m_autoPlay.stalled || game.getGameTurn() >= m_autoPlay.endTurn || game.getGameState() == GAMESTATE_OVER;
	}

	bool GameSession::stepAutoPlay()
	{
		CvGame& game = GC.getGame();
		m_utility.pumpMessages();
		m_utility.setUpdating(true);
		game.update();
		m_utility.setUpdating(false);
		++m_autoPlay.updates;
		if (game.getGameTurn() == m_autoPlay.turn)
		{
			if (++m_autoPlay.sinceTurn == 100000)
			{
				std::printf("  stalled: turn %d does not end; active player %d\n", m_autoPlay.turn, game.getActivePlayer());
				for (int p = 0; p < maxPlayers(); ++p)
					if (player(p).isAlive() && player(p).isTurnActive())
						std::printf("    player %d has the turn: human %d, units %d, cities %d\n", p, player(p).isHuman(), player(p).getNumUnits(),
							player(p).getNumCities());
				m_autoPlay.stalled = true;
			}
			return false;
		}
		m_autoPlay.sinceTurn = 0;
		const auto now = std::chrono::steady_clock::now();
		int cities = 0, units = 0, alive = 0, pop = 0;
		for (int p = 0; p < maxPlayers(); ++p)
		{
			CvPlayerAI& pl = player(p);
			if (!pl.isAlive())
				continue;
			++alive;
			cities += pl.getNumCities();
			units += pl.getNumUnits();
			pop += pl.getTotalPopulation();
		}
		std::printf("  %4d  %5d %6d %5d %6d  %08X %6.0f\n", game.getGameTurn(), alive, cities, pop, units,
			static_cast<unsigned>(game.calculateSyncChecksum()), std::chrono::duration<double, std::milli>(now - m_autoPlay.turnStart).count());
		writeState("t", uint32_t(game.getGameTurn()));
		m_autoPlay.turnStart = std::chrono::steady_clock::now();
		m_autoPlay.turn = game.getGameTurn();
		return true;
	}

	void GameSession::endAutoPlay()
	{
		std::printf("  (%lld game updates, %.2fs CPU)\n", m_autoPlay.updates, threadCpuSeconds() - m_autoPlay.cpuStart);
	}

	std::vector<std::byte> GameSession::stateBytes()
	{
		return makeSave().bytes();
	}

	std::vector<std::byte> GameSession::stateToCompare() { return flat(makeSave()); }

	void GameSession::writeView(int player, const std::filesystem::path& path)
	{
		using Clock = std::chrono::steady_clock;
		const auto ms = [](Clock::time_point from) { return std::chrono::duration<double, std::milli>(Clock::now() - from).count(); };
		auto at = Clock::now();
		const SaveFile whole = makeSave();
		const double wholeMs = ms(at);
		SaveFile view;
		double best = 1e9;
		for (int i = 0; i < 5; ++i)
		{
			at = Clock::now();
			view = playerView(whole, player);
			best = (std::min)(best, ms(at));
		}
		at = Clock::now();
		const auto small = packed(flat(view));
		const double packMs = ms(at);
		const std::string mark = md5Hex(flat(view).data(), flat(view).size());
		std::printf("  view of player %d at turn %d: whole %zu bytes (%zu packed) in %.1f ms; view %zu bytes (%zu packed) in %.1f ms, packing %.1f ms; mark %s\n", player, GC.getGame().getGameTurn(),
			flat(whole).size(), packed(flat(whole)).size(), wholeMs, flat(view).size(), small.size(), best, packMs, mark.c_str());
		view.write(path);
	}

	std::vector<std::byte> GameSession::saveBytes()
	{
		return gameToSave().bytes();
	}

	void GameSession::saveGame(const std::filesystem::path& path)
	{
		if (Net::get().active() && Net::get().shown() && !forTests("OC4_SAVE_SHOWN")) // (the tests look into what a player has)
			throw std::runtime_error("the referee keeps this game");
		gameToSave().write(path);
	}

	SaveFile GameSession::gameToSave()
	{
		// (saved while the AI plays for the player: the save of any other game, the player's)
		const Utility::PlayersSlot slot(m_utility);
		CvEventReporter::getInstance().preSave(); // Python "OnPreSave"

		SaveFile save = makeSave();

		// Script data: CvAppInterface.onSave() returns a pickle string.
		std::vector<byte> pickled;
		if (m_python.callFunction("CvAppInterface", "onSave", nullptr, &pickled))
			save.pythonData.assign(reinterpret_cast<const char*>(pickled.data()), pickled.size());
		return save;
	}

	// All of a save but the scripts' data.
	SaveFile GameSession::makeSave()
	{
		SaveFile save;
		save.modFolder = m_modFolder;
		MemoryStream init;
		GC.getInitCore().write(&init);
		save.initCore = std::move(init.data());

		// The original engine's order: game, map, teams, players, statistics.
		MemoryStream data;
		unsigned int parts[5];
		GC.getGame().write(&data);
		parts[0] = data.GetPosition();
		GC.getMap().write(&data);
		parts[1] = data.GetPosition();
		for (int t = 0; t < maxTeams(); ++t)
			team(t).write(&data);
		parts[2] = data.GetPosition();
		// (a multiplayer game's: for a player who joins, a game that is healed, and the save it starts from
		// again. What players are owed goes in the players' own lists of popups and talks, as every game
		// counts it: the save has nothing but these lists to say it with, and each game's own differ.)
		const bool told = Net::get().active();
		for (int p = 0; p < maxPlayers(); ++p)
		{
			CvPopupQueue popups;
			CvDiploQueue talks;
			std::vector<CvPopupInfo*> madePopups;
			std::vector<CvDiploParameters*> madeTalks;
			auto& ownPopups = const_cast<CvPopupQueue&>(player(p).getPopups());
			auto& ownTalks = const_cast<CvDiploQueue&>(player(p).getDiplomacy());
			if (told && p < maxCivPlayers())
			{
				Utility::owedLists(p, popups, talks, madePopups, madeTalks);
				ownPopups.swap(popups);
				ownTalks.swap(talks);
			}
			player(p).write(&data);
			if (told && p < maxCivPlayers())
			{
				ownPopups.swap(popups);
				ownTalks.swap(talks);
				for (CvPopupInfo* popup : madePopups)
					delete popup;
				for (CvDiploParameters* talk : madeTalks)
					delete talk;
			}
		}
		parts[3] = data.GetPosition();
		CvEventReporter::getInstance().writeStatistics(&data);
		parts[4] = data.GetPosition();
		save.gameData = std::move(data.data());
		// (compare with --probe-save when a game core reads its saves back differently)
		std::printf("  save: init core %zu, game %u, map %u, teams %u, players %u, statistics %u bytes\n", save.initCore.size(), parts[0],
			parts[1] - parts[0], parts[2] - parts[1], parts[3] - parts[2], parts[4] - parts[3]);

		save.engineData = m_engineData;
		return save;
	}

	namespace
	{
		// A mod's DLL has its own data layout; the original engine restarts into the mod,
		// the host can only ask for the right --mod.
		void checkMod(const std::filesystem::path& path, const SaveFile& save, const std::string& modFolder)
		{
			if (_stricmp(save.modFolder.c_str(), modFolder.c_str()) != 0)
				throw std::runtime_error(path.filename().string() + " belongs to " +
					(save.modFolder.empty() ? std::string("the unmodded game") : "mod \"" + save.modFolder + "\"") + ", running " +
					(modFolder.empty() ? std::string("without a mod") : "mod \"" + modFolder + "\""));
		}
	}

	void GameSession::checkNewGame(const NewGameSettings& settings)
	{
		if (!m_utility.isDescFileName(settings.mapScript.c_str()))
			setupInitCore(settings);
	}

	void GameSession::checkSave(const std::filesystem::path& path) const { checkMod(path, SaveFile::read(path), m_modFolder); }

	void GameSession::loadGame(const std::filesystem::path& path, bool fromHost)
	{
		const SaveFile save = SaveFile::read(path);
		checkMod(path, save, m_modFolder);
		if (fromHost && Net::hides())
			m_views[-1] = flat(save);

		m_utility.setGameInitializing(true);
		m_utility.engine().resetFogOfWar(); // (the fog of war's stack of the game before, its debug mode's, gone)
		readInitCore(save);
		CvInitCore& ic = GC.getInitCore();
		switch (ic.getType())
		{
		case GAME_SP_NEW:
		case GAME_SP_SCENARIO: ic.setType(GAME_SP_LOAD); break;
		case GAME_MP_NEW:
		case GAME_MP_SCENARIO: ic.setType(GAME_MP_LOAD); break;
		case GAME_HOTSEAT_NEW:
		case GAME_HOTSEAT_SCENARIO: ic.setType(GAME_HOTSEAT_LOAD); break;
		case GAME_PBEM_NEW:
		case GAME_PBEM_SCENARIO: ic.setType(GAME_PBEM_LOAD); break;
		default: break;
		}
		m_python.setMapScriptModule(std::string(CvString(ic.getMapScriptName()).GetCString()));

		readGame(save, path.filename().string());
		// A save doesn't keep OpenCiv4's Great Wall: it is laid again for the city with the wonder,
		// along the borders as they are now.
		m_utility.engine().resetGreatWalls({}, true);

		// CvGame::read picks the active player of single player games; for hotseat and
		// other multiplayer types the engine does: the human whose turn it is. The DLL then
		// sends the user profile's options to the active player, as in the original (the
		// saved ones are overwritten: the profile's are the player's, in every game).
		if (GC.getGame().getActivePlayer() == NO_PLAYER)
		{
			int chosen = NO_PLAYER;
			for (int p = 0; p < maxCivPlayers() && chosen == NO_PLAYER; ++p)
				if (player(p).isHuman() && player(p).isTurnActive())
					chosen = p;
			for (int p = 0; p < maxCivPlayers() && chosen == NO_PLAYER; ++p)
				if (player(p).isHuman())
					chosen = p;
			if (chosen != NO_PLAYER)
				GC.getGame().setActivePlayer(static_cast<PlayerTypes>(chosen));
		}

		// Script data back to Python: CvAppInterface.onLoad((pickle,)).
		// (the host's game for a player who comes back has none, for nothing is saved there, and CvAppInterface.onLoad tells
		// the scripts of a loaded game only with some: BUG's alerts, which begin with it, then failed each turn. So the
		// pickle of '', what the game's own onSaveGame saves)
		const std::string& scripts = save.pythonData.empty() && fromHost ? std::string("S''\np0\n.") : save.pythonData;
		void* args[] = { PyString_FromStringAndSize(scripts.data(), Py_ssize_t(scripts.size())) };
		m_python.callFunction("CvAppInterface", "onLoad", m_python.MakeFunctionArgs(args, 1));
		m_python.callFunction("CvAppInterface", "preGameStart", nullptr); // after "OnLoad", as the original engine

		m_engineData = save.engineData;
		// Older turn-zero saves may have written the default rank table, with player 0
		// in every position. Leave an already initialized table and score history alone.
		const py::object scriptGame = py::module_::import("CvPythonExtensions").attr("CyGame")();
		if (maxCivPlayers() > 1 && scriptGame.attr("getRankPlayer")(0).cast<int>() == scriptGame.attr("getRankPlayer")(1).cast<int>())
			GC.getGame().updateScore(true);

		m_utility.setGameInitializing(false);
		m_utility.setGameActive(true);
	}

	void GameSession::readGame(const SaveFile& save, const std::string& name)
	{
		MemoryStream data(save.gameData);
		GC.getGame().read(&data);
		GC.getMap().read(&data);
		for (int t = 0; t < maxTeams(); ++t)
			team(t).read(&data);
		for (int p = 0; p < maxPlayers(); ++p)
			player(p).read(&data);
		CvEventReporter::getInstance().readStatistics(&data);
		if (std::getenv("OC4_SPIKE_PLACES") && (data.overrun() || data.GetSizeLeft() != 0))
		{
			// (where the reading went astray, against the places the view wrote: tools/spike/places.py)
			MemoryStream again(save.gameData);
			const auto at = [&](const std::string& what) { std::printf("  read %s at %zu\n", what.c_str(), save.gameData.size() - size_t(again.GetSizeLeft())); };
			GC.getGame().read(&again), at("map");
			GC.getMap().read(&again), at("team 0");
			for (int t = 0; t < maxTeams(); ++t)
				team(t).read(&again);
			for (int p = 0; p < maxPlayers(); ++p)
				at("player " + std::to_string(p)), player(p).read(&again);
			at("statistics");
		}
		if (data.overrun() || data.GetSizeLeft() != 0)
			throw std::runtime_error(name + ": game data does not match this game core (wrong mod or DLL?)");
	}

	void GameSession::readInitCore(const SaveFile& save)
	{
		// The original engine reads a save's staging room into the "loaded" CvInitCore (the
		// load screen shows it) as well as the game's own; mods read the rest of their saves
		// according to the loaded one (AND2: the DLL revision that wrote it).
		GC.getLoadedInitCore().init(NO_GAMEMODE); // (first use: allocates its arrays)
		for (CvInitCore* ic : { &GC.getLoadedInitCore(), &GC.getInitCore() })
		{
			MemoryStream init(save.initCore);
			ic->read(&init);
			if (init.overrun() || init.GetSizeLeft() != 0)
				throw std::runtime_error("the save's game setup does not match this game core (wrong mod or DLL?)");
		}
	}

	void GameSession::probeSave(const std::filesystem::path& path)
	{
		const SaveFile save = SaveFile::read(path);
		std::printf("save %s: version %d, mod \"%s\", init core %zu bytes, game data %zu bytes, python %zu bytes\n",
			path.filename().string().c_str(), save.version, save.modFolder.c_str(), save.initCore.size(), save.gameData.size(),
			save.pythonData.size());

		readInitCore(save);
		std::printf("  init core: read all %zu bytes\n", save.initCore.size());

		MemoryStream data(save.gameData);
		const auto step = [&](const char* what, const auto& fn) {
			const unsigned before = data.GetPosition();
			fn();
			std::printf("  %-10s %8u bytes, now at %8u%s\n", what, data.GetPosition() - before, data.GetPosition(),
				data.overrun() ? " OVERRUN" : "");
		};
		step("game", [&] { GC.getGame().read(&data); });
		step("map", [&] { GC.getMap().read(&data); });
		step("teams", [&] {
			for (int t = 0; t < maxTeams(); ++t)
				team(t).read(&data);
		});
		step("players", [&] {
			for (int p = 0; p < maxPlayers(); ++p)
				player(p).read(&data);
		});
		std::printf("  %u bytes left\n", data.GetSizeLeft());
		{
			const unsigned at = data.GetPosition();
			step("statistics", [&] { CvEventReporter::getInstance().readStatistics(&data); });
			std::printf("  %u bytes left\n", data.GetSizeLeft());
			data.SetPosition(at);
		}

		std::printf("  next ints:");
		const unsigned at = data.GetPosition();
		for (int i = 0; i < 24; ++i)
		{
			int v = 0;
			data.Read(&v);
			std::printf(" %d", v);
		}
		std::printf("\n");
		data.SetPosition(at);
	}
}
