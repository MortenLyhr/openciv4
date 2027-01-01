#include "Server.h"

#include "CvGameCoreDLL.h"
#include "CvGameAI.h"
#include "CvGlobals.h"
#include "CvInitCore.h"
#include "CvPlayerAI.h"

#include "Door.h"
#include "GameFont.h"
#include "CvInfos.h"

#include "GameSession.h"
#include "LostPlayers.h"
#include "PlayerView.h"
#include "PythonHost.h"
#include "Utility.h"

#include <atomic>
#include <chrono>
#include <cstdio>
#include <format>
#include <fstream>
#include <future>
#include <iostream>
#include <mutex>
#include <set>
#include <thread>

#ifdef __EMSCRIPTEN__
#include <emscripten/emscripten.h>
#include <emscripten/threading.h>
// A page behind others gets its timers once a second, later once a minute, and the game of all its players would crawl. A worker's go on.
EM_ASYNC_JS(void, oc4_rest_page, (int milliseconds), {
	const clock = Module['oc4Clock'] ??= new Worker(URL.createObjectURL(new Blob(['onmessage = ({ data }) => setTimeout(() => postMessage(0), data)'], { type: 'text/javascript' })));
	await new Promise(go => { clock.onmessage = go; clock.postMessage(milliseconds); });
});
EM_JS_DEPS(oc4_referee_words, "$UTF8ToString");
EM_JS(int, oc4_unseen, (), { return document.hidden; });
EM_JS(void, oc4_referee_page, (const char* status), { Module['oc4Refereeing']?.(UTF8ToString(status)); });
#endif

namespace oc4::host
{
	namespace
	{
		enum class End { No, Stop, ForGood };
		std::atomic<End> g_end = End::No;
		std::mutex g_mutex;
		std::vector<int> g_vacated; // (seats their players gave up)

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

		std::wstring wide(const std::string& utf8)
		{
			std::wstring w(static_cast<size_t>(std::max(0, MultiByteToWideChar(CP_UTF8, 0, utf8.data(), int(utf8.size()), nullptr, 0))), L'\0');
			MultiByteToWideChar(CP_UTF8, 0, utf8.data(), int(utf8.size()), w.data(), int(w.size()));
			return w;
		}

		// BUG's alerts and its log look at the active player, whom a server does not have: only their windows and lines
		// are left out, on the server. What a handler does to the game stays: it has to be done in every game alike.
		const char* const kWithoutPlayer = R"(
try:
	import CvEventInterface
	events = CvEventInterface.getEventManager()
	screens = ('Civ4lerts', 'MoreCiv4lerts', 'autologEventManager', 'ReminderEventManager', 'StrategyOverlay')
	def ofScreens(handler):
		owner = getattr(handler, 'im_class', None)
		return getattr(owner or handler, '__module__', '') in screens
	for handlers in getattr(events, 'EventHandlerMap', {}).values():
		handlers[:] = [h for h in handlers if not ofScreens(h)]
	if hasattr(events, 'checkActivePlayerTurnStart'):
		events.checkActivePlayerTurnStart = lambda: None
		events.checkActivePlayerTurnEnd = lambda: None
except Exception, e:
	print 'server: the event handlers are as they were:', e
)";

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

