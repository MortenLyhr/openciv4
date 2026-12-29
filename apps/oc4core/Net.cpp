#include "Net.h"
#include "Times.h"
#include "SafeWords.h"
#include "WebLink.h"

#include <winsock2.h>
#include <ws2tcpip.h>

#include "Door.h"
#include "TailLink.h"
#include "mods/Sha256.h"

#include <algorithm>
#include <ctime>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <cerrno>
#include <cstring>
#include <format>
#include <fstream>
#include <map>
#include <random>
#include <stdexcept>
#include <utility>

#ifndef _WIN32
#include <fcntl.h>
#endif

#pragma comment(lib, "ws2_32.lib")

namespace oc4::host
{
	namespace
	{
		enum : uint8_t
		{
			kHello = 1,   // a player to the host: here I am
			kWelcome = 2, // the host to a player: your seat, the humans, the game
			kSubmit = 3,  // a player to the host: an order
			kFrame = 4,   // the host to everyone: a frame's orders
			kAck = 5,     // a player to the host: a frame run (with the checksum, now and then)
			kPiece = 9,   // the host to a player: the piece of the state that is not the same there (its frame, the piece)
			kReport = 10, // ... and the player's answer: what differs, as text
			kState = 11,  // the host to everyone: the game's whole state after a frame with Command::Heal
			kPing = 6,    // either way, every second: still here (the host's with its clock, which the player sends back)
			kRefuse = 8,  // the host to a player who cannot play in its game: why (Net::refusal)
			kNotice = 7,  // the host to everyone: of the game itself (Net::Notice, the seats it is about)
			kReady = 12,  // a player to the host: the game of a welcome into a running one is loaded
			kBack = 13,   // the host to a player whose link broke: in again, and the last order that came from there
			kVote = 14,   // a player to the host: let the AI play this seat
			kChat = 15,   // either way: what a player says (from, to whom, the text)
			kRoster = 16, // the host to everyone: the players, and who would take over (Net::Member)
			kInvite = 17, // who hosts now to the host before, which was cut off only: join here
			kMove = 18,   // either way: another player is to host (MoveWord)
			kPause = 19,  // a player to the host: the game paused (1), or going on (0)
			kSeat = 21,   // a server's lobby, before the player's own hello: which seat this player has, and their name
			kQuestion = 22,   // a player of a hidden game to the referee: a question (its number, the words)
			kTruth = 23, // ... and the answer (the same)
			kPings = 20,  // the host to everyone: how long a message takes to each, and who is waited for (Net::Ping)
			kWatchSum = 24, // the host to a watcher: its checksum of a frame (the watcher's game that has another one leaves, and comes again)
		};

		// A link that says nothing for this long is gone, though its socket is still open: a
		// computer asleep, a network lost (TCP alone would wait for ever, and the game with it).
		// OC4_MP_TIMEOUT=<seconds> changes it.
		constexpr auto kPingEvery = std::chrono::seconds(1);
		// (a player whose computer holds the frames up for this long is said to be waited for)
		constexpr auto kStalledAfter = std::chrono::milliseconds(1500);
		uint32_t nowMs() { return uint32_t(std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count()); }
		int timeoutSeconds()
		{
			static const int seconds = [] {
				const char* s = std::getenv("OC4_MP_TIMEOUT");
				const int v = s ? std::atoi(s) : 0;
				return v > 0 ? v : 8; // (the player's program makes the link again by itself)
			}();
			return seconds;
		}

		// Every link's socket: no delay, the timeouts both ways, keepalive, and no SIGPIPE (which
		// would end the program on a send to a player who has just left).
		void prepare(SOCKET s)
		{
			if (Door::get()) // (a channel of the door's, not a socket)
				return;
			const int on = 1;
			setsockopt(s, IPPROTO_TCP, TCP_NODELAY, reinterpret_cast<const char*>(&on), sizeof(on));
			setsockopt(s, SOL_SOCKET, SO_KEEPALIVE, reinterpret_cast<const char*>(&on), sizeof(on));
#ifdef _WIN32
			const DWORD ms = DWORD(timeoutSeconds()) * 1000;
			setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char*>(&ms), sizeof(ms));
			setsockopt(s, SOL_SOCKET, SO_SNDTIMEO, reinterpret_cast<const char*>(&ms), sizeof(ms));
#else
			const timeval tv{ timeoutSeconds(), 0 };
			setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
			setsockopt(s, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
#endif
#ifdef SO_NOSIGPIPE
			setsockopt(s, SOL_SOCKET, SO_NOSIGPIPE, &on, sizeof(on));
#endif
		}

#ifdef MSG_NOSIGNAL
		constexpr int kSendFlags = MSG_NOSIGNAL;
#else
		constexpr int kSendFlags = 0;
#endif

		// (how many frames the host may run ahead of the slowest player)
		constexpr uint32_t kMaxLead = 8;
		// (a hidden game's players have no frames to run, only views to take: nobody's slow line or computer holds the others up so soon)
		constexpr uint32_t kMaxLeadHidden = 60;
		constexpr auto kOrderGap = std::chrono::milliseconds(5); // (a hidden game's order gets a frame of its own, this long after the last one)
		// (the longest message: the host's, with the game; a player's, an order)
		constexpr uint32_t kGameMax = 256u << 20, kOrderMax = 64u << 10;
		constexpr auto kFrameTime = std::chrono::milliseconds(33);
		enum MoveWord : uint32_t
		{
			kAsk = 0, kAnswer = 1, kDone = 2,                  // a player's: let this seat host; yes or no; how what the host asked for went
			kOpenUp = 10, kTry = 11, kGo = 12, kCloseUp = 13, // the host's: open the game; try this address; it is hosted there now; close it again
		};
		constexpr auto kMoveTime = std::chrono::seconds(60);
		enum : uint32_t { kThere = 0, kGone = 1, kTheAIs = 2 }; // (a seat of the roster)
		// (a player's last orders, kept in case the link breaks before the host has them)
		constexpr int kToAll = -2, kToTeam = -3; // (ChatTargetTypes, the SDK's CvEnums.h)
		constexpr size_t kSentKept = 500, kChatMax = 1000;

		// For how long the host is gone before the next player opens the game; the one after waits as long again.
		// OC4_MP_TAKEOVER=<seconds> changes it.
		std::chrono::seconds takeOverAfter()
		{
			static const int seconds = [] {
				const char* s = std::getenv("OC4_MP_TAKEOVER");
				const int v = s ? std::atoi(s) : 0;
				return v > 0 ? v : 8;
			}();
			return std::chrono::seconds(seconds);
		}

		// (all players know the marks, so that each can host; the keys they know a seat's player by stay with it)
		uint64_t markOf(uint64_t key)
		{
			mods::Sha256 sha;
			sha.update(&key, sizeof(key));
			const auto all = sha.finish();
			uint64_t mark = 0;
			std::memcpy(&mark, all.data(), sizeof(mark));
			return mark;
		}

		std::condition_variable g_welcomed;

		void startWinsock()
		{
			static const bool started = [] {
				WSADATA data;
				return WSAStartup(MAKEWORD(2, 2), &data) == 0;
			}();
			if (!started)
				throw std::runtime_error("multiplayer: no Winsock");
		}

		void put32(Net::Bytes& b, uint32_t v)
		{
			for (int i = 0; i < 4; ++i)
				b.push_back(std::byte((v >> (8 * i)) & 0xFF));
		}

		struct Cursor
		{
			const Net::Bytes& b;
			size_t at = 0;
			bool ok = true;
			uint32_t u32()
			{
				if (at + 4 > b.size())
				{
					ok = false;
					return 0;
				}
				uint32_t v = 0;
				for (int i = 0; i < 4; ++i)
					v |= uint32_t(b[at + i]) << (8 * i);
				at += 4;
				return v;
			}
			Net::Bytes bytes(size_t n)
			{
				if (at + n > b.size())
				{
					ok = false;
					return {};
				}
				Net::Bytes out(b.begin() + ptrdiff_t(at), b.begin() + ptrdiff_t(at + n));
				at += n;
				return out;
			}
		};

		// Whether a send or a receive that failed was only cut short by a signal (a child process
		// that ended, say): with the timeouts set the system does not start it again by itself, off
		// Windows, and it is no sign of a link gone.
		bool interrupted()
		{
#ifdef _WIN32
			return false;
#else
			return errno == EINTR;
#endif
		}

		// A connect that gives up after so many milliseconds, or as soon as `cancel` is set (a
		// plain one may wait minutes for a computer that does not answer).
		bool connectWithin(SOCKET s, const sockaddr* to, int size, int milliseconds, const std::atomic<bool>& cancel)
		{
#ifdef _WIN32
			u_long mode = 1;
			ioctlsocket(s, FIONBIO, &mode);
#else
			const int flags = fcntl(s, F_GETFL, 0);
			fcntl(s, F_SETFL, flags | O_NONBLOCK);
#endif
			::connect(s, to, size);
			bool linked = false;
			for (int waited = 0; waited < milliseconds && !cancel && !linked; waited += 200)
			{
				fd_set writable, failed;
				FD_ZERO(&writable);
				FD_ZERO(&failed);
				FD_SET(s, &writable);
				FD_SET(s, &failed);
				timeval wait{ 0, 200000 };
				if (::select(int(s) + 1, nullptr, &writable, &failed, &wait) <= 0)
					continue;
				int error = 0;
				socklen_t length = sizeof(error);
				linked = getsockopt(s, SOL_SOCKET, SO_ERROR, reinterpret_cast<char*>(&error), &length) == 0 && error == 0;
				if (!linked)
					break;
			}
#ifdef _WIN32
			mode = 0;
			ioctlsocket(s, FIONBIO, &mode);
#else
			fcntl(s, F_SETFL, flags);
#endif
			return linked;
		}

		bool sendAll(SOCKET s, const char* data, size_t size)
		{
			if (Door* door = Door::get())
				return door->send(uint32_t(s), data, size);
#ifdef __EMSCRIPTEN__
			return weblink::send(uint32_t(s), data, size);
#endif
			while (size > 0)
			{
				const int n = ::send(s, data, int(std::min<size_t>(size, 1 << 20)), kSendFlags);
				if (n < 0 && interrupted())
					continue;
				if (n <= 0)
					return false;
				data += n;
				size -= size_t(n);
			}
			return true;
		}

		bool recvAll(SOCKET s, char* data, size_t size)
		{
			if (Door* door = Door::get())
				return door->receive(uint32_t(s), data, size, timeoutSeconds() * 1000);
#ifdef __EMSCRIPTEN__
			return weblink::receive(uint32_t(s), data, size, timeoutSeconds() * 1000);
#endif
			while (size > 0)
			{
				const int n = ::recv(s, data, int(std::min<size_t>(size, 1 << 20)), 0);
				if (n < 0 && interrupted())
					continue;
				if (n <= 0)
					return false;
				data += n;
				size -= size_t(n);
			}
			return true;
		}
	}

	namespace
	{
		// A link's end, whatever it is made of.
		void shutLink(SOCKET s, int how)
		{
			if (Door* door = Door::get())
				door->shut(uint32_t(s));
			else
#ifdef __EMSCRIPTEN__
				weblink::shut(uint32_t(s));
#else
				shutdown(s, how);
#endif
		}
		void closeLink(SOCKET s)
		{
			if (Door* door = Door::get())
				door->shut(uint32_t(s));
			else
#ifdef __EMSCRIPTEN__
				weblink::shut(uint32_t(s));
#else
				closesocket(s);
#endif
		}
	}

	struct Net::Link
	{
		SOCKET socket = INVALID_SOCKET;
		int seat = -1;
		int given = -1;  // (a server's: the seat its lobby has given the player, and their name)
		std::string name;
		int wanted = -1; // (the host's: the seat the player asks for again)
		uint64_t key = 0; // (... the key it has for it, and whether it has the game still)
		bool hasGame = false;
		bool watcher = false; // (Net::Watcher's)
		enum class At { Door, Loading, Ready, Playing }; // (Playing: it gets the frames)
		std::atomic<At> at = At::Door;
		std::mutex sending;
		std::thread reader;
		std::atomic<bool> alive = true;
		std::chrono::steady_clock::time_point ended{}; // (letGo)
		bool told = false;               // the game knows it is gone (Net::gone, m_mutex held)
		int refused = 0; // orders left out (the reader's own)
		std::atomic<uint32_t> acked = 0; // frames it has run
		std::string address; // (the host's: where this player would host)
		uint32_t epoch = 0;

		bool send(uint8_t type, const Bytes& payload)
		{
			std::lock_guard lock(sending);
			return sendNow(type, payload);
		}
		bool sendNow(uint8_t type, const Bytes& payload) // (`sending` held)
		{
			Bytes head;
			put32(head, uint32_t(payload.size() + 1));
			head.push_back(std::byte(type));
			return alive && sendAll(socket, reinterpret_cast<const char*>(head.data()), head.size()) &&
				sendAll(socket, reinterpret_cast<const char*>(payload.data()), payload.size());
		}

		// "Still here". Not while something else is being sent, which says as much: a player slowly
		// getting a large save must not keep the others from hearing the host.
		// (of the host's, the player sends the clock back: how long that takes is the link's time)
		std::atomic<int> took = -1;                 // the last answers', smoothed, in milliseconds
		std::atomic<uint32_t> asked = 0;            // the clock of the first one not answered yet (0: none)
		enum class Clock : uint8_t { None, Asked, Answer };
		bool ping(Clock what = Clock::None, uint32_t clock = 0)
		{
			const std::unique_lock lock(sending, std::try_to_lock);
			if (!lock.owns_lock() || !alive)
				return true;
			if (what == Clock::None)
				return sendNow(kPing, {});
			Bytes b{ std::byte(what) };
			put32(b, clock);
			if (what == Clock::Asked && asked == 0)
				asked = clock;
			return sendNow(kPing, b);
		}

		// (nothing a player sends is longer than kOrderMax: only the host's game is)
		bool receive(uint8_t& type, Bytes& payload, uint32_t most)
		{
			char head[4];
			if (!recvAll(socket, head, 4))
				return false;
			uint32_t size = 0;
			std::memcpy(&size, head, 4);
			if (size == 0 || size > most)
				return false;
			Bytes all(size);
			if (!recvAll(socket, reinterpret_cast<char*>(all.data()), size))
				return false;
			type = uint8_t(all[0]);
			payload.assign(all.begin() + 1, all.end());
			return true;
		}
	};

	// A watcher's link (Net.h): what is sent to it waits in its own queue, and its own thread sends it, so nothing of the game
	// waits for it. Another thread hears it: it may say only that it is ready, that it has run a frame, and that it is still there.
	struct Net::Watcher
	{
		enum class At { Loading, Ready, Playing };
		explicit Watcher(std::unique_ptr<Link> l) : link(std::move(l)) {}
		~Watcher() { closeLink(link->socket); }
		std::unique_ptr<Link> link;
		std::atomic<At> at = At::Loading;
		uint32_t from = 0; // (the frame it begins with: its first, a heal; m_mutex)
		bool started = false;
		static constexpr size_t kQueueMost = 16u << 20; // (more waiting: it is too slow, and comes again)
		static constexpr size_t kHandedMost = 1u << 20;  // (what may wait in the browser for it)

