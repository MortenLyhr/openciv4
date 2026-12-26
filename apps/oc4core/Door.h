#pragma once

// The links of a game that is locked in and has no network. The door (apps/oc4start), which has it, hands
// over one open link, OC4_DOOR=<read>,<write>. Every other player is a channel on it:
//   [kind][channel, 4 bytes][length, 4 bytes][data]
// A server's game (Server.h) in WebAssembly has its lobby (apps/oc4server) at the other end.
// Whom the door lets in or reaches, the game asks for at the starter (Starter.h), not here.

#include "Starter.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <cstring>
#include <deque>
#include <map>
#include <mutex>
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
				const auto at = m_channels.find(channel);
				if (at == m_channels.end() || at->second.shut)
					return;
				at->second.shut = at->second.ended = true;
			}
			put(Closed, channel, nullptr, 0);
			m_changed.notify_all();
		}

	private:
		struct Channel
		{
			std::deque<char> bytes;
			std::string from;
			bool ended = false, shut = false;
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
			return m_out.write(all.data(), all.size());
		}

		void read()
		{
			char head[9];
			std::vector<char> data;
			while (whole(head, 9))
			{
				uint32_t channel = 0, size = 0;
				std::memcpy(&channel, head + 1, 4);
				std::memcpy(&size, head + 5, 4);
				if (size > kMost)
					break;
				data.resize(size);
				if (size > 0 && !whole(data.data(), size))
					break;
				std::lock_guard lock(m_mutex);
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
			m_gone = true;
			m_changed.notify_all();
		}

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
