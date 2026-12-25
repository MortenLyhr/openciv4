// Checks the host's conversion of the game core's map points for the Hex Map mod
// (apps/oc4core/HexPoints.h): a plot's middle stays that plot's middle, and the point half way
// between a plot and each of its six neighbours (as the game core works it out on the square
// grid: a battle's place) comes out half way between the two hexagons, in even and odd rows.

#include "HexPoints.h"

#include <cmath>
#include <cstdio>

using namespace oc4;

namespace
{
	int failures = 0;

	void check(bool ok, const char* what, int x, int y, int d)
	{
		if (!ok)
		{
			std::printf("FAILED: %s (plot %d,%d, direction %d)\n", what, x, y, d);
			++failures;
		}
	}

	bool close(float a, float b) { return std::fabs(a - b) < 2e-3f; }
}

int main()
{
	render::PlotGrid grid;
	grid.hex = true;
	grid.width = 40, grid.height = 24;
	for (int y = 3; y <= 6; ++y)
		for (int x = 5; x <= 6; ++x)
		{
			const auto [ux, uy] = host::hexPlotUnits(float(x) + 0.5f, float(y) + 0.5f);
			const render::PlotGrid::Point at = grid.point(ux, uy), want = grid.centre(x, y);
			check(close(at.x, want.x) && close(at.y, want.y), "a plot's middle is the hexagon's middle", x, y, -1);
			check(int(std::floor(ux)) == x && int(std::floor(uy)) == y, "a plot's middle names its plot", x, y, -1);
			for (const int d : hex::kDirections)
			{
				const hex::Step s = hex::step(d, y);
				// (the game core's middle between the two plots, on its square grid)
				const float cx = float(x) + 0.5f + float(s.dx) / 2, cy = float(y) + 0.5f + float(s.dy) / 2;
				const auto [mx, my] = host::hexPlotUnits(cx, cy);
				const render::PlotGrid::Point got = grid.point(mx, my), a = grid.centre(x, y), b = grid.centre(x + s.dx, y + s.dy);
				// (plot units keep a point just inside its plot, so the side's very middle may be a hair off)
				check(std::fabs(got.x - (a.x + b.x) / 2) < 0.01f && std::fabs(got.y - (a.y + b.y) / 2) < 0.01f,
					"half way to a neighbour is half way between the hexagons", x, y, d);
				// a quarter of the way: inside the first plot
				const auto [qx, qy] = host::hexPlotUnits(float(x) + 0.5f + float(s.dx) / 4, float(y) + 0.5f + float(s.dy) / 4);
				check(int(std::floor(qx)) == x && int(std::floor(qy)) == y, "a quarter of the way to a neighbour is still the plot", x, y, d);
				const render::PlotGrid::Point q = grid.point(qx, qy);
				check(close(q.x, a.x + (b.x - a.x) / 4) && close(q.y, a.y + (b.y - a.y) / 4), "a quarter of the way lies a quarter of the way", x, y, d);
			}
		}
	if (failures == 0)
		std::printf("hex_points_test: all checks passed\n");
	return failures == 0 ? 0 : 1;
}
