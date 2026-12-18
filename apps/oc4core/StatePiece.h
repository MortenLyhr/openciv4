#pragma once

// A part of the game's whole state (the bytes a save has of it), as two players' games compare it:
// its mark goes over the link, and only when two marks differ the piece itself does, to say what is
// not the same. Nothing of it is ever written into a save.

#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace oc4::host
{
	struct StatePiece
	{
		// One call of the game core's: so many numbers of a kind, or a string.
		//   c char  b bool  s 2 bytes  i 4 bytes (a long is written as 4, too)
		//   f float  d double  t text  w wide text (its place only: names and messages are in each
		//   player's own language, and no rule of the game reads them)
		struct Write
		{
			char kind;
			uint32_t count;
			const void* from = nullptr; // the caller, this game's own
		};

		uint32_t index = 0; // which piece (GameSession::statePiece)
		int turn = 0;
		std::vector<std::byte> bytes;
		std::vector<Write> writes;

		void add(char kind, const void* values, uint32_t count, const void* from);
		static uint32_t sizeOf(char kind); // of one of them

		uint64_t mark() const;

		// The replay's messages left out of the game's piece: a city's founding is told to its own
		// player only. Found by their shape: how many there are, then turn, kind, x, y, player, text and
		// colour of each (CvGame::write, CvReplayMessage::write). With them how often the game was
		// loaded, which follows: a player who comes back has loaded it once more. False when there are none, or a mod's
		// game core writes them otherwise: then the piece stays whole.
		bool leaveOutReplay();

		// The game's script text (CvGame::write's first narrow text), left out of the game's piece: a mod's
		// scripts write each player's own there before a save (BUG its reminders). False when there is none.
		bool leaveOutScriptText();

		// What the game core only remembers of what it worked out, left out of a player's piece: it fills
		// those in when somebody asks, a window of this player's too, so they are there in one game and
		// not yet in another. (CvCity::write's ranks; CvCityAI::write's closeness to players and floating
		// defenders; CvPlayerAI::write's strategy, averages, upgrades, values of resources and attitudes
		// by borders.) A wrong one shows in what is done with it. And whether a unit's fight is shown close
		// up (CvUnit::write's combat focus), which follows this player's windows. Found by their shape; false when a
		// mod's game core writes them otherwise.
		bool leaveOutRemembered(uint32_t players);

		// The game core writes its lists' items as they lie in memory (CLinkList::Write), also the bytes
		// between their members, which hold whatever was there before. Those of every item of `size`
		// bytes from `from` on: 0.
		void clearFiller(uint32_t size, uint32_t from);

		void leaveOut(const std::vector<bool>& out); // (by write)

		// Over the link. (read: false when it is no piece)
		std::vector<std::byte> packed() const;
		bool unpack(const std::vector<std::byte>& from);
	};

	// Where two pieces differ, a line for each place, this game's value after the host's: the first
	// `most` of them, or up to where one has more things in it than the other.
	std::string difference(const StatePiece& host, const StatePiece& mine, const std::function<std::string(const void*)>& place, size_t most = 40);

	// The piece as text, a line for each write (development).
	std::string asText(const StatePiece& piece, const std::function<std::string(const void*)>& place);
}
