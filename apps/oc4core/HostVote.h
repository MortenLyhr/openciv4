#pragma once

// The vote to let another player host a shared game, as its host counts it. It passes with as many votes as
// the game's setting says (LostPlayers::needed), the one who asked for it counted, and never without the
// yes of who is to host: it is their computer and their line. When only two play, both must say yes, so that
// neither takes the hosting from the other. One vote at a time, for a minute.

#include "LostPlayers.h"

namespace oc4::host
{
	class HostVote
	{
	public:
		using Time = LostPlayers::Time;
		enum class State { None, Open, Passed, Refused, Against, Late, Left };
		static constexpr std::chrono::seconds kTime{ 60 };

		static int needed(int players, int percent) { return players == 2 ? 2 : LostPlayers::needed(players, percent); }

		bool open() const { return m_seat >= 0; }
		int seat() const { return m_seat; }
		int by() const { return m_by; }

		bool start(int by, int seat, Time now)
		{
			if (open() || seat < 0)
				return false;
			m_by = by, m_seat = seat, m_until = now + kTime;
			m_said = { { by, true } };
			return true;
		}
		// (the first word counts)
		void say(int from, bool yes)
		{
			if (open())
				m_said.try_emplace(from, yes);
		}
		void close() { *this = {}; }

		// How it stands with the players there, the host among them.
		State state(Time now, const std::vector<int>& present, int percent) const
		{
			if (!open())
				return State::None;
			if (std::ranges::find(present, m_seat) == present.end())
				return State::Left;
			if (const auto own = m_said.find(m_seat); own != m_said.end() && !own->second)
				return State::Refused;
			const int needed = HostVote::needed(int(present.size()), percent);
			if (count(present, true) >= needed && m_said.contains(m_seat))
				return State::Passed;
			if (int(present.size()) - count(present, false) < needed)
				return State::Against;
			return now >= m_until ? State::Late : State::Open;
		}
		int count(const std::vector<int>& present, bool yes) const
		{
			return int(std::ranges::count_if(present, [&](int p) { const auto it = m_said.find(p); return it != m_said.end() && it->second == yes; }));
		}
		int seconds(Time now) const { return std::max(0, int(std::chrono::ceil<std::chrono::seconds>(m_until - now).count())); }
		std::vector<int> answered() const
		{
			std::vector<int> seats;
			for (const auto& [seat, yes] : m_said)
				seats.push_back(seat);
			return seats;
		}

	private:
		int m_by = -1, m_seat = -1;
		Time m_until{};
		std::map<int, bool> m_said;
	};
}