		bool over() const { return m_over; }
		void put(uint8_t type, const Bytes& payload)
		{
			std::lock_guard lock(m_mu);
			if (m_over)
				return;
			Bytes b;
			b.reserve(payload.size() + 5);
			put32(b, uint32_t(payload.size() + 1));
			b.push_back(std::byte(type));
			b.insert(b.end(), payload.begin(), payload.end());
			m_size += b.size();
			m_queue.push_back(std::move(b));
			if (m_size > kQueueMost)
			{
				std::printf("  multiplayer: a watcher is too far behind and is let go\n");
				m_over = true;
				m_queue.clear();
			}
			m_changed.notify_all();
		}
		void end()
		{
			{
				std::lock_guard lock(m_mu);
				m_over = true;
				m_queue.clear();
				m_changed.notify_all();
			}
			link->alive = false;
			shutLink(link->socket, SD_BOTH);
		}
		static void start(const std::shared_ptr<Watcher>& w)
		{
			w->started = true;
			std::thread([w] { w->sendLoop(); }).detach();
			std::thread([w] { w->hearLoop(); }).detach();
		}

	private:
		void sendLoop()
		{
			for (;;)
			{
				Bytes b;
				{
					std::unique_lock lock(m_mu);
					m_changed.wait_for(lock, kPingEvery, [&] { return m_over || !m_queue.empty(); });
					if (m_over)
						break;
					if (!m_queue.empty())
					{
						b = std::move(m_queue.front());
						m_queue.pop_front();
						m_size -= b.size();
					}
				}
				// (what has not gone out yet: no more is handed on while much waits, so a slow watcher's bytes pile up in its own
				// queue, which lets it go at kQueueMost, and not in the browser)
				for (Door* door = Door::get(); door && !b.empty() && door->waiting(uint32_t(link->socket)) > kHandedMost && !over();)
				{
					std::this_thread::sleep_for(std::chrono::milliseconds(20));
					std::lock_guard lock(m_mu);
					if (m_size + b.size() > kQueueMost)
					{
						std::printf("  multiplayer: a watcher takes too little and is let go\n");
						m_over = true;
					}
				}
				if (over())
					break;
				std::lock_guard sending(link->sending);
				if (b.empty() ? !link->sendNow(kPing, {}) : !sendAll(link->socket, reinterpret_cast<const char*>(b.data()), b.size()))
					break;
			}
			end();
		}
		void hearLoop()
		{
			uint8_t type = 0;
			Bytes payload;
			while (!over() && link->receive(type, payload, 1024))
				if (type == kReady)
				{
					At loading = At::Loading;
					at.compare_exchange_strong(loading, At::Ready);
				}
				else if (type != kAck && type != kPing) // (an order, a vote, a word: a watcher has no say)
				{
					std::printf("  multiplayer: a watcher sent what is not a watcher's (kind %d): let go\n", int(type));
					break;
				}
			end();
		}

		std::mutex m_mu;
		std::condition_variable m_changed;
		std::deque<Bytes> m_queue;
		size_t m_size = 0;
		std::atomic<bool> m_over = false;
	};

	Net& Net::get()
	{
		static Net net;
		return net;
	}

	void Net::listen(uint16_t port, bool onlyHere)
	{
		open(port, onlyHere);
		m_host = true;
	}

	bool Net::open(uint16_t port, bool onlyHere)
	{
		if (Door* door = Door::get(); door && door->relayed())
		{
			door->setMost(4u << 20);
			m_listener = 0;
			return true;
		}
		if (Door* door = Door::get())
		{
			Starter* starter = Starter::get();
			if (m_server && !starter) // (the lobby itself has the door's other end)
			{
				door->setMost(4u << 20);
				m_listener = 0;
				return true;
			}
			const std::string number = std::to_string(port);
			const std::string may = !starter ? "no" : onlyHere ? starter->ask({ "host", number, "here" }) : starter->ask({ "host", number });
			if (may == "no")
				throw NotAllowed();
			if (may != "yes")
				throw std::runtime_error(std::format("multiplayer: cannot listen on port {}", port));
			door->setMost(4u << 20);
			m_listener = 0;
			return true;
		}
		startWinsock();
		if (m_listener != ~uintptr_t(0)) // (opened before, for a move that came to nothing)
			closesocket(SOCKET(m_listener));
		m_listener = ~uintptr_t(0);
		const SOCKET s = ::socket(AF_INET6, SOCK_STREAM, IPPROTO_TCP);
		if (s == INVALID_SOCKET)
			throw std::runtime_error("multiplayer: no socket");
		DWORD v6only = 0; // (IPv4 players too)
		setsockopt(s, IPPROTO_IPV6, IPV6_V6ONLY, reinterpret_cast<const char*>(&v6only), sizeof(v6only));
#ifndef _WIN32
		// (the port again at once, though the links of a game just closed on it still wait out their
		// end: a host that makes the game chosen in its room, or starts one again, listens again
		// right after. Windows lets it be bound so already; its SO_REUSEADDR would let another
		// program take it.)
		int reuse = 1;
		setsockopt(s, SOL_SOCKET, SO_REUSEADDR, reinterpret_cast<const char*>(&reuse), sizeof(reuse));
#endif
		sockaddr_in6 addr{};
		addr.sin6_family = AF_INET6;
		addr.sin6_port = htons(port);
		addr.sin6_addr = in6addr_any;
		if (onlyHere)
			inet_pton(AF_INET6, "::ffff:127.0.0.1", &addr.sin6_addr);
		if (::bind(s, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) != 0 || ::listen(s, 8) != 0)
		{
			closesocket(s);
			throw std::runtime_error(std::format("multiplayer: cannot listen on port {}", port));
		}
		m_listener = uintptr_t(s);
		return true;
	}

	namespace
	{
		// (what a hello of this protocol has after the seat; changed when the messages change)
		std::atomic<bool> g_hides = false; // (Net::hides)
		constexpr uint32_t kProtocol = 0x4F433409;
		constexpr auto kHelloTime = std::chrono::seconds(5);
		constexpr uint32_t kHelloMax = 2048;
		constexpr size_t kKnocksMax = 16;
#ifdef _WIN32
		constexpr int kNoMore = SD_SEND;
#else
		constexpr int kNoMore = SHUT_WR;
#endif

		void putText(Net::Bytes& b, const std::string& text)
		{
			put32(b, uint32_t(text.size()));
			for (const char c : text)
				b.push_back(std::byte(c));
		}

		void put64(Net::Bytes& b, uint64_t v)
		{
			put32(b, uint32_t(v));
			put32(b, uint32_t(v >> 32));
		}

		uint64_t u64(Cursor& c)
		{
			const uint64_t low = c.u32();
			return low | uint64_t(c.u32()) << 32;
		}

		std::string text(Cursor& c)
		{
			const Net::Bytes b = c.bytes(c.u32());
			return { reinterpret_cast<const char*>(b.data()), b.size() };
		}

		// The address of who came, as the network has it ("" none to be had).
		std::string peerOf(SOCKET s)
		{
			sockaddr_storage at{};
			socklen_t size = sizeof(at);
			char host[NI_MAXHOST]{};
			if (getpeername(s, reinterpret_cast<sockaddr*>(&at), &size) != 0 ||
				getnameinfo(reinterpret_cast<sockaddr*>(&at), size, host, sizeof(host), nullptr, 0, NI_NUMERICHOST) != 0)
				return {};
			const std::string text = host;
			return text.starts_with("::ffff:") ? text.substr(7) : text;
		}

		// Where a player would host: its name on Tailscale if it has one, else the address it came from.
		std::string wayTo(const std::string& name, const std::string& from, uint32_t port)
		{
			if (port < 1024 || port > 65535)
				return {};
			const auto plain = [](const std::string& text, std::string_view more) {
				return !text.empty() && text.size() < 200 && std::ranges::all_of(text, [&](char c) {
					return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '.' || more.find(c) != std::string_view::npos;
				});
			};
			if (plain(name, "-") && TailLink::isName(name))
				return std::format("{}:{}", name, port);
			if (!plain(from, ":")) // (an address of one network card only, "fe80::1%en0", says nothing to others)
				return {};
			return from.find(':') == std::string::npos ? std::format("{}:{}", from, port) : std::format("[{}]:{}", from, port);
		}

		bool readable(SOCKET s)
		{
#ifdef __EMSCRIPTEN__
			return weblink::readable(uint32_t(s));
#endif
			fd_set ready;
			FD_ZERO(&ready);
			FD_SET(s, &ready);
			timeval now{ 0, 0 };
			return ::select(int(s) + 1, &ready, nullptr, nullptr, &now) > 0;
		}

		std::string spaced(std::string text) // (for the log)
		{
			std::replace(text.begin(), text.end(), '\n', ' ');
			return text;
		}

		std::string lowered(std::string text)
		{
			for (char& c : text)
				if (c >= 'A' && c <= 'Z')
					c = char(c - 'A' + 'a');
			return text;
		}
	}

	// Why a player cannot play in this game ("" they can): "version"; "mod" and the host's; or "copy", the mod,
	// what differs between the two copies of it (mods::differences) and the host's core's version, a line each.
	std::string Net::refusal(const Bytes& hello) const
	{
		Cursor c{ hello };
		c.u32(); // (the seat)
		if (c.u32() != kProtocol)
			return "version";
		const std::string rules = text(c), mod = text(c);
		if (!c.ok || (lowered(mod) == lowered(m_mod) && rules != m_rules))
			return "version";
		if (lowered(mod) != lowered(m_mod))
			return "mod " + m_mod;
		mods::ModMark theirs;
		for (std::string* part : { &theirs.coreFile, &theirs.core, &theirs.coreVersion, &theirs.scripts, &theirs.data })
			*part = text(c);
		if (!c.ok)
			return "version";
		const mods::ModMark ours = modFiles();
		std::string differ;
		for (const std::string& what : mods::differences(ours, theirs))
			differ += (differ.empty() ? "" : ",") + what;
		return differ.empty() ? std::string() : "copy " + m_mod + '\n' + differ + '\n' + ours.coreVersion;
	}

	// Nobody who comes holds up the host: a link has a few seconds to say who it is, and is only
	// read once all of it has come. (Anything may open the port: a browser, a scan.)
	std::unique_ptr<Net::Link> Net::knock()
	{
		{
			// (the host before, told to join: what it answers)
			std::lock_guard lock(m_mutex);
			m_knocks.insert(m_knocks.end(), m_invited.begin(), m_invited.end());
			m_invited.clear();
		}
		if (Door* door = Door::get())
			while (const uint32_t c = door->accept())
			{
				if (m_knocks.size() >= kKnocksMax)
				{
					door->shut(c);
					continue;
				}
				m_knocks.push_back({ uintptr_t(c), std::chrono::steady_clock::now() + kHelloTime, door->from(c) });
				if (m_knocks.back().from.starts_with("watch ")) // (its hello comes only once the direct link is made)
					m_knocks.back().until += std::chrono::seconds(25);
				if (Knock& came = m_knocks.back(); door->relayed()) // (whose link this is, the lobby says: "seat name", or "watch n name")
				{
					std::string from = came.from;
					if (from.starts_with("watch "))
					{
						came.watcher = true;
						from = from.substr(from.find(' ', 6) == from.npos ? from.size() : from.find(' ', 6));
						from = "-1" + from;
					}
					const size_t end = from.find(' ');
					came.seat = std::atoi(from.c_str());
					came.name = end == from.npos ? std::string() : from.substr(end + 1);
				}
			}
		while (!Door::get() && readable(SOCKET(m_listener)))
		{
			const SOCKET s = ::accept(SOCKET(m_listener), nullptr, nullptr);
			if (s == INVALID_SOCKET)
				break;
			if (m_knocks.size() >= kKnocksMax)
			{
				closeLink(s);
				continue;
			}
			prepare(s);
			m_knocks.push_back({ uintptr_t(s), std::chrono::steady_clock::now() + kHelloTime, peerOf(s) });
		}
		for (size_t i = 0; i < m_knocks.size();)
		{
			const SOCKET s = SOCKET(m_knocks[i].socket);
			bool drop = std::chrono::steady_clock::now() > m_knocks[i].until;
			bool whole = false;
			if (!drop && (Door::get() || readable(s)))
			{
				char seen[kHelloMax + 4];
				const int n = Door::get() ? Door::get()->peek(uint32_t(s), seen, sizeof(seen)) : int(::recv(s, seen, sizeof(seen), MSG_PEEK));
				uint32_t size = 0;
				if (n >= 4)
					std::memcpy(&size, seen, 4);
				drop = (Door::get() ? n < 0 : n <= 0 && !interrupted()) || (n >= 4 && (size == 0 || size > kHelloMax));
				whole = !drop && n >= 4 && uint32_t(n) >= size + 4;
			}
			if (!drop && !whole)
			{
				++i;
				continue;
			}
			const Knock knocked = m_knocks[i];
			const std::string& from = knocked.from;
			m_knocks.erase(m_knocks.begin() + ptrdiff_t(i));
			auto link = std::make_unique<Link>();
			link->socket = s;
			uint8_t type = 0;
			Bytes hello;
			if (drop || !link->receive(type, hello, kHelloMax) || type != kHello)
			{
				if (!drop && type == kSeat && m_server && !relayed())
				{
					Cursor c{ hello };
					Knock seated = knocked;
					seated.seat = int(c.u32());
					seated.name = text(c);
					if (c.ok)
					{
						m_knocks.push_back(std::move(seated));
						continue;
					}
				}
				if (!drop && type == kInvite && invited(hello, uintptr_t(s)))
					return nullptr;
				closeLink(s);
				continue;
			}
			if (const std::string why = refusal(hello); !why.empty())
			{
				std::printf("  multiplayer: a player refused: not the same %s\n", spaced(why).c_str());
				std::fflush(stdout);
				Bytes b;
				putText(b, why);
				link->send(kRefuse, b);
				shutLink(s, kNoMore);
				closeLink(s);
				continue;
			}
			link->given = knocked.seat;
			link->name = knocked.name;
			link->watcher = knocked.watcher;
			// (who it is to this game: the seat it says it had, else by the games it has been in)
			Cursor c{ hello };
			link->wanted = int(c.u32());
			c.u32();
			for (int part = 0; part < 7; ++part) // (the rules, the mod and its marks: refusal has read them)
				text(c);
			link->key = u64(c);
			link->hasGame = c.u32() != 0;
			for (uint32_t n = c.u32(); n > 0 && c.ok; --n)
			{
				const uint32_t game = c.u32();
				const int seat = int(c.u32());
				if (link->wanted < 0 && c.ok && game == m_mapSeed)
					link->wanted = seat;
			}
			link->epoch = c.u32();
			const uint32_t port = c.u32();
			const std::string name = text(c);
			if (c.ok && !m_server) // (a server's game goes on nowhere else)
				link->address = relayed() ? "lobby" : wayTo(name, from, port);
			return link;
		}
		return nullptr;
	}

