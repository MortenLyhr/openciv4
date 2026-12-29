#pragma once
// The game's autosaves as the original makes them (CivilizationIV.ini's AutoSaveInterval and
// MaxAutoSaves; the options' OpenCiv4 tab), as seen in the running original under Wine
// (interval 2, 3 kept, Saves\single\auto listed at each of 16 turns): the game's first
// turn as AutoSave_Initial_BC-4000, then at the start of every interval's turn (2, 4, 6, ...)
// AutoSave_<year> (AutoSave_BC-3920); when one more than the number kept is written, the oldest
// AutoSave_<year> goes. The initial save doesn't count and stays. openciv4 counts and
// deletes only those it wrote itself (OwnAutoSaves): the original's, in the same folder, stay. Interval 0: none, as the ini's
// comment says. Or openciv4's own way: each game its own files, the kept ones in turn.

#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <format>
#include <fstream>
#include <functional>
#include <future>
#include <mutex>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

namespace oc4::host
{
	struct AutoSaveSettings
	{
		int interval = 4, kept = 5; // (the ini's defaults; interval 0: no autosaves)
		bool openciv4 = false;      // openciv4's own (My Games\openciv4\Saves\auto, one in 25 turns kept)
	};

	// The settings as the options' script sets them and the game's thread reads them.
	class SharedAutoSaveSettings
	{
	public:
		void set(const AutoSaveSettings& how)
		{
			std::lock_guard lock(m_mutex);
			m_how = how;
		}
		AutoSaveSettings get() const
		{
			std::lock_guard lock(m_mutex);
			return m_how;
		}

	private:
		mutable std::mutex m_mutex;
		AutoSaveSettings m_how;
	};

	// Whether the game saves at this turn's start (the game's first: its initial save).
	inline bool autoSaveDue(const AutoSaveSettings& how, int turn, bool initial)
	{
		return how.interval > 0 && (initial || turn % how.interval == 0);
	}

	// The original's file name: AutoSave_[Initial_]BC-4000.CivBeyondSwordSave. (Only BC years were
	// seen; an AD year is written the same way, AD-1250, as our guess.)
	inline std::wstring autoSaveName(bool initial, int year)
	{
		return std::format(L"AutoSave_{}{}-{}.CivBeyondSwordSave", initial ? L"Initial_" : L"", year < 0 ? L"BC" : L"AD", std::abs(year));
	}

	// openciv4's own: <stem>_<slot>, the kept ones in turn.
	inline std::wstring openciv4AutoSaveName(const std::wstring& stem, const AutoSaveSettings& how, int turn)
	{
		return std::format(L"{}_{}.CivBeyondSwordSave", stem, turn / std::max(1, how.interval) % std::max(1, how.kept));
	}

	// openciv4's own: whether this turn's save is also kept for good, the first save in each 25 turns
	// (turn 25, 50, ... when the interval divides it; else the first save after each).
	inline bool openciv4KeepsForGood(const AutoSaveSettings& how, int turn)
	{
		const int every = std::max(1, how.interval);
		return turn > 0 && turn / 25 != (turn - every) / 25;
	}

	// Multiplayer: every player's program saves every turn (Saves\multi\auto), so that no one computer can lose the
	// game. The last kept of each game, by the name's stem; a longer stem is another game's.
	constexpr int kSharedSavesKept = 10;
	inline std::wstring sharedSaveName(const std::wstring& stem, int turn) { return std::format(L"{}_T{:04}.CivBeyondSwordSave", stem, turn); }
	inline std::vector<std::filesystem::path> sharedSavesBeyond(const std::filesystem::path& folder, const std::wstring& stem, int kept)
	{
		std::vector<std::pair<std::filesystem::file_time_type, std::filesystem::path>> saves;
		std::error_code ec;
		for (const auto& e : std::filesystem::directory_iterator(folder, ec))
			if (const std::wstring name = e.path().filename().wstring(); e.is_regular_file() && name.starts_with(stem + L"_T") && name.ends_with(L".CivBeyondSwordSave"))
				saves.push_back({ e.last_write_time(), e.path() });
		std::ranges::sort(saves, std::greater{});
		std::vector<std::filesystem::path> out;
		for (size_t i = size_t(std::max(1, kept)); i < saves.size(); ++i)
			out.push_back(saves[i].second);
		return out;
	}

