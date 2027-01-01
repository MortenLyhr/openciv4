#pragma once

// Multiplayer over TCP, as a lockstep: every player's orders (the game core's messages, the
// talks' events and deals, the players' options) go to the host, which puts them in numbered
// frames and sends each frame to everyone, itself included. Every game runs the orders of a
// frame and then one game update, so all of them stay the same game; now and then each one
// tells the host its checksum of the game, and the host compares them.
//
// Joining is loading the host's save: the host sends the file it loaded, each player loads it,
// and then all of them make the same players human (setupGame).

#include "StatePiece.h"

#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <deque>
#include <filesystem>
#include <functional>
#include <future>
#include <map>
#include <memory>
#include <mutex>
#include <condition_variable>
#include <optional>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

#include "mods/ModMark.h"

namespace oc4::host
{
	class Net
	{
	public:
		using Bytes = std::vector<std::byte>;

		struct Frame
		{
			uint32_t number = 0;
			std::vector<Bytes> commands;
			std::vector<std::pair<int, uint32_t>> from; // (of each whose it was, the seat, and that player's number for it)
			bool between = false;   // (one of a hidden game's for an order alone, between two that count the time)
			bool stateOnly = false; // (a player back in the game: its first frame brings the host's whole state, with the orders run)
			bool watchState = false; // (the host's: after it, its state goes to the watchers who begin with it: sendWatchState)
		};

		// For how long a player whose link broke is awaited, and the votes that end it sooner
		// (LostPlayers::Rules): the host's, told to all.
		struct Patience
		{
			int minutes = 5, percent = 50;
			int timer = -1; // the turns' time limit (of CIV4TurnTimerInfo.xml; -1 none: TurnClock.h)
		};

		// What a player who joins gets: the seat, the human seats, the game.
		struct Welcome
		{
			int seat = -1;
			std::vector<int> humans;
			Bytes save;
			std::map<std::string, bool> options; // the host's mod options that bear on the game (setOptions)
			uint64_t key = 0;     // this player's own, to get the seat again whoever else asks for it
			uint32_t serial = 0, epoch = 0; // the orders had from this seat so far; how often the game has changed hosts
			bool running = false; // the game is being played: the player comes (back) into it
			Patience patience;
		};

		// What the host tells the players of the game itself, outside the frames.
		enum class Notice : uint32_t
		{
			Waiting = 1, // players are gone and awaited: the votes needed, then of each the seat, 1 when it is back and loads
						 // the game, the seconds left (-1: no end) and its votes; nobody (any more): nothing, the game goes on
			Retired = 2, // these seats are the AI's from now on, the game goes on
			HostQuit = 3, // the host saved the game and ended it
			Rehost = 4,  // the host starts the game again from a save: join it again
			Resync = 5,  // ... because a game had become another than the host's
			Apart = 6,   // a game is another than the host's, and starting it again did not help
			Vote = 8,    // who hosts is voted on: the seat that is to, who asked, the votes needed, the seconds left, 1 when it has
						 // passed and is being done, the yeses, then who has answered; nothing: over
			NoMove = 9,  // the hosting stays where it is: the seat that was to, why (MoveEnd, or a HostVote::State + 100), the seats it is about
			Paused = 10, // a player has paused the game (1, the seat), or let it go on (0, the seat; -1: it is not paused)
			Room = 7,    // the host waits for the players of a new game (the map's seed): for one who looks for another
		};
		struct Told
		{
			Notice what = Notice::Waiting;
			std::vector<int> seats;
		};

		static Net& get();

		// The games this player has been in (the map's seed, the seat), the latest first: a host gives the same
		// seat again. And the host's own game, to find it by.
		using Seats = std::vector<std::pair<uint32_t, int>>;
		void setKnownSeats(Seats seats) { m_knownSeats = std::move(seats); }
		void setGame(uint32_t mapSeed) { m_mapSeed = mapSeed; }
		void setPatience(Patience patience) { m_patience = patience; }
		Patience patience() const { return m_patience; }

