#include "GreatWall.h"
#include "Utility.h"
#include "CvGameCoreDLL.h"
#include "CvCity.h"
#include "CvGlobals.h"
#include "CvMap.h"
#include "CvPlot.h"
#include <algorithm>
#include <utility>

namespace oc4::host
{
	// The pieces of an edge followed round: a closed loop when every side is walled (and it did
	// not go round the world), else the runs of walled sides between the gaps. `round` is how far
	// from its start the edge ended (0, 0 unless it went round the world).
	namespace
	{
		struct WallEdge
		{
			std::array<int, 2> from, to;
			bool walled = false;
		};

		void chainsOf(const std::vector<WallEdge>& edges, std::array<int, 2> round, GreatWall& wall)
		{
			if (edges.empty())
				return;
			size_t first = 0;
			bool all = true;
			for (size_t i = 0; i < edges.size(); ++i)
				if (!edges[i].walled)
				{
					all = false;
					first = (i + 1) % edges.size();
				}
			if (all)
			{
				GreatWallChain& c = wall.chains.emplace_back();
				c.closed = round == std::array<int, 2>{ 0, 0 };
				if (!c.closed)
					c.corners.push_back(edges.front().from);
				for (size_t i = 0; i < edges.size(); ++i)
					c.corners.push_back(edges[i].to);
				return;
			}
			GreatWallChain* piece = nullptr;
			for (size_t k = 0; k < edges.size(); ++k)
			{
				WallEdge e = edges[(first + k) % edges.size()];
				if (first + k >= edges.size())
					for (std::array<int, 2>* corner : { &e.from, &e.to })
						*corner = { (*corner)[0] + round[0], (*corner)[1] + round[1] };
				if (!e.walled)
				{
					piece = nullptr;
					continue;
				}
				if (!piece)
				{
					piece = &wall.chains.emplace_back();
					piece->corners.push_back(e.from);
				}
				piece->corners.push_back(e.to);
			}
		}

		// The Hex Map mod's wall: the same rules along the hexagons' sides. The territory is joined
		// through the six neighbours; the edge is followed clockwise (the territory on its right)
		// from the first side south of the city where the territory ends. Three plots meet at a
		// corner, so the edge never has a choice there. Corners are on the lattice GreatWall.h names.
		GreatWall traceHexGreatWall(const CvCity& city)
		{
			GreatWall wall;
			wall.cityX = city.getX();
			wall.cityY = city.getY();
			CvMap& map = GC.getMap();
			const CvPlot* cityPlot = city.plot();
			const PlayerTypes owner = city.getOwner();
			if (!cityPlot || owner == NO_PLAYER || cityPlot->getOwner() != owner)
				return wall;
			// (sides and corners clockwise from the north-east side and the north corner, as core/HexGrid.h)
			static constexpr DirectionTypes kSides[6] = { DIRECTION_NORTHEAST, DIRECTION_EAST, DIRECTION_SOUTHEAST, DIRECTION_SOUTHWEST, DIRECTION_WEST, DIRECTION_NORTHWEST };
			static constexpr int kCornerX[6] = { 0, 1, 1, 0, -1, -1 }, kCornerY[6] = { 2, 1, -1, -2, -1, 1 };
			// (a plot off the map's sides is the one round the world; one past its top or bottom is none)
			const auto plotAt = [&](std::array<int, 2> p) -> const CvPlot* {
				if (p[1] < 0 || p[1] >= map.getGridHeight())
					return nullptr;
				if (!map.isWrapX() && (p[0] < 0 || p[0] >= map.getGridWidth()))
					return nullptr;
				return map.plot(p[0], p[1]); // (wraps)
			};
			const auto across = [](std::array<int, 2> p, int side) -> std::array<int, 2> {
				const int odd = p[1] & 1;
				switch (kSides[side])
				{
				case DIRECTION_EAST: return { p[0] + 1, p[1] };
				case DIRECTION_WEST: return { p[0] - 1, p[1] };
				case DIRECTION_NORTHEAST: return { p[0] + odd, p[1] + 1 };
				case DIRECTION_NORTHWEST: return { p[0] + odd - 1, p[1] + 1 };
				case DIRECTION_SOUTHEAST: return { p[0] + odd, p[1] - 1 };
				default: return { p[0] + odd - 1, p[1] - 1 };
				}
			};
			std::vector<char> inside(size_t(map.numPlots()), 0);
			const auto index = [&](const CvPlot* p) { return size_t(p->getY() * map.getGridWidth() + p->getX()); };
			const auto in = [&](std::array<int, 2> p) {
				const CvPlot* plot = plotAt(p);
				return plot && inside[index(plot)] != 0;
			};
			std::vector<std::array<int, 2>> todo{ { wall.cityX, wall.cityY } };
			inside[index(cityPlot)] = 1;
			while (!todo.empty())
			{
				const auto at = todo.back();
				todo.pop_back();
				for (int side = 0; side < 6; ++side)
				{
					const CvPlot* n = plotAt(across(at, side));
					if (!n || n->getOwner() != owner || inside[index(n)])
						continue;
					inside[index(n)] = 1;
					todo.push_back({ n->getX(), n->getY() });
				}
			}
			// South of the city (south-east and south-west by turns) to the territory's last plot;
			// the side it ends at is where the edge begins.
			std::array<int, 2> at{ wall.cityX, wall.cityY };
			int side = 2; // (the south-east side)
			for (int n = 0; n < 2 * map.getGridHeight() && in(across(at, side)); ++n)
			{
				at = across(at, side);
				side = side == 2 ? 3 : 2;
			}
			const int area = cityPlot->getAreaIdForGreatWall();
			const auto landOfArea = [&](std::array<int, 2> p) {
				const CvPlot* plot = plotAt(p);
				return plot && !plot->isWater() && plot->getAreaIdForGreatWall() == area;
			};
			const auto corner = [](std::array<int, 2> p, int k) -> std::array<int, 2> {
				return { 2 * p[0] + 1 + (p[1] & 1) + kCornerX[k % 6], 2 + 3 * p[1] + kCornerY[k % 6] };
			};
			std::vector<WallEdge> edges;
			const std::array<int, 2> startAt = at;
			const int startSide = side;
			const size_t limit = size_t(map.numPlots()) * 6 + 6;
			const auto backAtStart = [&] {
				const int x = at[0] - startAt[0];
				return at[1] == startAt[1] && side == startSide && (map.isWrapX() ? x % map.getGridWidth() : x) == 0;
			};
			do
			{
				// (this side of the plot: from its corner `side` to the next one, the plot across it outside)
				edges.push_back({ corner(at, side), corner(at, side + 1), landOfArea(at) && landOfArea(across(at, side)) });
				// (round the corner: on along this plot's next side, or, where the plot across that is
				// of the territory too, along that plot's side towards the one outside)
				if (const auto q = across(at, (side + 1) % 6); in(q))
					at = q, side = (side + 5) % 6;
				else
					side = (side + 1) % 6;
			} while (!backAtStart() && edges.size() < limit);
			chainsOf(edges, { 2 * (at[0] - startAt[0]), 0 }, wall);
			return wall;
		}
	}

