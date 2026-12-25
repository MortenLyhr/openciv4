#pragma once

// Where the map's plots lie in the world: the one place that knows whether they are squares (the
// game as it is) or hexagons (the Hex Map mod, MapSnapshot::hex; the rules are core/HexGrid.h's).
// World units: plotSize a plot, the origin at the south-west corner of the map's bounding box,
// x east, y north.
//
// Squares: plot (x, y) spans [x, x + 1) * plotSize both ways.
// Hexagons: pointy-top, one plot wide, odd rows half a plot east, rows sqrt(3)/2 of a plot apart.
//
// "Plot units" are what crosses the map window's interface and comes from the game core: a
// plot's column and row plus a share of the plot, (x + 0.5, y + 0.5) its centre. On squares they
// are the world's own units divided by plotSize. On hexagons the share is measured from the
// plot's centre: across the plot's width in x and across its height (corner to corner) in y, so
// that a point's whole part is always its plot.

#include "core/HexGrid.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>
#include <utility>

namespace oc4::render
{
	struct PlotGrid
	{
		int width = 0, height = 0;
		bool wrapX = false, hex = false;
		float plotSize = 1;

		struct Point
		{
			float x = 0, y = 0;
		};

		// The world's size; a map that wraps east-west repeats every worldW().
		float worldW() const { return (hex ? oc4::hex::size(width, height, wrapX).x : float(width)) * plotSize; }
		float worldH() const { return (hex ? oc4::hex::size(width, height, wrapX).y : float(height)) * plotSize; }

		// A plot's centre (any column and row, off the map too).
		Point centre(int x, int y) const
		{
			if (!hex)
				return { (float(x) + 0.5f) * plotSize, (float(y) + 0.5f) * plotSize };
			const oc4::hex::Point c = oc4::hex::centre(x, y);
			return { c.x * plotSize, c.y * plotSize };
		}

		// The plot a point lies in (not wrapped, not clamped to the map).
		std::pair<int, int> plotAt(float wx, float wy) const
		{
			if (!hex)
				return { int(std::floor(wx / plotSize)), int(std::floor(wy / plotSize)) };
			const oc4::hex::Plot p = oc4::hex::plotAt(wx / plotSize, wy / plotSize);
			return { p.x, p.y };
		}

		// Plot units to the world and back.
		Point point(float px, float py) const
		{
			if (!hex)
				return { px * plotSize, py * plotSize };
			const float fx = std::floor(px), fy = std::floor(py);
			const Point c = centre(int(fx), int(fy));
			return { c.x + (px - fx - 0.5f) * plotSize, c.y + (py - fy - 0.5f) * 2 * oc4::hex::kRadius * plotSize };
		}
		Point units(float wx, float wy) const
		{
			if (!hex)
				return { wx / plotSize, wy / plotSize };
			const auto [x, y] = plotAt(wx, wy);
			const Point c = centre(x, y);
			// (kept inside the plot: a point on its rim must not round into the next one)
			const auto share = [](float v) { return std::fmin(std::fmax(v, 0.0f), 0.9999f); };
			return { float(x) + share(0.5f + (wx - c.x) / plotSize), float(y) + share(0.5f + (wy - c.y) / (2 * oc4::hex::kRadius * plotSize)) };
		}

		// Hexagons: the three plot centres round a point (the corners of the triangle of centres it
		// lies in; not wrapped, not clamped) and each one's share of it: 1 at its own centre, 0 on
		// the line between the other two, the three adding up to 1. The largest share is the plot
		// the point lies in; half the difference of two shares is the distance, in plots, to the
		// side between those two plots. The ground blends what the plots have by these.
		struct Nearest
		{
			int x[3]{}, y[3]{};
			float w[3]{};
		};
		Nearest nearest(float wx, float wy) const
		{
			// (axial coordinates: the centres are the whole numbers)
			const float r = (wy / plotSize - oc4::hex::kRadius) / oc4::hex::kRowPitch, q = wx / plotSize - 0.5f - r * 0.5f;
			const float bq = std::floor(q), br = std::floor(r), fq = q - bq, fr = r - br;
			const int iq = int(bq), ir = int(br);
			int aq[3] = { iq, iq + 1, iq }, ar[3] = { ir, ir, ir + 1 };
			Nearest n;
			if (fq + fr < 1)
				n.w[0] = 1 - fq - fr, n.w[1] = fq, n.w[2] = fr;
			else
				aq[0] = iq + 1, ar[0] = ir + 1, n.w[0] = fq + fr - 1, n.w[1] = 1 - fr, n.w[2] = 1 - fq;
			for (int k = 0; k < 3; ++k)
				n.x[k] = aq[k] + (ar[k] - (ar[k] & 1)) / 2, n.y[k] = ar[k];
			return n;
		}