	void Net::acceptPlayers(int count, const std::function<bool(int)>& waiting)
	{
		for (int i = 0; i < count; ++i)
		{
			std::printf("  multiplayer: waiting for player %d of %d\n", i + 2, count + 1);
			std::unique_ptr<Link> link;
			for (;;)
			{
				// (a player who came and went again while the others are waited for: its place is
				// free again; its link is kept aside until the end, the pings may still hold it)
				{
					std::lock_guard lock(m_mutex);
					const auto gone = std::find_if(m_links.begin(), m_links.end(), [](const auto& link) { return !link->alive; });
					if (gone != m_links.end())
					{
						std::printf("  multiplayer: a player left before the game began\n");
						m_gone.push_back(std::move(*gone));
						m_links.erase(gone);
						--i;
					}
				}
				link = knock();
				if (link)
					break;
				if (waiting && !waiting(i))
					throw std::runtime_error("multiplayer: the host gave up waiting for the others");
				std::this_thread::sleep_for(std::chrono::milliseconds(20)); // (the window's frames between)
			}
			std::printf("  multiplayer: player %d joined\n", i + 2);
			{
				Bytes b;
				for (const uint32_t v : { uint32_t(Notice::Room), 1u, m_mapSeed })
					put32(b, v);
				link->send(kNotice, b);
			}
			{
				std::lock_guard lock(m_mutex);
				m_links.push_back(std::move(link));
			}
			startPinging();
		}
	}

	namespace
	{
		uint64_t newKey() // (never 0: none)
		{
			std::random_device chance;
			return uint64_t(chance()) << 32 | chance() | 1;
		}

		Net::Bytes welcomeText(int seat, const std::vector<int>& humans, const Net::Bytes& save, const std::map<std::string, bool>& options, uint64_t key,
			bool running, const Net::Patience& patience, uint32_t serial, uint32_t epoch)
		{
			Net::Bytes b;
			b.reserve(save.size() + 1024);
			put32(b, uint32_t(seat));
			put32(b, uint32_t(humans.size()));
			for (const int h : humans)
				put32(b, uint32_t(h));
			put32(b, uint32_t(save.size()));
			b.insert(b.end(), save.begin(), save.end());
			put32(b, uint32_t(options.size()));
			for (const auto& [id, on] : options)
			{
				putText(b, id);
				put32(b, on);
			}
			put64(b, key);
			put32(b, running);
			put32(b, uint32_t(patience.minutes));
			put32(b, uint32_t(patience.percent));
			put32(b, uint32_t(patience.timer));
			put32(b, serial);
			put32(b, epoch);
			put32(b, Net::hides());
			return b;
		}
	}

	void Net::welcome(const std::vector<int>& seats, const std::vector<int>& humans, const Bytes& save)
	{
		// (a player who had a seat in this game gets it again; the others the seats left, in the
		// order they came)
		std::vector<int> left = seats;
		for (auto& link : m_links)
		{
			link->seat = -1;
			if (const auto mine = std::find(left.begin(), left.end(), link->wanted); mine != left.end())
			{
				link->seat = *mine;
				left.erase(mine);
			}
		}
		for (auto& link : m_links)
			if (link->seat < 0 && !left.empty())
			{
				link->seat = left.front();
				left.erase(left.begin());
			}
		m_seats.clear();
		for (const int seat : seats)
			m_seats[seat] = {};
		m_seat = m_hostSeat = humans.empty() ? -1 : humans.front();
		m_key = newKey();
		m_epoch = 0;
		for (auto& l : m_links)
		{
			Link& link = *l;
			if (link.seat < 0)
				continue;
			const uint64_t key = newKey();
			m_seats[link.seat].mark = markOf(key);
			m_seats[link.seat].address = link.address;
			const Bytes b = welcomeText(link.seat, humans, save, m_options, key, false, m_patience, 0, 0);
			// (a player who has just left: the game begins all the same, and waits for them as for one
			// lost later on)
			if (!link.send(kWelcome, b))
				lose(link);
		}
	}

	void Net::join(const std::string& address, int wantedSeat, uint64_t key)
	{
		{
			// (no welcome left from a join given up)
			std::lock_guard lock(m_mutex);
			m_welcomes.clear();
			m_notices.clear();
			m_rehost = false;
			m_refused.clear();
		}
		m_hopeless = m_away = false;
		m_key = key;
		m_cancelJoin = false;
		// (several, "a:1,b:2": a game to return to, which another player may host by now)
		std::vector<std::string> all;
		for (size_t at = 0; at <= address.size();)
		{
			const size_t end = (std::min)(address.find(',', at), address.size());
			if (end > at)
				all.push_back(address.substr(at, end - at));
			at = end + 1;
		}
		// (the host may still be loading its game: half a minute of tries)
		if (all.size() < 2)
		{
			const uintptr_t s = reach(address, 30);
			{
				std::lock_guard lock(m_mutex);
				m_address = address;
			}
			greet(s, wantedSeat);
			return;
		}
		for (const auto until = std::chrono::steady_clock::now() + std::chrono::seconds(60);;)
		{
			for (const std::string& one : all)
				try
				{
					const uintptr_t s = reach(one, 1);
					{
						std::lock_guard lock(m_mutex);
						m_address = one;
					}
					greet(s, wantedSeat);
					return;
				}
				catch (const std::exception&)
				{
					if (m_cancelJoin || std::chrono::steady_clock::now() > until)
						throw;
				}
			for (int wait = 0; wait < 10 && !m_cancelJoin; ++wait)
				std::this_thread::sleep_for(std::chrono::milliseconds(100));
		}
	}

	// A link to the host, each try given up after a few seconds, and all of them as soon as the player
	// cancels (cancelJoin). Throws when there is none.
	uintptr_t Net::reach(const std::string& address, int tries)
	{
		// (a server's lobby: whoever hosts, as soon as their game is there; it is asked for once on each link to the lobby)
		if (Door* door = Door::get(); door && door->relayed())
		{
			door->setMost(size_t(kGameMax) + (1u << 20));
			door->forget();
			const auto until = std::chrono::steady_clock::now() + (tries > 1 ? std::chrono::minutes(10) : std::chrono::seconds(20));
			for (uint32_t asked = 0, again = ~0u; !m_cancelJoin && std::chrono::steady_clock::now() < until && door->refused().empty() && !door->role().mine();)
			{
				if (const uint32_t link = door->link(); link != 0 && (link != asked || again != door->watchAgain()) && door->tell("reach"))
					asked = link, again = door->watchAgain(); // (a watcher's: asked again when the server says that another hosts)
				if (const uint32_t c = door->reached(500, m_cancelJoin))
					return uintptr_t(c);
			}
			throw std::runtime_error(m_cancelJoin ? "multiplayer: cancelled" : door->role().mine() ? "multiplayer: this player hosts" : "multiplayer: cannot reach the host");
		}
		if (Door* door = Door::get())
		{
			door->setMost(size_t(kGameMax) + (1u << 20));
			door->forget();
			Starter* starter = Starter::get();
			const bool may = starter && starter->ask({ "join", address }) == "yes";
			const uint32_t c = may ? door->reached(tries > 1 ? 40000 : TailLink::isName(address) ? 15000 : 5000, m_cancelJoin) : 0;
			if (m_cancelJoin)
			{
				if (c != 0)
					door->shut(c);
				throw std::runtime_error("multiplayer: cancelled");
			}
			if (c == 0)
				throw std::runtime_error("multiplayer: cannot reach " + address);
			return uintptr_t(c);
		}
#ifdef __EMSCRIPTEN__
		for (int attempt = 0; attempt < tries && !m_cancelJoin; ++attempt)
		{
			if (const uint32_t link = weblink::connect(address, 8000, m_cancelJoin); link != 0)
				return uintptr_t(link);
			for (int wait = 0; attempt + 1 < tries && wait < 10 && !m_cancelJoin; ++wait)
				std::this_thread::sleep_for(std::chrono::milliseconds(100));
		}
		throw std::runtime_error(m_cancelJoin ? "multiplayer: cancelled" : "multiplayer: cannot reach " + address);
#endif
		startWinsock();
		const size_t colon = address.rfind(':');
		std::string name = colon == std::string::npos ? address : address.substr(0, colon);
		if (name.starts_with('[') && name.ends_with(']'))
			name = name.substr(1, name.size() - 2);
		const std::string port = colon == std::string::npos ? "2056" : address.substr(colon + 1);
		addrinfo hints{}, *found = nullptr;
		hints.ai_socktype = SOCK_STREAM;
		hints.ai_protocol = IPPROTO_TCP;
		if (getaddrinfo(name.c_str(), port.c_str(), &hints, &found) != 0 || !found)
			throw std::runtime_error("multiplayer: no such host " + address);
		SOCKET s = INVALID_SOCKET;
		for (int attempt = 0; attempt < tries && s == INVALID_SOCKET && !m_cancelJoin; ++attempt)
		{
			for (int wait = 0; attempt > 0 && wait < 10 && !m_cancelJoin; ++wait)
				std::this_thread::sleep_for(std::chrono::milliseconds(100));
			for (addrinfo* a = found; a && s == INVALID_SOCKET && !m_cancelJoin; a = a->ai_next)
			{
				s = ::socket(a->ai_family, a->ai_socktype, a->ai_protocol);
				if (s != INVALID_SOCKET && !connectWithin(s, a->ai_addr, int(a->ai_addrlen), 4000, m_cancelJoin))
				{
					closeLink(s);
					s = INVALID_SOCKET;
				}
			}
		}
		freeaddrinfo(found);
		if (m_cancelJoin)
		{
			if (s != INVALID_SOCKET)
				closeLink(s);
			throw std::runtime_error("multiplayer: cancelled");
		}
		if (s == INVALID_SOCKET)
			throw std::runtime_error("multiplayer: cannot reach " + address);
		prepare(s);
		return uintptr_t(s);
	}

	// Who this is: what it plays with, and what the host knows it by.
	Net::Bytes Net::hello(int wantedSeat) const
	{
		Bytes b;
		put32(b, uint32_t(wantedSeat));
		put32(b, kProtocol);
		putText(b, m_rules);
		putText(b, m_mod);
		const mods::ModMark mine = modFiles();
		for (const std::string* part : { &mine.coreFile, &mine.core, &mine.coreVersion, &mine.scripts, &mine.data })
			putText(b, *part);
		put64(b, m_key);
		put32(b, m_running); // (the game goes on here: only the link broke)
		const uint32_t games = uint32_t(std::min<size_t>(m_knownSeats.size(), 20));
		put32(b, games);
		for (uint32_t i = 0; i < games; ++i)
		{
			put32(b, m_knownSeats[i].first);
			put32(b, uint32_t(m_knownSeats[i].second));
		}
		put32(b, m_epoch);
		put32(b, m_ownPort);
		putText(b, m_ownName);
		return b;
	}

	// The host reached: who this is, and what it says from now on.
	void Net::greet(uintptr_t s, int wantedSeat)
	{
		auto link = std::make_unique<Link>();
		link->socket = SOCKET(s);
		link->send(kHello, hello(wantedSeat));
		{
			std::lock_guard lock(m_mutex);
			m_links.push_back(std::move(link));
		}
		m_host = false;
		Link& host = *m_links.back();
		host.reader = std::thread([this, &host] { readLoop(host); });
		startPinging();
	}

	// In the game again: what was ordered since the link broke, as far as the host has not had it.
	void Net::takeBack(Link& link, const Bytes& payload)
	{
		Cursor c{ payload };
		const uint32_t last = c.u32();
		const bool retired = c.u32() != 0;
		if (!c.ok)
			return;
		std::lock_guard sending(link.sending);
		std::lock_guard lock(m_mutex);
		if (retired)
			m_sent.clear(); // (the AI has had the civilization since)
		for (const auto& [serial, order] : m_sent)
			if (serial > last)
				link.sendNow(kSubmit, order);
		m_away = false;
		std::printf("  multiplayer: linked to the host again\n");
		std::fflush(stdout);
	}

	void Net::setTakeOver(uint16_t port, std::string name, std::function<bool(uint16_t)> open)
	{
		m_ownPort = port;
		m_ownName = std::move(name);
		m_open = std::move(open);
	}

	// Who plays, the host first.
	std::vector<Net::Member> Net::rosterNow() const
	{
		std::vector<Member> all{ { m_seat, kThere, m_ownFramed, markOf(m_key), {} } };
		for (const auto& [seat, s] : m_seats)
		{
			const bool there = std::ranges::any_of(m_links, [&](const auto& l) { return l->alive && l->seat == seat && l->at == Link::At::Playing; });
			all.push_back({ seat, there ? kThere : s.retired ? kTheAIs : kGone, s.framed, s.mark, s.address });
		}
		return all;
	}

	void Net::putRoster(Bytes& b, uint32_t epoch, const std::vector<Member>& roster)
	{
		put32(b, epoch);
		put32(b, uint32_t(roster.size()));
		for (const Member& m : roster)
		{
			for (const uint32_t v : { uint32_t(m.seat), m.state, m.serial })
				put32(b, v);
			put64(b, m.mark);
			putText(b, m.address);
		}
	}

	void Net::tellRoster()
	{
		Bytes b;
		{
			std::lock_guard lock(m_mutex);
			putRoster(b, m_epoch, rosterNow());
		}
		for (Link* link : links())
			if (link->alive && link->seat >= 0 && link->at >= Link::At::Ready && !link->send(kRoster, b))
				lose(*link);
	}

	void Net::takeRoster(const Bytes& payload)
	{
		Cursor c{ payload };
		const uint32_t epoch = c.u32();
		std::vector<Member> all;
		for (uint32_t n = c.u32(); n > 0 && n < 100 && c.ok; --n)
		{
			Member m;
			m.seat = int(c.u32());
			m.state = c.u32();
			m.serial = c.u32();
			m.mark = u64(c);
			m.address = text(c);
			all.push_back(std::move(m));
		}
		if (!c.ok || all.empty())
			return;
		std::lock_guard lock(m_mutex);
		for (Member& m : all) // (its frames may have come after it was written)
			for (const Member& before : m_roster)
				if (before.seat == m.seat && before.mark == m.mark)
					m.serial = (std::max)(m.serial, before.serial);
		m_hostSeat = all.front().seat;
		m_epoch = epoch;
		m_roster = std::move(all);
	}

	std::vector<int> Net::retired() const
	{
		std::lock_guard lock(m_mutex);
		std::vector<int> seats;
		for (const auto& [seat, s] : m_seats)
			if (s.retired)
				seats.push_back(seat);
		return seats;
	}

	std::string Net::address() const
	{
		std::lock_guard lock(m_mutex);
		return m_address;
	}

	std::vector<std::string> Net::addresses() const
	{
		if (!m_host)
			return before(true);
		std::lock_guard lock(m_mutex);
		std::vector<std::string> all;
		for (const auto& [seat, s] : m_seats)
			if (!s.retired && !s.address.empty())
				all.push_back(s.address);
		return all;
	}

