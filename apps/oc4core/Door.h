#pragma once

// TRIAL: the links of a game that is locked in and has no network. The program that started it (the
// door: tools/mp/sandbox/door) holds the network and hands over one open link, OC4_DOOR=<read>,<write>
// (file numbers, handles on Windows). Every other player is a channel on it:
//   [kind][channel, 4 bytes][length, 4 bytes][data]
// The game cannot say whom to reach: it asks the door to open what the player chose outside.

#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <map>
#include <mutex>
#include <thread>
#include <vector>

#ifdef _WIN32
#include <windows.h>
#else
#include <cerrno>
#include <unistd.h>
#endif

namespace oc4::host
{
	class Door
	{
	public:
		enum Kind : uint8_t { Listen = 1, Connect, Opened, Data, Closed, Failed };

		// The door this game has, if any.
		static Door* get()
		{
			static Door* const door = [] () -> Door* {
				const char* given = std::getenv("OC4_DOOR");
				long long in = 0, out = 0;
				if (!given || std::sscanf(given, "%lld,%lld", &in, &out) != 2)
					return nullptr;
				Door* d = new Door;
				d->m_in = in;
				d->m_out = out;
				std::thread([d] { d->read(); }).detach();
				return d;
			}();
			return door;
		}

		void listen() { put(Listen, 0, nullptr, 0); }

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

		// The host, reached by the door (0: not).
		uint32_t connect(int milliseconds)
		{
			put(Connect, 0, nullptr, 0);
			std::unique_lock lock(m_mutex);
			m_failed = false;
			m_changed.wait_for(lock, std::chrono::milliseconds(milliseconds), [&] { return !m_came.empty() || m_failed || m_gone; });
			if (m_came.empty())
				return 0;
			const uint32_t c = m_came.front();
			m_came.pop_front();
			return c;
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
			bool ended = false, shut = false;
		};
		static constexpr size_t kMost = 64 << 10;

		bool whole(char* data, size_t size, bool out)
		{
			while (size > 0)
			{
#ifdef _WIN32
				DWORD n = 0;
				const BOOL ok = out ? WriteFile(HANDLE(intptr_t(m_out)), data, DWORD(size), &n, nullptr) : ReadFile(HANDLE(intptr_t(m_in)), data, DWORD(size), &n, nullptr);
				if (!ok || n == 0)
					return false;
#else
				const ssize_t n = out ? ::write(int(m_out), data, size) : ::read(int(m_in), data, size);
				if (n < 0 && errno == EINTR)
					continue;
				if (n <= 0)
					return false;
#endif
				data += n;
				size -= size_t(n);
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
			return whole(all.data(), all.size(), true);
		}

		void read()
		{
			char head[9];
			std::vector<char> data;
			while (whole(head, 9, false))
			{
				uint32_t channel = 0, size = 0;
				std::memcpy(&channel, head + 1, 4);
				std::memcpy(&size, head + 5, 4);
				if (size > kMost)
					break;
				data.resize(size);
				if (size > 0 && !whole(data.data(), size, false))
					break;
				std::lock_guard lock(m_mutex);
				if (head[0] == Opened)
				{
					m_channels[channel] = {};
					m_came.push_back(channel);
				}
				else if (head[0] == Data)
				{
					if (const auto at = m_channels.find(channel); at != m_channels.end())
						at->second.bytes.insert(at->second.bytes.end(), data.begin(), data.end());
				}
				else if (head[0] == Closed)
				{
					if (const auto at = m_channels.find(channel); at != m_channels.end())
						at->second.ended = true;
				}
				else if (head[0] == Failed)
					m_failed = true;
				m_changed.notify_all();
			}
			std::lock_guard lock(m_mutex);
			m_gone = true;
			m_changed.notify_all();
		}

		long long m_in = 0, m_out = 0;
		std::mutex m_mutex, m_writing;
		std::condition_variable m_changed;
		std::map<uint32_t, Channel> m_channels;
		std::deque<uint32_t> m_came;
		bool m_gone = false, m_failed = false;
	};
}