	GreatWall traceGreatWall(const CvCity& city)
	{
		GreatWall wall;
		wall.cityX = city.getX();
		wall.cityY = city.getY();
		CvMap& map = GC.getMap();
		const CvPlot* cityPlot = city.plot();
		const PlayerTypes owner = city.getOwner();
		if (!cityPlot || owner == NO_PLAYER || cityPlot->getOwner() != owner)
			return wall;

		if (isHexMap())
			return traceHexGreatWall(city);

		// The owner's territory joined to the city's plot, side by side (not corner to corner).
		std::vector<char> inside(size_t(map.numPlots()), 0);
		const auto index = [&](int x, int y) -> int {
			const CvPlot* p = map.plot(x, y); // (wraps)
			return p ? p->getY() * map.getGridWidth() + p->getX() : -1;
		};
		const auto in = [&](int x, int y) {
			const int i = index(x, y);
			return i >= 0 && inside[size_t(i)] != 0;
		};
		static constexpr int dx[4] = { 0, 1, 0, -1 }, dy[4] = { 1, 0, -1, 0 }; // north, east, south, west
		std::vector<std::array<int, 2>> todo{ { wall.cityX, wall.cityY } };
		inside[size_t(index(wall.cityX, wall.cityY))] = 1;
		while (!todo.empty())
		{
			const auto [x, y] = todo.back();
			todo.pop_back();
			for (int d = 0; d < 4; ++d)
			{
				const CvPlot* n = map.plot(x + dx[d], y + dy[d]);
				if (!n || n->getOwner() != owner)
					continue;
				const int i = index(x + dx[d], y + dy[d]);
				if (inside[size_t(i)])
					continue;
				inside[size_t(i)] = 1;
				todo.push_back({ x + dx[d], y + dy[d] });
			}
		}

		// Its edge from the plot south of the city where the territory ends: that plot's south
		// side, heading west, the territory on the right. At each corner the edge turns right
		// where it can, so plots that only touch at a corner stay apart.
		int sy = wall.cityY;
		for (int n = 0; n < map.getGridHeight() && in(wall.cityX, sy - 1); ++n)
			--sy;
		// (the plots ahead of a corner, right and left, by heading)
		const auto ahead = [](int px, int py, int d, bool right) -> std::array<int, 2> {
			switch (d)
			{
			case 0: return right ? std::array{ px, py } : std::array{ px - 1, py };
			case 1: return right ? std::array{ px, py - 1 } : std::array{ px, py };
			case 2: return right ? std::array{ px - 1, py - 1 } : std::array{ px, py - 1 };
			default: return right ? std::array{ px - 1, py } : std::array{ px - 1, py - 1 };
			}
		};
		std::vector<WallEdge> edges;
		const int area = cityPlot->getAreaIdForGreatWall();
		const auto landOfArea = [&](int x, int y) {
			const CvPlot* p = map.plot(x, y);
			return p && !p->isWater() && p->getAreaIdForGreatWall() == area;
		};
		const std::array<int, 2> start{ wall.cityX + 1, sy };
		std::array<int, 2> at = start;
		int d = 3;
		const size_t limit = size_t(map.numPlots()) * 4 + 4;
		// (the corners are not wrapped, so that a wall over the map's edge stays in one piece; a border
		// that goes round the world comes back to its start a map's width, or height, away)
		const auto backAtStart = [&] {
			const int x = at[0] - start[0], y = at[1] - start[1];
			return (map.isWrapX() ? x % map.getGridWidth() : x) == 0 && (map.isWrapY() ? y % map.getGridHeight() : y) == 0;
		};
		do
		{
			const std::array<int, 2> to{ at[0] + dx[d], at[1] + dy[d] };
			// (the edge's plots: the territory's on the right, the other on the left)
			const auto r = ahead(at[0], at[1], d, true), l = ahead(at[0], at[1], d, false);
			edges.push_back({ at, to, landOfArea(r[0], r[1]) && landOfArea(l[0], l[1]) });
			at = to;
			const auto fr = ahead(at[0], at[1], d, true), fl = ahead(at[0], at[1], d, false);
			if (!in(fr[0], fr[1]))
				d = (d + 1) % 4;
			else if (in(fl[0], fl[1]))
				d = (d + 3) % 4;
		} while ((!backAtStart() || d != 3) && edges.size() < limit);
		const std::array<int, 2> round{ at[0] - start[0], at[1] - start[1] }; // (0, 0 unless it went round the world)

		// A closed loop starts where the first edge ends; pieces start after a gap.
		chainsOf(edges, round, wall);
		return wall;
	}
}

