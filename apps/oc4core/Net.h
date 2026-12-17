#pragma once

// Multiplayer over TCP, as a lockstep: every player's orders (the game core's messages, the
// talks' events and deals, the players' options) go to the host, which puts them in numbered
// frames and sends each frame to everyone, itself included. Every game runs the orders of a
// frame and then one game update, so all of them stay the same game; now and then each one
// tells the host its checksum of the game, and the host compares them.
//
// Joining is loading the host's save: the host sends the file it loaded, each player loads it,
// and then all of them make the same players human (setupGame).

#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <functional>
#include <future>
#include <map>
#include <memory>
#include <mutex>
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
		};

		// What a player who joins gets: the seat, the human seats, the game.
		struct Welcome
		{
			int seat = -1;
			std::vector<int> humans;
			Bytes save;
			std::map<std::string, bool> options; // the host's mod options that bear on the game (setOptions)
		};

		// What the host tells the players of the game itself, outside the frames.
		enum class Notice : uint32_t
		{
			Waiting = 1, // the game stands still: these seats' players are gone, and awaited
			Retired = 2, // these seats are the AI's from now on, the game goes on
			HostQuit = 3, // the host saved the game and ended it
			Rehost = 4,  // the host starts the game again from a save: join it again
			Resync = 5,  // ... because a game had become another than the host's
			Apart = 6,   // a game is another than the host's, and starting it again did not help
		};
		struct Told
		{
			Notice what = Notice::Waiting;
			std::vector<int> seats;
		};

		static Net& get();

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
		// before, if any (it gets it again when it is free), then the host's answer (blocking;
		// "multiplayer: rehost" thrown when the host starts the game again instead: join again).
		void join(const std::string& address, int wantedSeat = -1);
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
		size_t framesWaiting() const; // ... that have come and not been taken
		// A frame done; every kChecksumEvery-th with the game's checksum. (An odd number: the
		// checksum looks at one of four parts of the game, by the turn slice, which goes up by one
		// a frame. An even one would meet the same one or two parts each time.)
		static constexpr uint32_t kChecksumEvery = 31;
		static_assert(kChecksumEvery % 2 == 1);
		void executed(uint32_t frame, int checksum);
		// While a frame's orders run: the game core's own messages then are every game's.
		bool inFrame() const { return m_inFrame; }
		void setInFrame(bool in) { m_inFrame = in; }

		// The host: players whose link broke (the game is the host's to pause, or to give their
		// seats to the AI in a frame of their own).
		std::vector<int> takeLostSeats();
		// The host: no frames while paused (every game stands still, the links kept alive).
		void setPaused(bool paused) { m_paused = paused; }
		bool paused() const { return m_paused; }
		// The host, while a player is awaited: true once a player has come to the port again.
		bool pollReturning();
		// The host: tells every player; a player: what the host told, oldest first.
		void notify(Notice what, const std::vector<int>& seats = {});
		// The host: true when a player's game was found to be another than its own since last asked.
		bool takeApart() { return m_apart.exchange(false); }
		std::optional<Told> takeNotice();
		// For the window's caption: the players, a game out of sync, a lost host.
		std::string status() const;

	private:
		struct Link;
		Net() = default;
		void greet(uintptr_t socket, int wantedSeat);
		void readLoop(Link& link);
		std::unique_ptr<Link> knock();           // the host: the next player who said who they are, if one has
		std::string refusal(const Bytes& hello) const;
		void produceLoop();
		void broadcast(uint8_t type, const Bytes& payload);
		void deliver(Frame frame);
		void compareChecksums(); // (the host, m_mutex held)
		void lose(Link& link);
		void startPinging();
		void pingLoop();

		std::atomic<bool> m_active = false, m_host = false, m_running = false, m_inFrame = false;
		uintptr_t m_listener = ~uintptr_t(0);
		std::vector<std::unique_ptr<Link>> m_links; // the host's: one per other player; a player's: the host
		struct Knock
		{
			uintptr_t socket;
			std::chrono::steady_clock::time_point until;
		};
		std::vector<Knock> m_knocks;             // the host's: links that have not said who they are yet
		std::string m_rules, m_mod;
		std::shared_future<oc4::mods::ModMark> m_modFiles;
		std::map<std::string, bool> m_options;
		std::string m_refused;                   // a player's: why the host refused it
		std::atomic<bool> m_apart = false;
		std::vector<std::unique_ptr<Link>> m_gone;  // the host's: players who left before the game began
		std::thread m_producer;
		std::thread m_pinger;                    // every link told "still here" each second
		std::atomic<bool> m_pinging = false;
		std::atomic<bool> m_cancelJoin = false;
		std::atomic<bool> m_paused = false;
		std::deque<Told> m_notices;              // a player's: what the host told, not taken yet
		bool m_rehost = false;                   // a player's: told to join again while it waited for the welcome

		mutable std::mutex m_mutex;
		std::function<std::string_view(int, const Bytes&)> m_orderCheck;
		std::vector<Bytes> m_pending;            // the host's: orders for the next frame
		std::deque<Frame> m_frames;              // frames to run
		uint32_t m_nextFrame = 0;                // the host's: the next frame's number
		uint32_t m_executed = 0;                 // frames this game has run
		std::vector<std::pair<uint32_t, int>> m_checksums; // the host's own, by frame
		struct Theirs
		{
			int seat;
			uint32_t frame;
			int checksum;
		};
		std::vector<Theirs> m_theirs;            // the host's: the players' not yet compared
		std::vector<int> m_lostSeats;
		std::string m_problem;                   // out of sync, a lost link
		uint32_t m_matched = 0;                  // the host's: checksums that agreed
		std::deque<Welcome> m_welcomes;
	};
}
