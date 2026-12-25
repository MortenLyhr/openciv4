#pragma once

// A multiplayer game's time limit for a turn. How long one is: the game core's own rule and the XML's numbers
// (CvGame::getMaxTurnLen: CIV4TurnTimerInfo.xml's base, more with the cities and units of the largest player), in
// slices of a quarter of a second (the SDK counts a PitBoss turn's hours as 3600 * 4 of them). The game core's own
// timer counts its updates as slices, of which a multiplayer game here has 30 a second; so this one counts the
// frames instead, every game's the same ones. No frames, no time: while the game is paused, or somebody is awaited,
// it stands still too. The turn the players come into has no limit: they get their bearings first.

#include <algorithm>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <stdexcept>
#include <vector>

namespace oc4::host
{
	class TurnClock
	{
	public:
		static constexpr int kFrameMs = 33; // (Net.cpp's kFrameTime)

		void start(bool limited)
		{
			m_limited = limited;
			m_turn = kNone;
			m_left = -1;
		}

		// Before each frame's update, with the turn it begins in: whether that turn's time is up. (slices: how long a
		// turn is, asked once at its start)
		template <class Slices>
		bool frame(int turn, const Slices& slices)
		{
			if (!m_limited)
				return false;
			if (turn != m_turn)
			{
				const bool first = m_turn == kNone;
				m_turn = turn;
				m_left = first ? -1 : int(int64_t(std::clamp(slices(), 4, 1 << 20)) * 250 / kFrameMs);
			}
			else if (m_left > 0)
				--m_left;
			return m_left == 0;
		}

		int secondsLeft() const
		{
			const int left = m_left;
			return left < 0 ? -1 : int((int64_t(left) * kFrameMs + 999) / 1000);
		}

		// What goes before the host's state, when another game takes that.
		std::vector<std::byte> bytes() const
		{
			const int32_t all[2] = { m_turn, m_left };
			std::vector<std::byte> b(sizeof(all));
			std::memcpy(b.data(), all, sizeof(all));
			return b;
		}
		void take(std::vector<std::byte>& state)
		{
			int32_t all[2];
			if (state.size() < sizeof(all))
				throw std::runtime_error("the host's state is cut short");
			std::memcpy(all, state.data(), sizeof(all));
			state.erase(state.begin(), state.begin() + sizeof(all));
			m_turn = all[0];
			m_left = std::max(all[1], -1);
		}

	private:
		static constexpr int kNone = -1;
		bool m_limited = false;
		int m_turn = kNone;
		std::atomic<int> m_left = -1; // (frames; -1: this turn has no limit)
	};
}