	// The host's address, then those of the players who are there, in the order they would take over.
	std::vector<std::string> Net::before(bool all) const
	{
		std::lock_guard lock(m_mutex);
		std::vector<std::string> out{ m_address };
		if (relayed())
			return out;
		for (const Member& m : m_roster)
		{
			if (m.seat == m_seat && !all)
				break;
			if (m.seat != m_seat && m.seat != m_hostSeat && m.state == kThere && !m.address.empty())
				out.push_back(m.address);
		}
		return out;
	}

	int Net::rank() const
	{
		std::lock_guard lock(m_mutex);
		if (m_ownPort == 0 || !m_open || m_stateFirst) // (a game older than the host's does not go on)
			return -1;
		int at = 0;
		for (const Member& m : m_roster)
			if (m.seat == m_seat)
				return m.state == kThere && !m.address.empty() ? at : -1;
			else if (m.seat != m_hostSeat && m.state == kThere && !m.address.empty())
				++at;
		return -1;
	}

	// One try at an address: who this is said, and the first answer that tells what is there (type 0: nobody, or no answer).
	struct Net::Reply
	{
		std::unique_ptr<Link> link;
		uint8_t type = 0;
		Bytes payload;
		std::string refused; // (kRefuse: why)
		bool room = false;   // (a host that waits for the players of this same game)
	};

	Net::Reply Net::tryAt(const std::string& address)
	{
		Reply reply;
		if (const auto skip = m_skip.find(address); !relayed() && skip != m_skip.end() && std::chrono::steady_clock::now() < skip->second)
			return reply;
		uintptr_t s = 0;
		try
		{
			s = reach(address, 1);
		}
		catch (const std::exception&)
		{
			return reply;
		}
		reply.link = std::make_unique<Link>();
		Link& link = *reply.link;
		link.socket = SOCKET(s);
		link.send(kHello, hello(m_seat));
		bool closed = false; // (at once, by who is there or on the way: soon tried again)
		const auto there = [&] {
			char one;
			return Door::get() ? Door::get()->peek(uint32_t(s), &one, 1) != 0 : readable(SOCKET(s));
		};
		for (const auto until = std::chrono::steady_clock::now() + std::chrono::seconds(15); m_running && std::chrono::steady_clock::now() < until;)
		{
			if (!there())
			{
				std::this_thread::sleep_for(std::chrono::milliseconds(20));
				continue;
			}
			uint8_t type = 0;
			if (!link.receive(type, reply.payload, kGameMax))
			{
				closed = true;
				break;
			}
			Cursor c{ reply.payload };
			if (type == kRefuse)
				reply.refused = text(c);
			else if (type == kNotice)
			{
				if (static_cast<Notice>(c.u32()) != Notice::Room)
					continue;
				c.u32();
				reply.room = c.u32() == m_mapSeed;
			}
			else if (type != kBack && type != kWelcome)
				continue;
			reply.type = type;
			break;
		}
		if (reply.type != kBack)
		{
			// (another game, or nothing that answers: not at once again)
			shutLink(link.socket, SD_BOTH);
			closeLink(link.socket);
			if (reply.type != kWelcome && !reply.room && !closed)
				m_skip[address] = std::chrono::steady_clock::now() + std::chrono::seconds(reply.refused == "yours" ? 5 : 30);
		}
		return reply;
	}

	void Net::seekLoop()
	{
		while (m_running)
		{
			for (int wait = 0; wait < 10 && m_running; ++wait)
			{
				runMoveJobs();
				std::this_thread::sleep_for(std::chrono::milliseconds(100));
			}
			if (!m_running || m_change != Change::None) // (the game's thread has to do its part first)
				continue;
			if (Door* door = Door::get(); door && !m_host)
				while (const uint32_t c = door->accept()) // (this one hosts no more)
					door->shut(c);
			if (!m_host && m_away && !m_hopeless)
				seek();
			else if (m_host && m_gathering)
			{
				if (!m_moved)
					seekFormer();
			}
			else if (m_host && relayed())
				followRole();
			else if (m_host)
				invite();
		}
	}

	// A player without a host: the host tried, and whoever may have taken over. The game stays as it is
	// meanwhile; in again, it takes the host's state (letIn).
	void Net::seek()
	{
		if (m_skipNone.exchange(false))
			m_skip.clear();
		// (the lobby says who goes on as host. A game older than the host's cannot: that player joins anew)
		if (relayed() && Door::get()->role().mine())
		{
			std::unique_lock lock(m_mutex);
			if (m_stateFirst)
			{
				m_notices.push_back({ Notice::Rehost, {} });
				m_hopeless = true;
				return;
			}
			lock.unlock();
			if (m_open && m_open(m_ownPort))
				m_change = Change::TakeOver;
			return;
		}
		const std::vector<std::string> all = before(true);
		for (const std::string& address : all)
		{
			if (!m_running)
				return;
			Reply reply = tryAt(address);
			if (reply.type == kBack)
			{
				Link& host = *m_links.front(); // (the same one: the game's thread may be sending on it)
				if (host.reader.joinable())
					host.reader.join();
				{
					std::scoped_lock lock(host.sending, m_mutex);
					if (host.socket != INVALID_SOCKET)
						closeLink(host.socket);
					host.socket = reply.link->socket;
					host.alive = true;
					host.told = false; // (linked again: the next loss is a new one)
					m_address = address;
					m_frames.clear();
					m_states.clear();
					m_stateFirst = true;
				}
				closeOpened(); // (another one hosts)
				takeBack(host, reply.payload);
				host.reader = std::thread([this, &host] { readLoop(host); });
				return;
			}
			if (reply.type == kWelcome || reply.room)
			{
				// (the host is in this game anew, started again from a save, say: this one is over, that one is joined)
				std::lock_guard lock(m_mutex);
				m_address = address;
				m_notices.push_back({ Notice::Rehost, {} });
				m_hopeless = true;
				return;
			}
			if (!reply.refused.empty() && reply.refused != "yours" && all.size() == 1)
			{
				std::lock_guard lock(m_mutex);
				m_refused = reply.refused;
				m_hopeless = true;
				return;
			}
		}
		if (relayed())
			return;
		const int at = rank();
		const auto now = std::chrono::steady_clock::now();
		if (at < 0 || now - m_awaySince < takeOverAfter() * (at + 1) || !m_running)
			return;
		if (const auto skip = m_skip.find(""); skip != m_skip.end() && now < skip->second)
			return;
		if (m_open(m_ownPort))
			m_change = Change::TakeOver;
		else
			m_skip[""] = now + std::chrono::seconds(15);
	}

	// This one opened the game, and nothing has gone on yet: the host before, and who comes before this one, still count.
	void Net::seekFormer()
	{
		if (relayed())
		{
			followRole();
			return;
		}
		for (const std::string& address : before(false))
		{
			if (!m_running || !m_gathering)
				break;
			Reply reply = tryAt(address);
			if (reply.type != kBack && reply.type != kWelcome && !reply.room)
				continue;
			if (reply.type == kBack)
			{
				m_found = std::move(reply.link);
				m_foundBack = std::move(reply.payload);
				m_foundAt = address;
			}
			m_change = Change::Follow;
			return; // (nothing is lost on the way meanwhile: follow)
		}
		if (Door* door = Door::get())
			door->setMost(4u << 20);
	}

	bool Net::relayed()
	{
		const Door* door = Door::get();
		return door && door->relayed();
	}

	// The lobby has another player host by now: this one was cut off for too long.
	void Net::followRole()
	{
		if (const Door::Role role = Door::get()->role(); role.host >= 0 && !role.mine() && m_moveStage != 4)
		{
			std::lock_guard lock(m_mutex);
			m_foundAt = m_address.empty() ? "lobby" : m_address;
			m_change = Change::Follow;
		}
	}

	// The hosts before this one, as long as they are not here: should one only have been cut off, its game stands still there.
	void Net::invite()
	{
		const auto now = std::chrono::steady_clock::now();
		if (now < m_nextInvite)
			return;
		m_nextInvite = now + std::chrono::seconds(5);
		if (relayed())
			return;
		std::vector<std::string> to;
		{
			std::lock_guard lock(m_mutex);
			for (const auto& [seat, address] : m_former)
				if (std::ranges::none_of(m_links, [&](const auto& l) { return l->alive && l->seat == seat; }))
					to.push_back(address);
		}
		for (const std::string& address : to)
			try
			{
				Link link;
				link.socket = SOCKET(reach(address, 1));
				Bytes b;
				for (const uint32_t v : { kProtocol, m_mapSeed, m_epoch.load(), uint32_t(m_seat) })
					put32(b, v);
				put64(b, m_key);
				link.send(kInvite, b);
				std::lock_guard lock(m_mutex);
				m_invited.push_back({ uintptr_t(link.socket), std::chrono::steady_clock::now() + kHelloTime, Door::get() ? address.substr(0, address.rfind(':')) : peerOf(link.socket) });
			}
			catch (const std::exception&)
			{
			}
		if (Door* door = Door::get(); door && !to.empty())
			door->setMost(4u << 20);
	}

	// A host told that the game has gone on with another, one of its own players: it goes there, unless it plays on itself.
	bool Net::invited(const Bytes& payload, uintptr_t socket)
	{
		Cursor c{ payload };
		const uint32_t protocol = c.u32(), game = c.u32(), epoch = c.u32();
		const int seat = int(c.u32());
		const uint64_t key = u64(c);
		if (!c.ok || protocol != kProtocol || game != m_mapSeed || epoch <= m_epoch || !m_active || !m_paused || m_change != Change::None)
			return false;
		std::lock_guard lock(m_mutex);
		const auto at = m_seats.find(seat);
		if (at == m_seats.end() || at->second.mark != markOf(key))
			return false;
		m_found = std::make_unique<Link>();
		m_found->socket = SOCKET(socket);
		m_foundAt = at->second.address;
		m_foundBack.clear();
		m_change = Change::Follow;
		return true;
	}

	void Net::askMove(int seat)
	{
		if (m_host)
		{
			std::lock_guard lock(m_mutex);
			m_moveSaid.push_back({ m_seat, seat, true });
			return;
		}
		Bytes b;
		put32(b, kAsk);
		put32(b, uint32_t(seat));
		if (!m_links.empty())
			m_links.front()->send(kMove, b);
	}

	void Net::answerMove(bool yes)
	{
		if (m_host)
		{
			std::lock_guard lock(m_mutex);
			m_moveSaid.push_back({ m_seat, -1, yes });
			return;
		}
		Bytes b;
		put32(b, kAnswer);
		put32(b, yes);
		if (!m_links.empty())
			m_links.front()->send(kMove, b);
	}

	std::vector<Net::MoveSaid> Net::takeMoveSaid()
	{
		std::lock_guard lock(m_mutex);
		return std::exchange(m_moveSaid, {});
	}

	void Net::moveMessage(Link* from, const Bytes& payload)
	{
		Cursor c{ payload };
		const uint32_t word = c.u32(), value = c.u32();
		if (!c.ok)
			return;
		if (m_host)
		{
			const uint32_t ok = word == kDone ? c.u32() : 0;
			std::lock_guard lock(m_mutex);
			if (!c.ok || from->at != Link::At::Playing)
				return;
			if (word == kAsk || word == kAnswer)
			{
				if (m_moveSaid.size() < 64)
					m_moveSaid.push_back({ from->seat, word == kAsk ? int(value) : -1, value != 0 || word == kAsk });
			}
			else if (word == kDone && value == m_moveCount)
				m_moveDone.try_emplace(from->seat, ok != 0);
			return;
		}
		const std::string address = word == kTry || word == kGo ? text(c) : std::string();
		if (!c.ok)
			return;
		// (it becomes an argument of the game that starts again: an address and no more)
		if (!address.empty() && !plainAddress(address))
			return;
		if (word == kGo)
		{
			const int before = m_hostSeat;
			takeRoster(Bytes(payload.begin() + ptrdiff_t(c.at), payload.end()));
			if (m_hostSeat == before)
				return;
			if (m_hostSeat == m_seat)
			{
				m_movedFrom = before;
				m_moved = true;
				m_change = Change::TakeOver;
				return;
			}
			{
				std::lock_guard lock(m_mutex);
				m_address = address;
			}
			m_skipNone = true;
			lose(*from); // (and sought there: seek)
			return;
		}
		std::lock_guard lock(m_mutex);
		if (m_moveJobs.size() < 8)
			m_moveJobs.push_back({ word, value, address });
	}

	// What the host asked for, on the seeker's thread: the player may be asked first.
	void Net::runMoveJobs()
	{
		MoveJob job;
		{
			std::lock_guard lock(m_mutex);
			if (m_moveJobs.empty())
				return;
			job = std::move(m_moveJobs.front());
			m_moveJobs.pop_front();
		}
		bool ok = false;
		if (job.what == kCloseUp)
		{
			closeOpened();
			return;
		}
		if (job.what == kOpenUp)
			ok = !m_host && m_ownPort != 0 && m_open && m_open(m_ownPort);
		else if (job.what == kTry && relayed())
			ok = true;
		else if (job.what == kTry)
			for (int tries = 0; tries < 2 && !ok && m_running; ++tries)
				try
				{
					// (development: OC4_MP_NO_REACH=1 plays a player who cannot)
					if (std::getenv("OC4_MP_NO_REACH"))
						break;
					closeLink(SOCKET(reach(job.address, 1)));
					ok = true;
				}
				catch (const std::exception&)
				{
				}
		if (m_host)
		{
			std::lock_guard lock(m_mutex);
			if (job.id == m_moveCount)
				m_moveDone.try_emplace(m_seat, ok);
			return;
		}
		Bytes b;
		for (const uint32_t v : { uint32_t(kDone), job.id, uint32_t(ok) })
			put32(b, v);
		m_links.front()->send(kMove, b);
	}

	// The game opened for a move that came to nothing, or which another hosts by now.
	void Net::closeOpened()
	{
		if (m_host || m_listener == ~uintptr_t(0))
			return;
		if (!Door::get())
			closesocket(SOCKET(m_listener));
		m_listener = ~uintptr_t(0);
		if (m_open)
			m_open(0);
	}

	void Net::beginMove(int seat)
	{
		std::lock_guard lock(m_mutex);
		const auto at = m_seats.find(seat);
		m_moveSeat = seat;
		m_moveDone.clear();
		++m_moveCount;
		m_moveUntil = std::chrono::steady_clock::now() + kMoveTime;
		m_moveStage = 1;
		if (at == m_seats.end() || at->second.address.empty())
		{
			m_moveDone[seat] = false;
			return;
		}
		for (const auto& link : m_links)
			if (link->alive && link->seat == seat)
			{
				Bytes b;
				put32(b, kOpenUp);
				put32(b, m_moveCount);
				link->send(kMove, b);
			}
	}