	void printServerLists(const std::vector<std::filesystem::path>& mapFolders)
	{
		const auto entry = [](const char* type, const std::string& name) { return std::format("{{\"type\":{},\"name\":{}", quoted(type), quoted(name)); };
		const auto list = [&](const char* name, int count, const auto& info) {
			std::string out = std::format("\"{}\":[", name);
			for (int i = 0; i < count; ++i)
				out += (i ? "," : "") + entry(info(i).getType(), gameText(info(i).getDescription())) + "}";
			return out + "]";
		};
		std::string civs;
		for (int c = 0; c < GC.getNumCivilizationInfos(); ++c)
		{
			CvCivilizationInfo& civ = GC.getCivilizationInfo(static_cast<CivilizationTypes>(c));
			if (!civ.isPlayable())
				continue;
			std::string leaders;
			for (int l = 0; l < GC.getNumLeaderHeadInfos(); ++l)
				if (const CvLeaderHeadInfo& leader = GC.getLeaderHeadInfo(static_cast<LeaderHeadTypes>(l)); civ.isLeaders(l))
					leaders += (leaders.empty() ? "" : ",") + entry(leader.getType(), gameText(leader.getDescription())) + "}";
			civs += (civs.empty() ? "" : ",") + entry(civ.getType(), gameText(civ.getShortDescription(0))) + ",\"leaders\":[" + leaders + "]}";
		}
		std::set<std::string> maps;
		for (const std::filesystem::path& folder : mapFolders)
			for (std::error_code ec; const auto& file : std::filesystem::directory_iterator(folder, ec))
				if (file.path().extension() == ".py")
					maps.insert(file.path().stem().string());
		std::string mapList;
		for (const std::string& map : maps)
			mapList += (mapList.empty() ? "" : ",") + quoted(map);
		std::printf("server-lists {\"civs\":[%s],\"maps\":[%s],%s,%s,%s,%s}\n", civs.c_str(), mapList.c_str(),
			list("sizes", GC.getNumWorldInfos(), [](int i) -> const CvInfoBase& { return GC.getWorldInfo(static_cast<WorldSizeTypes>(i)); }).c_str(),
			list("speeds", GC.getNumGameSpeedInfos(), [](int i) -> const CvInfoBase& { return GC.getGameSpeedInfo(static_cast<GameSpeedTypes>(i)); }).c_str(),
			list("difficulties", GC.getNumHandicapInfos(), [](int i) -> const CvInfoBase& { return GC.getHandicapInfo(static_cast<HandicapTypes>(i)); }).c_str(),
			list("timers", GC.getNumTurnTimerInfos(), [](int i) -> const CvInfoBase& { return GC.getTurnTimerInfo(static_cast<TurnTimerTypes>(i)); }).c_str());
		std::fflush(stdout);
	}

	std::string gameStatus(const std::vector<int>& seats, bool paused, const std::function<const char*(int)>& state)
	{
		CvGameAI& game = GC.getGame();
		std::string say = std::format("{{\"turn\":{},\"paused\":{},\"over\":{},\"seats\":[", game.getGameTurn(), paused, game.getGameState() == GAMESTATE_OVER);
		for (size_t i = 0; i < seats.size(); ++i)
		{
			const int p = seats[i];
			say += std::format("{}{{\"seat\":{},\"score\":{},\"civ\":{},\"leader\":{},\"state\":\"{}\"}}", i ? "," : "", p, player(p).isAlive() ? game.getPlayerScore(static_cast<PlayerTypes>(p)) : 0, quoted(gameText(player(p).getCivilizationShortDescription(0))),
				quoted(gameText(GC.getLeaderHeadInfo(player(p).getLeaderType()).getDescription())), state(p));
		}
		return say + "]}";
	}

	void rest(int milliseconds)
	{
#ifdef __EMSCRIPTEN__
		if (emscripten_is_main_runtime_thread()) // (in a page, which would stand still; under Node the program has a thread of its own)
			return oc4_rest_page(milliseconds);
#endif
		std::this_thread::sleep_for(std::chrono::milliseconds(milliseconds));
	}

	bool unseen()
	{
#ifdef __EMSCRIPTEN__
		if (emscripten_is_main_runtime_thread())
			return oc4_unseen();
#endif
		return false;
	}

	int serve(GameSession& session, Utility& utility, const ServerSettings& settings, const std::function<void(const HostingStep& step)>& watch)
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

		net.setGame(settings.secret ? 0 : GC.getInitCore().getMapRandSeed()); // (it is told to the players, and the map can be made again from it)
		net.setPatience(settings.patience);
		net.setOptions(settings.options);
		net.setServer();
		if (settings.secret && !canReferee())
			throw std::runtime_error("a hidden game's referee cannot run on Windows yet");
		Net::setHides(settings.secret);
		Door* const lobby = Net::relayed() ? Door::get() : nullptr;
		if (lobby)
			net.open(1, false);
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
		session.python().run(kWithoutPlayer);
		net.start();
		net.startPinging(); // (the players come by welcome, which starts no pings: a paused or finished game sends nothing else)

