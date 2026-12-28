#pragma once

// The links of a game that is locked in and has no network. The door (apps/oc4start), which has it, hands
// over one open link, OC4_DOOR=<read>,<write>. Every other player is a channel on it:
//   [kind][channel, 4 bytes][length, 4 bytes][data]
// A server's game (Server.h) in WebAssembly has its lobby (apps/oc4server) at the other end.
// Whom the door lets in or reaches, the game asks for at the starter (Starter.h), not here.
// Or the door is a server's lobby (relay): one link to it for as long as the game is played, made again whenever it breaks.
// The lobby says which player hosts, and gives the others a channel to them; where the host is they need not know.

#include "Starter.h"
#include "WebLink.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <cstring>
#include <deque>
#include <map>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace oc4::host
{
	// What a player's program may say to the host's (the kinds of Net.cpp), message by message: [length, 4 bytes][kind]. A server's
	// lobby looks too (door.go), but does not see what comes directly.
	class MessageCheck
	{
	public:
		bool pass(const char* data, size_t size)
		{
			while (size > 0)
			{
				if (m_left > 0)
				{
					const size_t n = (std::min)(size, size_t(m_left));
					m_left -= uint32_t(n);
					data += n;
					size -= n;
					continue;
				}
				m_head[m_have++] = *data++;
				--size;
				if (m_have == 5)
				{
					uint32_t length = 0;
					std::memcpy(&length, m_head, 4);
					static constexpr uint8_t says[] = { 1, 3, 5, 6, 10, 12, 14, 15, 18, 19, 22 };
					if (length == 0 || length > (64u << 10) || std::ranges::find(says, uint8_t(m_head[4])) == std::end(says))
						return false;
					m_left = length - 1;
					m_have = 0;
				}
			}
			return true;
		}

	private:
		char m_head[5];
		int m_have = 0;
		uint32_t m_left = 0;
	};

	class Door
	{
	public:
		enum Kind : uint8_t { Opened = 3, Data, Closed, Failed, Order, Switched }; // (Switched: what follows on this channel comes directly)

		// The door this game has, if any.
		static Door* get()
		{
			if (s_relay)
				return s_relay;
			static Door* const door = [] () -> Door* {
				HandedFile in, out;
				if (!handedOver("OC4_DOOR", in, out))
					return nullptr;
				Door* d = new Door;
				d->m_in = in;
				d->m_out = out;
				std::thread([d] { d->read(); }).detach();
				return d;
			}();
			return door;
		}

		// The lobby of a server, from now on (a page's one game: once).
		static Door& relay(const std::string& address)
		{
			if (!s_relay)
			{
				s_relay = new Door;
				s_relay->m_address = address;
				// (the player's choice of direct links, as the page said it to the lobby with the link: tools/wasm/servers.js)
				s_relay->m_choice = address.find("direct=1") != address.npos ? 1 : address.find("direct=0") != address.npos ? 0 : -1;
				weblink::directHandler([](uint32_t id, weblink::DirectEvent what, const char* data, size_t size) { s_relay->direct(id, what, data, size); });
				std::thread([d = s_relay] { d->stayLinked(); }).detach();
			}
			return *s_relay;
		}
		bool relayed() const { return !m_address.empty(); }
		// (this page watches a game: its one channel, to the host, goes only directly. docs/spectator-plan.md)
		bool watching() const { return m_address.find("/api/v1/watch/") != std::string::npos; }
		uint32_t watchAgain() const { return m_watchAgain; } // (counts the server's "watch again")
		// (a substitute referee's page, which stands by: subs.go. `chosen`: the players have made them the referee)
		bool standingBy() const { return m_address.find("/api/v1/standby/") != std::string::npos; }
		bool chosen() const { return m_chosen; }

		// What the lobby has said of the game. Each time another player is to host, `hosting` counts up: what comes from an
		// earlier host counts for nothing. `begin`: for the first host, what to make the game of, or its save.
		struct Role
		{
			int seat = -1, host = -1; // (host -1: nobody yet)
			uint32_t hosting = 0;
			bool mine() const { return seat >= 0 && host == seat; }
		};
		struct Begin
		{
			std::vector<std::string> made; // (a new game: its settings, as the command line's)
			std::vector<char> save;
		};
		Role role()
		{
			std::lock_guard lock(m_mutex);
			return m_role;
		}
		uint32_t link() const { return m_link; } // (0: none now; another number each time it is made)
		// How the link to the lobby stands, for what the player is told. `update`: the lobby said that it stops to be started
		// again, which takes a few seconds. `links` counts the links made: one more, and the lobby is back.
		struct Lobby
		{
			bool away = false, update = false, offline = false;
			int seconds = 0; // (away for)
			uint32_t links = 0;
		};
		Lobby lobby()
		{
			std::lock_guard lock(m_mutex);
			Lobby now{ m_away, m_update, false, 0, m_links };
			if (m_away)
			{
				now.seconds = int(std::chrono::duration_cast<std::chrono::seconds>(std::chrono::steady_clock::now() - m_awaySince).count());
				now.offline = weblink::offline();
			}
			else if (m_links == 0) // (not reached yet, since this long)
				now.seconds = int(std::chrono::duration_cast<std::chrono::seconds>(std::chrono::steady_clock::now() - m_made).count());
			return now;
		}
		// Waits until it is known who hosts (false: the lobby cannot be reached, or lets this player in no more).
		bool awaitRole(std::chrono::seconds most)
		{
			std::unique_lock lock(m_mutex);
			return m_changed.wait_for(lock, most, [&] { return m_role.host >= 0 && (m_role.host != m_role.seat || (m_begin && m_begin->save.size() == m_saveSize)) || !m_refused.empty(); }) && m_refused.empty();
		}
		std::string refused()
		{
			std::lock_guard lock(m_mutex);
			return m_refused;
		}
		std::optional<Begin> takeBegin()
		{
			std::lock_guard lock(m_mutex);
			return std::exchange(m_begin, std::nullopt);
		}
		std::optional<std::string> takeOrder()
		{
			std::lock_guard lock(m_mutex);
			if (m_orders.empty())
				return std::nullopt;
			std::string line = std::move(m_orders.front());
			m_orders.pop_front();
			return line;
		}
		bool tell(const std::string& line) { return line.size() <= kMost && put(Order, 0, line.data(), line.size()); }

		// Direct links to the other players' pages, which each player chooses (docs/direct-links-plan.md): how they stand, for
		// the player's statistics. Nothing of it is an address.
		struct Links
		{
			int choice = -1, able = -1;             // (the player's own: -1 not said; what the page found by itself, -1 not known)
			int direct = 0, trying = 0, failed = 0; // (this page's links to the others, by how they go)
			uint64_t sentServer = 0, gotServer = 0, sentDirect = 0, gotDirect = 0; // bytes
			uint32_t made = 0;                      // (the links to the lobby so far: one more than the times it was made again)
			std::string told;                       // (the lobby's word of everybody: "<seat>:<how>:<ms to the server>:<able> ...")
			std::string watchers;                   // (who watches: "<seat>:<votes to send away>:<of>:<name> ...", watch.go)
			std::string substitutes;                // (the referee gone: "<seconds> <needed> <mine> wait:<votes> <n>:<votes>:<name> ...", subs.go)
		};
		Links links()
		{
			std::lock_guard lock(m_mutex);
			Links now{ .choice = m_choice, .able = m_able, .sentServer = m_sentServer, .gotServer = m_gotServer, .sentDirect = m_sentDirect, .gotDirect = m_gotDirect,
				.made = m_links, .told = m_linksTold, .watchers = m_watchersTold, .substitutes = m_subsTold };
			for (const auto& [number, c] : m_channels)
				if (c.ended)
					continue;
				else if (c.direct && c.in && c.out)
					++now.direct;
				else if (c.lost)
					++now.failed;
				else if (c.direct)
					++now.trying;
			return now;
		}
		// The player's choice, changed while the game is played. Off: the direct links of this page end here and now, and
		// the game goes on through the lobby (each such channel is made anew there, as after a link that broke).
		void choose(bool on)
		{
			std::vector<uint32_t> closed;
			{
				std::lock_guard lock(m_mutex);
				if (m_choice == int(on))
					return;
				m_choice = int(on);
				if (m_knows)
				{
					tell(on ? "direct 1" : "direct 0");
					if (on && m_able < 0 && !std::exchange(m_trying, true))
						weblink::directAble(m_stun, [](int able) { s_relay->able(able); });
				}
				if (!on)
					for (auto& [number, c] : m_channels)
						if (const uint32_t direct = std::exchange(c.direct, 0))
						{
							weblink::directShut(direct);
							if ((c.in || c.out) && !std::exchange(c.ended, true))
								closed.push_back(number);
						}
			}
			for (const uint32_t number : closed)
				put(Closed, number, nullptr, 0);
			m_changed.notify_all();
		}
		// A direct link to the host did not come about, or broke, though this player chose them: true once for a page.
		bool takeFell() { return m_fell.exchange(false) && !m_fellSaid.exchange(true); }
		// How this program stands to the game, said again whenever the link is made anew: "none", "playing", "hosting <count>".
		void stand(std::string how)
		{
			{
				std::lock_guard lock(m_mutex);
				if (m_stand == how)
					return;
				m_stand = how;
			}
			tell("stand " + how);
		}
		// No more: this player plays on alone, or leaves.
		void quit()
		{
			tell("leave");
			m_over = true;
			weblink::shut(m_link);
		}
		// The save as a turn begins. (A hidden game's the server keeps locked.)
		bool giveSave(int turn, const std::byte* data, size_t size)
		{
			std::lock_guard whole(m_saving);
			if (!tell("save " + std::to_string(turn) + ' ' + std::to_string(size)))
				return false;
			for (size_t at = 0; at < size; at += kMost)
				if (!put(Data, 0, reinterpret_cast<const char*>(data) + at, (std::min)(kMost, size - at)))
					return false;
			return true;
		}

		// (the most that may wait unread on a channel: the host's game for a player who joins, orders for the host)
		void setMost(size_t bytes) { m_most = bytes; }

		// The next player who came (0: none now).
		uint32_t accept()
		{
			std::lock_guard lock(m_mutex);
			if (m_came.empty())
				return 0;
			const uint32_t c = m_came.front();
			m_came.pop_front();
			return c;
		}

		// Where one who came is, as the network has it ("" not known).
		std::string from(uint32_t channel)
		{
			std::lock_guard lock(m_mutex);
			const auto at = m_channels.find(channel);
			return at == m_channels.end() ? std::string() : at->second.from;
		}

		// What a server's lobby tells its game, a line each (false: the lobby is gone).
		bool nextOrder(std::string& line)
		{
			std::unique_lock lock(m_mutex);
			m_changed.wait(lock, [&] { return m_gone || !m_orders.empty(); });
			if (m_orders.empty())
				return false;
			line = std::move(m_orders.front());
			m_orders.pop_front();
			return true;
		}

		// Nobody reached before this counts (a host reached after the player gave up).
		void forget()
		{
			std::deque<uint32_t> old;
			{
				std::lock_guard lock(m_mutex);
				old.swap(m_reached);
				m_failed = false;
			}
			for (const uint32_t c : old)
				shut(c);
		}

		// The host, which the door is reaching (0: it could not, or the player gave up).
		uint32_t reached(int milliseconds, const std::atomic<bool>& cancel)
		{
			for (int waited = 0; waited < milliseconds && !cancel; waited += 100)
			{
				std::unique_lock lock(m_mutex);
				m_changed.wait_for(lock, std::chrono::milliseconds(100), [&] { return !m_reached.empty() || m_failed || m_gone; });
				if (!m_reached.empty())
				{
					const uint32_t c = m_reached.front();
					m_reached.pop_front();
					return c;
				}
				if (m_gone || std::exchange(m_failed, false))
					break;
			}
			return 0;
		}

		bool send(uint32_t channel, const char* data, size_t size)
		{
			std::lock_guard whole(m_sending);
			while (size > 0)
			{
				const size_t n = (std::min)(size, kMost);
				uint32_t direct = 0;
				{
					std::lock_guard lock(m_mutex);
					const auto at = m_channels.find(channel);
					if (at == m_channels.end() || at->second.ended)
						return false;
					direct = at->second.out ? at->second.direct : 0;
				}
				bool kept = false;
				{
					std::lock_guard lock(m_mutex);
					if (const auto at = m_channels.find(channel); !direct && at != m_channels.end() && at->second.directOnly) // (a watcher's: nothing of it goes through the server)
					{
						at->second.pending.insert(at->second.pending.end(), data, data + n);
						at->second.ended = at->second.pending.size() > m_most;
						kept = true;
					}
				}
				if (direct)
				{
					weblink::directSend(direct, data, n);
					m_sentDirect += n;
				}
				else if (!kept && !put(Data, channel, data, n))
					return false;
				data += n;
				size -= n;
			}
			return true;
		}

		bool receive(uint32_t channel, char* data, size_t size, int milliseconds)
		{
			std::unique_lock lock(m_mutex);
			while (size > 0)
			{
				const bool told = m_changed.wait_for(lock, std::chrono::milliseconds(milliseconds), [&] {
					const auto at = m_channels.find(channel);
					return m_gone || at == m_channels.end() || at->second.ended || !at->second.bytes.empty();
				});
				const auto at = m_channels.find(channel);
				if (!told || at == m_channels.end() || at->second.bytes.empty())
					return false;
				auto& bytes = at->second.bytes;
				const size_t n = (std::min)(size, bytes.size());
				std::copy_n(bytes.begin(), n, data);
				bytes.erase(bytes.begin(), bytes.begin() + ptrdiff_t(n));
				data += n;
				size -= n;
			}
			return true;
		}

		// What has come, left in place: how much (0: nothing yet, -1: the link is gone).
		int peek(uint32_t channel, char* data, size_t size)
		{
			std::lock_guard lock(m_mutex);
			const auto at = m_channels.find(channel);
			if (m_gone || at == m_channels.end())
				return -1;
			const size_t n = (std::min)(size, at->second.bytes.size());
			std::copy_n(at->second.bytes.begin(), n, data);
			return n == 0 && at->second.ended ? -1 : int(n);
		}

		// What waits to go out on a channel (a watcher's, directly: Net::Watcher sends no more while much waits).
		size_t waiting(uint32_t channel)
		{
			uint32_t direct = 0;
			size_t held = 0;
			{
				std::lock_guard lock(m_mutex);
				const auto at = m_channels.find(channel);
				if (at == m_channels.end())
					return 0;
				direct = at->second.out ? at->second.direct : 0;
				held = at->second.pending.size();
			}
			return held + (direct ? weblink::directWaiting(direct) : 0);
		}

		void shut(uint32_t channel)
		{
			{
				std::lock_guard lock(m_mutex);
				const auto at = m_channels.find(channel);
				if (at == m_channels.end())
					return;
				if (at->second.direct)
					weblink::directShut(at->second.direct);
				m_channels.erase(at); // (with what still waited there)
			}
			put(Closed, channel, nullptr, 0);
			m_changed.notify_all();
		}

	private:
		struct Channel
		{
			std::deque<char> bytes;
			std::string from;
			bool ended = false;
			// (the direct way to the same player, if one is found: each side says through the lobby from where on it uses it)
			uint32_t direct = 0;
			bool out = false, in = false, lost = false;
			std::vector<char> early; // (came directly before that word)
			MessageCheck check;
			bool directOnly = false;   // (a watcher's channel: watch.go in the server never passes its data on)
			std::vector<char> pending; // (what waits for the direct way to open)
		};
		static constexpr size_t kMost = 64 << 10;

		bool whole(char* data, size_t size)
		{
			while (size > 0)
			{
				const size_t n = m_in.read(data, size);
				if (n == 0)
					return false;
				data += n;
				size -= n;
			}
			return true;
		}

		bool put(Kind kind, uint32_t channel, const char* data, size_t size)
		{
			std::vector<char> all(9 + size);
			const uint32_t n = uint32_t(size);
			all[0] = char(kind);
			std::memcpy(&all[1], &channel, 4);
			std::memcpy(&all[5], &n, 4);
			if (size > 0)
				std::memcpy(&all[9], data, size);
			std::lock_guard lock(m_writing);
			m_sentServer += all.size();
			if (relayed())
				return m_link != 0 && weblink::send(m_link, all.data(), all.size());
			return m_out.write(all.data(), all.size());
		}

		void read(uint32_t link = 0)
		{
			char head[9];
			std::vector<char> data;
			// (the lobby says something every ten seconds: a link that says nothing is dead)
			const auto next = [&](char* into, size_t many) { return link ? weblink::receive(link, into, many, 40000) : whole(into, many); };
			while (next(head, 9))
			{
				uint32_t channel = 0, size = 0;
				std::memcpy(&channel, head + 1, 4);
				std::memcpy(&size, head + 5, 4);
				if (size > kMost)
					break;
				data.resize(size);
				if (size > 0 && !next(data.data(), size))
					break;
				m_gotServer += 9 + size;
				std::lock_guard lock(m_mutex);
				if (link && fromLobby(head[0], channel, data))
				{
					m_changed.notify_all();
					continue;
				}
				if (head[0] == Opened)
				{
					// (one who came, with its address, or one the game had reached)
					m_channels[channel] = {};
					m_channels[channel].from.assign(data.begin(), data.end());
					m_channels[channel].directOnly = link && (watching() || m_channels[channel].from.starts_with("watch "));
					(data.empty() ? m_reached : m_came).push_back(channel);
				}
				else if (head[0] == Data)
				{
					if (const auto at = m_channels.find(channel); at != m_channels.end() && !at->second.ended && !at->second.in && !at->second.directOnly)
						take(at->second, data.data(), data.size());
				}
				else if (link && head[0] == Switched)
				{
					if (const auto at = m_channels.find(channel); at != m_channels.end() && at->second.direct)
					{
						at->second.in = true;
						const std::vector<char> early = std::exchange(at->second.early, {});
						take(at->second, early.data(), early.size());
						at->second.ended = at->second.ended || at->second.lost;
					}
				}
				else if (head[0] == Closed)
				{
					if (const auto at = m_channels.find(channel); at != m_channels.end())
						at->second.ended = true;
				}
				else if (head[0] == Failed)
					m_failed = true;
				else if (head[0] == Order)
					m_orders.emplace_back(data.begin(), data.end());
				m_changed.notify_all();
			}
			std::lock_guard lock(m_mutex);
			if (link) // (made again: only the channels are gone)
				for (auto& [number, c] : m_channels)
				{
					c.ended = true;
					if (const uint32_t direct = std::exchange(c.direct, 0))
						weblink::directShut(direct);
				}
			else
				m_gone = true;
			m_changed.notify_all();
		}

		// (m_mutex held)
		void take(Channel& c, const char* data, size_t size)
		{
			if (relayed() && !c.from.empty() && !c.check.pass(data, size)) // (a player's words to the host: only what a player may say)
				c.ended = true;
			if (c.ended)
				return;
			c.bytes.insert(c.bytes.end(), data, data + size);
			c.ended = c.bytes.size() > m_most; // (faster than the game can take it)
		}

		// What the direct ways say (on the links' thread, and on the page's).
		void direct(uint32_t id, weblink::DirectEvent what, const char* data, size_t size)
		{
			using Event = weblink::DirectEvent;
			std::unique_lock whole(m_sending, std::defer_lock);
			if (what == Event::Open)
				whole.lock(); // (nothing is said between the word and the change)
			uint32_t channel = 0;
			bool over = false, only = false;
			std::vector<char> pending;
			{
				std::lock_guard lock(m_mutex);
				const auto at = std::ranges::find_if(m_channels, [&](const auto& c) { return c.second.direct == id; });
				if (at == m_channels.end())
					return;
				channel = at->first;
				Channel& c = at->second;
				if (what == Event::Data)
					m_gotDirect += size;
				if (what == Event::Open)
				{
					c.out = true;
					pending = std::exchange(c.pending, {});
				}
				else if (what == Event::Data && c.in)
					take(c, data, size);
				else if (what == Event::Data && c.early.size() + size <= m_most)
					c.early.insert(c.early.end(), data, data + size);
				else if (what == Event::Ended)
				{
					c.lost = true;
					c.ended = c.ended || c.in || c.out || c.directOnly; // (made anew through the lobby; a watcher's never)
					over = c.ended;
					if (c.from.empty() && m_choice == 1) // (a player's own link to the host, which they wanted direct)
						m_fell = true;
				}
				only = c.directOnly;
			}
			if (what == Event::Open)
			{
				put(Switched, channel, nullptr, 0);
				for (size_t at = 0; at < pending.size(); at += kMost)
					weblink::directSend(id, pending.data() + at, (std::min)(kMost, pending.size() - at));
				std::printf("  multiplayer: linked directly%s\n", only ? " (a watcher)" : "");
			}
			else if (what == Event::Signal)
				tell("signal " + std::to_string(channel) + ' ' + std::string(data, size));
			else if (what == Event::Ended)
			{
				std::printf("  multiplayer: no direct link, through the server\n");
				tell("indirect " + std::to_string(channel));
				if (over)
					put(Closed, channel, nullptr, 0);
			}
			m_changed.notify_all();
		}

		// The lobby's own words (m_mutex held).
		bool fromLobby(char kind, uint32_t channel, const std::vector<char>& data)
		{
			if (kind == Data && channel == 0)
			{
				if (m_begin && m_begin->save.size() + data.size() <= m_saveSize)
					m_begin->save.insert(m_begin->save.end(), data.begin(), data.end());
			}
			else if (kind != Order)
				return false;
			else
			{
				const std::string line(data.begin(), data.end());
				if (line.starts_with("role "))
				{
					Role now;
					if (std::sscanf(line.c_str(), "role %d %d %u", &now.seat, &now.host, &now.hosting) == 3)
						m_role = now;
				}
				else if (line.starts_with("begin ")) // (the size of the save that follows, 0 a new game; then the settings, a line each)
				{
					m_begin.emplace();
					m_saveSize = (std::min)(size_t(std::strtoul(line.c_str() + 6, nullptr, 10)), kSaveMost);
					for (size_t at = line.find('\n'); at < line.size();)
					{
						const size_t end = (std::min)(line.find('\n', at + 1), line.size());
						m_begin->made.push_back(line.substr(at + 1, end - at - 1));
						at = end;
					}
				}
				else if (line.starts_with("direct ")) // (channel, 1: this page makes the offer, the helper)
				{
					uint32_t number = 0;
					int offers = 0;
					char helper[200] = "";
					if (std::sscanf(line.c_str(), "direct %u %d %199s", &number, &offers, helper) >= 2)
						if (const auto at = m_channels.find(number); at != m_channels.end() && m_choice != 0)
							if (Channel& c = at->second; !c.direct || (c.lost && !c.in && !c.out)) // (none yet, or one that never came about: tried anew)
							{
								c.lost = false;
								weblink::direct(c.direct = ++m_directs, offers != 0, helper);
							}
				}
				else if (line.starts_with("signal "))
				{
					char* rest = nullptr;
					const uint32_t number = uint32_t(std::strtoul(line.c_str() + 7, &rest, 10));
					if (const auto at = m_channels.find(number); at != m_channels.end() && at->second.direct && *rest == ' ')
						weblink::directSignal(at->second.direct, rest + 1);
				}
				else if (line.starts_with("knows direct")) // (a lobby that knows of the players' choice, and its helper: only such a one is told)
				{
					m_knows = true;
					m_stun = line.size() > 13 ? line.substr(13) : std::string();
					if (m_choice >= 0)
						tell(m_choice ? "direct 1" : "direct 0");
					if (m_able >= 0)
						tell("able " + std::to_string(m_able));
					else if (m_choice == 1 && !std::exchange(m_trying, true))
						weblink::directAble(m_stun, [](int able) { s_relay->able(able); });
				}
				else if (line.starts_with("links "))
					m_linksTold = line.substr(6);
				else if (line.starts_with("refused "))
					m_refused = line.substr(8);
				else if (line.starts_with("unwatchable ")) // (watch.go: a word, then why, which the page says in its own words)
					m_refused = line.substr(12);
				else if (line == "watch again")
					++m_watchAgain;
				else if (watching() && (line.starts_with("watchers") || line.starts_with("role ")))
					;
				else if (standingBy() && line != "beat" && line != "update") // (it hears of nothing else)
					m_chosen = m_chosen.load() || line == "referee";
				else if (line == "substitutes" || line.starts_with("substitutes ")) // (the referee is gone: who stands by, and the votes. subs.go)
				{
					m_subsTold = line.size() > 12 ? line.substr(12) : std::string();
					m_orders.push_back("substitutes");
				}
				else if (line == "watchers" || line.starts_with("watchers "))
					m_watchersTold = line.size() > 9 ? line.substr(9) : std::string();
				else if (line == "beat") // (said back: a page the browser has put to sleep keeps its link, but does not answer)
					put(Order, 0, "beat", 4);
				else if (line == "update") // (the lobby stops to be started again: the link breaks in a moment, and is made again)
					m_update = true;
				else
					m_orders.push_back(line);
			}
			return true;
		}

		// (what the page found by itself: weblink::directAble)
		void able(int n)
		{
			std::lock_guard lock(m_mutex);
			m_able = std::clamp(n, 0, 2);
			std::printf("  multiplayer: this browser %s\n", m_able == 2 ? "can be reached directly" : m_able == 1 ? "can be reached directly in its own network only" : "cannot be reached directly");
			if (m_knows)
				tell("able " + std::to_string(m_able));
		}

		void stayLinked()
		{
			while (!m_over)
			{
				if (const uint32_t link = weblink::connect(m_address, 10000, m_over))
				{
					std::string how;
					{
						std::lock_guard lock(m_mutex);
						how = m_stand;
					}
					{
						std::lock_guard lock(m_writing);
						m_link = link;
					}
					{
						std::lock_guard lock(m_mutex);
						m_away = m_update = false;
						++m_links;
						if (m_links > 1)
							std::printf("  multiplayer: the link to the server made again (%d)\n", m_links - 1);
					}
					tell("stand " + how);
					read(link);
					{
						std::lock_guard lock(m_mutex);
						if (!std::exchange(m_away, true))
							m_awaySince = std::chrono::steady_clock::now();
						m_knows = false;
						m_linksTold.clear();
					}
					std::lock_guard lock(m_writing);
					m_link = 0;
					weblink::shut(link);
				}
				std::this_thread::sleep_for(std::chrono::seconds(1));
			}
		}

		inline static Door* s_relay = nullptr;
		static constexpr size_t kSaveMost = 32u << 20;
		std::string m_address, m_stand = "none", m_refused;
		std::atomic<uint32_t> m_link = 0;
		std::atomic<bool> m_over = false;
		bool m_away = false, m_update = false; // (the link to the lobby is broken; the lobby said it would be)
		std::chrono::steady_clock::time_point m_awaySince, m_made = std::chrono::steady_clock::now();
		uint32_t m_links = 0;
		std::mutex m_saving;
		Role m_role;
		std::optional<Begin> m_begin;
		size_t m_saveSize = 0;
		HandedFile m_in, m_out;
		std::atomic<size_t> m_most = 4u << 20;
		std::mutex m_mutex, m_writing, m_sending;
		uint32_t m_directs = 0;
		int m_choice = -1, m_able = -1; // (m_mutex)
		bool m_knows = false, m_trying = false;
		std::string m_stun, m_linksTold, m_watchersTold, m_subsTold;
		std::atomic<bool> m_fell = false, m_fellSaid = false;
		std::atomic<uint64_t> m_sentServer = 0, m_gotServer = 0, m_sentDirect = 0, m_gotDirect = 0;
		std::atomic<uint32_t> m_watchAgain = 0;
		std::atomic<bool> m_chosen = false;
		std::condition_variable m_changed;
		std::map<uint32_t, Channel> m_channels;
		std::deque<uint32_t> m_came, m_reached;
		std::deque<std::string> m_orders;
		bool m_gone = false, m_failed = false;
	};
}