	void Net::giveUpMove()
	{
		for (Link* link : links())
			if (link->alive && link->seat == m_moveSeat)
			{
				Bytes b;
				put32(b, kCloseUp);
				put32(b, 0);
				link->send(kMove, b);
			}
		std::lock_guard lock(m_mutex);
		++m_moveCount; // (what still comes is about nothing)
		m_moveStage = 0;
	}

	std::optional<Net::NotMoved> Net::stepMove()
	{
		if (m_moveStage == 0)
			return std::nullopt;
		const bool late = std::chrono::steady_clock::now() > m_moveUntil;
		if (m_moveStage == 4)
		{
			// (they leave by themselves when they have read it: a link shut sooner could take the word back)
			if ((late || std::ranges::none_of(links(), [](Link* l) { return l->alive.load(); })) && m_change == Change::None)
				m_change = Change::Follow;
			return std::nullopt;
		}
		std::vector<Link*> players;
		for (Link* link : links())
			if (link->alive && link->at == Link::At::Playing)
				players.push_back(link);
		const auto notMoved = [&](MoveEnd why, std::vector<int> seats) {
			giveUpMove();
			return NotMoved{ why, std::move(seats) };
		};
		if (std::ranges::none_of(players, [&](Link* l) { return l->seat == m_moveSeat; }))
			return notMoved(MoveEnd::Left, { m_moveSeat });
		std::map<int, bool> done;
		std::string address;
		{
			std::lock_guard lock(m_mutex);
			done = m_moveDone;
			address = m_seats[m_moveSeat].address;
		}
		if (m_moveStage == 1)
		{
			const auto opened = done.find(m_moveSeat);
			if (opened == done.end() && !late)
				return std::nullopt;
			if (opened == done.end() || !opened->second)
				return notMoved(MoveEnd::CannotOpen, { m_moveSeat });
			Bytes b;
			put32(b, kTry);
			{
				std::lock_guard lock(m_mutex);
				m_moveDone.clear();
				put32(b, ++m_moveCount);
				putText(b, address);
				m_moveJobs.push_back({ kTry, m_moveCount, address });
				m_moveUntil = std::chrono::steady_clock::now() + kMoveTime;
				m_moveStage = 2;
			}
			for (Link* link : players)
				if (link->seat != m_moveSeat)
					link->send(kMove, b);
			return std::nullopt;
		}
		if (m_moveStage == 2)
		{
			std::vector<int> cannot, silent;
			const auto look = [&](int seat) {
				const auto at = done.find(seat);
				if (at == done.end())
					silent.push_back(seat);
				else if (!at->second)
					cannot.push_back(seat);
			};
			look(m_seat);
			for (Link* link : players)
				if (link->seat != m_moveSeat)
					look(link->seat);
			if (!cannot.empty())
				return notMoved(MoveEnd::CannotReach, cannot);
			if (!silent.empty())
				return late ? std::optional(notMoved(MoveEnd::Late, silent)) : std::nullopt;
			std::lock_guard lock(m_mutex);
			m_moveUntil = std::chrono::steady_clock::now() + std::chrono::seconds(15);
			m_moveStage = 3; // (no more frames: produceLoop)
			return std::nullopt;
		}
		// All have run the same frames, and no state is on its way.
		Bytes b;
		{
			std::lock_guard lock(m_mutex);
			if (m_healing || !m_frames.empty() || m_executed < m_nextFrame || std::ranges::any_of(players, [&](Link* l) { return l->acked < m_nextFrame; }))
				b.clear();
			else
			{
				// (the roster as the new host's: it first, this one last)
				std::vector<Member> all = rosterNow();
				std::ranges::rotate(all, all.begin() + 1);
				std::ranges::stable_partition(all, [&](const Member& m) { return m.seat == m_moveSeat; });
				put32(b, kGo);
				put32(b, m_moveCount);
				putText(b, address);
				putRoster(b, m_epoch, all);
				// (and this player's own, who would take over too, after all the others)
				all.back().address = "here";
				m_roster = std::move(all);
				m_foundAt = address;
				m_movedFrom = m_seat;
			}
		}
		if (b.empty())
			return late ? std::optional(notMoved(MoveEnd::Late, {})) : std::nullopt;
		std::ranges::stable_partition(players, [&](Link* l) { return l->seat == m_moveSeat; });
		for (Link* link : players)
			link->send(kMove, b);
		if (relayed()) // (after the word to the players, on the same link)
			Door::get()->tell("give " + std::to_string(m_moveSeat));
		m_moved = true;
		m_moveUntil = std::chrono::steady_clock::now() + std::chrono::seconds(2);
		m_moveStage = 4;
		return std::nullopt;
	}

	// A player becomes the host, in the game as it is: the others, the host before among them, count as lost until they come.
	void Net::takeOver()
	{
		Link& host = *m_links.front();
		lose(host);
		if (host.reader.joinable())
			host.reader.join();
		m_paused = true;
		{
			std::lock_guard lock(m_mutex);
			if (host.socket != INVALID_SOCKET)
				closeLink(host.socket);
			host.socket = INVALID_SOCKET;
			m_gone.push_back(std::move(m_links.front()));
			m_links.clear();
			// (what has come is still run; a frame whose state never came cannot be)
			m_nextFrame = m_lastFrame + 1;
			if (const auto at = std::ranges::find_if(m_frames, [&](const Frame& f) { return isHeal(f) && !m_states.contains(f.number); }); at != m_frames.end())
			{
				m_nextFrame = at->number;
				m_frames.erase(at, m_frames.end());
			}
			m_seats.clear();
			m_pending.clear();
			m_lostSeats.clear();
			m_former.clear();
			uint32_t mine = 0;
			for (const Member& m : m_roster)
			{
				if (m.seat == m_seat)
				{
					mine = m.serial;
					continue;
				}
				if (m.seat < 0) // (a referee's: nobody's seat, and nobody waits for it)
					continue;
				m_seats[m.seat] = { m.mark, m.serial, m.serial, m.state == kTheAIs, m.address };
				if (m.state != kTheAIs)
					m_lostSeats.push_back(m.seat);
			}
			m_former[m_moved ? m_movedFrom : m_hostSeat.load()] = m_address;
			m_ownFramed = mine;
			for (const auto& [serial, order] : m_sent)
				if (serial > mine)
					m_pending.push_back({ Bytes(order.begin() + 4, order.end()), m_seat, serial });
			m_checksums.clear();
			m_theirs.clear();
			m_pieceOut.clear();
			m_ready.clear();
			m_letIn.clear();
			m_votes.clear();
			m_pauseAsked.clear();
			m_pings.clear();
			m_stalled.reset();
			m_problem.clear();
			m_asked = m_reported = false;
		}
		m_apart = m_healing = false;
		m_hostSeat = m_seat;
		m_gathering = true;
		m_host = true;
		m_away = false;
		m_rosterOld = true;
		m_producer = std::thread([this] { produceLoop(); });
		m_change = Change::None;
		std::printf("  multiplayer: this player hosts the game from now on, frame %u\n", m_nextFrame);
		std::fflush(stdout);
	}

	// A host becomes a player again: of the one found, or (none) of whoever will be.
	void Net::follow()
	{
		for (Link* link : links())
		{
			lose(*link);
			if (link->reader.joinable())
				link->reader.join();
		}
		m_host = false;
		if (m_producer.joinable())
			m_producer.join();
		if (m_listener != ~uintptr_t(0) && !Door::get())
			closesocket(SOCKET(m_listener));
		m_listener = ~uintptr_t(0);
		for (const Knock& k : m_knocks)
			closeLink(SOCKET(k.socket));
		m_knocks.clear();
		if (Door* door = Door::get())
			door->setMost(size_t(kGameMax) + (1u << 20));
		const bool found = m_found != nullptr;
		auto next = found ? std::move(m_found) : std::make_unique<Link>();
		next->alive = found;
		Link& host = *next;
		{
			std::lock_guard lock(m_mutex);
			for (auto& link : m_links)
				m_gone.push_back(std::move(link));
			m_links.clear();
			m_links.push_back(std::move(next));
			if (found || m_moved || relayed())
				m_address = m_foundAt;
			if (m_moved)
			{
				m_hostSeat = m_moveSeat;
				m_skipNone = true;
			}
			m_moveDone.clear();
			m_moveSaid.clear();
			m_frames.clear();
			m_states.clear();
			m_pending.clear();
			m_lostSeats.clear();
			m_checksums.clear();
			m_theirs.clear();
			m_problem.clear();
			m_votes.clear();
			m_pauseAsked.clear();
			m_pings.clear();
			m_stalled.reset();
			m_stateFirst = found;
		}
		m_gathering = m_healing = m_apart = m_paused = m_moved = false;
		m_moveStage = 0;
		m_awaySince = std::chrono::steady_clock::now();
		m_away = true;
		if (found)
		{
			if (m_foundBack.empty()) // (it came by itself: who this is, and it lets this player in)
				host.send(kHello, hello(m_seat));
			else
				takeBack(host, m_foundBack);
			host.reader = std::thread([this, &host] { readLoop(host); });
		}
		std::printf("  multiplayer: this player hosts the game no more\n");
		std::fflush(stdout);
		m_change = Change::None;
	}

	std::vector<Net::Link*> Net::links() const
	{
		std::lock_guard lock(m_mutex);
		std::vector<Link*> all;
		for (const auto& link : m_links)
			all.push_back(link.get());
		return all;
	}

	void Net::cancelJoin()
	{
		m_cancelJoin = true;
		// (linked already and waiting to be welcomed: the link dropped, which awaitWelcome hears of)
		for (Link* link : links())
			lose(*link);
		std::lock_guard lock(m_mutex);
		g_welcomed.notify_all();
	}

	Net::Welcome Net::awaitWelcome()
	{
		std::unique_lock lock(m_mutex);
		g_welcomed.wait(lock, [&] { return !m_welcomes.empty() || m_rehost || (!m_links.empty() && !m_links.front()->alive); });
		if (m_welcomes.empty() && m_rehost)
			throw std::runtime_error("multiplayer: rehost");
		if (m_welcomes.empty() && !m_refused.empty())
			throw std::runtime_error("multiplayer: refused: " + m_refused);
		if (m_welcomes.empty())
			throw std::runtime_error("multiplayer: the host closed the link");
		Welcome w = std::move(m_welcomes.front());
		m_welcomes.pop_front();
		m_options = w.options;
		m_seat = w.seat;
		if (w.key != 0) // (none: the one this player has stays good)
			m_key = w.key;
		w.key = m_key;
		m_serial = w.serial;
		m_epoch = w.epoch;
		m_stateFirst = w.running;
		m_patience = w.patience;
		return w;
	}

	std::optional<bool> Net::option(const std::string& id) const
	{
		const auto it = m_options.find(id);
		return m_active && it != m_options.end() ? std::optional(it->second) : std::nullopt;
	}

	void Net::start()
	{
		for (const Knock& k : m_knocks) // (came too late to play)
			closeLink(SOCKET(k.socket));
		m_knocks.clear();
		m_active = true;
		{
			// A link can be gone already: the ping is at work from the moment a player joins, and a
			// player's reader from its own joining. What lose() could not say then is said now: a
			// player who left while the game was made ready is awaited as if they left now, and a
			// player whose host left while it loaded looks for the host as any other.
			std::lock_guard lock(m_mutex);
			m_running = true;
			for (auto& link : m_links)
				if (!link->alive)
					gone(*link);
		}
		m_cancelJoin = false; // (a join given up before this game was hosted)
		if (!m_host)
		{
			if (m_stateFirst)
				m_links.front()->send(kReady, {});
			if (!m_watcher) // (a watcher follows no other host: it comes again)
				m_seeker = std::thread([this] { seekLoop(); });
			return;
		}
		for (auto& link : m_links)
		{
			Link& l = *link;
			l.at = Link::At::Playing;
			l.reader = std::thread([this, &l] { readLoop(l); });
		}
		m_rosterOld = true;
		m_producer = std::thread([this] { produceLoop(); });
		m_seeker = std::thread([this] { seekLoop(); });
	}

	void Net::stop()
	{
		m_running = false;
		m_active = false;
		m_pinging = false;
		m_cancelJoin = true; // (a link being made again)
		if (m_pinger.joinable())
			m_pinger.join();
		if (m_seeker.joinable())
			m_seeker.join();
		for (auto& link : m_links)
		{
			link->alive = false;
			shutLink(link->socket, SD_BOTH);
			closeLink(link->socket);
		}
		if (m_found)
			closeLink(m_found->socket);
		m_found.reset();
		if (m_listener != ~uintptr_t(0) && !Door::get())
			closesocket(SOCKET(m_listener));
		m_listener = ~uintptr_t(0);
		if (m_producer.joinable())
			m_producer.join();
		for (auto& link : m_links)
			if (link->reader.joinable())
				link->reader.join();
		m_links.clear();
		{
			std::lock_guard lock(m_mutex);
			for (const auto& w : m_watchers)
				w->end();
			m_watchers.clear();
			m_hostSums.clear();
			m_ownSums.clear();
			m_outOfStep = false;
		}
		m_away = m_gathering = m_moved = false;
		m_moveStage = 0;
		m_moveJobs.clear();
		m_moveSaid.clear();
		m_ownFramed = 0;
		m_change = Change::None;
		m_frames.clear();
		m_states.clear();
		m_sent.clear();
		m_said.clear();
		m_pauseAsked.clear();
		m_pings.clear();
		m_stalled.reset();
		m_roster.clear();
		m_former.clear();
		m_skip.clear();
		m_serial = 0;
		for (auto& link : m_gone)
		{
			if (link->reader.joinable())
				link->reader.join();
			closeLink(link->socket);
		}
		for (const Knock& k : m_invited)
			closeLink(SOCKET(k.socket));
		m_invited.clear();
		for (const Knock& k : m_knocks)
			closeLink(SOCKET(k.socket));
		m_knocks.clear();
		m_gone.clear();
	}

	void Net::readLoop(Link& link)
	{
		readMessages(link);
		lose(link);
		if (!m_host)
		{
			std::lock_guard lock(m_mutex);
			g_welcomed.notify_all();
		}
	}