	// Writes that nobody waits for, one at a time, the newest winning: a write handed in while another runs waits for
	// it, and a third takes the waiting one's place (that one is never run). Never two at once, so two writes cannot
	// touch the same file together. For the shared game's save of every turn: on a slow computer the browser took
	// 0.3 to 0.5 s to store a turn's save, and the next turn stood still for it (seen on a 4500U with four games in
	// Edge, 2026-12-29: docs/performance-plan.md). The destructor finishes what runs and what waits, so the last
	// save handed in is on the disk when the game ends in order.
	class NewestWrite
	{
	public:
		NewestWrite() = default;
		NewestWrite(const NewestWrite&) = delete;
		NewestWrite& operator=(const NewestWrite&) = delete;
		~NewestWrite()
		{
			if (m_done.valid())
				m_done.wait();
		}

		// Returns whether a waiting write was replaced (it will not be run).
		bool put(std::function<void()> write)
		{
			std::unique_lock lock(m_mutex);
			if (m_running)
			{
				const bool replaced = bool(m_waiting);
				m_waiting = std::move(write);
				return replaced;
			}
			m_running = true;
			lock.unlock();
			if (m_done.valid())
				m_done.wait(); // (it has let go of m_running: only its return is left)
			m_done = std::async(std::launch::async, [this, write = std::move(write)]() mutable {
				for (;;)
				{
					write();
					std::lock_guard again(m_mutex);
					if (!m_waiting)
					{
						m_running = false;
						return;
					}
					write = std::exchange(m_waiting, nullptr);
				}
			});
			return false;
		}

	private:
		std::mutex m_mutex;
		std::function<void()> m_waiting;
		bool m_running = false;
		std::future<void> m_done;
	};

	// The autosaves openciv4 itself wrote into the original's folder, which the original's own share
	// by name: a list beside openciv4's profile (the save itself cannot say who wrote it: its form is
	// the original's), each as "<size> <write time> <file name>". Only a file that is still as openciv4
	// left it counts; one the original wrote, or wrote over, is never deleted or written over.
	class OwnAutoSaves
	{
	public:
		OwnAutoSaves(std::filesystem::path list, std::filesystem::path folder) : m_list(std::move(list)), m_folder(std::move(folder))
		{
			std::ifstream in(m_list, std::ios::binary);
			std::string line;
			while (std::getline(in, line))
			{
				const size_t a = line.find(' '), b = a == std::string::npos ? a : line.find(' ', a + 1);
				if (b == std::string::npos || b + 1 >= line.size())
					continue;
				const std::string name = line.substr(b + 1);
				if (const std::filesystem::path file(std::u8string(name.begin(), name.end())); file == file.filename())
					m_saves.push_back({ file, line.substr(0, b) });
			}
		}

		bool holds(const std::filesystem::path& name) const
		{
			const std::string now = state(m_folder / name);
			return !now.empty() && std::ranges::any_of(m_saves, [&](const Save& s) { return s.name == name && s.state == now; });
		}

		// The name to save under: the original's; taken by a file that is not openciv4's, one beside it.
		std::wstring freeName(const std::wstring& name) const
		{
			const std::filesystem::path wanted(name);
			std::filesystem::path out = wanted;
			std::error_code ec;
			for (int n = 1; std::filesystem::exists(m_folder / out, ec) && !holds(out); ++n)
				out = wanted.stem().wstring() + (n == 1 ? std::wstring(L"_openciv4") : std::format(L"_openciv4-{}", n)) + wanted.extension().wstring();
			return out.wstring();
		}