		// What both sides must have alike: the rules (tools/rules-mark.cmake) and the mod, whole
		// (mods/ModMark.h: read as the game starts, for the files may be replaced while it runs). A
		// player with others is refused, and told which.
		void setIdentity(std::string rules, std::string mod, std::shared_future<oc4::mods::ModMark> files = {})
		{
			m_rules = std::move(rules);
			m_mod = std::move(mod);
			m_modFiles = std::move(files);
		}
		// This game's own copy of the mod (nothing in it when it plays none).
		oc4::mods::ModMark modFiles() const { return m_modFiles.valid() ? m_modFiles.get() : oc4::mods::ModMark{}; }

		// Options of a mod that the game core asks for while a turn runs: every game then has to get the
		// same answer, whatever its player has chosen. The host's, set before welcome(), count for all.
		void setOptions(std::map<std::string, bool> options) { m_options = std::move(options); }
		std::optional<bool> option(const std::string& id) const;

		bool active() const { return m_active; }
		bool isHost() const { return m_host; }

		// The host: the port, then the others as they come (meanwhile `waiting` now and then, with
		// how many have come; it says false to give up), then their seats and the game.
		// (onlyHere: players reach it through a program of this computer, the Tailscale helper, and
		// nobody on the network around it does)
		void listen(uint16_t port, bool onlyHere = false);
		struct NotAllowed : std::runtime_error // (the player said no to the starter's question)
		{
			NotAllowed() : std::runtime_error("multiplayer: not allowed") {}
		};
		void acceptPlayers(int count, const std::function<bool(int)>& waiting = {});
		void welcome(const std::vector<int>& seats, const std::vector<int>& humans, const Bytes& save);
		// A player who joins: the host's address ("name:port") and the seat it had in this game
		// before, if any, with the key it got for it (it gets it again when it is free), then the host's answer (blocking;
		// "multiplayer: rehost" thrown when the host starts the game again instead: join again).
		void join(const std::string& address, int wantedSeat = -1, uint64_t key = 0);
		Welcome awaitWelcome();
		// The host: what each player's orders are checked with before they go into a frame: why one
		// may not ("" it may), by the seat whose link it came over. (Set before start(); called on
		// the links' threads.)
		void setOrderCheck(std::function<std::string_view(int seat, const Bytes& order)> check) { m_orderCheck = std::move(check); }
		// The frames begin (the host makes them from now on).
		void start();
		// The others are gone (the host left, or this game ends): no more frames.
		void stop();
		// Gives up a join under way or a welcome waited for, from another thread: join or
		// awaitWelcome then throws at once.
		void cancelJoin();

