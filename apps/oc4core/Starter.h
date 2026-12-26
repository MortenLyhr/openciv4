#pragma once

// The program that started this game locked in (apps/oc4start), if one did: what the game may not do
// itself, it asks for there, a line each way over OC4_STARTER=<read>,<write> (file numbers, handles on
// Windows). The starter asks the player where one has to agree.

#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <initializer_list>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

#ifdef _WIN32
#include <windows.h>
#elif defined(__EMSCRIPTEN__)
// (Node: read and written by the thread that asks. The C library would have the main thread do it, which has a game to play. WebLink.cpp)
extern "C" int oc4_handed_read(int file, char* data, int size);
extern "C" int oc4_handed_write(int file, const char* data, int size);
#else
#include <cerrno>
#include <unistd.h>
#endif

namespace oc4::host
{
	// The player's Documents, as the system names it or, locked in, as the starter does (empty: none).
	std::filesystem::path documentsFolder();

	// An end of a link that was handed over.
	struct HandedFile
	{
		long long number = -1;

		// Some bytes, as many as there are (0: the other side is gone).
		size_t read(char* data, size_t size) const
		{
#ifdef _WIN32
			DWORD n = 0;
			return ReadFile(HANDLE(intptr_t(number)), data, DWORD(size), &n, nullptr) ? n : 0;
#elif defined(__EMSCRIPTEN__)
			const int n = oc4_handed_read(int(number), data, int(size));
			return n > 0 ? size_t(n) : 0;
#else
			for (;;)
			{
				const ssize_t n = ::read(int(number), data, size);
				if (n >= 0 || errno != EINTR)
					return n > 0 ? size_t(n) : 0;
			}
#endif
		}

		bool write(const char* data, size_t size) const
		{
			while (size > 0)
			{
#ifdef _WIN32
				DWORD n = 0;
				if (!WriteFile(HANDLE(intptr_t(number)), data, DWORD(size), &n, nullptr) || n == 0)
					return false;
#elif defined(__EMSCRIPTEN__)
				const int n = oc4_handed_write(int(number), data, int(size));
				if (n <= 0)
					return false;
#else
				const ssize_t n = ::write(int(number), data, size);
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
	};

	inline bool handedOver(const char* name, HandedFile& in, HandedFile& out)
	{
		const char* given = std::getenv(name);
		return given && std::sscanf(given, "%lld,%lld", &in.number, &out.number) == 2;
	}

	class Starter
	{
	public:
		static Starter* get()
		{
			static Starter* const starter = []() -> Starter* {
				Starter s;
				return handedOver("OC4_STARTER", s.m_in, s.m_out) ? new Starter(s.m_in, s.m_out) : nullptr;
			}();
			return starter;
		}

		// Asks (blocking: the player may have to answer) and gives the answer; "no" when there is none.
		std::string ask(std::initializer_list<std::string_view> parts) { return ask(parts.begin(), parts.end()); }
		template <class It>
		std::string ask(It at, It end)
		{
			std::string line;
			for (; at != end; ++at)
			{
				const std::string_view part = *at;
				if (part.find_first_of("\t\r\n") != part.npos)
					return "no";
				line += (line.empty() ? "" : "\t");
				line += part;
			}
			line += '\n';
			std::lock_guard lock(m_mutex);
			if (!m_out.write(line.data(), line.size()))
				return "no";
			std::string answer;
			for (char c; m_in.read(&c, 1) == 1 && c != '\n';)
				answer += c;
			return answer.empty() ? "no" : answer;
		}

		// A mod's folder to write in. Before anything is played the starter may start the game again at
		// once, with the folder open; later it is open from the next start on, and the game goes on meanwhile.
		void askFolder(const std::string& folder)
		{
			if (!m_played)
				ask({ "folder", folder, "1" });
			else
				std::thread([this, folder] {
					if (ask({ "folder", folder, "0" }) == "later")
						m_opensNext = true;
				}).detach();
		}
		// The player has let a mod write in a folder, which is open once this program has started again.
		bool opensNext() const { return m_opensNext; }

		// Asks while the game goes on; answered() gives the answer once, when it is there.
		void askMeanwhile(std::vector<std::string> parts)
		{
			std::thread([this, parts = std::move(parts)] {
				std::string answer = ask(parts.begin(), parts.end());
				std::lock_guard lock(m_answerMutex);
				m_answer = std::move(answer);
			}).detach();
		}
		std::optional<std::string> answered()
		{
			std::lock_guard lock(m_answerMutex);
			return std::exchange(m_answer, std::nullopt);
		}

		// From here on a game would be lost.
		void played() { m_played = true; }

	private:
		Starter() = default;
		Starter(HandedFile in, HandedFile out) : m_in(in), m_out(out) {}
		HandedFile m_in, m_out;
		std::mutex m_mutex, m_answerMutex;
		std::optional<std::string> m_answer;
		std::atomic<bool> m_played = false, m_opensNext = false;
	};
}
