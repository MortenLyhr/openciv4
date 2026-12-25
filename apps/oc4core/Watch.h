#pragma once
// The AI plays the player's civilization (Ctrl+Shift+X, or an AI in the Custom Game's first
// slot) while the player watches: for a number of turns or until the player takes over, paused,
// or one turn at a time. Only the counting is here; the player slot, which says who plays, is
// Utility's (startWatching, stopWatching).

#include <chrono>

namespace oc4::host
{
	class Watch
	{
	public:
		using Clock = std::chrono::steady_clock;
		// A turn takes at least this long, unless they go as fast as they can.
		static constexpr std::chrono::milliseconds kTurn{ 1000 };

		// The AI plays from now on, for this many turns (the one going on counts); 0: until stop().
		void start(int turns, bool fast = true)
		{
			*this = {};
			m_on = true;
			m_left = turns > 0 ? turns : 0;
			m_fast = fast;
		}
		void stop() { *this = {}; }

		void pause(bool paused)
		{
			m_paused = m_on && paused;
			m_step = false;
		}
		// To the beginning of the next turn, then paused.
		void step()
		{
			m_paused = m_step = m_on;
		}

		void setFast(bool fast) { m_fast = m_on && fast; }

		// A new turn of the game has begun. True: the turns are over, the player's civilization goes back.
		bool turnBegan(Clock::time_point now = Clock::now())
		{
			m_next = now + kTurn;
			m_step = false;
			return m_on && m_left > 0 && --m_left == 0;
		}

		bool on() const { return m_on; }
		bool paused() const { return m_paused && !m_step; }
		bool fast() const { return m_fast; }
		// Whether the game goes on by itself now.
		bool runs(Clock::time_point now = Clock::now()) const { return m_on && !paused() && (m_fast || m_step || now >= m_next); }
		int turnsLeft() const { return m_left; } // 0: no end

	private:
		bool m_on = false, m_paused = false, m_step = false, m_fast = false;
		Clock::time_point m_next{};
		int m_left = 0;
	};
}