		// An order of this player: to the host, for the next frame.
		void submit(Bytes command);
		// The game's next frame, when there is one (the game thread).
		bool takeFrame(Frame& frame);
		// A hidden game: how many frames behind a player is (the host's), and whether a view waits to be shown (a player's).
		int framesBehind(int seat);
		bool viewsWaiting() const;
		size_t framesWaiting() const; // ... that have come and not been taken
		// A frame done; every kChecksumEvery-th with the game's checksum. (An odd number: the
		// checksum looks at one of four parts of the game, by the turn slice, which goes up by one
		// a frame. An even one would meet the same one or two parts each time.)
		static constexpr uint32_t kChecksumEvery = 31;
		static_assert(kChecksumEvery % 2 == 1);
		// A host with no player of its own (Server.h): no player takes the game over should it be lost, it is awaited.
		void setServer() { m_server = true; }
		void letGo();
		// ... and what it knows its players by, kept with the game: started again, it gives each their own seat (after welcome()).
		std::map<int, uint64_t> seatMarks() const;
		void setSeatMarks(const std::map<int, uint64_t>& marks);
		void executed(uint32_t frame, int checksum);
		// ... and, at every kPieceEvery-th, a piece of the whole state, before executed() of that frame:
		// the host compares its mark with the players'. When one differs it sends its own piece to that
		// player, whose game writes down what is not the same and tells the host, which writes it down
		// too (setReportFolder).
		// (strict: a difference there counts as a game apart. Not with a mod's own game core, which may
		// write what is each player's own: then only its checksum decides, as in the original.)
		static constexpr uint32_t kPieceEvery = 4;
		// Healing a game that has become another than the host's. The host asks for it (requestHeal, a
		// frame's order as any other, so all games do it after the same frame); at that frame it gives
		// its state to all (sendState), and the players' next takeFrame waits until it has come
		// (takeState). healed(): the checks begin anew from that frame on.
		static constexpr std::byte kHealOrder{ 7 }; // (Command::Heal)
		void requestHeal();
		bool healing() const { return m_healing; }
		static bool isHeal(const Frame& frame);
		void sendState(uint32_t frame, const Bytes& state);
		Bytes takeState(uint32_t frame);
		void healed(uint32_t frame);
		void checkPiece(uint32_t frame, StatePiece piece, bool strict);
		// A hidden game (docs/referee-plan.md): only the referee, its host, plays it. The players get frames without orders, and what
		// each may know (PlayerView.h) as changes, one after the other. The host's to say (ServerSettings::secret), in its welcome.
		static bool hides();
		static void setHides(bool on);
		bool shown() const { return hides() && !m_host; } // (this one is a player of such a game)
		bool sendView(int seat, uint32_t number, const Bytes& change, const Bytes& told); // (false: this player is not in the game now)
		std::vector<std::pair<Bytes, Bytes>> takeViews(); // (each the changes and what is told, Told.h; packed, or empty)
		// ... and a player asks the referee what only it can say (Asked.h): the answer, or none in time or without a link.
		struct Question
		{
			int seat = -1;
			uint32_t number = 0;
			Bytes words;
		};
		std::optional<Bytes> ask(const Bytes& question, int milliseconds = 3000);
		// ... without waiting: the question's number (0: there is no link), and whether its answer has come (an empty one: they do not say).
		uint32_t askSoon(const Bytes& question);
		bool takeAnswer(uint32_t number, Bytes& words);
		void forget(uint32_t number);
		std::optional<Bytes> waitAnswer(uint32_t number, int milliseconds);
		std::vector<Question> takeQuestions();
		void answer(const Question& question, const Bytes& words);
		int sinceOrder(); // milliseconds since the first order given after the last call (-1: none)
		// A player's: how long the last order took to come back in a frame of the host's, and so on average, in
		// milliseconds (-1: none yet; the host's own orders go nowhere). For the player's statistics.
		struct OrderTime
		{
			int last = -1, usual = -1;
		};
		OrderTime orderTime() const { return { m_orderTook, m_orderUsual }; }
		// Looks whether an order was given or has come back since the last call (the game's loop calls it every round,
		// so the times are right to within a round). Here and not where orders are sent and taken: that file is part of
		// the rules' mark, and this is no rule.
		void watchOrders()
		{
			const uint32_t now = uint32_t(std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count());
			std::lock_guard lock(m_mutex);
			if (m_host)
				return;
			if (int32_t(m_serial - m_orderSeen) < 0 || m_serial - m_orderSeen > 64) // (another game, or a long time unwatched)
				m_orderTimes.clear();
			else
				for (uint32_t serial = m_orderSeen + 1; int32_t(m_serial - serial) >= 0; ++serial)
					m_orderTimes.push_back({ serial, now });
			m_orderSeen = m_serial;
			while (m_orderTimes.size() > 64)
				m_orderTimes.pop_front();
			uint32_t back = 0;
			for (const Member& m : m_roster)
				if (m.seat == m_seat)
					back = m.serial;
			while (!m_orderTimes.empty() && int32_t(back - m_orderTimes.front().first) >= 0)
			{
				if (m_orderTimes.front().first == back)
				{
					const int took = int(now - m_orderTimes.front().second);
					m_orderTook = took;
					m_orderUsual = m_orderUsual < 0 ? took : (m_orderUsual * 7 + took + 4) / 8;
					if (back % 64 == 0) // (in the log now and then, for a report of a slow game)
						std::printf("  multiplayer: an order came back after %d ms, usually %d ms\n", took, int(m_orderUsual));
				}
				m_orderTimes.pop_front();
			}
		}
		bool apartNow() const { return m_apart; } // (this game is not the host's any more, and is being made so again)
		void setReportFolder(std::filesystem::path folder) { m_reportFolder = std::move(folder); }
		// How a piece is called, and where in the game core something was written (set once, before start()).
		void setPieceWords(std::function<std::string(uint32_t)> name, std::function<std::string(const void*)> place)
		{
			m_pieceName = std::move(name);
			m_place = std::move(place);
		}
		// While a frame's orders run: the game core's own messages then are every game's.
		bool inFrame() const { return m_inFrame; }
		void setInFrame(bool in) { m_inFrame = in; }

