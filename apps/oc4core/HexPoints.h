#pragma once

// The Hex Map mod: a point of the map as the game core gives it, on the hex map.
//
// The game core's points (CvPlot::getPoint, CvMap::plotXToPointX: a battle's middle, an effect's
// or a sound's place, the camera's look) are worked out on the square grid: plot (x, y)'s middle
// is (x + 0.5, y + 0.5) plots from the map's south-west corner. The window takes points in "plot
// units" (render/PlotGrid.h), where on the hex map a point's whole part names the hexagon it lies
// in. A plot's middle is the same in both; a point between plots is not: the middle between a
// plot and its north-east neighbour lies, by the square grid's numbers, on the row's edge and a
// whole column off. hexPlotUnits takes such a point to where it lies among the hexagons: between
// the four plot middles round it on the square grid, as far towards each as it was there.

#include "core/HexGrid.h"
#include "render/PlotGrid.h"

#include <cmath>
#include <tuple>
#include <utility>

namespace oc4::host
{
	// (x, y): the game core's point in plots of the square grid. Returns the window's plot units.
	inline std::pair<float, float> hexPlotUnits(float x, float y)
	{
		const float fx = x - 0.5f, fy = y - 0.5f;
		const float bx = std::floor(fx), by = std::floor(fy), u = fx - bx, v = fy - by;
		const int ix = int(bx), iy = int(by);
		const oc4::hex::Point a = oc4::hex::centre(ix, iy), b = oc4::hex::centre(ix + 1, iy), c = oc4::hex::centre(ix, iy + 1), d = oc4::hex::centre(ix + 1, iy + 1);
		const float wx = (a.x * (1 - u) + b.x * u) * (1 - v) + (c.x * (1 - u) + d.x * u) * v;
		const float wy = (a.y * (1 - u) + b.y * u) * (1 - v) + (c.y * (1 - u) + d.y * u) * v;
		oc4::render::PlotGrid grid;
		grid.hex = true;
		const oc4::render::PlotGrid::Point p = grid.units(wx, wy);
		return { p.x, p.y };
	}
}
