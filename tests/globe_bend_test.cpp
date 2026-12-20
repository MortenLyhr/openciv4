// Checks the globe view's bend on the CPU (src/render/GlobeBend.h), which places the overlay's
// marks (a globe layer's colours) where the globe shows the map: flat when there is no globe, the
// centre unmoved, the map at its own scale on the sphere, looked at off the middle row, half bent,
// heights outward, and the far side hidden from the eye.

#include "render/GlobeBend.h"

#include <cmath>
#include <cstdio>

using namespace oc4::render;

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

	bool near(float a, float b) { return std::abs(a - b) < 1e-2f; }
	bool near(GlobePoint a, GlobePoint b) { return near(a.x, b.x) && near(a.y, b.y) && near(a.z, b.z); }
}

int main()
{
	// A sphere of radius 1000 under the point looked at (500, 300), the map's middle row there too.
	const GlobeShape globe{ 500, 300, 1000, 6283.1853f, 300, 1, 1000, 1 };
	const GlobeShape flat{};

	// No globe: the flat map's point.
	check(near(globeBend(flat, { 12, 34, 5 }), { 12, 34, 5 }), "flat map unchanged");
	check(globeFacing(flat, { 12, 34, 5 }, { 0, 0, -100 }), "flat map always faces");

	// The point looked at stays put, its height straight up.
	check(near(globeBend(globe, { 500, 300, 0 }), { 500, 300, 0 }), "centre unmoved");
	check(near(globeBend(globe, { 500, 300, 7 }), { 500, 300, 7 }), "centre's height straight up");

	// At the map's own scale: a quarter of the way round is pi/2 x the radius away on the map,
	// east or south; there it is on the sphere's side, level with its centre.
	const float quarter = 3.14159265f / 2 * 1000;
	check(near(globeBend(globe, { 500 + quarter, 300, 0 }), { 1500, 300, -1000 }), "quarter east on the side");
	check(near(globeBend(globe, { 500, 300 - quarter, 0 }), { 500, -700, -1000 }), "quarter south on the side");
	// (a height there points outward, away from the centre)
	check(near(globeBend(globe, { 500 + quarter, 300, 10 }), { 1510, 300, -1000 }), "height outward on the side");

	// Looked at north of the middle row: the middle row's point below it tips away south.
	const GlobeShape north{ 500, 300 + quarter, 1000, 6283.1853f, 300, 1, 1000, 1 };
	check(near(globeBend(north, { 500, 300 + quarter, 0 }), { 500, 300 + quarter, 0 }), "north centre unmoved");
	check(near(globeBend(north, { 500, 300, 0 }), { 500, 300 + quarter - 1000, -1000 }), "middle row a quarter south");

	// Halfway bent: halfway between the flat map and the globe.
	GlobeShape half = globe;
	half.morph = 0.5f;
	check(near(globeBend(half, { 500 + quarter, 300, 0 }), { 500 + (quarter + 1000) / 2, 300, -500 }), "half bent halfway");
	half.morph = 0;
	check(near(globeBend(half, { 500 + quarter, 300, 0 }), { 500 + quarter, 300, 0 }), "unbent flat");

	// Facing: the eye straight above the centre sees the near cap, not the far side.
	const GlobePoint eye{ 500, 300, 3000 };
	check(globeFacing(globe, { 500, 300, 0 }, eye), "centre faces the eye");
	check(globeFacing(globe, { 500 + 400, 300 + 300, 0 }, eye), "near point faces the eye");
	check(!globeFacing(globe, { 500 + 2 * quarter * 0.9f, 300, 0 }, eye), "far side hidden");
	check(!globeFacing(globe, { 500 + quarter, 300, 0 }, eye), "limb at a quarter hidden from a finite eye");

	// Taller than a ball (its curve from south to north a circle twice its radius at the equator), the
	// map half as wide again: a sixth of the way up that circle the globe is thinner by 2000 - 1000.
	const GlobeShape tall{ 500, 300, 1000, 6283.1853f, 300, 1, 2000, 1.5f };
	const float sixth = 3.14159265f / 3 * 2000;
	check(near(globeBend(tall, { 500 + quarter / 1.5f, 300, 0 }), { 1500, 300, -1000 }), "tall: a quarter east is nearer on the map");
	check(std::abs(globeBend(tall, { 500, 300 + sixth, 0 }).y - (300 + 2000 * 0.8660254f)) < 0.1f, "tall: north along its curve");
	check(std::abs(globeBend(tall, { 500, 300 + sixth, 0 }).z + 1000) < 0.1f, "tall: at its axis there");

	if (failures == 0)
		std::printf("globe_bend: all checks passed\n");
	return failures == 0 ? 0 : 1;
}
