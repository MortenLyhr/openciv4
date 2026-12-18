#include "Net.h"

#include <winsock2.h>
#include <ws2tcpip.h>

#include "Door.h"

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
			kPing = 6,    // either way, every second: still here (read and dropped)
			kRefuse = 8,  // the host to a player who cannot play in its game: why (Net::refusal)
			kNotice = 7,  // the host to everyone: of the game itself (Net::Notice, the seats it is about)
		};

		// A link that says nothing for this long is gone, though its socket is still open: a
		// computer asleep, a network lost (TCP alone would wait for ever, and the game with it).
		// OC4_MP_TIMEOUT=<seconds> changes it.
		constexpr auto kPingEvery = std::chrono::seconds(1);
		int timeoutSeconds()
		{
			static const int seconds = [] {
				const char* s = std::getenv("OC4_MP_TIMEOUT");
				const int v = s ? std::atoi(s) : 0;
				return v > 0 ? v : 20;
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
		// (the longest message: the host's, with the game; a player's, an order)
		constexpr uint32_t kGameMax = 256u << 20, kOrderMax = 64u << 10;
		constexpr auto kFrameTime = std::chrono::milliseconds(33);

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
				shutdown(s, how);
		}
		void closeLink(SOCKET s)
		{
			if (Door* door = Door::get())
				door->shut(uint32_t(s));
			else
				closesocket(s);
		}
	}

	struct Net::Link
	{
		SOCKET socket = INVALID_SOCKET;
		int seat = -1;
		int wanted = -1; // (the host's: the seat the player asks for again)
		std::mutex sending;
		std::thread reader;
		std::atomic<bool> alive = true;
		int refused = 0; // orders left out (the reader's own)
		std::atomic<uint32_t> acked = 0; // frames it has run

		bool send(uint8_t type, const Bytes& payload)
		{
			Bytes head;
			put32(head, uint32_t(payload.size() + 1));
			head.push_back(std::byte(type));
			std::lock_guard lock(sending);
			return alive && sendAll(socket, reinterpret_cast<const char*>(head.data()), head.size()) &&
				sendAll(socket, reinterpret_cast<const char*>(payload.data()), payload.size());
		}

		// "Still here". Not while something else is being sent, which says as much: a player slowly
		// getting a large save must not keep the others from hearing the host.
		bool ping()
		{
			const std::unique_lock lock(sending, std::try_to_lock);
			const char message[5] = { 1, 0, 0, 0, char(kPing) };
			return !lock.owns_lock() || sendAll(socket, message, sizeof(message));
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

	Net& Net::get()
	{
		static Net net;
		return net;
	}

	void Net::listen(uint16_t port, bool onlyHere)
	{
		if (Door* door = Door::get())
		{
			Starter* starter = Starter::get();
			const std::string number = std::to_string(port);
			const std::string may = !starter ? "no" : onlyHere ? starter->ask({ "host", number, "here" }) : starter->ask({ "host", number });
			if (may == "no")
				throw NotAllowed();
			if (may != "yes")
				throw std::runtime_error(std::format("multiplayer: cannot listen on port {}", port));
			door->setMost(4u << 20);
			m_listener = 0;
			m_host = true;
			return;
		}
		startWinsock();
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
		m_host = true;
	}

	namespace
	{
		// (what a hello of this protocol has after the seat; changed when the messages change)
		constexpr uint32_t kProtocol = 0x4F433405;
		constexpr auto kHelloTime = std::chrono::seconds(5);
		constexpr uint32_t kHelloMax = 1024;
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

		std::string text(Cursor& c)
		{
			const Net::Bytes b = c.bytes(c.u32());
			return { reinterpret_cast<const char*>(b.data()), b.size() };
		}

		bool readable(SOCKET s)
		{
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
		if (Door* door = Door::get())
			while (const uint32_t c = door->accept())
			{
				if (m_knocks.size() >= kKnocksMax)
					door->shut(c);
				else
					m_knocks.push_back({ uintptr_t(c), std::chrono::steady_clock::now() + kHelloTime });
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
			m_knocks.push_back({ uintptr_t(s), std::chrono::steady_clock::now() + kHelloTime });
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
			m_knocks.erase(m_knocks.begin() + ptrdiff_t(i));
			auto link = std::make_unique<Link>();
			link->socket = s;
			uint8_t type = 0;
			Bytes hello;
			if (drop || !link->receive(type, hello, kHelloMax) || type != kHello)
			{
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
			link->wanted = int(Cursor{ hello }.u32());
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
				std::lock_guard lock(m_mutex);
				m_links.push_back(std::move(link));
			}
			startPinging();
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
		for (auto& l : m_links)
		{
			Link& link = *l;
			if (link.seat < 0)
				continue;
			Bytes b;
			put32(b, uint32_t(link.seat));
			put32(b, uint32_t(humans.size()));
			for (const int h : humans)
				put32(b, uint32_t(h));
			put32(b, uint32_t(save.size()));
			b.insert(b.end(), save.begin(), save.end());
			put32(b, uint32_t(m_options.size()));
			for (const auto& [id, on] : m_options)
			{
				putText(b, id);
				put32(b, on);
			}
			// (a player who has just left: the game begins all the same, and waits for them as for one
			// lost later on)
			if (!link.send(kWelcome, b))
				lose(link);
		}
	}

	void Net::join(const std::string& address, int wantedSeat)
	{
		if (Door* door = Door::get())
		{
			{
				std::lock_guard lock(m_mutex);
				m_welcomes.clear();
				m_notices.clear();
				m_rehost = false;
				m_refused.clear();
			}
			m_cancelJoin = false;
			door->setMost(size_t(kGameMax) + (1u << 20));
			door->forget();
			Starter* starter = Starter::get();
			const bool may = starter && starter->ask({ "join", address }) == "yes";
			const uint32_t c = may ? door->reached(40000, m_cancelJoin) : 0;
			if (m_cancelJoin)
			{
				if (c != 0)
					door->shut(c);
				throw std::runtime_error("multiplayer: cancelled");
			}
			if (c == 0)
				throw std::runtime_error("multiplayer: cannot reach " + address);
			greet(uintptr_t(c), wantedSeat);
			return;
		}
		startWinsock();
		const size_t colon = address.rfind(':');
		const std::string name = colon == std::string::npos ? address : address.substr(0, colon);
		const std::string port = colon == std::string::npos ? "2056" : address.substr(colon + 1);
		addrinfo hints{}, *found = nullptr;
		hints.ai_socktype = SOCK_STREAM;
		hints.ai_protocol = IPPROTO_TCP;
		if (getaddrinfo(name.c_str(), port.c_str(), &hints, &found) != 0 || !found)
			throw std::runtime_error("multiplayer: no such host " + address);
		{
			// (no welcome left from a join given up)
			std::lock_guard lock(m_mutex);
			m_welcomes.clear();
			m_notices.clear();
			m_rehost = false;
			m_refused.clear();
		}
		// (the host may still be loading its game: half a minute of tries, each given up after a few
		// seconds, and all of them as soon as the player cancels: cancelJoin)
		m_cancelJoin = false;
		SOCKET s = INVALID_SOCKET;
		for (int attempt = 0; attempt < 30 && s == INVALID_SOCKET && !m_cancelJoin; ++attempt)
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
		greet(uintptr_t(s), wantedSeat);
	}

	// The host reached: who this is, and what it says from now on.
	void Net::greet(uintptr_t s, int wantedSeat)
	{
		auto link = std::make_unique<Link>();
		link->socket = SOCKET(s);
		Bytes hello;
		put32(hello, uint32_t(wantedSeat));
		put32(hello, kProtocol);
		putText(hello, m_rules);
		putText(hello, m_mod);
		const mods::ModMark mine = modFiles();
		for (const std::string* part : { &mine.coreFile, &mine.core, &mine.coreVersion, &mine.scripts, &mine.data })
			putText(hello, *part);
		link->send(kHello, hello);
		{
			std::lock_guard lock(m_mutex);
			m_links.push_back(std::move(link));
		}
		m_host = false;
		Link& host = *m_links.back();
		host.reader = std::thread([this, &host] { readLoop(host); });
		startPinging();
	}

	void Net::cancelJoin()
	{
		m_cancelJoin = true;
		// (linked already and waiting to be welcomed: the link dropped, which awaitWelcome hears of)
		std::vector<Link*> links;
		{
			std::lock_guard lock(m_mutex);
			for (auto& link : m_links)
				links.push_back(link.get());
		}
		for (Link* link : links)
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
		return w;
	}

	std::optional<bool> Net::option(const std::string& id) const
	{
		const auto it = m_options.find(id);
		return m_active && it != m_options.end() ? std::optional(it->second) : std::nullopt;
	}

	void Net::start()
	{
		if (m_host) // (those who left while the game was made ready: awaited, as if they left now)
			for (const auto& link : m_links)
				if (!link->alive && link->seat >= 0)
					m_lostSeats.push_back(link->seat);
		for (const Knock& k : m_knocks) // (came too late to play)
			closeLink(SOCKET(k.socket));
		m_knocks.clear();
		m_active = true;
		m_running = true;
		if (!m_host)
			return;
		for (auto& link : m_links)
		{
			Link& l = *link;
			l.reader = std::thread([this, &l] { readLoop(l); });
		}
		m_producer = std::thread([this] { produceLoop(); });
	}

	void Net::stop()
	{
		m_running = false;
		m_active = false;
		m_pinging = false;
		if (m_pinger.joinable())
			m_pinger.join();
		for (auto& link : m_links)
		{
			link->alive = false;
			shutLink(link->socket, SD_BOTH);
			closeLink(link->socket);
		}
		if (m_listener != ~uintptr_t(0) && !Door::get())
			closesocket(SOCKET(m_listener));
		if (m_producer.joinable())
			m_producer.join();
		for (auto& link : m_links)
			if (link->reader.joinable())
				link->reader.join();
		m_links.clear();
		for (auto& link : m_gone)
			closeLink(link->socket);
		for (const Knock& k : m_knocks)
			closeLink(SOCKET(k.socket));
		m_knocks.clear();
		m_gone.clear();
	}

	void Net::readLoop(Link& link)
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
				if (!c.ok)
					break;
				std::lock_guard lock(m_mutex);
				m_welcomes.push_back(std::move(w));
				g_welcomed.notify_all();
			}
			else if (type == kFrame && !m_host)
			{
				Frame f;
				f.number = c.u32();
				const uint32_t n = c.u32();
				for (uint32_t i = 0; i < n && c.ok; ++i)
					f.commands.push_back(c.bytes(c.u32()));
				if (!c.ok)
					break;
				deliver(std::move(f));
			}
			else if (type == kRefuse && !m_host)
			{
				std::lock_guard lock(m_mutex);
				m_refused = text(c);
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
				std::lock_guard lock(m_mutex);
				if (told.what == Notice::Rehost || told.what == Notice::Resync)
					m_rehost = true;
				m_notices.push_back(std::move(told));
				g_welcomed.notify_all();
			}
			else if (type == kSubmit && m_host)
			{
				// (an order in another player's name, or one that would harm the game: left out)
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
				std::lock_guard lock(m_mutex);
				m_pending.push_back(std::move(payload));
			}
			else if (type == kAck && m_host)
			{
				const uint32_t frame = c.u32(), what = c.u32();
				const uint64_t low = c.u32(), high = c.u32();
				if (what == 0)
					link.acked = frame + 1;
				else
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
			else if (type == kState && !m_host)
			{
				const uint32_t frame = c.u32();
				if (!c.ok)
					break;
				std::lock_guard lock(m_mutex);
				m_state = std::pair{ frame, Bytes(payload.begin() + 4, payload.end()) };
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
		lose(link);
		if (!m_host)
		{
			std::lock_guard lock(m_mutex);
			g_welcomed.notify_all();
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
		if (m_host)
		{
			if (m_running && link.seat >= 0)
			{
				std::printf("  multiplayer: player at seat %d left\n", link.seat);
				std::fflush(stdout);
				m_lostSeats.push_back(link.seat);
			}
		}
		else
		{
			if (m_running)
			{
				m_problem = "the host has left";
				std::printf("  multiplayer: the host has left\n");
				std::fflush(stdout);
			}
			g_welcomed.notify_all();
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
			std::vector<Link*> links;
			{
				std::lock_guard lock(m_mutex);
				for (auto& link : m_links)
					links.push_back(link.get());
			}
			for (Link* link : links)
				if (link->alive && !link->ping())
					lose(*link);
		}
	}

	void Net::produceLoop()
	{
		auto next = std::chrono::steady_clock::now();
		while (m_running)
		{
			next += kFrameTime;
			std::this_thread::sleep_until(next);
			if (std::chrono::steady_clock::now() > next + kFrameTime * 10)
				next = std::chrono::steady_clock::now(); // (a long stall: no burst after it)
			Frame f;
			{
				if (m_paused)
					continue;
				std::lock_guard lock(m_mutex);
				uint32_t slowest = m_executed;
				for (const auto& link : m_links)
					if (link->alive)
						slowest = std::min<uint32_t>(slowest, link->acked);
				if (m_nextFrame >= slowest + kMaxLead)
					continue;
				f.number = m_nextFrame++;
				f.commands.swap(m_pending);
			}
			Bytes b;
			put32(b, f.number);
			put32(b, uint32_t(f.commands.size()));
			for (const Bytes& c : f.commands)
			{
				put32(b, uint32_t(c.size()));
				b.insert(b.end(), c.begin(), c.end());
			}
			broadcast(kFrame, b);
			deliver(std::move(f));
		}
	}

	void Net::broadcast(uint8_t type, const Bytes& payload)
	{
		for (auto& link : m_links)
			if (link->alive && !link->send(type, payload))
				lose(*link);
	}

	void Net::deliver(Frame frame)
	{
		std::lock_guard lock(m_mutex);
		m_frames.push_back(std::move(frame));
	}

	void Net::submit(Bytes command)
	{
		if (m_host)
		{
			std::lock_guard lock(m_mutex);
			m_pending.push_back(std::move(command));
		}
		else if (!m_links.empty())
			m_links.front()->send(kSubmit, command);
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
	}

	Net::Bytes Net::takeState()
	{
		std::lock_guard lock(m_mutex);
		return m_state ? std::exchange(m_state, std::nullopt)->second : Bytes();
	}

	void Net::healed(uint32_t frame)
	{
		std::lock_guard lock(m_mutex);
		m_healedFrame = frame;
		m_checksums.clear();
		m_pieces.clear();
		std::erase_if(m_theirs, [&](const Theirs& t) { return t.check.frame < frame; });
		m_pieceOut.clear();
		m_asked = m_reported = false;
		m_problem.clear();
		m_apart = false;
		m_healing = false;
	}

	bool Net::takeFrame(Frame& frame)
	{
		std::lock_guard lock(m_mutex);
		if (m_frames.empty())
			return false;
		if (!m_host && isHeal(m_frames.front()) && !(m_state && m_state->first == m_frames.front().number))
			return false;
		frame = std::move(m_frames.front());
		m_frames.pop_front();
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

	void Net::executed(uint32_t frame, int checksum)
	{
		const bool has = frame % kChecksumEvery == 0;
		{
			std::lock_guard lock(m_mutex);
			m_executed = frame + 1;
			if (m_host && has)
				m_checksums.push_back({ frame, false, uint32_t(checksum) });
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

	bool Net::pollReturning()
	{
		if (!m_host || m_listener == ~uintptr_t(0))
			return false;
		std::unique_ptr<Link> link = knock();
		if (!link)
			return false;
		std::printf("  multiplayer: a player has come to the game again\n");
		// (kept with the others: it is told what the host does next)
		std::lock_guard lock(m_mutex);
		m_links.push_back(std::move(link));
		return true;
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
		size_t alive = 0;
		for (const auto& link : m_links)
			alive += link->alive ? 1 : 0;
		return m_host ? std::format("multiplayer host, {} other player{}, {} checks in sync", alive, alive == 1 ? "" : "s", m_matched)
					  : std::string("multiplayer");
	}
}
