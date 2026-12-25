// The hex map's rules (the game core's CvHexMap.h) and the path search on them
// (apps/oc4core/FAStar.cpp): the rules agree with the host's and the renderer's geometry
// (src/core/HexGrid.h), a city's 19 plots are the two rings, and on open ground the shortest way
// is as long as the hex distance, round the map's seam too.

#include "FAStar.h"
#include "core/CvHexMap.h"
#include "core/HexGrid.h"
#include "render/PadMap.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <set>
#include <utility>

namespace
{
	int failures = 0;
	void check(bool ok, const char* what)
	{
		if (!ok)
		{
			std::printf("FAILED: %s\n", what);
			++failures;
		}
	}

	int g_width = 0, g_height = 0;
	bool g_wrap = false;
	std::set<std::pair<int, int>> g_blocked;

	// the game core's hexPlotDistance (CvGameCoreUtils.h), without the map
	int distance(int x1, int y1, int x2, int y2)
	{
		int dx = x2 - x1;
		const int dy = y2 - y1;
		if (!g_wrap)
			return hexmap::distance(dx, dy, y1);
		if (dx > g_width / 2)
			dx -= g_width;
		else if (dx < -(g_width / 2))
			dx += g_width;
		int d = hexmap::distance(dx, dy, y1);
		if (2 * std::abs(dx) + 1 >= g_width)
			d = std::min(d, hexmap::distance(dx > 0 ? dx - g_width : dx + g_width, dy, y1));
		return d;
	}

	int heuristic(int x, int y, int toX, int toY) { return distance(x, y, toX, toY); }
	int cost(FAStarNode*, FAStarNode*, int, const void*, FAStar*) { return 1; }
	int valid(FAStarNode*, FAStarNode* to, int, const void*, FAStar*) { return !g_blocked.count({ to->m_iX, to->m_iY }); }

	// the brute force: steps by flood fill over hexmap::step
	std::vector<int> flood(int fromX, int fromY)
	{
		std::vector<int> steps(size_t(g_width) * g_height, -1);
		std::vector<std::pair<int, int>> front{ { fromX, fromY } };
		steps[size_t(fromY) * g_width + fromX] = 0;
		while (!front.empty())
		{
			std::vector<std::pair<int, int>> next;
			for (const auto& [x, y] : front)
				for (const int side : hexmap::SIDES)
				{
					int dx, dy;
					hexmap::step(side, y, dx, dy);
					int nx = x + dx;
					const int ny = y + dy;
					if (g_wrap)
						nx = (nx + g_width) % g_width;
					if (nx < 0 || nx >= g_width || ny < 0 || ny >= g_height || g_blocked.count({ nx, ny }) || steps[size_t(ny) * g_width + nx] >= 0)
						continue;
					steps[size_t(ny) * g_width + nx] = steps[size_t(y) * g_width + x] + 1;
					next.push_back({ nx, ny });
				}
			front.swap(next);
		}
		return steps;
	}

	void searchAll(const char* what, bool cardinalOnly)
	{
		oc4::host::PathFinder finder;
		FAStar f;
		finder.Initialize(&f, g_width, g_height, g_wrap, false, nullptr, heuristic, cost, valid, nullptr, nullptr, nullptr);
		int wrong = 0, wrongDistance = 0;
		for (int fromY = 0; fromY < g_height; fromY += 3)
			for (int fromX = 0; fromX < g_width; fromX += 5)
			{
				if (g_blocked.count({ fromX, fromY }))
					continue;
				const std::vector<int> steps = flood(fromX, fromY);
				for (int y = 0; y < g_height; ++y)
					for (int x = 0; x < g_width; ++x)
					{
						if (g_blocked.count({ x, y }))
							continue;
						const bool found = finder.GeneratePath(&f, fromX, fromY, x, y, cardinalOnly, 0, false);
						const int length = found ? finder.GetLastNode(&f)->m_iKnownCost : -1;
						if (length != steps[size_t(y) * g_width + x])
							++wrong;
						if (g_blocked.empty() && steps[size_t(y) * g_width + x] != distance(fromX, fromY, x, y))
							++wrongDistance;
						// every step of the way is to a neighbour
						for (const FAStarNode* n = found ? finder.GetLastNode(&f) : nullptr; n && n->m_pParent; n = n->m_pParent)
							if (distance(n->m_pParent->m_iX, n->m_pParent->m_iY, n->m_iX, n->m_iY) != 1)
								++wrong;
					}
			}
		if (wrong || wrongDistance)
		{
			std::printf("FAILED: %s: %d ways not the shortest, %d distances not the flood fill's\n", what, wrong, wrongDistance);
			++failures;
		}
	}
}

