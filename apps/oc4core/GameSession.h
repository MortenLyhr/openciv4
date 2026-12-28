#pragma once

// Starting and running a game the way the original engine drives the DLL: fill
// CvInitCore (the staging room), create game, map, teams and players, run the map
// script, place the starting units and hand out the first turn.
//
// Like everything in the host this only uses what the DLL exports.

#include <atomic>
#include <chrono>
#include <filesystem>
#include <functional>
#include <map>
#include <mutex>
#include <string>
#include <vector>

#include "NewGameSettings.h"
#include "StatePiece.h"
#include "TurnClock.h"

class CvDLLFAStarIFaceBase;

namespace oc4::host
{
	class PythonHost;
	struct SaveFile;
	class Utility;

	class GameSession
	{
	public:
		GameSession(Utility& utility, PythonHost& python) : m_utility(utility), m_python(python) {}

		// Once per process, after the XML is loaded: pathfinders and the Python "Init" event.
		void initEngine();

		void startNewGame(const NewGameSettings& settings);
		// The game left (the game menu's main menu, a load): the game core back to how it was
		// before the first game, so the next one, new or loaded, starts as it would in a new
		// process (its players, teams, map and game reset; the staging room empty).
		void endGame();
		// Throws what startNewGame would for settings it cannot start a game from (too few
		// civilizations, a leader of another civilization); it leaves the init core set up.
		void checkNewGame(const NewGameSettings& settings);
		// A scenario (mapScript a WorldBuilder save, .CivBeyondSwordWBSave): its game, players,
		// map and their things, as CvWBInterface reads them; the human the one of
		// settings.civilization (else the first playable).
		void startScenario(const NewGameSettings& settings);

		// AI plays `turns` turns (player 0 watches, as with CyGame.setAIAutoPlay);
		// onTurn runs after each new turn has begun.
		void autoPlay(int turns, const std::function<void(int turn)>& onTurn = {});
		// The same in steps, for a host that does other things in between (the map view):
		// stepAutoPlay is one engine update and tells whether a new turn began.
		void beginAutoPlay(int turns);
		// One engine update outside autoplay: the queued messages (orders), then the game.
		void update();
		bool stepAutoPlay();
		bool autoPlayDone() const;
		void endAutoPlay();

		// .CivBeyondSwordSave files, compatible with the original engine's (see SaveFile.h).
		void saveGame(const std::filesystem::path& path);
		// ... as it is now, to be written later, by any thread (SaveFile::write).
		SaveFile gameToSave();
		SaveFile makeSave(); // (all of a save but the scripts' data)
		// The game as a save has it, for a player who comes into it (nothing is saved here: no OnPreSave).
		std::vector<std::byte> stateBytes();
		std::vector<std::byte> stateToCompare(); // (the same, not packed)
		void writeView(int player, const std::filesystem::path& path); // (spike: PlayerView.h, with what it took)
		std::vector<std::byte> saveBytes(); // (a whole save, with the scripts' data: what saveGame writes)
		// A multiplayer game, after every player loaded the same save: the human seats (the rest
		// AI players), simultaneous turns, this game's own seat.
		void setupMultiplayer(const std::vector<int>& humans, int seat);
		// The seconds left of a multiplayer game's turn (TurnClock.h; -1: no limit). (any thread)
		int turnSecondsLeft() const { return m_clock.secondsLeft(); }
		void loadGame(const std::filesystem::path& path, bool fromHost = false); // (fromHost: a multiplayer game, joined)
		// A multiplayer game healed (Net.h): how often, and what the last took. (any thread)
		struct Healed
		{
			int times = 0, turn = 0;
			double seconds = 0;
			std::vector<int> back; // (the seats of players who came back into the game, for which all took the state too)
		};
		Healed healed() const
		{
			std::lock_guard lock(m_healedMutex);
			return m_healed;
		}
		std::vector<std::byte> viewFor(int seat); // (Net::hides: the game for a player who comes into it)
		// Healing failed half way: this game can only be begun again, the host's from this save (a
		// player's is empty: it joins again).
		bool broken() const { return m_broken; }
		const std::vector<std::byte>& brokenState() const { return m_brokenState; }
		// Throws what loadGame would before it changes anything: not a save, another mod's.
		void checkSave(const std::filesystem::path& path) const;
		// Mod folder recorded in saves, e.g. "Mods\Rise of Mankind\" (empty without a mod).
		// The game core is a mod's own, not OpenCiv4's (its messages may be laid out otherwise).
		void setModGameCore(bool mods) { m_modGameCore = mods; }