	void Net::readMessages(Link& link)
	{
		uint8_t type = 0;
		Bytes payload;
		while (link.receive(type, payload, m_host ? kOrderMax : kGameMax))
		{
			Cursor c{ payload };
			if (type == kWelcome && !m_host)
			{
				Welcome w;
				w.seat = int(c.u32());
				const uint32_t n = c.u32();
				for (uint32_t i = 0; i < n && c.ok; ++i)
					w.humans.push_back(int(c.u32()));
				w.save = c.bytes(c.u32());
				const uint32_t options = c.u32();
				for (uint32_t i = 0; i < options && i < 100 && c.ok; ++i)
				{
					const std::string id = text(c);
					w.options[id] = c.u32() != 0;
				}
				w.key = u64(c);
				w.running = c.u32() != 0;
				w.patience.minutes = int(c.u32());
				w.patience.percent = int(c.u32());
				w.patience.timer = int(c.u32());
				w.serial = c.u32();
				w.epoch = c.u32();
				if (!c.ok)
					break;
				if (!m_active)
					setHides(c.at < payload.size() && c.u32() != 0);
				std::lock_guard lock(m_mutex);
				// (the link made again, but the host is in another game by now, started again from a
				// save, say: this one is over, that one is joined anew)
				if (m_active)
					m_notices.push_back({ Notice::Rehost, {} });
				else
					m_welcomes.push_back(std::move(w));
				g_welcomed.notify_all();
			}
			else if (type == kFrame && !m_host)
			{
				Frame f;
				f.number = c.u32();
				const uint32_t n = c.u32();
				for (uint32_t i = 0; i < n && c.ok; ++i)
				{
					f.commands.push_back(c.bytes(c.u32()));
					const int seat = int(c.u32());
					f.from.push_back({ seat, c.u32() });
				}
				if (!c.ok)
					break;
				deliver(std::move(f));
			}
			else if (type == kRefuse && !m_host)
			{
				std::lock_guard lock(m_mutex);
				m_refused = text(c);
				m_hopeless = true;
				break;
			}
			else if (type == kNotice && !m_host)
			{
				Told told;
				told.what = static_cast<Notice>(c.u32());
				const uint32_t n = c.u32();
				for (uint32_t i = 0; i < n && c.ok; ++i)
					told.seats.push_back(int(c.u32()));
				if (!c.ok)
					break;
				if (told.what == Notice::Room)
					continue;
				std::lock_guard lock(m_mutex);
				if (told.what == Notice::Rehost || told.what == Notice::Resync)
					m_rehost = true;
				m_notices.push_back(std::move(told));
				g_welcomed.notify_all();
			}
			else if (type == kSubmit && m_host)
			{
				// (an order in another player's name, or one that would harm the game: left out)
				const uint32_t serial = c.u32();
				if (!c.ok || link.at < Link::At::Ready)
					continue;
				payload.erase(payload.begin(), payload.begin() + 4);
				const std::string_view why = m_orderCheck ? m_orderCheck(link.seat, payload) : std::string_view();
				if (!why.empty())
				{
					if (link.refused++ < 10)
					{
						std::printf("  multiplayer: an order of the player at seat %d left out: %.*s\n", link.seat, int(why.size()), why.data());
						std::fflush(stdout);
					}
					continue;
				}
				// (nor one had before the link broke, sent once more)
				std::lock_guard lock(m_mutex);
				if (Seat& seat = m_seats[link.seat]; !seat.retired && serial > seat.serial)
				{
					seat.serial = serial;
					m_pending.push_back({ std::move(payload), link.seat, serial });
					m_orderCame.notify_all();
				}
			}
			else if (type == kReady && m_host)
			{
				if (link.at == Link::At::Loading)
				{
					link.at = Link::At::Ready;
					std::lock_guard lock(m_mutex);
					m_ready.push_back(link.seat);
				}
			}
			else if (type == kPing && payload.size() == 5)
			{
				const auto what = Link::Clock(uint8_t(payload[0]));
				payload.erase(payload.begin());
				const uint32_t clock = c.u32();
				if (what == Link::Clock::Asked && !m_host)
					link.ping(Link::Clock::Answer, clock);
				else if (what == Link::Clock::Answer && m_host)
				{
					const uint32_t took = nowMs() - clock + 1; // (its last bit was set: never 0)
					link.asked = 0;
					if (took < 60000)
						link.took = link.took < 0 ? int(took) : (link.took * 2 + int(took)) / 3;
				}
			}
			else if (type == kPings && !m_host)
			{
				std::vector<Ping> all;
				const uint32_t n = c.u32();
				for (uint32_t i = 0; i < n && i < 100 && c.ok; ++i)
				{
					Ping p;
					p.seat = int(c.u32());
					p.ms = int(c.u32());
					p.waited = c.u32() != 0;
					all.push_back(p);
				}
				if (!c.ok)
					break;
				std::lock_guard lock(m_mutex);
				m_pings = std::move(all);
			}
			else if (type == kPause && m_host)
			{
				const bool on = c.u32() != 0;
				std::lock_guard lock(m_mutex);
				if (c.ok && link.at >= Link::At::Ready && m_pauseAsked.size() < 16)
					m_pauseAsked.push_back({ link.seat, on });
			}
			else if (type == kVote && m_host)
			{
				const int seat = int(c.u32());
				std::lock_guard lock(m_mutex);
				if (c.ok && link.at >= Link::At::Ready && m_votes.size() < 64)
					m_votes.push_back({ link.seat, seat });
			}
			else if (type == kChat)
			{
				Said said;
				said.from = int(c.u32());
				said.target = int(c.u32());
				said.text = text(c);
				if (!c.ok || (m_host && link.at < Link::At::Ready))
					continue;
				if (m_host)
				{
					// (nobody speaks for another)
					said.from = link.seat;
					if (said.text.size() <= kChatMax)
						say(std::move(said));
				}
				else
				{
					std::lock_guard lock(m_mutex);
					m_said.push_back(std::move(said));
				}
			}
			else if (type == kBack && !m_host)
				takeBack(link, payload);
			else if (type == kMove)
				moveMessage(&link, payload);
			else if (type == kRoster && !m_host)
				takeRoster(payload);
			else if (type == kAck && m_host)
			{
				const uint32_t frame = c.u32(), what = c.u32();
				const uint64_t low = c.u32(), high = c.u32();
				if (what == 0)
					link.acked = frame + 1;
				else if (!hides()) // (a player of a hidden game has no checksum to send: one that comes is answered with nothing)
				{
					{
						std::lock_guard lock(m_mutex);
						if (frame >= m_healedFrame) // (an earlier one is of the game before it was healed)
							m_theirs.push_back({ link.seat, { frame, what == 2, high << 32 | low } });
						compareChecksums();
					}
					sendPiece();
				}
			}
			else if (type == kPiece && !m_host)
				pieceFromHost(payload);
			else if (type == kWatchSum && !m_host && m_watcher)
			{
				const uint32_t frame = c.u32(), sum = c.u32();
				std::lock_guard lock(m_mutex);
				if (!c.ok)
					break;
				m_hostSums[frame] = sum;
				if (const auto at = m_ownSums.find(frame); at != m_ownSums.end() && at->second != sum)
					m_outOfStep = true;
				while (m_hostSums.size() > 16)
					m_hostSums.erase(m_hostSums.begin());
			}
			else if (type == kState && !m_host)
			{
				const uint32_t frame = c.u32();
				if (!c.ok)
					break;
				if (hides())
					stamp("came %zu", payload.size());
				std::lock_guard lock(m_mutex);
				m_states[frame] = Bytes(payload.begin() + 4, payload.end());
			}
			else if (type == kQuestion && m_host)
			{
				const uint32_t number = c.u32();
				std::lock_guard lock(m_mutex);
				// (a leader's table for each leader at most, and a few more: Diplomacy::tableOf)
				if (c.ok && hides() && link.at == Link::At::Playing && payload.size() < 65536 && std::ranges::count(m_questions, link.seat, &Question::seat) < 32)
					m_questions.push_back({ link.seat, number, Bytes(payload.begin() + 4, payload.end()) });
			}
			else if (type == kTruth && !m_host)
			{
				const uint32_t number = c.u32();
				std::lock_guard lock(m_mutex);
				if (const auto it = m_answers.find(number); c.ok && it != m_answers.end())
				{
					it->second = Bytes(payload.begin() + 4, payload.end());
					m_answered.notify_all();
				}
			}
			else if (type == kReport && m_host)
			{
				{
					std::lock_guard lock(m_mutex);
					if (!m_asked || m_reported || link.seat != m_pieceSeat) // (only what was asked for)
						continue;
				}
				std::string words;
				for (const std::byte b : payload)
					if (const char ch = char(b); ch == '\n' || (ch >= ' ' && ch < 127))
						words += ch;
				writeReport(words, link.seat);
				std::lock_guard lock(m_mutex);
				m_reported = true;
			}
		}
	}

	// A link gone, however it went (closed, silent too long, a send that failed): once only, so
	// the host always hands the seat to the AI and a player always hears the host has left.
	void Net::lose(Link& link)
	{
		if (!link.alive.exchange(false))
			return;
		shutLink(link.socket, SD_BOTH); // (its reader, waiting in recv, wakes up)
		std::lock_guard lock(m_mutex);
		if (m_running)
			gone(link);
		if (!m_host)
			g_welcomed.notify_all();
	}

	// A server's game runs for days: what a link that ended took is given back, its thread at once,
	// itself when nobody can be at work with it any more. (Called by the game's thread, which starts the readers.)
	void Net::letGo()
	{
		const auto now = std::chrono::steady_clock::now();
		std::vector<std::unique_ptr<Link>> old;
		std::vector<std::thread> readers;
		{
			std::lock_guard lock(m_mutex);
			for (auto& link : m_links)
			{
				if (link->alive)
					continue;
				if (link->ended == std::chrono::steady_clock::time_point{})
					link->ended = now;
				if (now - link->ended > std::chrono::seconds(1) && link->reader.joinable())
					readers.push_back(std::move(link->reader));
				else if (now - link->ended > std::chrono::seconds(30))
					old.push_back(std::move(link));
			}
			std::erase(m_links, nullptr);
		}
		for (std::thread& reader : readers) // (its socket is shut: it ends by itself)
			reader.join();
		for (const auto& link : old)
			closeLink(link->socket);
	}

	// What a lost link means for the game (m_mutex held; once a link). Before start() there is no
	// game yet to tell, so start() calls this for the links lost until then.
	void Net::gone(Link& link)
	{
		if (std::exchange(link.told, true))
			return;
		if (m_host)
		{
			if (link.seat >= 0)
			{
				std::printf("  multiplayer: player at seat %d left\n", link.seat);
				std::fflush(stdout);
				m_lostSeats.push_back(link.seat);
				m_rosterOld = true;
			}
		}
		else
		{
			if (!m_away.exchange(true))
			{
				m_awaySince = std::chrono::steady_clock::now();
				std::printf("  multiplayer: the host has left\n");
			}
			std::fflush(stdout);
		}
	}

	void Net::startPinging()
	{
		if (m_pinging.exchange(true))
			return;
		m_pinger = std::thread([this] { pingLoop(); });
	}

	void Net::pingLoop()
	{
		auto next = std::chrono::steady_clock::now();
		while (m_pinging)
		{
			next += kPingEvery;
			while (m_pinging && std::chrono::steady_clock::now() < next)
				std::this_thread::sleep_for(std::chrono::milliseconds(100));
			for (Link* link : links())
				if (link->alive && !(m_host ? link->ping(Link::Clock::Asked, nowMs() | 1) : link->ping()))
					lose(*link);
			if (m_host && m_running)
				tellPings();
		}
	}

	void Net::tellPings()
	{
		std::vector<Ping> all;
		{
			std::lock_guard lock(m_mutex);
			uint32_t slowest = m_executed;
			for (const auto& link : m_links)
				if (link->alive && link->at == Link::At::Playing)
					slowest = std::min<uint32_t>(slowest, link->acked);
			const bool stalled = m_stalled && std::chrono::steady_clock::now() - *m_stalled > kStalledAfter;
			all.push_back({ m_seat, 0, stalled && m_executed == slowest });
			for (const auto& link : m_links)
				if (link->alive && link->seat >= 0)
				{
					// (one that does not answer any more: at least so long)
					const uint32_t asked = link->asked;
					const int waiting = asked ? std::clamp(int(nowMs() - asked), 0, 60000) : 0; // (the clock's last bit was set: up to 1 ms ahead)
					all.push_back({ link->seat, link->took < 0 && waiting < 2000 ? -1 : std::max<int>(link->took, waiting > 1000 ? waiting : 0),
						stalled && link->at == Link::At::Playing && link->acked == slowest });
				}
			m_pings = all;
		}
		Bytes b;
		put32(b, uint32_t(all.size()));
		for (const Ping& p : all)
			for (const int v : { p.seat, p.ms, int(p.waited) })
				put32(b, uint32_t(v));
		broadcast(kPings, b);
	}

	std::vector<Net::Ping> Net::pings() const
	{
		std::lock_guard lock(m_mutex);
		return m_pings;
	}

	void Net::requestPause(bool on)
	{
		if (m_host)
		{
			std::lock_guard lock(m_mutex);
			m_pauseAsked.push_back({ m_seat, on });
			return;
		}
		Bytes b;
		put32(b, on);
		if (Link* host = links().empty() ? nullptr : links().front())
			host->send(kPause, b);
	}

	std::vector<std::pair<int, bool>> Net::takePauseAsked()
	{
		std::lock_guard lock(m_mutex);
		return std::exchange(m_pauseAsked, {});
	}