		// A save just written: on the list (those gone or changed since come off it).
		void add(const std::filesystem::path& name)
		{
			std::erase_if(m_saves, [&](const Save& s) { return s.name == name || state(m_folder / s.name) != s.state; });
			m_saves.push_back({ name, state(m_folder / name) });
			std::filesystem::create_directories(m_list.parent_path());
			std::filesystem::path beside = m_list;
			beside += L".tmp";
			{
				std::ofstream out(beside, std::ios::binary | std::ios::trunc);
				for (const Save& s : m_saves)
				{
					const std::u8string text = s.name.u8string();
					out << s.state << ' ' << std::string(text.begin(), text.end()) << '\n';
				}
			}
			std::filesystem::rename(beside, m_list);
		}

		// openciv4's AutoSave_<year> saves beyond the newest kept ones; not the initial saves.
		std::vector<std::filesystem::path> beyond(int kept) const
		{
			std::vector<std::pair<std::filesystem::file_time_type, std::filesystem::path>> saves;
			std::error_code ec;
			for (const Save& s : m_saves)
				if (!s.name.wstring().starts_with(L"AutoSave_Initial_") && holds(s.name))
					saves.push_back({ std::filesystem::last_write_time(m_folder / s.name, ec), m_folder / s.name });
			std::ranges::sort(saves, std::greater{});
			std::vector<std::filesystem::path> out;
			for (size_t i = size_t(std::max(1, kept)); i < saves.size(); ++i)
				out.push_back(saves[i].second);
			return out;
		}

	private:
		struct Save
		{
			std::filesystem::path name;
			std::string state; // ("<size> <write time>")
		};
		static std::string state(const std::filesystem::path& file)
		{
			std::error_code ec;
			const auto size = std::filesystem::file_size(file, ec);
			if (ec)
				return {};
			const auto time = std::filesystem::last_write_time(file, ec);
			return ec ? std::string() : std::to_string(size) + ' ' + std::to_string(static_cast<long long>(time.time_since_epoch().count()));
		}

		std::filesystem::path m_list, m_folder;
		std::vector<Save> m_saves;
	};

	// Whether the bytes are UTF-8.
	inline bool isUtf8(const std::string& s)
	{
		for (size_t i = 0; i < s.size();)
		{
			const unsigned char c = static_cast<unsigned char>(s[i]);
			const size_t more = c < 0x80 ? 0 : c >= 0xC2 && c < 0xE0 ? 1 : c >= 0xE0 && c < 0xF0 ? 2 : c >= 0xF0 && c < 0xF5 ? 3 : 4;
			if (more == 4 || i + more >= s.size())
				return false;
			for (size_t k = 1; k <= more; ++k)
				if ((static_cast<unsigned char>(s[i + k]) & 0xC0) != 0x80)
					return false;
			i += more + 1;
		}
		return true;
	}

	// The file a script saves the game in (CyGame.saveGame: BUG's own saves at a game's start, end
	// and exit), from the bytes it names it with. BUG turns names into Latin-1 (CvUtil.convertToStr),
	// or UTF-8 where that can't hold them (oc4letters.py). Windows takes the first as it is;
	// elsewhere names are UTF-8, so a part that is not becomes it.
	inline std::filesystem::path scriptSavePath(const std::string& name)
	{
#ifdef _WIN32
		if (isUtf8(name))
			return std::filesystem::path(std::u8string(name.begin(), name.end()));
		return std::filesystem::path(name);
#else
		std::filesystem::path out;
		for (const std::filesystem::path& part : std::filesystem::path(name))
		{
			const std::string& bytes = part.native();
			if (isUtf8(bytes))
			{
				out /= part;
				continue;
			}
			std::string utf8;
			for (const char b : bytes)
			{
				const unsigned char c = static_cast<unsigned char>(b);
				if (c < 0x80)
					utf8 += b;
				else
					(utf8 += static_cast<char>(0xC0 | (c >> 6))) += static_cast<char>(0x80 | (c & 0x3F));
			}
			out /= utf8;
		}
		return out;
#endif
	}
}
