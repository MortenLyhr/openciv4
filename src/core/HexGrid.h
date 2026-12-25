#pragma once

// The hex map's geometry (the Hex Map mod: GlobalDefinesAlt's HEX_MAP = 1), for the host and the
// renderer. The grid's rules as the game core counts them are in core/CvHexMap.h; the two must agree.
//
// The plots stay a W x H array. A plot is a pointy-top hexagon one plot wide (flat side to flat
// side); odd rows stand half a plot further east ("odd-r"), rows are sqrt(3)/2 of a plot apart.
// y grows north, as in the game. A plot has six neighbours: E, W, NE, NW, SE, SW; it has no
// north or south neighbour.
//
// Everything here is in plots (multiply by the plot size for world units), with the world's
// origin at the south-west corner of the map's bounding box, as for the square map.

#include <array>
#include <cmath>
#include <cstdlib>

namespace oc4::hex
{
	inline constexpr float kRowPitch = 0.8660254038f; // sqrt(3)/2: north from one row to the next
	inline constexpr float kRadius = 0.5773502692f;   // 1/sqrt(3): centre to a corner
	inline constexpr float kEdge = 0.5773502692f;     // length of a side (= kRadius)

	// The six neighbours, clockwise from the north-east. The names are DirectionTypes' values, so
	// `kDirections[i]` can go straight to the game core.
	enum Direction { North = 0, NorthEast = 1, East = 2, SouthEast = 3, South = 4, SouthWest = 5, West = 6, NorthWest = 7 };
	inline constexpr std::array<int, 6> kDirections{ NorthEast, East, SouthEast, SouthWest, West, NorthWest };

	struct Step { int dx, dy; };

	// The step to the neighbour in a direction, from a plot in row `y`. North and south give
	// {0, 0} (no such neighbour).
	inline constexpr Step step(int direction, int y)
	{
		const int odd = y & 1;
		switch (direction)
		{
		case East: return { 1, 0 };
		case West: return { -1, 0 };
		case NorthEast: return { odd, 1 };
		case NorthWest: return { odd - 1, 1 };
		case SouthEast: return { odd, -1 };
		case SouthWest: return { odd - 1, -1 };
		default: return { 0, 0 };
		}
	}

	// The six neighbours' steps from row `y`, in kDirections' order.
	inline constexpr std::array<Step, 6> neighbours(int y)
	{
		return { step(NorthEast, y), step(East, y), step(SouthEast, y), step(SouthWest, y), step(West, y), step(NorthWest, y) };
	}

	// The direction of the step (dx, dy) from row `y`, or -1 when the two are not neighbours.
	inline constexpr int direction(int dx, int dy, int y)
	{
		for (const int d : kDirections)
		{
			const Step s = step(d, y);
			if (s.dx == dx && s.dy == dy)
				return d;
		}
		return -1;
	}

	// Steps between two plots given the difference of their columns and rows (already wrapped the
	// short way round) and the first plot's row.
	inline constexpr int distance(int dx, int dy, int y)
	{
		// Cube coordinates: q = x - floor(y / 2), r = y.
		const int y2 = y + dy;
		const auto half = [](int v) { return (v - (v & 1)) / 2; };
		const int dq = dx - (half(y2) - half(y));
		const int dr = dy;
		const int a = dq < 0 ? -dq : dq, b = dr < 0 ? -dr : dr, c = dq + dr < 0 ? -(dq + dr) : dq + dr;
		return a > b ? (a > c ? a : c) : (b > c ? b : c);
	}

	struct Point { float x, y; };

	// A plot's centre.
	inline constexpr Point centre(int x, int y) { return { float(x) + 0.5f + ((y & 1) ? 0.5f : 0.0f), kRadius + float(y) * kRowPitch }; }

	// A plot's six corners, clockwise from the north one. Corner i lies between the neighbours
	// kDirections[(i + 5) % 6] and kDirections[i]; the side from corner i to corner i + 1 faces
	// the neighbour kDirections[i].
	inline constexpr std::array<Point, 6> corners(int x, int y)
	{
		const Point c = centre(x, y);
		const float h = kRadius * 0.5f;
		return { Point{ c.x, c.y + kRadius }, Point{ c.x + 0.5f, c.y + h }, Point{ c.x + 0.5f, c.y - h },
			Point{ c.x, c.y - kRadius }, Point{ c.x - 0.5f, c.y - h }, Point{ c.x - 0.5f, c.y + h } };
	}

	// The size of a map of `width` x `height` plots. A map that wraps east-west repeats every
	// `width` plots: pass wrapX for that (the odd rows' last half plot is then the first one's).
	inline constexpr Point size(int width, int height, bool wrapX = false)
	{
		return { float(width) + (wrapX || height < 2 ? 0.0f : 0.5f), float(height - 1) * kRowPitch + 2 * kRadius };
	}

	struct Plot { int x, y; };

	// The plot a point lies in (not wrapped and not clamped to the map).
	inline Plot plotAt(float px, float py)
	{
		// Fractional axial coordinates round the centre of plot (0, 0), then cube rounding.
		const float fx = px - 0.5f, fy = py - kRadius;
		const float r = fy / kRowPitch;
		const float q = fx - r * 0.5f;
		float rq = std::round(q), rr = std::round(r), rs = std::round(-q - r);
		const float dq = std::fabs(rq - q), dr = std::fabs(rr - r), ds = std::fabs(rs + q + r);
		if (dq > dr && dq > ds)
			rq = -rr - rs;
		else if (dr > ds)
			rr = -rq - rs;
		const int row = int(rr), aq = int(rq);
		return { aq + (row - (row & 1)) / 2, row };
	}
}
