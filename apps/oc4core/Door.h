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
	class Door
	{
	public:
		enum Kind : uint8_t { Opened = 3, Data, Closed, Failed, Order };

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
				std::thread([d = s_relay] { d->stayLinked(); }).detach();
			}
			return *s_relay;
		}
		bool relayed() const { return !m_address.empty(); }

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
		// The save as a turn begins.
		void giveSave(int turn, const std::byte* data, size_t size)
		{
			std::lock_guard whole(m_saving);
			if (!tell("save " + std::to_string(turn) + ' ' + std::to_string(size)))
				return;
			for (size_t at = 0; at < size; at += kMost)
				if (!put(Data, 0, reinterpret_cast<const char*>(data) + at, (std::min)(kMost, size - at)))
					return;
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
			while (size > 0)
			{
				const size_t n = (std::min)(size, kMost);
				{
					std::lock_guard lock(m_mutex);
					const auto at = m_channels.find(channel);
					if (at == m_channels.end() || at->second.ended)
						return false;
				}
				if (!put(Data, channel, data, n))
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

		void shut(uint32_t channel)
		{
			{
				std::lock_guard lock(m_mutex);
				if (m_channels.erase(channel) == 0) // (with what still waited there)
					return;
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
					(data.empty() ? m_reached : m_came).push_back(channel);
				}
				else if (head[0] == Data)
				{
					if (const auto at = m_channels.find(channel); at != m_channels.end() && !at->second.ended)
					{
						at->second.bytes.insert(at->second.bytes.end(), data.begin(), data.end());
						at->second.ended = at->second.bytes.size() > m_most; // (faster than the game can take it)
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
					c.ended = true;
			else
				m_gone = true;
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
				else if (line.starts_with("refused "))
					m_refused = line.substr(8);
				else if (line == "beat") // (said back: a page the browser has put to sleep keeps its link, but does not answer)
					put(Order, 0, "beat", 4);
				else
					m_orders.push_back(line);
			}
			return true;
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
					tell("stand " + how);
					read(link);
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
		std::mutex m_saving;
		Role m_role;
		std::optional<Begin> m_begin;
		size_t m_saveSize = 0;
		HandedFile m_in, m_out;
		std::atomic<size_t> m_most = 4u << 20;
		std::mutex m_mutex, m_writing;
		std::condition_variable m_changed;
		std::map<uint32_t, Channel> m_channels;
		std::deque<uint32_t> m_came, m_reached;
		std::deque<std::string> m_orders;
		bool m_gone = false, m_failed = false;
	};
}
