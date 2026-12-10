#pragma once

// The globe view's bend on the CPU: the same as the shaders' globeBend (Renderer.h), so what the
// overlay draws over the map (a globe layer's colours, signs, the cities' bars) lands where the
// globe shows those places.
//
// The globe (seen in Wine, backlog #128): on a map that wraps east-west the flat map lies on a
// sphere at its own scale (a plot 180 units of arc both ways: 31 plots east of the point looked at
// is about 51 degrees round on an 84x52 map, the same share of the width on a 128x80 one), its
// middle row on the equator, the point the camera looks at on top; the flat map bends into it as
// the camera goes out (CIV4DetailManager's DF_GLOBE_MORPH). A map that doesn't wrap stays flat.

#include <cmath>

namespace oc4::render
{
	struct GlobeShape
	{
		float x = 0, y = 0;         // the point it is centred on
		float radius = 0;           // 0: flat
		float wrapWidth = 0;        // the map's width when it wraps (the flat map's copies), 0: not
		float equator = 0;          // the map's middle row (y)
		float morph = 0;            // 0: the flat map, 1: the globe
	};

	struct GlobePoint
	{
		float x = 0, y = 0, z = 0;
	};

	// A point of the flat map (z above the ground's plane) where the globe puts it.
	inline GlobePoint globeBend(const GlobeShape& g, GlobePoint p)
	{
		if (g.radius <= 0 || g.morph <= 0)
			return p;
		const float lon = (p.x - g.x) / g.radius;
		const float lat = (p.y - g.equator) / g.radius, lat0 = (g.y - g.equator) / g.radius;
		const float ux = std::cos(lat) * std::sin(lon), uy = std::sin(lat), uz = std::cos(lat) * std::cos(lon);
		const float ry = uy * std::cos(lat0) - uz * std::sin(lat0), rz = uy * std::sin(lat0) + uz * std::cos(lat0);
		const float h = g.radius + p.z;
		const GlobePoint s{ g.x + ux * h, g.y + ry * h, rz * h - g.radius };
		return { p.x + (s.x - p.x) * g.morph, p.y + (s.y - p.y) * g.morph, p.z + (s.z - p.z) * g.morph };
	}

	// Whether a point of the flat map, bent, faces the eye (not round the globe's far side): its
	// surface's up (the bent point a little higher, less the bent point) towards the eye.
	inline bool globeFacing(const GlobeShape& g, GlobePoint flat, GlobePoint eye)
	{
		if (g.radius <= 0 || g.morph <= 0)
			return true;
		const GlobePoint a = globeBend(g, flat), b = globeBend(g, { flat.x, flat.y, flat.z + 10 });
		return (b.x - a.x) * (eye.x - a.x) + (b.y - a.y) * (eye.y - a.y) + (b.z - a.z) * (eye.z - a.z) > 0;
	}
}