		// A plot's corners, clockwise seen from above: squares 4 from the north-west one, hexagons
		// 6 from the north one. Side i runs from corner i to corner (i + 1) % count.
		int corners(int x, int y, std::array<Point, 6>& out) const
		{
			if (!hex)
			{
				const float x0 = float(x) * plotSize, y0 = float(y) * plotSize, x1 = x0 + plotSize, y1 = y0 + plotSize;
				out = { Point{ x0, y1 }, Point{ x1, y1 }, Point{ x1, y0 }, Point{ x0, y0 }, Point{}, Point{} };
				return 4;
			}
			const auto c = oc4::hex::corners(x, y);
			for (size_t i = 0; i < 6; ++i)
				out[i] = { c[i].x * plotSize, c[i].y * plotSize };
			return 6;
		}

		// The plot across side i of corners() (not wrapped; it may be off the map).
		std::pair<int, int> across(int x, int y, int side) const
		{
			if (!hex)
			{
				static constexpr int kDx[4] = { 0, 1, 0, -1 }, kDy[4] = { 1, 0, -1, 0 };
				return { x + kDx[side & 3], y + kDy[side & 3] };
			}
			const oc4::hex::Step s = oc4::hex::step(oc4::hex::kDirections[size_t(side) % 6], y);
			return { x + s.dx, y + s.dy };
		}

		// The neighbours of a plot (not wrapped): squares 8 in DirectionTypes' order (north first,
		// clockwise), hexagons 6 (north-east first, clockwise). `directions` gets each one's
		// DirectionTypes value.
		int neighbours(int x, int y, std::array<std::pair<int, int>, 8>& out, std::array<int, 8>* directions = nullptr) const
		{
			if (!hex)
			{
				static constexpr int kDx[8] = { 0, 1, 1, 1, 0, -1, -1, -1 }, kDy[8] = { 1, 1, 0, -1, -1, -1, 0, 1 };
				for (int d = 0; d < 8; ++d)
				{
					out[size_t(d)] = { x + kDx[d], y + kDy[d] };
					if (directions)
						(*directions)[size_t(d)] = d;
				}
				return 8;
			}
			for (size_t i = 0; i < 6; ++i)
			{
				const oc4::hex::Step s = oc4::hex::step(oc4::hex::kDirections[i], y);
				out[i] = { x + s.dx, y + s.dy };
				if (directions)
					(*directions)[i] = oc4::hex::kDirections[i];
			}
			return 6;
		}

		// Steps between two plots (the columns' difference the short way round a wrapping map).
		int distance(int x0, int y0, int x1, int y1) const
		{
			int dx = x1 - x0;
			if (wrapX && width > 0)
			{
				if (dx > width / 2)
					dx -= width;
				else if (dx < -(width / 2))
					dx += width;
			}
			if (hex)
			{
				// (round the seam the shorter way is not always the smaller column difference: the
				// odd rows' half plot)
				int steps = oc4::hex::distance(dx, y1 - y0, y0);
				if (wrapX && width > 0 && 2 * std::abs(dx) + 1 >= width)
					steps = std::min(steps, oc4::hex::distance(dx > 0 ? dx - width : dx + width, y1 - y0, y0));
				return steps;
			}
			return std::max(std::abs(dx), std::abs(y1 - y0));
		}
	};
}