		// (the program that started it says "end", or closes the input: then the game only stops, and the players wait for it)
		std::thread([] {
			Door* const door = Door::get();
			const auto next = [door](std::string& line) { return door ? door->nextOrder(line) : bool(std::getline(std::cin, line)); };
			for (std::string line; next(line);)
				if (line == "end")
				{
					g_end = End::ForGood;
					return;
				}
				else if (line.starts_with("vacant "))
				{
					std::lock_guard lock(g_mutex);
					g_vacated.push_back(std::atoi(line.c_str() + 7));
				}
			g_end = End::Stop;
		}).detach();

		LostPlayers lost({ settings.patience.minutes, settings.patience.percent });
		std::set<int> retired;
		std::vector<int> board;
		int pausedBy = -1, savedTurn = game.getGameTurn();
		std::string told;
		Time before = Clock::now(), healNext{}, toldAt{};
		bool healWanted = false;
		// Nobody's any more, or never anybody's: the AI plays them, and nobody is awaited there.
		const auto vacate = [&](const std::vector<int>& which) {
			std::vector<int> now;
			for (const int seat : which)
				if (std::ranges::find(seats, seat) != seats.end() && !retired.contains(seat))
				{
					lost.back(seat);
					utility.sendMakeAI(static_cast<PlayerTypes>(seat));
					now.push_back(seat);
				}
			if (now.empty())
				return;
			net.retire(now);
			retired.insert(now.begin(), now.end());
			net.notify(Net::Notice::Retired, now);
		};
		vacate(settings.vacant);
		for (const int seat : seats)
			if (!retired.contains(seat))
				lost.lost(seat, before);
		// The names are the game's own, as the original's players have theirs: in the save, and the same in every game.
		std::map<int, std::string> names;
		session.setBeforeState([&] {
			for (const auto& [seat, name] : std::exchange(names, {}))
				GC.getInitCore().setLeaderName(static_cast<PlayerTypes>(seat), CvWString(wide(name).c_str()));
		});
		std::printf("server: ready on port %d, %zu seats\n", settings.port, seats.size());
		std::fflush(stdout);
		bool saveOwed = false, serverAway = false;
		// The game as it is now, packed beside it: on a huge map that takes a quarter of a second, in which players' orders would wait.
		std::future<std::vector<std::byte>> packing;
		int packingTurn = 0;
		const auto packedNow = [&](bool wait) {
			if (!packing.valid() || (!wait && packing.wait_for(std::chrono::seconds(0)) != std::future_status::ready))
				return;
			const std::vector<std::byte> save = packing.get();
			if (!lobby)
				keep(settings.save, save);
			else
				saveOwed = !lobby->giveSave(packingTurn, save.data(), save.size()); // (the server away: it gets the save when it is back)
		};
		const auto keepNow = [&](bool wait) {
			packedNow(true); // (the one before first)
			if (session.broken())
			{
				if (!lobby)
					keep(settings.save, session.brokenState());
				return;
			}
			packingTurn = savedTurn;
			const auto game = std::make_shared<const SaveFile>(lobby ? session.gameToSave() : session.makeSave());
			saveOwed = false;
			try
			{
				packing = std::async(std::launch::async, [game] { return game->bytes(); });
			}
			catch (const std::system_error&) // (no thread to be had)
			{
				packing = std::async(std::launch::deferred, [game] { return game->bytes(); });
				wait = true;
			}
			packedNow(wait);
		};
		if (lobby)
		{
			lobby->stand("hosting " + std::to_string(lobby->role().hosting));
			lobby->tell(std::string("watchable ") + (Net::hides() ? "0" : "1")); // (this host can show the game to watchers: watch.go)
			keepNow(true);
		}
		bool gone = false; // (another hosts)
		Time rested = Clock::now();