namespace oc4::host
{
	void Engine::AddGreatWall(CvCity* city)
	{
		std::lock_guard lock(greatWallMutex);
		if (city)
			m_greatWallAsked.push_back({ { city->getX(), city->getY() }, true });
	}

	void Engine::RemoveGreatWall(CvCity* city)
	{
		std::lock_guard lock(greatWallMutex);
		if (city)
			m_greatWallAsked.push_back({ { city->getX(), city->getY() }, false });
	}

	void Engine::resetGreatWalls(std::vector<GreatWall> walls, bool fromWonders)
	{
		std::lock_guard lock(greatWallMutex);
		m_greatWalls = std::move(walls);
		m_greatWallAsked.clear();
		m_greatWallFromWonders = fromWonders;
		++greatWallVersion;
	}

	void Engine::layGreatWalls(const std::function<std::vector<std::pair<int, int>>()>& wonderCities)
	{
		std::vector<std::pair<std::array<int, 2>, bool>> asked;
		bool fromWonders = false;
		{
			std::lock_guard lock(greatWallMutex);
			asked.swap(m_greatWallAsked);
			fromWonders = m_greatWallFromWonders && wonderCities;
			if (fromWonders)
				m_greatWallFromWonders = false;
		}
		if (fromWonders)
			for (const auto& [x, y] : wonderCities())
				asked.push_back({ { x, y }, true });
		if (asked.empty())
			return;
		std::lock_guard lock(greatWallMutex);
		for (const auto& [at, built] : asked)
		{
			if (!built)
			{
				if (std::erase_if(m_greatWalls, [&](const GreatWall& w) { return w.cityX == at[0] && w.cityY == at[1]; }) > 0)
					++greatWallVersion;
				continue;
			}
			// (one wall: while it stands, the engine lays no other)
			const CvPlot* plot = GC.getMap().plot(at[0], at[1]);
			const CvCity* city = plot ? plot->getPlotCity() : nullptr;
			if (!m_greatWalls.empty() || !city)
				continue;
			m_greatWalls.push_back(traceGreatWall(*city));
			++greatWallVersion;
		}
	}
}