		// The whole state of the game in pieces, to compare with other players' games (StatePiece.h):
		// the game, the map, the teams, then each player.
		static constexpr uint32_t kMapPiece = 1;
		static int statePieces();
		static StatePiece statePiece(uint32_t piece);
		static std::string statePieceName(uint32_t piece);
		static std::string placeOf(const void* from);
		// (a server: what it changes in the game itself, just before all games take its state)
		// A player of a hidden game: whether a view was taken since this was last asked.
		bool takeShown() { return std::exchange(m_shown, false); }
		void setBeforeState(std::function<void()> change) { m_beforeState = std::move(change); }
		// (Python's, for a server's own changes to the scripts)
		PythonHost& python() { return m_python; }
		void setModFolder(std::string folder) { m_modFolder = std::move(folder); }

		// Development aid: reads a save step by step and reports where each part ends.
		void probeSave(const std::filesystem::path& path);

	private:
		void resetGame();
		// Whether the player only watches the new game: slot 0 is asked to be an AI.
		static bool watches(const NewGameSettings& s)
		{
			const auto it = s.slots.find(0);
			return it != s.slots.end() && it->second.status == SlotSetting::Status::AI;
		}
		bool setupScenarioInitCore(const NewGameSettings& s);
		void setupPlayers(const NewGameSettings& s);
		void setupInitCore(const NewGameSettings& settings);
		void activateFirstTurn();
		void readInitCore(const SaveFile& save);
		void readGame(const SaveFile& save, const std::string& name);
		void heal(uint32_t frame, const std::vector<int>& back);
		void takeGame(const std::vector<std::byte>& state);
		void takeGame(const SaveFile& save);
		void showViews();                // (a player, Net::hides: what has come)
		void viewsFrame(uint32_t frame); // (and a frame, which it has nothing to run of)
		bool playersWait() const;        // (the host)
		uint32_t m_frameSeen = 0;
		bool m_shown = false;
		void sendViews(const std::vector<int>& ordered); // (the host; whose orders have just run)
		void seedScripts();

		Utility& m_utility;
		PythonHost& m_python;
		std::string m_modFolder;
		std::function<void()> m_beforeState;
		// The engine's section of the save this game was loaded from (its signs and Great Wall lines,
		// see SaveFile.h), written back as it was by saveGame; empty for a new game (33 zeros).
		std::vector<std::byte> m_engineData;
		std::map<int, std::vector<std::byte>> m_views; // (Net::hides: what each player was shown last; a player's own)
		uint32_t m_viewNumber = 0;
		double m_viewCost = 0;
		std::map<int, std::chrono::steady_clock::time_point> m_viewDue; // (by seat)
		int m_viewTurn = -1;
		bool m_modGameCore = false;
		int m_mapCheckedTurn = -1;
		TurnClock m_clock;
		mutable std::mutex m_healedMutex;
		Healed m_healed;
		std::atomic<bool> m_broken = false;
		std::vector<std::byte> m_brokenState;
		void writeState(const char* kind, uint32_t number);

		struct AutoPlay
		{
			int turn = 0, endTurn = 0;
			long long updates = 0, sinceTurn = 0;
			bool stalled = false;
			std::chrono::steady_clock::time_point turnStart;
			double cpuStart = 0;
		} m_autoPlay;
	};
}