		// The host: players whose link broke (the game is the host's to pause, or to give their
		// seats to the AI in a frame of their own).
		std::vector<int> takeLostSeats();
		// A ping every second over each link, from now on: a link that hears nothing for 8 s counts as broken (Net.cpp,
		// timeoutSeconds), and a host sends nothing else when no frames go out: paused, or the game over. A host who
		// lets the players in with acceptPlayers pings already, and so does every player; once is enough.
		void startPinging();
		// The host: no frames while paused (every game stands still, the links kept alive).
		void setPaused(bool paused) { m_paused = paused; }
		bool paused() const { return m_paused; }
		// Any player may pause the game, and let it go on: the host gathers who asked for which (takePauseAsked),
		// its own player too, and tells all (Notice::Paused).
		void requestPause(bool on);
		std::vector<std::pair<int, bool>> takePauseAsked();
		// How long a message takes to each player and back, in milliseconds (-1: not known yet), as the host measures it
		// once a second and tells all; and whether the game waits for that player's computer, whose frames are behind
		// the others'. The host's own row has 0: every message goes through the host, so between two players it is the sum.
		struct Ping
		{
			int seat = -1, ms = -1;
			bool waited = false;
		};
		std::vector<Ping> pings() const;
		// The host, while the game is played: a player who came to the port, and the seat it gets: its own
		// again, else one whose player is gone (nobody else is let in). One that has no game gets it from
		// welcomeBack, loads it, and is ready then (takeReady); one whose link only broke is ready at once.
		struct Came
		{
			int seat = -1;
			bool needsGame = false;
			std::string name; // (a server's: what the player is called)
			bool watcher = false; // (no seat: welcomeWatchers)
		};
		std::optional<Came> pollReturning();
		// Watchers (docs/spectator-plan.md): links without a seat, which see the game and have no say in it. The host's: never
		// waited for and never among the players; each has its own queue, and one that falls too far behind is let go (it comes
		// again, and so skips to the game as it is then). A watcher is welcomed with the game now, begins with the host's whole
		// state after the next frame (sendWatchState, by the game thread), and gets every frame after, with all orders.
		static constexpr size_t kWatchersMost = 8;
		void welcomeWatchers(const std::vector<int>& humans, const Bytes& save);
		void sendWatchState(uint32_t frame, const Bytes& state);
		size_t watchers() const;
		// A watcher's own program: it gives no orders, follows no other host, and leaves when its game is not the host's any more.
		void setWatcher(bool on) { m_watcher = on; }
		bool watcher() const { return m_watcher; }
		bool outOfStep() const { return m_outOfStep; }
		void welcomeBack(int seat, const std::vector<int>& humans, Bytes save);
		std::vector<int> takeReady();
		// Into the game again: a frame's order that all games take the host's state, the returned ones' first frame,
		// and that these seats are people's (again).
		void letIn(const std::vector<int>& seats);
		// These seats are the AI's: what their players may still send is no longer theirs to order.
		void retire(const std::vector<int>& seats);
		static std::vector<int> seatsBack(const Frame& frame); // (... who come back with it)
		// The seats whose players are there, the host's own not among them; the votes they sent (from, for the AI to play which).
		std::vector<int> present() const;
		std::vector<std::pair<int, int>> takeVotes();
		void vote(int seat);
		// A player: the link to the host is broken. It is made again by itself, as long as this is so; `hopeless`: no more.
		bool away() const { return m_away; }
		bool hopeless() const { return m_hopeless; }
		// The host lost: another player goes on as host, for every game has all of it. The host tells the players
		// who they are, the order in which they would take over, and how each can be reached (the roster). One who
		// cannot reach the host, nor anyone before them in that order, opens the game to the others after a while
		// (`open`: on a thread of the links', may take long; false: not possible) and is the host then, the game
		// standing still until it is known who is there (gathering). The others find them by the roster. As long as
		// nothing has gone on, the host before counts: it is tried on, and followed again if it is there after all.
		// Once the game has gone on (the epoch), that host, should it have been cut off only, is told to join.
		void setTakeOver(uint16_t port, std::string name, std::function<bool(uint16_t)> open);
		static bool relayed();            // (all links go through a server's lobby, which says who hosts: Door::relay)
		bool open(uint16_t port, bool onlyHere); // (listen, while a player)
		enum class Change { None, TakeOver, Follow };
		Change change() const { return m_change; }
		void takeOver(); // (both on the game's thread, no frame being run)
		void follow();
		bool gathering() const { return m_gathering; }
		int hostSeat() const { return m_hostSeat; }
		std::vector<int> retired() const; // the seats the AI has, as the last host had it
		std::vector<std::string> addresses() const; // where this game can be found again, the likeliest first
		std::string address() const;      // a player's: the host's
		uint16_t ownPort() const { return m_ownPort; }
		const std::string& ownName() const { return m_ownName; }
		int seat() const { return m_seat; }
		uint64_t key() const { return m_key; }
		// Another player hosts by a vote (HostVote.h), everyone there. A player asks for a seat, or answers; the host
		// gathers what all say, its own words too (takeMoveSaid).
		struct MoveSaid
		{
			int from = -1, seat = -1; // (seat: to host; -1: an answer to the vote under way)
			bool yes = true;
		};
		void askMove(int seat);
		void answerMove(bool yes);
		std::vector<MoveSaid> takeMoveSaid();
		// The host, once the vote has passed: the one who is to host opens the game, then everybody tries to reach it
		// there, while the game goes on. Only when all can does the game stand still and the hosting move: the
		// host is a player from then on, as after a takeover. Else nothing has changed, and stepMove says why, once.
		enum class MoveEnd { CannotOpen = 1, CannotReach, Late, Left };
		struct NotMoved
		{
			MoveEnd why;
			std::vector<int> seats;
		};
		void beginMove(int seat);
		std::optional<NotMoved> stepMove();
		bool moved() const { return m_moved; } // (this one hosts by such a move, and the others are on their way)
		bool moving() const { return m_moveStage > 0; }
		// What a player says to others, also while the game stands still: to the host, which gives it to all.
		struct Said
		{
			int from = -1, target = -1;
			std::string text; // (UTF-8)
		};
		void say(Said said);
		void setTeams(std::vector<int> bySeat); // (a hidden game's host: what is said to a team goes to nobody else's program)
		std::vector<Said> takeSaid();
		// The host: tells every player; a player: what the host told, oldest first.
		void notify(Notice what, const std::vector<int>& seats = {});
		// The host: true when a player's game was found to be another than its own since last asked.
		// (held back a moment, until what differs has been written down)
		bool takeApart();
		std::optional<Told> takeNotice();
		bool hasNotice() const;
		// For the window's caption: the players, a game out of sync, a lost host.
		std::string status() const;

