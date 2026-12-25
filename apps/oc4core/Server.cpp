#include "Server.h"

#include "CvGameCoreDLL.h"
#include "CvGameAI.h"
#include "CvGlobals.h"
#include "CvInitCore.h"
#include "CvPlayerAI.h"

#include "GameFont.h"
#include "GameSession.h"
#include "LostPlayers.h"
#include "Utility.h"

#include <atomic>
#include <chrono>
#include <cstdio>
#include <format>
#include <fstream>
#include <iostream>
#include <set>
#include <thread>

namespace oc4::host
{
	namespace
	{
		enum class End { No, Stop, ForGood };
		std::atomic<End> g_end = End::No;

		CvPlayerAI& player(int p) { return CvPlayerAI::getPlayerNonInl(static_cast<PlayerTypes>(p)); }

		std::string quoted(const std::string& text)
		{
			std::string out = "\"";
			for (const char c : text)
				if (c == '"' || c == '\\')
					out += '\\', out += c;
				else if (static_cast<unsigned char>(c) >= ' ')
					out += c;
			return out + '"';
		}

		// (written beside it first: a program ended meanwhile leaves the one before)
		void keep(const std::filesystem::path& file, const std::vector<std::byte>& bytes)
		{
			if (file.empty())
				return;
			std::error_code ec;
			std::filesystem::create_directories(file.parent_path(), ec);
			std::filesystem::path part = file;
			part += ".part";
			bool whole = false;
			{
				std::ofstream out(part, std::ios::binary);
				out.write(reinterpret_cast<const char*>(bytes.data()), std::streamsize(bytes.size()));
				whole = bool(out.flush());
			}
			if (whole)
				std::filesystem::rename(part, file, ec);
			if (!whole || ec)
				std::printf("server: the game could not be saved\n");
		}
	}