	void Net::produceLoop()
	{
		auto next = std::chrono::steady_clock::now(), last = next;
		while (m_running && m_host)
		{
			// A hidden game's orders do not wait for the next frame: only the host runs them, so they get one between two others, which counts
			// no time (TurnClock).
			bool between = false;
			if (hides())
			{
				std::unique_lock lock(m_mutex);
				const auto free = [&] { return !m_pending.empty() && !m_paused && m_moveStage < 3; };
				between = m_orderCame.wait_until(lock, next + kFrameTime, free);
				if (between && m_orderCame.wait_until(lock, std::min(last + kOrderGap, next + kFrameTime), [] { return false; }), between && std::chrono::steady_clock::now() >= next + kFrameTime)
					between = false;
			}
			if (!between)
			{
				next += kFrameTime;
				std::this_thread::sleep_until(next);
			}
			last = std::chrono::steady_clock::now();
			if (std::chrono::steady_clock::now() > next + kFrameTime * 10)
				next = std::chrono::steady_clock::now(); // (a long stall: no burst after it)
			Frame f;
			{
				std::lock_guard lock(m_mutex);
				if (m_paused || m_moveStage >= 3)
				{
					m_stalled.reset();
					continue;
				}
				uint32_t slowest = m_executed;
				for (const auto& link : m_links)
					if (link->alive && link->at == Link::At::Playing)
						slowest = std::min<uint32_t>(slowest, link->acked);
				if (m_nextFrame >= slowest + (hides() ? kMaxLeadHidden : kMaxLead))
				{
					if (!m_stalled)
						m_stalled = std::chrono::steady_clock::now();
					continue;
				}
				m_stalled.reset();
				f.number = m_nextFrame++;
				for (const auto& w : m_watchers)
					if (w->at == Watcher::At::Ready)
					{
						w->at = Watcher::At::Playing;
						w->from = f.number;
						f.watchState = true;
					}
				f.between = between;
				// (the game goes on with the new host: from now on it counts, whoever may come)
				if (m_gathering.exchange(false))
				{
					m_moved = false;
					++m_epoch;
					m_rosterOld = true;
				}
				m_lastFrame = f.number;
				for (Order& order : m_pending)
				{
					if (const auto seat = m_seats.find(order.seat); seat != m_seats.end())
						seat->second.framed = order.serial;
					else if (order.seat == m_seat)
						m_ownFramed = order.serial;
					f.commands.push_back(std::move(order.bytes));
					f.from.push_back({ order.seat, order.serial });
				}
				m_pending.clear();
				// Players who come back: their first frame, after which all games take the host's state.
				if (!m_letIn.empty())
				{
					Bytes order{ kHealOrder };
					for (const int seat : std::exchange(m_letIn, {}))
						for (const auto& link : m_links)
							if (link->alive && link->seat == seat && link->at == Link::At::Ready)
							{
								link->acked = f.number;
								link->at = Link::At::Playing;
								put32(order, uint32_t(seat));
								m_seats[seat].retired = false;
								m_rosterOld = true;
							}
					if (order.size() > 1)
					{
						f.commands.push_back(std::move(order));
						f.from.push_back({ -1, 0 });
						m_healing = true;
					}
				}
			}
			Bytes b;
			put32(b, f.number);
			const size_t told = hides() ? 0 : f.commands.size(); // (others' orders would tell what they do)
			put32(b, uint32_t(told));
			for (size_t i = 0; i < told; ++i)
			{
				put32(b, uint32_t(f.commands[i].size()));
				b.insert(b.end(), f.commands[i].begin(), f.commands[i].end());
				put32(b, uint32_t(f.from[i].first));
				put32(b, f.from[i].second);
			}
			broadcast(kFrame, b);
			{
				// (watchers get every order, also of a hidden game's, which has none: hides() refuses them; who begins with this frame
				// gets it as a heal, so its game takes the host's state after it)
				std::lock_guard lock(m_mutex);
				if (!m_watchers.empty())
				{
					Bytes all;
					put32(all, f.number);
					put32(all, uint32_t(f.commands.size()) + (f.watchState ? 1 : 0));
					for (size_t i = 0; i < f.commands.size(); ++i)
					{
						put32(all, uint32_t(f.commands[i].size()));
						all.insert(all.end(), f.commands[i].begin(), f.commands[i].end());
						put32(all, uint32_t(f.from[i].first));
						put32(all, f.from[i].second);
					}
					Bytes first = all;
					if (f.watchState)
					{
						put32(first, 1);
						first.push_back(std::byte(kHealOrder));
						put32(first, uint32_t(-1));
						put32(first, 0);
					}
					Bytes rest;
					put32(rest, f.number);
					put32(rest, uint32_t(f.commands.size()));
					rest.insert(rest.end(), all.begin() + 8, all.end());
					for (const auto& w : m_watchers)
						if (w->at == Watcher::At::Playing)
							w->put(kFrame, w->from == f.number ? first : rest);
				}
			}
			deliver(std::move(f));
		}
	}

	void Net::broadcast(uint8_t type, const Bytes& payload)
	{
		const bool game = type == kFrame || type == kState;
		for (Link* link : links())
			if (link->alive && link->seat >= 0 && (!game || link->at == Link::At::Playing) && !link->send(type, payload))
				lose(*link);
	}

	void Net::deliver(Frame frame)
	{
		std::lock_guard lock(m_mutex);
		m_lastFrame = frame.number;
		if (!m_host)
			for (const auto& [seat, serial] : frame.from)
				for (Member& m : m_roster)
					if (m.seat == seat)
						m.serial = serial;
		m_frames.push_back(std::move(frame));
	}

	int Net::sinceOrder()
	{
		const uint32_t at = m_orderAt.exchange(0);
		return at ? int(nowMs() - at) : -1;
	}

	void Net::submit(Bytes command)
	{
		if (m_watcher) // (no say: the host would end the link)
			return;
		if (uint32_t none = 0; !m_host)
			m_orderAt.compare_exchange_strong(none, nowMs() | 1);
		stamp("gives kind %d message %d", command.empty() ? -1 : int(command[0]), command.size() >= 9 ? int(command[5]) + 256 * int(command[6]) : -1);
		if (m_host)
		{
			// (numbered and kept as a player's, for this one may be a player's again: follow)
			Bytes b;
			std::lock_guard lock(m_mutex);
			put32(b, ++m_serial);
			b.insert(b.end(), command.begin(), command.end());
			m_sent.push_back({ m_serial, std::move(b) });
			if (m_sent.size() > kSentKept)
				m_sent.pop_front();
			m_pending.push_back({ std::move(command), m_seat, m_serial });
		}
		else if (!m_links.empty())
		{
			// (numbered, and kept a while: what the host has not had when the link breaks is sent again)
			Bytes b;
			Link& host = *m_links.front();
			std::lock_guard sending(host.sending);
			{
				std::lock_guard lock(m_mutex);
				put32(b, ++m_serial);
				b.insert(b.end(), command.begin(), command.end());
				m_sent.push_back({ m_serial, b });
				if (m_sent.size() > kSentKept)
					m_sent.pop_front();
			}
			if (!m_away)
				host.sendNow(kSubmit, b);
		}
	}

	bool Net::isHeal(const Frame& frame)
	{
		return std::ranges::any_of(frame.commands, [](const Bytes& c) { return !c.empty() && c[0] == kHealOrder; });
	}

	void Net::requestHeal()
	{
		m_healing = true;
		submit({ kHealOrder });
	}

	void Net::sendState(uint32_t frame, const Bytes& state)
	{
		Bytes b;
		b.reserve(state.size() + 4);
		put32(b, frame);
		b.insert(b.end(), state.begin(), state.end());
		broadcast(kState, b);
		std::lock_guard lock(m_mutex);
		feedWatchers(kState, b, frame);
	}

	bool Net::hides()
	{
		return g_hides;
	}

	void Net::setHides(bool on)
	{
		g_hides = on;
	}

	bool Net::sendView(int seat, uint32_t number, const Bytes& change, const Bytes& told)
	{
		Bytes b;
		put32(b, number);
		put32(b, uint32_t(change.size()));
		b.insert(b.end(), change.begin(), change.end());
		b.insert(b.end(), told.begin(), told.end());
		for (Link* link : links())
			if (link->alive && link->seat == seat && link->at == Link::At::Playing)
			{
				if (link->send(kState, b))
					return true;
				lose(*link);
			}
		return false;
	}

	std::vector<std::pair<Net::Bytes, Net::Bytes>> Net::takeViews()
	{
		std::lock_guard lock(m_mutex);
		std::vector<std::pair<Bytes, Bytes>> out;
		for (const auto& [number, both] : m_states)
		{
			Cursor c{ both };
			Bytes change = c.bytes(c.u32());
			if (c.ok)
				out.push_back({ std::move(change), Bytes(both.begin() + ptrdiff_t(c.at), both.end()) });
		}
		m_states.clear();
		return out;
	}

	uint32_t Net::askSoon(const Bytes& question)
	{
		Link* host = links().empty() ? nullptr : links().front();
		if (m_host || !host || !host->alive)
			return 0;
		if (m_watcher) // (a watcher has no say, and its host lets it go for asking: it has the whole game, so nothing is to be asked)
		{
			static bool told = false;
			if (!std::exchange(told, true))
				std::printf("ERROR: a watcher would ask the referee (%d, hidden %d)\n", question.empty() ? -1 : int(question[0]), int(hides()));
			return 0;
		}
		uint32_t number = 0;
		{
			std::lock_guard lock(m_mutex);
			number = ++m_question;
			m_answers[number] = std::nullopt;
		}
		Bytes b;
		put32(b, number);
		b.insert(b.end(), question.begin(), question.end());
		if (host->send(kQuestion, b))
			return number;
		forget(number);
		return 0;
	}

	bool Net::takeAnswer(uint32_t number, Bytes& words)
	{
		std::lock_guard lock(m_mutex);
		const auto it = m_answers.find(number);
		if (it == m_answers.end() || !it->second)
			return false;
		words = std::move(*it->second);
		m_answers.erase(it);
		return true;
	}

	void Net::forget(uint32_t number)
	{
		std::lock_guard lock(m_mutex);
		m_answers.erase(number);
	}

	std::optional<Net::Bytes> Net::ask(const Bytes& question, int milliseconds)
	{
		const uint32_t number = askSoon(question);
		if (!number)
			return {};
		return waitAnswer(number, milliseconds);
	}

	std::optional<Net::Bytes> Net::waitAnswer(uint32_t number, int milliseconds)
	{
		std::unique_lock lock(m_mutex);
		const auto it = m_answers.find(number);
		if (it == m_answers.end())
			return {};
		m_answered.wait_for(lock, std::chrono::milliseconds(milliseconds), [&] { return it->second.has_value(); });
		return std::move(m_answers.extract(it).mapped());
	}

	std::vector<Net::Question> Net::takeQuestions()
	{
		std::lock_guard lock(m_mutex);
		return std::exchange(m_questions, {});
	}

	void Net::answer(const Question& question, const Bytes& words)
	{
		Bytes b;
		put32(b, question.number);
		b.insert(b.end(), words.begin(), words.end());
		for (Link* link : links())
			if (link->alive && link->seat == question.seat)
				link->send(kTruth, b);
	}

	Net::Bytes Net::takeState(uint32_t frame)
	{
		std::lock_guard lock(m_mutex);
		Bytes state;
		if (const auto it = m_states.find(frame); it != m_states.end())
			state = std::move(it->second);
		m_states.erase(m_states.begin(), m_states.upper_bound(frame));
		return state;
	}

	void Net::healed(uint32_t frame)
	{
		std::lock_guard lock(m_mutex);
		m_healedFrame = frame;
		m_chain = 0;
		m_checksums.clear();
		m_pieces.clear();
		std::erase_if(m_theirs, [&](const Theirs& t) { return t.check.frame < frame; });
		m_pieceOut.clear();
		m_asked = m_reported = false;
		m_problem.clear();
		m_apart = false;
		m_healing = false;
	}

	int Net::framesBehind(int seat)
	{
		std::lock_guard lock(m_mutex);
		for (const auto& link : m_links)
			if (link->alive && link->seat == seat && link->at == Link::At::Playing)
				return int(m_nextFrame) - int(uint32_t(link->acked));
		return 0;
	}

	bool Net::viewsWaiting() const
	{
		std::lock_guard lock(m_mutex);
		return !m_host && hides() && !m_states.empty();
	}

	bool Net::takeFrame(Frame& frame)
	{
		std::lock_guard lock(m_mutex);
		if (m_frames.empty())
			return false;
		if (!m_host && isHeal(m_frames.front()) && !m_states.contains(m_frames.front().number))
			return false;
		frame = std::move(m_frames.front());
		m_frames.pop_front();
		frame.stateOnly = std::exchange(m_stateFirst, false);
		for (const Bytes& c : frame.commands)
			m_orders.push_back(std::format("frame {}: an order of kind {}, {} bytes", frame.number, c.empty() ? 0 : int(c[0]), c.size()));
		while (m_orders.size() > 100)
			m_orders.pop_front();
		return true;
	}

	size_t Net::framesWaiting() const
	{
		std::lock_guard lock(m_mutex);
		return m_frames.size();
	}

	// A player may have run a frame before the host has: their checksum waits for the host's.
	void Net::compareChecksums()
	{
		std::erase_if(m_theirs, [&](const Theirs& t) {
			for (const Check& mine : m_checksums)
			{
				if (mine.frame != t.check.frame || mine.piece != t.check.piece)
					continue;
				if (mine.value == t.check.value)
				{
					++m_matched;
					return true;
				}
				const auto kept = std::ranges::find(m_pieces, t.check.frame, &Kept::frame);
				const std::string what = !mine.piece || kept == m_pieces.end() || !m_pieceName ? std::string() : m_pieceName(kept->piece.index);
				if (!mine.piece || m_strict)
				{
					if (m_problem.empty())
					{
						m_problem = std::format("out of sync at frame {}", t.check.frame);
						std::printf("  multiplayer: player %d is out of sync at frame %u (%llX, the host %llX)%s%s\n", t.seat, t.check.frame,
							static_cast<unsigned long long>(t.check.value), static_cast<unsigned long long>(mine.value), what.empty() ? "" : ": ", what.c_str());
						std::fflush(stdout);
					}
					foundApart();
				}
				else if (!m_asked)
					std::printf("  multiplayer: player %d has another %s at frame %u, the game core's checksum decides\n", t.seat, what.c_str(), t.check.frame);
				if (mine.piece && !m_asked && kept != m_pieces.end())
				{
					m_asked = true;
					m_pieceSeat = t.seat;
					put32(m_pieceOut, t.check.frame);
					const Bytes packed = kept->piece.packed();
					m_pieceOut.insert(m_pieceOut.end(), packed.begin(), packed.end());
				}
				return true;
			}
			return t.check.frame < m_executed; // (run already, and no check of the host's: nothing to wait for)
		});
		if (m_theirs.size() > 1024) // (more than any players can have waiting)
			m_theirs.clear();
	}

	void Net::foundApart()
	{
		if (!m_apart.exchange(true))
			m_apartSince = std::chrono::steady_clock::now();
	}

	bool Net::takeApart()
	{
		if (!m_apart)
			return false;
		{
			// (the checksum may tell before the pieces do: a round of those takes some seconds)
			std::lock_guard lock(m_mutex);
			if (!m_reported && std::chrono::steady_clock::now() - m_apartSince < std::chrono::seconds(5))
				return false;
		}
		return m_apart.exchange(false);
	}

	// (not while m_mutex is held: the link may be slow)
	void Net::sendPiece()
	{
		Bytes out;
		Link* to = nullptr;
		{
			std::lock_guard lock(m_mutex);
			if (m_pieceOut.empty())
				return;
			out = std::exchange(m_pieceOut, {});
			for (auto& link : m_links)
				if (link->alive && link->seat == m_pieceSeat)
					to = link.get();
		}
		if (to)
			to->send(kPiece, out);
	}

	void Net::pieceFromHost(const Bytes& payload)
	{
		Cursor c{ payload };
		const uint32_t frame = c.u32();
		StatePiece host;
		if (!c.ok || !host.unpack(Bytes(payload.begin() + 4, payload.end())))
			return;
		std::string words;
		{
			std::lock_guard lock(m_mutex);
			const auto kept = std::ranges::find(m_pieces, frame, &Kept::frame);
			if (kept == m_pieces.end())
				return;
			const auto place = [&](const void* from) { return m_place ? m_place(from) : std::string("?"); };
			words = std::format("turn {}, frame {}: {} is not the same as the host's\nrules {}, mod \"{}\"\n\n", kept->piece.turn, frame,
				m_pieceName ? m_pieceName(host.index) : std::to_string(host.index), m_rules, m_mod);
			words += difference(host, kept->piece, place);
			words += "\nThe last orders:\n";
			for (const std::string& order : m_orders)
				words += order + "\n";
		}
		words.resize(std::min<size_t>(words.size(), kOrderMax - 1024));
		writeReport(words, -1);
		Bytes b;
		for (const char ch : words)
			b.push_back(std::byte(ch));
		m_links.front()->send(kReport, b);
	}