	private:
		struct Link;
		Net() = default;
		uintptr_t reach(const std::string& address, int tries);
		Bytes hello(int wantedSeat) const;
		void greet(uintptr_t socket, int wantedSeat);
		void readMessages(Link& link);
		void takeBack(Link& link, const Bytes& payload);
		void takeRoster(const Bytes& payload);
		void tellRoster();
		struct Reply;
		Reply tryAt(const std::string& address);
		std::vector<std::string> before(bool all) const; // (the players' addresses who would take over before this one, or all of them)
		int rank() const;                                // (-1: this one cannot)
		void seekLoop();
		void seek();
		void seekFormer();
		void invite();
		void followRole();
		void runMoveJobs();
		void moveMessage(Link* from, const Bytes& payload);
		void giveUpMove();
		void closeOpened();
		struct Member;
		std::vector<Member> rosterNow() const; // (the host's, m_mutex held)
		static void putRoster(Bytes& b, uint32_t epoch, const std::vector<Member>& roster);
		bool invited(const Bytes& payload, uintptr_t socket);
		std::vector<Link*> links() const;
		void readLoop(Link& link);
		std::unique_ptr<Link> knock();           // the host: the next player who said who they are, if one has
		std::string refusal(const Bytes& hello) const;
		void produceLoop();
		void broadcast(uint8_t type, const Bytes& payload);
		void deliver(Frame frame);
		void compareChecksums(); // (the host, m_mutex held)
		void sendPiece();        // (the host: the piece found to differ, to the player it differs for)
		void foundApart();       // (m_mutex held)
		void pieceFromHost(const Bytes& payload);
		void writeReport(const std::string& text, int seat) const;
		void lose(Link& link);
		void gone(Link& link); // (m_mutex held)
		void pingLoop();
		void tellPings();