	bool serve(GameSession& session, Utility& utility, const ServerSettings& settings)
	{
		using Time = LostPlayers::Time;
		using Clock = Time::clock;
		CvGameAI& game = GC.getGame();
		Net& net = Net::get();

		// The seats: a loaded game's people first, then the next civilizations.
		std::vector<int> seats;
		for (const bool any : { false, true })
			for (int p = 0; p < GC.getMAX_CIV_PLAYERS() && int(seats.size()) < settings.humans; ++p)
				if (player(p).isAlive() && !player(p).isBarbarian() && std::ranges::find(seats, p) == seats.end() && (any || player(p).isHuman()))
					seats.push_back(p);
		std::ranges::sort(seats);

		net.setGame(GC.getInitCore().getMapRandSeed());
		net.setPatience(settings.patience);
		net.setOptions(settings.options);
		net.setServer();
		net.listen(uint16_t(settings.port), settings.onlyHere);
		net.welcome(seats, { -1 }, {});
		std::filesystem::path players = settings.save; // (beside the save, which has the original's layout and no place for it)
		players += ".players";
		std::map<int, uint64_t> marks;
		if (std::ifstream in(players); in)
		{
			int seat = 0;
			for (uint64_t mark = 0; in >> seat >> mark;)
				marks[seat] = mark;
			net.setSeatMarks(marks);
		}
		session.setupMultiplayer(seats, NO_PLAYER);
		net.start();

		// (the program that started it says "end", or closes the input: then the game only stops, and the players wait for it)
		std::thread([] {
			std::string line;
			while (std::getline(std::cin, line) && line != "end")
				;
			g_end = std::cin ? End::ForGood : End::Stop;
		}).detach();

		LostPlayers lost({ settings.patience.minutes, settings.patience.percent });
		std::set<int> retired;
		std::vector<int> board;
		int pausedBy = -1, savedTurn = game.getGameTurn();
		std::string told;
		Time before = Clock::now(), healNext{};
		bool healWanted = false;
		for (const int seat : seats)
			lost.lost(seat, before);
		std::printf("server: ready on port %d, %zu seats\n", settings.port, seats.size());
		std::fflush(stdout);

		while (g_end == End::No && !session.broken())
		{
			const Time now = Clock::now();
			const auto came = net.pollReturning();
			for (const int seat : net.takeLostSeats())
				if (!retired.contains(seat))
					lost.lost(seat, now);
			if (came)
				lost.loading(came->seat, now);
			if (came && came->needsGame)
			{
				std::vector<int> humans;
				for (int p = 0; p < GC.getMAX_CIV_PLAYERS(); ++p)
					if (p == came->seat || GC.getInitCore().getSlotStatus(static_cast<PlayerTypes>(p)) == SS_TAKEN)
						humans.push_back(p);
				net.welcomeBack(came->seat, humans, session.stateBytes());
			}
			if (const std::vector<int> ready = net.takeReady(); !ready.empty())
			{
				net.notify(Net::Notice::Paused, { int(pausedBy >= 0), pausedBy });
				for (const int seat : ready)
				{
					lost.back(seat);
					retired.erase(seat);
				}
				net.letIn(ready);
			}
			if (const auto known = net.seatMarks(); came && known != marks && !settings.save.empty())
			{
				marks = known;
				std::ofstream out(players);
				for (const auto& [seat, mark] : marks)
					out << seat << ' ' << mark << '\n';
			}
			for (const auto& [from, seat] : net.takeVotes())
				lost.vote(from, seat);
			for (const auto& [seat, on] : net.takePauseAsked())
				if (on != (pausedBy >= 0))
				{
					pausedBy = on ? seat : -1;
					net.notify(Net::Notice::Paused, { int(on), seat });
				}
			for (const auto& said : net.takeMoveSaid()) // (nobody else hosts this game)
				if (said.seat >= 0)
					net.notify(Net::Notice::NoMove, { said.seat, int(Net::MoveEnd::CannotReach) });
			net.takeSaid();

			// (nobody's time runs while the game is paused, or while nobody is there to wait)
			const std::vector<int> present = net.present();
			const bool timed = pausedBy < 0 && !present.empty();
			if (!timed)
				lost.hold(now - before);
			before = now;
			if (const std::vector<int> due = lost.takeDue(now, present, timed); !due.empty())
			{
				for (const int seat : due)
					utility.sendMakeAI(static_cast<PlayerTypes>(seat));
				net.retire(due);
				retired.insert(due.begin(), due.end());
				net.notify(Net::Notice::Retired, due);
			}
			net.setPaused(!lost.empty() || pausedBy >= 0 || present.empty());

			std::vector<int> shown;
			for (const auto& row : lost.board(now, present, std::chrono::seconds(3), timed))
			{
				if (shown.empty())
					shown.push_back(LostPlayers::needed(int(present.size()), lost.rules().percent));
				shown.insert(shown.end(), { row.seat, int(row.loading), row.seconds, row.votes });
			}
			if (shown != board || came)
			{
				board = shown;
				net.notify(Net::Notice::Waiting, board);
			}

			// A player's game that has become another: all take this one's state (Net::requestHeal).
			healWanted = healWanted || net.takeApart();
			if (healWanted && !net.healing() && now >= healNext)
			{
				healWanted = false;
				healNext = now + std::chrono::seconds(10);
				net.requestHeal();
			}

			const size_t waiting = net.framesWaiting();
			session.update();
			if (game.getGameTurn() != savedTurn && !session.broken())
			{
				savedTurn = game.getGameTurn();
				keep(settings.save, session.stateBytes());
			}

			std::string say = std::format("{{\"turn\":{},\"paused\":{},\"over\":{},\"seats\":[", game.getGameTurn(), pausedBy >= 0, game.getGameState() == GAMESTATE_OVER);
			for (size_t i = 0; i < seats.size(); ++i)
			{
				const int p = seats[i];
				const char* state = retired.contains(p) ? "ai" : lost.has(p) ? "free" : "here";
				say += std::format("{}{{\"seat\":{},\"civ\":{},\"leader\":{},\"state\":\"{}\"}}", i ? "," : "", p, quoted(gameText(player(p).getCivilizationShortDescription(0))),
					quoted(gameText(GC.getLeaderHeadInfo(player(p).getLeaderType()).getDescription())), state);
			}
			say += "]}";
			if (say != told)
			{
				told = say;
				std::printf("server-status %s\n", say.c_str());
				std::fflush(stdout);
			}
			if (waiting == 0)
				std::this_thread::sleep_for(std::chrono::milliseconds(3));
		}
		const bool broken = session.broken();
		keep(settings.save, broken ? session.brokenState() : session.stateBytes());
		if (g_end == End::ForGood)
		{
			net.notify(Net::Notice::HostQuit);
			std::this_thread::sleep_for(std::chrono::milliseconds(200)); // (said, before the links end)
		}
		net.stop();
		std::printf("server: ended at turn %d%s\n", game.getGameTurn(), broken ? ", the game broke off" : "");
		std::fflush(stdout);
		return !broken;
	}
}