		const HostingStep step = [&] {
			if (g_end != End::No || session.broken() || (lobby && !lobby->refused().empty()))
				return Hosting::Over;
			if (lobby && !lobby->role().mine())
			{
				gone = true;
				return Hosting::Over;
			}
			const Time now = Clock::now();
			const auto came = net.pollReturning();
			for (const int seat : net.takeLostSeats())
				if (!retired.contains(seat))
					lost.lost(seat, now);
			if (came && !came->watcher)
				lost.loading(came->seat, now);
			if (came && !came->watcher && !came->name.empty())
				names[came->seat] = came->name;
			if (came && came->watcher) // (docs/spectator-plan.md: the game as it is, then a frame of its own; nobody else is healed)
			{
				std::vector<int> humans;
				for (int p = 0; p < GC.getMAX_CIV_PLAYERS(); ++p)
					if (GC.getInitCore().getSlotStatus(static_cast<PlayerTypes>(p)) == SS_TAKEN)
						humans.push_back(p);
				net.welcomeWatchers(humans, session.stateBytes());
			}
			else if (came && came->needsGame)
			{
				std::vector<int> humans;
				for (int p = 0; p < GC.getMAX_CIV_PLAYERS(); ++p)
					if (p == came->seat || GC.getInitCore().getSlotStatus(static_cast<PlayerTypes>(p)) == SS_TAKEN)
						humans.push_back(p);
				net.welcomeBack(came->seat, humans, Net::hides() ? session.viewFor(came->seat) : session.stateBytes());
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
			{
				std::vector<int> vacated;
				{
					std::lock_guard lock(g_mutex);
					vacated.swap(g_vacated);
				}
				vacate(vacated);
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
			// (nor while the server is away, which every link goes through: then all are gone at once, and count as gone from when it is back)
			const bool away = lobby && lobby->lobby().away;
			if (std::exchange(serverAway, away) && !away)
				lost.fresh(now);
			const bool timed = pausedBy < 0 && !present.empty() && !away;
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
			if ((game.getGameTurn() != savedTurn || (saveOwed && !serverAway)) && !session.broken())
			{
				savedTurn = game.getGameTurn();
				keepNow(false);
			}
			packedNow(false);

			const std::string say = gameStatus(seats, pausedBy >= 0, [&](int p) { return retired.contains(p) ? "ai" : lost.has(p) ? "free" : "here"; });
			if (say != told || now - toldAt > std::chrono::seconds(10)) // (again and again: who started this program sees that it goes on)
			{
				told = say;
				toldAt = now;
				if (lobby)
					lobby->tell("status " + say);
				std::printf("server-status %s\n", say.c_str());
				std::fflush(stdout);
#ifdef __EMSCRIPTEN__
				if (emscripten_is_main_runtime_thread())
					oc4_referee_page(say.c_str());
#endif
			}
			utility.hosted.paused = pausedBy >= 0;
			utility.hosted.seats.clear();
			for (const int seat : seats)
				utility.hosted.seats.push_back({ seat, retired.contains(seat) ? 2 : lost.has(seat) ? 1 : 0 });
			net.letGo();
			return waiting == 0 ? Hosting::Idle : Hosting::On;
		};
		if (watch)
			watch(step);
		else
			for (Hosting went; (went = step()) != Hosting::Over;)
				if (went == Hosting::Idle || Clock::now() - rested > std::chrono::milliseconds(50)) // (a page has other things to do too)
				{
					rest(went == Hosting::Idle ? 3 : 0);
					rested = Clock::now();
				}
		const bool broken = session.broken();
		if (!gone)
			packedNow(true);
		if (!lobby)
			keepNow(true);
		if (g_end == End::ForGood)
		{
			net.notify(Net::Notice::HostQuit);
			std::this_thread::sleep_for(std::chrono::milliseconds(200)); // (said, before the links end)
		}
		net.stop();
		std::printf("server: ended at turn %d%s\n", game.getGameTurn(), broken ? ", the game broke off" : "");
		std::fflush(stdout);
		return gone ? 3 : broken;
	}
}