		struct Knock
		{
			uintptr_t socket;
			std::chrono::steady_clock::time_point until;
			std::string from; // (its address, as the network has it)
			int seat = -1;    // (a server's: the seat its lobby has given it, and the player's name)
			std::string name;
			bool watcher = false; // (the lobby said "watch <n> <name>")
		};
		std::atomic<bool> m_active = false, m_host = false, m_running = false, m_inFrame = false;
		uintptr_t m_listener = ~uintptr_t(0);
		std::vector<std::unique_ptr<Link>> m_links; // the host's: one per other player; a player's: the host
		struct Watcher;
		std::vector<std::shared_ptr<Watcher>> m_watchers; // the host's (m_mutex)
		void feedWatchers(uint8_t type, const Bytes& payload, uint32_t after = 0); // (m_mutex held: those who play, begun before `after`)
		bool m_watcher = false;
		std::atomic<bool> m_outOfStep = false;     // a watcher's: its game is not the host's any more
		std::map<uint32_t, uint32_t> m_hostSums, m_ownSums; // ... the checksums to compare
		std::vector<Knock> m_knocks;             // the host's: links that have not said who they are yet
		std::string m_rules, m_mod;
		std::shared_future<oc4::mods::ModMark> m_modFiles;
		std::map<std::string, bool> m_options;
		std::string m_refused;                   // a player's: why the host refused it
		std::atomic<bool> m_apart = false, m_healing = false;
		std::map<uint32_t, Bytes> m_states;      // a player's: the host's, by the frame it is of
		uint32_t m_healedFrame = 0;              // the host's: checks of earlier frames no longer count
		std::vector<std::unique_ptr<Link>> m_gone;  // the host's: players who left before the game began
		std::condition_variable m_orderCame; // (to the producer: m_pending has one)
		std::thread m_producer;
		std::thread m_pinger;                    // every link told "still here" each second
		std::atomic<bool> m_pinging = false;
		std::atomic<bool> m_cancelJoin = false;
		std::atomic<bool> m_paused = false;
		std::deque<Told> m_notices;              // a player's: what the host told, not taken yet
		Seats m_knownSeats;
		uint32_t m_mapSeed = 0;
		Patience m_patience;
		std::string m_address;                   // a player's: the host's
		bool m_server = false;
		int m_seat = -1;                         // ... its own, and the key it has for it
		uint64_t m_key = 0;
		std::atomic<bool> m_away = false, m_hopeless = false;
		std::chrono::steady_clock::time_point m_awaySince;
		std::thread m_seeker;                    // makes a broken link again, or finds who hosts now
		std::map<std::string, std::chrono::steady_clock::time_point> m_skip; // (the seeker's: not tried again before)
		std::atomic<bool> m_skipNone = false;    // (the hosting has moved: all are tried at once)
		std::atomic<Change> m_change = Change::None;
		std::atomic<bool> m_gathering = false;
		std::atomic<int> m_hostSeat = -1;
		std::atomic<uint32_t> m_epoch = 0;
		uint16_t m_ownPort = 0;                  // where this player would host, and under which name (none: its address as the host sees it)
		std::string m_ownName;
		std::function<bool(uint16_t)> m_open;
		std::unique_ptr<Link> m_found;           // who is to be followed (none: nobody, the host given up) ...
		Bytes m_foundBack;                       // ... what it answered, unless it came by itself, and where it is
		std::string m_foundAt;
		std::map<int, std::string> m_former;     // the hosts before this one
		std::vector<Knock> m_invited;
		std::chrono::steady_clock::time_point m_nextInvite;
		struct Member
		{
			int seat = -1;
			uint32_t state = 0;                  // (kThere, kGone, kTheAIs)
			uint32_t serial = 0;                 // its last order in a frame
			uint64_t mark = 0;                   // its key's
			std::string address;
		};
		std::vector<Member> m_roster;            // a player's: all the human seats but the host's first, by the host's word
		std::atomic<bool> m_rosterOld = false;   // the host's: to be told anew
		std::atomic<int> m_moveStage = 0;        // the host's: 1 it opens, 2 all try to reach it, 3 the last frames are run, 4 all go there
		int m_moveSeat = -1;
		uint32_t m_moveCount = 0;
		std::map<int, bool> m_moveDone;          // (who has said how the stage went)
		std::chrono::steady_clock::time_point m_moveUntil;
		std::vector<MoveSaid> m_moveSaid;
		struct MoveJob
		{
			uint32_t what, id;
			std::string address;
		};
		std::deque<MoveJob> m_moveJobs;          // (the seeker's: opening and reaching may take long)
		std::atomic<bool> m_moved = false;       // the change of hosts under way was agreed on: the one before is not looked for
		int m_movedFrom = -1;
		uint32_t m_ownFramed = 0;                // the host's: its own last order in a frame
		uint32_t m_lastFrame = ~0u;              // the last that came or was made
		std::atomic<uint32_t> m_orderAt = 0;     // (spike: sinceOrder)
		std::deque<std::pair<uint32_t, uint32_t>> m_orderTimes; // a player's orders on their way: the number, when seen given (m_mutex; watchOrders)
		uint32_t m_orderSeen = 0;                // the last order watchOrders has seen given
		std::atomic<int> m_orderTook = -1, m_orderUsual = -1;
		bool m_stateFirst = false;               // a player's: nothing is run before the host's state has come
		uint32_t m_serial = 0;                   // a player's: its orders counted, and the last ones kept for a link made again
		std::deque<std::pair<uint32_t, Bytes>> m_sent;
		struct Seat
		{
			uint64_t mark = 0;                   // what its key is known by (markOf)
			uint32_t serial = 0, framed = 0;     // the last order had from there, and the last in a frame
			bool retired = false;                // the AI's: no order is taken
			std::string address;                 // where it would host
			bool before = false;                 // (its player was in this game before the server started again)
		};
		std::map<int, Seat> m_seats;             // the host's: the other players'
		std::vector<int> m_ready, m_letIn;
		std::vector<std::pair<int, int>> m_votes;
		std::vector<int> m_teams; // (by seat: setTeams)
		std::vector<Said> m_said;
		std::vector<std::pair<int, bool>> m_pauseAsked;
		std::vector<Ping> m_pings;
		std::optional<std::chrono::steady_clock::time_point> m_stalled; // (the host's: no frame since then, for one's computer is behind)
		bool m_rehost = false;                   // a player's: told to join again while it waited for the welcome

