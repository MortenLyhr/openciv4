// Checks that a search used again (GeneratePath's bReuse: the way shown while the mouse moves over the
// map, the AI's many destinations from one plot) finds the ways a new search finds, whatever
// destinations came before (apps/oc4core/FAStar.cpp). It did not: no way led through the destination
// before, so a boat's way went round the plot the mouse had just been on.

#include "FAStar.h"

#include <cstdio>
#include <cstdlib>
#include <algorithm>
#include <vector>

namespace
{
	constexpr int kSize = 12;
	int g_plot[kSize * kSize]; // what stepping on a plot costs, 0 for none

	int heuristic(int x, int y, int toX, int toY) { return std::max(std::abs(x - toX), std::abs(y - toY)); }
	int cost(FAStarNode*, FAStarNode* to, int, const void*, FAStar*) { return g_plot[to->m_iY * kSize + to->m_iX]; }
	int valid(FAStarNode*, FAStarNode* to, int, const void*, FAStar*) { return g_plot[to->m_iY * kSize + to->m_iX] > 0; }

	// the way's cost, -1 for no way
	int way(oc4::host::PathFinder& finder, FAStar& f, int x, int y, bool reuse)
	{
		return finder.GeneratePath(&f, 0, 0, x, y, false, 0, reuse) ? finder.GetLastNode(&f)->m_iKnownCost : -1;
	}
}

int main()
{
	oc4::host::PathFinder finder;
	FAStar used, fresh;
	finder.Initialize(&used, kSize, kSize, false, false, nullptr, heuristic, cost, valid, nullptr, nullptr, nullptr);
	finder.Initialize(&fresh, kSize, kSize, false, false, nullptr, heuristic, cost, valid, nullptr, nullptr, nullptr);
	int failures = 0;

	// A strait one plot wide: to its second plot, then one further.
	std::fill(std::begin(g_plot), std::begin(g_plot) + kSize, 1);
	way(finder, used, 1, 0, true);
	if (const int c = way(finder, used, 2, 0, true); c != 2)
	{
		std::printf("FAILED: two plots on, after one: cost %d\n", c);
		++failures;
	}

	unsigned seed = 1;
	const auto random = [&seed](int n) { return static_cast<int>((seed = seed * 1103515245u + 12345u) / 65536u % 32768u) % n; };
	for (int map = 0; map < 200; ++map)
	{
		for (int& p : g_plot)
			p = random(4) ? 1 + random(5) : 0;
		g_plot[0] = 1;
		finder.ForceReset(&used);
		for (int i = 0; i < 60; ++i)
		{
			const int x = random(kSize), y = random(kSize);
			const int a = way(finder, used, x, y, true), b = way(finder, fresh, x, y, false);
			if (a != b && ++failures < 10)
				std::printf("FAILED: map %d, way %d to %d,%d costs %d, a new search's %d\n", map, i, x, y, a, b);
		}
	}
	if (!failures)
		std::printf("path reuse: ok\n");
	return failures ? 1 : 0;
}