int main()
{
	using namespace oc4;

	// The rules agree with HexGrid.h.
	for (int y = -3; y <= 4; ++y)
	{
		for (int d = 0; d < hexmap::NUM_DIRECTIONS; ++d)
		{
			int dx = 9, dy = 9;
			const bool side = hexmap::step(d, y, dx, dy);
			const hex::Step s = hex::step(d, y);
			check(dx == s.dx && dy == s.dy, "a step is HexGrid.h's");
			check(side == (d != hexmap::N && d != hexmap::S) && side == hexmap::isSide(d), "north and south are no sides");
			if (side)
			{
				check(hexmap::direction(dx, dy, y) == d && hex::direction(dx, dy, y) == d, "the step's direction");
				int bx, by;
				hexmap::step(hexmap::opposite(d), y + dy, bx, by);
				check(bx == -dx && by == -dy, "the opposite side leads back");
				check(hexmap::estimate(dx, dy, y) == d, "the way to a neighbour is its side");
				check(hexmap::turnLeft(hexmap::turnRight(d)) == d && hexmap::isSide(hexmap::turnRight(d)), "a turn right, then left");
			}
		}
		for (int dy = -6; dy <= 6; ++dy)
			for (int dx = -6; dx <= 6; ++dx)
			{
				check(hexmap::distance(dx, dy, y) == hex::distance(dx, dy, y), "a distance is HexGrid.h's");
				check((hexmap::distance(dx, dy, y) == 1) == (hexmap::direction(dx, dy, y) != -1), "one step away is a neighbour");
				check(hexmap::distance(dx, dy, y) == hexmap::distance(-dx, -dy, y + dy), "a distance is the same both ways");
			}
		// plotXY's rule (xyStep): the cells of the square -r..r stand for the plots of the hex
		// disk of radius r, each plot once, and the plot for a cell is max(|dx|, |dy|) steps away.
		for (int r = 0; r <= 6; ++r)
		{
			std::set<std::pair<int, int>> disk;
			for (int dy = -r; dy <= r; ++dy)
				for (int dx = -r; dx <= r; ++dx)
				{
					int sx, sy;
					if (!hexmap::xyStep(dx, dy, y, sx, sy))
						continue;
					check(hexmap::distance(sx, sy, y) == std::max(std::abs(dx), std::abs(dy)), "a cell's plot is max(|dx|, |dy|) steps away");
					check(disk.insert({ sx, sy }).second, "a plot of the disk only once");
					if (dy == 0 || (std::abs(dx) <= 1 && std::abs(dy) <= 1))
						check(sx == dx && sy == dy, "along the row and for the neighbours the cell is the plot itself");
				}
			check(int(disk.size()) == 1 + 3 * r * (r + 1), "the whole disk");
		}
		// A city's plots.
		std::set<std::pair<int, int>> seen;
		for (int i = 0; i < hexmap::NUM_CITY_PLOT_SLOTS; ++i)
		{
			int dx, dy;
			const bool plot = hexmap::cityPlot(i, y, dx, dy);
			check(plot == (i < 19), "19 plots in 21 slots");
			if (!plot)
				continue;
			const int d = hexmap::distance(dx, dy, y);
			check(d == (i == 0 ? 0 : i <= 6 ? 1 : 2), "the city, the first ring, the second ring");
			check(hexmap::cityPlotIndex(dx, dy, y) == i, "a city plot's index");
			check(seen.insert({ dx, dy }).second, "a city plot only once");
			if (i >= 1 && i <= 6)
				check(hexmap::direction(dx, dy, y) == hexmap::SIDES[i - 1], "the first ring goes clockwise from the north-east");
		}
		check(hexmap::cityPlotIndex(3, 0, y) == -1 && hexmap::cityPlotIndex(0, 3, y) == -1, "no city plot three away");
	}
	check(hexmap::estimate(0, 2, 0) == hexmap::NE || hexmap::estimate(0, 2, 0) == hexmap::NW, "straight north is one of the two northern sides");
	check(hexmap::estimate(5, 1, 0) == hexmap::E && hexmap::estimate(-5, -1, 1) == hexmap::W, "mostly east, mostly west");
	check(hexmap::nearestSide(hexmap::N) == hexmap::NE && hexmap::nearestSide(hexmap::S) == hexmap::SE && hexmap::nearestSide(hexmap::W) == hexmap::W, "a facing left by the square map");

	// The path search. Without the mod nothing is hex (the flag is off until the XML says so).
	check(!isHexMap(), "the square map until told");
	setHexMap(true);
	g_width = 20;
	g_height = 12;
	g_wrap = false;
	searchAll("open ground", false);
	searchAll("open ground, sides only", true);
	g_wrap = true;
	searchAll("open ground, wrapping east-west", false);
	g_width = 13; // (an odd width wraps too)
	searchAll("open ground, 13 wide, wrapping", false);
	check(distance(0, 3, 12, 3) == 1 && distance(0, 3, 12, 4) == 2 && distance(0, 4, 12, 3) == 1, "neighbours across the seam");
	g_width = 20;
	unsigned seed = 7;
	const auto random = [&seed](int n) { return static_cast<int>((seed = seed * 1103515245u + 12345u) / 65536u % 32768u) % n; };
	for (int i = 0; i < 70; ++i)
		g_blocked.insert({ random(g_width), random(g_height) });
	searchAll("round obstacles, wrapping", false);
	g_blocked.clear();

	// The keys' and the gamepad's six ways.
	{
		using namespace oc4::render;
		check(padEightWay(0, -32768) == 8 && padDigitStep(8, 1) == std::pair{ 0, 1 }, "the square map's eight ways without the mod");
		setHexKeys(true);
		check(padEightWay(32767, 0) == 6 && padEightWay(-32768, 0) == 4, "hex: right 6, left 4");
		check(padEightWay(16000, -28000) == 9 && padEightWay(-16000, -28000) == 7, "hex: up right 9, up left 7");
		check(padEightWay(16000, 28000) == 3 && padEightWay(-16000, 28000) == 1, "hex: down right 3, down left 1");
		const int up = padEightWay(0, -32768), down = padEightWay(0, 32767);
		check((up == 9 || up == 7) && (down == 3 || down == 1), "hex: straight up or down is one of the two sides there, never 8 or 2");
		for (const auto& [digit, side] : { std::pair{ 4, hexmap::W }, { 6, hexmap::E }, { 7, hexmap::NW }, { 9, hexmap::NE }, { 1, hexmap::SW }, { 3, hexmap::SE } })
			for (int row = 0; row < 2; ++row)
			{
				int dx, dy;
				hexmap::step(side, row, dx, dy);
				check(padDigitStep(digit, row) == std::pair{ dx, dy }, "hex: a digit's step is its side's");
			}
		check(padDigitStep(8, 0) == std::pair{ 0, 0 } && padDigitStep(2, 1) == std::pair{ 0, 0 } && padDigitStep(5, 0) == std::pair{ 0, 0 }, "hex: 8, 2 and 5 are no steps");
		check(macKey({ key::Up, false, false, true }, false, true) == (Chord{ key::Numpad0 + 9 }) && macKey({ key::Up, true, false, true }, false, true) == (Chord{ key::Numpad0 + 7 }), "hex: Option+Up north-east, with Shift north-west");
		check(macKey({ key::Down, false, false, true }, false, true) == (Chord{ key::Numpad0 + 3 }) && macKey({ key::Down, true, false, true }, false, true) == (Chord{ key::Numpad0 + 1 }), "hex: Option+Down south-east, with Shift south-west");
		check(macKey({ key::Left, false, false, true }, false, true) == (Chord{ key::Numpad0 + 4 }) && macKey({ key::Right, false, false, true }, false, true) == (Chord{ key::Numpad0 + 6 }), "hex: Option+Left and Right west and east");
		setHexKeys(false);
		check(macKey({ key::Up, false, false, true }, false, true) == (Chord{ key::Numpad0 + 8 }), "the square map: Option+Up is 8");
	}

	if (failures)
		std::printf("%d failures\n", failures);
	else
		std::printf("hex path: ok\n");
	return failures ? 1 : 0;
}
