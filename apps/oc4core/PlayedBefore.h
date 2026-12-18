#pragma once

// What this program remembers of the multiplayer games it was in, in files of its own beside the
// player's profile (never in a save): the seat it had in each, so that a host gives it the same again
// and a host who loads a shared save gets their own civilization; and the last game joined, to
// return to it after the program or the computer has stopped.

#include <algorithm>
#include <charconv>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace oc4::host
{
	class PlayedBefore
	{
	public:
		explicit PlayedBefore(std::filesystem::path folder) : m_folder(std::move(folder)) {}

		// (a game is known by its map's seed, which its saves keep; the latest first)
		using Seats = std::vector<std::pair<uint32_t, int>>;
		Seats seats() const
		{
			Seats all;
			std::ifstream in(m_folder / "multiplayer-seats.txt");
			uint32_t game = 0;
			for (int seat = 0; all.size() < kGames && in >> game >> seat;)
				all.push_back({ game, seat });
			return all;
		}
		int seatIn(uint32_t game) const
		{
			const Seats all = seats();
			const auto it = std::ranges::find(all, game, &Seats::value_type::first);
			return it == all.end() ? -1 : it->second;
		}
		void remember(uint32_t game, int seat) const
		{
			Seats all = seats();
			if (!all.empty() && all.front() == std::pair{ game, seat })
				return;
			std::erase_if(all, [&](const auto& s) { return s.first == game; });
			all.insert(all.begin(), { game, seat });
			all.resize(std::min(all.size(), kGames));
			std::ofstream out(m_folder / "multiplayer-seats.txt");
			for (const auto& [g, s] : all)
				out << g << ' ' << s << '\n';
		}

		// The last game joined: the host's address, the seat and its key, the mod.
		struct Last
		{
			std::string address;
			int seat = -1;
			uint64_t key = 0;
			std::string mod;
		};
		void joined(const Last& last) const { std::ofstream(file()) << last.address << '\n' << last.seat << '\n' << last.key << '\n' << last.mod << '\n'; }
		void over() const
		{
			std::error_code ec;
			std::filesystem::remove(file(), ec);
		}
		std::optional<Last> last() const
		{
			std::ifstream in(file());
			Last l;
			std::string seat, key;
			if (!std::getline(in, l.address) || !std::getline(in, seat) || !std::getline(in, key) || l.address.empty())
				return std::nullopt;
			std::getline(in, l.mod);
			if (!number(seat, l.seat) || !number(key, l.key))
				return std::nullopt;
			return l;
		}

		// A shared game that has not been played to its end (the menu offers no update in the middle of one, oc4menu.py's
		// _sharedGame): the file's word, "playing" or "left", and its time, which playing() renews now and then.
		void playing(bool now) const { std::ofstream(m_folder / "multiplayer-game.txt") << (now ? "playing" : "left") << '\n'; }
		void finished() const
		{
			std::error_code ec;
			std::filesystem::remove(m_folder / "multiplayer-game.txt", ec);
		}

	private:
		static constexpr size_t kGames = 20;
		std::filesystem::path file() const { return m_folder / "multiplayer-return.txt"; } // (oc4menu.py looks for it too)
		template <class T>
		static bool number(const std::string& text, T& to)
		{
			const auto [end, bad] = std::from_chars(text.data(), text.data() + text.size(), to);
			return bad == std::errc() && end != text.data();
		}

		std::filesystem::path m_folder;
	};
}