		mutable std::mutex m_mutex;
		std::condition_variable m_answered;
		uint32_t m_question = 0;
		std::map<uint32_t, std::optional<Bytes>> m_answers; // (those waited for, and those asked for later)
		std::vector<Question> m_questions;
		std::function<std::string_view(int, const Bytes&)> m_orderCheck;
		struct Order
		{
			Bytes bytes;
			int seat;
			uint32_t serial;
		};
		std::vector<Order> m_pending;            // the host's: orders for the next frame
		std::deque<Frame> m_frames;              // frames to run
		uint32_t m_nextFrame = 0;                // the host's: the next frame's number
		uint32_t m_executed = 0;                 // frames this game has run
		struct Check
		{
			uint32_t frame;
			bool piece; // (a piece's mark, else the game core's checksum)
			uint64_t value;
		};
		std::vector<Check> m_checksums; // the host's own, by frame
		struct Theirs
		{
			int seat;
			Check check;
		};
		std::vector<Theirs> m_theirs;            // the host's: the players' not yet compared
		std::vector<int> m_lostSeats;
		std::string m_problem;                   // out of sync, a lost link
		void chain(uint64_t mark);
		uint64_t m_chain = 0;
		int m_chainTurn = -1, m_toldTurn = -1;
		uint32_t m_matched = 0;                  // the host's: checksums and pieces that agreed
		struct Kept
		{
			uint32_t frame;
			StatePiece piece;
		};
		std::deque<Kept> m_pieces;               // this game's last ones
		bool m_strict = true;
		int m_pieceSeat = -1;                    // the host's: whose piece differs ...
		Bytes m_pieceOut;                        // ... and what is to be sent there
		bool m_asked = false, m_reported = false;
		std::chrono::steady_clock::time_point m_apartSince;
		std::deque<std::string> m_orders;        // the last orders run, for the report
		std::filesystem::path m_reportFolder;
		std::function<std::string(uint32_t)> m_pieceName;
		std::function<std::string(const void*)> m_place;
		std::deque<Welcome> m_welcomes;
	};
}
