#pragma once

// The players of a shared game whose link broke, as its host keeps them: the game stands still for
// them, each has a time to come back in, and when it is up, or enough of the others vote for it, the
// AI plays their civilization. (The rules are the user's of 2026-12-18; how long and how many votes
// are chosen before the game starts.) Only the host counts; the others are shown its board.

#include <algorithm>
#include <chrono>
#include <map>
#include <optional>
#include <set>
#include <vector>

namespace oc4::host
{
	class LostPlayers
	{
	public:
		using Time = std::chrono::steady_clock::time_point;
		struct Rules
		{
			int minutes = 5;  // a lost player is the AI's after so many (0: never by itself)
			int percent = 50; // ... or at once, when so many of those still there vote for it
		};
		struct Row
		{
			int seat = -1;
			bool loading = false; // back, and loading the game
			int seconds = -1;     // left (-1: no end)
			int votes = 0;
			bool operator==(const Row&) const = default;
		};

		LostPlayers() = default;
		explicit LostPlayers(Rules rules) : m_rules(rules) {}

		// The votes needed of so many players: as many as the percentage says, one at least.
		static int needed(int present, int percent) { return std::max(1, (present * std::clamp(percent, 0, 100) + 99) / 100); }

		// A player's link broke. (Once more, while the game is loaded there: the time runs on.)
		void lost(int seat, Time now)
		{
			const auto [it, fresh] = m_lost.try_emplace(seat);
			it->second.loading = false;
			if (!fresh)
				return;
			it->second.since = now;
			if (m_rules.minutes > 0)
				it->second.until = now + std::chrono::minutes(m_rules.minutes);
		}
		// ... and is there again, loading the game: two minutes at least for that, once.
		void loading(int seat, Time now)
		{
			const auto it = m_lost.find(seat);
			if (it == m_lost.end())
				return;
			it->second.loading = true;
			if (it->second.until && !it->second.longer)
				it->second.until = std::max(*it->second.until, now + std::chrono::minutes(2));
			it->second.longer = true;
		}
		void back(int seat) { m_lost.erase(seat); }
		// The game is paused: nobody's time runs meanwhile.
		void hold(Time::duration paused)
		{
			for (auto& [seat, l] : m_lost)
				if (l.until)
					*l.until += paused;
		}

		// All of them count as gone from now (the server they come through was away: a link that is made again in a
		// moment needs no window).
		void fresh(Time now)
		{
			for (auto& [seat, l] : m_lost)
				l.since = now;
		}

		// A vote to let the AI play a lost player now.
		void vote(int from, int seat)
		{
			if (const auto it = m_lost.find(seat); it != m_lost.end() && from != seat)
				it->second.votes.insert(from);
		}

		// Whether a player who hosts since the host was lost may go on without the missing ones when their time is up:
		// with more than half of the players there. Fewer may only have been cut off from the others, who play on
		// without them: they go on by a vote alone.
		bool enough(const std::vector<int>& present) const { return present.size() > m_lost.size(); }

		// The seats whose time is up (`timed`) or that enough of the players present voted for: no longer awaited.
		std::vector<int> takeDue(Time now, const std::vector<int>& present, bool timed = true)
		{
			std::vector<int> due;
			for (auto it = m_lost.begin(); it != m_lost.end();)
				if ((timed && it->second.until && now >= *it->second.until) || votes(it->second, present) >= needed(int(present.size()), m_rules.percent))
				{
					due.push_back(it->first);
					it = m_lost.erase(it);
				}
				else
					++it;
			return due;
		}

		bool empty() const { return m_lost.empty(); }
		bool has(int seat) const { return m_lost.contains(seat); }
		const Rules& rules() const { return m_rules; }

		// Those gone for longer than `quiet` (a link that blinks needs no window).
		std::vector<Row> board(Time now, const std::vector<int>& present, std::chrono::seconds quiet, bool timed = true) const
		{
			std::vector<Row> rows;
			for (const auto& [seat, l] : m_lost)
				if (now - l.since >= quiet)
					rows.push_back({ seat, l.loading, timed && l.until ? std::max(0, int(std::chrono::ceil<std::chrono::seconds>(*l.until - now).count())) : -1, votes(l, present) });
			return rows;
		}

	private:
		struct Lost
		{
			Time since;
			std::optional<Time> until;
			bool loading = false, longer = false;
			std::set<int> votes;
		};
		// (a vote of a player who is gone too by now does not count)
		static int votes(const Lost& l, const std::vector<int>& present)
		{
			return int(std::ranges::count_if(present, [&](int p) { return l.votes.contains(p); }));
		}

		Rules m_rules;
		std::map<int, Lost> m_lost;
	};
}
