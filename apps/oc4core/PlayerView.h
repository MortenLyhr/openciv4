#pragma once

// Hidden games (docs/referee-plan.md): the game as one player may know it, in the layout of a save. A referee's host makes it for each
// player; the player's program shows it and runs nothing. What is a secret is not taken out of the state: the state is made anew, empty,
// and only what the player may know is put in, so what nobody thought of stays with the referee.

#include "SaveFile.h"

#include <cstddef>
#include <string>
#include <utility>
#include <vector>

namespace oc4::host
{
	SaveFile playerView(const SaveFile& whole, int player);
	bool canReferee(); // (this program can make them: not on Windows yet)
	bool connected(int player, int other); // by trade (CvPlayer::canTradeNetworkWith)
	// How a unit is called at a player's: whose it is and its number. One that hides whose it is (`hides`, should it be dead already) is the barbarians' there.
	std::pair<int, int> unitFor(int seat, int owner, int id, bool hides);
	void throwDice(unsigned game, unsigned map); // the game's dice from new seeds

	// One state from another: what is the same is told as a place in the one before.
	std::vector<std::byte> stateDelta(const std::vector<std::byte>& before, const std::vector<std::byte>& now);
	std::vector<std::byte> applyDelta(const std::vector<std::byte>& before, const std::vector<std::byte>& delta);
	std::vector<std::byte> packed(const std::vector<std::byte>& data); // (zlib, the size in front)
	std::vector<std::byte> unpacked(const std::vector<std::byte>& data);
	std::vector<std::byte> flat(const SaveFile& view); // (init core and game data, not compressed)
	SaveFile unflat(const std::vector<std::byte>& data, const std::string& modFolder);
}
