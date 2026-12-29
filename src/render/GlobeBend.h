#pragma once

// The globe view's bend on the CPU: the same as the shaders' globeBend (Renderer.h), so what the
// overlay draws over the map (a globe layer's colours, signs, the cities' bars) lands where the
// globe shows those places.
//
// The globe, measured in the original on an 84x52 map (28 of its peaks, its two cities, the ice's
// edge and the globe's own outline in seven views from the equator to both edges of the map, the
// shape fitted to them: 2.5 pixels off on average in a picture 960 wide): on a map that wraps
// east-west the flat map lies round a globe, its middle row on the equator, the point the camera
// looks at on top, the camera straight over it. The globe is taller than a ball: from south to north
// it curves as a circle of `curve`, larger than its radius at the equator, a plot as long there as on
// the flat map; eastwards a plot is `across` times as long. The flat map bends into it as the camera
// goes out (CIV4DetailManager's DF_GLOBE_MORPH). A map that doesn't wrap stays flat.

#include <cmath>

namespace oc4::render
{
	struct GlobeShape
	{
		float x = 0, y = 0;         // the point it is centred on
		float radius = 0;           // at the equator; 0: flat
		float wrapWidth = 0;        // the map's width when it wraps (the flat map's copies), 0: not
		float equator = 0;          // the map's middle row (y)
		float morph = 0;            // 0: the flat map, 1: the globe
		float curve = 0;            // the radius of its curve from south to north
		float across = 1;           // how long a world unit of the map is eastwards, at the equator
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
		const float lon = (p.x - g.x) * g.across / g.radius;
		const float lat = (p.y - g.equator) / g.curve, lat0 = (g.y - g.equator) / g.curve;
		// (how far from the axis: the point, and the one on top)
		const float rim = g.radius - g.curve + (g.curve + p.z) * std::cos(lat), rim0 = g.radius - g.curve + g.curve * std::cos(lat0);
		const float north = (g.curve + p.z) * std::sin(lat) - g.curve * std::sin(lat0), up = rim * std::cos(lon) - rim0;
		const GlobePoint s{ g.x + rim * std::sin(lon), g.y + north * std::cos(lat0) - up * std::sin(lat0), north * std::sin(lat0) + up * std::cos(lat0) };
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