	void Net::writeReport(const std::string& text, int seat) const
	{
		if (m_reportFolder.empty())
			return;
		std::error_code ec;
		std::filesystem::create_directories(m_reportFolder, ec);
		const std::time_t now = std::time(nullptr);
		std::tm local{};
#ifdef _WIN32
		localtime_s(&local, &now);
#else
		localtime_r(&now, &local);
#endif
		char when[32];
		std::strftime(when, sizeof(when), "%Y-%m-%d %H-%M-%S", &local);
		const auto file = m_reportFolder / std::format("out of sync {}{}.txt", when, seat < 0 ? std::string() : std::format(" player {}", seat));
		if (std::ofstream out(file, std::ios::binary); out << text)
			std::printf("  multiplayer: what differs is in %s\n", file.string().c_str());
		std::fflush(stdout);
	}

	void Net::checkPiece(uint32_t frame, StatePiece piece, bool strict)
	{
		const uint64_t mark = piece.mark();
		{
			std::lock_guard lock(m_mutex);
			m_strict = strict;
			m_chainTurn = piece.turn;
			if (strict)
				chain(mark);
			// (as long as a difference in it can still be found: the host is at most kMaxLead ahead)
			m_pieces.push_back({ frame, std::move(piece) });
			while (m_pieces.size() > 2 * kMaxLead / kPieceEvery + 2)
				m_pieces.pop_front();
			if (m_host)
			{
				m_checksums.push_back({ frame, true, mark });
				compareChecksums();
			}
		}
		if (m_host)
			sendPiece();
		else if (!m_links.empty())
		{
			Bytes b;
			for (const uint32_t v : { frame, 2u, uint32_t(mark), uint32_t(mark >> 32) })
				put32(b, v);
			m_links.front()->send(kAck, b);
		}
	}

	// All that has been checked since the games were last made alike, in one number: the same in every game after the same frame.
	// A server's lobby is told it once a turn, so that it too knows whether they are.
	void Net::chain(uint64_t mark)
	{
		m_chain = (m_chain ^ mark) * 0x9E3779B97F4A7C15ull;
		m_chain ^= m_chain >> 29;
	}

	void Net::executed(uint32_t frame, int checksum)
	{
		const bool has = frame % kChecksumEvery == 0 && (m_host || !hides()); // (a player who is shown a part has nothing to compare)
		{
			std::lock_guard lock(m_mutex);
			m_executed = frame + 1;
			if (has)
			{
				chain(uint32_t(checksum));
				if (relayed() && !m_watcher && m_chainTurn != std::exchange(m_toldTurn, m_chainTurn)) // (a watcher says nothing but what watch.go lets it)
					Door::get()->tell(std::format("check {} {} {:016x}", m_chainTurn, frame, m_chain));
			}
			if (m_host && has)
			{
				m_checksums.push_back({ frame, false, uint32_t(checksum) });
				Bytes b;
				put32(b, frame);
				put32(b, uint32_t(checksum));
				feedWatchers(kWatchSum, b, frame);
			}
			if (m_watcher && has && !m_host) // (the host's may come before or after)
			{
				m_ownSums[frame] = uint32_t(checksum);
				if (const auto at = m_hostSums.find(frame); at != m_hostSums.end() && at->second != uint32_t(checksum))
					m_outOfStep = true;
				while (m_ownSums.size() > 16)
					m_ownSums.erase(m_ownSums.begin());
			}
			if (m_host)
				compareChecksums();
			if (m_checksums.size() > 64)
				m_checksums.erase(m_checksums.begin(), m_checksums.end() - 64);
		}
		if (m_host)
			sendPiece();
		else if (!m_links.empty())
		{
			// (the check before the frame's own word, which lets the host go on)
			Bytes b;
			if (has)
			{
				for (const uint32_t v : { frame, 1u, uint32_t(checksum), 0u })
					put32(b, v);
				m_links.front()->send(kAck, b);
				b.clear();
			}
			for (const uint32_t v : { frame, 0u, 0u, 0u })
				put32(b, v);
			m_links.front()->send(kAck, b);
		}
	}

	void Net::notify(Notice what, const std::vector<int>& seats)
	{
		Bytes b;
		put32(b, uint32_t(what));
		put32(b, uint32_t(seats.size()));
		for (const int seat : seats)
			put32(b, uint32_t(seat));
		broadcast(kNotice, b);
	}

	std::optional<Net::Told> Net::takeNotice()
	{
		std::lock_guard lock(m_mutex);
		if (m_notices.empty())
			return std::nullopt;
		Told told = std::move(m_notices.front());
		m_notices.pop_front();
		return told;
	}

	std::optional<Net::Came> Net::pollReturning()
	{
		if (!m_host || m_listener == ~uintptr_t(0) || m_moveStage == 4)
			return std::nullopt;
		if (m_rosterOld.exchange(false))
			tellRoster();
		std::unique_ptr<Link> link = knock();
		if (!link)
			return std::nullopt;
		if (link->watcher)
		{
			std::lock_guard lock(m_mutex);
			std::erase_if(m_watchers, [](const auto& w) { return w->over(); });
			if (m_watchers.size() >= kWatchersMost || hides())
			{
				Bytes b;
				putText(b, "full");
				link->send(kRefuse, b);
				shutLink(link->socket, kNoMore);
				closeLink(link->socket);
				return std::nullopt;
			}
			const std::string name = link->name;
			std::printf("  multiplayer: a watcher came\n");
			std::fflush(stdout);
			m_watchers.push_back(std::make_shared<Watcher>(std::move(link)));
			return Came{ -1, true, name, true };
		}
		const uint64_t mark = link->key != 0 ? markOf(link->key) : 0;
		// (one whose game has gone on with a newer host, or this very player)
		if ((link->epoch > m_epoch && !relayed()) || (mark != 0 && mark == markOf(m_key)))
		{
			Bytes b;
			putText(b, "yours");
			link->send(kRefuse, b);
			shutLink(link->socket, kNoMore);
			closeLink(link->socket);
			return std::nullopt;
		}
		int seat = -1;
		bool known = false;
		Bytes backText;
		Link* before = nullptr;
		{
			std::lock_guard lock(m_mutex);
			const auto linkOf = [&](int p) -> Link* {
				const auto it = std::ranges::find_if(m_links, [&](const auto& l) { return l->alive && l->seat == p; });
				return it == m_links.end() ? nullptr : it->get();
			};
			// (its own seat, though the host may not have noticed yet that the link before is dead)
			for (const auto& [p, s] : m_seats)
				if (mark != 0 && s.mark == mark && (link->given < 0 || link->given == p))
					seat = p, known = true;
			if (!known && link->given >= 0 && m_seats.contains(link->given))
				seat = link->given; // (whoever was linked there: the lobby knows whose it is)
			else if (link->given >= 0 && !known)
				link->wanted = -1;
			if (!known && seat < 0 && m_seats.contains(link->wanted) && !linkOf(link->wanted))
				seat = link->wanted;
			for (auto it = m_seats.begin(); seat < 0 && it != m_seats.end(); ++it)
				if (!linkOf(it->first))
					seat = it->first;
			if (seat >= 0)
			{
				before = linkOf(seat);
				link->seat = seat;
				Seat& s = m_seats[seat];
				if (!known)
				{
					link->key = newKey(); // (told with the welcome)
					s.mark = markOf(link->key);
				}
				s.address = link->address;
				put32(backText, s.serial);
				put32(backText, s.retired || std::exchange(s.before, false)); // (orders the server never had are of no use now)
			}
		}
		if (seat < 0)
		{
			std::printf("  multiplayer: a player refused: every seat is taken\n");
			std::fflush(stdout);
			Bytes b;
			putText(b, "full");
			link->send(kRefuse, b);
			shutLink(link->socket, kNoMore);
			closeLink(link->socket);
			return std::nullopt;
		}
		if (before)
			lose(*before);
		const bool needsGame = !known || !link->hasGame;
		std::printf("  multiplayer: the player at seat %d is back%s\n", seat, needsGame ? " and gets the game" : "");
		std::fflush(stdout);
		const std::string name = link->name;
		Link& l = *link;
		l.at = needsGame ? Link::At::Loading : Link::At::Ready;
		{
			std::lock_guard lock(m_mutex);
			m_links.push_back(std::move(link));
			if (!needsGame)
				m_ready.push_back(seat);
		}
		if (!needsGame)
		{
			l.send(kBack, backText);
			l.reader = std::thread([this, &l] { readLoop(l); });
		}
		return Came{ seat, needsGame, name };
	}

	void Net::welcomeBack(int seat, const std::vector<int>& humans, Bytes save)
	{
		for (Link* link : links())
			if (link->alive && link->seat == seat && link->at == Link::At::Loading && !link->reader.joinable())
			{
				uint32_t serial = 0; // (a new program counts on)
				{
					std::lock_guard lock(m_mutex);
					serial = m_seats[seat].serial;
				}
				// (sent by its own thread: a slow link holds up nobody)
				link->reader = std::thread([this, link, b = welcomeText(seat, humans, save, m_options, link->key, true, m_patience, serial, m_epoch)] {
					if (link->send(kWelcome, b))
						readLoop(*link);
					else
						lose(*link);
				});
			}
	}

	std::map<int, uint64_t> Net::seatMarks() const
	{
		std::lock_guard lock(m_mutex);
		std::map<int, uint64_t> marks;
		for (const auto& [seat, s] : m_seats)
			if (s.mark != 0)
				marks[seat] = s.mark;
		return marks;
	}

	void Net::setSeatMarks(const std::map<int, uint64_t>& marks)
	{
		std::lock_guard lock(m_mutex);
		for (const auto& [seat, mark] : marks)
			if (const auto at = m_seats.find(seat); at != m_seats.end())
			{
				at->second.mark = mark;
				at->second.before = true;
			}
	}

	bool Net::hasNotice() const
	{
		std::lock_guard lock(m_mutex);
		return !m_notices.empty();
	}

	std::vector<int> Net::takeReady()
	{
		std::lock_guard lock(m_mutex);
		std::vector<int> ready = std::exchange(m_ready, {});
		std::erase_if(ready, [&](int seat) {
			return std::ranges::none_of(m_links, [&](const auto& l) { return l->alive && l->seat == seat && l->at == Link::At::Ready; });
		});
		return ready;
	}

	void Net::letIn(const std::vector<int>& seats)
	{
		std::lock_guard lock(m_mutex);
		m_letIn.insert(m_letIn.end(), seats.begin(), seats.end());
	}

	void Net::retire(const std::vector<int>& seats)
	{
		std::lock_guard lock(m_mutex);
		for (const int seat : seats)
			m_seats[seat].retired = true;
		m_rosterOld = true;
	}

	std::vector<int> Net::seatsBack(const Frame& frame)
	{
		std::vector<int> seats;
		for (const Bytes& command : frame.commands)
			if (!command.empty() && command[0] == kHealOrder)
			{
				Cursor c{ command, 1 };
				while (c.at + 4 <= command.size())
					seats.push_back(int(c.u32()));
			}
		return seats;
	}

	std::vector<int> Net::present() const
	{
		std::lock_guard lock(m_mutex);
		std::vector<int> seats;
		for (const auto& link : m_links)
			if (link->alive && link->seat >= 0 && link->at >= Link::At::Ready)
				seats.push_back(link->seat);
		return seats;
	}

	std::vector<std::pair<int, int>> Net::takeVotes()
	{
		std::lock_guard lock(m_mutex);
		return std::exchange(m_votes, {});
	}

	void Net::vote(int seat)
	{
		Bytes b;
		put32(b, uint32_t(seat));
		if (!m_host && !m_links.empty())
			m_links.front()->send(kVote, b);
	}

	void Net::setTeams(std::vector<int> bySeat)
	{
		std::lock_guard lock(m_mutex);
		m_teams = std::move(bySeat);
	}

	void Net::say(Said said)
	{
		Bytes b;
		put32(b, uint32_t(said.from));
		put32(b, uint32_t(said.target));
		if (said.text.size() > kChatMax)
			said.text.resize(kChatMax);
		putText(b, said.text);
		if (m_host)
		{
			// (said to one player: to that player's game and the speaker's, no other's. Said to a team
			// goes to all, and each game shows it to the team: who is of which team is the game's to know.)
			if (said.target >= 0)
			{
				for (Link* link : links())
					if (link->alive && (link->seat == said.target || link->seat == said.from) && !link->send(kChat, b))
						lose(*link);
				if (said.target != m_seat && said.from != m_seat)
					return;
			}
			else if (hides() && said.target != kToAll)
			{
				std::vector<int> teams;
				{
					std::lock_guard lock(m_mutex);
					teams = m_teams;
				}
				const auto teamOf = [&](int seat) { return seat >= 0 && size_t(seat) < teams.size() ? teams[size_t(seat)] : -1; };
				for (Link* link : links())
					if (link->alive && (link->seat == said.from || (said.target == kToTeam && teamOf(link->seat) >= 0 && teamOf(link->seat) == teamOf(said.from))) && !link->send(kChat, b))
						lose(*link);
			}
			else
				broadcast(kChat, b);
			std::lock_guard lock(m_mutex);
			m_said.push_back(std::move(said));
		}
		else if (!m_links.empty())
			m_links.front()->send(kChat, b);
	}

	std::vector<Net::Said> Net::takeSaid()
	{
		std::lock_guard lock(m_mutex);
		return std::exchange(m_said, {});
	}

	std::vector<int> Net::takeLostSeats()
	{
		std::lock_guard lock(m_mutex);
		return std::exchange(m_lostSeats, {});
	}

	std::string Net::status() const
	{
		std::lock_guard lock(m_mutex);
		if (!m_problem.empty())
			return "multiplayer: " + m_problem;
		if (m_away)
			return "multiplayer: the link to the host is broken";
		size_t alive = 0;
		for (const auto& link : m_links)
			alive += link->alive ? 1 : 0;
		return m_host ? std::format("multiplayer host, {} other player{}, {} checks in sync", alive, alive == 1 ? "" : "s", m_matched)
					  : std::string("multiplayer");
	}

	void Net::welcomeWatchers(const std::vector<int>& humans, const Bytes& save)
	{
		std::lock_guard lock(m_mutex);
		for (const auto& w : m_watchers)
			if (!w->started && !w->over())
			{
				w->put(kWelcome, welcomeText(-1, humans, save, m_options, 0, true, m_patience, 0, m_epoch));
				Watcher::start(w);
			}
	}

	void Net::sendWatchState(uint32_t frame, const Bytes& state)
	{
		Bytes b;
		b.reserve(state.size() + 4);
		put32(b, frame);
		b.insert(b.end(), state.begin(), state.end());
		std::lock_guard lock(m_mutex);
		for (const auto& w : m_watchers)
			if (w->at == Watcher::At::Playing && w->from == frame)
				w->put(kState, b);
	}

	void Net::feedWatchers(uint8_t type, const Bytes& payload, uint32_t after)
	{
		for (const auto& w : m_watchers)
			if (w->at == Watcher::At::Playing && w->from < after)
				w->put(type, payload);
	}

	size_t Net::watchers() const
	{
		std::lock_guard lock(m_mutex);
		return size_t(std::ranges::count_if(m_watchers, [](const auto& w) { return !w->over(); }));
	}
}
