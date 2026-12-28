// In place of PlayerView.cpp in a browser program whose mod's core lacks what that asks of the standard one (openciv4_mod2, AdvCiv's):
// such a mod is only for games played alone, and there is no referee in them.
#include "PlayerView.h"

#include <stdexcept>

namespace oc4::host
{
	namespace
	{
		[[noreturn]] void none() { throw std::logic_error("no hidden games with this mod's game core"); }
	}

	SaveFile playerView(const SaveFile&, int) { none(); }
	bool canReferee() { return false; }
	bool connected(int, int) { none(); }
	std::pair<int, int> unitFor(int, int, int, bool) { none(); }
	void throwDice(unsigned, unsigned) { none(); }
	std::vector<std::byte> stateDelta(const std::vector<std::byte>&, const std::vector<std::byte>&) { none(); }
	std::vector<std::byte> applyDelta(const std::vector<std::byte>&, const std::vector<std::byte>&) { none(); }
	std::vector<std::byte> packed(const std::vector<std::byte>&) { none(); }
	std::vector<std::byte> unpacked(const std::vector<std::byte>&) { none(); }
	std::vector<std::byte> flat(const SaveFile&) { none(); }
	SaveFile unflat(const std::vector<std::byte>&, const std::string&) { none(); }
}
