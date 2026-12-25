#include "render/MapView.h"

#include "anim/Animation.h"
#include "core/FileUtil.h"
#include "gfx/DdsImage.h"
#include "nif/KfmFile.h"
#include "nif/NifFile.h"
#include "render/Particles.h"
#include "render/PlotGrid.h"

#include <windows.h>

#include <algorithm>
#include <bit>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <deque>
#include <format>
#include <functional>
#include <limits>
#include <map>
#include <numbers>
#include <queue>
#include <stdexcept>
#include <thread>
#include <unordered_map>
#include <unordered_set>

namespace oc4::render
{
	namespace
	{
		constexpr uint32_t kTile = 128;  // atlas tiles are resampled to this size
		constexpr uint32_t kTileMips = 8; // 128 .. 1
		constexpr uint32_t kSlots = 32;  // atlas slots per terrain
		constexpr int kSub = 16;         // terrain quads per plot side (the original has a height every 1/16 plot)
		constexpr size_t kMaxPlayers = 256;
		constexpr std::array<float, 4> kDefaultGridLine = { 0, 0.5f, 1.0f / 128, 0 }; // a terrain without grid art: as BtS's land
		constexpr size_t kGridTerrains = 64; // terrains with their own grid line (gridLines in the shader); more take the 64th's
		constexpr uint16_t kNoOverlay = 0xFFFF;
		// The culture borders' tiles (art/terrain/routes/rivers/noriverborder.dds and the rest):
		// 512 texels a side, cells of a plot (128) in four columns and three rows.
		constexpr int kBorderArtSize = 512;

		// DirectionTypes bits, as in the game's connection masks.
		constexpr int kNorthEast = 1 << 1, kSouthEast = 1 << 3, kSouthWest = 1 << 5, kNorthWest = 1 << 7;

		constexpr char kTerrainHlsl[] = R"hlsl(
cbuffer Terrain : register(b1, UNIFORMS)
{
	int2 mapSize;
	int wrapX;
	int wrapY;
	float plotSize;
	uint terrainCount;
	uint showGrid;
	uint showBorders;
	float3 worldOffset;
	float waterZ;
	uint showFog;
	uint3 terrainPad;
	float4 playerColors[256];
	// By terrain, its grid line as the original paints it into the terrain's grid texture
	// (<Grid> in CIV4ArtDefines_Terrain.xml): the ground under the line goes towards grey x by
	// y (land: black by half; coast and ocean: white), z the line's width in plots.
	float4 gridLines[64];
};

Texture2D plots : register(t0, space2);          // 16-bit unorm: terrain, overlay terrain (hills, peaks), owner + 1, flags
Texture2DArray atlas : register(t1, space2);     // 32 tiles per terrain
Texture2DArray decals : register(t2, space2);    // features painted on the ground (flood plains)
Texture2DArray details : register(t3, space2);   // the terrains' detail textures (grey around one half)
Texture2D cells : register(t4, space2);          // 16-bit unorm, two texels a tile: its layers lowest first (atlas slice | rotation << 14), 0xFFFF none
Texture2D borders : register(t5, space2);        // the culture borders' tiles, four texels a plot corner: owner + 1, cell, slice of borderArt, quarter turns (clockwise)
Texture2DArray borderArt : register(t6, space2); // the original's border tiles (noriverborder.dds, the rivers' BorderFiles...): their alpha
SamplerState atlasSampler : register(s1, space2);
SamplerState borderArtSampler : register(s6, space2);
SamplerState decalSampler : register(s2, space2);
SamplerState detailSampler : register(s3, space2);

struct VSIn
{
	float3 pos : TEXCOORD0;
	float3 nrm : TEXCOORD1;
};

struct PSIn
{
	float4 pos : SV_Position;
	float3 world : TEXCOORD0;
	float3 nrm : NORMAL;
	float3 drawn : TEXCOORD1; // where it is drawn (the copy, bent round the globe): the distance fog's
	float under : TEXCOORD2;  // the culture borders' pass: 1 where the ground is under the water's level
};

PSIn VSTerrain(VSIn i)
{
	PSIn o;
	o.drawn = globeBend(i.pos + worldOffset);
	o.pos = mul(float4(o.drawn, 1), viewProj);
	o.world = i.pos;
	o.nrm = i.nrm;
	o.under = 0;
	return o;
}

int2 wrapPlot(int2 p)
{
	// (in floats: an integer modulo is slow on some GPUs, Maxwell's among them; exact for map sizes)
	float2 size = float2(mapSize);
	int2 w = p - int2(size * floor((float2(p) + 0.5) / size));
	p.x = wrapX ? w.x : clamp(p.x, 0, mapSize.x - 1);
	p.y = wrapY ? w.y : clamp(p.y, 0, mapSize.y - 1);
	return p;
}

uint4 plotAt(int2 p) { return uint4(round(plots.Load(int3(wrapPlot(p), 0)) * 65535.0)); }

// An atlas slice turned by quarter turns clockwise.
float4 tile(uint slice, uint rotation, float2 uv, float2 dx, float2 dy)
{
	if (rotation == 1)
	{
		uv = float2(uv.y, 1 - uv.x);
		dx = float2(dx.y, -dx.x);
		dy = float2(dy.y, -dy.x);
	}
	else if (rotation == 2)
	{
		uv = 1 - uv;
		dx = -dx;
		dy = -dy;
	}
	else if (rotation == 3)
	{
		uv = float2(1 - uv.y, uv.x);
		dx = float2(-dx.y, dx.x);
		dy = float2(-dy.y, dy.x);
	}
	return atlas.SampleGrad(atlasSampler, float3(uv, slice), dx, dy);
}

// Smooth noise in [0, 1] over the map, `scale` cells a plot: around a wrapping map without a seam.
float valueNoise(float2 p, float scale)
{
	float2 q = p * scale;
	float2 c = floor(q), f = q - c;
	f = f * f * (3 - 2 * f);
	float2 period = float2(mapSize) * scale;
	float v[4];
	[unroll] for (int k = 0; k < 4; ++k)
	{
		float2 at = c + float2(k & 1, k >> 1);
		if (wrapX)
			at.x -= period.x * floor(at.x / period.x);
		if (wrapY)
			at.y -= period.y * floor(at.y / period.y);
		uint h = uint(at.x) * 0x9E3779B1u ^ uint(at.y) * 0x85EBCA77u;
		h ^= h >> 15;
		h *= 0x2C1B3C6Du;
		h ^= h >> 12;
		v[k] = float(h & 0xFFFF) / 65535.0;
	}
	return lerp(lerp(v[0], v[1], f.x), lerp(v[2], v[3], f.x), f.y);
}

// The ground's light, as measured in the original: the sun from the south-east (slopes facing the
// camera lit, the far side of a ridge dark), flat land a little lighter and bluer than its tiles,
// and how much a slope's light changes with its angle to the sun.
static const float3 kGroundSun = float3(-0.39, 0.59, -0.70);
static const float3 kGroundLight = float3(0.012, 0.024, 0.07);
static const float kSlopeLight = 0.6;

static const int2 kCorner[4] = { int2(0, 1), int2(1, 1), int2(1, 0), int2(0, 0) }; // top left, top right, bottom right, bottom left

// The culture borders, as the original draws them (CultureBorderShader.fx): the tiles of the plot
// corner nearest p, each an owner's, from a cell of its file (a plot square centred on the
// corner, north up unturned), turned back as its river piece is; of them the most opaque, in its
// owner's colour. As colour and alpha to lay over the ground.
float4 cultureBorder(float2 p)
{
	float2 v = floor(p + 0.5);
	float2 l = p - v; // from the corner, in plots: x east, y north
	int2 c = int2(v);
	int2 corners = mapSize + int2(wrapX ? 0 : 1, wrapY ? 0 : 1);
	int2 w = c - int2(float2(corners) * floor((float2(c) + 0.5) / float2(corners)));
	c.x = wrapX ? w.x : clamp(c.x, 0, corners.x - 1);
	c.y = wrapY ? w.y : clamp(c.y, 0, corners.y - 1);
	float best = 0;
	uint owner = 0;
	[unroll] for (int s = 0; s < 4; ++s)
	{
		uint4 t = uint4(round(borders.Load(int3(c.x * 4 + s, c.y, 0)) * 255.0));
		float2 q = l;
		// (the piece turned t.a quarter turns clockwise: the point as many counter-clockwise)
		[unroll] for (uint k = 0; k < 3; ++k)
			q = k < t.a ? float2(-q.y, q.x) : q;
		q = clamp(q + 0.5, 0.5 / 128, 1 - 0.5 / 128);
		float2 uv = (float2(t.g % 4, t.g / 4) + float2(q.x, 1 - q.y)) * 0.25;
		float a = t.r == 0 ? 0 : borderArt.SampleLevel(borderArtSampler, float3(uv, t.b), 0).r;
		if (a > best)
		{
			best = a;
			owner = t.r;
		}
	}
	if (owner == 0)
		return 0;
	float3 oc = playerColors[min(owner - 1, 255)].rgb;
	// (the line, the tiles' opaque middle, a shade darker, as measured before)
	float stroke = smoothstep(0.6, 0.95, best);
	return float4(oc * lerp(1, 0.85, stroke), best * lerp(1, 0.95, stroke));
}

// What a plot's brightness in the fog of war (0 never seen, wasVisible seen before, 1 seen now,
// between them while it fades) says: how far it is revealed, and how far it is seen now.
float2 fogKnown(float shade)
{
	return float2(saturate(shade / max(wasVisible, 0.0001)), saturate((shade - wasVisible) / max(1 - wasVisible, 0.0001)));
}

// What the active team knows of the ground at p, blended between plot centres: 0 where it has
// not been, wasVisible where it does not see now, 1 where it does.
float fogAt(float2 p)
{
#ifdef OC4_HEX_MAP
	{
		// (hexagons: between the three plot centres round the point)
		const HexNear n = hexNear(p);
		const float3 s = hexSmooth(n.w);
		float2 v = 0;
		[unroll] for (int j = 0; j < 3; ++j)
			v += s[j] * fogKnown(plotAt(n.plot[j]).b / 65535.0);
		return v.x * lerp(wasVisible, 1, v.y);
	}
#else
	float2 c = p - 0.5;
	int2 cell = int2(floor(c));
	float2 w = smoothstep(0, 1, c - cell);
	float2 known[4];
	[unroll] for (int k = 0; k < 4; ++k)
	{
		known[k] = fogKnown(plotAt(cell + kCorner[k]).b / 65535.0);
	}
	float2 v = lerp(lerp(known[3], known[2], w.x), lerp(known[0], known[1], w.x), w.y);
	return v.x * lerp(wasVisible, 1, v.y);
#endif
}

#ifdef OC4_HEX_MAP
// ---- Hexagons (the Hex Map mod): the fragment shaders of "terrain-hex.hlsl", this source with
// OC4_HEX_MAP defined. Without it the shaders are the squares' alone. ----

// On the map: a plot off it has no owner and no river (plotAt gives the edge's plot for it).
bool hexOnMap(int2 plot) { return plot.y >= 0 && plot.y < mapSize.y && (wrapX || (plot.x >= 0 && plot.x < mapSize.x)); }

// A river along the side between two neighbouring plots (their axial coordinates and flags). A
// plot's flags say which of its own sides have one: 32 its east, 16 its south-east, 64 its
// south-west (updatePlots).
bool hexRiverBetween(int2 a, uint fa, int2 b, uint fb)
{
	if (a.y == b.y)
		return ((a.x < b.x ? fa : fb) & 32) != 0;
	const bool aNorth = a.y > b.y;
	const int2 north = aNorth ? a : b, south = aNorth ? b : a;
	return ((aNorth ? fa : fb) & (south.x > north.x ? 16 : 64)) != 0;
}

float hexSegment(float2 p, float2 a, float2 b)
{
	const float2 v = b - a;
	return length(p - a - v * saturate(dot(p - a, v) / dot(v, v)));
}

// A plain tile of a terrain (cells: atlas slice | quarter turns << 14) at p, the tiles a plot
// square each, every other one mirrored so that they meet without a seam.
float4 hexTile(uint entry, float2 p, float2 dpx, float2 dpy)
{
	const float2 m = abs(frac(p * 0.5) * 2 - 1);
	return tile(entry & 0x3FFF, entry >> 14, float2(m.x, 1 - m.y), float2(dpx.x, -dpx.y), float2(dpy.x, -dpy.y));
}

// Where the plots' sides are taken to run for the ground (MapView's hexWarp, the same numbers).
float2 hexWarp(float2 p)
{
	const float2 o = float2(37.5, 11.25);
	return p + 0.36 * (float2(valueNoise(p, 1), valueNoise(p + o, 1)) - 0.5) + 0.2 * (float2(valueNoise(p, 3), valueNoise(p + o, 3)) - 0.5)
		+ 0.08 * (float2(valueNoise(p, 8), valueNoise(p + o, 8)) - 0.5);
}

// The same without its finest part: for lines drawn along the sides (the borders; the rivers'
// ribbons are laid so), which that part would make ragged.
float2 hexWarpSmooth(float2 p)
{
	const float2 o = float2(37.5, 11.25);
	return p + 0.36 * (float2(valueNoise(p, 1), valueNoise(p + o, 1)) - 0.5) + 0.2 * (float2(valueNoise(p, 3), valueNoise(p + o, 3)) - 0.5);
}

// The culture borders on hexagons, with the original's look. Its border tiles are for squares, but
// across a straight border they are all one profile (noriverborder.dds, the cell for an owner's
// land to the north, alpha by distance from the border: the line at the border, then a glow from
// about half down to nothing half a plot inside); that profile is laid here along the owner's
// side of every hexagon side between two owners, in the owner's colour as cultureBorder paints it.
// The border's corners are rounded (kBorderRound): where a hexagon has two neighbouring sides
// to other owners its corner is cut off along an arc, and if the two plots beyond belong to one
// owner the cut corner is drawn as theirs, so that both lines follow one curve. Along a side with
// a river each line keeps to its own bank (kBorderBank from the side). borders holds a plot's
// owner + 1 at four times its column.
static const float kBorderRound = 0.33;
static const float kBorderBank = 0.12;
static const int2 kHexStep[6] = { int2(0, 1), int2(1, 0), int2(1, -1), int2(0, -1), int2(-1, 0), int2(-1, 1) }; // axial: NE, E, SE, SW, W, NW
static const float2 kHexOut[6] = { float2(0.5, 0.8660254), float2(1, 0), float2(0.5, -0.8660254), float2(-0.5, -0.8660254), float2(-1, 0), float2(-0.5, 0.8660254) };
static const float2 kHexCorner[6] = { float2(0, 0.5773503), float2(0.5, 0.2886751), float2(0.5, -0.2886751), float2(0, -0.5773503), float2(-0.5, -0.2886751), float2(-0.5, 0.2886751) };

int2 hexPlot(int2 axial) { return int2(axial.x + (axial.y - (axial.y & 1)) / 2, axial.y); }

// How far q (the grid's own lengths) is from the nearest side with a river: of its own plot's six
// sides and of the six that run on outwards from its corners; 1 if none (any other is 0.5 away).
float hexRiverNear(float2 q)
{
	const HexNear n = hexNear(q);
	const int own = n.w.x >= n.w.y ? (n.w.x >= n.w.z ? 0 : 2) : (n.w.y >= n.w.z ? 1 : 2);
	const int2 h = n.axial[own];
	if (!hexOnMap(hexPlot(h)))
		return 1;
	const float2 l = q - hexCentre(h);
	const uint flags = plotAt(hexPlot(h)).a;
	uint beyondFlags[6];
	bool beyondOn[6];
	[unroll] for (int k = 0; k < 6; ++k)
	{
		beyondOn[k] = hexOnMap(hexPlot(h + kHexStep[k]));
		beyondFlags[k] = plotAt(hexPlot(h + kHexStep[k])).a;
	}
	float r = 1;
	[unroll] for (int s = 0; s < 6; ++s)
	{
		const int next = s == 5 ? 0 : s + 1;
		if (beyondOn[s] && hexRiverBetween(h, flags, h + kHexStep[s], beyondFlags[s]))
			r = min(r, hexSegment(l, kHexCorner[s], kHexCorner[next]));
		if (beyondOn[s] && beyondOn[next] && hexRiverBetween(h + kHexStep[s], beyondFlags[s], h + kHexStep[next], beyondFlags[next]))
			r = min(r, hexSegment(l, kHexCorner[next], kHexCorner[next] * 2));
	}
	return r;
}

// Where the plots' sides are taken to run for whatever marks the plots off: the culture borders,
// the grid (MapView's hexSides, the same numbers; the Great Wall stands there). The true
// hexagons, bent with the ground by kSidesBend of its bend only, so that the plots can be
// counted; along a side with a river wholly, as the river is laid (hexWarpSmooth), so that a
// border keeps to its bank, and eased from the one to the other over half a plot.
static const float kSidesBend = 0.25;
float2 hexSides(float2 p)
{
	const float2 q = hexWarpSmooth(p);
	return lerp(p, q, lerp(1, kSidesBend, smoothstep(0.08, 0.5, hexRiverNear(q))));
}

float4 hexBorderPaint(uint owner, float d)
{
	// (the tile's cell is a plot square: the border across its middle, the owner's land above)
	const float across = clamp(0.5 - d, 0.5 / 128, 1 - 0.5 / 128);
	const float a = borderArt.SampleLevel(borderArtSampler, float3(0.125, across * 0.25, 0), 0).r;
	const float3 oc = playerColors[min(owner - 1, 255)].rgb;
	const float stroke = smoothstep(0.6, 0.95, a);
	return float4(oc * lerp(1, 0.85, stroke), a * lerp(1, 0.95, stroke));
}

float4 hexBorder(float2 p)
{
	const HexNear n = hexNear(p);
	const int own = n.w.x >= n.w.y ? (n.w.x >= n.w.z ? 0 : 2) : (n.w.y >= n.w.z ? 1 : 2);
	const int2 h = n.axial[own];
	const float2 l = p - hexCentre(h);
	const bool onMap = hexOnMap(hexPlot(h));
	const int2 hq = wrapPlot(hexPlot(h));
	const uint o = onMap ? uint(round(borders.Load(int3(hq.x * 4, hq.y, 0)).r * 255.0)) : 0;
	const uint flags = plotAt(hexPlot(h)).a;
	uint beyond[6], beyondFlags[6];
	bool river[6], beyondOn[6];
	[unroll] for (int k = 0; k < 6; ++k)
	{
		const int2 b = h + kHexStep[k];
		const bool there = hexOnMap(hexPlot(b));
		const int2 q = wrapPlot(hexPlot(b));
		beyond[k] = there ? uint(round(borders.Load(int3(q.x * 4, q.y, 0)).r * 255.0)) : 0;
		beyondFlags[k] = plotAt(hexPlot(b)).a;
		beyondOn[k] = there;
		river[k] = onMap && there && hexRiverBetween(h, flags, b, beyondFlags[k]);
	}
	// d: how far inside the owner's border the point is; byRiver: how far from its part along a river
	float d = 1, byRiver = 1;
	uint other = 0;
	float otherD = 0;
	[unroll] for (int s = 0; s < 6; ++s)
	{
		if (beyond[s] == o)
			continue;
		const int next = s == 5 ? 0 : s + 1, prev = s == 0 ? 5 : s - 1;
		float2 a = kHexCorner[s], b = kHexCorner[next];
		const float2 along = (b - a) / kHexRadius;
		float here = 1;
		// (an end where the border goes on along the neighbour's side: round the arc that cuts the corner of the plot beyond)
		if (beyond[prev] == o)
		{
			here = min(here, length(l - a - normalize(kHexOut[s] - a) * (kBorderRound * 1.1547005)) - kBorderRound);
			a += along * (kBorderRound * 0.5773503);
		}
		if (beyond[next] == o)
		{
			here = min(here, length(l - b - normalize(kHexOut[s] - b) * (kBorderRound * 1.1547005)) - kBorderRound);
			b -= along * (kBorderRound * 0.5773503);
		}
		here = min(here, hexSegment(l, a, b));
		bool wet = river[s];
		// (how far inside this side's line along a river the point is, for the bank's line)
		float mine = wet ? here : 1;
		// (an end where it turns round this plot's own corner: the corner cut off along an arc.
		// Not where three owners meet: there the three borders run on to the corner, as the
		// squares' borders do, and no owner's colour lies in a cut-off corner of another's)
		if (beyond[next] != o && (beyond[s] == beyond[next] || beyond[s] == 0 || beyond[next] == 0))
		{
			const float2 corner = kHexCorner[next], away = corner / kHexRadius;
			const float2 from = l - (corner - away * (kBorderRound * 1.1547005));
			const float reach = length(from);
			if (dot(from, away) >= reach * 0.8660254)
			{
				here = min(here, kBorderRound - reach);
				// (one of the corner's two sides along a river: the bank's line leaves the side's
				// own line evenly across the arc, from the river's side to the dry one)
				if (river[s] || river[next])
				{
					const float u = dot(from, (along - away * 0.5) / 0.8660254) / max(0.5 * reach, 1e-5);
					mine = min(mine, kBorderRound - reach + (river[s] && river[next] ? 0 : 0.15 * saturate(river[s] ? (u + 1) / 2 : (1 - u) / 2)));
				}
				wet = wet || river[next];
				if (reach > kBorderRound)
				{
					// (the plots beyond of one owner: the cut corner is theirs, their line follows
					// the arc. One of them nobody's: the corner stays bare, as beside any rounded corner)
					if (beyond[s] == beyond[next] && beyond[s] != 0)
					{
						other = beyond[s];
						otherD = reach - kBorderRound - (wet ? kBorderBank : 0);
					}
				}
			}
		}
		d = min(d, here);
		byRiver = min(byRiver, mine);
		// (the border goes on along a river between the two plots beyond a corner: the bank's
		// line starts here as it does in the neighbour of the same owner, no step between them)
		if (beyond[prev] == o && beyondOn[prev] && beyondOn[s] && hexRiverBetween(h + kHexStep[prev], beyondFlags[prev], h + kHexStep[s], beyondFlags[s]))
			byRiver = min(byRiver, hexSegment(l, kHexCorner[s], kHexCorner[s] * 2));
		if (beyond[next] == o && beyondOn[next] && beyondOn[s] && hexRiverBetween(h + kHexStep[next], beyondFlags[next], h + kHexStep[s], beyondFlags[s]))
			byRiver = min(byRiver, hexSegment(l, kHexCorner[next], kHexCorner[next] * 2));
	}
	if (other != 0)
		return hexBorderPaint(other, otherD);
	if (o == 0)
		return 0;
	// (a river's bank: the line that far inside where the river's side is the nearest)
	d -= kBorderBank * saturate(1 - (byRiver - d) / 0.15);
	return d < -0.05 ? 0 : hexBorderPaint(o, d);
}

// The ground on hexagons. The original's terrain art is made for squares (16 masks round the
// corner where four plots meet), so here each plot's terrain is its plain tile, and at every
// point the tiles of the three plots round it (hexNear) are blended by their shares: sharply,
// along seams that a noise bends a little, so that the hexagons' sides are soft and not ruled.
// Hills and peaks lay their terrain over their own hexagon the same way. Then, as on squares:
// the grid along the plots' sides, the detail textures, flood plains, the light, the fog of war.
// Rivers are drawn here too, as water along the sides that have one.
float4 hexTerrain(PSIn i)
{
	const float2 p = i.world.xy / plotSize;
	const float2 dpx = ddx(p), dpy = ddy(p);
	const HexNear n = hexNear(p);
	uint4 d[3];
	float2 known = 0;
	const float3 smooth = hexSmooth(n.w);
	[unroll] for (int k = 0; k < 3; ++k)
	{
		d[k] = plotAt(n.plot[k]);
		known += smooth[k] * fogKnown(d[k].b / 65535.0);
	}
	if (showFog && known.x == 0)
		return float4(0, 0, 0, 1);

	// The seams: the plots' shapes bent (hexWarp, as the ground's heights are), and each terrain
	// reaching over a side as far as a noise of its own lets it, so that the seam is ragged and
	// wide where the original's blend masks make it so. Two plots of one terrain have the same
	// noise: no seam between them.
	const float2 pw = hexWarp(p);
	const HexNear nw = hexNear(pw);
	const float3 smoothW = hexSmooth(nw.w);
	float3 share = pow(max(nw.w, 0), 4);
	uint4 e[3];
	float3 dry = 0; // (1 for a land plot)
	[unroll] for (int a = 0; a < 3; ++a)
	{
		const int2 q = wrapPlot(nw.plot[a]);
		e[a] = uint4(round(cells.Load(int3(q.x * 2, q.y, 0)) * 65535.0));
		dry[a] = (plotAt(nw.plot[a]).a & 1) != 0 ? 0 : 1;
	}
	// (the three plots of one terrain and tile, as nearly everywhere inside a field: nothing to
	// blend, the tile and its detail are read once and the seam's noises not at all)
	const bool one = e[0].r == e[1].r && e[0].r == e[2].r;
	if (!one)
	{
		[unroll] for (int r = 0; r < 3; ++r)
		{
			const float kind = float(e[r].r & 0x3FFF);
			const float reach = 0.6 * valueNoise(p + kind * float2(7.31, 3.17), 5) + 0.4 * valueNoise(p + kind * float2(3.11, 9.7), 13);
			share[r] *= exp2(5 * (reach - 0.5));
		}
	}
	share /= share.x + share.y + share.z;

	float3 color = 0, lineColor = 0, detail = 0, landColor = 0, seaColor = 0;
	float lineWidth = 0;
	const float2 dp = p * 0.5;
	if (one)
	{
		const float4 s = hexTile(e[0].r, p, dpx, dpy);
		const float4 gl = gridLines[min((e[0].r & 0x3FFF) >> 5, 63u)];
		color = s.rgb;
		detail = details.SampleGrad(detailSampler, float3(dp, (e[0].r & 0x3FFF) >> 5), dpx * 0.5, dpy * 0.5).rgb;
		lineColor = lerp(s.rgb, gl.xxx, gl.y);
		lineWidth = gl.z;
		landColor = dot(share, dry) * s.rgb;
		seaColor = (1 - dot(share, dry)) * s.rgb;
	}
	else
	{
		[unroll] for (int t = 0; t < 3; ++t)
		{
			const float4 s = hexTile(e[t].r, p, dpx, dpy);
			landColor += share[t] * dry[t] * s.rgb;
			seaColor += share[t] * (1 - dry[t]) * s.rgb;
			const float3 ds = details.SampleGrad(detailSampler, float3(dp, (e[t].r & 0x3FFF) >> 5), dpx * 0.5, dpy * 0.5).rgb;
			const float4 gl = gridLines[min((e[t].r & 0x3FFF) >> 5, 63u)];
			color += share[t] * s.rgb;
			detail += share[t] * ds;
			lineColor += share[t] * lerp(s.rgb, gl.xxx, gl.y);
			lineWidth += share[t] * gl.z;
		}
	}
	// The shore, as the original's: where land and water plots meet, the water terrain's tile for
	// a straight shore (its beach and shallows, by its own alpha) laid over the land's ground,
	// its midline half way between the plots as the squares' tiles have it; further out the
	// water's plain tile takes over.
	const float landW = dot(nw.w, dry), landS = dot(share, dry);
	if (landS > 0.001 && landS < 0.999)
	{
		const int wet = dry.x == 0 && (dry.y != 0 || nw.w.x >= nw.w.y) && (dry.z != 0 || nw.w.x >= nw.w.z) ? 0 : (dry.y == 0 && (dry.z != 0 || nw.w.y >= nw.w.z) ? 1 : 2);
		const int2 q = wrapPlot(nw.plot[wet]);
		const uint shore = uint(round(cells.Load(int3(q.x * 2 + 1, q.y, 0)).r * 65535.0));
		if (shore != 0xFFFF)
		{
			const float along = abs(frac((p.x + p.y * 0.5) * 0.5) * 2 - 1);
			// (across the shore by the ground's own height, so that the beach is as wide where a hill
			// or a river's bed stands at the shore as on flat land: the water's edge where the
			// squares' tiles have it on flat land, 0.32 of a plot on the land's side of the midline;
			// flat land 0.012 of a plot above the water, the sea's floor 0.05 below, levelHeight)
			const float high = (i.world.z - waterZ) / plotSize;
			const float across = high >= 0 ? 0.32 * (1 - saturate(high / 0.012)) : 0.32 + 0.68 * saturate(-high / 0.05);
			float4 s = tile(shore & 0x3FFF, shore >> 14, float2(along, clamp(1 - across, 0.004, 0.996)), float2(dpx.x, -dpx.y), float2(dpy.x, -dpy.y));
			s.a *= smoothstep(0.0, 0.08, across);
			color = lerp(lerp(landColor / landS, s.rgb, s.a), seaColor / (1 - landS), smoothstep(0.75, 0.97, across));
		}
	}
	// Hills and peaks: the original's picture of a lone one, the four tiles round its plot's middle
	// that have it at one corner (a peak's rock, snow and shaded side, a hill's slopes), laid over
	// the ground by the tiles' own alpha; neighbouring ones' pictures run into each other.
	[unroll] for (int o = 0; o < 3; ++o)
	{
		if (e[o].g == 0xFFFF)
			continue;
		const int2 q = wrapPlot(nw.plot[o]);
		const uint4 quarters = uint4(round(cells.Load(int3(q.x * 2 + 1, q.y, 0)) * 65535.0));
		const float2 from = pw - hexCentre(nw.axial[o]);
		const bool east = from.x >= 0, north = from.y >= 0;
		const uint entry = north ? (east ? quarters.a : quarters.b) : (east ? quarters.r : quarters.g);
		float4 s;
		if (entry != 0xFFFF)
		{
			const float2 f = saturate(float2(east ? from.x : from.x + 1, north ? from.y : from.y + 1));
			s = tile(entry & 0x3FFF, entry >> 14, float2(f.x, 1 - f.y), float2(dpx.x, -dpx.y), float2(dpy.x, -dpy.y));
			s.a *= smoothstep(0.0, 0.2, nw.w[o]); // (to nothing where the plot is no longer one of the three)
			s.a *= 1 - smoothstep(0.55, 0.85, length(from)); // (and away from the hill itself: its shade is not laid on the flat land round it)
		}
		else
			s = float4(hexTile(e[o].g, p, dpx, dpy).rgb, smoothstep(0.3, 0.6, smoothW[o] + 0.25 * (valueNoise(p, 4) - 0.5)));
		color = lerp(color, s.rgb, s.a);
		lineColor = lerp(lineColor, s.rgb * 0.5, s.a);
	}

	// The shares in order: the plot the point lies in, and how far its nearest side is.
	const float first = max(n.w.x, max(n.w.y, n.w.z)), last = min(n.w.x, min(n.w.y, n.w.z));
	const float second = n.w.x + n.w.y + n.w.z - first - last;
	float edge = (first - second) * 0.5;

	if (showGrid)
	{
		// (the grid's lines where the borders run: hexSides)
		const float3 gw = hexNear(hexSides(p)).w;
		const float gFirst = max(gw.x, max(gw.y, gw.z)), gLast = min(gw.x, min(gw.y, gw.z));
		edge = (gFirst - (gw.x + gw.y + gw.z - gFirst - gLast)) * 0.5;
		float footprint = max(length(float2(dpx.x, dpy.x)), length(float2(dpx.y, dpy.y)));
		float lod = max(log2(footprint * 128), 0);
		float level = floor(lod);
		float cover = 0;
		[unroll] for (int m = 0; m < 2; ++m)
		{
			float l = level + m;
			float texel = exp2(l) / 128;
			float width = lineWidth * exp2(l);
			float c = clamp((width + texel) * 0.5 - edge, 0, min(width, texel)) / texel;
			cover += (l <= 3 ? c : 0) * (m == 0 ? 1 - (lod - level) : lod - level);
		}
		color = lerp(color, lineColor, saturate(cover));
	}

	color += detail - 0.5;

	// Flood plains and the like, painted on the ground: on the plots that have them.
	const uint decal = max(d[0].a >> 8, max(d[1].a >> 8, d[2].a >> 8));
	if (decal > 0)
	{
		const float amount = dot(smooth, float3((d[0].a >> 8) == decal, (d[1].a >> 8) == decal, (d[2].a >> 8) == decal));
		const float4 tex = decals.SampleGrad(decalSampler, float3(p * 2, decal - 1), dpx * 2, dpy * 2);
		const float patches = 0.5 * valueNoise(p, 3) + 0.3 * valueNoise(p, 7) + 0.2 * valueNoise(p, 17);
		color = lerp(color, tex.rgb + detail - 0.5, smoothstep(0.45, 0.65, amount * (0.35 + 0.95 * patches)));
	}

	const float3 nrm = normalize(i.nrm);
	const float ndl = saturate(dot(nrm, -kGroundSun));
	color = saturate(color + kGroundLight + (ndl - saturate(-kGroundSun.z)) * kSlopeLight);
	if (showFog)
		color *= known.x * lerp(wasVisible, 1, known.y);
	return float4(color * distanceFog(i.drawn), 1);
}

#endif

float4 PSTerrain(PSIn i) : SV_Target
{
#ifdef OC4_HEX_MAP
	return hexTerrain(i);
#else
	// The tile grid is offset by half a plot: each tile spans four plot centres.
	float2 p = i.world.xy / plotSize;
	float2 c = p - 0.5;
	int2 cell = int2(floor(c));
	float2 f = c - cell;
	float2 uv = float2(f.x, 1 - f.y); // atlas tiles have north up
	float2 dcx = ddx(c), dcy = ddy(c);
	float2 dx = float2(dcx.x, -dcx.y), dy = float2(dcy.x, -dcy.y);

	float2 known[4]; // revealed, visible
	uint decal[4];   // 1-based decal of the plot's feature, 0 none
	[unroll] for (int k = 0; k < 4; ++k)
	{
		uint4 d = plotAt(cell + kCorner[k]);
		known[k] = fogKnown(d.b / 65535.0);
		decal[k] = d.a >> 8;
	}

	// Nothing to blend where the team has been to none of the four plots: black, as the fog
	// below would make it.
	if (showFog && known[0].x + known[1].x + known[2].x + known[3].x == 0)
		return float4(0, 0, 0, 1);

	// The tile's layers, worked out when the plots change (updateCells): the lowest as a whole
	// tile, every higher one over it by its alpha, then the hills and peaks.
	int2 at = int2(clamp(cell.x + 1, 0, mapSize.x) * 2, clamp(cell.y + 1, 0, mapSize.y));
	uint4 lo = uint4(round(cells.Load(int3(at, 0)) * 65535.0));
	uint4 hi = uint4(round(cells.Load(int3(at + int2(1, 0), 0)) * 65535.0));
	uint entry[6] = { lo.r, lo.g, lo.b, lo.a, hi.r, hi.g };
	float3 color = 0;
	float3 lineColor = 0; // the ground as the grid texture has it under a grid line
	float lineWidth = 0;
	float3 detail = 0.5; // blended as the colours are
	float2 dp = p * 0.5; // detail repeats every 2 plots (the landscape's 4 plots a cell, texture scale 2)
	[loop] for (int step = 0; step < 6; ++step)
	{
		uint e = entry[step];
		if (e == 0xFFFF)
			break;
		uint slice = e & 0x3FFF;
		float4 s = tile(slice, e >> 14, uv, dx, dy);
		float3 ds = details.Sample(detailSampler, float3(dp, slice >> 5)).rgb;
		color = step == 0 ? s.rgb : lerp(color, s.rgb, s.a);
		detail = step == 0 ? ds : lerp(detail, ds, s.a);
		float4 gl = gridLines[min(slice >> 5, 63u)];
		float3 lc = lerp(s.rgb, gl.xxx, gl.y);
		lineColor = step == 0 ? lc : lerp(lineColor, lc, s.a);
		lineWidth = step == 0 ? gl.z : lerp(lineWidth, gl.z, s.a);
	}

	// The grid, as the original draws it: each terrain's blend atlas swapped for its grid twin,
	// the same tiles with a line along the plot edges (through the middle of each tile). So it
	// lies in the ground itself: over hills and down to the sea floor, under the water, rivers,
	// forests and improvements, lit and fogged as the ground is. The grid textures' mips are
	// drawn by hand: down to 16 texels a plot each draws the line again, as many texels wide
	// and as dark as the full texture does (so it stays a pixel or two wide, not fainter), and
	// the smaller ones have none. Sampled as they are: trilinear (isotropic), bilinear texels.
	if (showGrid)
	{
		float2 edge = abs(p - round(p)); // plots to the nearest edge
		float footprint = max(length(float2(dcx.x, dcy.x)), length(float2(dcx.y, dcy.y))); // plots a pixel
		float lod = max(log2(footprint * 128), 0); // the mip, 128 texels a plot at the top
		float level = floor(lod);
		float2 cover = 0;
		[unroll] for (int m = 0; m < 2; ++m)
		{
			float l = level + m;
			float texel = exp2(l) / 128;
			float width = lineWidth * exp2(l); // (as many texels as at the top)
			// a line of `width` filtered over a texel; none from 8 texels a plot down
			float2 c = clamp((width + texel) * 0.5 - edge, 0, min(width, texel)) / texel;
			cover += (l <= 3 ? c : 0) * (m == 0 ? 1 - (lod - level) : lod - level);
		}
		color = lerp(color, lineColor, saturate(cover.x + cover.y - cover.x * cover.y));
	}

	// The detail textures sharpen the ground up close (their mips fade to grey far away). Added
	// round their grey, as the original adds them: the ground keeps its tiles' colour.
	color += detail - 0.5;

	// Features painted on the ground (flood plains: grass on the plot's own ground): blended
	// between the plot centres that have them, in patches that grow together towards the
	// plot's edges with river and leave the ground between them away from it.
	uint d = max(max(decal[0], decal[1]), max(decal[2], decal[3]));
	if (d > 0)
	{
		float2 w = smoothstep(0, 1, f);
		float4 has = float4(decal[0] == d, decal[1] == d, decal[2] == d, decal[3] == d);
		float amount = lerp(lerp(has[3], has[2], w.x), lerp(has[0], has[1], w.x), w.y);
		// Distance to the nearest plot edge with river, in plots (a plot's flags 16 and 32: river
		// along its south and east edges).
		int2 own = int2(floor(p));
		float river = 2;
		[unroll] for (int r = 0; r < 9; ++r)
		{
			int2 q = own + int2(r % 3 - 1, r / 3 - 1);
			uint flags = plotAt(q).a;
			if (flags & 16)
				river = min(river, length(p - float2(clamp(p.x, q.x, q.x + 1), q.y)));
			if (flags & 32)
				river = min(river, length(p - float2(q.x + 1, clamp(p.y, q.y, q.y + 1))));
		}
		float nearRiver = 1 - smoothstep(0.05, 0.8, river);
		float4 tex = decals.Sample(decalSampler, float3(p * 2, d - 1)); // (tiled: wrapping)
		float patches = 0.5 * valueNoise(p, 3) + 0.3 * valueNoise(p, 7) + 0.2 * valueNoise(p, 17);
		float cover = amount * lerp(0.3, 1.0, nearRiver);
		color = lerp(color, tex.rgb + detail - 0.5, smoothstep(0.45, 0.65, cover * (0.35 + 0.95 * patches)));
	}

	float3 n = normalize(i.nrm);
	// Lit as the original lights the ground: its light is added, not multiplied, so flat land
	// keeps its tiles' own colour (grassland as bright as GrassBlend.dds) and slopes are lighter
	// or darker by how much more or less they face the sun than flat land does.
	float ndl = saturate(dot(n, -kGroundSun));
	color = saturate(color + kGroundLight + (ndl - saturate(-kGroundSun.z)) * kSlopeLight);

	float2 pw = fwidth(p);
	if (showFog)
	{
		// What the active team knows, blended between plot centres: black where it has not
		// been, dimmed where it does not see now.
		float2 w = smoothstep(0, 1, f);
		float2 v = lerp(lerp(known[3], known[2], w.x), lerp(known[0], known[1], w.x), w.y);
		color *= v.x * lerp(wasVisible, 1, v.y);
	}
	return float4(color * distanceFog(i.drawn), 1);
#endif
}

// The culture borders as their own layer, as the original's (CultureBorderShader.fx): not lit,
// darkened by the fog of war. In two passes (showBorders): 1, the ground above the water's level,
// right after the terrain, so that what stands on it blends over the border as over the ground
// (the original: the soft dirt under resources and improvements tinted, the rocks on it not);
// 2, at the water's level where the ground is under it, after the water, over it at full
// strength (the water does not dim them).
PSIn VSBorder(VSIn i)
{
	PSIn o;
	// (a little above the ground and towards the eye, so that it is never behind it nor behind the
	// pieces laid on it, drawn before it: rivers 0.8, roads 0.6, a farm's crops from 0.5 up, a plot
	// 180 world units; the model shader moves those 6 towards the eye. What is drawn after it
	// covers it whatever its depth: it writes none.)
	float3 pos = float3(i.pos.xy, max(i.pos.z, waterZ) + 0.012 * plotSize);
	o.drawn = globeBend(pos + worldOffset);
	float3 toEye = eyePos - o.drawn;
	o.pos = mul(float4(dot(toEye, toEye) > 100 ? o.drawn + normalize(toEye) * 8 : o.drawn, 1), viewProj);
	o.world = pos;
	o.nrm = i.nrm;
	o.under = i.pos.z < waterZ ? 1 : 0;
	return o;
}

float4 PSBorder(PSIn i) : SV_Target
{
	// (each pass its part: they meet where the ground crosses the water's level)
	clip(showBorders == 2 ? i.under - 0.5 : 0.5 - i.under);
	float2 p = i.world.xy / plotSize;
#ifdef OC4_HEX_MAP
	// (the plots' sides as they are marked off: hexSides)
	float4 b = hexBorder(hexSides(p));
#else
	float4 b = cultureBorder(p);
#endif
	clip(b.a - 1.0 / 255);
	if (showFog)
		b.rgb *= fogAt(p);
	return float4(b.rgb * distanceFog(i.drawn), b.a);
}
)hlsl";

		struct TerrainVertex
		{
			Vec3 position;
			Vec3 normal;
		};

		struct TerrainConstants
		{
			int32_t mapW, mapH, wrapX, wrapY;
			float plotSize;
			uint32_t terrainCount, showGrid, showBorders;
			float offset[3];
			float waterZ;
			uint32_t showFog, pad[3];
			float playerColors[kMaxPlayers][4];
			float gridLines[kGridTerrains][4];
		};

		// The water plane, as the original's Water.fx draws it: over the ground (the sea floor is
		// the coast and ocean terrains' own tiles), one texture (CIV4WaterPlaneInfos: Water.dds)
		// twice, scrolling, half and half; their alphas multiplied are added as sparkles; the whole
		// laid over the floor at the plane's material alpha, faded in from the shore. Unlit: no
		// reflections, no sun glint. Darkened by the fog of war as the ground is.
		constexpr char kWaterHlsl[] = R"hlsl(
cbuffer Water : register(b1, UNIFORMS)
{
	float4 waterUv1;   // u = dot(world.xy, xy), v = dot(world.xy, zw), world units
	float4 waterUv2;
	float4 waterScroll; // texture offsets: xy the first, zw the second
	float3 waterOffset; // the copy of the map drawn (wrapping)
	float waterAlpha;   // the plane's material alpha
	int2 waterMapSize;
	int waterWrapX;
	int waterWrapY;
	float waterPlotSize;
	uint waterShowFog;
	float waterShore;   // world units: how deep the ground is where the water's shore is
	float waterShoreWidth; // world units of depth over which it fades in there
};

static const float kWaterRedOffset = 14.0 / 255;

Texture2D waterTex : register(t0, space2);   // the water plane's base texture
Texture2D waterPlots : register(t1, space2); // as the terrain's plots: their brightness in the fog of war in blue
SamplerState waterSampler : register(s0, space2);

struct WaterIn
{
	float3 pos : TEXCOORD0;   // world, at the water's level
	float depth : TEXCOORD1;  // of the land/water levels under it, world units
	float bed : TEXCOORD2;    // how far a river's bed is carved below those levels there, world units
};

struct WaterOut
{
	float4 pos : SV_Position;
	float2 uv1 : TEXCOORD0;
	float2 uv2 : TEXCOORD1;
	float2 plot : TEXCOORD2;
	float depth : TEXCOORD3;
	float bed : TEXCOORD4;
	float3 drawn : TEXCOORD5; // (the distance fog's)
};

WaterOut VSWater(WaterIn i)
{
	WaterOut o;
	o.drawn = globeBend(i.pos + waterOffset);
	o.pos = mul(float4(o.drawn, 1), viewProj);
	o.uv1 = float2(dot(i.pos.xy, waterUv1.xy), dot(i.pos.xy, waterUv1.zw)) + waterScroll.xy;
	o.uv2 = float2(dot(i.pos.xy, waterUv2.xy), dot(i.pos.xy, waterUv2.zw)) + waterScroll.zw;
	o.plot = i.pos.xy / waterPlotSize;
	o.depth = i.depth;
	o.bed = i.bed;
	return o;
}

int2 waterWrap(int2 p)
{
	float2 size = float2(waterMapSize);
	int2 w = p - int2(size * floor((float2(p) + 0.5) / size));
	p.x = waterWrapX ? w.x : clamp(p.x, 0, waterMapSize.x - 1);
	p.y = waterWrapY ? w.y : clamp(p.y, 0, waterMapSize.y - 1);
	return p;
}

// (as the terrain's fogKnown)
float2 waterKnown(int2 p)
{
	float shade = waterPlots.Load(int3(waterWrap(p), 0)).b;
	return float2(saturate(shade / max(wasVisible, 0.0001)), saturate((shade - wasVisible) / max(1 - wasVisible, 0.0001)));
}

// Smooth noise in [0, 1], `scale` cells a plot, without a seam where the map wraps.
float waterNoise(float2 p, float scale)
{
	float2 q = p * scale;
	float2 c = floor(q), f = q - c;
	f = f * f * (3 - 2 * f);
	float2 period = float2(waterMapSize) * scale;
	float v[4];
	[unroll] for (int k = 0; k < 4; ++k)
	{
		float2 at = c + float2(k & 1, k >> 1);
		if (waterWrapX)
			at.x -= period.x * floor(at.x / period.x);
		if (waterWrapY)
			at.y -= period.y * floor(at.y / period.y);
		uint h = uint(at.x) * 0x9E3779B1u ^ uint(at.y) * 0x85EBCA77u;
		h ^= h >> 15;
		h *= 0x2C1B3C6Du;
		h ^= h >> 12;
		v[k] = float(h & 0xFFFF) / 65535.0;
	}
	return lerp(lerp(v[0], v[1], f.x), lerp(v[2], v[3], f.x), f.y);
}

float4 PSWater(WaterOut i) : SV_Target
{
	// The shore: where the ground is that deep, a little in or out along it (the original's coast
	// fade is a ragged edge), the water ending over a short way.
	float wobble = 0.65 * waterNoise(i.plot, 1.5) + 0.35 * waterNoise(i.plot, 4) - 0.5;
	// (in a river's mouth the sea comes in gradually, over the river's own water)
	float mouth = saturate(i.bed / (0.25 * waterShore)) * waterShore;
	float coast = saturate((i.depth - waterShore * (1 + 0.2 * wobble) + mouth) / (waterShoreWidth + mouth));
	clip(coast - 1.0 / 255);
	float4 a = waterTex.Sample(waterSampler, i.uv1);
	float4 b = waterTex.Sample(waterSampler, i.uv2);
	// (less red than Water.dds gives: measured in the original over open sea, coast and lakes, the
	// water 14/255 less red at its 0.5 alpha, its sparkles as white as here; cause not found)
	float3 color = lerp(a.rgb, b.rgb, 0.5) - float3(kWaterRedOffset, 0, 0) + a.a * b.a * coast;
#ifdef OC4_HEX_MAP
	if (waterShowFog)
	{
		// (hexagons: between the three plot centres round the point)
		const HexNear n = hexNear(i.plot);
		const float3 s = hexSmooth(n.w);
		const float2 k = s.x * waterKnown(n.plot[0]) + s.y * waterKnown(n.plot[1]) + s.z * waterKnown(n.plot[2]);
		color *= k.x * lerp(wasVisible, 1, k.y);
	}
#else
	if (waterShowFog)
	{
		// (as the terrain: blended between plot centres, black where never seen, dimmed where not seen now)
		float2 c = i.plot - 0.5;
		int2 cell = int2(floor(c));
		float2 w = smoothstep(0, 1, c - cell);
		float2 k = lerp(lerp(waterKnown(cell), waterKnown(cell + int2(1, 0)), w.x),
			lerp(waterKnown(cell + int2(0, 1)), waterKnown(cell + int2(1, 1)), w.x), w.y);
		color *= k.x * lerp(wasVisible, 1, k.y);
	}
#endif
	// (D3D fogs a pixel before blending it: the water darkens over a floor darkened as much)
	return float4(saturate(color) * distanceFog(i.drawn), waterAlpha * coast);
}
)hlsl";

		struct WaterVertex
		{
			Vec3 position;
			float depth, bed;
		};

		struct WaterConstants
		{
			float uv1[4], uv2[4], scroll[4];
			float offset[3];
			float alpha;
			int32_t mapW, mapH, wrapX, wrapY;
			float plotSize;
			uint32_t showFog;
			float shore, shoreWidth;
		};

		uint32_t mix(uint32_t h)
		{
			h ^= h >> 16;
			h *= 0x7FEB352Du;
			h ^= h >> 15;
			h *= 0x846CA68Bu;
			h ^= h >> 16;
			return h;
		}
		uint32_t hash(int x, int y, int salt) { return mix(uint32_t(x) * 0x9E3779B1u ^ mix(uint32_t(y) + 0x632BE5ABu * uint32_t(salt))); }
		float unitFloat(uint32_t h) { return float(h >> 8) / 16777216.0f; }

		float smoother(float t)
		{
			t = std::clamp(t, 0.0f, 1.0f);
			return t * t * t * (t * (t * 6 - 15) + 10);
		}
		float bump(float t)
		{
			if (t >= 1)
				return 0;
			const float u = 1 - t * t;
			return u * u;
		}

		Affine placement(Vec3 position, float yaw, float scale) { return { toMat33(axisAngle({ 0, 0, 1 }, yaw)), position, scale }; }

		// DirectionTypes bits turned clockwise by a multiple of 45 degrees.
		int turned(int connections, int degrees)
		{
			const int steps = ((degrees / 45) % 8 + 8) % 8;
			int out = 0;
			for (int d = 0; d < 8; ++d)
				if (connections & (1 << d))
					out |= 1 << ((d + steps) % 8);
			return out;
		}
		Affine translation(Vec3 t) { return { Mat33{}, t, 1 }; }

		std::string folderOf(const std::string& key) { return key.substr(0, key.rfind('/') + 1); }

		struct Frustum
		{
			std::array<std::array<float, 4>, 6> planes{};

			explicit Frustum(const float* m) // row-major, p_clip = M p
			{
				const auto row = [&](int r) { return std::array<float, 4>{ m[r * 4], m[r * 4 + 1], m[r * 4 + 2], m[r * 4 + 3] }; };
				const auto r0 = row(0), r1 = row(1), r2 = row(2), r3 = row(3);
				for (int i = 0; i < 4; ++i)
				{
					planes[0][i] = r3[i] + r0[i];
					planes[1][i] = r3[i] - r0[i];
					planes[2][i] = r3[i] + r1[i];
					planes[3][i] = r3[i] - r1[i];
					planes[4][i] = r2[i];
					planes[5][i] = r3[i] - r2[i];
				}
			}

			bool all = false; // (the globe view: the flat map's places tell nothing)

			bool sphere(Vec3 c, float r) const
			{
				if (all)
					return true;
				for (const auto& p : planes)
					if (p[0] * c.x + p[1] * c.y + p[2] * c.z + p[3] < -r * std::sqrt(p[0] * p[0] + p[1] * p[1] + p[2] * p[2]))
						return false;
				return true;
			}
		};
	}

	struct LoadedModel
	{
		bool ok = false;
		scene::Model model;
		std::shared_ptr<GpuImage> flagDecal; // runtime colours; outlives the GPU model's texture references
		std::unique_ptr<GpuModel> gpu;
		std::optional<anim::Sequence> idle, run; // event codes 1000, 1010
		std::string kfmKey;                              // the KFM they are from
		std::map<uint32_t, anim::Sequence> debugClips; // the Unit Debug Menu's: by event code, once asked for
		// A flag's medallions (Medallions.kfm): medallion n (1..7) in state s (0 off, 1 can move,
		// 2 cannot move, 3 "fortify": white, 4 has moved but can go on) at event code 10 n + s.
		std::map<uint32_t, anim::Sequence> medallions;
		// A resource's look by its state (event codes 1, 2, 3: CvPlot::getVisibleBonusState):
		// not improved, improved, improved and worked; each shows its own nodes.
		std::optional<anim::Sequence> states[3];
		// Fortifying, then fortified: melee (1020, 1021) and ranged (1030, 1031), as the
		// animation categories ANIMCAT_*_FORTIFY and *_FORTIFIED of the first set.
		std::optional<anim::Sequence> fortify[2], fortified[2];
		// Fighting, by animation set (a, b, c; event code + 1000 a set) and kind (melee, ranged):
		// a strike (ANIMCAT_*_STRIKE 22, 32), a death (*_DIE 24, 33) and its fading (25, 34).
		std::optional<anim::Sequence> strike[3][2], die[3][2], dieFade[3][2];
		// Hurt in a round it survives (ANIMCAT_MELEE_HURT 23, by set; the ranged have none of
		// their own); healing (ANIMCAT_HEAL 4).
		std::optional<anim::Sequence> hurt[3][2], heal;
		// Giving itself up (ANIMCAT_SURRENDER: event code 1002, a worker's or a settler's), and a
		// unit's fading out (its XFadeOut, code 1: the material's alpha to 0).
		std::optional<anim::Sequence> surrender, fadeOut;
		std::optional<anim::Sequence> antiAir; // event code 1042: a SAM's anti-air strike (its missile)
		// Working, by work (irrigate, build, mine, chop, shovel, railroad: categories 50 + 3 a
		// work): its beginning, the work, a pause in it; founding a city (ANIMCAT_FOUND 40).
		std::optional<anim::Sequence> work[6][3], found;
		// Damaged (ANIMCAT_DAMAGE_0..3: event codes 500, 510, 520, 530, + 1000 a damage state
		// from 1): layers over the pose, each a part's (the hull's damage texture revealed, its
		// smoke shown, a tank's turret bent), by state.
		std::vector<anim::Sequence> damage[4];
		std::optional<anim::Sequence> embedded;  // the file's own controllers (flowing water, wheels)
		bool embeddedMoves = false;              // ... which move or hide nodes, not only materials
		std::vector<Affine> bindLocals, bindWorld;
		std::vector<uint8_t> bindVisible;
		// Its nodes laid on the terrain (scene::DrawItem::contour), if any: 1 for a flat patch,
		// 2 for a thing standing on it ("ContourGeometryUseZ").
		std::vector<uint8_t> contourNodes;
		// The node the pieces hang below; per node the piece it belongs to (itself above).
		int spread = -1;
		// Its nodes' attachables ("ATTACH:<node>:<type>"), and those loaded.
		std::vector<std::pair<int, std::string>> attachTags;
		struct Attachment
		{
			LoadedModel* model = nullptr;
			int node = -1;
			float scale = 1;
		};
		std::vector<Attachment> attachments;
		bool attachResolved = false;
		// Where the model clears trees (bind pose, model space): centre and radius.
		// Where the model clears trees: a sphere by its node (the model's states move the nodes).
		struct TreeCut
		{
			int node = -1;
			Vec3 local;         // the sphere's middle in the node's space
			float radius = 0;   // in the model's units
			bool hidden = false; // a sphere the model hides: a resource's still clears
			bool shapeless = false; // a "TreeCut" node without a sphere
		};
		std::vector<TreeCut> treeCuts;
		// A river piece's water ("ContourGeometry RiverBase": a grid over the plot textured with
		// its bed and water): its triangles (model space, bind pose) with their texture
		// coordinates, and where that texture is water. The trees standing in it go.
		struct Water
		{
			std::vector<Vec3> corners; // three a triangle: x, y and (in z) nothing
			std::vector<std::array<float, 2>> uvs;
			std::shared_ptr<const std::vector<uint8_t>> alpha; // 2: water, 1: its bed, 0: neither
			uint32_t width = 0, height = 0;
			std::string texture; // (its key)
			size_t item = 0; // (the model's draw item it is)
		};
		std::optional<Water> water;
		std::vector<int> top;
		Bounds bounds;
		float sunk = 0; // the lowest point of its ground under its own water sheet (0 or below)

		// The pieces with their own bounds, for house sets ("1x1_01", "2x1_03", ...).
		struct Part
		{
			int node = -1;
			Bounds bounds;
			std::vector<uint8_t> visible;
		};
		std::vector<Part> parts;
	};

	// Where the bar's parts are, in its model's units (x to the right, y up): CityBar.nif's shapes
	// and text markers by their names. Read from the file, as a mod may bring its own (BUG's is a
	// third wider, so that long names fit); these are the game's, for a file that lacks a part.
	// (outside Impl: a nested struct's default values are not there yet for std::optional, with libstdc++)
	struct CityBarLayout
	{
		struct Box
		{
			float x0, y0, x1, y1; // (left, top, right, bottom)
		};
		Box glow{ -86.68f, 24.76f, 100.28f, -54.63f }, background{ -52.935f, 0, 75.065f, -32 }, outline{ -52.935f, 0, 75.065f, -32 },
			population{ -85, 16, -21, -48 }, symbol{ 57.885f, 0.502f, 90.627f, -32.24f };
		Vec3 name{ 18.266f, 0.411f, 0 }, production{ 18.266f, -15.589f, 0 }, icons{ -0.112f, 17.902f, 0 }, size{ -52.935f, -0.958f, 0 };
		// (The growth and production bars' ends. The file has only an empty node for them,
		// ProgressBars: from 47.1 units left of it to 73.1 right, times its stretch, as measured on
		// pictures of the original with food and production at 10 to 99 per cent, plain and BUG's.
		// BUG's node stands 165 units further left, and the original's bars do not.)
		float bar0 = -44.7f, bar1 = 75.5f;
	};

	struct MapView::Impl
	{
		Impl(Renderer& r, const AssetResolver& a) : renderer(r), assets(a), flagArt(a) { createPipeline(); }
		~Impl()
		{
			for (const auto& [samples, g] : groundPipelines)
				for (SDL_GPUGraphicsPipeline* p : { g.terrain, g.water, g.border })
					SDL_ReleaseGPUGraphicsPipeline(renderer.device(), p);
			SDL_ReleaseGPUShader(renderer.device(), terrainVS);
			SDL_ReleaseGPUShader(renderer.device(), terrainPS);
			for (SDL_GPUShader* s : { hexTerrainPS, hexBorderPS, hexWaterPS })
				if (s)
					SDL_ReleaseGPUShader(renderer.device(), s);
			SDL_ReleaseGPUSampler(renderer.device(), sampler);
			SDL_ReleaseGPUSampler(renderer.device(), detailWrap);
			SDL_ReleaseGPUShader(renderer.device(), waterVS);
			SDL_ReleaseGPUShader(renderer.device(), waterPS);
			SDL_ReleaseGPUSampler(renderer.device(), waterSampler);
			SDL_ReleaseGPUShader(renderer.device(), borderVS);
			SDL_ReleaseGPUShader(renderer.device(), borderPS);
		}

		struct Instance
		{
			LoadedModel* model = nullptr;
			Affine place;
			std::vector<Affine> world;    // static instances: the final transforms
			std::vector<uint8_t> visible; // empty: the model's own
			std::vector<scene::Material> materials; // empty: the model's own (a forest piece's trees cut)
			Vec3 center;
			float radius = 0;
			Vec3 team = kDefaultTeamColor;
			bool animated = false;
			float phase = 0;
			// A unit's figure: placed every frame, as it grows with the camera's distance.
			bool figure = false;
			bool mech = false; // ... of a mechanized unit
			Vec3 anchor, offset;
			float yaw = 0, scale = 1;
			float turn = 0;        // a figure's turn from the unit's facing, where its formation stands (radians)
			bool spread = false;   // its offset grows with the figures (the grid; a formation's spots do not)
			bool onGround = false; // heights over the terrain (roads)
			bool route = false;    // a road or railroad piece: trees beside it go (cutTrees)
			bool clearsPatch = false; // an improvement's whole model: the trees over its ground patch go (cutTrees)
			bool bonus = false;    // a resource's model: its hidden clearing spheres count too (cutTrees)
			bool laid = false;     // a piece laid on the terrain (rivers, roads, a farm's crops): drawn before the culture borders
			int plot = -1;         // the plot it belongs to (fog of war)
			int hexFeature = -1; // (hexagons: a square of trees of this feature: its trees stay only where the ground is the feature's)
			uint64_t unit = 0;     // a unit's figure: owner and id
			const anim::Sequence* sequence = nullptr; // animated: what it plays (none: its idle)
			bool resting = false, ranged = false; // fortified (and so on); its art's fortify is the ranged one
			// In a battle (into map.battles): its side, its place in the formation (the last
			// ones die first), and (the attacker) the step it takes towards the defender.
			int battle = -1;
			bool attacking = false;
			int figureIndex = 0;
			int role = 0; // 0 a figure of the formation, 1 its great general, 2 its siege tower
			Vec3 step;
			float battleYaw = std::numeric_limits<float>::quiet_NaN(); // turned to as it steps (ships)
			Vec3 soundAt; // where its sounds come from (plot units)
			int work = -1;       // at work: UnitView::work
			int damage = 0;      // its damage state: 0 none, 1..4 the model's damage layers
			bool air = false;    // a plane (UnitView::air)
			float idleHeight = 0; // how high it idles over the ground (UnitView::idleHeight)
			int actionX = -1, actionY = -1;
			int action = -1;     // acting (UnitView::action): since when (this view's clock), how long
			float actionStart = 0, actionLength = 0;
			float foundAt = -1;  // founding a city: since when (this view's clock)
			LoadedModel* shadow = nullptr; // a figure's blob shadow, under this node
			int shadowNode = -1;
			float shadowScale = 1;
		};

		Renderer& renderer;
		const AssetResolver& assets;
		ButtonArt flagArt;
		std::unordered_map<std::string, std::vector<std::string>> routeVariants; // routeFiles: by the XML's file
		MapSnapshot map;
		bool hasMap = false;
		uint64_t artGeneration = ~0ull;
		uint64_t artReloads = 0; // (reloadArt: the pictures made of the map are drawn again)
		float time = 0;
		// The particles of the instances drawn (their emitters at work): by instance, kept while
		// it is drawn.
		struct Effect
		{
			Particles particles;
			float last = 0;
			uint32_t drawn = 0;
		};
		std::unordered_map<uint64_t, Effect> effects;
		// The effects set off (triggerEffect): until their time is up, then their particles' end.
		struct Burst
		{
			LoadedModel* model = nullptr;
			Affine place;
			float start = 0, until = 0, last = 0;
			Particles particles;
			// A projectile (an arrow, a rock, a bomb, a missile): it flies from `from` to `to` for
			// `flight` seconds (its run clip, if any), then plays its explosion (event code 1022),
			// whose text keys set off its effects and sounds.
			bool projectile = false;
			Vec3 from, to;
			float flight = 0, scale = 1, keysLast = -1;
			// (how much faster than its own time it plays: its effect's fUpdateRate)
			float rate = 1;
			// (gone at this time, its particles too: its own time's end, or that of the death clip
			// that set it off)
			float cut = -1;
		};
		std::vector<Burst> bursts;
		std::vector<std::function<void()>> pendingBursts; // (set off before the map came)
		std::unordered_map<uint64_t, uint32_t> effectsThisFrame;
		uint32_t effectFrame = 0;
		std::vector<std::string> problems;
		std::unordered_set<std::string> reported;

		// Terrain
		int gridW = 0, gridH = 0; // vertices per row and column
		std::vector<float> heights;
		std::vector<uint8_t> shape;     // per plot: water | hills << 1 | peak << 2
		std::vector<int32_t> featureKey; // per plot: feature and variety
		std::vector<uint64_t> decorKey;  // per plot: improvement, bonus, route
		std::shared_ptr<GpuBuffer> vb, ib;
		uint32_t indexCount = 0;
		// The water plane: over the tiles with water at a corner, at the water's level.
		std::shared_ptr<GpuBuffer> waterVb, waterIb;
		uint32_t waterIndexCount = 0;
		std::shared_ptr<GpuImage> waterTex;
		SDL_GPUShader* waterVS = nullptr;
		SDL_GPUShader* waterPS = nullptr;
		SDL_GPUSampler* waterSampler = nullptr;
		std::shared_ptr<GpuImage> plotTex, cellTex, atlasTex, groundTex, decalTex, detailTex, borderTex;
		// The culture borders: the original's tiles (borderArtTex, a slice each: no river, at sea,
		// then the river pieces' BorderFiles, by riverBorderSlice), the river piece at each plot
		// corner (cornerRiver: index into map.rivers and its turn in degrees; -1 none), and the
		// owners and water the corners' tiles (borderTex) were last worked out for.
		std::shared_ptr<GpuImage> borderArtTex;
		std::vector<int> riverBorderSlice;
		std::vector<std::pair<int16_t, int16_t>> cornerRiver;
		bool cornerRiverChanged = true;
		std::vector<int16_t> borderOwners;
		std::vector<uint8_t> borderWater;
		std::vector<uint32_t> terrainColors; // BGRA: the average of each terrain's plain tile
		std::vector<std::array<float, 4>> gridLines; // by terrain: grey, amount, width in plots (gridLines in the shader)
		std::vector<uint8_t> minimapPixels;
		uint64_t minimapVersion = 0;
		std::vector<uint16_t> featureDecal; // by FeatureTypes: 1-based slice of decalTex, 0 none
		SDL_GPUShader* terrainVS = nullptr;
		SDL_GPUShader* terrainPS = nullptr;
		SDL_GPUShader* hexTerrainPS = nullptr, *hexBorderPS = nullptr, *hexWaterPS = nullptr; // (the Hex Map mod's)
		SDL_GPUShader* borderVS = nullptr;
		SDL_GPUShader* borderPS = nullptr;
		SDL_GPUSampler* sampler = nullptr;
		SDL_GPUSampler* detailWrap = nullptr;

		// Models
		std::unordered_map<std::string, std::unique_ptr<LoadedModel>> models;
		struct WaterAlpha
		{
			std::shared_ptr<const std::vector<uint8_t>> alpha;
			uint32_t width = 0, height = 0;
		};
		std::unordered_map<std::string, WaterAlpha> waterAlpha; // by texture
		std::map<std::string, std::shared_ptr<const nif::File>> kfCache;
		std::vector<Instance> features, decor, cities, units;
		std::vector<std::pair<Vec3, float>> layoutCuts; // laid-out pieces' clearings: where, radius (world units)
		// Each city's pieces by its plot, kept while what it shows stays the same (cleared with the terrain or the art).
		struct CityLayout
		{
			std::string key;
			std::vector<Instance> pieces;
		};
		std::unordered_map<int, CityLayout> cityLayouts;

		// Units walking through the plots of their accepted move order.
		struct Motion
		{
			Vec3 from, to;
			float start = 0, duration = 0;
			float spread = 0; // the last figure arrives that much later (the original's run one by one)
			float orderStart = 0, orderSeconds = 0; // the whole order's walk this leg is part of
		};
		std::unordered_map<uint64_t, std::deque<Motion>> motions;
		std::unordered_map<uint64_t, Vec3> unitPositions; // the plot where each unit was last shown
		std::unordered_map<uint64_t, UnitView> walkers; // units walking into a stack (MapSnapshot::walkers), till they are there
		// Where each unit's figure was drawn last (round its middle), for clicks on them.
		struct FigureHit
		{
			Vec3 center;
			float radius = 0;
			int plot = -1;
		};
		std::vector<FigureHit> figureHits;
		bool ringsDrawn = false; // the selection rings are the game's (not the overlay's own)
		// The city bars' production symbols: a button cut round by the bar's mask, by its art.
		std::map<std::string, ButtonArt::Icon> cityBarSymbols;
		// Where the city bars were drawn last (in the overlay's units) and their cities' plots, in drawing order.
		struct CityBarPlace
		{
			float x0, y0, x1, y1;
			int x, y;
		};
		std::vector<CityBarPlace> cityBars;
		std::optional<CityBarLayout> cityBarLayoutRead;
		const CityBarLayout& cityBarLayout()
		{
			if (cityBarLayoutRead)
				return *cityBarLayoutRead;
			CityBarLayout& out = cityBarLayoutRead.emplace();
			try
			{
				const auto loc = assets.locate(makeAssetKey("Art/Interface/CityBar/CityBar.nif"));
				if (!loc)
					return out;
				const scene::Model bar = scene::buildModel(nif::parseFile(assets.read(*loc)));
				for (const auto& [name, box] : { std::pair{ "billboard_glow", &out.glow }, std::pair{ "BaseBarBackground", &out.background },
						 std::pair{ "BaseBarOutline", &out.outline }, std::pair{ "CityPopulation", &out.population }, std::pair{ "ProductionSymbol", &out.symbol } })
					for (const scene::DrawItem& item : bar.items)
						if (item.nodeName == name)
							*box = { item.bindBounds.min.x, item.bindBounds.max.y, item.bindBounds.max.x, item.bindBounds.min.y };
				const std::vector<Affine> world = bar.worldTransforms(bar.bindLocals());
				for (const auto& [name, at] : { std::pair{ "CityTextMarker", &out.name }, std::pair{ "ProductionTextMarker", &out.production },
						 std::pair{ "IconTextMarkerTop", &out.icons }, std::pair{ "CitySizeTextMarker", &out.size } })
					if (const int node = bar.findNode(name); node >= 0)
						*at = world[size_t(node)].point({ 0, 0, 0 });
				if (const int node = bar.findNode("ProgressBars"); node >= 0)
				{
					const float stretch = (world[size_t(node)].point({ 1, 0, 0 }) - world[size_t(node)].point({ 0, 0, 0 })).x;
					out.bar0 = 2.361f - 47.1f * stretch;
					out.bar1 = 2.361f + 73.1f * stretch;
				}
			}
			catch (const std::exception&)
			{
			}
			return out;
		}

		// The ring the game puts under the selected units (Art/Units/Selection Effect): its
		// circle turning (the default clip) and its dots over it as the head unit can move
		// (no dots, red, yellow, green: UnitView::moves + 1).
		static constexpr Vec3 kEnemyGlow{ 0.74f, 0.28f, 0.16f }; // (the ring's colour under an enemy: the original's red)
		struct SelectionRing
		{
			bool tried = false, ok = false;
			std::shared_ptr<const nif::File> file;
			scene::Model model;
			std::unique_ptr<GpuModel> gpu;
			anim::Player player;
			std::optional<size_t> dots[4];
			int shown = -3;
		} ring;

		void loadRing()
		{
			ring.tried = true;
			const std::string folder = "art/units/selection effect/";
			try
			{
				const auto loc = assets.locate(folder + "selection_ground.nif");
				if (!loc)
					throw std::runtime_error("not found");
				ring.file = std::make_shared<const nif::File>(nif::parseFile(assets.read(*loc)));
				ring.model = scene::buildModel(*ring.file);
				// (drawn where it is drawn, before the units, as its alpha property's "no sorter" has
				// it: it tests no depth, and the figures standing on it cover it, as in the original)
				// It tests depth and writes it where it shows (alpha test), a little above the
				// ground: the rivers' and roads' pieces, laid lower and drawn with the blended things
				// after it, cannot cover it then, as in the original, and what stands in front of it
				// (a hut, blended too) still covers it.
				for (auto& item : ring.model.items)
				{
					item.material.blendUnsorted = true;
					item.material.zTest = true;
					item.material.zWrite = true;
					item.material.alphaTest = true;
					item.material.alphaFunc = scene::Compare::Greater;
					item.material.alphaRef = 8;
				}
				ring.gpu = renderer.upload(ring.model, assets, *loc);
				std::vector<anim::Clip> clips;
				std::optional<nif::KfmFile> kfm;
				if (const auto k = assets.locate(folder + "selection_ground.kfm"))
				{
					kfm = nif::parseKfm(assets.read(*k));
					for (const auto& a : kfm->animations)
						if (const auto kf = assets.locate(folder + a.kfFile))
							if (anim::Sequence seq = anim::Sequence::bind(std::make_shared<const nif::File>(nif::parseFile(assets.read(*kf))), a.sequenceIndex,
									ring.model);
								seq.channelCount() > 0)
								clips.push_back({ toLowerAscii(a.kfFile), a.eventCode, std::move(seq) });
				}
				std::optional<size_t> turning;
				static const char* const kDots[4] = { "nodots", "allred", "allyelo", "allgreen" };
				for (size_t i = 0; i < clips.size(); ++i)
				{
					if (clips[i].label.find("default") != std::string::npos)
						turning = i;
					for (int d = 0; d < 4; ++d)
						if (clips[i].label.find(kDots[d]) != std::string::npos)
							ring.dots[d] = i;
				}
				ring.player = anim::Player(std::move(clips), std::move(kfm));
				if (turning)
					ring.player.play(*turning, false);
				ring.ok = ring.gpu != nullptr;
			}
			catch (const std::exception& e)
			{
				problem(folder + "selection_ground.nif: " + e.what());
			}
		}

		// Under each selected stack the game's ring (false: its art is missing).
		// A selected unit's bubble, as the original draws it when the unit is down under the
		// interface's action buttons (seen in Wine: testgames/shots/wine-batch3/s1-galley-low,
		// s6-settler-low; from 2.95 plots below the camera's look-at on land, 2.85 at sea,
		// wine-batch4/cut-*): the plot picker's art (CIV4ArtDefines_Interface: PickerBase, a white
		// disc with a black rim; the button cut by PickerIconMask64, PickerBorderBevel64 over
		// it; all three 80 points across, so the button shows 64 across in a thin white rim;
		// PickerArrow turned to point down, its tip 20 points under the disc), over the unit,
		// the tip at its flag's foot. Its size does not change with the zoom.
		struct PickerArt
		{
			bool tried = false;
			const ButtonArt::Icon *base = nullptr, *bevel = nullptr, *mask = nullptr;
			ButtonArt::Icon arrow; // PickerArrow, turned to point down
			std::unordered_map<uint64_t, ButtonArt::Icon> masked; // by the button's key
		} picker;

		void drawUnitBubble(Overlay& overlay, float tipX, float tipY, const std::string& button)
		{
			if (!picker.tried)
			{
				picker.tried = true;
				picker.base = flagArt.icon("Art/Interface/PlotPicker/PickerBase.dds");
				picker.bevel = flagArt.icon("Art/Interface/PlotPicker/PickerBorderBevel64.tga");
				picker.mask = flagArt.icon("Art/Interface/PlotPicker/PickerIconMask64.tga");
				// (it points right: a quarter turn clockwise)
				if (const ButtonArt::Icon* a = flagArt.icon("Art/Interface/PlotPicker/PickerArrow.dds"))
				{
					picker.arrow = *a;
					picker.arrow.key = a->key ^ 0x4172726f77446f77ull;
					picker.arrow.width = a->height;
					picker.arrow.height = a->width;
					for (uint32_t y = 0; y < picker.arrow.height; ++y)
						for (uint32_t x = 0; x < picker.arrow.width; ++x)
							std::copy_n(&a->bgra[(size_t(a->height - 1 - x) * a->width + y) * 4], 4, &picker.arrow.bgra[(size_t(y) * picker.arrow.width + x) * 4]);
				}
			}
			const ButtonArt::Icon* icon = flagArt.icon(button);
			if (!picker.base || !icon)
				return;
			constexpr float kDisc = 80, kIcon = 80, kTip = 20, kArrow = 32;
			const float cx = std::round(tipX), cy = std::round(tipY - kTip - kDisc / 2);
			if (picker.arrow.width)
				overlay.image(picker.arrow.key, picker.arrow.bgra, picker.arrow.width, picker.arrow.height, 1, cx - kArrow / 2, tipY - kArrow, cx + kArrow / 2,
					tipY);
			overlay.image(picker.base->key, picker.base->bgra, picker.base->width, picker.base->height, 1, cx - kDisc / 2, cy - kDisc / 2, cx + kDisc / 2,
				cy + kDisc / 2);
			// (the button through the mask's alpha, made once a button)
			auto [it, added] = picker.masked.try_emplace(icon->key);
			ButtonArt::Icon& cut = it->second;
			if (added)
			{
				cut = *icon;
				cut.key = icon->key ^ 0x5069636b65724d61ull;
				if (picker.mask)
					for (uint32_t y = 0; y < cut.height; ++y)
						for (uint32_t x = 0; x < cut.width; ++x)
						{
							const uint32_t mx = x * picker.mask->width / cut.width, my = y * picker.mask->height / cut.height;
							const float a = float(picker.mask->bgra[(size_t(my) * picker.mask->width + mx) * 4 + 3]) / 255;
							uint8_t* px = &cut.bgra[(size_t(y) * cut.width + x) * 4];
							for (int c = 0; c < 4; ++c) // (premultiplied: every channel)
								px[c] = uint8_t(float(px[c]) * a + 0.5f);
						}
			}
			overlay.image(cut.key, cut.bgra, cut.width, cut.height, 1, cx - kIcon / 2, cy - kIcon / 2, cx + kIcon / 2, cy + kIcon / 2);
			if (picker.bevel)
				overlay.image(picker.bevel->key, picker.bevel->bgra, picker.bevel->width, picker.bevel->height, 1, cx - kIcon / 2, cy - kIcon / 2,
					cx + kIcon / 2, cy + kIcon / 2);
		}

		bool drawRings()
		{
			if (!ring.tried)
				loadRing();
			if (!ring.ok)
				return false;
			for (const UnitView& u : map.units)
			{
				// (none under a stack while it fights, as in the original; and under an enemy in the active
				// team's land, red and without dots: the enemy glow)
				if ((!u.selected && !u.enemy) || u.battle >= 0)
					continue;
				const bool glow = !u.selected;
				// (its dots: how the head unit can move)
				if (const int d = glow ? 0 : std::clamp(u.moves + 1, 0, 3); d != ring.shown && ring.dots[d])
				{
					ring.shown = d;
					ring.player.setLayers({ *ring.dots[d] });
				}
				Vec3 at = centre(u.x, u.y);
				// (none while its units walk there: the original's comes once they are in)
				const uint64_t key = uint64_t(uint32_t(u.owner)) << 32 | uint32_t(u.id);
				if (activeMotion(key))
					continue;
				at.x += wrapOffset(at.x);
				const anim::Pose pose = ring.player.evaluate(ring.model);
				const auto local = ring.model.worldTransforms(pose.locals);
				// (a little narrower than a plot: its circle is 154 across)
				const Affine place = placement({ at.x, at.y, 1.5f }, 0, S() / 154.0f * 0.95f);
				std::vector<Affine> world(local.size());
				for (size_t k = 0; k < local.size(); ++k)
					world[k] = place * local[k];
				std::vector<scene::Material> materials;
				for (const auto& item : ring.model.items)
				{
					materials.push_back(anim::animatedMaterial(item, pose));
					if (glow)
						for (nif::Color3* c : { &materials.back().diffuse, &materials.back().emissive, &materials.back().ambient })
							c->r *= kEnemyGlow.x, c->g *= kEnemyGlow.y, c->b *= kEnemyGlow.z;
				}
				renderer.draw(*ring.gpu, world, ring.model.visibility(pose.hidden), materials, kDefaultTeamColor, true);
			}
			return true;
		}

		// The plots the game colours in the circle style (PLOT_STYLE_CIRCLE: a worker's or a
		// settler's recommended plots, a rally point): as the original's, the circle cell of
		// Art/Terrain/PlotTextures/plottexture.dds (128 texels a plot; its ring 4 texels wide, 2 in
		// from the plot's edges) laid on the ground in the plot's colour, under what stands on it:
		// tested against the scene's depth and not writing it, so a figure on the plot hides it.
		std::vector<MapView::GroundCircle> groundCircles;
		scene::Model circleModel;
		std::unique_ptr<GpuModel> circleGpu;
		bool circleTried = false;

		void drawGroundCircles(const Frustum& frustum)
		{
			if (groundCircles.empty())
				return;
			if (!circleTried)
			{
				circleTried = true;
				circleModel.nodes.push_back({ "PlotCircle" });
				scene::DrawItem quad;
				quad.node = 0;
				// (the plot, on the terrain's own grid and triangles (kSub a side), so that it lies
				// exactly on the ground between its points too; the cell's picture across it)
				constexpr int n = kSub;
				constexpr float u0 = 640.0f / 1024, v0 = 256.0f / 512, du = 128.0f / 1024, dv = 128.0f / 512;
				for (int j = 0; j <= n; ++j)
					for (int i = 0; i <= n; ++i)
					{
						const float a = float(i) / n, b = float(j) / n;
						quad.vertices.push_back({ { a, b, 0 }, { 0, 0, 1 }, { u0 + a * du, v0 + (1 - b) * dv } });
					}
				for (int j = 0; j < n; ++j)
					for (int i = 0; i < n; ++i)
					{
						const uint32_t k = uint32_t(j * (n + 1) + i);
						quad.indices.insert(quad.indices.end(), { k, k + 1, k + n + 2, k, k + n + 2, k + n + 1 });
					}
				scene::Material& mat = quad.material;
				mat.baseTexture = "art/terrain/plottextures/plottexture.dds";
				mat.baseClamp = scene::TexClamp::ClampClamp;
				mat.lightingMode = 0;
				mat.alphaBlend = true;
				// Drawn where it is drawn, after what stands on the plot and before the units, testing
				// no depth: the original draws it over a city's buildings (seen in Wine, the city
				// screen of a riverside Roma) and a farm's crops, and the units standing on it cover it.
				// (its depth where it shows: the blended pieces laid lower on the ground, rivers and
				// roads, drawn after it cannot cover it)
				mat.blendUnsorted = true;
				mat.zTest = false;
				mat.zWrite = true;
				mat.alphaTest = true;
				mat.alphaFunc = scene::Compare::Greater;
				mat.alphaRef = 8;
				mat.cull = scene::Cull::None;
				circleModel.items.push_back(std::move(quad));
				circleGpu = renderer.upload(circleModel, assets, AssetLocation{});
				if (!circleGpu)
					problem("art/terrain/plottextures/plottexture.dds: the plot circle");
			}
			if (!circleGpu)
				return;
			// (the cities' and improvements' blended pieces first, which would otherwise come at
			// the frame's end, over the circles: a city's paving hid its own plot's circle and the
			// parts of its neighbours' circles it reaches into)
			renderer.drawBlendedNow();
			std::vector<scene::Material> material(1, circleModel.items[0].material);
			const uint8_t visible[] = { 1 };
			for (const auto& c : groundCircles)
			{
				if (c.x < 0 || c.y < 0 || c.x >= map.width || c.y >= map.height)
					continue;
				Vec3 middle = centre(c.x, c.y);
				middle.z = ground(middle.x, middle.y);
				const float dx = wrapOffset(middle.x);
				if (!frustum.sphere(middle + Vec3{ dx, 0, 0 }, S()))
					continue;
				// (above the pieces laid on the ground, rivers at 0.8 and roads at 0.6: the original
				// draws the circle over their water and banks)
				// (the cell's picture a plot square round the plot's centre: a hexagon's ring touches its six sides)
				const Vec3 at = hex() ? Vec3{ middle.x - S() / 2 + dx, middle.y - S() / 2, 1.5f } : Vec3{ float(c.x) * S() + dx, float(c.y) * S(), 1.5f };
				material[0].emissive = { c.color.r, c.color.g, c.color.b };
				material[0].alpha = std::clamp(c.alpha, 0.0f, 1.0f);
				const Affine world[] = { placement(at, 0, S()) };
				renderer.draw(*circleGpu, world, visible, material, kDefaultTeamColor, true);
			}
		}
		std::unordered_map<uint64_t, float> restingSince; // when each resting unit began to fortify
		std::unordered_map<uint64_t, float> battleStarts; // by BattleView::serial
		std::unordered_map<uint64_t, std::pair<int, float>> workSince; // each working unit's work, since when
		// A fighting figure's clip and where in it the last frame was: its text keys' sounds
		// sound as the clip passes them.
		std::unordered_map<uint64_t, std::pair<const anim::Sequence*, float>> clipTimes;
		std::function<void(const std::string&, float, float)> onSound;

		void problem(const std::string& what)
		{
			if (reported.insert(what).second)
				problems.push_back(what);
		}

		float S() const { return map.plotSize; }
		// Where the plots lie: squares, or the Hex Map mod's hexagons (PlotGrid.h). Everything
		// that places or finds a plot goes through these.
		PlotGrid grid() const { return { map.width, map.height, map.wrapX, map.hex, map.plotSize }; }
		bool hex() const { return map.hex; }
		float worldW() const { return grid().worldW(); }
		float worldH() const { return grid().worldH(); }
		Vec3 centre(int x, int y) const
		{
			const PlotGrid::Point c = grid().centre(x, y);
			return { c.x, c.y, 0 };
		}
		// From one plot's centre to another's, the short way round a wrapping map.
		Vec3 between(int x0, int y0, int x1, int y1) const
		{
			Vec3 d = centre(x1, y1) - centre(x0, y0);
			if (map.wrapX && std::abs(d.x) > worldW() / 2)
				d.x -= std::copysign(worldW(), d.x);
			return d;
		}
		// (plot units: x + 0.5, y + 0.5 a plot's centre)
		Vec3 point(float px, float py) const
		{
			const PlotGrid::Point c = grid().point(px, py);
			return { c.x, c.y, 0 };
		}

		void createPipeline()
		{
			const std::string source = std::string(kFrameConstantsHlsl) + kTerrainHlsl;
			terrainVS = renderer.compile(source, "terrain.hlsl", "VSTerrain", SDL_GPU_SHADERSTAGE_VERTEX, 0, 0, 2);
			terrainPS = renderer.compile(source, "terrain.hlsl", "PSTerrain", SDL_GPU_SHADERSTAGE_FRAGMENT, 7, 0, 2);
			// (the Hex Map mod's: the same sources with OC4_HEX_MAP defined)
			const std::string hexSource = "#define OC4_HEX_MAP 1\n" + source, hexWaterSource = "#define OC4_HEX_MAP 1\n" + std::string(kFrameConstantsHlsl) + kWaterHlsl;
			hexTerrainPS = renderer.compile(hexSource, "terrain-hex.hlsl", "PSTerrain", SDL_GPU_SHADERSTAGE_FRAGMENT, 7, 0, 2);
			hexBorderPS = renderer.compile(hexSource, "terrain-hex.hlsl", "PSBorder", SDL_GPU_SHADERSTAGE_FRAGMENT, 7, 0, 2);
			hexWaterPS = renderer.compile(hexWaterSource, "water-hex.hlsl", "PSWater", SDL_GPU_SHADERSTAGE_FRAGMENT, 2, 0, 2);
			const std::string waterSource = std::string(kFrameConstantsHlsl) + kWaterHlsl;
			waterVS = renderer.compile(waterSource, "water.hlsl", "VSWater", SDL_GPU_SHADERSTAGE_VERTEX, 0, 0, 2);
			waterPS = renderer.compile(waterSource, "water.hlsl", "PSWater", SDL_GPU_SHADERSTAGE_FRAGMENT, 2, 0, 2);
			borderVS = renderer.compile(source, "terrain.hlsl", "VSBorder", SDL_GPU_SHADERSTAGE_VERTEX, 0, 0, 2);
			borderPS = renderer.compile(source, "terrain.hlsl", "PSBorder", SDL_GPU_SHADERSTAGE_FRAGMENT, 7, 0, 2);
			groundPipelinesFor(1);
			makeTerrainSamplers();
		}

		// The ground's pipelines (the terrain, the water, the culture borders) for a pass of so many
		// samples (anti-aliasing), made when first needed.
		struct GroundPipelines
		{
			SDL_GPUGraphicsPipeline* terrain = nullptr;
			SDL_GPUGraphicsPipeline* water = nullptr;
			SDL_GPUGraphicsPipeline* border = nullptr;
		};
		std::map<uint32_t, GroundPipelines> groundPipelines;
		const GroundPipelines& groundPipelinesFor(uint32_t samples)
		{
			// (the Hex Map mod's shaders: their own set, the samples' key with a bit for them)
			const bool hexPipelines = map.hex;
			const uint32_t made_ = samples;
			samples |= hexPipelines ? 0x100u : 0u;
			if (const auto it = groundPipelines.find(samples); it != groundPipelines.end())
				return it->second;
			const uint32_t key = std::exchange(samples, made_);
			SDL_GPUDevice* dev = renderer.device();
			GroundPipelines made;
			SDL_GPUGraphicsPipelineCreateInfo ci{};
			ci.vertex_shader = terrainVS;
			ci.fragment_shader = hexPipelines ? hexTerrainPS : terrainPS;
			const SDL_GPUVertexBufferDescription vbd{ 0, sizeof(TerrainVertex), SDL_GPU_VERTEXINPUTRATE_VERTEX, 0 };
			const SDL_GPUVertexAttribute attributes[] = { { 0, 0, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT3, offsetof(TerrainVertex, position) },
				{ 1, 0, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT3, offsetof(TerrainVertex, normal) } };
			ci.vertex_input_state = { &vbd, 1, attributes, 2 };
			ci.primitive_type = SDL_GPU_PRIMITIVETYPE_TRIANGLELIST;
			ci.rasterizer_state.fill_mode = SDL_GPU_FILLMODE_FILL;
			ci.rasterizer_state.cull_mode = SDL_GPU_CULLMODE_BACK;
			ci.rasterizer_state.front_face = SDL_GPU_FRONTFACE_COUNTER_CLOCKWISE;
			ci.rasterizer_state.enable_depth_clip = true;
			ci.depth_stencil_state.enable_depth_test = ci.depth_stencil_state.enable_depth_write = true;
			ci.depth_stencil_state.compare_op = SDL_GPU_COMPAREOP_LESS_OR_EQUAL;
			SDL_GPUColorTargetDescription target{};
			target.format = renderer.colorFormat();
			ci.target_info.color_target_descriptions = &target;
			ci.target_info.num_color_targets = 1;
			ci.target_info.depth_stencil_format = renderer.depthFormat();
			ci.target_info.has_depth_stencil_target = true;
			ci.multisample_state.sample_count = Renderer::sampleCount(samples);
			if (!(made.terrain = SDL_CreateGPUGraphicsPipeline(dev, &ci)))
				throw std::runtime_error(std::string("terrain pipeline: ") + SDL_GetError());

			// The water: blended over the ground at its alpha, not writing depth. (Water.fx writes it,
			// but OpenCiv4's river beds dip below the water's level at the coast: the rivers' deltas
			// would end in a hard edge where the sea starts instead of running out into it.) Drawn
			// after the rivers' water (Renderer::drawGroundBlended), so a delta's water out at sea is
			// seen through the sea's.
			ci.vertex_shader = waterVS;
			ci.fragment_shader = hexPipelines ? hexWaterPS : waterPS;
			const SDL_GPUVertexBufferDescription wvbd{ 0, sizeof(WaterVertex), SDL_GPU_VERTEXINPUTRATE_VERTEX, 0 };
			const SDL_GPUVertexAttribute wattributes[] = { { 0, 0, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT3, offsetof(WaterVertex, position) },
				{ 1, 0, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT, offsetof(WaterVertex, depth) },
				{ 2, 0, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT, offsetof(WaterVertex, bed) } };
			ci.vertex_input_state = { &wvbd, 1, wattributes, 3 };
			target.blend_state.enable_blend = true;
			target.blend_state.src_color_blendfactor = SDL_GPU_BLENDFACTOR_SRC_ALPHA;
			target.blend_state.dst_color_blendfactor = SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_ALPHA;
			target.blend_state.color_blend_op = SDL_GPU_BLENDOP_ADD;
			target.blend_state.src_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ZERO;
			target.blend_state.dst_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ONE;
			target.blend_state.alpha_blend_op = SDL_GPU_BLENDOP_ADD;
			ci.depth_stencil_state.enable_depth_write = false;
			if (!(made.water = SDL_CreateGPUGraphicsPipeline(dev, &ci)))
				throw std::runtime_error(std::string("water pipeline: ") + SDL_GetError());

			// The culture borders: the ground's mesh again, after the water, blended over what is
			// drawn (as the water: not writing depth).
			ci.vertex_shader = borderVS;
			ci.fragment_shader = hexPipelines ? hexBorderPS : borderPS;
			ci.vertex_input_state = { &vbd, 1, attributes, 2 };
			if (!(made.border = SDL_CreateGPUGraphicsPipeline(dev, &ci)))
				throw std::runtime_error(std::string("border pipeline: ") + SDL_GetError());
			return groundPipelines[key] = made;
		}

		// The ground's samplers, again when the renderer's lowest level changes (low resolution textures).
		uint32_t terrainSamplerGeneration = ~0u;
		void makeTerrainSamplers()
		{
			SDL_GPUDevice* dev = renderer.device();
			for (SDL_GPUSampler* s : { sampler, detailWrap, waterSampler })
				if (s)
					SDL_ReleaseGPUSampler(dev, s);
			SDL_GPUSamplerCreateInfo sd{};
			sd.min_filter = sd.mag_filter = SDL_GPU_FILTER_LINEAR;
			sd.mipmap_mode = SDL_GPU_SAMPLERMIPMAPMODE_LINEAR;
			sd.address_mode_u = sd.address_mode_v = sd.address_mode_w = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE;
			// Trilinear, without anisotropy, as every sampler in the game's shaders is
			// (Terrain_SplatTile.fx: TerrainBase, TerrainDetail "MagFilter = Linear; MipFilter =
			// Linear; MinFilter = Linear"; Water.fx alike). With anisotropy the ground seen at a
			// slant was about 1.7 times as sharp as the original's on Windows.
			sd.min_lod = renderer.minLod(); // (low resolution textures: from the half size level)
			sd.max_lod = 1000;
			sampler = SDL_CreateGPUSampler(dev, &sd);
			sd.address_mode_u = sd.address_mode_v = SDL_GPU_SAMPLERADDRESSMODE_REPEAT;
			detailWrap = SDL_CreateGPUSampler(dev, &sd);
			waterSampler = SDL_CreateGPUSampler(dev, &sd);
			if (!sampler || !detailWrap || !waterSampler)
				throw std::runtime_error(std::string("terrain samplers: ") + SDL_GetError());
			terrainSamplerGeneration = renderer.samplerGeneration();
		}

		// ------------------------------------------------------------ art

		// The original draws the grid by swapping each terrain's blend atlas for its grid texture:
		// the same tiles with a line painted through their middles, which is where the plot edges
		// run. Measured from the two (grey, amount, width in plots), so the shader draws that line:
		// the ground under it towards black or white (BtS: land half way to black, 1/128 of a plot
		// wide; coast half way and ocean 30% to white, 2/128 wide).
		std::array<float, 4> measureGridLine(const std::vector<uint8_t>& blend, uint32_t width, uint32_t height, const std::string& path)
		{
			try
			{
				const auto loc = assets.locate(makeAssetKey(path));
				if (!loc)
					throw std::runtime_error("not found");
				const gfx::Image image = gfx::loadDds(assets.read(*loc));
				if (image.width != width || image.height != height)
					throw std::runtime_error("not the size of the terrain's blend texture");
				const std::vector<uint8_t> grid = gfx::decodeBgra(image);
				// The tile columns that differ (summed over the whole texture), then the line's
				// colour against the ground's in them.
				const uint32_t tileSize = width / 4;
				if (tileSize == 0)
					return kDefaultGridLine;
				std::vector<double> diff(tileSize);
				for (uint32_t y = 0; y < height; ++y)
					for (uint32_t x = 0; x < width; ++x)
					{
						const size_t i = (size_t(y) * width + x) * 4;
						for (int c = 0; c < 3; ++c)
							diff[x % tileSize] += std::abs(int(grid[i + c]) - int(blend[i + c]));
					}
				const double perTexel = 3.0 * height * 4;
				double under = 0, line = 0;
				int columns = 0;
				for (uint32_t col = 0; col < tileSize; ++col)
				{
					if (diff[col] / perTexel < 8) // (DXT noise is ~1)
						continue;
					++columns;
					for (uint32_t y = 0; y < height; ++y)
						for (uint32_t x = col; x < width; x += tileSize)
						{
							const size_t i = (size_t(y) * width + x) * 4;
							for (int c = 0; c < 3; ++c)
								under += blend[i + c], line += grid[i + c];
						}
				}
				if (columns == 0 || under <= 0)
					return { 0, 0, 0, 0 }; // no line: the grid texture is the blend texture
				const float n = float(columns) * height * 4 * 3;
				const float u = float(under) / n / 255, l = float(line) / n / 255;
				const float grey = l < u ? 0.0f : 1.0f;
				const float amount = std::clamp(grey == 0 ? 1 - l / u : (l - u) / std::max(1 - u, 1e-3f), 0.0f, 1.0f);
				return { grey, amount, float(columns) / float(tileSize), 0 };
			}
			catch (const std::exception& e)
			{
				problem(std::format("terrain grid texture {}: {}", path, e.what()));
				return kDefaultGridLine;
			}
		}

		// Every terrain's blend atlas as 32 tiles of kTile pixels in one texture array, so that
		// tiles filter and mip without bleeding into each other.
		void buildAtlas()
		{
			const size_t count = map.terrains.size();
			atlasTex.reset();
			if (count == 0)
				return;
			std::vector<std::vector<uint8_t>> levels(count * kSlots * kTileMips);
			gridLines.assign(count, kDefaultGridLine);
			for (size_t t = 0; t < count; ++t)
			{
				std::vector<uint8_t> pixels;
				uint32_t width = 0, height = 0;
				const std::string& path = map.terrains[t].blend;
				try
				{
					const auto loc = assets.locate(makeAssetKey(path));
					if (!loc)
						throw std::runtime_error("not found");
					const gfx::Image image = gfx::loadDds(assets.read(*loc));
					pixels = gfx::decodeBgra(image);
					width = image.width;
					height = image.height;
				}
				catch (const std::exception& e)
				{
					if (!path.empty())
						problem(std::format("terrain texture {}: {}", path, e.what()));
				}
				if (!pixels.empty() && !map.terrains[t].grid.empty())
					gridLines[t] = measureGridLine(pixels, width, height, map.terrains[t].grid);
				const uint32_t tileSize = width / 4;
				const uint32_t tiles = tileSize ? 4 * (height / tileSize) : 0;
				for (uint32_t s = 0; s < kSlots; ++s)
				{
					std::vector<uint8_t> tile(kTile * kTile * 4, 128);
					if (tiles > 0)
					{
						const uint32_t src = s < tiles ? s : tiles - 1;
						const uint32_t ox = (src % 4) * tileSize, oy = (src / 4) * tileSize;
						// Box filter down (or nearest up) to kTile.
						const uint32_t step = std::max(1u, tileSize / kTile);
						for (uint32_t y = 0; y < kTile; ++y)
							for (uint32_t x = 0; x < kTile; ++x)
							{
								uint32_t sum[4]{};
								const uint32_t sx = ox + x * tileSize / kTile, sy = oy + y * tileSize / kTile;
								for (uint32_t j = 0; j < step; ++j)
									for (uint32_t i = 0; i < step; ++i)
									{
										const uint8_t* p = &pixels[(size_t(sy + j) * width + sx + i) * 4];
										for (int c = 0; c < 4; ++c)
											sum[c] += p[c];
									}
								for (int c = 0; c < 4; ++c)
									tile[(size_t(y) * kTile + x) * 4 + c] = uint8_t(sum[c] / (step * step));
							}
					}
					else
						for (size_t i = 3; i < tile.size(); i += 4)
							tile[i] = 255;
					const size_t base = (t * kSlots + s) * kTileMips;
					levels[base] = std::move(tile);
					for (uint32_t mip = 1, size = kTile / 2; mip < kTileMips; ++mip, size /= 2)
					{
						const auto& up = levels[base + mip - 1];
						std::vector<uint8_t> down(size_t(size) * size * 4);
						for (uint32_t y = 0; y < size; ++y)
							for (uint32_t x = 0; x < size; ++x)
								for (int c = 0; c < 4; ++c)
								{
									const size_t u = size * 2;
									const uint32_t v = up[((y * 2) * u + x * 2) * 4 + c] + up[((y * 2) * u + x * 2 + 1) * 4 + c] +
										up[((y * 2 + 1) * u + x * 2) * 4 + c] + up[((y * 2 + 1) * u + x * 2 + 1) * 4 + c];
									down[(size_t(y) * size + x) * 4 + c] = uint8_t((v + 2) / 4);
								}
						levels[base + mip] = std::move(down);
					}
				}
			}
			terrainColors.assign(count, 0xFF808080);
			for (size_t t = 0; t < count; ++t)
			{
				const auto& plain = map.terrains[t].slots[15];
				const size_t slot = plain.empty() ? 0 : size_t(std::clamp(plain.front().first - 1, 0, int(kSlots) - 1));
				const auto& px = levels[(t * kSlots + slot) * kTileMips + kTileMips - 1];
				std::memcpy(&terrainColors[t], px.data(), 4);
			}
			const std::vector<std::span<const uint8_t>> subresources(levels.begin(), levels.end());
			atlasTex = renderer.createTexture(kTile, kTile, uint32_t(count * kSlots), kTileMips, TextureFormat::BGRA8, subresources, true);
			buildDetails();

		}

		// The terrains' detail textures, one array slice of 256 pixels each (grey without one).
		// The water plane's texture (CIV4WaterPlaneInfos), with its mips: far away the sparkles in
		// its alpha average out, as the original's do.
		void buildWaterArt()
		{
			waterTex.reset();
			const auto loc = map.water.texture.empty() ? std::nullopt : assets.locate(makeAssetKey(map.water.texture));
			if (!loc)
			{
				if (!map.water.texture.empty())
					problem(std::format("{}: not found", map.water.texture));
				return;
			}
			try
			{
				const gfx::Image image = gfx::loadDds(assets.read(*loc));
				uint32_t w = image.width, h = image.height;
				std::vector<std::vector<uint8_t>> levels{ gfx::decodeBgra(image) };
				while (w > 1 || h > 1)
				{
					const uint32_t nw = std::max(w / 2, 1u), nh = std::max(h / 2, 1u);
					const auto& up = levels.back();
					std::vector<uint8_t> down(size_t(nw) * nh * 4);
					for (uint32_t y = 0; y < nh; ++y)
						for (uint32_t x = 0; x < nw; ++x)
							for (int c = 0; c < 4; ++c)
							{
								const uint32_t x0 = std::min(x * 2, w - 1), x1 = std::min(x * 2 + 1, w - 1);
								const uint32_t y0 = std::min(y * 2, h - 1), y1 = std::min(y * 2 + 1, h - 1);
								down[(size_t(y) * nw + x) * 4 + c] = uint8_t((up[(size_t(y0) * w + x0) * 4 + c] + up[(size_t(y0) * w + x1) * 4 + c] +
									up[(size_t(y1) * w + x0) * 4 + c] + up[(size_t(y1) * w + x1) * 4 + c] + 2) / 4);
							}
					levels.push_back(std::move(down));
					w = nw;
					h = nh;
				}
				const std::vector<std::span<const uint8_t>> subresources(levels.begin(), levels.end());
				waterTex = renderer.createTexture(image.width, image.height, 1, uint32_t(levels.size()), TextureFormat::BGRA8, subresources);
			}
			catch (const std::exception& e)
			{
				problem(std::format("{}: {}", map.water.texture, e.what()));
			}
		}

		// The side of a square that holds the pictures whole (up to 1024 pixels; 256 when there are none).
		static uint32_t sideOf(const std::vector<std::optional<gfx::Image>>& images)
		{
			uint32_t side = 0;
			for (const auto& image : images)
				if (image)
					side = std::max({ side, image->width, image->height });
			return side ? std::min(std::bit_ceil(side), 1024u) : 256;
		}

		// A picture as a square of `side` pixels: its own level of that size, or the next larger one's pixels.
		static std::vector<uint8_t> squareOf(const gfx::Image& image, uint32_t side)
		{
			size_t mip = 0;
			while (mip + 1 < image.mips.size() && image.mips[mip + 1].width >= side && image.mips[mip + 1].height >= side)
				++mip;
			const uint32_t w = image.mips[mip].width, h = image.mips[mip].height;
			auto pixels = gfx::decodeBgra(image, mip);
			if (w == side && h == side)
				return pixels;
			std::vector<uint8_t> out(size_t(side) * side * 4);
			for (uint32_t y = 0; y < side; ++y)
				for (uint32_t x = 0; x < side; ++x)
					std::memcpy(&out[(size_t(y) * side + x) * 4], &pixels[(size_t(y * h / side) * w + x * w / side) * 4], 4);
			return out;
		}

		// The next smaller level of a square picture: each pixel the mean of four.
		static std::vector<uint8_t> halfOf(const std::vector<uint8_t>& up, uint32_t side)
		{
			const size_t u = side, size = side / 2;
			std::vector<uint8_t> down(size * size * 4);
			for (size_t y = 0; y < size; ++y)
				for (size_t x = 0; x < size; ++x)
					for (size_t c = 0; c < 4; ++c)
						down[(y * size + x) * 4 + c] = uint8_t((up[((y * 2) * u + x * 2) * 4 + c] + up[((y * 2) * u + x * 2 + 1) * 4 + c] +
							up[((y * 2 + 1) * u + x * 2) * 4 + c] + up[((y * 2 + 1) * u + x * 2 + 1) * 4 + c] + 2) / 4);
			return down;
		}

		// The terrains' detail textures, whole and with their files' own smaller levels (the game's are 512
		// pixels: every second pixel of them made the ground up close about a seventh too rough).
		void buildDetails()
		{
			detailTex.reset();
			std::vector<std::optional<gfx::Image>> images;
			for (const TerrainArt& art : map.terrains)
			{
				images.emplace_back();
				try
				{
					if (const auto loc = art.detail.empty() ? std::nullopt : assets.locate(makeAssetKey(art.detail)))
						images.back() = gfx::loadDds(assets.read(*loc));
				}
				catch (const std::exception& e)
				{
					problem(std::format("{}: {}", art.detail, e.what()));
				}
			}
			if (images.empty())
				return;
			const uint32_t side = sideOf(images), mips = uint32_t(std::bit_width(side));
			std::vector<std::vector<uint8_t>> levels;
			for (const auto& image : images)
				for (uint32_t mip = 0; mip < mips; ++mip)
				{
					const uint32_t size = side >> mip;
					const auto own = [&] { return std::ranges::any_of(image->mips, [&](const gfx::ImageMip& m) { return m.width == size && m.height == size; }); };
					if (!image)
						levels.emplace_back(size_t(size) * size * 4, uint8_t(128));
					else if (mip == 0 || own())
						levels.push_back(squareOf(*image, size));
					else
						levels.push_back(halfOf(levels.back(), size * 2));
				}
			const std::vector<std::span<const uint8_t>> subresources(levels.begin(), levels.end());
			detailTex = renderer.createTexture(side, side, uint32_t(images.size()), mips, TextureFormat::BGRA8, subresources, true);
		}

		// Features whose art is a texture (flood plains) are painted on the ground: one array
		// slice of 256 pixels per texture.
		void buildDecals()
		{
			decalTex.reset();
			featureDecal.assign(map.features.size(), 0);
			std::vector<std::string> textures;
			for (size_t f = 0; f < map.features.size(); ++f)
				for (const auto& variety : map.features[f].varieties)
					for (const auto& piece : variety)
						for (const auto& [file, rotation] : piece.models)
							if (toLowerAscii(file).ends_with(".dds") && !featureDecal[f])
							{
								const auto it = std::ranges::find(textures, makeAssetKey(file));
								featureDecal[f] = uint16_t((it - textures.begin()) + 1);
								if (it == textures.end())
									textures.push_back(makeAssetKey(file));
							}
			std::vector<std::optional<gfx::Image>> images;
			for (const auto& key : textures)
			{
				images.emplace_back();
				try
				{
					const auto loc = assets.locate(key);
					if (!loc)
						throw std::runtime_error("not found");
					images.back() = gfx::loadDds(assets.read(*loc));
				}
				catch (const std::exception& e)
				{
					problem(std::format("{}: {}", key, e.what()));
				}
			}
			const uint32_t side = sideOf(images), mips = uint32_t(std::bit_width(side));
			std::vector<std::vector<uint8_t>> levels;
			for (const auto& image : images)
			{
				std::vector<uint8_t> top(size_t(side) * side * 4, 0);
				if (image)
				{
					top = squareOf(*image, side);
					// The colour is drawn without the alpha (that only rags the edge): where a mod's
					// texture is black under its clear parts (AND's flood plains), its mean colour.
					uint64_t sum[3] = {}, opaque = 0;
					for (size_t i = 0; i < top.size(); i += 4)
						if (top[i + 3] >= 200)
						{
							for (int c = 0; c < 3; ++c)
								sum[c] += top[i + c];
							++opaque;
						}
					if (opaque)
						for (size_t i = 0; i < top.size(); i += 4)
							for (int c = 0; c < 3; ++c)
								top[i + c] = uint8_t((top[i + c] * top[i + 3] + sum[c] / opaque * (255 - top[i + 3])) / 255);
				}
				levels.push_back(std::move(top));
				for (uint32_t size = side; size > 1; size /= 2)
					levels.push_back(halfOf(levels.back(), size));
			}
			// (two slices at least: the shader samples an array, and one slice would make a plain texture)
			const size_t slices = std::max<size_t>(textures.size(), 2);
			while (levels.size() < slices * mips)
				levels.emplace_back(size_t(side >> (levels.size() % mips)) * (side >> (levels.size() % mips)) * 4, 0);
			const std::vector<std::span<const uint8_t>> subresources(levels.begin(), levels.end());
			decalTex = renderer.createTexture(side, side, uint32_t(slices), mips, TextureFormat::BGRA8, subresources, true);
		}

		void findWater(const nif::File& file, LoadedModel& lm, const AssetLocation& loc)
		{
			std::string name;
			for (size_t b = 0; b < file.blocks.size() && name.empty(); ++b)
				if (const auto* geom = file.get<nif::NiGeometry>(nif::Ref(b)))
					for (const nif::Ref e : geom->extraData)
						if (const auto* text = file.get<nif::NiStringExtraData>(e); text && toLowerAscii(text->value).contains("riverbase"))
							name = geom->name;
			const auto item = std::ranges::find_if(lm.model.items, [&](const scene::DrawItem& i) { return !name.empty() && i.nodeName == name; });
			if (item == lm.model.items.end() || item->material.baseTexture.empty())
				return;
			const auto texture = assets.locateTexture(loc, item->material.baseTexture);
			if (!texture)
				return;
			LoadedModel::Water w;
			if (!setWaterAlpha(w, *texture))
				return;
			w.item = size_t(item - lm.model.items.begin());
			const scene::Model& m = lm.model;
			const auto world = m.worldTransforms(m.bindLocals());
			const Affine& at = item->node >= 0 && size_t(item->node) < world.size() ? world[size_t(item->node)] : Affine{};
			for (const uint32_t i : item->indices)
			{
				const scene::Vertex& v = item->vertices[i];
				w.corners.push_back(at.point(v.position));
				w.uvs.push_back({ v.uv.x, v.uv.y });
			}
			lm.water = std::move(w);
		}

		// Where a river's texture is water.
		bool setWaterAlpha(LoadedModel::Water& w, const AssetLocation& texture)
		{
			auto& cached = waterAlpha[texture.key];
			if (!cached.alpha)
				try
				{
					const gfx::Image image = gfx::loadTexture(assets.read(texture));
					const auto pixels = gfx::decodeBgra(image);
					auto alpha = std::make_shared<std::vector<uint8_t>>(size_t(image.width) * image.height);
					// (water: blue where it is drawn; the rest of what it draws is the river's bed of
					// sand, which a sandy ground shows to the edge of the grid)
					for (size_t i = 0; i < alpha->size(); ++i)
						(*alpha)[i] = pixels[i * 4 + 3] < 128 ? 0 : int(pixels[i * 4]) > int(pixels[i * 4 + 2]) + 16 ? 2 : 1;
					cached = { alpha, image.width, image.height };
				}
				catch (const std::exception& e)
				{
					problem(std::format("{}: {}", texture.key, e.what()));
					return false;
				}
			w.texture = texture.key;
			w.alpha = cached.alpha;
			w.width = cached.width;
			w.height = cached.height;
			return true;
		}

		LoadedModel* model(const std::string& nif, const std::string& kfm, const ButtonArt::Icon* flag = nullptr, bool medallions = false, bool draped = false)
		{
			if (nif.empty())
				return nullptr;
			const std::string key = makeAssetKey(nif);
			auto& slot = models[key + '|' + makeAssetKey(kfm) + (flag ? '|' + std::to_string(flag->key) : "") + (medallions ? "|m" : "") + (draped ? "|d" : "")];
			if (slot)
				return slot->ok ? slot.get() : nullptr;
			slot = std::make_unique<LoadedModel>();
			LoadedModel& lm = *slot;
			try
			{
				const auto loc = assets.locate(key);
				if (!loc)
					throw std::runtime_error("not found");
				const auto file = std::make_shared<nif::File>(nif::parseFile(assets.read(*loc)));
				lm.model = scene::buildModel(*file);
				// (laid on the terrain, which has a height every 1/16 plot, 11 units: a point about as
				// often)
				if (draped)
					for (auto& item : lm.model.items)
						scene::subdivide(item, S() / kSub, 4);
				// (the engine's user properties: "ATTACH:<node>:<type>" lines, the effects on nodes)
				for (const auto& block : file->blocks)
					if (const auto* extra = dynamic_cast<const nif::NiStringExtraData*>(block.get()))
						for (size_t at = extra->value.find("ATTACH:"); at != std::string::npos; at = extra->value.find("ATTACH:", at + 7))
						{
							const size_t colon = extra->value.find(':', at + 7);
							if (colon == std::string::npos)
								break;
							size_t end = extra->value.find_first_of("\r\n \t", colon + 1);
							if (end == std::string::npos)
								end = extra->value.size();
							const std::string node = toLowerAscii(extra->value.substr(at + 7, colon - at - 7));
							const std::string type = extra->value.substr(colon + 1, end - colon - 1);
							for (size_t n = 0; n < lm.model.nodes.size(); ++n)
								if (toLowerAscii(lm.model.nodes[n].name) == node)
								{
									lm.attachTags.push_back({ int(n), type });
									break;
								}
						}
				if (anim::Sequence own = anim::Sequence::embedded(file, lm.model); own.channelCount() > 0)
				{
					lm.embeddedMoves = own.transformChannels() + own.visibilityChannels() > 0;
					lm.embedded = std::move(own);
				}
				// "TreeCut" spheres (resources, improvements, rivers) only tell the engine where
				// to clear trees: hidden, and remembered for buildFeatures.
				for (auto& node : lm.model.nodes)
				{
					const std::string name = toLowerAscii(node.name);
					if (name.starts_with("treecut") || name.starts_with("cuttree"))
						node.hidden = true;
				}
				findWater(*file, lm, *loc);
				if (flag)
				{
					lm.flagDecal = renderer.createMipmapped(flag->width, flag->height, flag->bgra);
				}
				lm.gpu = renderer.upload(lm.model, assets, *loc, lm.flagDecal.get());
				for (const auto& missing : lm.gpu->stats().missing)
					problem(std::format("{}: texture {}", nif, missing));
				lm.bindLocals = lm.model.bindLocals();
				lm.bindWorld = lm.model.worldTransforms(lm.bindLocals);
				lm.bindVisible = lm.model.visibility(lm.model.bindHidden());
				for (const auto& item : lm.model.items)
					if (item.contour && item.node >= 0)
					{
						lm.contourNodes.resize(lm.model.nodes.size(), 0);
						lm.contourNodes[size_t(item.node)] = item.contourUseZ ? 2 : 1;
					}
				lm.bounds = lm.model.bounds;
				// How far the model's ground dips under its own water (Oasis.nif: "land" is a bowl
				// 1.9 below the model's zero under "water", a blended "no sorter" sheet): the lowest
				// point of another blended mesh under such a sheet.
				for (const auto& sheet : lm.model.items)
				{
					if (!sheet.material.alphaBlend || !sheet.material.alphaNoSorter || sheet.node < 0 || sheet.vertices.empty())
						continue;
					Bounds over;
					for (const auto& v : sheet.vertices)
						over.add(lm.bindWorld[size_t(sheet.node)].point(v.position));
					for (const auto& item : lm.model.items)
						if (&item != &sheet && item.material.alphaBlend && item.node >= 0)
							for (const auto& v : item.vertices)
								if (const Vec3 p = lm.bindWorld[size_t(item.node)].point(v.position);
									p.x >= over.min.x && p.x <= over.max.x && p.y >= over.min.y && p.y <= over.max.y && p.z < over.min.z)
									lm.sunk = std::min(lm.sunk, p.z);
				}
				for (size_t i = 0; i < lm.model.nodes.size(); ++i)
				{
					const std::string name = toLowerAscii(lm.model.nodes[i].name);
					if (!name.starts_with("treecut") && !name.starts_with("cuttree"))
						continue;
					// (the shape itself marked "CutTree": below)
					if (std::ranges::any_of(lm.model.cutShapes, [&](const auto& s) { return s.node == int(i); }))
						continue;
					Bounds b;
					bool hiddenSphere = false;
					for (const auto& item : lm.model.items)
						for (int n = item.node; n >= 0; n = lm.model.nodes[size_t(n)].parent)
							if (n == int(i))
							{
								// (its own flag: the "TreeCut" node above it was hidden here, to keep it undrawn)
								hiddenSphere = lm.model.nodes[size_t(item.node)].hidden;
								for (const auto& v : item.vertices)
									b.add(lm.bindWorld[size_t(item.node)].point(v.position));
								break;
							}
					lm.treeCuts.push_back({ int(i), {}, b.empty() ? 10.0f : std::max(b.max.x - b.min.x, b.max.y - b.min.y) / 2, hiddenSphere, b.empty() });
				}
				// (a shape marked "CutTree" is not drawn and has no item: its own sphere. The deer's,
				// elephant's, fur's and the plantation's are such, 53 to 77 units; they counted as 10)
				for (const auto& s : lm.model.cutShapes)
					if (s.node >= 0 && size_t(s.node) < lm.bindWorld.size())
						lm.treeCuts.push_back({ s.node, s.center, s.radius * lm.bindWorld[size_t(s.node)].scale, s.hidden, false });
				// The model's pieces (trees, houses) hang below the first node with more than one
				// child: wrappers above it ("Scene Root" in another root) do not count.
				const auto& nodes = lm.model.nodes;
				std::vector<int> children(nodes.size(), 0);
				for (const auto& n : nodes)
					if (n.parent >= 0)
						++children[size_t(n.parent)];
				int spread = nodes.empty() ? -1 : 0;
				while (spread >= 0 && children[size_t(spread)] == 1)
				{
					const auto next = std::find_if(nodes.begin(), nodes.end(), [&](const scene::Node& n) { return n.parent == spread; });
					spread = int(next - nodes.begin());
				}
				lm.spread = spread;
				lm.top.resize(nodes.size());
				for (size_t i = 0; i < nodes.size(); ++i)
				{
					const int parent = nodes[i].parent;
					lm.top[i] = parent < 0 || int(i) <= spread || parent == spread ? int(i) : lm.top[size_t(parent)];
				}
				loadIdle(lm, *loc, kfm, flag ? 3276800u : 1000u, medallions);
				lm.ok = true;
			}
			catch (const std::exception& e)
			{
				problem(std::format("{}: {}", nif, e.what()));
			}
			return lm.ok ? &lm : nullptr;
		}

		// The idle animation (event 1000) from the art's KFM, or the one next to the model.
		void loadIdle(LoadedModel& lm, const AssetLocation& nifLocation, const std::string& kfm, uint32_t idleCode = 1000u, bool medallions = false)
		{
			std::string kfmKey = makeAssetKey(kfm);
			if (kfmKey.empty())
				kfmKey = nifLocation.key.substr(0, nifLocation.key.rfind('.')) + ".kfm";
			const auto loc = assets.locate(kfmKey);
			if (!loc)
				return;
			lm.kfmKey = loc->key;
			try
			{
				const nif::KfmFile file = nif::parseKfm(assets.read(*loc));
				std::vector<std::pair<uint32_t, std::optional<anim::Sequence>*>> wanted{ { idleCode, &lm.idle }, { 1010u, &lm.run }, { 1020u, &lm.fortify[0] },
					{ 1021u, &lm.fortified[0] }, { 1030u, &lm.fortify[1] }, { 1031u, &lm.fortified[1] } };
				for (uint32_t set = 0; set < 3; ++set)
					for (uint32_t kind = 0; kind < 2; ++kind)
					{
						const uint32_t base = 1000 * (set + 1);
						wanted.emplace_back(base + (kind ? 32 : 22), &lm.strike[set][kind]);
						wanted.emplace_back(base + (kind ? 33 : 24), &lm.die[set][kind]);
						wanted.emplace_back(base + (kind ? 34 : 25), &lm.dieFade[set][kind]);
						if (!kind)
							wanted.emplace_back(base + 23, &lm.hurt[set][kind]);
					}
				for (uint32_t w = 0; w < 6; ++w)
					for (uint32_t step = 0; step < 3; ++step)
						wanted.emplace_back(1050 + 3 * w + step, &lm.work[w][step]);
				wanted.emplace_back(1040u, &lm.found);
				for (uint32_t state = 0; state < 3; ++state)
					wanted.emplace_back(state + 1, &lm.states[state]);
				wanted.emplace_back(1004u, &lm.heal);
				std::vector<std::optional<anim::Sequence>> medallionStates(medallions ? 70 : 0);
				for (uint32_t code = 10; code < 10 + medallionStates.size(); ++code)
					if (code % 10 < 5)
						wanted.emplace_back(code, &medallionStates[code - 10]);
				wanted.emplace_back(1002u, &lm.surrender);
				wanted.emplace_back(1u, &lm.fadeOut);
				wanted.emplace_back(1042u, &lm.antiAir);
				std::vector<std::optional<anim::Sequence>> damaged(16);
				for (uint32_t state = 0; state < 4; ++state)
					for (uint32_t part = 0; part < 4; ++part)
						wanted.emplace_back(1000 * (state + 1) + 500 + 10 * part, &damaged[state * 4 + part]);
				for (const auto& [code, target] : wanted)
				{
					// (ships' and others' codes have more in their high bits: the code is the low 16)
					const nif::KfmAnimation* a = file.find(code);
					if (!a)
						for (const auto& any : file.animations)
							if ((any.eventCode & 0xFFFF) == code)
							{
								a = &any;
								break;
							}
					if (!a)
						continue;
					const std::string kfKey = makeAssetKey(folderOf(loc->key) + a->kfFile);
					auto& kf = kfCache[kfKey];
					if (!kf)
						if (const auto kfLoc = assets.locate(kfKey))
							kf = std::make_shared<nif::File>(nif::parseFile(assets.read(*kfLoc)));
					if (!kf)
						continue;
					anim::Sequence seq = anim::Sequence::bind(kf, a->sequenceIndex, lm.model);
					if (seq.channelCount() > 0)
						*target = std::move(seq);
				}
				for (size_t k = 0; k < damaged.size(); ++k)
					if (damaged[k])
						lm.damage[k / 4].push_back(std::move(*damaged[k]));
				for (size_t k = 0; k < medallionStates.size(); ++k)
					if (medallionStates[k])
						lm.medallions.emplace(uint32_t(k + 10), std::move(*medallionStates[k]));
			}
			catch (const std::exception& e)
			{
				problem(std::format("{}: {}", kfm.empty() ? kfmKey : kfm, e.what()));
			}
		}

		void buildParts(LoadedModel& lm)
		{
			if (!lm.parts.empty())
				return;
			const auto& nodes = lm.model.nodes;
			for (size_t i = 0; i < nodes.size(); ++i)
				if (nodes[i].parent >= 0 && nodes[i].parent == lm.spread)
				{
					LoadedModel::Part part;
					part.node = int(i);
					part.visible.assign(nodes.size(), 0);
					for (size_t n = 0; n < nodes.size(); ++n)
						part.visible[n] = (lm.top[n] == int(i) || int(n) <= lm.spread) && lm.bindVisible[n];
					for (const auto& item : lm.model.items)
						if (item.node >= 0 && lm.top[size_t(item.node)] == int(i))
							for (const auto& v : item.vertices)
								part.bounds.add(lm.bindWorld[size_t(item.node)].point(v.position));
					if (!part.bounds.empty())
						lm.parts.push_back(std::move(part));
				}
		}

		// ------------------------------------------------------------ terrain

		float baseLevel(int x, int y) const
		{
			const PlotView* p = map.plot(x, y);
			return p && p->water ? -0.05f * S() : 0.012f * S();
		}

		// The original's hill and peak relief: the height tiles in its art,
		// Art/Terrain/HeightMap/Hills/hill_NN_01.tga and Peaks/peak_NN_01.tga, 16 x 16 grey each.
		// A tile fills the square between four plot centres; NN is which of its corners stand on a
		// hill (or peak): 1 north-west, 2 north-east, 4 south-east, 8 south-west (the tiles show it:
		// 230 at those corners, 0 at the others). Measured in the original under Wine (backlog
		// #125: heights read with the camera's look-at every 1/16 plot through a lone hill, a lone
		// peak, a 2x2 of hills): one height a 1/16 plot, straight lines between them; the tile's
		// pixel column c lies c/16 east of the west centres, its row r (top first) (16 - r)/16 north
		// of the south centres; a hill adds floor(pixel * fHillScale), a peak floor(pixel *
		// fPeakScale) (CIV4TerrainSettings.xml: 0.13, 0.44), in world units (fZScale 1); a peak
		// plot has only the peak tile, a hill only the hill tile; every plot took variant _01.
		struct ReliefTiles
		{
			bool loaded = false, ok = false;
			std::array<std::array<uint8_t, 256>, 16> hill{}, peak{}; // [corners][row * 16 + column]
		};
		mutable ReliefTiles relief;

		void loadRelief() const
		{
			if (relief.loaded)
				return;
			relief.loaded = true;
			relief.ok = true;
			for (int kind = 0; kind < 2; ++kind)
				for (int n = 1; n < 16; ++n)
				{
					const std::string key = makeAssetKey(kind == 0 ? std::format("art/terrain/heightmap/hills/hill_{:02}_01.tga", n)
																	 : std::format("art/terrain/heightmap/peaks/peak_{:02}_01.tga", n));
					auto& tile = (kind == 0 ? relief.hill : relief.peak)[size_t(n)];
					try
					{
						const auto loc = assets.locate(key);
						if (!loc)
							throw std::runtime_error("not found");
						const gfx::Image image = gfx::loadTga(assets.read(*loc));
						if (image.width != 16 || image.height != 16)
							throw std::runtime_error("not 16 x 16");
						const std::vector<uint8_t> px = gfx::decodeBgra(image);
						for (size_t i = 0; i < 256; ++i)
							tile[i] = px[i * 4 + 1]; // (grey: B = G = R)
					}
					catch (const std::exception& e)
					{
						relief.ok = false;
						std::fprintf(stderr, "MapView: height tile %s: %s\n", key.c_str(), e.what());
					}
				}
		}

		// The relief at a point of the 1/16-plot grid: (i, j) = 16 x the position in plots, plot
		// (x, y)'s centre at (16x, 16y).
		float reliefSample(int i, int j) const
		{
			const auto floorDiv = [](int a, int b) { return a >= 0 ? a / b : -((-a + b - 1) / b); };
			const int tx = floorDiv(i, 16), column = i - 16 * tx;
			const int ty = floorDiv(j - 1, 16), row = 16 - (j - 16 * ty);
			float h = 0;
			for (int kind = 0; kind < 2; ++kind)
			{
				const auto on = [&](int x, int y) {
					const PlotView* q = map.plot(x, y);
					return q && !q->water && (kind == 0 ? q->hills && !q->peak : q->peak);
				};
				const int corners = (on(tx, ty + 1) ? 1 : 0) | (on(tx + 1, ty + 1) ? 2 : 0) | (on(tx + 1, ty) ? 4 : 0) | (on(tx, ty) ? 8 : 0);
				if (corners == 0)
					continue;
				const uint8_t v = (kind == 0 ? relief.hill : relief.peak)[size_t(corners)][size_t(row * 16 + column)];
				h += std::floor(float(v) * (kind == 0 ? map.hillScale : map.peakScale));
			}
			return h;
		}

		// Height of the ground in world units: land and water levels blended between plot
		// centres, hills and peaks from the original's height tiles (reliefSample).
		// Hexagons: a plot on the map for any column and row (the edge's plots go on beyond it).
		const PlotView* plotNear(int x, int y) const
		{
			if (map.width <= 0 || map.height <= 0)
				return nullptr;
			return map.plot(map.wrapX ? x : std::clamp(x, 0, map.width - 1), std::clamp(y, 0, map.height - 1));
		}

		// Hexagons: something the plots have, blended between the three plot centres round a point
		// (PlotGrid::nearest) as smoothly as the squares' blend between four.
		template <typename Value> float hexBlend(float wx, float wy, Value&& value) const
		{
			const PlotGrid::Nearest n = grid().nearest(wx, wy);
			float sum = 0, total = 0;
			for (int k = 0; k < 3; ++k)
			{
				const float s = smoother(n.w[k]);
				if (const PlotView* p = plotNear(n.x[k], n.y[k]); p && s > 0)
					sum += s * value(*p);
				total += s;
			}
			return total > 0 ? sum / total : 0;
		}

		// Hexagons: the sides of a plot that the plot itself says have a river: bit 0 its east side,
		// 1 its south-east, 2 its south-west. The save has two flags a plot (docs/hex/PLAN.md, D7):
		// "west of a river" is the east side, "north of a river" the two southern sides.
		static int hexRiverSides(const PlotView& p)
		{
			// (docs/hex/notes-core.md, "Rivers: the edge encoding": the southern flag's west-east
			// flow says which side: south (2) the south-east side only, north (0) the south-west
			// one only, east, west or none both)
			const int southern = p.riverSouthFlow == 2 ? 2 : p.riverSouthFlow == 0 ? 4 : 2 | 4;
			return (p.riverEast ? 1 : 0) | (p.riverSouth ? southern : 0);
		}

		// A river along side `side` of a plot (PlotGrid::corners' sides: squares north, east, south,
		// west; hexagons north-east, east, south-east, south-west, west, north-west).
		bool riverOnSide(int x, int y, int side) const
		{
			const auto has = [&](int qx, int qy, auto&& test) {
				const PlotView* q = map.plot(qx, qy);
				return q && test(*q);
			};
			const auto [nx, ny] = grid().across(x, y, side);
			if (!hex())
				switch (side & 3)
				{
				case 0: return has(nx, ny, [](const PlotView& q) { return q.riverSouth; });
				case 1: return has(x, y, [](const PlotView& q) { return q.riverEast; });
				case 2: return has(x, y, [](const PlotView& q) { return q.riverSouth; });
				default: return has(nx, ny, [](const PlotView& q) { return q.riverEast; });
				}
			switch (side % 6)
			{
			case 1: return has(x, y, [](const PlotView& q) { return (hexRiverSides(q) & 1) != 0; });
			case 2: return has(x, y, [](const PlotView& q) { return (hexRiverSides(q) & 2) != 0; });
			case 3: return has(x, y, [](const PlotView& q) { return (hexRiverSides(q) & 4) != 0; });
			case 4: return has(nx, ny, [](const PlotView& q) { return (hexRiverSides(q) & 1) != 0; });
			case 5: return has(nx, ny, [](const PlotView& q) { return (hexRiverSides(q) & 2) != 0; });
			default: return has(nx, ny, [](const PlotView& q) { return (hexRiverSides(q) & 4) != 0; });
			}
		}

		// Smooth noise in [0, 1], `scale` cells a plot, the same round a map that wraps east-west.
		float groundNoise(float px, float py, int scale, int salt) const
		{
			const float qx = px * float(scale), qy = py * float(scale);
			const float cx = std::floor(qx), cy = std::floor(qy);
			const float fx = smoother(qx - cx), fy = smoother(qy - cy);
			const int period = std::max(map.width * scale, 1);
			const auto at = [&](int x, int y) {
				if (map.wrapX)
					x = (x % period + period) % period;
				return unitFloat(hash(x, y, salt));
			};
			const int ix = int(cx), iy = int(cy);
			const float a = at(ix, iy) + (at(ix + 1, iy) - at(ix, iy)) * fx, b = at(ix, iy + 1) + (at(ix + 1, iy + 1) - at(ix, iy + 1)) * fx;
			return a + (b - a) * fy;
		}

		// The terrain shader's valueNoise, the same numbers (the shore and the seams of the ground's
		// textures are bent by the same amounts).
		float shaderNoise(float px, float py, int scale) const
		{
			const float qx = std::max(px, 0.0f) * float(scale), qy = std::max(py, 0.0f) * float(scale);
			const float cx = std::floor(qx), cy = std::floor(qy);
			float fx = qx - cx, fy = qy - cy;
			fx = fx * fx * (3 - 2 * fx), fy = fy * fy * (3 - 2 * fy);
			const float periodX = float(map.width * scale), periodY = float(map.height * scale);
			const auto at = [&](float x, float y) {
				if (map.wrapX)
					x -= periodX * std::floor(x / periodX);
				if (map.wrapY)
					y -= periodY * std::floor(y / periodY);
				uint32_t h = uint32_t(x) * 0x9E3779B1u ^ uint32_t(y) * 0x85EBCA77u;
				h ^= h >> 15;
				h *= 0x2C1B3C6Du;
				h ^= h >> 12;
				return float(h & 0xFFFF) / 65535.0f;
			};
			const float a = at(cx, cy) + (at(cx + 1, cy) - at(cx, cy)) * fx, b = at(cx, cy + 1) + (at(cx + 1, cy + 1) - at(cx, cy + 1)) * fx;
			return a + (b - a) * fy;
		}

		// Hexagons: where the plots' sides are taken to run, so that coasts and the seams between
		// terrains wander and the hexagons do not show from far: a point (plot units) moved by up
		// to a third of a plot, slowly along the map. The shader's hexWarp, the same.
		// (`fine` false: without its finest part, the shader's hexWarpSmooth)
		std::pair<float, float> hexWarp(float px, float py, bool fine = true) const
		{
			float x = 0, y = 0;
			static constexpr std::pair<int, float> kOctaves[] = { { 1, 0.36f }, { 3, 0.2f }, { 8, 0.08f } };
			for (const auto& [scale, amount] : kOctaves)
			{
				if (!fine && scale == 8)
					break;
				x += amount * (shaderNoise(px, py, scale) - 0.5f);
				y += amount * (shaderNoise(px + 37.5f, py + 11.25f, scale) - 0.5f);
			}
			return { px + x, py + y };
		}

		// Hexagons: where a point of the true grid (plot units) lies on the bent ground: hexWarp
		// undone, without its finest part. A side's points go there for whatever is laid along
		// the sides as the borders are drawn (the shader's hexWarpSmooth): rivers, the Great Wall.
		std::pair<float, float> hexBent(float px, float py) const
		{
			float qx = px, qy = py;
			for (int pass = 0; pass < 3; ++pass)
			{
				const auto [wx, wy] = hexWarp(qx, qy, false);
				qx += px - wx, qy += py - wy;
			}
			return { qx, qy };
		}

		// Hexagons: the shader's hexRiverNear: how far q (plot units, the grid's own) is from the
		// nearest side with a river, of its own plot's six and the six that run on from its corners.
		float hexRiverNear(float qx, float qy) const
		{
			const auto [ox, oy] = grid().plotAt(qx * S(), qy * S());
			const auto corners = hex::corners(ox, oy);
			const hex::Point middle = hex::centre(ox, oy);
			const auto segment = [&](float ax, float ay, float bx, float by) {
				const float vx = bx - ax, vy = by - ay;
				const float t = std::clamp(((qx - ax) * vx + (qy - ay) * vy) / (vx * vx + vy * vy), 0.0f, 1.0f);
				return std::hypot(qx - ax - vx * t, qy - ay - vy * t);
			};
			float r = 1;
			for (int side = 0; side < 6; ++side)
			{
				const hex::Point a = corners[size_t(side)], b = corners[size_t((side + 1) % 6)];
				if (riverOnSide(ox, oy, side))
					r = std::min(r, segment(a.x, a.y, b.x, b.y));
				const auto [nx, ny] = grid().across(ox, oy, side);
				if (map.plot(nx, ny) && riverOnSide(nx, ny, (side + 2) % 6))
					r = std::min(r, segment(b.x, b.y, 2 * b.x - middle.x, 2 * b.y - middle.y));
			}
			return r;
		}

		// Hexagons: the shader's hexSides: where the plots' sides are taken to run for what marks
		// the plots off (borders, grid). A point of the ground to its place in the true grid.
		std::pair<float, float> hexSides(float px, float py) const
		{
			constexpr float kSidesBend = 0.25f;
			const auto [qx, qy] = hexWarp(px, py, false);
			const float t = std::clamp((hexRiverNear(qx, qy) - 0.08f) / 0.42f, 0.0f, 1.0f);
			const float share = 1 + (kSidesBend - 1) * t * t * (3 - 2 * t);
			return { px + (qx - px) * share, py + (qy - py) * share };
		}

		// Hexagons: hexSides undone: where a point of the true grid (a side's, a corner's) lies on
		// the ground as the borders and the grid are drawn. For all that stands on the plots'
		// sides: the Great Wall, the window's marks (MapView::sidePoint).
		std::pair<float, float> hexSidesBent(float px, float py) const
		{
			float qx = px, qy = py;
			for (int pass = 0; pass < 4; ++pass)
			{
				const auto [wx, wy] = hexSides(qx, qy);
				qx += px - wx, qy += py - wy;
			}
			return { qx, qy };
		}

		// Hexagons: the ground's height. The land and water levels blended between the three plot
		// centres round the point; a hill or a peak a mound over its own hexagon, as high as the
		// original's height tiles make one (their highest value, 230, times fHillScale / fPeakScale:
		// reliefSample), neighbouring ones growing together into a ridge, roughened a little so that
		// no two are alike; river beds along the hexagons' sides with a river.
		float hexTerrainHeight(float wx, float wy) const
		{
			// (the plots' shapes bent: hexWarp; first without its finest part, for the rivers)
			const auto [sx, sy] = hexWarp(wx / S(), wy / S(), false);
			const float px = sx + 0.08f * (shaderNoise(wx / S(), wy / S(), 8) - 0.5f), py = sy + 0.08f * (shaderNoise(wx / S() + 37.5f, wy / S() + 11.25f, 8) - 0.5f);
			// (the rivers' beds: a narrow one cut into the ground, and through hills and peaks a flat
			// valley as wide as the river with its banks (the ribbon, 0.3 plot to each side: buildHexRivers),
			// so that the slope starts at the bank, as the squares' height tiles have it)
			// (measured from the river where it is laid, hexBent, in the ground's own lengths: each
			// side's point nearest in the warped grid, and how far its place on the ground is from
			// here; the least of them. Measured in the warped grid the valley's side was drawn
			// together into a cliff where the warp stretches.)
			const float ux = px * S(), uy = py * S();
			const float hill = hexBlend(ux, uy, [](const PlotView& p) { return !p.water && p.hills && !p.peak ? 1.0f : 0.0f; });
			const float peak = hexBlend(ux, uy, [](const PlotView& p) { return !p.water && p.peak ? 1.0f : 0.0f; });
			// (looked for as far as it can matter: the valley, 0.44 wide, only under a hill or a
			// peak; the bed alone is 0.2 wide. In the warped grid up to 1.8 times as far.)
			const float reach = hill > 0 || peak > 0 ? 0.8f : 0.4f;
			float bed = 0, valley = 0;
			{
				float nearest = 1;
				const auto [ox, oy] = grid().plotAt(sx * S(), sy * S());
				std::array<std::pair<int, int>, 8> around;
				const int count = grid().neighbours(ox, oy, around);
				around[size_t(count)] = { ox, oy };
				for (int k = 0; k <= count; ++k)
				{
					const auto [qx, qy] = around[size_t(k)];
					const PlotView* q = map.plot(qx, qy);
					const int sides = q ? hexRiverSides(*q) : 0;
					if (!sides)
						continue;
					const auto corners = hex::corners(qx, qy);
					for (int s = 0; s < 3; ++s)
						if (sides & (1 << s))
						{
							const hex::Point a = corners[size_t(s + 1)], b = corners[size_t(s + 2)];
							const float vx = b.x - a.x, vy = b.y - a.y;
							const float t = std::clamp(((sx - a.x) * vx + (sy - a.y) * vy) / (vx * vx + vy * vy), 0.0f, 1.0f);
							if (std::hypot(sx - a.x - vx * t, sy - a.y - vy * t) >= reach)
								continue;
							const auto [bx, by] = hexBent(a.x + vx * t, a.y + vy * t);
							nearest = std::min(nearest, std::hypot(wx / S() - bx, wy / S() - by));
						}
				}
				bed = 1 - smoother(std::min(nearest / 0.2f, 1.0f));
				valley = 1 - smoother(std::clamp((nearest - 0.24f) / 0.2f, 0.0f, 1.0f));
			}
			float h = hexBlend(ux, uy, [&](const PlotView& p) { return p.water ? -0.05f * S() : 0.012f * S(); });
			// A hill or a peak rises over its plot's middle; two neighbouring ones have a ridge
			// between their tops, a saddle lower than both, so that peaks side py side make a range
			// and hills rolling ground, not a table (the squares' height tiles do the same between
			// four plots). 1 at a top, 0 a `reach` away from tops and ridges.
			const auto massif = [&](bool peaks, float reach, float ridge, float saddleLow, int salt) {
				const PlotGrid::Nearest n = grid().nearest(ux, uy);
				float tops[3][2];
				bool is[3];
				for (int k = 0; k < 3; ++k)
				{
					const PlotView* q = plotNear(n.x[k], n.y[k]);
					is[k] = q && !q->water && (peaks ? q->peak : q->hills && !q->peak);
					const Vec3 c = centre(n.x[k], n.y[k]);
					tops[k][0] = c.x / S(), tops[k][1] = c.y / S();
				}
				// (the three plots are those round the point, not wrapped: their places from the first's)
				const float round = map.wrapX ? float(map.width) : 0.0f;
				for (int k = 1; k < 3 && round > 0; ++k)
					tops[k][0] += std::round((tops[0][0] - tops[k][0]) / round) * round;
				const float ox = round > 0 ? px + std::round((tops[0][0] - px) / round) * round : px;
				float shape = 0;
				for (int k = 0; k < 3; ++k)
				{
					if (!is[k])
						continue;
					shape = std::max(shape, 1 - std::hypot(ox - tops[k][0], py - tops[k][1]) / reach);
					for (int j = k + 1; j < 3; ++j)
						if (is[j])
						{
							const float vx = tops[j][0] - tops[k][0], vy = tops[j][1] - tops[k][1];
							const float t = std::clamp(((ox - tops[k][0]) * vx + (py - tops[k][1]) * vy) / (vx * vx + vy * vy), 0.0f, 1.0f);
							const float away = std::hypot(ox - tops[k][0] - vx * t, py - tops[k][1] - vy * t);
							// (the saddle: lowest half way, py a place's own amount)
							const float saddle = saddleLow + 0.16f * groundNoise((tops[k][0] + tops[j][0]) / 2, (tops[k][1] + tops[j][1]) / 2, 1, salt);
							const float crest = 1 - (1 - saddle) * (1 - std::abs(2 * t - 1) * std::abs(2 * t - 1));
							shape = std::max(shape, crest * (1 - away / ridge));
						}
				}
				return std::clamp(shape, 0.0f, 1.0f);
			};
			if (hill > 0)
			{
				// (a knoll a plot, rounded, with bumps of its own)
				const float shape = massif(false, 0.8f, 0.6f, 0.7f, 96);
				const float rough = 0.6f * groundNoise(px, py, 2, 91) + 0.4f * groundNoise(px, py, 5, 95);
				h += std::floor(230 * map.hillScale) * hill * (0.6f + 0.6f * smoother(shape)) * (0.75f + 0.5f * rough) * (1 - valley);
			}
			if (peak > 0)
			{
				const float shape = massif(true, 0.62f, 0.42f, 0.62f, 94);
				const float rough = 0.6f * groundNoise(px, py, 3, 92) + 0.4f * groundNoise(px, py, 7, 93);
				h += std::floor(230 * map.peakScale) * std::pow(peak, 0.75f) * (0.12f + 0.88f * shape * (0.4f + 0.6f * shape)) * (0.75f + 0.5f * rough) * (1 - valley);
			}
			return h - bed * 0.045f * S();
		}

		float terrainHeight(float wx, float wy) const
		{
			if (hex())
				return hexTerrainHeight(wx, wy);
			const float px = wx / S(), py = wy / S();
			const float cx = px - 0.5f, cy = py - 0.5f;
			const int ix = int(std::floor(cx)), iy = int(std::floor(cy));
			const float fx = smoother(cx - float(ix)), fy = smoother(cy - float(iy));
			const float b0 = baseLevel(ix, iy) + (baseLevel(ix + 1, iy) - baseLevel(ix, iy)) * fx;
			const float b1 = baseLevel(ix, iy + 1) + (baseLevel(ix + 1, iy + 1) - baseLevel(ix, iy + 1)) * fx;
			float h = b0 + (b1 - b0) * fy;

			const int ox = int(std::floor(px)), oy = int(std::floor(py));
			loadRelief();
			if (relief.ok)
			{
				// (between the 1/16-plot points, straight lines: bilinear)
				const float gx = cx * 16, gy = cy * 16;
				const int gi = int(std::floor(gx)), gj = int(std::floor(gy));
				const float ux = gx - float(gi), uy = gy - float(gj);
				const float r0 = reliefSample(gi, gj) + (reliefSample(gi + 1, gj) - reliefSample(gi, gj)) * ux;
				const float r1 = reliefSample(gi, gj + 1) + (reliefSample(gi + 1, gj + 1) - reliefSample(gi, gj + 1)) * ux;
				h += r0 + (r1 - r0) * uy;
			}
			// River beds along the plot edges with river, as the original carves them.
			float bed = 0;
			const auto segment = [&](float ax, float ay, float bx, float by) {
				const float vx = bx - ax, vy = by - ay;
				const float t = std::clamp(((px - ax) * vx + (py - ay) * vy) / (vx * vx + vy * vy), 0.0f, 1.0f);
				const float d = std::hypot(px - ax - vx * t, py - ay - vy * t);
				bed = std::max(bed, 1 - smoother(d / 0.22f));
			};
			for (int dy = -1; dy <= 1; ++dy)
				for (int dx = -1; dx <= 1; ++dx)
					if (const PlotView* q = map.plot(ox + dx, oy + dy))
					{
						const float qx = float(ox + dx), qy = float(oy + dy);
						if (q->riverSouth)
							segment(qx, qy, qx + 1, qy);
						if (q->riverEast)
							segment(qx + 1, qy, qx + 1, qy + 1);
					}
			return h - bed * 0.025f * S();
		}

		// part(0) to part(count - 1), shared out between the processor's cores: each may write only what is its own.
		static void sharedOut(size_t count, const std::function<void(size_t)>& part)
		{
			std::atomic<size_t> next = 0;
			const auto work = [&] {
				for (size_t i; (i = next++) < count;)
					part(i);
			};
			std::vector<std::jthread> others;
			for (size_t n = std::min<size_t>({ std::max(std::thread::hardware_concurrency(), 1u), 8, count }); n > 1; --n)
				others.emplace_back(work);
			work();
		}

		void buildTerrain()
		{
			const int W = map.width, H = map.height;
			gridW = W * kSub + 1;
			gridH = H * kSub + 1;
			const float step = S() / kSub;
			// (hexagons: over their world's size, PlotGrid; the last row of quads may reach past its north edge)
			if (hex())
			{
				gridW = int(std::lround(worldW() / step)) + 1;
				gridH = int(std::ceil(worldH() / step - 0.001f)) + 1;
			}
			heights.assign(size_t(gridW) * gridH, 0);
			loadRelief();
			sharedOut(size_t(gridH), [&](size_t j) {
				for (int i = 0; i < gridW; ++i)
					heights[j * size_t(gridW) + size_t(i)] = terrainHeight(float(i) * step, float(j) * step);
			});

			std::vector<TerrainVertex> vertices(heights.size());
			const auto h = [&](int i, int j) {
				if (map.wrapX)
					i = (i % (gridW - 1) + (gridW - 1)) % (gridW - 1);
				else
					i = std::clamp(i, 0, gridW - 1);
				j = map.wrapY ? (j % (gridH - 1) + (gridH - 1)) % (gridH - 1) : std::clamp(j, 0, gridH - 1);
				return heights[size_t(j) * gridW + i];
			};
			for (int j = 0; j < gridH; ++j)
				for (int i = 0; i < gridW; ++i)
				{
					TerrainVertex& v = vertices[size_t(j) * gridW + i];
					v.position = { float(i) * step, float(j) * step, h(i, j) };
					v.normal = normalize(Vec3{ (h(i - 1, j) - h(i + 1, j)) / (2 * step), (h(i, j - 1) - h(i, j + 1)) / (2 * step), 1 });
				}
			std::vector<uint32_t> indices;
			indices.reserve(size_t(gridW - 1) * (gridH - 1) * 6);
			for (int j = 0; j + 1 < gridH; ++j)
				for (int i = 0; i + 1 < gridW; ++i)
				{
					const uint32_t a = uint32_t(j * gridW + i), b = a + 1, c = a + 1 + uint32_t(gridW), d = a + uint32_t(gridW);
					indices.insert(indices.end(), { a, b, c, a, c, d });
				}
			indexCount = uint32_t(indices.size());

			// The heights again as a texture: models laid on the ground (roads) follow them.
			const std::span<const uint8_t> heightBytes(reinterpret_cast<const uint8_t*>(heights.data()), heights.size() * 4);
			groundTex = renderer.createTexture(uint32_t(gridW), uint32_t(gridH), 1, 1, TextureFormat::R32Float, std::span(&heightBytes, 1));
			renderer.setGround(groundTex.get(), step, uint32_t(gridW), uint32_t(gridH), map.wrapX ? worldW() : 0);
			vb = renderer.createBuffer(SDL_GPU_BUFFERUSAGE_VERTEX, vertices.data(), uint32_t(vertices.size() * sizeof(TerrainVertex)));
			ib = renderer.createBuffer(SDL_GPU_BUFFERUSAGE_INDEX, indices.data(), uint32_t(indices.size() * 4));
		}

		// The water plane: a flat grid at the water's level over every tile (between four plot
		// centres) with water at a corner, kSub quads a plot side as the ground (the globe view
		// bends it); each vertex knows how deep the ground under it is, for the fade at the shore.
		void buildWater()
		{
			waterVb.reset();
			waterIb.reset();
			waterIndexCount = 0;
			const int W = map.width, H = map.height;
			const float step = S() / kSub;
			const auto water = [&](int x, int y) {
				const PlotView* p = map.plot(x, y);
				return p && p->water;
			};
			std::vector<WaterVertex> vertices;
			std::vector<uint32_t> indices;
			// (tiles from the south-west corner's plot centre: -1 .. W-1, the map's edge included)
			// (hexagons: squares of a plot over the world, those with a water plot among the plot
			// centres round their corners, middles and centre)
			const auto waterNear = [&](int tx, int ty) {
				for (int j = 0; j <= 2; ++j)
					for (int i = 0; i <= 2; ++i)
					{
						const PlotGrid::Nearest n = grid().nearest((float(tx) + 0.5f * float(i)) * S(), (float(ty) + 0.5f * float(j)) * S());
						for (int k = 0; k < 3; ++k)
							if (const PlotView* p = plotNear(n.x[k], n.y[k]); p && p->water)
								return true;
					}
				return false;
			};
			const int tx0 = hex() ? 0 : -1, ty0 = hex() ? 0 : -1;
			const int tx1 = hex() ? int(std::ceil(worldW() / S() - 0.001f)) : W, ty1 = hex() ? int(std::ceil(worldH() / S() - 0.001f)) : H;
			for (int ty = ty0; ty < ty1; ++ty)
				for (int tx = tx0; tx < tx1; ++tx)
				{
					if (hex() ? !waterNear(tx, ty) : !(water(tx, ty) || water(tx + 1, ty) || water(tx, ty + 1) || water(tx + 1, ty + 1)))
						continue;
					const float shift = hex() ? 0.0f : 0.5f;
					const float x0 = std::max((float(tx) + shift) * S(), 0.0f), x1 = std::min((float(tx) + 1 + shift) * S(), worldW());
					const float y0 = std::max((float(ty) + shift) * S(), 0.0f), y1 = std::min((float(ty) + 1 + shift) * S(), worldH());
					if (x1 <= x0 || y1 <= y0)
						continue;
					const int nx = std::max(1, int(std::lround((x1 - x0) / step))), ny = std::max(1, int(std::lround((y1 - y0) / step)));
					const uint32_t first = uint32_t(vertices.size());
					for (int j = 0; j <= ny; ++j)
						for (int i = 0; i <= nx; ++i)
						{
							const float x = x0 + (x1 - x0) * float(i) / float(nx), y = y0 + (y1 - y0) * float(j) / float(ny);
							vertices.push_back({ { x, y, kWaterLevel }, 0, 0 }); // (the depths below)
						}
					for (int j = 0; j < ny; ++j)
						for (int i = 0; i < nx; ++i)
						{
							const uint32_t a = first + uint32_t(j * (nx + 1) + i), b = a + 1, c = b + uint32_t(nx + 1), d = a + uint32_t(nx + 1);
							indices.insert(indices.end(), { a, b, c, a, c, d });
						}
				}
			if (indices.empty())
				return;
			loadRelief();
			constexpr size_t kAtOnce = 1024;
			sharedOut((vertices.size() + kAtOnce - 1) / kAtOnce, [&](size_t part) {
				for (size_t i = part * kAtOnce; i < std::min(vertices.size(), (part + 1) * kAtOnce); ++i)
				{
					WaterVertex& v = vertices[i];
					const float level = levelHeight(v.position.x, v.position.y);
					v = { v.position, kWaterLevel - level, std::max(level - terrainHeight(v.position.x, v.position.y), 0.0f) };
				}
			});
			waterIndexCount = uint32_t(indices.size());
			waterVb = renderer.createBuffer(SDL_GPU_BUFFERUSAGE_VERTEX, vertices.data(), uint32_t(vertices.size() * sizeof(WaterVertex)));
			waterIb = renderer.createBuffer(SDL_GPU_BUFFERUSAGE_INDEX, indices.data(), uint32_t(indices.size() * 4));
		}

		static constexpr float kWaterLevel = 0; // world units: the ground's level between land (above) and water plots

		// The land and water levels alone, blended between plot centres as the ground's are: how
		// deep the sea is from the shore out (hills, river beds and the like left out: the ground
		// there hides the water or is not sea).
		float levelHeight(float wx, float wy) const
		{
			if (hex())
			{
				const auto [bx, by] = hexWarp(wx / S(), wy / S());
				return hexBlend(bx * S(), by * S(), [&](const PlotView& p) { return p.water ? -0.05f * S() : 0.012f * S(); });
			}
			const float cx = wx / S() - 0.5f, cy = wy / S() - 0.5f;
			const int ix = int(std::floor(cx)), iy = int(std::floor(cy));
			const float fx = smoother(cx - float(ix)), fy = smoother(cy - float(iy));
			const float b0 = baseLevel(ix, iy) + (baseLevel(ix + 1, iy) - baseLevel(ix, iy)) * fx;
			const float b1 = baseLevel(ix, iy + 1) + (baseLevel(ix + 1, iy + 1) - baseLevel(ix, iy + 1)) * fx;
			return b0 + (b1 - b0) * fy;
		}

		// How far the minimap is moved: by none once the team's map is centred, or with the fog of
		// war off; until then, so that what the team has seen is in its middle (on an axis the map
		// wraps on, the seen part as the shortest stretch around it).
		std::pair<int, int> shift() const
		{
			if (map.minimapCentered || !fog || map.width <= 0 || map.height <= 0)
				return { 0, 0 };
			const int W = map.width, H = map.height;
			std::vector<uint8_t> cols(size_t(W), 0), rows(size_t(H), 0);
			for (int y = 0; y < H; ++y)
				for (int x = 0; x < W; ++x)
					if (map.plots[size_t(x) + size_t(y) * W].revealed)
						cols[size_t(x)] = rows[size_t(y)] = 1;
			const auto along = [](const std::vector<uint8_t>& seen, bool wraps) {
				const int n = int(seen.size());
				int first = -1, last = -1;
				for (int i = 0; i < n; ++i)
					if (seen[size_t(i)])
						last = i, first = first < 0 ? i : first;
				if (first < 0)
					return 0;
				int start = first, length = last - first + 1;
				if (wraps)
				{
					// (the longest run not seen, around the end too: the seen part is the rest)
					int bestGap = 0, gapEnd = -1;
					for (int i = 0, run = 0; i < 2 * n; ++i)
					{
						run = seen[size_t(i % n)] ? 0 : run + 1;
						if (run > bestGap && run <= n)
							bestGap = run, gapEnd = i % n;
					}
					if (bestGap > 0 && bestGap < n)
						start = (gapEnd + 1) % n, length = n - bestGap;
				}
				const int middle = start + length / 2;
				return wraps ? ((middle - n / 2) % n + n) % n : middle - n / 2;
			};
			return { along(cols, map.wrapX), along(rows, map.wrapY) };
		}

		std::optional<std::array<int, 4>> computeSeen() const
		{
			if (map.minimapCentered || !fog || map.width <= 0 || map.height <= 0)
				return std::nullopt;
			std::array<int, 4> b{ map.width, map.height, -1, -1 };
			for (int y = 0; y < map.height; ++y)
				for (int x = 0; x < map.width; ++x)
					if (map.plots[size_t(x) + size_t(y) * size_t(map.width)].revealed)
						b = { std::min(b[0], x), std::min(b[1], y), std::max(b[2], x), std::max(b[3], y) };
			if (b[2] < 0)
				return std::nullopt;
			if (map.wrapX)
				b[0] = 0, b[2] = map.width - 1;
			if (map.wrapY)
				b[1] = 0, b[3] = map.height - 1;
			return b;
		}

		// (the camera's leash, worked out with the minimap: when the plots change)
		std::optional<std::array<int, 4>> seen;

		void updateMinimap()
		{
			seen = computeSeen();
			paintMinimap(minimapPixels, kMinimapAlpha, true);
			++minimapVersion;
		}

		// What lies over the minimap's ground, at a pixel per plot, north up (BGRA8, the colours times
		// their alpha): the owners' colours, the cities white; black what the active team has not
		// seen, with the fog of war on. The ground under it is drawn (drawMinimapGround). On the main
		// minimap (the one with cities) what the team does not see now is dimmed, as on the map.
		void paintMinimap(std::vector<uint8_t>& pixels, float owned, bool cities, bool wholeMap = false) const
		{
			const bool fog = this->fog && !wholeMap;
			const int W = map.width, H = map.height;
			pixels.assign(size_t(W) * H * 4, 0);
			for (size_t i = 3; i < pixels.size(); i += 4)
				pixels[i] = 255; // (black where it was moved off the map)
			// (turned so that the start is in the middle, until the map is centred; not the whole map's)
			const auto [sx, sy] = wholeMap ? std::pair{ 0, 0 } : shift();
			// A plot the active team sees with a unit on it takes the colour of whose the unit looks to
			// be, in place of the plot's owner's (the game core's CvPlot::plotMinimapColor: a city's
			// white first, then the centre unit's getVisualOwner's primary colour on an active-visible
			// plot, then the revealed owner's; CvUnit repaints the plots it leaves and enters). The
			// main minimap's only, as the core's MINIMAPMODE_TERRITORY.
			std::vector<int> unitOwner;
			if (cities)
			{
				unitOwner.assign(size_t(W) * H, -1);
				for (const UnitView& u : map.units)
					if (u.x >= 0 && u.x < W && u.y >= 0 && u.y < H && (!fog || map.plots[size_t(u.x) + size_t(u.y) * W].visible))
						unitOwner[size_t(u.x) + size_t(u.y) * W] = u.shownOwner >= 0 ? u.shownOwner : u.owner;
			}
			const auto put = [&](int x, int y, Color c, float alpha) {
				// (over the ground g: (c * alpha + g * (1 - alpha)) * dim)
				if (const PlotView& p = map.plots[size_t(x) + size_t(y) * W]; fog && cities && p.revealed && (!p.visible || p.cityDark))
				{
					const float dim = map.minimapWasVisible, over = 1 - (1 - alpha) * dim;
					c = over > 0 ? Color{ c.r * alpha * dim / over, c.g * alpha * dim / over, c.b * alpha * dim / over } : c;
					alpha = over;
				}
				const int ox = map.wrapX ? ((x - sx) % W + W) % W : x - sx, oy = map.wrapY ? ((y - sy) % H + H) % H : y - sy;
				if (ox < 0 || ox >= W || oy < 0 || oy >= H)
					return;
				uint8_t* px = &pixels[(size_t(H - 1 - oy) * W + ox) * 4];
				px[0] = uint8_t(std::clamp(c.b * alpha, 0.0f, 1.0f) * 255);
				px[1] = uint8_t(std::clamp(c.g * alpha, 0.0f, 1.0f) * 255);
				px[2] = uint8_t(std::clamp(c.r * alpha, 0.0f, 1.0f) * 255);
				px[3] = uint8_t(std::clamp(alpha, 0.0f, 1.0f) * 255);
			};
			for (int y = 0; y < H; ++y)
				for (int x = 0; x < W; ++x)
				{
					const PlotView& p = map.plots[size_t(x) + size_t(y) * W];
					const int owner = !unitOwner.empty() && unitOwner[size_t(x) + size_t(y) * W] >= 0 ? unitOwner[size_t(x) + size_t(y) * W] : p.owner;
					if (fog && !p.revealed)
						put(x, y, { 0, 0, 0 }, 1);
					else if (owner >= 0 && size_t(owner) < map.players.size())
						put(x, y, map.players[size_t(owner)].primary, owned);
					else
						put(x, y, { 0, 0, 0 }, 0);
				}
			for (const CityView& c : map.cities)
				if (cities && (!fog || map.plots[size_t(c.x) + size_t(c.y) * W].revealed))
					put(c.x, c.y, { 1, 1, 1 }, owned);
		}

		// (CvPlot::updateMinimapColor's, CvPlot.cpp: STANDARD_MINIMAP_ALPHA, the cities' white too)
		static constexpr float kMinimapAlpha = 0.6f;

		// How bright a plot is in the end: black where the active team has not been, wasVisible
		// where it does not see now (or, with a city's screen up, not that city's land), 1 where it does.
		float fogGoal(const PlotView& p) const { return !p.revealed ? 0 : p.visible && !p.cityDark ? 1 : map.wasVisible; }

		// The original's plots fade to that: each second the same share of what is left, much faster
		// to bright than to dark. Measured in the original's pictures (1600x900 and 3840x1620, the
		// same at a much lower frame rate), from seen to seen before and to never seen, back, and
		// back from halfway: what is left falls to 1/e in 2.1 s and 0.48 s.
		static constexpr float kFogDarken = 2.1f, kFogLighten = 0.48f;
		std::vector<float> fogShade;    // each plot's brightness now
		std::vector<uint16_t> plotData; // plotTex's
		bool fogFading = false;
		std::chrono::steady_clock::time_point fogFaded; // (when it last went on)

		// (by the clock: the animations' time stands still in a stutter, the original's fade did not)
		void fadeFog()
		{
			const auto now = std::chrono::steady_clock::now();
			const float dt = std::chrono::duration<float>(now - std::exchange(fogFaded, now)).count();
			if (!fogFading || !plotTex || fogShade.size() != map.plots.size() || plotData.size() != map.plots.size() * 4)
				return;
			fogFading = false;
			const float darken = 1 - std::exp(-dt / kFogDarken), lighten = 1 - std::exp(-dt / kFogLighten);
			for (size_t i = 0; i < fogShade.size(); ++i)
			{
				const float goal = fogGoal(map.plots[i]);
				float& shade = fogShade[i];
				if (shade == goal)
					continue;
				shade += (goal - shade) * (goal < shade ? darken : lighten);
				if (std::abs(goal - shade) < 0.5f / 255)
					shade = goal;
				else
					fogFading = true;
				plotData[i * 4 + 2] = uint16_t(std::lround(std::clamp(shade, 0.0f, 1.0f) * 65535));
			}
			renderer.updateTexture(*plotTex, 0, 0, 0, 0, uint32_t(map.width), uint32_t(map.height), plotData.data());
		}

		void updatePlots(bool settled)
		{
			const int W = map.width, H = map.height;
			std::vector<uint16_t>& data = plotData;
			data.assign(size_t(W) * H * 4, 0);
			settled = settled || fogShade.size() != map.plots.size();
			fogShade.resize(map.plots.size());
			fogFading = false;
			for (size_t i = 0; i < map.plots.size(); ++i)
			{
				const PlotView& p = map.plots[i];
				const float goal = fogGoal(p);
				if (settled)
					fogShade[i] = goal;
				fogFading |= fogShade[i] != goal;
				uint16_t overlay = kNoOverlay;
				if (!p.water && p.peak && map.peakTerrain >= 0)
					overlay = uint16_t(map.peakTerrain);
				else if (!p.water && p.hills && map.hillTerrain >= 0)
					overlay = uint16_t(map.hillTerrain);
				data[i * 4 + 0] = uint16_t(std::max<int>(p.terrain, 0));
				data[i * 4 + 1] = overlay;
				data[i * 4 + 2] = uint16_t(std::lround(std::clamp(fogShade[i], 0.0f, 1.0f) * 65535));
				const uint16_t decal = p.feature >= 0 && size_t(p.feature) < featureDecal.size() ? featureDecal[size_t(p.feature)] : 0;
				data[i * 4 + 3] = uint16_t((p.water ? 1 : 0) | (p.riverSouth || p.riverEast ? 2 : 0) |
					(p.riverSouth ? 16 : 0) | (p.riverEast ? 32 : 0) | decal << 8);
				// (hexagons: the plot's own sides with a river: 32 east, 16 south-east, 64 south-west)
				if (hex())
				{
					const int sides = hexRiverSides(p);
					data[i * 4 + 3] = uint16_t((p.water ? 1 : 0) | (sides ? 2 : 0) | (sides & 1 ? 32 : 0) | (sides & 2 ? 16 : 0) | (sides & 4 ? 64 : 0) | decal << 8);
				}
			}
			if (!plotTex || plotTex->width != uint32_t(W) || plotTex->height != uint32_t(H))
			{
				const std::span<const uint8_t> bytes(reinterpret_cast<const uint8_t*>(data.data()), data.size() * 2);
				plotTex = renderer.createTexture(uint32_t(W), uint32_t(H), 1, 1, TextureFormat::RGBA16, std::span(&bytes, 1));
			}
			else
				renderer.updateTexture(*plotTex, 0, 0, 0, 0, uint32_t(W), uint32_t(H), data.data());
			updateCells(data);
		}

		// The culture borders' tiles, the original's (CIV4RiverModelInfos' BorderFile and the two
		// without a river), a slice each of borderArtTex: their alpha (they are white).
		void buildBorderArt()
		{
			std::vector<std::string> files{ "Art/Terrain/Routes/Rivers/NoRiverBorder.dds", "Art/Terrain/Routes/Rivers/NoRiverCurvedBorder.dds" };
			riverBorderSlice.assign(map.rivers.size(), -1);
			for (size_t r = 0; r < map.rivers.size(); ++r)
			{
				if (map.rivers[r].border.empty())
					continue;
				const std::string key = makeAssetKey(map.rivers[r].border);
				auto it = std::ranges::find_if(files, [&](const std::string& f) { return makeAssetKey(f) == key; });
				if (it == files.end())
				{
					files.push_back(map.rivers[r].border);
					it = files.end() - 1;
				}
				riverBorderSlice[r] = int(it - files.begin());
			}
			std::vector<std::vector<uint8_t>> slices;
			for (const std::string& f : files)
			{
				std::vector<uint8_t> alpha(size_t(kBorderArtSize) * kBorderArtSize, 0);
				if (const auto loc = assets.locate(makeAssetKey(f)))
					try
					{
						const gfx::Image image = gfx::loadTexture(assets.read(*loc));
						const auto pixels = gfx::decodeBgra(image);
						if (image.width != uint32_t(kBorderArtSize) || image.height != uint32_t(kBorderArtSize))
							problem(std::format("{}: {}x{}, not {} square", f, image.width, image.height, kBorderArtSize));
						else
							for (size_t i = 0; i < alpha.size(); ++i)
								alpha[i] = pixels[i * 4 + 3];
					}
					catch (const std::exception& e)
					{
						problem(std::format("{}: {}", f, e.what()));
					}
				else
					problem(std::format("{}: not found", f));
				slices.push_back(std::move(alpha));
			}
			const std::vector<std::span<const uint8_t>> subresources(slices.begin(), slices.end());
			borderArtTex = renderer.createTexture(kBorderArtSize, kBorderArtSize, uint32_t(slices.size()), 1, TextureFormat::R8, subresources);
		}

		// The culture borders, as the original draws them: at every plot corner, for each owner
		// of the four plots around it, the tile for which of them are its. The tiles are the
		// cells of a 512-texel file, a plot square centred on the corner: no river,
		// noriverborder.dds (the outer corners notched), where the owner's plots there are water
		// norivercurvedborder.dds, and where a river piece lies at the corner the piece's
		// BorderFile, turned as the piece is, whose line keeps to that piece's banks (the river's
		// water and any island in it nobody's). borderTex holds them, four texels a corner (BGRA:
		// owner + 1, cell, slice of borderArtTex, quarter turns clockwise); the border shader
		// draws, of a corner's tiles, the most opaque, as CultureBorderShader.fx does.
		void updateBorders()
		{
			const int W = map.width, H = map.height;
			const int CW = map.wrapX ? W : W + 1, CH = map.wrapY ? H : H + 1;
			std::vector<int16_t> owners(map.plots.size());
			std::vector<uint8_t> water(map.plots.size());
			for (size_t i = 0; i < owners.size(); ++i)
				owners[i] = map.plots[i].owner, water[i] = map.plots[i].water;
			if (!borderArtTex)
				buildBorderArt();
			if (!cornerRiverChanged && borderTex && borderTex->width == uint32_t(CW * 4) && borderTex->height == uint32_t(CH) && owners == borderOwners &&
				water == borderWater)
				return;
			cornerRiverChanged = false;
			borderOwners = owners;
			borderWater = water;

			const auto plotIndex = [&](int px, int py) -> int {
				if (map.wrapX)
					px = (px % W + W) % W;
				if (map.wrapY)
					py = (py % H + H) % H;
				return px < 0 || py < 0 || px >= W || py >= H ? -1 : px + py * W;
			};
			// The cells (row * 4 + column) by which of the four plots round the corner are the
			// owner's, as the tiles have them unturned, north up: bits north-west 1, north-east 2,
			// south-east 4, south-west 8. Measured from where each cell's wash is. None for all
			// four or none; two diagonal plots take a cell each.
			static constexpr uint8_t kNone = 255;
			static constexpr uint8_t kCell[16] = { kNone, 8, 9, 0, 3, kNone, 7, 5, 2, 6, kNone, 4, 1, 10, 11, kNone };
			std::vector<uint8_t> data(size_t(CW) * 4 * size_t(CH) * 4, 0);
			// (hexagons: each plot's owner + 1, at four times its column: the shader's hexBorder
			// draws the line along the sides between different owners)
			if (hex())
				for (int y = 0; y < H; ++y)
					for (int x = 0; x < W; ++x)
						data[(size_t(y) * CW + size_t(x)) * 16 + 2] = uint8_t(std::clamp(owners[size_t(y) * W + size_t(x)] + 1, 0, 255));
			for (int cy = 0; cy < CH && !hex(); ++cy)
				for (int cx = 0; cx < CW; ++cx)
				{
					// (the plots round the corner clockwise from the north-west: plot (cx, cy) is its north-east)
					const int quad[4] = { plotIndex(cx - 1, cy), plotIndex(cx, cy), plotIndex(cx, cy - 1), plotIndex(cx - 1, cy - 1) };
					int riverSlice = -1, turn = 0;
					const auto river = cornerRiver.size() == size_t(CW) * CH ? cornerRiver[size_t(cy) * CW + cx] : std::pair<int16_t, int16_t>{ -1, 0 };
					if (river.first >= 0 && size_t(river.first) < riverBorderSlice.size() && riverBorderSlice[size_t(river.first)] >= 0)
						riverSlice = riverBorderSlice[size_t(river.first)], turn = ((river.second / 90) % 4 + 4) % 4;
					uint8_t* out = data.data() + (size_t(cy) * CW + cx) * 16;
					int slot = 0, slice = 0;
					const auto put = [&](int16_t owner, int mask) {
						if (slot == 4 || kCell[mask] == kNone)
							return;
						uint8_t* t = out + slot++ * 4;
						t[2] = uint8_t(std::min(owner + 1, 255)), t[1] = kCell[mask], t[0] = uint8_t(slice), t[3] = uint8_t(turn);
					};
					for (int k = 0; k < 4; ++k)
					{
						const int16_t owner = quad[k] >= 0 ? owners[size_t(quad[k])] : int16_t(-1);
						if (owner < 0 || std::ranges::any_of(quad, quad + k, [&](int q) { return q >= 0 && owners[size_t(q)] == owner; }))
							continue;
						// (the curved tiles where the owner's ground at the corner is water: in the
						// original a corner of land by the sea is notched as inland, one over the sea
						// is round)
						slice = riverSlice >= 0 ? riverSlice
							: std::ranges::any_of(quad, [&](int q) { return q >= 0 && owners[size_t(q)] == owner && water[size_t(q)]; }) ? 1 : 0;
						// (unturned, the tile's quadrant j is the world's j + turn)
						int mask = 0;
						for (int j = 0; j < 4; ++j)
							if (const int q = quad[(j + turn) % 4]; q >= 0 && owners[size_t(q)] == owner)
								mask |= 1 << j;
						if (mask == 5)
							put(owner, 1), put(owner, 4);
						else if (mask == 10)
							put(owner, 2), put(owner, 8);
						else
							put(owner, mask);
					}
				}
			if (!borderTex || borderTex->width != uint32_t(CW * 4) || borderTex->height != uint32_t(CH))
			{
				const std::span<const uint8_t> bytes(data.data(), data.size());
				borderTex = renderer.createTexture(uint32_t(CW * 4), uint32_t(CH), 1, 1, TextureFormat::BGRA8, std::span(&bytes, 1));
			}
			else
				renderer.updateTexture(*borderTex, 0, 0, 0, 0, uint32_t(CW * 4), uint32_t(CH), data.data());
		}

		// The terrain shader's tile variant hash, the same bits.
		static uint32_t tileHash(int x, int y, uint32_t salt)
		{
			uint32_t h = uint32_t(x) * 0x9E3779B1u ^ (uint32_t(y) + salt * 0x632BE5ABu) * 0x85EBCA77u;
			h ^= h >> 15;
			h *= 0x2C1B3C6Du;
			h ^= h >> 12;
			h *= 0x297A2D39u;
			h ^= h >> 15;
			return h;
		}

		// The ground's tiles, each spanning four plot centres (tile -1 is before the first plot):
		// the terrain layers to blend, lowest first as a whole tile, every higher one from the
		// atlas tile for the corners at or above its layer, then the hills and peaks by the same
		// rule, as the terrain shader chose them per pixel before. Two texels a tile, six entries:
		// atlas slice | quarter turns << 14, 0xFFFF none. (Worked out here when the plots change:
		// that sorting, hashing and table reading were most of the ground's cost on slower GPUs.)
		void updateCells(const std::vector<uint16_t>& plotData)
		{
			const int W = map.width, H = map.height;
			const int count = int(map.terrains.size());
			const uint32_t CW = uint32_t(W + 1) * 2, CH = uint32_t(H + 1);
			std::vector<uint16_t> data(size_t(CW) * CH * 4, 0xFFFF);
			// Hexagons: a plot's own texels (at twice its column): its terrain's plain tile and its
			// hill's or peak's, one of each one's variants (the shader's hexTerrain blends the plots').
			if (hex())
			{
				for (int y = 0; y < H; ++y)
					for (int x = 0; x < W; ++x)
					{
						const size_t i = size_t(y) * size_t(W) + size_t(x);
						uint16_t* out = &data[(size_t(y) * CW + size_t(x) * 2) * 4];
						for (int k = 0; k < 2; ++k)
						{
							const int t = plotData[i * 4 + size_t(k)];
							if (t == kNoOverlay || t >= count)
								continue;
							const auto& slots = map.terrains[size_t(t)].slots[15];
							if (slots.empty())
								continue;
							const auto& [slot, degrees] = slots[tileHash(x, y, uint32_t(t)) % std::min<size_t>(slots.size(), 255)];
							const uint32_t slice = uint32_t(t) * kSlots + uint32_t(std::clamp(slot - 1, 0, int(kSlots) - 1));
							out[k] = uint16_t(slice | uint32_t((degrees / 90 % 4 + 4) % 4) << 14);
						}
						// (a hill's or a peak's picture: the four tiles round a lone one's plot, each with
						// the hill at one corner, in the plot's second texel: the tile south-east of
						// the plot's middle, south-west, north-west, north-east)
						if (const int t = plotData[i * 4 + 1]; t != kNoOverlay && t < count)
							for (int quarter = 0; quarter < 4; ++quarter)
							{
								const auto& slots = map.terrains[size_t(t)].slots[size_t(1) << quarter];
								if (slots.empty())
									continue;
								const auto& [slot, degrees] = slots[tileHash(x * 4 + quarter, y, uint32_t(t)) % std::min<size_t>(slots.size(), 255)];
								const uint32_t slice = uint32_t(t) * kSlots + uint32_t(std::clamp(slot - 1, 0, int(kSlots) - 1));
								out[4 + quarter] = uint16_t(slice | uint32_t((degrees / 90 % 4 + 4) % 4) << 14);
							}
						// (a water plot's shore: its terrain's tile for a straight shore, the terrain at the
						// tile's two northern corners, in the second texel's first entry)
						if (const int t = plotData[i * 4]; (plotData[i * 4 + 3] & 1) && t < count)
							if (const auto& slots = map.terrains[size_t(t)].slots[3]; !slots.empty())
							{
								// (one variant for all: neighbouring plots' shores run on without a seam)
								const auto& [slot, degrees] = slots.front();
								const uint32_t slice = uint32_t(t) * kSlots + uint32_t(std::clamp(slot - 1, 0, int(kSlots) - 1));
								out[4] = uint16_t(slice | uint32_t((degrees / 90 % 4 + 4) % 4) << 14);
							}
						// (a terrain without a plain tile: its first slice, so that the shader has one)
						if (out[0] == 0xFFFF)
							out[0] = uint16_t(std::min<int>(plotData[i * 4], std::max(count - 1, 0)) * int(kSlots));
					}
				if (!cellTex || cellTex->width != CW || cellTex->height != CH)
				{
					const std::span<const uint8_t> bytes(reinterpret_cast<const uint8_t*>(data.data()), data.size() * 2);
					cellTex = renderer.createTexture(CW, CH, 1, 1, TextureFormat::RGBA16, std::span(&bytes, 1));
				}
				else
					renderer.updateTexture(*cellTex, 0, 0, 0, 0, CW, CH, data.data());
				return;
			}
			static const int kCorner[4][2] = { { 0, 1 }, { 1, 1 }, { 1, 0 }, { 0, 0 } }; // top left, top right, bottom right, bottom left
			constexpr int kNone = -1000000;
			const auto wrap = [](int v, int n, bool wraps) { return wraps ? (v % n + n) % n : std::clamp(v, 0, n - 1); };
			for (int cy = -1; cy < H; ++cy)
				for (int cx = -1; cx < W; ++cx)
				{
					int terrain[4], overlay[4], layer[4], overlayLayer[4];
					for (int k = 0; k < 4; ++k)
					{
						const size_t i = size_t(wrap(cy + kCorner[k][1], H, map.wrapY)) * size_t(W) + size_t(wrap(cx + kCorner[k][0], W, map.wrapX));
						terrain[k] = plotData[i * 4];
						overlay[k] = plotData[i * 4 + 1];
						layer[k] = terrain[k] < count ? map.terrains[size_t(terrain[k])].layerOrder : kNone;
						overlayLayer[k] = overlay[k] != kNoOverlay && overlay[k] < count ? map.terrains[size_t(overlay[k])].layerOrder : kNone;
					}
					uint16_t* out = &data[(size_t(cy + 1) * CW + size_t(cx + 1) * 2) * 4];
					int used = 0;
					const int hx = wrap(cx, W, map.wrapX), hy = wrap(cy, H, map.wrapY);
					const auto blend = [&](const int* ids, const int* layers, int steps, bool wholeFirst) {
						int previous = kNone;
						for (int step = 0; step < steps; ++step)
						{
							int best = -kNone, t = 0;
							for (int k = 0; k < 4; ++k)
								if (layers[k] > previous && layers[k] < best)
								{
									best = layers[k];
									t = ids[k];
								}
							if (best == -kNone)
								break;
							uint32_t mask = 0;
							for (int k = 0; k < 4; ++k)
								if (layers[k] >= best)
									mask |= 1u << k;
							if (wholeFirst && step == 0)
								mask = 15;
							previous = best;
							const auto& slots = map.terrains[size_t(t)].slots[mask];
							if (slots.empty())
								continue;
							const size_t n = std::min<size_t>(slots.size(), 255);
							const auto& [slot, degrees] = slots[tileHash(hx, hy, uint32_t(t)) % n];
							const uint32_t slice = uint32_t(t) * kSlots + uint32_t(std::clamp(slot - 1, 0, int(kSlots) - 1));
							out[used++] = uint16_t(slice | uint32_t((degrees / 90 % 4 + 4) % 4) << 14);
						}
					};
					blend(terrain, layer, 4, true);
					blend(overlay, overlayLayer, 2, false);
				}
			if (!cellTex || cellTex->width != CW || cellTex->height != CH)
			{
				const std::span<const uint8_t> bytes(reinterpret_cast<const uint8_t*>(data.data()), data.size() * 2);
				cellTex = renderer.createTexture(CW, CH, 1, 1, TextureFormat::RGBA16, std::span(&bytes, 1));
			}
			else
				renderer.updateTexture(*cellTex, 0, 0, 0, 0, CW, CH, data.data());
		}

		float ground(float x, float y) const
		{
			if (heights.empty())
				return 0;
			const float step = S() / kSub;
			float gx = x / step, gy = y / step;
			if (map.wrapX)
				gx = std::fmod(std::fmod(gx, float(gridW - 1)) + float(gridW - 1), float(gridW - 1));
			gx = std::clamp(gx, 0.0f, float(gridW - 1) - 0.001f);
			gy = std::clamp(gy, 0.0f, float(gridH - 1) - 0.001f);
			const int i = int(gx), j = int(gy);
			const float fx = gx - float(i), fy = gy - float(j);
			const auto at = [&](int a, int b) { return heights[size_t(std::min(b, gridH - 1)) * gridW + std::min(a, gridW - 1)]; };
			return (at(i, j) * (1 - fx) + at(i + 1, j) * fx) * (1 - fy) + (at(i, j + 1) * (1 - fx) + at(i + 1, j + 1) * fx) * fy;
		}

		// ------------------------------------------------------------ models on the map

		// A model placed once: its bind pose, every node below the root standing on the ground.
		Instance placeStatic(LoadedModel* lm, const Affine& place, const Affine& local = {}, const std::vector<uint8_t>* visible = nullptr,
			const Bounds* bounds = nullptr)
		{
			Instance inst;
			inst.model = lm;
			inst.place = place * local;
			inst.world.resize(lm->bindWorld.size());
			for (size_t i = 0; i < inst.world.size(); ++i)
				inst.world[i] = inst.place * lm->bindWorld[i];
			std::vector<float> dz(inst.world.size(), 0.0f);
			for (size_t i = 0; i < inst.world.size(); ++i)
				if (lm->model.nodes[i].parent == lm->spread && lm->spread >= 0)
				{
					const Vec3 p = inst.world[i].translation;
					dz[i] = ground(p.x, p.y) - place.translation.z;
				}
			for (size_t i = 0; i < inst.world.size(); ++i)
				inst.world[i].translation.z += dz[size_t(lm->top[i])];
			if (visible)
				inst.visible = *visible;
			const Bounds& b = bounds ? *bounds : lm->bounds;
			inst.center = inst.place.point(b.center());
			inst.radius = b.radius() * inst.place.scale + 1;
			return inst;
		}

		// Ice (the only half-tiling art): its slabs stand 9 to 17.5 units over their origin (16
		// at most for nearly all their rims). On the sea they stand on its floor. The original
		// lays the same pieces on land, whose ground it raises 15 units over the water (flat land
		// is 64 in its height maps, the water iWaterHeight 49, fZScale 1) and keeps there to near
		// the shore, so only their highest bits come through: small white patches, not a slab
		// over the plot. This terrain's land is lower and slopes to the sea over half a plot, so
		// over land the ice lies that much under the ground under each of its points.
		static constexpr float kOriginalLandOverWater = 15; // world units

		// The share of land at a point: its plot's, blended with the next plot's over the last
		// fifth of a plot to their edge.
		float landShare(float wx, float wy) const
		{
			if (hex())
			{
				const auto [bx, by] = hexWarp(wx / S(), wy / S());
				const PlotGrid::Nearest n = grid().nearest(bx * S(), by * S());
				float sum = 0, total = 0;
				for (int k = 0; k < 3; ++k)
				{
					const float s = smoother(std::clamp((n.w[k] - 0.5f) / 0.4f + 0.5f, 0.0f, 1.0f));
					const PlotView* p = plotNear(n.x[k], n.y[k]);
					sum += p && !p->water ? s : 0.0f;
					total += s;
				}
				return total > 0 ? sum / total : 0;
			}
			const float cx = wx / S() - 0.5f, cy = wy / S() - 0.5f;
			const int ix = int(std::floor(cx)), iy = int(std::floor(cy));
			const auto edge = [](float t) { return smoother(std::clamp((t - 0.5f) / 0.4f + 0.5f, 0.0f, 1.0f)); };
			const float fx = edge(cx - float(ix)), fy = edge(cy - float(iy));
			const auto land = [&](int x, int y) {
				const PlotView* p = map.plot(x, y);
				return p && !p->water ? 1.0f : 0.0f;
			};
			const float a = land(ix, iy) + (land(ix + 1, iy) - land(ix, iy)) * fx;
			const float b = land(ix, iy + 1) + (land(ix + 1, iy + 1) - land(ix, iy + 1)) * fx;
			return a + (b - a) * fy;
		}

		// A piece of ice placed at `place` (on the ground under its corner), each point over land
		// lowered to lie the original's land height under the ground there (a copy, shared by the
		// pieces lowered alike), or the piece itself where it reaches no land.
		LoadedModel* iceOverLand(LoadedModel& lm, const std::string& nif, const Affine& place)
		{
			// (hexagons: no land within three columns and two rows of the piece's plot: none under
			// the piece, which is half a plot across there, however the plots' shapes are bent.
			// landShare works those shapes out for every point, which is slow.)
			if (hex())
			{
				const auto [px, py] = grid().plotAt(place.translation.x, place.translation.y);
				bool land = false;
				for (int dy = -2; dy <= 2 && !land; ++dy)
					for (int dx = -3; dx <= 3 && !land; ++dx)
						if (const PlotView* q = plotNear(px + dx, py + dy))
							land = !q->water;
				if (!land)
					return &lm;
			}
			// (first how far each point drops, without a copy: most pieces reach no land)
			std::string key = "ice-over-land|" + makeAssetKey(nif);
			std::vector<float> drops;
			bool reaches = false;
			for (const auto& item : lm.model.items)
			{
				if (item.node < 0 || item.skinned)
					continue;
				const Affine toWorld = place * lm.bindWorld[size_t(item.node)];
				for (const auto& v : item.vertices)
				{
					const Vec3 w = toWorld.point(v.position);
					const float share = landShare(w.x, w.y);
					const float drop = share > 0 ? share * (place.translation.z - (ground(w.x, w.y) - kOriginalLandOverWater)) : 0;
					const int16_t step = int16_t(std::lround(drop * 16));
					key.append(reinterpret_cast<const char*>(&step), sizeof step);
					drops.push_back(step == 0 ? 0 : drop);
					reaches = reaches || step != 0;
				}
			}
			if (!reaches)
				return &lm;
			if (const auto known = models.find(key); known != models.end() && known->second)
				return known->second->ok ? known->second.get() : &lm;
			scene::Model sunk = lm.model;
			size_t n = 0;
			for (auto& item : sunk.items)
			{
				if (item.node < 0 || item.skinned)
					continue;
				const Affine toWorld = place * lm.bindWorld[size_t(item.node)];
				const Mat33 back = transpose(toWorld.rotation);
				for (auto& v : item.vertices)
					if (const float drop = drops[n++]; drop != 0)
						v.position = v.position + back * Vec3{ 0, 0, -drop / toWorld.scale };
			}
			auto& slot = models[key];
			if (!slot)
			{
				slot = std::make_unique<LoadedModel>();
				LoadedModel& copy = *slot;
				if (const auto loc = assets.locate(makeAssetKey(nif)))
				{
					copy.model = std::move(sunk);
					copy.gpu = renderer.upload(copy.model, assets, *loc);
					copy.bindLocals = lm.bindLocals;
					copy.bindWorld = lm.bindWorld;
					copy.bindVisible = lm.bindVisible;
					copy.bounds = lm.bounds;
					copy.spread = lm.spread;
					copy.top = lm.top;
					copy.ok = true;
				}
			}
			return slot->ok ? slot.get() : &lm;
		}

		void buildFeatures()
		{
			features.clear();
			const int W = map.width, H = map.height;
			const auto featureArt = [&](int f) -> const FeatureArt* { return f >= 0 && size_t(f) < map.features.size() ? &map.features[size_t(f)] : nullptr; };
			const auto findPiece = [](const std::vector<FeatureArt::Piece>& pieces, int mask) -> const FeatureArt::Piece* {
				for (const auto& p : pieces)
					if (p.connections == mask)
						return &p;
				return nullptr;
			};
			// (a piece stands on the ground, or at `at.z` where that is higher: the water's level 0)
			constexpr float kOnGround = -std::numeric_limits<float>::infinity();
			const auto add = [&](const FeatureArt& art, const FeatureArt::Piece& piece, Vec3 at, uint32_t h) {
				if (piece.models.empty())
					return;
				const auto& [nif, rotation] = piece.models[h % piece.models.size()];
				// Some pieces are textures laid on the terrain (flood plains): not drawn yet.
				if (!toLowerAscii(nif).ends_with(".nif"))
					return;
				if (LoadedModel* lm = model(nif, {}))
				{
					const float groundZ = ground(at.x, at.y);
					// A model whose ground is a bowl under its own water (the oasis) lies on the
					// terrain, point by point, its bowl's bottom on it. Seen in Wine: the whole of
					// the oasis's pond shows through its water. Standing at the height of the
					// plot's middle, the bowl lay under the terrain wherever that rose, and all
					// of its middle did.
					if (lm->sunk < 0 && at.z <= groundZ)
					{
						Instance inst = placeStatic(lm, placement({ at.x, at.y, -lm->sunk * art.scale }, -float(rotation) * std::numbers::pi_v<float> / 2, art.scale));
						inst.center.z += groundZ;
						inst.onGround = true;
						features.push_back(std::move(inst));
						return;
					}
					at.z = std::max(groundZ, at.z);
					const Affine place = placement(at, -float(rotation) * std::numbers::pi_v<float> / 2, art.scale);
					features.push_back(placeStatic(art.tiling == FeatureArt::Tiling::HalfTiling ? iceOverLand(*lm, nif, place) : lm, place));
				}
			};

			// Trees and ice tile by plot corners: each corner takes the piece for the plots
			// around it that have the feature. (The original grows no trees on water: a forest
			// or jungle on a water plot isn't drawn, while ice, fallout and the others are.)
			const auto shownFeature = [&](const PlotView* p) {
				if (!p)
					return -1;
				const FeatureArt* art = featureArt(p->feature);
				return art && art->tiling == FeatureArt::Tiling::Trees && p->water ? -1 : p->feature;
			};
			// Hexagons. Trees: the whole world laid out with the piece for a corner all of whose four
			// plots have the feature (a plot square of trees), square by square wherever a plot with
			// the feature is near; each tree then stays only where the ground is its feature's
			// (cutTrees: the plot round the tree's place, with the plots' shapes bent as the ground's
			// are, thinned out towards open land). So woods grow together over the plots' sides and
			// end raggedly, and no hexagon shows.
			if (hex())
			{
				const int squaresX = map.wrapX ? W : int(std::ceil(worldW() / S())), squaresY = int(std::ceil(worldH() / S()));
				for (int j = 0; j < squaresY; ++j)
					for (int i = 0; i < squaresX; ++i)
					{
						const Vec3 c{ (float(i) + 0.5f) * S(), (float(j) + 0.5f) * S(), 0 };
						const auto [ox, oy] = grid().plotAt(c.x, c.y);
						std::array<std::pair<int, int>, 8> around;
						const int count = grid().neighbours(ox, oy, around);
						around[size_t(count)] = { ox, oy };
						int done[8], dones = 0;
						for (int k = count; k >= 0; --k)
						{
							const PlotView* q = map.plot(around[size_t(k)].first, around[size_t(k)].second);
							const int f = shownFeature(q);
							const FeatureArt* art = featureArt(f);
							if (!art || art->tiling != FeatureArt::Tiling::Trees || art->varieties.empty() || std::find(done, done + dones, f) != done + dones)
								continue;
							done[dones++] = f;
							const auto& pieces = art->varieties[std::min<size_t>(q->featureVariety, art->varieties.size() - 1)];
							const auto* piece = findPiece(pieces, kNorthWest | kNorthEast | kSouthEast | kSouthWest);
							if (!piece)
								continue;
							const size_t before = features.size();
							add(*art, *piece, { c.x, c.y, kOnGround }, hash(i, j, f));
							const PlotView* own = map.plot(ox, oy);
							for (size_t n = before; n < features.size(); ++n)
								features[n].plot = own ? (ox % W + W) % W + oy * W : -1, features[n].hexFeature = f;
						}
					}
				// Ice (the pieces that tile by plot corners and are no trees): each hexagon taken as a
				// brick of two by two cells, half a plot wide and half a row high, and the corner
				// pieces laid on the cells' corners at that size. The ice of neighbouring plots joins,
				// and its edge has the pieces' own broken shapes.
				const float cellW = 0.5f * S(), cellH = 0.5f * hex::kRowPitch * S(), south = (hex::kRadius - hex::kRowPitch * 0.5f) * S();
				const auto cellFeature = [&](int u, int v) -> std::pair<int, const PlotView*> {
					if (v < 0 || v >= 2 * H)
						return { -1, nullptr };
					const int y = v / 2;
					int u0 = u - (y & 1);
					if (map.wrapX)
						u0 = (u0 % (2 * W) + 2 * W) % (2 * W);
					if (u0 < 0 || u0 >= 2 * W)
						return { -1, nullptr };
					const PlotView* q = map.plot(u0 / 2, y);
					const FeatureArt* art = featureArt(shownFeature(q));
					return { art && art->tiling == FeatureArt::Tiling::HalfTiling ? q->feature : -1, q };
				};
				const int cellsX = map.wrapX ? 2 * W : 2 * W + 2;
				for (int cv = 0; cv <= 2 * H; ++cv)
					for (int cu = 0; cu < cellsX; ++cu)
					{
						const std::pair<int, const PlotView*> around[4] = { cellFeature(cu - 1, cv), cellFeature(cu, cv), cellFeature(cu, cv - 1), cellFeature(cu - 1, cv - 1) };
						const int bits[4] = { kNorthWest, kNorthEast, kSouthEast, kSouthWest };
						int done[4] = { -1, -1, -1, -1 };
						for (int k = 0; k < 4; ++k)
						{
							const int f = around[k].first;
							const FeatureArt* art = featureArt(f);
							if (f < 0 || !art || art->varieties.empty() || std::find(std::begin(done), std::end(done), f) != std::end(done))
								continue;
							done[k] = f;
							int mask = 0;
							for (int n = 0; n < 4; ++n)
								if (around[n].first == f)
									mask |= bits[n];
							const auto* piece = findPiece(art->varieties[std::min<size_t>(around[k].second->featureVariety, art->varieties.size() - 1)], mask);
							if (!piece || piece->models.empty())
								continue;
							const auto& [nif, rotation] = piece->models[hash(cu, cv, f) % piece->models.size()];
							LoadedModel* lm = toLowerAscii(nif).ends_with(".nif") ? model(nif, {}) : nullptr;
							if (!lm)
								continue;
							Vec3 at{ float(cu) * cellW, south + float(cv) * cellH, 0 };
							at.z = ground(at.x, at.y);
							Affine place = placement(at, -float(rotation) * std::numbers::pi_v<float> / 2, art->scale * 0.5f);
							for (float& value : place.rotation.m[1])
								value *= hex::kRowPitch; // (a cell is that much lower than it is wide)
							for (float& value : place.rotation.m[2])
								value *= 2; // (as thick as on squares)
							features.push_back(placeStatic(iceOverLand(*lm, nif, place), place));
							features.back().plot = int(around[k].second - map.plots.data());
						}
					}
			}
			const int cornersX = map.wrapX ? W : W + 1, cornersY = map.wrapY ? H : H + 1;
			for (int cy = 0; cy < cornersY && !hex(); ++cy)
				for (int cx = 0; cx < cornersX; ++cx)
				{
					const PlotView* around[4] = { map.plot(cx - 1, cy), map.plot(cx, cy), map.plot(cx, cy - 1), map.plot(cx - 1, cy - 1) };
					const int bits[4] = { kNorthWest, kNorthEast, kSouthEast, kSouthWest };
					int done[4] = { -1, -1, -1, -1 };
					for (int k = 0; k < 4; ++k)
					{
						const int f = shownFeature(around[k]);
						const FeatureArt* art = featureArt(f);
						if (!art || (art->tiling != FeatureArt::Tiling::Trees && art->tiling != FeatureArt::Tiling::HalfTiling) ||
							std::find(std::begin(done), std::end(done), f) != std::end(done))
							continue;
						done[k] = f;
						int mask = 0;
						for (int j = 0; j < 4; ++j)
							if (shownFeature(around[j]) == f)
								mask |= bits[j];
						if (art->varieties.empty())
							continue;
						const size_t variety = std::min<size_t>(around[k]->featureVariety, art->varieties.size() - 1);
						if (const auto* piece = findPiece(art->varieties[variety], mask))
							add(*art, *piece, { float(cx) * S(), float(cy) * S(), kOnGround }, hash(cx, cy, f));
					}
				}
			// The others stand in their plot.
			for (int y = 0; y < H; ++y)
				for (int x = 0; x < W; ++x)
				{
					const PlotView& p = map.plots[size_t(x) + size_t(y) * W];
					const FeatureArt* art = featureArt(p.feature);
					if (!art || art->tiling == FeatureArt::Tiling::Trees || art->tiling == FeatureArt::Tiling::HalfTiling || art->varieties.empty())
						continue;
					const auto& pieces = art->varieties[std::min<size_t>(p.featureVariety, art->varieties.size() - 1)];
					const auto* piece = findPiece(pieces, 0);
					if (!piece && !pieces.empty())
						piece = &pieces.front();
					// (on a water plot it stands on the water, at the level of the original's plot point
					// there: an oasis's pool and sand over the sea, not under it on the sea floor)
					if (piece)
						add(*art, *piece, { centre(x, y).x, centre(x, y).y, p.water ? 0.0f : kOnGround }, hash(x, y, p.feature));
				}
		}

		// A model of the snapshot standing at a point, animated when it has an idle animation.
		// Draped: its heights over the terrain under each of its points, as roads are (a land
		// resource: its fields would sink under the slope of a hill beside it). Not a model with
		// skinned figures (cows, horses, deer): they stand upright.
		void addDecor(int index, Vec3 at, float yaw, uint32_t h, int state = 0, bool draped = false)
		{
			if (index < 0 || size_t(index) >= map.models.size())
				return;
			const ModelArt& art = map.models[size_t(index)];
			LoadedModel* lm = model(art.nif, art.kfm);
			if (!lm)
				return;
			if (std::ranges::any_of(lm->model.items, [](const scene::DrawItem& item) { return item.skinned; }))
				draped = false;
			const float groundZ = ground(at.x, at.y);
			at.z = draped ? 4.0f : groundZ; // (draped: a little over it: low leaves, a wheat field's, are not lost in the terrain's bumps)
			const anim::Sequence* sequence = state >= 1 && state <= 3 && lm->states[state - 1] ? &*lm->states[state - 1] : nullptr;
			if (draped && !lm->idle && !sequence)
			{
				Instance inst;
				inst.model = lm;
				inst.place = placement(at, yaw, art.scale);
				inst.world.resize(lm->bindWorld.size());
				for (size_t i = 0; i < inst.world.size(); ++i)
					inst.world[i] = inst.place * lm->bindWorld[i];
				inst.center = inst.place.point(lm->bounds.center()) + Vec3{ 0, 0, groundZ };
				inst.radius = lm->bounds.radius() * art.scale + 1;
				inst.onGround = true;
				decor.push_back(std::move(inst));
				return;
			}
			if (!lm->idle && !sequence)
			{
				decor.push_back(placeStatic(lm, placement(at, yaw, art.scale)));
				return;
			}
			Instance inst;
			inst.model = lm;
			inst.place = placement(at, yaw, art.scale);
			inst.center = inst.place.point(lm->bounds.center()) + Vec3{ 0, 0, draped ? groundZ : 0 };
			inst.radius = lm->bounds.radius() * art.scale + 1;
			inst.animated = true;
			inst.onGround = draped;
			inst.sequence = sequence;
			inst.phase = unitFloat(h) * 10;
			decor.push_back(std::move(inst));
		}

		// What the plot LSystem lays out on a plot: models standing, and nodes of models (a
		// farm's crops) laid on the ground, each over the one before it.
		void addLayout(const std::vector<PlotPiece>& pieces, Vec3 center, uint32_t h, int state = 0)
		{
			float lift = 0.5f;
			for (const PlotPiece& piece : pieces)
			{
				// (hexagons: the layouts are for a square plot, whose corners lie outside the hexagon.
				// A piece that stands there, a house, is moved in to the hexagon's side; one laid
				// on the ground, a field, is left out if it reaches over a side: below.)
				// (how far a point, in plots from the plot's middle, is towards the nearest side: 0.5 on it)
				const auto towardsSide = [](float qx, float qy) {
					float out = 0;
					for (int k = 0; k < 6; ++k)
					{
						const float bearing = float(30 + 60 * k) * std::numbers::pi_v<float> / 180;
						out = std::max(out, qx * std::sin(bearing) + qy * std::cos(bearing));
					}
					return out;
				};
				// (and the whole layout is kLayoutScale of its size, fields too: a square of that
				// size all but fits in the hexagon, so a farm keeps its fields)
				constexpr float kLayoutScale = 0.8f;
				float px = piece.x * (hex() ? kLayoutScale : 1.0f), py = piece.y * (hex() ? kLayoutScale : 1.0f);
				if (hex() && (piece.node.empty() || piece.standing))
					if (const float out = towardsSide(px, py); out > 0.46f)
						px *= 0.46f / out, py *= 0.46f / out;
				const Vec3 at{ center.x + px * S(), center.y + py * S(), 0 };
				if (piece.cut > 0 && !(piece.standing && !piece.node.empty()))
					layoutCuts.push_back({ at, piece.cut * S() });
				if (piece.node.empty())
				{
					const size_t before = decor.size();
					addDecor(piece.model, at, piece.yaw, h++, state);
					for (size_t i = before; i < decor.size(); ++i)
						decor[i].clearsPatch = true, decor[i].bonus = piece.partOfBonus;
					continue;
				}
				if (piece.model < 0 || size_t(piece.model) >= map.models.size())
					continue;
				const ModelArt& art = map.models[size_t(piece.model)];
				LoadedModel* lm = model(art.nif, {});
				if (!lm)
					continue;
				buildParts(*lm);
				const auto part = std::ranges::find_if(lm->parts, [&](const LoadedModel::Part& p) {
					return toLowerAscii(lm->model.nodes[size_t(p.node)].name) == toLowerAscii(piece.node);
				});
				if (part == lm->parts.end())
					continue;
				if (piece.standing)
				{
					// (a house of a city file: stands on the ground, as the city's own houses)
					const Vec3 middle = part->bounds.center();
					// (bCutTrees: the trees go as far as the piece itself reaches, which is more than
					// its lot: a 2x2 lot is 30 units, the silk piece on it 88 by 68 in its file, at
					// Scale 0.6. The size is not documented: worked out from Wine, where with the
					// same number of pieces (the original's own log) a dye plantation on jungle keeps
					// about 12 of the plot's 34 trees, a silk one on forest about 9 of 36; with the
					// lot's half diagonal ours kept about 22 on both, with this about 14 and 16.
					// wine-plantation-top/top46-dye.png, top46-silk.png, top46-spices.png)
					// (and kTreeCutReach further, as a model's sphere: over silk, dye, spices and sugar
					// without an improvement in jungle and forest the open ground a plot is 0.08 off
					// the original's without it, 0.02 to 0.04 with it, 0.05 to 0.09 with twice it.
					// wine-night-treecut/tj-b.png)
					if (piece.cut > 0)
						layoutCuts.push_back({ at, part->bounds.empty() ? piece.cut * S() :
							std::hypot(part->bounds.max.x - part->bounds.min.x, part->bounds.max.y - part->bounds.min.y) / 2 * art.scale + kTreeCutReach });
					decor.push_back(placeStatic(lm, placement({ at.x, at.y, ground(at.x, at.y) }, piece.yaw, art.scale),
						translation({ -middle.x, -middle.y, 0 }), &part->visible, &part->bounds));
					// (szForceContourNode: that node of the piece is contour geometry, which the
					// original draws with ContourShader.fx: the texture by the fog of war, no
					// light ("vOut.Diff.rgb = 1.0f;//ComputeCiv4Lighting"). Seen in Wine: sugar
					// cane without an improvement is light green all over, ours lit it nearly
					// black: wine-night-treecut/sugar-close.png)
					if (!piece.contourNode.empty())
					{
						Instance& inst = decor.back();
						const std::string wanted = toLowerAscii(piece.contourNode);
						for (size_t k = 0; k < lm->model.items.size(); ++k)
						{
							bool under = false;
							for (int n = lm->model.items[k].node; n >= 0 && !under; n = lm->model.nodes[size_t(n)].parent)
								under = part->visible.size() > size_t(n) && part->visible[size_t(n)] && toLowerAscii(lm->model.nodes[size_t(n)].name) == wanted;
							if (!under)
								continue;
							if (inst.materials.empty())
								for (const auto& i : lm->model.items)
									inst.materials.push_back(i.material);
							scene::Material& m = inst.materials[k];
							m.lightingMode = 0;
							m.vertexColorMode = 0;
							m.emissive = { 1, 1, 1 };
						}
					}
					continue;
				}
				// (the node stands somewhere in its file: moved to the middle of the plot's piece)
				const Vec3 origin = lm->bindWorld[size_t(part->node)].translation;
				Instance inst;
				inst.model = lm;
				inst.place = placement({ at.x, at.y, lift }, piece.yaw, art.scale * (hex() ? kLayoutScale : 1.0f)) * translation({ -origin.x, -origin.y, 0 });
				if (hex() && !part->bounds.empty())
				{
					// (hexagons: a field whose corner would lie more than kOver of a plot beyond a side)
					constexpr float kOver = 0.06f;
					float out = 0;
					for (const float bx : { part->bounds.min.x, part->bounds.max.x })
						for (const float by : { part->bounds.min.y, part->bounds.max.y })
						{
							const Vec3 w = inst.place.point({ bx, by, 0 });
							out = std::max(out, towardsSide((w.x - center.x) / S(), (w.y - center.y) / S()));
						}
					if (out > 0.5f + kOver)
						continue;
				}
				inst.world.resize(lm->bindWorld.size());
				for (size_t i = 0; i < inst.world.size(); ++i)
					inst.world[i] = inst.place * lm->bindWorld[i];
				inst.visible = part->visible;
				inst.center = { at.x, at.y, ground(at.x, at.y) };
				inst.radius = part->bounds.radius() * art.scale + 0.2f * S();
				inst.onGround = true;
				inst.laid = true; // (the original: a farm's crops tinted by the border, as the ground)
				decor.push_back(std::move(inst));
				lift += 0.1f;
			}
		}

		// A piece laid on the terrain (roads, rivers): heights over it, a little above it
		// against z-fighting; turned clockwise.
		void addOnGround(const std::string& nif, Vec3 at, int degrees, float lift, bool route = false)
		{
			LoadedModel* lm = model(nif, {});
			if (!lm)
				return;
			Instance inst;
			inst.model = lm;
			inst.place = placement({ at.x, at.y, lift }, -float(degrees) * std::numbers::pi_v<float> / 180, 1);
			inst.world.resize(lm->bindWorld.size());
			for (size_t i = 0; i < inst.world.size(); ++i)
				inst.world[i] = inst.place * lm->bindWorld[i];
			inst.center = { at.x, at.y, ground(at.x, at.y) };
			inst.radius = lm->bounds.radius() + 0.2f * S();
			inst.onGround = true;
			inst.route = route;
			inst.laid = true;
			decor.push_back(std::move(inst));
		}

		// (bentRoute's copies: where each one's road is half way along, in the copy's own space)
		std::unordered_map<const LoadedModel*, Vec3> routeJoint;

		void addLaid(LoadedModel* lm, Vec3 at, int degrees, float lift, bool route)
		{
			Instance inst;
			inst.model = lm;
			inst.place = placement({ at.x, at.y, lift }, -float(degrees) * std::numbers::pi_v<float> / 180, 1);
			inst.world.resize(lm->bindWorld.size());
			for (size_t i = 0; i < inst.world.size(); ++i)
				inst.world[i] = inst.place * lm->bindWorld[i];
			inst.center = { at.x, at.y, ground(at.x, at.y) };
			inst.radius = lm->bounds.radius() + 0.2f * S();
			inst.onGround = true;
			inst.route = route;
			inst.laid = true;
			decor.push_back(std::move(inst));
		}

		// Hexagons: a straight route piece (from the plot's south side's middle through its middle
		// to the north side's) bent into the curve from the middle of the north-east side (30
		// degrees clockwise from north) to that of the side `turn` degrees further round (60, 120
		// or 180: straight through), the plot's middle the curve's control point: every point of
		// the piece as far along the curve as it was along the piece, as far to its side. The
		// piece's own shapes, cross-section and textures. A copy, kept.
		LoadedModel* bentRoute(LoadedModel& lm, const std::string& nif, int turn)
		{
			auto& slot = models["bent-route|" + makeAssetKey(nif) + '|' + std::to_string(turn)];
			if (slot)
				return slot->ok ? slot.get() : nullptr;
			slot = std::make_unique<LoadedModel>();
			LoadedModel& copy = *slot;
			const auto loc = assets.locate(makeAssetKey(nif));
			if (!loc)
				return nullptr;
			const float half = S() / 2, pi = std::numbers::pi_v<float>;
			const float a0 = 30 * pi / 180, a1 = float(30 + turn) * pi / 180;
			const float m1x = half * std::sin(a0), m1y = half * std::cos(a0), m2x = half * std::sin(a1), m2y = half * std::cos(a1);
			// The piece's own meander is taken out first (a bent road with it has kinks, and a
			// junction's arms would not know where the road is): the road's middle at each of
			// kBins stretches along the piece, the mean of the points there, smoothed.
			constexpr int kBins = 24;
			constexpr float kMeanderKept = 0.7f;
			float middle[kBins] = {};
			int counted[kBins] = {};
			const auto bin = [&](float y) { return std::clamp(int((y + half) / (2 * half) * kBins), 0, kBins - 1); };
			for (const auto& item : lm.model.items)
				if (item.node >= 0 && !item.skinned && size_t(item.node) < lm.bindWorld.size())
					for (const auto& v : item.vertices)
					{
						const Vec3 w = lm.bindWorld[size_t(item.node)].point(v.position);
						middle[bin(w.y)] += w.x, ++counted[bin(w.y)];
					}
			for (int k = 0; k < kBins; ++k)
				middle[k] = counted[k] ? middle[k] / float(counted[k]) : 0;
			for (int k = 0; k < kBins; ++k) // (a stretch without points: its neighbours')
				if (!counted[k])
					for (int n = 1; n < kBins; ++n)
						if (k - n >= 0 && counted[k - n]) { middle[k] = middle[k - n]; break; }
						else if (k + n < kBins && counted[k + n]) { middle[k] = middle[k + n]; break; }
			const auto meander = [&](float y) {
				const float at = std::clamp((y + half) / (2 * half) * kBins - 0.5f, 0.0f, float(kBins - 1));
				const int k = std::min(int(at), kBins - 2);
				// (nothing at the ends: there the road meets the neighbour's)
				const float ends = std::clamp(std::min(y + half, half - y) / (0.15f * half), 0.0f, 1.0f);
				return (middle[k] + (middle[k + 1] - middle[k]) * (at - float(k))) * ends;
			};
			scene::Model bent = lm.model;
			for (auto& item : bent.items)
			{
				if (item.node < 0 || item.skinned || size_t(item.node) >= lm.bindWorld.size())
					continue;
				const Affine& toModel = lm.bindWorld[size_t(item.node)];
				const Mat33 back = transpose(toModel.rotation);
				for (auto& v : item.vertices)
				{
					Vec3 w = toModel.point(v.position);
					w.x -= (1 - kMeanderKept) * meander(w.y);
					const float t = std::clamp((w.y + half) / (2 * half), 0.0f, 1.0f), u = 1 - t;
					float tx = -2 * u * m1x + 2 * t * m2x, ty = -2 * u * m1y + 2 * t * m2y;
					const float len = std::max(std::hypot(tx, ty), 1e-4f);
					tx /= len, ty /= len;
					// (past its ends: straight on)
					const float over = (w.y + half) - t * 2 * half;
					const Vec3 moved{ u * u * m1x + t * t * m2x + tx * over + ty * w.x, u * u * m1y + t * t * m2y + ty * over - tx * w.x, w.z };
					v.position = back * ((moved - toModel.translation) * (1 / toModel.scale));
					const Vec3 n = toModel.vector(v.normal);
					// (the normal turned as the road is: from north to the curve's direction)
					v.normal = back * Vec3{ n.x * ty + n.y * tx, -n.x * tx + n.y * ty, n.z };
				}
			}
			// (where the road is half way along: the piece's own meander takes it off the curve)
			Vec3 sum{};
			int points = 0;
			for (float within = 0.04f; points == 0 && within < 0.6f; within *= 2)
				for (const auto& item : lm.model.items)
				{
					if (item.node < 0 || item.skinned || size_t(item.node) >= lm.bindWorld.size())
						continue;
					const auto& out = bent.items[size_t(&item - lm.model.items.data())];
					for (size_t v = 0; v < item.vertices.size(); ++v)
						if (const Vec3 w = lm.bindWorld[size_t(item.node)].point(item.vertices[v].position); std::abs(w.y) <= within * half)
							sum = sum + lm.bindWorld[size_t(item.node)].point(out.vertices[v].position), ++points;
				}
			routeJoint[&copy] = points ? Vec3{ sum.x / float(points), sum.y / float(points), 0 } : Vec3{ 0.25f * (m1x + m2x), 0.25f * (m1y + m2y), 0 };
			copy.model = std::move(bent);
			copy.gpu = renderer.upload(copy.model, assets, *loc);
			copy.bindLocals = lm.bindLocals;
			copy.bindWorld = lm.bindWorld;
			copy.bindVisible = lm.bindVisible;
			copy.bounds = lm.bounds;
			copy.spread = lm.spread;
			copy.top = lm.top;
			copy.ok = true;
			return &copy;
		}

		// Hexagons: the one-armed route piece (from the plot's middle to its north side's middle once
		// turned by `degrees`) as a branch off a bentRoute curve: from where that curve's road is
		// half way along (routeJoint) to the middle of the side `side` degrees clockwise from the
		// curve's first side (the north-east one), which it reaches square to the side, as the
		// neighbour's route leaves it. A copy, kept.
		LoadedModel* branchArm(LoadedModel& lm, const std::string& nif, int degrees, const LoadedModel& curve, const std::string& curveNif, int turn, int side)
		{
			auto& slot = models["branch-arm|" + makeAssetKey(nif) + '|' + std::to_string(degrees) + '|' + makeAssetKey(curveNif) + '|' + std::to_string(turn) + '|' + std::to_string(side)];
			if (slot)
				return slot->ok ? slot.get() : nullptr;
			slot = std::make_unique<LoadedModel>();
			LoadedModel& copy = *slot;
			const auto loc = assets.locate(makeAssetKey(nif));
			const auto joint = routeJoint.find(&curve);
			if (!loc || joint == routeJoint.end())
				return nullptr;
			const float half = S() / 2, pi = std::numbers::pi_v<float>;
			const float bearing = float(30 + side) * pi / 180;
			const float ex = half * std::sin(bearing), ey = half * std::cos(bearing);
			const float jx = joint->second.x, jy = joint->second.y;
			// (a curve from the joint to the side's middle, its last part along the line from the plot's middle)
			const float cx = ex * 0.45f, cy = ey * 0.45f;
			// (the piece is turned clockwise by `degrees` to point north: its own arm runs this way from the plot's middle)
			const float own = -float(degrees) * pi / 180, ox = std::sin(own), oy = std::cos(own);
			scene::Model bent = lm.model;
			for (auto& item : bent.items)
			{
				if (item.node < 0 || item.skinned || size_t(item.node) >= lm.bindWorld.size())
					continue;
				const Affine& toModel = lm.bindWorld[size_t(item.node)];
				const Mat33 back = transpose(toModel.rotation);
				for (auto& v : item.vertices)
				{
					const Vec3 w = toModel.point(v.position);
					// (along its arm and to its right)
					const float along = w.x * ox + w.y * oy, right = w.x * oy - w.y * ox;
					const float t = std::clamp(along / half, 0.0f, 1.0f), u = 1 - t;
					float tx = 2 * u * (cx - jx) + 2 * t * (ex - cx), ty = 2 * u * (cy - jy) + 2 * t * (ey - cy);
					const float len = std::max(std::hypot(tx, ty), 1e-4f);
					tx /= len, ty /= len;
					const float over = along - t * half;
					const Vec3 moved{ u * u * jx + 2 * u * t * cx + t * t * ex + tx * over + ty * right, u * u * jy + 2 * u * t * cy + t * t * ey + ty * over - tx * right, w.z };
					v.position = back * ((moved - toModel.translation) * (1 / toModel.scale));
				}
			}
			copy.model = std::move(bent);
			copy.gpu = renderer.upload(copy.model, assets, *loc);
			copy.bindLocals = lm.bindLocals;
			copy.bindWorld = lm.bindWorld;
			copy.bindVisible = lm.bindVisible;
			copy.bounds = lm.bounds;
			copy.spread = lm.spread;
			copy.top = lm.top;
			copy.ok = true;
			return &copy;
		}

		// Rivers run along plot edges: at every plot corner the piece for the edges from it
		// that have river. Where one ends, by where it flows to: its mouth is a delta, a fan of
		// water, at the sea, a lake or in the middle of the land; its start dry branches, also right
		// at a lake (both seen in the original on Windows, with rivers flowing all four ways).
		void addRivers()
		{
			// (hexagons: the corner pieces, four arms at right angles, do not fit: the terrain's
			// shader draws the rivers along the sides, hexTerrain)
			if (hex())
			{
				cornerRiver.clear();
				buildHexRivers();
				return;
			}
			const auto south = [&](int x, int y) { const PlotView* q = map.plot(x, y); return q && q->riverSouth; };
			const auto east = [&](int x, int y) { const PlotView* q = map.plot(x, y); return q && q->riverEast; };
			const auto water = [&](int x, int y) { const PlotView* q = map.plot(x, y); return q && q->water; };
			const int cornersX = map.wrapX ? map.width : map.width + 1, cornersY = map.wrapY ? map.height : map.height + 1;
			// (which piece lies at each corner, for the culture borders' tiles there)
			std::vector<std::pair<int16_t, int16_t>> pieces(size_t(cornersX) * cornersY, { int16_t(-1), int16_t(0) });
			for (int cy = 0; cy < cornersY; ++cy)
				for (int cx = 0; cx < cornersX; ++cx)
				{
					// The plots around corner (cx, cy): north-east is (cx, cy).
					const int mask = (east(cx - 1, cy) ? 1 << 0 : 0) | (south(cx, cy) ? 1 << 2 : 0) | (east(cx - 1, cy - 1) ? 1 << 4 : 0) |
						(south(cx - 1, cy) ? 1 << 6 : 0);
					if (!mask)
						continue;
					const bool end = (mask & (mask - 1)) == 0;
					const bool coast = water(cx - 1, cy) || water(cx, cy) || water(cx, cy - 1) || water(cx - 1, cy - 1);
					// (which way the one river here flows, where it ends: 1 to this corner, 0 from it)
					int mouth = -1;
					if (end)
					{
						const auto flow = [&](int x, int y, bool along, int towards) {
							const PlotView* q = map.plot(x, y);
							const int f = q ? (along ? q->riverSouthFlow : q->riverEastFlow) : -1;
							return f < 0 ? -1 : int(f == towards);
						};
						// (CardinalDirectionTypes: 0 north, 1 east, 2 south, 3 west)
						mouth = mask == 1 << 0 ? flow(cx - 1, cy, false, 2) : mask == 1 << 2 ? flow(cx, cy, true, 3)
							: mask == 1 << 4 ? flow(cx - 1, cy - 1, false, 0) : flow(cx - 1, cy, true, 1);
					}
					std::vector<std::pair<const RiverArt*, int>> fits, deltas;
					for (const RiverArt& r : map.rivers)
						for (const int degrees : r.rotations.empty() ? std::vector<int>{ 0 } : r.rotations)
							if (turned(r.connections, degrees) == mask)
								(r.delta == RiverArt::Delta::None ? fits : deltas).push_back({ &r, degrees });
					// A river reaching the coast flows out through a delta: the one whose rapids fan
					// out over the plots around the corner that are water. Those plots are the
					// corner's diagonals (DirectionTypes bits, turned as the connections are).
					// Unturned, a delta's river comes from the north: the straight one fans out
					// over both plots ahead, the clockwise one over the south-west one (to the
					// river's right), the counter-clockwise one over the south-east one; one at a
					// bend (two connections) over the plot outside the bend.
					if ((coast || mouth == 1) && mouth != 0 && !deltas.empty())
					{
						const int sea = (water(cx, cy) ? 1 << 1 : 0) | (water(cx, cy - 1) ? 1 << 3 : 0) | (water(cx - 1, cy - 1) ? 1 << 5 : 0) |
							(water(cx - 1, cy) ? 1 << 7 : 0);
						const auto fansOver = [&](const RiverArt& r) {
							if (r.connections == (1 << 0))
								return r.delta == RiverArt::Delta::Clockwise ? 1 << 5 : r.delta == RiverArt::Delta::CounterClockwise ? 1 << 3 : (1 << 3) | (1 << 5);
							int outside = 0;
							for (const int d : { 1, 3, 5, 7 })
								if (!(r.connections & (1 << (d - 1))) && !(r.connections & (1 << ((d + 1) % 8))))
									outside |= 1 << d;
							return outside;
						};
						std::pair<const RiverArt*, int> best{ nullptr, 0 };
						int bestFan = 0;
						for (const auto& d : deltas)
							if (const int fan = turned(fansOver(*d.first), d.second); fan && (fan & sea) == fan && std::popcount(unsigned(fan)) > bestFan)
								best = d, bestFan = std::popcount(unsigned(fan));
						if (best.first)
							fits = { best };
						else if (end)
						{
							// (the coast beside the river, not ahead of it: the straight one)
							const auto straight = std::ranges::find_if(deltas, [](const auto& d) { return d.first->delta == RiverArt::Delta::Straight; });
							fits = { straight != deltas.end() ? *straight : deltas.front() };
						}
					}
					if (fits.empty())
						continue;
					const auto& [r, degrees] = fits[hash(cx, cy, 31) % fits.size()];
					addOnGround(r->nif, { float(cx) * S(), float(cy) * S(), 0 }, degrees, 0.8f);
					pieces[size_t(cy) * cornersX + cx] = { int16_t(r - map.rivers.data()), int16_t(degrees) };
				}
			if (pieces != cornerRiver)
			{
				cornerRiver = std::move(pieces);
				cornerRiverChanged = true;
			}
		}

		// ---- Hexagons: the rivers as ribbons along the hexagons' sides ----
		// The original's river art is corner pieces for four arms at right angles (AllRivers.dds: a
		// tile a piece). Here a river is a ribbon a plot wide that follows its sides from its source
		// to its mouth, round every corner in a curve (the three sides at a corner meet at 120
		// degrees), textured with the same art: the source piece's tile at its start (River00: the
		// dry branches), the straight pieces' tiles along it (River01, a tile a plot's length), to
		// the shore at the river's width (no delta piece: see buildHexRivers). Where one river
		// flows into another its ribbon bends into the other's and fades out. Laid on the ground as
		// the pieces are (their material).
		static constexpr int kRiverBins = 24;
		// A piece's texture coordinates from its model's x, y; and where its water runs: how far
		// east of the piece's middle line (model units, 180 a plot) at kRiverBins stretches from
		// its north end to its south end.
		struct HexRiverTile { float uv[2][3]; float centre[kRiverBins]; float widest = 0; }; // (widest: its water's greatest width, model units)
		struct HexRivers
		{
			std::unique_ptr<GpuModel> gpu;
			scene::Material material;
			uint64_t key = ~0ull;
			std::vector<std::vector<Vec3>> lines; // the rivers' middle lines (world), for the trees in them
		};
		HexRivers hexRivers;

		// The pieces' tiles: `connections` (DirectionTypes bits) and delta as CIV4RiverModelInfos has them.
		std::vector<HexRiverTile> hexRiverTiles(int connections, RiverArt::Delta delta, std::string* first = nullptr)
		{
			std::vector<HexRiverTile> tiles;
			for (const RiverArt& r : map.rivers)
			{
				if (r.connections != connections || r.delta != delta)
					continue;
				const LoadedModel* lm = model(r.nif, {});
				if (!lm || !lm->water || lm->water->corners.size() < 3)
					continue;
				// (the affine map of the first triangle that is one)
				const auto& c = lm->water->corners;
				const auto& t = lm->water->uvs;
				for (size_t i = 0; i + 2 < c.size(); i += 3)
				{
					const float ax = c[i + 1].x - c[i].x, ay = c[i + 1].y - c[i].y, bx = c[i + 2].x - c[i].x, by = c[i + 2].y - c[i].y;
					const float det = ax * by - ay * bx;
					if (std::abs(det) < 1e-3f)
						continue;
					HexRiverTile tile{};
					for (int k = 0; k < 2; ++k)
					{
						const float da = t[i + 1][size_t(k)] - t[i][size_t(k)], db = t[i + 2][size_t(k)] - t[i][size_t(k)];
						tile.uv[k][0] = (da * by - db * ay) / det;
						tile.uv[k][1] = (db * ax - da * bx) / det;
						tile.uv[k][2] = t[i][size_t(k)] - tile.uv[k][0] * c[i].x - tile.uv[k][1] * c[i].y;
					}
					if (lm->water->alpha && lm->water->width && lm->water->height)
					{
						float raw[kRiverBins];
						for (int bin = 0; bin < kRiverBins; ++bin)
						{
							const float my = 90 - 180 * (float(bin) + 0.5f) / kRiverBins;
							float sum = 0;
							int count = 0;
							for (float mx = -89; mx <= 89; mx += 1)
							{
								const float u = tile.uv[0][0] * mx + tile.uv[0][1] * my + tile.uv[0][2], v = tile.uv[1][0] * mx + tile.uv[1][1] * my + tile.uv[1][2];
								const int px = std::clamp(int(u * float(lm->water->width)), 0, int(lm->water->width) - 1);
								const int py = std::clamp(int(v * float(lm->water->height)), 0, int(lm->water->height) - 1);
								if ((*lm->water->alpha)[size_t(px) + size_t(py) * lm->water->width] == 2)
									sum += mx, ++count;
							}
							raw[bin] = count ? sum / float(count) : 0;
							tile.widest = std::max(tile.widest, float(count));
						}
						for (int bin = 0; bin < kRiverBins; ++bin)
							tile.centre[bin] = (raw[std::max(bin - 1, 0)] + 2 * raw[bin] + raw[std::min(bin + 1, kRiverBins - 1)]) / 4;
					}
					tiles.push_back(tile);
					if (first && first->empty())
						*first = r.nif;
					break;
				}
			}
			return tiles;
		}

		void buildHexRivers()
		{
			// (what the ribbons depend on: the sides with a river, their stored flow, the water)
			uint64_t key = 0xcbf29ce484222325ull ^ uint64_t(map.width) << 20 ^ uint64_t(map.height);
			bool any = false;
			for (const PlotView& p : map.plots)
			{
				const int sides = p.water ? 0 : hexRiverSides(p);
				any = any || sides;
				key = (key ^ uint64_t(sides | (p.water ? 8 : 0) | (uint8_t(p.riverEastFlow) & 7) << 4 | (uint8_t(p.riverSouthFlow) & 7) << 7)) * 0x100000001B3ull;
			}
			if (key == hexRivers.key)
				return;
			hexRivers = {};
			hexRivers.key = key;
			if (!any)
				return;
			std::string pieceNif;
			auto straights = hexRiverTiles(1 << 0 | 1 << 4, RiverArt::Delta::None, &pieceNif);
			// (not the straight pieces with a loop or a pool, water wider than a sixth of a plot:
			// they cannot be kept between the border's bank lines. Of the original's eight,
			// River01a, e and g.)
			if (std::ranges::any_of(straights, [](const HexRiverTile& t) { return t.widest <= 30; }))
				std::erase_if(straights, [](const HexRiverTile& t) { return t.widest > 30; });
			const auto sources = hexRiverTiles(1 << 4, RiverArt::Delta::None);
			const LoadedModel* piece = pieceNif.empty() ? nullptr : model(pieceNif, {});
			const auto location = assets.locate(makeAssetKey(pieceNif));
			if (straights.empty() || !piece || !piece->water || !location)
				return;

			// The corners (where three plots meet) and the sides with a river between them.
			struct Corner { std::vector<int> sides; bool water = false; int reach = 1 << 30; };
			struct Side { int from = -1, to = -1; float fx = 0, fy = 0, tx = 0, ty = 0; bool known = false, used = false; };
			std::vector<Corner> corners;
			std::vector<Side> sides;
			std::unordered_map<int64_t, int> cornerAt;
			const auto cornerOf = [&](hex::Point p, int x, int y, int k) {
				// (corners stand at half plots across and at half radii up)
				int64_t cx = std::llround(p.x * 2), cy = std::llround(p.y / (hex::kRadius / 2));
				if (map.wrapX)
					cx = ((cx % (2 * map.width)) + 2 * map.width) % (2 * map.width);
				const auto [it, added] = cornerAt.try_emplace(cx << 20 ^ cy, int(corners.size()));
				if (added)
				{
					Corner c;
					// (the plots round corner k: the plot and its neighbours across sides k - 1 and k)
					const auto wet = [&](std::pair<int, int> q) { const PlotView* v = map.plot(q.first, q.second); return v && v->water; };
					c.water = wet({ x, y }) || wet(grid().across(x, y, (k + 5) % 6)) || wet(grid().across(x, y, k % 6));
					corners.push_back(c);
				}
				return it->second;
			};
			for (int y = 0; y < map.height; ++y)
				for (int x = 0; x < map.width; ++x)
				{
					const PlotView& p = map.plots[size_t(x) + size_t(y) * size_t(map.width)];
					const int has = hexRiverSides(p);
					if (!has)
						continue;
					const auto c = hex::corners(x, y);
					// (own sides: east between corners 1 and 2, south-east 2 and 3, south-west 3 and 4)
					for (int s = 0; s < 3; ++s)
					{
						if (!(has & (1 << s)))
							continue;
						// (no river through water: a script's or a square map's flags may say so)
						if (const auto [ox, oy] = grid().across(x, y, s + 1); p.water && map.plot(ox, oy) && map.plot(ox, oy)->water)
							continue;
						int a = s + 1, b = s + 2; // (from a to b: clockwise, southwards on the east side)
						bool known = false;
						// (CardinalDirectionTypes: 0 north, 1 east, 2 south, 3 west; notes-core.md)
						if (s == 0 && (p.riverEastFlow == 0 || p.riverEastFlow == 2))
							known = true, p.riverEastFlow == 0 ? std::swap(a, b) : void();
						else if (s > 0 && (has & 6) == 6 && (p.riverSouthFlow == 1 || p.riverSouthFlow == 3))
							known = true, p.riverSouthFlow == 1 ? std::swap(a, b) : void(); // (eastwards: down the south-west side, up the south-east one)
						Side side;
						side.from = cornerOf(c[size_t(a)], x, y, a), side.to = cornerOf(c[size_t(b)], x, y, b);
						side.fx = c[size_t(a)].x, side.fy = c[size_t(a)].y, side.tx = c[size_t(b)].x, side.ty = c[size_t(b)].y;
						side.known = known;
						corners[size_t(side.from)].sides.push_back(int(sides.size()));
						corners[size_t(side.to)].sides.push_back(int(sides.size()));
						sides.push_back(side);
					}
				}
			const auto turn = [&](Side& s) { std::swap(s.from, s.to), std::swap(s.fx, s.tx), std::swap(s.fy, s.ty); };
			// The flow of the sides that store none: a river does not part, so at a corner with one
			// side left it flows away where nothing flows away yet, and to it otherwise; what is
			// still open flows towards the nearest water along the rivers.
			const auto settle = [&] {
				for (bool changed = true; changed;)
				{
					changed = false;
					for (size_t c = 0; c < corners.size(); ++c)
					{
						int open = -1, opens = 0, away = 0;
						for (const int s : corners[c].sides)
							if (!sides[size_t(s)].known)
								open = s, ++opens;
							else if (sides[size_t(s)].from == int(c))
								++away;
						if (opens != 1 || corners[c].sides.size() < 2)
							continue;
						Side& s = sides[size_t(open)];
						if ((s.from == int(c)) != (away == 0))
							turn(s);
						s.known = changed = true;
					}
				}
			};
			settle();
			{
				std::vector<int> queue;
				for (size_t c = 0; c < corners.size(); ++c)
					if (corners[c].water)
						corners[c].reach = 0, queue.push_back(int(c));
				for (size_t i = 0; i < queue.size(); ++i)
					for (const int s : corners[size_t(queue[i])].sides)
					{
						const int other = sides[size_t(s)].from == queue[i] ? sides[size_t(s)].to : sides[size_t(s)].from;
						if (corners[size_t(other)].reach > corners[size_t(queue[i])].reach + 1)
							corners[size_t(other)].reach = corners[size_t(queue[i])].reach + 1, queue.push_back(other);
					}
				for (Side& s : sides)
					if (!s.known)
					{
						if (corners[size_t(s.from)].reach < corners[size_t(s.to)].reach)
							turn(s);
						s.known = true;
						settle();
					}
			}

			// The rivers: from each source down its sides to where no side leads on (its mouth) or
			// the next one is another river's (it flows into that one).
			struct Chain { std::vector<std::array<float, 2>> at; bool source = true, joins = false, sea = false; uint32_t salt = 0; };
			std::vector<Chain> chains;
			const auto follow = [&](int first, bool source) {
				Chain chain;
				chain.source = source;
				chain.salt = hash(int(std::lround(sides[size_t(first)].fx * 2)), int(std::lround(sides[size_t(first)].fy * 8)), 57);
				float shift = 0;
				chain.at.push_back({ sides[size_t(first)].fx, sides[size_t(first)].fy });
				for (int s = first; s >= 0;)
				{
					Side& side = sides[size_t(s)];
					if (map.wrapX)
						shift = std::round((chain.at.back()[0] - side.fx) / float(map.width)) * float(map.width);
					chain.at.push_back({ side.tx + shift, side.ty });
					if (side.used)
					{
						chain.joins = true;
						break;
					}
					side.used = true;
					int next = -1;
					for (const int n : corners[size_t(side.to)].sides)
						if (n != s && sides[size_t(n)].from == side.to && (next < 0 || !sides[size_t(n)].used))
							next = n;
					if (next < 0)
						chain.sea = corners[size_t(side.to)].water;
					s = next;
				}
				chains.push_back(std::move(chain));
			};
			for (size_t c = 0; c < corners.size(); ++c)
			{
				const bool fed = std::ranges::any_of(corners[c].sides, [&](int s) { return sides[size_t(s)].to == int(c); });
				for (const int s : corners[c].sides)
					if (!fed && sides[size_t(s)].from == int(c) && !sides[size_t(s)].used)
						follow(s, true);
			}
			for (size_t s = 0; s < sides.size(); ++s)
				if (!sides[s].used)
					follow(int(s), false);

			// The ribbons.
			scene::Model m;
			m.nodes.push_back({ "HexRivers" });
			scene::DrawItem ribbon;
			ribbon.node = 0;
			const float lift = 0.8f; // (as the pieces: addRivers)
			// The chains' middle lines first: each ribbon gives way to the others' water.
			std::vector<std::vector<std::array<float, 2>>> lines;
			for (const Chain& chain : chains)
			{
				// The middle line: straight from the first corner to its side's middle, from side
				// middle to side middle in a curve round each corner between, straight to the last
				// corner; a river that joins another ends at that one's side's middle.
				std::vector<std::array<float, 2>> line;
				const auto& at = chain.at;
				const size_t n = at.size() - 1; // (its sides)
				const auto mid = [&](size_t i) { return std::array<float, 2>{ (at[i][0] + at[i + 1][0]) / 2, (at[i][1] + at[i + 1][1]) / 2 }; };
				line.push_back(at[0]);
				for (size_t i = 1; i < n; ++i)
				{
					const auto a = mid(i - 1), b = mid(i);
					for (int k = 0; k < 10; ++k)
					{
						const float t = float(k) / 10, u = 1 - t;
						line.push_back({ u * u * a[0] + 2 * u * t * at[i][0] + t * t * b[0], u * u * a[1] + 2 * u * t * at[i][1] + t * t * b[1] });
					}
				}
				line.push_back(mid(n - 1));
				if (!chain.joins)
					line.push_back(at[n]);
				// (where the ground takes the sides to run: its hexWarp undone, so that the river
				// lies in its bed, between its two plots' terrains, and ends at the shore; without
				// the warp's finest part, which would crumple the ribbon)
				for (auto& q : line)
				{
					const auto [bx, by] = hexBent(q[0], q[1]);
					q = { bx, by };
				}
				lines.push_back(std::move(line));
			}
			// (points every twentieth of a plot along them, by quarter-plot cell, with their chain)
			struct Near { float x, y; int chain; };
			std::unordered_map<int64_t, std::vector<Near>> nearby;
			const float around = map.wrapX ? float(map.width) : 0;
			const auto wrapped = [&](float x) { return around > 0 ? x - std::floor(x / around) * around : x; };
			const auto cell = [](float x, float y) { return int64_t(std::floor(x * 4)) << 24 ^ (int64_t(std::floor(y * 4)) & 0xFFFFFF); };
			for (size_t c = 0; c < lines.size(); ++c)
				for (size_t i = 1; i < lines[c].size(); ++i)
				{
					const auto a = lines[c][i - 1], b = lines[c][i];
					const int steps = std::max(1, int(std::ceil(std::hypot(b[0] - a[0], b[1] - a[1]) / 0.05f)));
					for (int k = 0; k <= steps; ++k)
					{
						const float t = float(k) / float(steps), x = wrapped(a[0] + (b[0] - a[0]) * t), y = a[1] + (b[1] - a[1]) * t;
						nearby[cell(x, y)].push_back({ x, y, int(c) });
					}
				}
			// (how far a point is from another chain's middle line; 1 if further than a quarter plot)
			const auto otherWater = [&](float x, float y, int own) {
				x = wrapped(x);
				float best = 1;
				for (int dy = -1; dy <= 1; ++dy)
					for (int dx = -1; dx <= 1; ++dx)
					{
						const float cx = around > 0 ? wrapped(x + 0.25f * float(dx)) : x + 0.25f * float(dx);
						if (const auto found = nearby.find(cell(cx, y + 0.25f * float(dy))); found != nearby.end())
							for (const Near& q : found->second)
								if (q.chain != own)
								{
									float ddx = std::abs(q.x - x);
									if (around > 0)
										ddx = std::min(ddx, around - ddx);
									best = std::min(best, std::hypot(ddx, q.y - y));
								}
					}
				return best;
			};
			for (size_t index = 0; index < chains.size(); ++index)
			{
				const Chain& chain = chains[index];
				const auto& line = lines[index];
				const size_t n = chain.at.size() - 1; // (its sides)
				float fadeFrom = -1;
				std::vector<float> along(line.size(), 0);
				for (size_t i = 1; i < line.size(); ++i)
					along[i] = along[i - 1] + std::hypot(line[i][0] - line[i - 1][0], line[i][1] - line[i - 1][1]);
				const float length = along.back();
				if (length < 0.05f)
					continue;
				if (chain.joins)
					fadeFrom = n >= 2 ? along[line.size() - 6] : 0; // (from the middle of its last curve)
				{
					std::vector<Vec3> world;
					for (const auto& p : line)
						world.push_back({ p[0] * S(), p[1] * S(), 0 });
					hexRivers.lines.push_back(std::move(world));
				}
				// (a point of the line and its direction; before its start and after its end straight on)
				const auto place = [&](float s) {
					size_t i = 1;
					while (i + 1 < line.size() && along[i] < s)
						++i;
					const float span = std::max(along[i] - along[i - 1], 1e-5f), f = (s - along[i - 1]) / span;
					return std::array<float, 2>{ line[i - 1][0] + (line[i][0] - line[i - 1][0]) * f, line[i - 1][1] + (line[i][1] - line[i - 1][1]) * f };
				};
				const auto point = [&](float s, float& dx, float& dy) {
					const auto before = place(s - 0.04f), after = place(s + 0.04f);
					const float len = std::max(std::hypot(after[0] - before[0], after[1] - before[1]), 1e-5f);
					dx = (after[0] - before[0]) / len, dy = (after[1] - before[1]) / len;
					return place(s);
				};
				// The tiles along it: the source's (from a quarter of its length before the first
				// corner), straight ones to the last corner. The source piece is laid a side long
				// and as much narrower (hex::kRadius of its size, growing to the river's own width
				// where the straight pieces take over): made for a square's side, at its own size it
				// took most of a river of three or four of a hexagon's shorter sides, which then
				// read as marsh. A river of one or two sides has none: it narrows to a point.
				struct Stretch { float from, to; const HexRiverTile* tile; float y0, y1; bool straight = false; };
				std::vector<Stretch> stretches;
				// (an end on dry land, far from any water: the river runs out in dry branches, the
				// source piece turned round. A mouth at water: the river runs into it at its own
				// width and fades there. The squares' delta piece is not laid: a plot wide, it
				// stood over the shore's bends as a patch of sand and water, and a short river
				// was fans from end to end.)
				constexpr float kSide = hex::kRadius;
				const bool fans = n > 2 && !sources.empty(), mouth = !chain.joins && chain.sea;
				const bool spring = chain.source && fans, sink = !chain.joins && !chain.sea && fans;
				const bool pointed = chain.source && !fans, pointedEnd = !chain.joins && !chain.sea && !fans;
				float begin = spring ? 0.75f * kSide : 0, end = sink ? length - 0.75f * kSide : length;
				if (end < begin)
					begin = end = std::clamp((begin + end) / 2, 0.0f, length);
				// (downstream is the tiles' south: the source piece's arm leaves it there, the delta's river comes from the north)
				if (spring)
					stretches.push_back({ -0.25f * kSide, begin, &sources[chain.salt % sources.size()], 90, -90 });
				const int count = end - begin > 0.2f ? std::max(1, int(std::lround(end - begin))) : 0;
				for (int k = 0; k < count; ++k)
					stretches.push_back({ begin + (end - begin) * float(k) / float(count), begin + (end - begin) * float(k + 1) / float(count),
						&straights[hash(int(chain.salt & 0xFFFF), k, 58) % straights.size()], 90, -90, true });
				if (!count && end > begin && !stretches.empty())
					stretches.back().to = end;
				else if (!count && end > begin)
					begin = end;
				if (sink)
					stretches.push_back({ end, length + 0.25f * kSide, &sources[(chain.salt >> 8) % sources.size()], -90, 90 });
				// (ground this much over the river's own is a slope, not its bed: the banks' sand
				// is not laid up it, where its texture would be drawn out into bands)
				const float slopeFrom = 0.02f * S(), slopeTo = 0.07f * S();
				static constexpr float kAcross[] = { -1, -0.6f, -0.36f, -0.18f, 0, 0.18f, 0.36f, 0.6f, 1 };
				constexpr int kWide = int(std::size(kAcross));
				for (const Stretch& st : stretches)
				{
					const int steps = std::max(2, int(std::ceil((st.to - st.from) / 0.06f)));
					const auto base = uint32_t(ribbon.vertices.size());
					for (int i = 0; i <= steps; ++i)
					{
						const float f = float(i) / float(steps), s = st.from + (st.to - st.from) * f;
						float dx = 0, dy = 0;
						const auto p = point(s, dx, dy);
						const float wide = 0.3f;
						// (the source piece's size across: see above)
						const float across = st.straight ? 1.0f : kSide + (1 - kSide) * smoother(st.y0 > 0 ? f : 1 - f);
						// (an end without a source piece: the river narrows to a point)
						const float narrow = std::min(pointed ? smoother(std::clamp(s / 0.4f, 0.0f, 1.0f)) : 1.0f,
							pointedEnd ? smoother(std::clamp((length - s) / 0.4f, 0.0f, 1.0f)) : 1.0f);
						float alpha = std::min(1.0f, narrow / 0.3f);
						if (!chain.source)
							alpha = std::min(alpha, smoother(std::clamp(s / 0.25f, 0.0f, 1.0f)));
						if (mouth)
							alpha = std::min(alpha, 1 - smoother(std::clamp((s - (length - 0.2f)) / 0.2f, 0.0f, 1.0f)));
						// (a river that flows into another: its banks fade out along its last curve,
						// its water runs on into the other's)
						// (only hills and peaks rise so: looked for round the point, the heights asked
						// for there alone)
						bool steep = false;
						{
							const auto [ox, oy] = grid().plotAt(p[0] * S(), p[1] * S());
							std::array<std::pair<int, int>, 8> around;
							const int count = grid().neighbours(ox, oy, around);
							around[size_t(count)] = { ox, oy };
							for (int k = 0; k <= count && !steep; ++k)
								if (const PlotView* q = map.plot(around[size_t(k)].first, around[size_t(k)].second))
									steep = !q->water && (q->hills || q->peak);
						}
						const float level = steep ? hexTerrainHeight(p[0] * S(), p[1] * S()) : 0;
						const float banks = fadeFrom < 0 ? alpha : std::min(alpha, 1 - smoother(std::clamp((s - fadeFrom) / std::max(length - fadeFrom, 1e-3f), 0.0f, 1.0f)));
						constexpr float kMeanderKept = 0.3f;
						float meander = 0;
						if (st.straight)
						{
							const float at = std::clamp(f * kRiverBins - 0.5f, 0.0f, float(kRiverBins - 1));
							const int bin = std::min(int(at), kRiverBins - 2);
							meander = st.tile->centre[bin] + (st.tile->centre[bin + 1] - st.tile->centre[bin]) * (at - float(bin));
						}
						for (int j = 0; j < kWide; ++j)
						{
							const float t = kAcross[j] * wide; // (to the right of the flow)
							scene::Vertex v{ { (p[0] + dy * t * narrow) * S(), (p[1] - dx * t * narrow) * S(), lift }, { 0, 0, 1 } };
							// (a straight piece's water wanders up to a quarter plot from its middle
							// line; here kMeanderKept of that, so that the water stays between the
							// border's two lines along its banks: hexBorder's kBorderBank)
							const float mx = std::clamp(-t * 180 / across + (1 - kMeanderKept) * meander, -88.5f, 88.5f), my = std::clamp(st.y0 + (st.y1 - st.y0) * f, -88.5f, 88.5f);
							v.uv = { st.tile->uv[0][0] * mx + st.tile->uv[0][1] * my + st.tile->uv[0][2], st.tile->uv[1][0] * mx + st.tile->uv[1][1] * my + st.tile->uv[1][2] };
							// (the middle of the ribbon is the water, a twentieth of a plot to each side
							// as the pieces draw it; the rest the bed's sand, which gives way to
							// another river's water: where two meet they are one shape)
							float shown = alpha;
							if (std::abs(kAcross[j]) > 0.18f)
								shown = banks * smoother(std::clamp((otherWater(p[0] + dy * t, p[1] - dx * t, int(index)) - 0.05f) / 0.06f, 0.0f, 1.0f)) *
									(steep ? 1 - smoother(std::clamp((hexTerrainHeight(v.position.x, v.position.y) - level - slopeFrom) / (slopeTo - slopeFrom), 0.0f, 1.0f)) : 1.0f);
							v.color = 0x00FFFFFFu | uint32_t(std::lround(shown * 255)) << 24;
							ribbon.vertices.push_back(v);
						}
					}
					for (int i = 0; i < steps; ++i)
						for (int j = 0; j + 1 < kWide; ++j)
						{
							const uint32_t a = base + uint32_t(i * kWide + j), b = a + uint32_t(kWide);
							for (const uint32_t index : { a, a + 1, b + 1, a, b + 1, b })
								ribbon.indices.push_back(index);
						}
				}
			}
			if (ribbon.indices.empty())
				return;
			// (the pieces' own material: their texture, blending and light)
			ribbon.material = piece->model.items[std::min(piece->water->item, piece->model.items.size() - 1)].material;
			ribbon.material.vertexColorMode = 2;
			ribbon.material.alphaBlend = true;
			ribbon.material.zWrite = false;
			ribbon.material.cull = scene::Cull::None;
			hexRivers.material = ribbon.material;
			m.items.push_back(std::move(ribbon));
			hexRivers.gpu = renderer.upload(m, assets, *location);
		}

		void drawHexRivers()
		{
			if (!hex() || !hexRivers.gpu)
				return;
			const uint8_t visible[] = { 1 };
			for (const float dx : map.wrapX ? std::vector<float>{ -worldW(), 0, worldW() } : std::vector<float>{ 0 })
			{
				const Affine world[] = { translation({ dx + seamShift, 0, 0 }) };
				renderer.draw(*hexRivers.gpu, world, visible, {}, kDefaultTeamColor, true);
			}
		}

		// The files of a route piece the XML names. Most of the original's road pieces exist only as
		// variants: no RoadB03.nif, but RoadB03-000.nif to RoadB03-003.nif (the "a" to "d" of the
		// artists' road key, art/terrain/routes/roadkeypage*.jpg), and the game draws one of them.
		// Empty when there is none that loads (some files the XML lists do not exist, in the
		// original either).
		const std::vector<std::string>& routeFiles(const std::string& nif)
		{
			const auto [it, added] = routeVariants.try_emplace(nif);
			if (!added)
				return it->second;
			const auto loads = [&](const std::string& file) { return assets.locate(makeAssetKey(file)) && model(file, {}); };
			if (loads(nif))
				it->second.push_back(nif);
			else if (nif.size() > 4 && toLowerAscii(nif.substr(nif.size() - 4)) == ".nif")
				for (int i = 0; i < 100; ++i)
					if (const std::string file = std::format("{}-{:03}.nif", nif.substr(0, nif.size() - 4), i); loads(file))
						it->second.push_back(file);
					else
						break;
			return it->second;
		}

		// Route pieces: the one whose connections, turned, are the neighbours with routes;
		// else one piece per neighbour.
		void addRoute(int x, int y, const PlotView& p)
		{
			// Hexagons: the original's pieces are for eight neighbours at 45 degrees. Here the
			// straight piece (north to south through the plot's middle, a plot long) is bent into a
			// curve from one side's middle to another's: straight through, or round by 120 or by
			// 60 degrees (bentRoute), so the routes of neighbouring plots meet in the sides'
			// middles and no joint has a corner. A plot with one neighbour has the piece with one
			// arm (a dead end), one with none the piece without connections; with three or more,
			// a curve between every two arms at least 120 degrees apart, and for an arm that has
			// no such partner one to the arm next to it.
			if (hex())
			{
				const Vec3 at = centre(x, y);
				const auto piece = [&](int connections) -> std::pair<const std::string*, int> {
					for (const RouteArt& r : map.routes)
						if (r.route == p.route && !routeFiles(r.nif).empty())
							for (const int degrees : r.rotations.empty() ? std::vector<int>{ 0 } : r.rotations)
								if (turned(r.connections, degrees) == connections)
								{
									const auto& files = routeFiles(r.nif);
									return { &files[hash(x, y, 41) % files.size()], degrees };
								}
					return { nullptr, 0 };
				};
				std::array<std::pair<int, int>, 8> around;
				const int count = grid().neighbours(x, y, around);
				// (the arms: the sides, clockwise from the north-east one, whose neighbour has a route)
				int arms[6], armCount = 0;
				for (int k = 0; k < count && k < 6; ++k)
					if (const PlotView* q = map.plot(around[size_t(k)].first, around[size_t(k)].second); q && q->route >= 0)
					{
						const Vec3 to = between(x, y, around[size_t(k)].first, around[size_t(k)].second);
						const int bearing = (int(std::lround(std::atan2(to.x, to.y) * 180 / std::numbers::pi_v<float>)) + 360) % 360;
						arms[armCount++] = ((bearing + 330) % 360) / 60; // (30 degrees: 0, 90: 1, ...)
					}
				if (armCount == 0)
				{
					if (const auto [file, degrees] = piece(0); file)
						addOnGround(*file, at, degrees, 0.6f, true);
					return;
				}
				if (armCount == 1)
				{
					if (const auto [file, degrees] = piece(1 << 0); file)
						addOnGround(*file, at, degrees + arms[0] * 60 + 30, 0.6f, true);
					return;
				}
				const auto [straight, straightDegrees] = piece(1 << 0 | 1 << 4);
				if (!straight || straightDegrees % 180 != 0)
					return;
				LoadedModel* whole = model(*straight, {});
				if (!whole)
					return;
				// (the two arms the route runs through: the pair furthest apart, the first such)
				int through[2] = { 0, 1 }, widest = 0;
				for (int i = 0; i < armCount; ++i)
					for (int j = i + 1; j < armCount; ++j)
						if (const int apart = std::min((arms[j] - arms[i] + 6) % 6, (arms[i] - arms[j] + 6) % 6); apart > widest)
							widest = apart, through[0] = i, through[1] = j;
				// (from side a clockwise round to side b, at most half way round)
				int from = arms[through[0]], turn = ((arms[through[1]] - arms[through[0]]) % 6 + 6) % 6;
				if (turn > 3)
					from = arms[through[1]], turn = 6 - turn;
				LoadedModel* bent = bentRoute(*whole, *straight, turn * 60);
				if (!bent)
					return;
				// The other arms: the one-armed piece, leading from its side's middle to where the
				// curve's road is half way along.
				const auto [arm, armDegrees] = piece(1 << 0);
				LoadedModel* one = arm ? model(*arm, {}) : nullptr;
				for (int i = 0; i < armCount && one; ++i)
					if (i != through[0] && i != through[1])
						if (LoadedModel* branch = branchArm(*one, *arm, armDegrees, *bent, *straight, turn * 60, ((arms[i] - from) % 6 + 6) % 6 * 60))
							addLaid(branch, at, from * 60, 0.55f, true);
				// (the through road last and a little higher: it lies over the arms' ends)
				addLaid(bent, at, from * 60, 0.6f, true);
				return;
			}
			static constexpr int kDx[8] = { 0, 1, 1, 1, 0, -1, -1, -1 }, kDy[8] = { 1, 1, 0, -1, -1, -1, 0, 1 }; // DirectionTypes
			int mask = 0;
			for (int d = 0; d < 8; ++d)
				if (const PlotView* q = map.plot(x + kDx[d], y + kDy[d]); q && q->route >= 0)
					mask |= 1 << d;
			const Vec3 center = centre(x, y);
			// (one of the piece's variants, the same for the plot each time the decor is built)
			const auto place = [&](const RouteArt& r, int degrees) {
				const auto& files = routeFiles(r.nif);
				addOnGround(files[hash(x, y, 41) % files.size()], center, degrees, 0.6f, true);
			};
			const auto find = [&](int wanted) -> std::pair<const RouteArt*, int> {
				for (const RouteArt& r : map.routes)
					if (r.route == p.route)
						for (const int degrees : r.rotations.empty() ? std::vector<int>{ 0 } : r.rotations)
							if (turned(r.connections, degrees) == wanted && !routeFiles(r.nif).empty())
								return { &r, degrees };
				return { nullptr, 0 };
			};
			if (const auto [r, degrees] = find(mask); r)
			{
				place(*r, degrees);
				return;
			}
			for (int d = 0; d < 8; ++d)
				if (mask & (1 << d))
					if (const auto [r, degrees] = find(1 << d); r)
						place(*r, degrees);
		}

		// Bridges: where a road crosses a river between two plots side by side (not corner to
		// corner), across the middle of the edge, along the road; a railroad bridge between two
		// railroads. On the higher of the banks: the river's bed is lower.
		void addBridges()
		{
			const auto bridge = [&](const PlotView& a, const PlotView& b, Vec3 at, float yaw) {
				const auto& art = a.route == map.railroadRoute && b.route == map.railroadRoute && !map.railroadBridge.nif.empty() ? map.railroadBridge : map.routeBridge;
				LoadedModel* lm = art.nif.empty() ? nullptr : model(art.nif, "");
				if (!lm)
					return;
				// (the banks half a plot to each side; hexagons a fifth: the valley through hills is
				// flat that far, hexTerrainHeight, and half a plot off are the hills' tops)
				const float bank = hex() ? S() / 5 : S() / 2;
				at.z = std::max(ground(at.x, at.y), 0.5f * (ground(at.x - bank * std::cos(yaw), at.y - bank * std::sin(yaw)) +
					ground(at.x + bank * std::cos(yaw), at.y + bank * std::sin(yaw))));
				decor.push_back(placeStatic(lm, placement(at, yaw, art.scale > 0 ? art.scale : 1)));
			};
			// (hexagons: across the middle of each of a plot's own three sides, east, south-east and south-west)
			for (int y = 0; y < map.height && hex(); ++y)
				for (int x = 0; x < map.width; ++x)
				{
					const PlotView& p = map.plots[size_t(x) + size_t(y) * size_t(map.width)];
					if (p.route < 0)
						continue;
					for (int side = 1; side <= 3; ++side)
					{
						const auto [nx, ny] = grid().across(x, y, side);
						const PlotView* q = map.plot(nx, ny);
						if (!q || q->route < 0 || !riverOnSide(x, y, side))
							continue;
						const Vec3 a = centre(x, y), to = centre(nx, ny) - a;
						// (the river lies where the ground takes the side to run, buildHexRivers: the
						// bridge where the road crosses it there, along the road from the side's middle)
						Vec3 at = a + to * 0.5f;
						const auto [wx, wy] = hexWarp(at.x / S(), at.y / S(), false);
						const float length = std::max(std::hypot(to.x, to.y), 1e-3f), ux = to.x / length, uy = to.y / length;
						const float along = (wx * S() - at.x) * ux + (wy * S() - at.y) * uy;
						at.x -= ux * along, at.y -= uy * along;
						bridge(p, *q, at, std::atan2(to.y, to.x));
					}
				}
			for (int y = 0; y < map.height && !hex(); ++y)
				for (int x = 0; x < map.width; ++x)
				{
					const PlotView& p = map.plots[size_t(x) + size_t(y) * size_t(map.width)];
					if (p.route < 0)
						continue;
					if (const PlotView* east = map.plot(x + 1, y); east && east->route >= 0 && p.riverEast)
						bridge(p, *east, { float(x + 1) * S(), (float(y) + 0.5f) * S(), 0 }, 0);
					if (const PlotView* south = map.plot(x, y - 1); south && south->route >= 0 && p.riverSouth)
						bridge(p, *south, { (float(x) + 0.5f) * S(), float(y) * S(), 0 }, std::numbers::pi_v<float> / 2);
				}
		}

		void buildDecor()
		{
			decor.clear();
			layoutCuts.clear();
			addRivers();
			for (int y = 0; y < map.height; ++y)
				for (int x = 0; x < map.width; ++x)
				{
					const PlotView& p = map.plots[size_t(x) + size_t(y) * size_t(map.width)];
					const Vec3 center = centre(x, y);
					if (p.route >= 0)
						addRoute(x, y, p);
					if (p.layout >= 0 && size_t(p.layout) < map.plotLayouts.size())
						addLayout(map.plotLayouts[size_t(p.layout)], center, hash(x, y, 7), p.improvementState);
					else if (p.improvement >= 0 && size_t(p.improvement) < map.improvements.size())
					{
						// (an improvement that needs a river beside it, the watermill: at the river, turned
						// to it, its wheel in the water. Seen in Wine, testgames/shots/wine-watermill/: the
						// model's middle 0.4 of a plot from the plot's centre toward the river (measured on
						// the -top views), its wheel, east at no turn, toward the river; with a river on two
						// sides, west before east and south before east (wm-both-ew, wm-corner-se). North's
						// place in that order is not seen: here it comes last.)
						Vec3 at = center;
						float yaw = 0;
						if (size_t(p.improvement) < map.improvementsByRiver.size() && map.improvementsByRiver[size_t(p.improvement)])
						{
							const PlotView* north = map.plot(x, y + 1);
							const PlotView* west = map.plot(x - 1, y);
							const float pi = std::numbers::pi_v<float>;
							const struct { bool river; float dx, dy, yaw; } sides[] = {
								{ north && north->riverSouth, 0, 1, pi / 2 }, { p.riverEast, 1, 0, 0 },
								{ p.riverSouth, 0, -1, -pi / 2 }, { west && west->riverEast, -1, 0, pi } };
							for (const auto& side : sides)
								if (side.river && !hex())
								{
									at = center + Vec3{ side.dx * 0.4f * S(), side.dy * 0.4f * S(), 0 };
									yaw = side.yaw;
								}
							// (hexagons: towards the middle of one of its six sides with a river)
							for (int side = 0; side < 6 && hex(); ++side)
								if (riverOnSide(x, y, side))
								{
									const auto [nx, ny] = grid().across(x, y, side);
									const Vec3 to = between(x, y, nx, ny);
									at = center + to * 0.4f;
									yaw = std::atan2(to.y, to.x);
								}
						}
						addDecor(map.improvements[size_t(p.improvement)], at, yaw, hash(x, y, 7), p.improvementState);
					}
					// (not where the layout has the resource in it: PlotPiece::partOfBonus)
					const bool laidOut = p.layout >= 0 && size_t(p.layout) < map.plotLayouts.size() &&
						std::ranges::any_of(map.plotLayouts[size_t(p.layout)], &PlotPiece::partOfBonus);
					if (p.bonus >= 0 && size_t(p.bonus) < map.bonuses.size() && !laidOut)
					{
						const size_t before = decor.size();
						addDecor(map.bonuses[size_t(p.bonus)], center, 0, hash(x, y, 8), p.bonusState, !p.water);
						for (size_t i = before; i < decor.size(); ++i)
							decor[i].bonus = true;
					}
				}
			addBridges();
		}

		// Trees inside the tree cut spheres of the improvements, resources, roads and rivers go:
		// a tree that is a node of its own, or one of a forest piece's trees (DrawItem::trees).
		// (how far from a road's points, in plots. Against Wine, the test map's road through four
		// plots of forest on tundra: straight down (wine-night-forest/forest-top2.png) the share of
		// leaf green a plot, against a forest plot without a road, is 0.176 to 0.17 there, and
		// ours with 0.12, 0.08, 0.05, 0.03 and 0 gave 0.105, 0.115, 0.130, 0.143, 0.148 to 0.135,
		// which asks for about 0.04; from the side (forest-near3.png) the original's road shows
		// in its lane, and with 0.04 ours was hidden by the trees. 0.08 is between the two: by
		// eye, not exact. 0.12 left a lane three trees wide.)
		static constexpr float kRouteTreeCut = 0.08f;
		// A model's clearing sphere reaches this much further than its radius. Measured in the
		// original (Wine, straight down, the test map's rows of resources in jungle and in forest
		// on desert, 76 plots: the share of open ground a plot, against ours with 0, 8, 12, 16 and
		// 20 units more and with the radius times 1.25, 1.41 and 1.73): 12 fits best in each row.
		static constexpr float kTreeCutReach = 12.0f;
		// A resource's "TreeCut" node without a sphere (Copper.nif: Coal.nif's node, the sphere
		// gone): in the original copper stands in a clearing the size of coal's (44 units).
		static constexpr float kShapelessBonusCut = 44.0f;

		// Hexagons: whether a tree of a feature's square stands where it may: the plot round it (the
		// plots' shapes bent as the ground's are) has the feature, and towards plots without trees
		// the wood thins out, tree by tree.
		bool hexTreeStays(Vec3 at, int feature) const
		{
			const float px = at.x / S(), py = at.y / S();
			const auto [bx, by] = hexWarp(px, py);
			const PlotGrid::Nearest n = grid().nearest(bx * S(), by * S());
			int own = 0;
			float wooded = 0;
			for (int k = 0; k < 3; ++k)
			{
				if (n.w[k] > n.w[own])
					own = k;
				const PlotView* q = plotNear(n.x[k], n.y[k]);
				if (q && !q->water && q->feature >= 0 && size_t(q->feature) < map.features.size() && map.features[size_t(q->feature)].tiling == FeatureArt::Tiling::Trees)
					wooded += n.w[k];
			}
			const PlotView* q = plotNear(n.x[own], n.y[own]);
			if (!q || q->water || q->feature != feature)
				return false;
			const float thin = 0.55f * groundNoise(px, py, 6, 77) + 0.45f * groundNoise(px, py, 15, 78);
			return wooded > 0.97f || wooded + 0.7f * (thin - 0.5f) > 0.5f;
		}

		void cutTrees()
		{
			std::unordered_map<int, std::vector<std::pair<Vec3, float>>> cuts; // by plot
			const auto plotKey = [&](float x, float y) {
				auto [px, py] = grid().plotAt(x, y);
				if (map.wrapX)
					px = (px % map.width + map.width) % map.width;
				return px + py * map.width;
			};
			std::unordered_map<int, std::vector<const Instance*>> waters; // by plot
			// (a city's: a circle CITY_TREECUT_SCALE plots across round its middle, as measured
			// in the original: the trees come half a plot from a size 16 city's middle)
			for (const CityView& c : map.cities)
			{
				const Vec3 middle = centre(c.x, c.y);
				cuts[plotKey(middle.x, middle.y)].push_back({ middle, map.cityTreeCut * S() / 2 });
			}
			// (hexagons: no tree in a river: a lane along the ribbons' middle lines, as wide as the
			// water wanders in its tiles)
			if (hex())
				for (const auto& line : hexRivers.lines)
					for (size_t i = 1; i < line.size(); ++i)
					{
						const float span = std::hypot(line[i].x - line[i - 1].x, line[i].y - line[i - 1].y);
						const int steps = std::max(1, int(std::ceil(span / (0.05f * S()))));
						for (int k = 0; k <= steps; ++k)
						{
							Vec3 at = line[i - 1] + (line[i] - line[i - 1]) * (float(k) / float(steps));
							if (map.wrapX)
								at.x -= std::floor(at.x / worldW()) * worldW();
							cuts[plotKey(at.x, at.y)].push_back({ at, 0.13f * S() });
						}
					}
			for (const Instance& d : decor)
			{
				if (!d.model->treeCuts.empty())
				{
					// (a model in one of its states: the nodes where the state puts them. Dye.nif's
					// three spheres stand elsewhere not improved, improved and worked)
					std::vector<Affine> posed;
					if (d.animated && d.sequence)
					{
						anim::Pose pose = anim::Pose::bind(d.model->model);
						d.sequence->apply(0, pose);
						posed = d.model->model.worldTransforms(pose.locals);
					}
					const std::vector<Affine>& nodes = posed.empty() ? d.model->bindWorld : posed;
					for (const LoadedModel::TreeCut& cut : d.model->treeCuts)
					{
						// (a sphere the model hides clears nothing: seen in Wine, the modern
						// pasture's, 152 units and hidden, leaves the jungle round its fence. A
						// resource's does: silk, spices and sugar stand in clearings, their spheres
						// hidden)
						if ((cut.hidden && !d.bonus) || cut.node < 0 || size_t(cut.node) >= nodes.size())
							continue;
						const Vec3 w = d.place.point(nodes[size_t(cut.node)].point(cut.local));
						const float radius = cut.shapeless && d.bonus ? kShapelessBonusCut : cut.radius;
						cuts[plotKey(w.x, w.y)].push_back({ w, radius * d.place.scale + kTreeCutReach });
					}
				}
				// (an improvement's ground patch, the trodden earth under a mine or a camp: the
				// trees over it go, as far as its points reach from their middle)
				if (d.clearsPatch && !d.model->contourNodes.empty())
				{
					std::vector<Affine> posed;
					if (d.animated && (d.sequence || d.model->idle))
					{
						anim::Pose pose = anim::Pose::bind(d.model->model);
						(d.sequence ? *d.sequence : *d.model->idle).apply(0, pose);
						posed = d.model->model.worldTransforms(pose.locals);
						for (auto& w : posed)
							w = d.place * w;
					}
					const std::vector<Affine>& ws = posed.empty() ? d.world : posed;
					for (const scene::DrawItem& item : d.model->model.items)
					{
						if (item.node < 0 || size_t(item.node) >= ws.size() || size_t(item.node) >= d.model->contourNodes.size() ||
							d.model->contourNodes[size_t(item.node)] != 1)
							continue;
						Bounds box; // (in the patch's own frame)
						for (const auto& v : item.vertices)
							box.add(v.position);
						if (box.empty())
							continue;
						float reach = 0;
						for (const auto& v : item.vertices)
							reach = std::max(reach, length(v.position - box.center()));
						const Vec3 w = ws[size_t(item.node)].point(box.center());
						cuts[plotKey(w.x, w.y)].push_back({ w, reach * ws[size_t(item.node)].scale });
					}
				}
				if (d.model->water)
					waters[plotKey(d.place.translation.x, d.place.translation.y)].push_back(&d);
				// (a road or railroad clears a lane through a forest, as in the original: the trees
				// within kRouteTreeCut plots of its points go; its points are 10-15 units apart)
				if (d.route)
					for (const scene::DrawItem& item : d.model->model.items)
						if (item.node >= 0 && size_t(item.node) < d.world.size())
							for (const auto& v : item.vertices)
							{
								const Vec3 w = d.world[size_t(item.node)].point(v.position);
								cuts[plotKey(w.x, w.y)].push_back({ w, kRouteTreeCut * S() });
							}
			}
			for (const auto& [c, r] : layoutCuts)
				cuts[plotKey(c.x, c.y)].push_back({ c, r });
			if (cuts.empty() && waters.empty() && !hex())
				return;
			// A river piece's triangles where they lie on the map, and for each cell of a grid
			// over them the triangles that reach into it (in their order): a point is tested
			// against those only.
			struct RiverCells
			{
				std::vector<Vec3> corners; // (placed)
				float x0 = 0, y0 = 0, size = 1;
				int columns = 0, rows = 0;
				std::vector<std::vector<uint32_t>> cells; // the first corner of each triangle
			};
			std::unordered_map<const Instance*, RiverCells> riverCells;
			const auto cellsOf = [&](const Instance& river) -> const RiverCells& {
				auto [it, added] = riverCells.try_emplace(&river);
				RiverCells& g = it->second;
				if (!added)
					return g;
				const LoadedModel::Water& w = *river.model->water;
				const size_t n = w.corners.size() / 3 * 3;
				g.corners.reserve(n);
				for (size_t i = 0; i < n; ++i)
					g.corners.push_back(river.place.point(w.corners[i]));
				if (g.corners.empty())
					return g;
				// (a triangle's box a little larger: a point just outside it counts, below)
				const float slack = 0.01f * S();
				float x0 = g.corners[0].x, y0 = g.corners[0].y, x1 = x0, y1 = y0;
				for (const Vec3& c : g.corners)
					x0 = std::min(x0, c.x), y0 = std::min(y0, c.y), x1 = std::max(x1, c.x), y1 = std::max(y1, c.y);
				g.size = S() / 8;
				g.x0 = x0 - slack, g.y0 = y0 - slack;
				g.columns = std::max(1, int((x1 + slack - g.x0) / g.size) + 1);
				g.rows = std::max(1, int((y1 + slack - g.y0) / g.size) + 1);
				g.cells.resize(size_t(g.columns) * size_t(g.rows));
				for (size_t t = 0; t < n; t += 3)
				{
					const Vec3 &a = g.corners[t], &b = g.corners[t + 1], &c = g.corners[t + 2];
					const int cx0 = std::clamp(int((std::min({ a.x, b.x, c.x }) - slack - g.x0) / g.size), 0, g.columns - 1);
					const int cx1 = std::clamp(int((std::max({ a.x, b.x, c.x }) + slack - g.x0) / g.size), 0, g.columns - 1);
					const int cy0 = std::clamp(int((std::min({ a.y, b.y, c.y }) - slack - g.y0) / g.size), 0, g.rows - 1);
					const int cy1 = std::clamp(int((std::max({ a.y, b.y, c.y }) + slack - g.y0) / g.size), 0, g.rows - 1);
					for (int cy = cy0; cy <= cy1; ++cy)
						for (int cx = cx0; cx <= cx1; ++cx)
							g.cells[size_t(cy) * size_t(g.columns) + size_t(cx)].push_back(uint32_t(t));
				}
				return g;
			};
			// In a river piece's water: the texture's alpha where the point is on its grid.
			const auto inWater = [&](const Instance& river, Vec3 p) {
				const LoadedModel::Water& w = *river.model->water;
				const RiverCells& g = cellsOf(river);
				const float fx = (p.x - g.x0) / g.size, fy = (p.y - g.y0) / g.size;
				if (g.cells.empty() || !(fx >= 0 && fy >= 0 && fx < float(g.columns) && fy < float(g.rows)))
					return false;
				for (const uint32_t t : g.cells[size_t(fy) * size_t(g.columns) + size_t(fx)])
				{
					const Vec3 &a = g.corners[t], &b = g.corners[t + 1], &c = g.corners[t + 2];
					const float d = (b.y - c.y) * (a.x - c.x) + (c.x - b.x) * (a.y - c.y);
					if (std::abs(d) < 1e-6f)
						continue;
					const float l0 = ((b.y - c.y) * (p.x - c.x) + (c.x - b.x) * (p.y - c.y)) / d;
					const float l1 = ((c.y - a.y) * (p.x - c.x) + (a.x - c.x) * (p.y - c.y)) / d;
					const float l2 = 1 - l0 - l1;
					if (l0 < -1e-4f || l1 < -1e-4f || l2 < -1e-4f)
						continue;
					float u = l0 * w.uvs[t][0] + l1 * w.uvs[t + 1][0] + l2 * w.uvs[t + 2][0];
					float v = l0 * w.uvs[t][1] + l1 * w.uvs[t + 1][1] + l2 * w.uvs[t + 2][1];
					u -= std::floor(u), v -= std::floor(v);
					const uint32_t x = std::min(uint32_t(u * float(w.width)), w.width - 1), y = std::min(uint32_t(v * float(w.height)), w.height - 1);
					return (*w.alpha)[size_t(y) * w.width + x] == 2;
				}
				return false;
			};
			const Instance* cutting = nullptr; // (the piece whose trees are tested)
			const auto inCut = [&](Vec3 p) {
				if (cutting && cutting->hexFeature >= 0 && !hexTreeStays(p, cutting->hexFeature))
					return true;
				for (int dy = -1; dy <= 1; ++dy)
					for (int dx = -1; dx <= 1; ++dx)
					{
						// (hexagons: the rows are closer than a plot)
						const int key = plotKey(p.x + float(dx) * S(), p.y + float(dy) * S() * (hex() ? hex::kRowPitch : 1.0f));
						if (const auto it = cuts.find(key); it != cuts.end())
							for (const auto& [c, r] : it->second)
								if (std::hypot(p.x - c.x, p.y - c.y) < r)
									return true;
						// (a tree whose crown reaches over the water: its trunk on the bank)
						if (const auto it = waters.find(key); it != waters.end())
							for (const Instance* river : it->second)
								for (int k = 0; k < 9; ++k)
								{
									const float angle = float(k) * std::numbers::pi_v<float> / 4, reach = k == 8 ? 0 : 0.08f * S();
									if (inWater(*river, p + Vec3{ std::cos(angle) * reach, std::sin(angle) * reach, 0 }))
										return true;
								}
					}
				return false;
			};
			for (Instance& f : features)
			{
				const LoadedModel& lm = *f.model;
				cutting = &f;
				// (a tree's shadow goes with its tree, not by where the shadow itself lies: the pieces'
				// "Shadow" / "Shadows" mesh numbers its shadows as the "Trees" mesh its trees, each
				// about 11 west and 13 north of its tree (jungle02_01.nif and its like), so cut by
				// their own places some shadows stayed where the trees were gone: dark blots in a
				// road's lane through jungle, which the original does not have,
				// wine-night-forest/forest-near2.png)
				const auto isShadow = [&](const scene::DrawItem& i) {
					return i.node >= 0 && size_t(i.node) < lm.model.nodes.size() && toLowerAscii(lm.model.nodes[size_t(i.node)].name).starts_with("shadow");
				};
				uint32_t treesMask = 0;
				size_t treesCount = 0;
				for (int pass = 0; pass < 2; ++pass)
				for (size_t k = 0; k < lm.model.items.size(); ++k)
				{
					const scene::DrawItem& item = lm.model.items[k];
					if (item.trees.empty() || item.node < 0 || size_t(item.node) >= f.world.size() || isShadow(item) != (pass == 1))
						continue;
					uint32_t treesCut = 0;
					if (pass == 1 && treesCount == item.trees.size())
						treesCut = treesMask;
					else
						for (size_t t = 0; t < item.trees.size() && t < 32; ++t)
							if (!std::isnan(item.trees[t].x) && inCut(f.world[size_t(item.node)].point({ item.trees[t].x, item.trees[t].y, 0 })))
								treesCut |= 1u << t;
					if (pass == 0)
						treesMask = treesCut, treesCount = item.trees.size();
					if (!treesCut)
						continue;
					if (f.materials.empty())
						for (const auto& i : lm.model.items)
							f.materials.push_back(i.material);
					f.materials[k].treesCut = treesCut;
				}
				// (a piece that numbers its trees has them in one mesh, not a node each)
				if (std::ranges::any_of(lm.model.items, [](const scene::DrawItem& i) { return !i.trees.empty(); }))
					continue;
				bool changed = false;
				std::vector<uint8_t> visible = f.visible.empty() ? lm.bindVisible : f.visible;
				for (size_t i = 0; i < f.world.size(); ++i)
				{
					if (lm.model.nodes[i].parent != lm.spread || lm.spread < 0)
						continue;
					if (!inCut(f.world[i].translation))
						continue;
					for (size_t n = 0; n < visible.size(); ++n)
						if (lm.top[n] == int(i))
							visible[n] = 0;
					changed = true;
				}
				if (changed)
					f.visible = std::move(visible);
			}
		}

		Vec3 teamColor(int owner) const
		{
			if (owner >= 0 && size_t(owner) < map.players.size())
			{
				const Color& c = map.players[size_t(owner)].primary;
				return { c.r, c.g, c.b };
			}
			return kDefaultTeamColor;
		}

		// The Great Wall as the original engine draws it (its points are kept in its saves): each
		// plot edge of a line cut into 15 points, the points smoothed (a moving average of 15,
		// then of 5; a piece's ends repeat its end points), one segment from each point to the
		// next (ART_GREAT_WALL_SEGMENT, scaled so that it is a step long: 12 units of a 180-unit
		// plot), a tower (ART_GREAT_WALL_POST, at the same scale) on every 11th point from the
		// line's start and at a piece's end, all on the ground.
		// Hexagons: a chain's corners are the hexagons' corners on a lattice of whole numbers, corner
		// (i, j) at half plots across and half radii up, and a side (0.577 plot) is cut into 9 points.
		static std::vector<Vec3> greatWallPoints(const MapSnapshot::WallChain& chain, float plot, bool hexMap)
		{
			const int kPerEdge = hexMap ? 9 : 15;
			const float stepX = hexMap ? plot / 2 : plot, stepY = hexMap ? hex::kRadius / 2 * plot : plot;
			std::vector<Vec3> raw;
			const size_t edges = chain.closed ? chain.corners.size() : chain.corners.size() - 1;
			for (size_t k = 0; k < edges; ++k)
			{
				const auto& a = chain.corners[k];
				const auto& b = chain.corners[(k + 1) % chain.corners.size()];
				for (int j = 0; j < kPerEdge; ++j)
				{
					const float t = float(j) / kPerEdge;
					raw.push_back({ (float(a[0]) + float(b[0] - a[0]) * t) * stepX, (float(a[1]) + float(b[1] - a[1]) * t) * stepY, 0 });
				}
			}
			if (!chain.closed)
				raw.push_back({ float(chain.corners.back()[0]) * stepX, float(chain.corners.back()[1]) * stepY, 0 });
			const auto average = [&](const std::vector<Vec3>& in, int half) {
				const int n = int(in.size());
				std::vector<Vec3> out(in.size());
				for (int i = 0; i < n; ++i)
				{
					Vec3 sum{ 0, 0, 0 };
					for (int j = i - half; j <= i + half; ++j)
						sum = sum + in[size_t(chain.closed ? ((j % n) + n) % n : std::clamp(j, 0, n - 1))];
					out[size_t(i)] = sum * (1.0f / float(2 * half + 1));
				}
				return out;
			};
			return average(average(raw, 7), 2);
		}

		void addGreatWall()
		{
			if (map.greatWall.empty())
				return;
			LoadedModel* segment = model(map.greatWallSegment.nif, "");
			LoadedModel* post = model(map.greatWallPost.nif, "");
			if (!segment)
				return;
			const float length = segment->bounds.empty() ? 37.0f : std::max(segment->bounds.max.x - segment->bounds.min.x, 1.0f);
			const float scale = S() / 15 / length;
			const float segScale = scale * (map.greatWallSegment.scale > 0 ? map.greatWallSegment.scale : 1);
			const float postScale = scale * (map.greatWallPost.scale > 0 ? map.greatWallPost.scale : 1);
			const auto plotOf = [&](const Vec3& p) {
				const auto [px, py] = grid().plotAt(p.x, p.y);
				const int x = std::clamp(px, 0, std::max(map.width - 1, 0));
				const int y = std::clamp(py, 0, std::max(map.height - 1, 0));
				return x + y * map.width;
			};
			for (const auto& chain : map.greatWall)
			{
				if (chain.corners.size() < 2)
					continue;
				std::vector<Vec3> points = greatWallPoints(chain, S(), hex());
				// (hexagons: on the border as it is drawn: hexSidesBent)
				for (Vec3& q : points)
					if (hex())
					{
						const auto [bx, by] = hexSidesBent(q.x / S(), q.y / S());
						q.x = bx * S(), q.y = by * S();
					}
				const size_t n = points.size();
				// (on the ground, its small bumps smoothed along the line as the points are)
				{
					std::vector<float> z(n);
					for (size_t i = 0; i < n; ++i)
						z[i] = ground(points[i].x, points[i].y);
					for (const int half : { 7, 2 })
					{
						std::vector<float> out(n);
						for (int i = 0; i < int(n); ++i)
						{
							float sum = 0;
							for (int j = i - half; j <= i + half; ++j)
								sum += z[size_t(chain.closed ? ((j % int(n)) + int(n)) % int(n) : std::clamp(j, 0, int(n) - 1))];
							out[size_t(i)] = sum / float(2 * half + 1);
						}
						z = std::move(out);
					}
					for (size_t i = 0; i < n; ++i)
						points[i].z = z[i];
				}
				const size_t steps = chain.closed ? n : n - 1;
				for (size_t i = 0; i < steps; ++i)
				{
					// (from a point to the next, along the slope there)
					const Vec3& a = points[i];
					const Vec3& b = points[(i + 1) % n];
					const float run = std::hypot(b.x - a.x, b.y - a.y);
					const Mat33 turn = toMat33(axisAngle({ 0, 0, 1 }, std::atan2(b.y - a.y, b.x - a.x))) *
						toMat33(axisAngle({ 0, 1, 0 }, -std::atan2(b.z - a.z, std::max(run, 0.001f))));
					const Vec3 at = (a + b) * 0.5f;
					Instance inst = placeStatic(segment, Affine{ turn, at, segScale });
					inst.plot = plotOf(at);
					cities.push_back(std::move(inst));
				}
				if (post)
					for (size_t i = 0; i < n; ++i)
					{
						if (i % 11 != 0 && (chain.closed || i != n - 1))
							continue;
						// (turned along the line there)
						const Vec3& a = points[i == 0 ? (chain.closed ? n - 1 : 0) : i - 1];
						const Vec3& b = points[i + 1 < n ? i + 1 : (chain.closed ? 0 : i)];
						const Vec3 at = points[i];
						Instance inst = placeStatic(post, placement(at, std::atan2(b.y - a.y, b.x - a.x), postScale));
						inst.plot = plotOf(at);
						cities.push_back(std::move(inst));
					}
			}
		}

		// A city as the original lays it out, in short: a square of 16 x 16 lots, turned by the
		// city twist so that it fits the plot, takes the visible buildings (highest priority
		// first, nearest the middle) and then the generic houses on the lots left.
		void buildCities()
		{
			cities.clear();
			addGreatWall();
			// The layout's size is the detail manager's CITY_LAYOUT_SIZE; taken as half the side
			// of the turned square here, which gives the original's proportions (measured: a
			// size 16 city's paving is 0.39 of its 5-plot border across). The paving is 33.4 units
			// a lot (mod_city_lot.nif's 4x4 is 133.6 across) and tiles the lots. The houses and
			// buildings stand smaller than their lots, with paving between them: seen in Wine
			// straight down, one house to a lot and about 0.7 of it, and a building's model 0.67
			// of what lot / 33.4 makes it (the framed square of a size 24 city: 52 px against 78
			// at 455 px a plot), so 50 units a lot.
			constexpr int kLots = 16;
			constexpr float kPavingArt = 33.4f, kHouseArt = 50.0f;
			// (hexagons: the whole layout, lots, buildings and walls, kHexCity of its size: a
			// hexagon is narrower than a square plot, 0.87 of its area, and the square block
			// stood out over its sides)
			constexpr float kHexCity = 0.87f;
			const float cityScale = hex() ? kHexCity : 1.0f;
			const float lot = 2 * map.cityLayoutSize * S() / kLots * cityScale;
			const float scale = lot / kHouseArt;
			const float c0 = std::cos(map.cityTwist), s0 = std::sin(map.cityTwist);
			std::unordered_map<int, CityLayout> layouts;
			for (const CityView& c : map.cities)
			{
				std::string key;
				const auto put = [&key](const auto& v) { key.append(reinterpret_cast<const char*>(&v), sizeof(v)); };
				put(c.owner), put(c.generics), put(c.houseSet), put(c.paving), put(teamColor(c.owner)), put(lot), put(map.cityTwist);
				for (const CityBuildingView& b : c.buildings)
					put(b.model), put(b.width), put(b.height), put(b.water), put(b.scale);
				for (const CityWallView& w : c.walls)
					for (const std::string* s : { &w.post, &w.wall })
						put(s->size()), key += *s;
				for (const std::string& e : c.effects)
					put(e.size()), key += e;
				const int plotIndex = c.x + c.y * map.width;
				if (const auto kept = cityLayouts.find(plotIndex); kept != cityLayouts.end() && kept->second.key == key)
				{
					cities.insert(cities.end(), kept->second.pieces.begin(), kept->second.pieces.end());
					layouts.emplace(plotIndex, std::move(kept->second));
					continue;
				}
				const size_t first = cities.size();
				const Vec3 center = centre(c.x, c.y);
				std::array<uint8_t, kLots * kLots> taken{};
				// Lots by their distance from the middle, ties broken by the city's own order: a
				// tight block, square as the LSystem's nodes are.
				std::array<float, kLots * kLots> rank;
				std::array<int, kLots * kLots> order;
				for (int i = 0; i < kLots * kLots; ++i)
				{
					const float dx = float(i % kLots) - 7.5f, dy = float(i / kLots) - 7.5f;
					rank[size_t(i)] = std::max(std::abs(dx), std::abs(dy)) + std::hypot(dx, dy) * 0.05f + unitFloat(hash(c.x, c.y, i)) * 0.5f;
					order[size_t(i)] = i;
				}
				std::ranges::sort(order, [&](int a, int b) { return rank[size_t(a)] < rank[size_t(b)]; });
				// The free rectangle nearest the middle for w x h lots, turned if it fits better.
				const auto findLots = [&](int w, int h, bool& turned) -> int {
					for (const int cell : order)
						for (const bool turn : { false, true })
						{
							const int ww = turn ? h : w, hh = turn ? w : h;
							const int x0 = cell % kLots - (ww - 1) / 2, y0 = cell / kLots - (hh - 1) / 2;
							if (x0 < 0 || y0 < 0 || x0 + ww > kLots || y0 + hh > kLots)
								continue;
							bool free = true;
							for (int y = y0; y < y0 + hh && free; ++y)
								for (int x = x0; x < x0 + ww && free; ++x)
									free = !taken[size_t(y * kLots + x)];
							if (!free)
								continue;
							for (int y = y0; y < y0 + hh; ++y)
								for (int x = x0; x < x0 + ww; ++x)
									taken[size_t(y * kLots + x)] = 1;
							turned = turn;
							return x0 + y0 * kLots;
						}
					return -1;
				};
				const auto lotsCenter = [&](int at, int w, int h, bool turned) {
					const float lx = (float(at % kLots) + float(turned ? h : w) / 2 - kLots / 2.0f) * lot;
					const float ly = (float(at / kLots) + float(turned ? w : h) / 2 - kLots / 2.0f) * lot;
					Vec3 p{ center.x + lx * c0 - ly * s0, center.y + lx * s0 + ly * c0, 0 };
					p.z = ground(p.x, p.y);
					return p;
				};
				uint32_t n = 0;
				const auto yawFor = [&](bool turned) {
					return map.cityTwist + (turned ? std::numbers::pi_v<float> / 2 : 0) + float(hash(c.x, c.y, int(500 + n++)) >> 31) * std::numbers::pi_v<float>;
				};
				for (const CityBuildingView& b : c.buildings)
				{
					if (b.water || b.model < 0 || size_t(b.model) >= map.models.size())
						continue;
					const ModelArt& art = map.models[size_t(b.model)];
					LoadedModel* lm = model(art.nif, art.kfm);
					bool turned = false;
					const int at = lm ? findLots(b.width, b.height, turned) : -1;
					if (at < 0)
						continue;
					Instance inst = placeStatic(lm, placement(lotsCenter(at, b.width, b.height, turned), yawFor(turned), scale * art.scale));
					inst.team = teamColor(c.owner);
					cities.push_back(std::move(inst));
				}
				const std::vector<int>* set = c.houseSet >= 0 && size_t(c.houseSet) < map.houseSets.size() ? &map.houseSets[size_t(c.houseSet)] : nullptr;
				for (int g = 0; set && !set->empty() && g < c.generics; ++g)
				{
					const CityHouseArt& house = map.cityHouses[size_t((*set)[hash(c.x, c.y, 1000 + g) % set->size()])];
					LoadedModel* lm = model(house.nif, {});
					if (!lm)
						continue;
					buildParts(*lm);
					const auto part = std::ranges::find_if(lm->parts, [&](const LoadedModel::Part& p) {
						return toLowerAscii(lm->model.nodes[size_t(p.node)].name) == toLowerAscii(house.node);
					});
					if (part == lm->parts.end())
						continue;
					bool turned = false;
					const int at = findLots(house.width, house.height, turned);
					if (at < 0)
						break; // the city is full
					const Vec3 middle = part->bounds.center();
					Instance inst = placeStatic(lm, placement(lotsCenter(at, house.width, house.height, turned), yawFor(turned), scale),
						translation({ -middle.x, -middle.y, 0 }), &part->visible, &part->bounds);
					inst.team = teamColor(c.owner);
					cities.push_back(std::move(inst));
				}
				// The paving under the lots in use, a piece for each pair of pairs of lots (the
				// LSystem's Node_2x2 decoration of the city's era).
				if (c.paving >= 0 && size_t(c.paving) < map.cityHouses.size())
				{
					const CityHouseArt& art = map.cityHouses[size_t(c.paving)];
					if (LoadedModel* lm = model(art.nif, {}))
					{
						const LoadedModel::Part* part = nullptr;
						if (!art.node.empty())
						{
							buildParts(*lm);
							const auto it = std::ranges::find_if(lm->parts, [&](const LoadedModel::Part& p) {
								return toLowerAscii(lm->model.nodes[size_t(p.node)].name) == toLowerAscii(art.node);
							});
							part = it != lm->parts.end() ? &*it : nullptr;
						}
						if (art.node.empty() || part)
							for (int by = 0; by < kLots; by += 2)
								for (int bx = 0; bx < kLots; bx += 2)
								{
									if (!taken[size_t(by * kLots + bx)] && !taken[size_t(by * kLots + bx + 1)] && !taken[size_t((by + 1) * kLots + bx)] &&
										!taken[size_t((by + 1) * kLots + bx + 1)])
										continue;
									const Vec3 at = lotsCenter(bx + by * kLots, 2, 2, false);
									const Vec3 middle = part ? part->bounds.center() : lm->bounds.center();
									Instance inst = part ? placeStatic(lm, placement(at, map.cityTwist, lot / kPavingArt), translation({ -middle.x, -middle.y, 0 }), &part->visible, &part->bounds)
														 : placeStatic(lm, placement(at, map.cityTwist, lot / kPavingArt), translation({ -middle.x, -middle.y, 0 }));
									inst.team = teamColor(c.owner);
									cities.push_back(std::move(inst));
								}
					}
				}
				for (const CityWallView& w : c.walls)
					buildWalls(c, w, taken, lot, c0, s0, center, cityScale);
				placeShoreBuildings(c, center, scale);
				placeCityEffects(c, center, plotIndex);
				layouts[plotIndex] = { std::move(key), { cities.begin() + std::ptrdiff_t(first), cities.end() } };
			}
			cityLayouts = std::move(layouts);
		}

		// The effects the game core shows over the city (its smoke, fumes, fire): each its
		// CIV4EffectInfos model at the middle of the plot, at the effect's scale, kept going
		// as long as the city shows it.
		void placeCityEffects(const CityView& c, Vec3 center, int plotIndex)
		{
			for (const std::string& type : c.effects)
			{
				const auto art = std::ranges::find_if(map.effects, [&](const auto& a) { return _stricmp(a.type.c_str(), type.c_str()) == 0; });
				if (art == map.effects.end())
					continue;
				LoadedModel* lm = model(art->nif, {});
				if (!lm)
					continue;
				Vec3 at = center;
				at.z = std::max(ground(at.x, at.y), 0.0f);
				Instance inst = placeStatic(lm, placement(at, 0, art->scale > 0 ? art->scale : 1));
				inst.plot = plotIndex;
				cities.push_back(std::move(inst));
			}
		}

		// Harbours, lighthouses and the like stand on the shore, towards the water around the
		// city, side by side along it.
		void placeShoreBuildings(const CityView& c, Vec3 center, float scale)
		{
			static constexpr int kDx[8] = { 0, 1, 1, 1, 0, -1, -1, -1 }, kDy[8] = { 1, 1, 0, -1, -1, -1, 0, 1 };
			Vec3 toWater{};
			for (int d = 0; d < 8 && !hex(); ++d)
				if (const PlotView* q = map.plot(c.x + kDx[d], c.y + kDy[d]); q && q->water)
					toWater += normalize(Vec3{ float(kDx[d]), float(kDy[d]), 0 });
			if (hex())
			{
				std::array<std::pair<int, int>, 8> around;
				const int count = grid().neighbours(c.x, c.y, around);
				for (int k = 0; k < count; ++k)
					if (const PlotView* q = map.plot(around[size_t(k)].first, around[size_t(k)].second); q && q->water)
						toWater += normalize(between(c.x, c.y, around[size_t(k)].first, around[size_t(k)].second));
				// (towards the middle of one side: the water neighbour nearest that way)
				Vec3 side{};
				float best = -2;
				for (int k = 0; k < count && length(toWater) >= 1e-3f; ++k)
					if (const PlotView* q = map.plot(around[size_t(k)].first, around[size_t(k)].second); q && q->water)
						if (const Vec3 to = normalize(between(c.x, c.y, around[size_t(k)].first, around[size_t(k)].second)); dot(to, normalize(toWater)) > best)
							best = dot(to, normalize(toWater)), side = to;
				if (best > -2)
					toWater = side;
			}
			if (length(toWater) < 1e-3f)
				return;
			toWater = normalize(toWater);
			const Vec3 along{ -toWater.y, toWater.x, 0 };
			int k = 0;
			for (const CityBuildingView& b : c.buildings)
			{
				if (!b.water || b.model < 0 || size_t(b.model) >= map.models.size())
					continue;
				const ModelArt& art = map.models[size_t(b.model)];
				LoadedModel* lm = model(art.nif, art.kfm);
				if (!lm)
					continue;
				const float side = float((k + 1) / 2) * (k % 2 ? 1.0f : -1.0f) * 0.28f;
				++k;
				Vec3 at = center + toWater * (0.5f * S()) + along * (side * S());
				at.z = std::max(ground(at.x, at.y), 0.0f);
				const float yaw = std::atan2(toWater.y, toWater.x) - std::numbers::pi_v<float> / 2;
				Instance inst = placeStatic(lm, placement(at, yaw, scale * b.scale * art.scale));
				inst.team = teamColor(c.owner);
				cities.push_back(std::move(inst));
			}
		}

		// The walls round the lots in use (on the paving's edge), turned with the city: posts at the
		// corners and between the pieces, each side filled with the longest pieces that fit
		// (4, 2 and 1 lengths: a side of the whole layout takes one of each). No gate, as the
		// original under Wine draws none (#123).
		template <size_t N>
		void buildWalls(const CityView& c, const CityWallView& w, const std::array<uint8_t, N>& taken, float lot, float c0, float s0, Vec3 center, float size)
		{
			constexpr int kLots = 16;
			int x0 = kLots, y0 = kLots, x1 = -1, y1 = -1;
			for (int i = 0; i < kLots * kLots; ++i)
				if (taken[size_t(i)])
				{
					x0 = std::min(x0, i % kLots);
					x1 = std::max(x1, i % kLots);
					y0 = std::min(y0, i / kLots);
					y1 = std::max(y1, i / kLots);
				}
			if (x1 < 0)
				return;
			// (on the paving's edge: the pairs of lots in use)
			x0 &= ~1, y0 &= ~1;
			x1 = std::min((x1 | 1) + 1, kLots);
			y1 = std::min((y1 | 1) + 1, kLots);
			const auto world = [&](float lx, float ly) {
				lx = (lx - kLots / 2.0f) * lot;
				ly = (ly - kLots / 2.0f) * lot;
				return Vec3{ center.x + lx * c0 - ly * s0, center.y + lx * s0 + ly * c0, 0 };
			};
			const auto pieceFile = [&](const char* length) {
				std::string f = w.wall;
				if (const size_t at = f.find("%1"); at != std::string::npos)
					f.replace(at, 2, length);
				return f;
			};
			struct Piece
			{
				LoadedModel* model;
				float length;
			};
			std::vector<Piece> pieces;
			for (const char* length : { "04", "02", "01" })
				if (LoadedModel* lm = model(pieceFile(length), {}); lm && !lm->bounds.empty())
					pieces.push_back({ lm, (lm->bounds.max.x - lm->bounds.min.x) * size });
			LoadedModel* post = model(w.post, {});
			if (pieces.empty())
				return;
			const float postWidth = post && !post->bounds.empty() ? (post->bounds.max.x - post->bounds.min.x) * size : 0;
			const Vec3 corners[4] = { world(float(x0), float(y0)), world(float(x1), float(y0)), world(float(x1), float(y1)), world(float(x0), float(y1)) };
			const auto put = [&](LoadedModel* lm, Vec3 at, float yaw) {
				at.z = ground(at.x, at.y);
				const Vec3 mid = lm->bounds.center();
				Instance inst = placeStatic(lm, placement(at, yaw, size), translation({ -mid.x, -mid.y, 0 }));
				inst.team = teamColor(c.owner);
				cities.push_back(std::move(inst));
			};
			for (int s = 0; s < 4; ++s)
			{
				const Vec3 a = corners[s], b = corners[(s + 1) % 4];
				const float sideLength = length(b - a);
				const Vec3 dir = (b - a) * (1 / std::max(sideLength, 1e-3f));
				const float yaw = std::atan2(dir.y, dir.x);
				if (post)
					put(post, a, yaw);
				float done = postWidth / 2;
				while (true)
				{
					const auto fit = std::ranges::find_if(pieces, [&](const Piece& p) { return done + p.length + postWidth / 2 <= sideLength + size; });
					if (fit == pieces.end())
						break;
					put(fit->model, a + dir * (done + fit->length / 2), yaw);
					done += fit->length;
					if (post)
						put(post, a + dir * (done + postWidth / 2), yaw);
					done += postWidth;
				}
			}
		}

		Vec3 motionPoint(const Motion& m, float delay = 0) const
		{
			const float t = m.duration > 0 ? std::clamp((time - delay - m.start) / m.duration, 0.0f, 1.0f) : 1.0f;
			return lerp(m.from, m.to, t);
		}

		// The leg of a unit's walk on now (a figure delay seconds behind the first), if any.
		const Motion* activeMotion(uint64_t unit, float delay = 0) const
		{
			const auto it = motions.find(unit);
			if (it != motions.end())
				for (const Motion& m : it->second)
					if (time - delay < m.start + m.duration)
						return &m;
			return nullptr;
		}

		void finishMotions()
		{
			for (auto& [unit, route] : motions)
				while (!route.empty() && time >= route.front().start + route.front().duration + route.front().spread)
					route.pop_front();
			std::erase_if(motions, [](const auto& entry) { return entry.second.empty(); });
		}

		// Units: the plot's centre unit, as many figures as its formation has.
		void buildUnits()
		{
			units.clear();
			finishMotions();
			// When each battle began, on this view's clock.
			for (const BattleView& b : map.battles)
				if (!battleStarts.contains(b.serial))
				{
					battleStarts[b.serial] = time - b.elapsed;
					// Collateral damage: a blast round the defender for each other unit it hit,
					// one after another as the rounds begin.
					const float rounds = time - b.elapsed + float(kBattleSetupSlices) * kBattleSliceSeconds;
					for (int k = 0; k < std::min(b.collateral, 6); ++k)
					{
						const float a = unitFloat(hash(b.defenderX, b.defenderY, int(b.serial) * 7 + k)) * 2 * std::numbers::pi_v<float>;
						pendingEffects.push_back({ rounds + 0.3f * float(k), "EFFECT_EXPLOSION_DIRT", b.defenderX, b.defenderY, 0.5f + 0.28f * std::cos(a),
							0.5f + 0.28f * std::sin(a) });
					}
				}
			std::erase_if(battleStarts, [&](const auto& e) { return time - e.second > 300; });
			// The stacks' shown units, and the units walking into a stack, drawn while they walk and gone
			// when they are there (as the original's: seen in Wine, backlog #110). A walker's walk is in
			// one snapshot only; it is kept here until its last figure arrives.
			const auto unitKey = [](const UnitView& u) { return uint64_t(uint32_t(u.owner)) << 32 | uint32_t(u.id); };
			std::unordered_set<uint64_t> shownUnits;
			for (const UnitView& u : map.units)
				shownUnits.insert(unitKey(u));
			std::erase_if(walkers, [&](const auto& w) { return shownUnits.contains(w.first) || (w.second.moveSteps.empty() && !motions.contains(w.first)); });
			for (const UnitView& w : map.walkers)
				if (!shownUnits.contains(unitKey(w)))
					walkers[unitKey(w)] = w;
			std::vector<const UnitView*> drawn;
			for (const UnitView& u : map.units)
				drawn.push_back(&u);
			for (const auto& w : walkers)
				drawn.push_back(&w.second);
			for (const UnitView* const each : drawn)
			{
				const UnitView& u = *each;
				// DirectionTypes: north 0, clockwise in eighths. Models face -Y. (Acting at another
				// plot: facing it.)
				float yaw = -float(u.direction) * std::numbers::pi_v<float> / 4 + std::numbers::pi_v<float>;
				// (hexagons: the six neighbours are 60 degrees apart, the first 30 east of north; a
				// north or south the game core still has faces there)
				if (hex())
				{
					static constexpr float kDegrees[8] = { 0, 30, 90, 150, 180, 210, 270, 330 };
					yaw = -kDegrees[size_t(u.direction) & 7] * std::numbers::pi_v<float> / 180 + std::numbers::pi_v<float>;
				}
				if (u.action >= 0 && u.actionX >= 0 && (u.actionX != u.x || u.actionY != u.y))
				{
					float dx = float(u.actionX - u.x);
					if (map.wrapX && std::abs(dx) > float(map.width) / 2)
						dx -= std::copysign(float(map.width), dx);
					yaw = std::atan2(float(u.actionY - u.y), dx) + std::numbers::pi_v<float> / 2;
					if (hex())
					{
						const Vec3 to = between(u.x, u.y, u.actionX, u.actionY);
						yaw = std::atan2(to.y, to.x) + std::numbers::pi_v<float> / 2;
					}
				}
				// (in a city too: the original's stand at its plot's centre, seen in Wine)
				Vec3 center = centre(u.x, u.y);
				// A unit seen on another plot before walks there, plot by plot through those the game
				// moved it through (a whole Go To this turn is one game update: the snapshots alone
				// see only its end). As the original's: the plots one order walked, in a second
				// (moveSeconds) at an even pace; a step the game did not tell, a short one.
				const uint64_t key = uint64_t(uint32_t(u.owner)) << 32 | uint32_t(u.id);
				if (const auto it = unitPositions.find(key); it != unitPositions.end() && u.id >= 0)
				{
					auto& route = motions[key];
					Vec3 from = route.empty() ? it->second : route.back().to;
					float start = route.empty() ? time : route.back().start + route.back().duration;
					std::vector<Vec3> legs;
					auto add = [&](Vec3 to) {
						Vec3 d = to - from;
						if (map.wrapX && std::abs(d.x) > worldW() / 2)
							d.x -= std::copysign(worldW(), d.x);
						const float plots = length(d) / S();
						if (plots > 0.05f && plots < 3.5f)
						{
							legs.push_back(d);
							from = from + d;
						}
					};
					for (const UnitView::MoveStep& step : u.moveSteps)
					{
						add(centre(step.x, step.y));
					}
					add(center);
					float total = 0;
					for (const Vec3& d : legs)
						total += length(d);
					Vec3 at = route.empty() ? it->second : route.back().to;
					const float orderStart = start;
					for (const Vec3& d : legs)
					{
						const float duration = u.moveSeconds > 0 ? u.moveSeconds * length(d) / total : 0.25f + 0.3f * length(d) / S();
						// (the last figure up to 0.7 s behind, the more of them the more: a stack's)
						const float figures = float(std::max<size_t>(u.models.size(), 1));
						route.push_back({ at, at + d, start, duration, u.moveSeconds > 0 ? 0.7f * (1 - 1 / figures) : 0, orderStart, u.moveSeconds });
						at = at + d;
						start += duration;
					}
					if (route.empty())
						motions.erase(key);
				}
				// (one already resting when first seen, as in a loaded game, is fortified already)
				if (!u.resting)
					restingSince.erase(key);
				else if (!restingSince.contains(key))
					restingSince[key] = unitPositions.contains(key) ? time : time - 1000;
				unitPositions[key] = center;
				// (the stack's hidden units are on its plot, as they are: one shown later stands
				// there, fortified if it is, instead of walking in from where it was last shown)
				for (const UnitView::Hidden& h : u.hidden)
				{
					const uint64_t hiddenKey = uint64_t(uint32_t(h.owner)) << 32 | uint32_t(h.id);
					if (walkers.contains(hiddenKey)) // (walking in: its walk is drawn)
						continue;
					unitPositions[hiddenKey] = center;
					motions.erase(hiddenKey);
					if (!h.resting)
						restingSince.erase(hiddenKey);
					else if (!restingSince.contains(hiddenKey))
						restingSince[hiddenKey] = time - 1000;
				}
				if (!shownUnits.contains(key) && !motions.contains(key))
					continue;
				const size_t n = u.models.size();
				const int columns = int(std::ceil(std::sqrt(double(n))));
				const int rows = int((n + size_t(columns) - 1) / size_t(std::max(columns, 1)));
				const float spacing = 0.12f * S();
				// (the formation's figures, then its great general and its siege tower)
				std::vector<std::pair<int, int>> figures; // model, role
				for (const int m : u.models)
					figures.push_back({ m, 0 });
				if (u.leader >= 0)
					figures.push_back({ u.leader, 1 });
				if (u.siegeTower >= 0)
					figures.push_back({ u.siegeTower, 2 });
				for (size_t i = 0; i < figures.size(); ++i)
				{
					const auto [modelIndex, role] = figures[i];
					if (modelIndex < 0 || size_t(modelIndex) >= map.models.size())
						continue;
					const ModelArt& art = map.models[size_t(modelIndex)];
					LoadedModel* lm = model(art.nif, art.kfm);
					if (!lm)
						continue;
					// The original's formation (CIV4FormationInfos.xml), where one fits: each figure at its
					// entry's spot, x to the right and y back in half plots (seen in Wine: two workers at
					// x -0.48 and 0.45 stand 0.47 plots apart, at every camera distance), turned as the
					// entry says. The middle of the plot stays free for what stands there: a mine, dye.
					std::optional<UnitView::Spot> spot;
					if (u.spots.size() == n)
						spot = role == 1 ? u.leaderSpot : role == 2 ? u.towerSpot : std::optional(u.spots[i]);
					const bool spotted = spot.has_value();
					// (none: a square grid; the general beside it, on its right; the tower ahead of it, to the left)
					const float ox = spotted ? spot->x * 0.5f * S()
						: role == 1			 ? (float(columns) / 2 + 0.6f) * spacing
						: role == 2			 ? -0.25f * S()
											 : (float(int(i) % columns) - float(columns - 1) / 2) * spacing;
					const float oy = spotted ? spot->y * 0.5f * S() : role ? 0.0f : (float(int(i) / columns) - float(rows - 1) / 2) * spacing;
					const float c = std::cos(yaw), s = std::sin(yaw);
					Instance inst;
					inst.model = lm;
					inst.figure = true;
					inst.mech = u.mech;
					inst.anchor = center;
					inst.offset = { ox * c - oy * s, ox * s + oy * c, 0 };
					inst.yaw = yaw;
					inst.spread = !spotted;
					// (Direction: pi faces ahead; less turns it clockwise seen from above, as the yaw)
					if (spotted)
						inst.turn = spot->facing - std::numbers::pi_v<float>;
					// (larger with the single unit graphics option only: a unit of one figure is as
					// large as each of a formation's)
					inst.scale = art.scale * map.singleUnitScale;
					inst.center = center;
					inst.radius = lm->bounds.radius() * inst.scale * 2.5f + (spotted ? 0.6f * S() : spacing * float(columns));
					inst.team = teamColor(u.shownOwner);
					inst.animated = lm->idle.has_value();
					inst.phase = unitFloat(hash(u.x, u.y, int(i))) * 10;
					inst.plot = u.x + u.y * map.width;
					inst.unit = key;
					inst.resting = u.resting;
					inst.ranged = art.ranged;
					// (the general fights as the first figure: it falls with the last)
					inst.battle = u.battle, inst.attacking = u.attacking, inst.figureIndex = role ? 0 : int(i), inst.role = role;
					inst.work = u.work;
					inst.foundAt = u.founded >= 0 ? time - u.founded : -1;
					// (as hurt as the unit: its model's states share the damage, the last the worst)
					if (int states = 0; u.health < 1)
					{
						while (states < 4 && !lm->damage[states].empty())
							++states;
						inst.damage = std::clamp(int((1 - u.health) * float(states + 1)), 0, states);
					}
					inst.air = u.air;
					inst.idleHeight = u.idleHeight;
					if (u.action >= 0)
					{
						inst.action = u.action, inst.actionStart = time - u.actionSince, inst.actionLength = u.actionLength;
						inst.actionX = u.actionX, inst.actionY = u.actionY;
						// (its effect at the plot it aims at: once; a plane's when it is there)
						const uint64_t once = key * 1000003u + uint64_t(std::lround(inst.actionStart * 10));
						if (i == 0 && !u.actionEffect.empty() && actionsShown.insert(once).second)
						{
							if (u.air && (u.actionX != u.x || u.actionY != u.y))
								pendingEffects.push_back({ inst.actionStart + kFlightOut + strikeTime(*lm) / 2, u.actionEffect, u.actionX, u.actionY });
							else
								triggerEffectByType(u.actionEffect, u.actionX, u.actionY);
						}
					}
					if (u.work < 0)
						workSince.erase(key);
					else if (const auto w = workSince.find(key); w == workSince.end() || w->second.first != u.work)
						workSince[key] = { u.work, time };
					inst.soundAt = { float(u.x) + 0.5f, float(u.y) + 0.5f, 0 };
					// Fighting, as the original shows it (Wine, close up): the defenders stand where they
					// are; the attackers run up to them, each figure to the one across (to close to fight
					// hand to hand, a little short of its plot), or, when every round is ranged (both
					// shoot), half way; to one giving itself up, half way.
					// At sea, as the original shows it (Wine, films cb19 trireme against galley and
					// cb21 battleship against destroyer, measured against the shore): the defender
					// stays where it lies and turns; the attacker sails 0.8 of a plot up to it and lies
					// alongside, on its right about 0.3 of a plot off, both turned the way of the
					// attack and some 18 degrees more to its right.
					if (u.sea && u.battle >= 0 && size_t(u.battle) < map.battles.size() && role == 0)
					{
						const BattleView& b = map.battles[size_t(u.battle)];
						Vec3 d{ float(b.defenderX - b.attackerX), float(b.defenderY - b.attackerY), 0 };
						if (map.wrapX && std::abs(d.x) > float(map.width) / 2)
							d.x -= std::copysign(float(map.width), d.x);
						if (hex())
							d = between(b.attackerX, b.attackerY, b.defenderX, b.defenderY) * (1 / S());
						if (const float len = length(d); len > 0)
						{
							d = d * (1 / len);
							const Vec3 right{ d.y, -d.x, 0 };
							inst.step = u.attacking ? (d * 0.8f + right * 0.3f) * S() : Vec3{};
							inst.battleYaw = std::atan2(d.y, d.x) - 0.3f + std::numbers::pi_v<float> / 2;
						}
					}
					else if (u.battle >= 0 && size_t(u.battle) < map.battles.size() && u.attacking && role != 1)
					{
						const BattleView& b = map.battles[size_t(u.battle)];
						Vec3 d{ float(b.defenderX - b.attackerX) * S(), float(b.defenderY - b.attackerY) * S(), 0 };
						if (map.wrapX && std::abs(d.x) > worldW() / 2)
							d.x -= std::copysign(worldW(), d.x);
						if (hex())
							d = between(b.attackerX, b.attackerY, b.defenderX, b.defenderY);
						const bool shooting = !b.rounds.empty() && std::all_of(b.rounds.begin(), b.rounds.end(), [](const BattleRoundView& r) { return r.ranged; });
						if (const float len = length(d); len > 0)
						{
							// (shooting, it stops twice its art's battle distance short, in plots: the
							// original's tanks, catapults and cannons, 0.5, fire from their plot, its
							// musketmen, 0.35, come a third of the way)
							const float shootFrom = std::clamp(2 * art.battleDistance, 0.0f, 1.0f) * S();
							inst.step = d * (role == 2 ? 0.5f : b.surrender ? 0.45f : shooting ? std::max(len - shootFrom, 0.0f) / len : 1 - (1 - kBattleCloseIn) * S() / len);
						}
					}
					if (!art.shadow.empty())
						if ((inst.shadow = model(art.shadow, {}, nullptr, false, true)))
						{
							inst.shadowNode = art.shadowNode.empty() ? -1 : lm->model.findNode(art.shadowNode);
							inst.shadowScale = art.shadowScale;
						}
					units.push_back(std::move(inst));
				}
			}
			// (a walker's walk is laid out; one that has none, never shown before, is not drawn)
			for (auto& w : walkers)
				w.second.moveSteps.clear();
			std::erase_if(walkers, [&](const auto& w) { return !motions.contains(w.first); });
		}

		// ------------------------------------------------------------ drawing

		// Wrapped maps: which copy of the world (offset in X) is nearest the camera.
		float wrapOffset(float x) const
		{
			if (!map.wrapX)
				return 0;
			const float w = worldW();
			return std::round((renderer.camera().target.x - x) / w) * w;
		}

		Vec3 flagPosition(const UnitView& u) const
		{
			const uint64_t key = uint64_t(uint32_t(u.owner)) << 32 | uint32_t(u.id);
			Vec3 at = centre(u.x, u.y);
			if (const auto it = unitPositions.find(key); it != unitPositions.end())
				at = it->second;
			const float yaw = renderer.camera().yaw, extent = S() * 0.5f;
			at += Vec3{ -std::sin(yaw), std::cos(yaw), 0 } * (map.flagOffset.x * extent);
			at += Vec3{ -std::cos(yaw), -std::sin(yaw), 0 } * (map.flagOffset.y * extent);
			at.z = ground(at.x, at.y);
			at.x += wrapOffset(at.x);
			return at;
		}

		struct FlagDraw { Vec3 top, clothBottom; bool medallions = false; };
		std::map<int, FlagDraw> flagDraws; // projected by the overlay for health and stack counts

		float flagZoom() const { return fader(map.flagScale, 1); }

		// A CIV4DetailManager fader at the camera's distance: between its keys, the nearest
		// one's beyond them.
		float fader(const std::vector<std::pair<float, float>>& keys, float none) const
		{
			if (keys.empty())
				return none;
			const float distance = renderer.camera().distance;
			const auto upper = std::ranges::upper_bound(keys, distance, {}, &std::pair<float, float>::first);
			if (upper == keys.begin())
				return upper->second;
			if (upper == keys.end())
				return keys.back().second;
			const auto& lower = *std::prev(upper);
			const float t = (distance - lower.first) / std::max(upper->first - lower.first, 1.0f);
			return lower.second + (upper->second - lower.second) * t;
		}

		// Over the flag, a medallion for each unit on the plot (up to the model's 7): for each of
		// the player's own units how it can move (green: not moved yet, yellow: moved and can go
		// on, red: cannot move), white for one that waits and for other players' units.
		bool drawMedallions(const UnitView& u, const Affine& place)
		{
			if (map.flagMedallions < 0 || size_t(map.flagMedallions) >= map.models.size())
				return false;
			const ModelArt& art = map.models[size_t(map.flagMedallions)];
			LoadedModel* lm = model(art.nif, art.kfm, nullptr, true);
			if (!lm || lm->medallions.empty())
				return false;
			// (the states' rows of Medallions.dds: "off" shows its empty row, "fortify" the white
			// one the original shows for a waiting unit and for others' units)
			const int shown = std::clamp(int(u.medallions.size()), 1, 7);
			anim::Pose pose = anim::Pose::bind(lm->model);
			for (int k = 1; k <= shown; ++k)
			{
				const uint32_t state = size_t(k) <= u.medallions.size() ? u.medallions[size_t(k - 1)] : 3;
				if (const auto it = lm->medallions.find(uint32_t(10 * k) + state); it != lm->medallions.end())
					it->second.apply(0, pose);
			}
			// (the billboard's other pieces are the winged coin of a unit that can be promoted)
			const auto& nodes = lm->model.nodes;
			for (size_t n = 0; n < nodes.size(); ++n)
				if (const int parent = nodes[n].parent; parent >= 0 && nodes[size_t(parent)].name.starts_with("UpgradeMedallion"))
				{
					int k = 0;
					pose.hidden[n] = std::sscanf(nodes[n].name.c_str(), "Medallion_%d", &k) == 1 ? k < 1 || k > shown : !u.promotionReady;
				}
			// (in the flag's own frame: they hang over its pole)
			auto world = lm->model.worldTransforms(pose.locals);
			for (auto& w : world)
				w = place * w;
			std::vector<scene::Material> materials;
			for (const auto& item : lm->model.items)
				materials.push_back(anim::animatedMaterial(item, pose));
			renderer.draw(*lm->gpu, world, lm->model.visibility(pose.hidden), materials);
			return true;
		}

		// The units' health bars as the original's billboards: a flat bar facing the camera, as
		// long as the unit's strength now (UnitView::healthBar: a whole Modern Armor's is
		// HEALTH_BAR_WIDTH / 2, a unit without strength has none). Green above 67 % of its hit
		// points, yellow above 34 %, red at 34 % and below (seen in Wine, testgames/shots/hpbars:
		// a swordsman at 68 HP green, 67 yellow, 35 yellow, 34 red). Its size is fixed on the
		// screen, times UNIT_HEALTH_BILLBOARD_SCALE, not by the distance: in Wine a whole
		// swordsman's bar (7.5 units with the best land strength 40) is 25 x 18 px of a 1800-px-high
		// view at zoom 0.12 (the fader 3) and 16 x 12 at zoom 0.3 (the fader 2), 1.5 times smaller,
		// where the distance alone made it 3 times smaller. A whole bar starts a third of its
		// length left of the plot's middle (in Wine a swordsman at damage 64 started where ours,
		// ending over the middle, did, and one at full health 4.5 px right of ours), behind the unit (UNIT_HEALTH_BILLBOARD_RADIUS) and straight up from the
		// ground (..._Z): in the scene, so what stands in front of it hides it. The colour fills it
		// from its left end (in Wine a column of swordsmen at damage 0 to 90 all start at the same
		// x), and after the colour comes a dark block where the lost health is: 0.25 of a whole
		// bar past the colour's end, 0.2 of it wide, cut off at the whole bar's end, the ground
		// under it 55 % darker (seen in Wine at zooms 0.12 and 0.3, damage 36 to 90; at 35 and
		// less it falls past the end, and none shows).
		scene::Model barModel;
		std::unique_ptr<GpuModel> barGpu;
		bool barTried = false;

		void drawHealthBars(const Frustum& frustum)
		{
			if (!barTried)
			{
				barTried = true;
				barModel.nodes.push_back({ "HealthBar" });
				scene::DrawItem bar;
				bar.node = 0;
				// (its right end at its origin, reaching left along x, z its height, facing -y)
				for (const auto [x, z] : { std::pair{ -1.0f, -0.5f }, { 0.0f, -0.5f }, { 0.0f, 0.5f }, { -1.0f, 0.5f } })
					bar.vertices.push_back({ { x, 0, z }, { 0, -1, 0 } });
				bar.indices = { 0, 1, 2, 0, 2, 3 };
				bar.material.lightingMode = 0;
				bar.material.cull = scene::Cull::None;
				barModel.items.push_back(std::move(bar));
				barGpu = renderer.upload(barModel, assets, AssetLocation{});
			}
			if (!barGpu)
				return;
			const Camera& camera = renderer.camera();
			const Vec3 eye = camera.eye();
			Vec3 toward{ eye.x - camera.target.x, eye.y - camera.target.y, 0 };
			const float length = std::sqrt(toward.x * toward.x + toward.y * toward.y);
			toward = length > 1e-3f ? toward * (1 / length) : Vec3{ 0, -1, 0 };
			const Vec3 right{ -toward.y, toward.x, 0 }, up = camera.up(), facing = cross(up, right); // (it faces the camera)
			const float unit = S() / 180; // (the faders are in the original's units: 180 a plot)
			const float scale = fader(map.healthScale, 2);
			const Vec3 forward = normalize(camera.target - eye);
			const float tanHalf = std::tan(camera.fovY / 2);
			const float radius = fader(map.healthRadius, -60) * unit, z = fader(map.healthZ, 75) * unit;
			std::vector<scene::Material> material(1, barModel.items[0].material);
			scene::Material lost = barModel.items[0].material;
			lost.emissive = { 0, 0, 0 };
			lost.alphaBlend = true, lost.srcBlend = scene::Blend::SrcAlpha, lost.dstBlend = scene::Blend::InvSrcAlpha;
			lost.alpha = 0.55f;
			lost.zWrite = false;
			for (const UnitView& u : map.units)
			{
				const int plot = u.x + u.y * map.width;
				const float health = std::clamp(u.health, 0.0f, 1.0f), width = u.healthBar * unit;
				// (none on a unit fighting, while its battle is shown: its damage is already the
				// battle's end, and the original shows no bar until the fight is over; seen in Wine)
				if ((fog && !map.plots[size_t(plot)].visible) || width <= 0 || u.battle >= 0)
					continue;
				Vec3 at = centre(u.x, u.y);
				if (const auto it = unitPositions.find(uint64_t(uint32_t(u.owner)) << 32 | uint32_t(u.id)); it != unitPositions.end())
					at = it->second;
				at = at + toward * radius;
				at.z = ground(at.x, at.y);
				// (..._Z straight up from the ground, not along the screen's up: seen in Wine,
				// testgames/shots/hpbars, swordsmen at zooms 0.12 and 0.3, the bars along the
				// screen's up stood 19 and 11 px of 900 too high, straight up within 2 px)
				at.z += z;
				at.x += wrapOffset(at.x);
				// (a part of the view's height at the bar's depth, as world units)
				const float view = 2 * std::max(dot(at - eye, forward), 1.0f) * tanHalf;
				const float height = 0.00333f * scale * view, barLength = 0.000617f * u.healthBar * scale * view;
				// (the whole bar: the unit's strength at full health)
				const float whole = health > 0.001f ? barLength / health : barLength;
				if (!frustum.sphere(at, whole))
					continue;
				// (a piece of the bar, from..to along it from the whole bar's left end, a third of
				// it left of the plot's middle)
				constexpr float kStart = 0.33f;
				const auto piece = [&](float from, float to, const scene::Material& m) {
					Affine place;
					place.translation = at + right * (to - kStart * whole);
					for (int r = 0; r < 3; ++r)
					{
						place.rotation.m[size_t(r)][0] = (r == 0 ? right.x : r == 1 ? right.y : right.z) * (to - from);
						place.rotation.m[size_t(r)][1] = r == 0 ? facing.x : r == 1 ? facing.y : facing.z;
						place.rotation.m[size_t(r)][2] = (r == 0 ? up.x : r == 1 ? up.y : up.z) * height;
					}
					const Affine world[] = { place };
					const uint8_t visible[] = { 1 };
					renderer.draw(*barGpu, world, visible, std::span(&m, 1));
				};
				const int percent = int(std::lround(health * 100));
				const nif::Color3 colour = percent > 67 ? nif::Color3{ 0, 1, 0 } : percent > 34 ? nif::Color3{ 1, 1, 0 } : nif::Color3{ 1, 0, 0 };
				material[0].emissive = colour;
				piece(0, barLength, material[0]);
				if (const float from = barLength + 0.25f * whole, to = std::min(from + 0.2f * whole, whole); to > from)
					piece(from, to, lost);
			}
		}

		// The plots' yield symbols as the original's (Art/Interface/Symbols/*.nif, from
		// CIV4YieldInfos.xml's SymbolPaths): a quad facing the camera in the scene, its bottom on
		// the ground. Seen in Wine: a unit standing in front of it hides it, but it stands whole
		// over a hill's slope, a mine, a cottage and a city's houses. So it is drawn after the
		// ground, the improvements and the cities, over them, and before the units, which then
		// cover it. Its size: CvPlot::getSymbolSize (on the map 0.8, a worked plot's
		// 1.2; on a city's screen, its plots' 1.2 and a worked one's 1.6) times 0.26 of a plot (seen
		// in Wine at zooms 0.15 to 0.45: a coin 0.105 of a plot times that size); its opacity
		// CvPlot::updateSymbolDisplay's. Each yield's stacks side by side, centred on the plot.
		struct Symbol { std::unique_ptr<GpuModel> gpu; scene::Material material; };
		std::unordered_map<std::string, Symbol> symbolGpu;

		// The world view (the camera out past DF_SKY's first distance): no units, flags nor borders,
		// clouds over the map. Seen in the original on Windows, on a map that does not wrap: the fog
		// of war, the cities and their bars stay.
		float skyShown() const { return map.skyFade.empty() ? 0 : std::clamp(fader(map.skyFade, 0), 0.0f, 1.0f); }

		// The light on the map's models, from its file: a directional light, shining along its node's x
		// axis (Gamebryo's), and an ambient one.
		void readSunLight()
		{
			const auto loc = map.sunLight.empty() ? std::nullopt : assets.locate(map.sunLight);
			if (!loc)
				return;
			try
			{
				const nif::File file = nif::parseFile(assets.read(*loc));
				const scene::Model nodes = scene::buildModel(file);
				const auto world = nodes.worldTransforms(nodes.bindLocals());
				ViewLight sun{ {}, {}, {} };
				bool found = false;
				for (size_t i = 0; i < nodes.nodes.size() && i < world.size(); ++i)
					if (const auto* light = file.get<nif::NiLight>(nodes.nodes[i].block); light && light->switchState)
					{
						const auto by = [&](const nif::Color3& c) { return Vec3{ c.r, c.g, c.b } * light->dimmer; };
						sun.ambient = sun.ambient + by(light->ambient);
						if (file.typeOf(nodes.nodes[i].block) == "NiDirectionalLight" && !found)
						{
							const auto& r = world[i].rotation.m;
							sun.direction = { r[0][0], r[1][0], r[2][0] };
							sun.color = by(light->diffuse);
							found = true;
						}
					}
				if (found)
					renderer.setSunLight(sun);
			}
			catch (const std::exception& e)
			{
				problem(std::format("{}: {}", map.sunLight, e.what()));
			}
		}

		// The globe on the Hex Map mod's map: a copy of the map (the one dx east of it) that lies wholly
		// round the far side. The hexagons' world is less high than the squares', so the globe is
		// smaller and two maps go once round it: such a copy would come out again on the near side,
		// on top of the copy that belongs there and all but level with it (the far ground's two
		// pictures showed through each other in streaks, the clouds twice). It is left out.
		bool roundFarSide(float dx) const
		{
			if (!hex() || dx == 0)
				return false;
			const GlobeShape g = renderer.globeShape();
			if (g.radius <= 0 || g.morph <= 0)
				return false;
			constexpr float kFarSide = std::numbers::pi_v<float> / 2 + 0.2f;
			const float from = (dx - g.x) * g.across / g.radius, to = (dx + worldW() - g.x) * g.across / g.radius;
			return from > kFarSide || to < -kFarSide;
		}

		// The clouds: their picture once over the whole map, north up, drifting east by 0.02 of the
		// map's width a second. Measured in the original on a 52x32 map (the picture fitted to twelve
		// views of the open sea: size, place and drift; correlation 0.91 to 0.96). Their light too:
		// white comes out as 0.91, 0.86, 0.76.
		Symbol cloudGpu;
		std::string cloudsOf; // (the picture and the map's size it was made for)
		void drawClouds()
		{
			const float shown = skyShown();
			if (shown <= 0 || map.cloudTexture.empty() || map.width <= 0 || map.height <= 0)
				return;
			const std::string key = map.cloudTexture + ' ' + std::to_string(map.width) + 'x' + std::to_string(map.height);
			if (cloudsOf != key)
			{
				cloudsOf = key;
				cloudGpu = {};
				scene::Model m;
				m.nodes.push_back({ "Clouds" });
				scene::DrawItem sheet;
				sheet.node = 0;
				// (a quad every two plots: the globe bends it)
				const int W = std::max(map.width / 2, 1), H = std::max(map.height / 2, 1);
				for (int y = 0; y <= H; ++y)
					for (int x = 0; x <= W; ++x)
					{
						const float u = float(x) / float(W), v = float(y) / float(H);
						scene::Vertex vertex{ { u * worldW(), v * worldH(), map.cloudHeight * S() / 180 }, { 0, 0, 1 } };
						vertex.uv = { u, 1 - v };
						sheet.vertices.push_back(vertex);
						if (x < W && y < H)
						{
							const auto a = uint32_t(y * (W + 1) + x), b = a + uint32_t(W) + 1;
							for (const uint32_t i : { a, a + 1, b + 1, a, b + 1, b })
								sheet.indices.push_back(i);
						}
					}
				auto& material = sheet.material;
				material.baseTexture = map.cloudTexture;
				material.lightingMode = 0;
				material.emissive = { 0.91f, 0.86f, 0.76f };
				material.alphaBlend = true;
				material.zWrite = false;
				material.blendUnsorted = true;
				cloudGpu.material = material;
				m.items.push_back(std::move(sheet));
				cloudGpu.gpu = renderer.upload(m, assets, AssetLocation{});
			}
			if (!cloudGpu.gpu)
				return;
			renderer.drawBlendedNow();
			std::vector<scene::Material> material{ cloudGpu.material };
			material[0].alpha = shown;
			material[0].baseUv.enabled = true;
			material[0].baseUv.translation.x = std::fmod(time * 0.02f, 1.0f);
			for (const float dx : map.wrapX ? std::vector<float>{ -worldW(), 0, worldW() } : std::vector<float>{ 0 })
			{
				if (roundFarSide(dx))
					continue;
				const Affine world[] = { translation({ dx, 0, 0 }) };
				const uint8_t visible[] = { 1 };
				renderer.draw(*cloudGpu.gpu, world, visible, material);
			}
		}

		// Round the globe (a map that wraps, seen from far out): the night sky behind it, and an ice cap
		// from the map's south and north edges to the poles. The models, pictures and sizes are the
		// original's (CIV4ArtDefines_Misc.xml, CIV4DetailManager.xml).
		struct GlobePart { std::string of; scene::Model model; std::unique_ptr<GpuModel> gpu; };
		GlobePart nightSky, caps[2];

		// The part's file read, if it has changed; whether it is to be uploaded.
		// uvSet: which of its sets of coordinates its picture is laid by.
		bool globePart(GlobePart& part, const std::string& file, const std::string& key, uint32_t uvSet, std::optional<AssetLocation>& loc)
		{
			if (part.of == key)
				return false;
			part.of = key;
			part.gpu = nullptr;
			try
			{
				loc = file.empty() ? std::nullopt : assets.locate(file);
				if (!loc)
					return false;
				nif::File model = nif::parseFile(assets.read(*loc));
				for (const auto& block : model.blocks)
					if (auto* t = dynamic_cast<nif::NiTexturingProperty*>(block.get()); t && t->maps[nif::kTexBase])
						t->maps[nif::kTexBase]->uvSet = uvSet;
				part.model = scene::buildModel(model);
				return true;
			}
			catch (const std::exception&)
			{
				return false; // (none drawn)
			}
		}

		// World units to a unit of the ice cap's model: GLOBE_CAP_RADIUS, the model's radius in its own
		// middle plane, is the globe's where the map ends. (Put so, its outline follows the original's in
		// three views within 7 pixels of a picture 960 wide; the best fit of all, within 6.)
		float globeCapScale(const GlobeShape& g) const
		{
			return (g.radius - g.curve + g.curve * std::cos(worldH() / 2 / g.curve)) / std::max(map.capRadius, 1.0f);
		}

		void drawNightSky()
		{
			if (!renderer.globe())
				return;
			const GlobeShape g = renderer.globeShape();
			std::optional<AssetLocation> loc;
			if (globePart(nightSky, map.nightSkyModel, map.nightSkyModel, 0, loc))
			{
				for (auto& item : nightSky.model.items)
				{
					item.material.zTest = item.material.zWrite = false;
					item.material.alphaBlend = item.material.alphaTest = false;
					item.material.cull = scene::Cull::None;
				}
				nightSky.gpu = renderer.upload(nightSky.model, assets, *loc);
			}
			if (!nightSky.gpu)
				return;
			// A ball round the globe's middle that turns with it, as its file has it when the map's west
			// edge is looked at. (Found by the stars beside the globe in seven views of the original, held
			// against the model's picture on the ball: its radius about 360 plots on a map 52 high.)
			const float lat0 = (g.y - g.equator) / g.curve, lon0 = g.x * g.across / g.radius;
			const float cl = std::cos(lon0), sl = std::sin(lon0), ct = std::cos(lat0), st = std::sin(lat0);
			const float rim0 = g.radius - g.curve + g.curve * ct, north0 = g.curve * st;
			Affine at;
			at.rotation.m[0] = { cl, 0, -sl };
			at.rotation.m[1] = { -sl * st, ct, -cl * st };
			at.rotation.m[2] = { sl * ct, st, cl * ct };
			at.translation = { g.x, g.y - north0 * ct + rim0 * st, -north0 * st - rim0 * ct };
			at.scale = map.nightSkyScale * 0.0173f * worldH();
			std::vector<Affine> world = nightSky.model.worldTransforms(nightSky.model.bindLocals());
			for (Affine& n : world)
				n = at * n;
			const std::vector<uint8_t> visible(world.size(), 1);
			renderer.bendWithGlobe(false);
			renderer.draw(*nightSky.gpu, world, visible, {});
			renderer.bendWithGlobe(true);
		}

		// The cap is half a dome, its flat side away from who looks. Its points are put where the flat map
		// would have them (so many plots past its edge, so high), and bend into the globe with it. Its
		// picture lies by the model's second set of coordinates (seen in the original: the ice is
		// bright to far past the map's edge; by the first set it turns black right there).
		void drawIceCaps()
		{
			if (!renderer.globe() || map.capRadius <= 0)
				return;
			const GlobeShape g = renderer.globeShape();
			const float stands = g.curve * std::sin(worldH() / 2 / g.curve), size = globeCapScale(g);
			for (const int side : { -1, 1 })
			{
				GlobePart& cap = caps[side > 0];
				std::optional<AssetLocation> loc;
				if (globePart(cap, map.capModel, map.capModel + ' ' + std::to_string(map.width) + 'x' + std::to_string(map.height) + ' ' + std::to_string(g.radius), 1, loc))
				{
					const auto places = cap.model.worldTransforms(cap.model.bindLocals());
					for (auto& item : cap.model.items)
					{
						const Affine place = item.node >= 0 ? places[size_t(item.node)] : Affine{};
						for (auto& v : item.vertices)
						{
							const Vec3 p = place.point(v.position);
							const float rim = std::hypot(p.x, p.y) * size - (g.radius - g.curve), north = stands + p.z * size;
							const float lat = std::atan2(north, rim);
							v.position = { std::atan2(p.x, -p.y) * g.radius / g.across, g.equator + side * lat * g.curve, std::hypot(rim, north) - g.curve + map.capBias * size };
							// (our own: the two are nearly one surface where the cap goes on under the map; a little
							// over the map's end, then down under it, so that it meets the ice there as in the original)
							const float under = worldH() / 2 - std::abs(v.position.y - g.equator);
							v.position.z += under < S() / 2 ? 0.25f * S() : -0.2f * under;
							v.normal = { 0, 0, 1 }; // (lit as the flat map's ground, as the rest of the globe)
						}
						// (mirrored for the south: its faces' order turned round, or they would be lit from behind)
						for (size_t i = 0; side < 0 && i + 2 < item.indices.size(); i += 3)
							std::swap(item.indices[i], item.indices[i + 1]);
						item.node = 0;
						item.material.cull = scene::Cull::None;
						item.material.blendUnsorted = true;
						item.material.zTest = item.material.zWrite = true;
					}
					cap.model.nodes.resize(1);
					cap.gpu = renderer.upload(cap.model, assets, *loc);
				}
				if (!cap.gpu)
					continue;
				const Affine world[] = { translation({ g.x, 0, 0 }) };
				const uint8_t visible[] = { 1 };
				renderer.draw(*cap.gpu, world, visible, {});
			}
		}

		// The ground from far out. Past DF_GLOBE_TERRAIN's keys (6000 to 6400) the original draws no
		// live ground but one picture of the whole map from straight above, lying flat: the land with
		// its hills and peaks, trees, rivers, roads, improvements and the sea, still. The cities stay
		// live over it. Measured on the original: its detail ends at 13.7 points a plot eastwards and
		// about 20 northwards on a 150x100 map, finer on an 84x52 one, so the picture is 2048 x 2048
		// whatever the map's size.
		static constexpr uint32_t kFarSize = 2048, kFarLevels = 12;
		OffscreenTarget farTarget;
		uint64_t farKey = 0;
		std::string farOf; // (the map's size the sheet was made for)
		Symbol farSheet;
		float farShown() const { return fader({ { map.farGroundFrom, 0.0f }, { std::max(map.globeDistance, map.farGroundFrom + 1), 1.0f } }, 0); }

		// What the picture shows, as one number.
		uint64_t farGroundKey() const
		{
			uint64_t k = 1469598103934665603ull;
			const auto add = [&](uint64_t v) { k = (k ^ v) * 1099511628211ull; };
			add(uint64_t(map.width)), add(uint64_t(map.height)), add(uint64_t(artGeneration)), add(artReloads);
			for (const uint8_t v : shape)
				add(v);
			for (const int32_t v : featureKey)
				add(uint64_t(uint32_t(v)));
			for (const uint64_t v : decorKey)
				add(v);
			for (const PlotView& p : map.plots)
				add(uint64_t(uint32_t(p.terrain)) << 16 ^ uint64_t(uint8_t(p.riverSouthFlow)) << 8 ^ uint64_t(uint8_t(p.riverEastFlow)));
			return k | 1;
		}

		// The sheet it is drawn on: a quad a plot, for the globe to bend.
		void drawFarGround(float shown)
		{
			if (shown <= 0 || !farTarget.color)
				return;
			const std::string size = std::to_string(map.width) + 'x' + std::to_string(map.height) + (hex() ? "h" : "");
			if (farOf != size)
			{
				farOf = size;
				scene::Model model;
				model.nodes.push_back({ "FarGround" });
				scene::DrawItem sheet;
				sheet.node = 0;
				for (int y = 0; y <= map.height; ++y)
					for (int x = 0; x <= map.width; ++x)
					{
						scene::Vertex vertex{ { float(x) * S(), float(y) * S(), 0 }, { 0, 0, 1 } };
						// (hexagons: the same sheet over their world's size)
						if (hex())
							vertex.position = { float(x) / float(map.width) * worldW(), float(y) / float(map.height) * worldH(), 0 };
						vertex.uv = { float(x) / float(map.width), 1 - float(y) / float(map.height) };
						sheet.vertices.push_back(vertex);
						if (x < map.width && y < map.height)
						{
							const auto a = uint32_t(y * (map.width + 1) + x), b = a + uint32_t(map.width) + 1;
							for (const uint32_t i : { a, a + 1, b + 1, a, b + 1, b })
								sheet.indices.push_back(i);
						}
					}
				sheet.material.baseClamp = scene::TexClamp::ClampClamp;
				sheet.material.lightingMode = 0;
				sheet.material.emissive = { 1, 1, 1 }; // (the light is in the picture)
				sheet.material.blendUnsorted = true;
				farSheet = {};
				farSheet.material = sheet.material;
				model.items.push_back(std::move(sheet));
				farSheet.gpu = renderer.upload(model, assets, AssetLocation{});
			}
			if (!farSheet.gpu)
				return;
			renderer.setPicture(*farSheet.gpu, farTarget);
			// (coming in over the live ground, whatever that stands up; alone, it is the ground)
			std::vector<scene::Material> material{ farSheet.material };
			const bool alone = shown >= 1;
			material[0].alpha = shown;
			material[0].alphaBlend = !alone;
			material[0].zTest = material[0].zWrite = alone;
			renderer.drawBlendedNow();
			for (const float dx : map.wrapX ? std::vector<float>{ -worldW(), 0, worldW() } : std::vector<float>{ 0 })
			{
				if (roundFarSide(dx))
					continue;
				const Affine world[] = { translation({ dx, 0, 0 }) };
				const uint8_t visible[] = { 1 };
				renderer.draw(*farSheet.gpu, world, visible, material);
			}
			renderer.drawBlendedNow();
		}

		scene::Model symbolModel(const std::string& texture) const
		{
			scene::Model m;
			m.nodes.push_back({ "Symbol" });
			scene::DrawItem quad;
			quad.node = 0;
			// (x across, z up, facing -y; its bottom middle at its origin)
			for (const auto [x, z, u, v] : { std::array{ -0.5f, 0.0f, 0.0f, 1.0f }, { 0.5f, 0.0f, 1.0f, 1.0f }, { 0.5f, 1.0f, 1.0f, 0.0f }, { -0.5f, 1.0f, 0.0f, 0.0f } })
			{
				scene::Vertex vertex{ { x, 0, z }, { 0, -1, 0 } };
				vertex.uv = { u, v };
				quad.vertices.push_back(vertex);
			}
			quad.indices = { 0, 1, 2, 0, 2, 3 };
			quad.material.baseTexture = texture;
			quad.material.baseClamp = scene::TexClamp::ClampClamp;
			quad.material.lightingMode = 0;
			quad.material.emissive = { 1, 1, 1 };
			quad.material.alphaBlend = true;
			// (over the ground, the improvements and the cities, drawn when it comes, between them
			// and the units (see drawYieldSymbols); against the units by depth: a unit in front of a
			// symbol hides it, a symbol in front of a unit covers it (seen in Wine: Roma's units,
			// and the films of backlog #132, the bread on a selected settler's plot over the man).
			// So no depth test, but its depth written where it is drawn: the units after it test
			// against that.)
			quad.material.zTest = false;
			quad.material.zWrite = quad.material.zWriteUntested = true;
			quad.material.alphaTest = true;
			quad.material.alphaRef = 64;
			quad.material.blendUnsorted = true;
			quad.material.cull = scene::Cull::None;
			m.items.push_back(std::move(quad));
			return m;
		}

		// In two goes. Before the units (clearOnly): each symbol's shape pushed out to the far
		// plane, its depth alone, so that nothing drawn before it (a hill, a mine, a city) hides
		// the symbol later. After the units: the symbols, blended, depth tested and not written,
		// as their NIFs say ("zMode10", NiAlphaProperty blend SrcAlpha/InvSrcAlpha): a unit in
		// front hides a symbol, a unit behind shows through it. Seen in Wine
		// (wine-settler/select-settler.png): the selected settler's legs through the bread.
		void drawYieldSymbols(const Frustum& frustum, const MapView::Options& options, bool clearOnly)
		{
			// (only near the ground: none from 32 plots away, as the original's beyond zoom 0.5)
			if (!options.yields || renderer.camera().distance > 32 * S())
				return;
			const Camera& camera = renderer.camera();
			const Vec3 eye = camera.eye();
			Vec3 toward{ eye.x - camera.target.x, eye.y - camera.target.y, 0 };
			const float length = std::sqrt(toward.x * toward.x + toward.y * toward.y);
			toward = length > 1e-3f ? toward * (1 / length) : Vec3{ 0, -1, 0 };
			const Vec3 right{ -toward.y, toward.x, 0 }, up = camera.up(), facing = cross(up, right);
			const int stackSize = std::max(map.maxYieldStack, 1);
			std::vector<scene::Material> material(1);
			// (the cities' and improvements' blended pieces first, which would otherwise come at
			// the frame's end, over the symbols)
			renderer.drawBlendedNow();
			for (int y = 0; y < map.height; ++y)
				for (int x = 0; x < map.width; ++x)
				{
					const PlotView& p = map.plots[size_t(x) + size_t(y) * size_t(map.width)];
					if ((options.cityScreen && !p.cityWorkable) || (fog && !p.revealed))
						continue;
					// (CvPlot::updateSymbols: a symbol per MAX_YIELD_STACK of the largest yield; each
					// holds every yield the plot has, up to a stack of it, in its own place)
					int types = 0, maxYield = 0;
					for (int k = 0; k < 3; ++k)
						if (p.yields[k] > 0)
							++types, maxYield = std::max(maxYield, int(p.yields[k]));
					if (types == 0)
						continue;
					const int layers = (maxYield + stackSize - 1) / stackSize;
					const float symbol = options.cityScreen ? (p.worked ? 1.6f : 1.2f) : (p.worked ? 1.2f : 0.8f);
					const float alpha = options.cityScreen ? (p.worked ? 1.0f : 0.8f) : (p.worked ? 0.8f : 0.6f);
					// (the yields 0.7 of a symbol apart, as #55 had it: in Wine 0.14 to 0.16 of a plot
					// at size 0.8, a little more than CvPlot::getSymbolOffsetX's 28 units times the size)
					const float size = 0.26f * S() * symbol, step = size * 0.7f;
					Vec3 centre = this->centre(x, y);
					centre.x += wrapOffset(centre.x);
					if (!frustum.sphere(centre, S()))
						continue;
					// (the yields side by side, centred on the plot; each further symbol drawn over the
					// one before, a little to the right and nearer the camera: seen in Wine, the slice
					// of a sixth food in front of the five's loaf, low on it, the single hammer and
					// coin in front of their piles; about 0.02 of a plot to the right at size 0.8)
					for (int layer = 0; layer < layers; ++layer)
						for (int k = 0, slot = 0; k < 3; ++k)
						{
							if (p.yields[k] <= 0)
								continue;
							const float along = step * (float(slot++) - float(types - 1) / 2) + float(layer) * 5 * symbol * S() / 180;
							const int count = std::min(int(p.yields[k]) - layer * stackSize, stackSize);
							if (count <= 0)
								continue;
							const auto& icons = map.yieldIcons[size_t(k)];
							if (size_t(count) > icons.size() || icons[size_t(count - 1)].empty())
								continue;
							const std::string& texture = icons[size_t(count - 1)];
							auto& sym = symbolGpu[texture];
							if (!sym.gpu)
							{
								const scene::Model m = symbolModel(texture);
								sym.material = m.items[0].material;
								sym.gpu = renderer.upload(m, assets, AssetLocation{});
							}
							if (!sym.gpu)
								continue;
							// (CvPlot::getSymbolOffsetY: 40 of the original's units south of the plot's
							// middle; the NIF's quad stands 1 unit over the ground, or over the water)
							Vec3 at = centre + right * along + toward * (float(layer) * 12 * symbol * S() / 180) + Vec3{ 0, -40 * S() / 180, 0 };
							at.z = std::max(ground(at.x, at.y), 0.012f * S()) + S() / 180;
							// (in front of its own plot's units, behind the next plot's: half a plot
							// nearer the eye along its line of sight, as much smaller, so it covers the
							// same pixels. Seen in Wine: the bread on a selected settler's plot over the
							// man, the films of backlog #132; a unit on the plot in front over a symbol.)
							float scale = size;
							const Vec3 d = eye - at;
							if (const float dl = std::sqrt(d.x * d.x + d.y * d.y + d.z * d.z); dl > 1e-3f)
							{
								const float k = std::min(0.5f * S(), 0.5f * dl) / dl;
								at = at + d * k;
								scale = size * (1 - k);
							}
							Affine place;
							place.translation = at;
							for (int r = 0; r < 3; ++r)
							{
								place.rotation.m[size_t(r)][0] = (r == 0 ? right.x : r == 1 ? right.y : right.z) * scale;
								place.rotation.m[size_t(r)][1] = r == 0 ? facing.x : r == 1 ? facing.y : facing.z;
								place.rotation.m[size_t(r)][2] = (r == 0 ? up.x : r == 1 ? up.y : up.z) * scale;
							}
							material[0] = sym.material;
							material[0].alpha = alpha;
							// (the fog of war of its own plot, all over it: drawn south of the plot's
							// middle and moved towards the eye, it lies over the plot in front, and a
							// visible plot's symbols were dimmed by that plot's fog. A hill seen from
							// two plots away is visible while the plot in front of it is not.)
							material[0].fogAtPoint = true;
							material[0].fogPoint[0] = centre.x;
							material[0].fogPoint[1] = centre.y;
							if (clearOnly)
							{
								// (the same pixels from the eye, 0.9 of the way to the far plane)
								const Vec3 ray = place.translation - eye;
								const float rl = std::sqrt(ray.x * ray.x + ray.y * ray.y + ray.z * ray.z);
								const float push = rl > 1e-3f ? std::max(1.0f, 0.9f * (camera.distance * 20 + 1000) / rl) : 1.0f;
								place.translation = eye + ray * push;
								for (auto& row : place.rotation.m)
									for (float& v : row)
										v *= push;
								material[0].alpha = 1;
								material[0].srcBlend = scene::Blend::Zero;
								material[0].dstBlend = scene::Blend::One;
							}
							else
							{
								material[0].zTest = true;
								material[0].zWrite = material[0].zWriteUntested = false;
							}
							const Affine world[] = { place };
							const uint8_t visible[] = { 1 };
							renderer.draw(*sym.gpu, world, visible, material);
						}
				}
		}

		void drawFlags(const Frustum& frustum)
		{
			flagDraws.clear();
			// BtS drops the flags at its last zoom step, where the camera reaches its minimum.
			// Out, they stay as long as the units, up to the globe view (seen in the original on
			// Windows: at every notch of the wheel up to the last before it, and the health bars too).
			if (renderer.camera().distance <= map.cameraMinDistance + 0.5f)
				return;
			for (const UnitView& u : map.units)
			{
				const int plot = u.x + u.y * map.width;
				if ((fog && !map.plots[size_t(plot)].visible) || u.shownOwner < 0 || size_t(u.shownOwner) >= map.players.size())
					continue;
				// (a unit fighting has no flag, nor its health light, while its battle is shown: the
				// original's, attacker and defender, Combat Zoom on or off; seen in Wine)
				if (u.battle >= 0)
					continue;
				const PlayerView& owner = map.players[size_t(u.shownOwner)];
				const Vec3 at = flagPosition(u);
				if (owner.flagModel < 0 || size_t(owner.flagModel) >= map.models.size() || !frustum.sphere(at, 2 * S()))
					continue;
				const ModelArt& art = map.models[size_t(owner.flagModel)];
				const auto* decal = flagArt.flag(owner.flagDecal, owner.primary, owner.secondary, owner.whiteFlag);
				LoadedModel* lm = decal ? model(art.nif, art.kfm, decal) : nullptr;
				if (!lm || lm->bounds.empty())
					continue;
				const float scale = art.scale * flagZoom();
				const Affine place = placement(at + Vec3{ 0, 0, -lm->bounds.min.z * scale },
					renderer.camera().yaw + std::numbers::pi_v<float> / 2, scale);
				if (u.selected && map.flagGlow >= 0 && size_t(map.flagGlow) < map.models.size())
				{
					const ModelArt& glow = map.models[size_t(map.flagGlow)];
					if (LoadedModel* g = model(glow.nif, glow.kfm))
					{
						std::vector<Affine> world;
						for (const auto& w : g->bindWorld)
							world.push_back(place * w);
						renderer.draw(*g->gpu, world, g->bindVisible);
					}
				}
				anim::Pose pose = anim::Pose::bind(lm->model);
				if (lm->idle && !frozen)
					lm->idle->apply(time + unitFloat(hash(u.x, u.y, u.id)) * lm->idle->duration(), pose);
				auto world = lm->model.worldTransforms(pose.locals);
				for (auto& w : world)
					w = place * w;
				renderer.draw(*lm->gpu, world, lm->model.visibility(pose.hidden));
				const float height = lm->bounds.max.z - lm->bounds.min.z;
				flagDraws[plot] = { place.point({ 0, 0, lm->bounds.max.z }), place.point({ 0, 0, lm->bounds.max.z - height * 0.47f }),
					drawMedallions(u, place) };
			}
		}

		TerrainConstants terrainConstants(const MapView::Options& options) const
		{
			TerrainConstants tc{};
			tc.mapW = map.width;
			tc.mapH = map.height;
			tc.wrapX = map.wrapX;
			tc.wrapY = map.wrapY;
			tc.plotSize = S();
			tc.terrainCount = uint32_t(map.terrains.size());
			tc.showGrid = options.grid;
			tc.showBorders = options.borders;
			tc.showFog = options.fog;
			tc.waterZ = 0;
			for (size_t t = 0; t < kGridTerrains; ++t)
				std::memcpy(tc.gridLines[t], gridLines.empty() ? kDefaultGridLine.data() : gridLines[std::min(t, gridLines.size() - 1)].data(), sizeof(tc.gridLines[t]));
			for (size_t i = 0; i < std::min(map.players.size(), kMaxPlayers); ++i)
			{
				const Color& c = map.players[i].primary;
				tc.playerColors[i][0] = c.r;
				tc.playerColors[i][1] = c.g;
				tc.playerColors[i][2] = c.b;
				tc.playerColors[i][3] = 1;
			}
			return tc;
		}

		// The ground's mesh, in every copy of the map in view (wrapping), with a pipeline whose
		// fragment shader takes the terrain's seven textures.
		void drawGround(const Frustum& frustum, SDL_GPUGraphicsPipeline* pipeline, TerrainConstants& tc)
		{
			std::vector<float> copies{ 0 };
			if (map.wrapX)
				copies = { -worldW(), 0, worldW() };
			const auto visibleCopy = [&](float dx) {
				const Vec3 c{ worldW() / 2 + dx, worldH() / 2, 0 };
				return frustum.sphere(c, length(Vec3{ worldW(), worldH(), 0 }) / 2 + map.peakScale * S());
			};
			if (terrainSamplerGeneration != renderer.samplerGeneration())
				makeTerrainSamplers();
			renderer.reserveSamplers(7);
			SDL_GPURenderPass* pass = renderer.pass();
			renderer.bindPipeline(pipeline);
			const SDL_GPUTextureSamplerBinding textures[7] = { { plotTex->texture, sampler }, { atlasTex->texture, sampler },
				{ decalTex->texture, detailWrap }, { detailTex->texture, detailWrap }, { cellTex->texture, sampler }, { borderTex->texture, sampler },
				{ borderArtTex->texture, sampler } };
			SDL_BindGPUFragmentSamplers(pass, 0, textures, 7);
			const SDL_GPUBufferBinding vbb{ vb->buffer, 0 }, ibb{ ib->buffer, 0 };
			SDL_BindGPUVertexBuffers(pass, 0, &vbb, 1);
			SDL_BindGPUIndexBuffer(pass, &ibb, SDL_GPU_INDEXELEMENTSIZE_32BIT);
			for (const float dx : copies)
			{
				if (!visibleCopy(dx))
					continue;
				tc.offset[0] = dx;
				SDL_PushGPUVertexUniformData(renderer.commands(), 1, &tc, sizeof(tc));
				SDL_PushGPUFragmentUniformData(renderer.commands(), 1, &tc, sizeof(tc));
				SDL_DrawGPUIndexedPrimitives(pass, indexCount, 1, 0, 0, 0);
			}
		}

		void drawTerrain(const Frustum& frustum, const MapView::Options& options)
		{
			if (!vb || !atlasTex || !plotTex || !detailTex || !decalTex || !cellTex || !borderTex || !borderArtTex)
				return;
			TerrainConstants tc = terrainConstants(options);
			drawGround(frustum, groundPipelinesFor(renderer.passSamples()).terrain, tc);
		}

		// The culture borders (Options::borders): over the ground above the water's level (pass
		// 1, before what stands on it) or under it (pass 2, after the water).
		void drawBorders(const Frustum& frustum, const MapView::Options& options, uint32_t part)
		{
			if (!options.borders || !vb || !atlasTex || !plotTex || !detailTex || !decalTex || !cellTex || !borderTex || !borderArtTex)
				return;
			TerrainConstants tc = terrainConstants(options);
			tc.showBorders = part;
			drawGround(frustum, groundPipelinesFor(renderer.passSamples()).border, tc);
		}

		void drawWater(const Frustum& frustum, const MapView::Options& options)
		{
			if (!waterVb || !waterTex || !plotTex)
				return;
			// The texture's two placements (Water.fx: mtxWaterTextureMat, ...Mat2): the plane's texture
			// scaling in texture units a world unit, scrolled at its rates, the second the other way
			// (measured in the original: two patterns drifting apart east and west, a little north and
			// south, each about 0.0048 texture units a second: the rates are per frame at 30 a second).
			const float k = map.water.scale, t = time * kWaterFrames;
			WaterConstants wc{};
			wc.uv1[0] = k, wc.uv1[3] = k;
			wc.uv2[0] = k, wc.uv2[3] = k;
			wc.scroll[0] = map.water.rateU * t, wc.scroll[1] = map.water.rateV * t;
			wc.scroll[2] = -map.water.rateU * t, wc.scroll[3] = -map.water.rateV * t;
			for (float& v : wc.scroll)
				v -= std::floor(v);
			wc.alpha = map.water.alpha;
			wc.mapW = map.width;
			wc.mapH = map.height;
			wc.wrapX = map.wrapX;
			wc.wrapY = map.wrapY;
			wc.plotSize = S();
			wc.showFog = options.fog;
			wc.shore = kShoreDepth * S();
			wc.shoreWidth = kShoreWidth * S();

			std::vector<float> copies{ 0 };
			if (map.wrapX)
				copies = { -worldW(), 0, worldW() };
			renderer.reserveSamplers(2);
			SDL_GPURenderPass* pass = renderer.pass();
			renderer.bindPipeline(groundPipelinesFor(renderer.passSamples()).water);
			const SDL_GPUTextureSamplerBinding textures[2] = { { waterTex->texture, waterSampler }, { plotTex->texture, sampler } };
			SDL_BindGPUFragmentSamplers(pass, 0, textures, 2);
			const SDL_GPUBufferBinding vbb{ waterVb->buffer, 0 }, ibb{ waterIb->buffer, 0 };
			SDL_BindGPUVertexBuffers(pass, 0, &vbb, 1);
			SDL_BindGPUIndexBuffer(pass, &ibb, SDL_GPU_INDEXELEMENTSIZE_32BIT);
			for (const float dx : copies)
			{
				if (!frustum.sphere({ worldW() / 2 + dx, worldH() / 2, 0 }, length(Vec3{ worldW(), worldH(), 0 }) / 2))
					continue;
				wc.offset[0] = dx;
				SDL_PushGPUVertexUniformData(renderer.commands(), 1, &wc, sizeof(wc));
				SDL_PushGPUFragmentUniformData(renderer.commands(), 1, &wc, sizeof(wc));
				SDL_DrawGPUIndexedPrimitives(pass, waterIndexCount, 1, 0, 0, 0);
			}
		}

		static constexpr float kWaterFrames = 30; // a second: the plane's scroll rates are per frame
		// Of a plot: how deep the ground is under the shore, and over how much more depth the water
		// fades in there. Measured in the original: on a straight coast the water ends about a quarter
		// of a plot inside the water plot (the sand between is the coast's ground), and a lake of one
		// plot is water about 0.56 of a plot across; the ground's levels (baseLevel, blended between
		// plot centres) are that deep there.
		static constexpr float kShoreDepth = 0.042f;
		static constexpr float kShoreWidth = 0.003f;

		// Units grow as the camera moves away, as in the game (ALLOW_UNIT_SCALE_ADJUST_ON_ZOOM): by
		// CIV4DetailManager's UNIT_SCALE at the camera's distance.
		float figureZoom() const { return fader(map.unitScale, 1); }

		// Hidden by the fog of war: units the active team does not see; the rest where nothing
		// around has been seen (next to what has, it fades out with the ground: the shader
		// darkens the models as the terrain).
		bool fogged(const Instance& inst, bool needsSight) const
		{
			if (!fog || inst.plot < 0 || size_t(inst.plot) >= map.plots.size())
				return false;
			if (needsSight)
				return !map.plots[size_t(inst.plot)].visible;
			const int W = map.width, H = map.height, x = inst.plot % W, y = inst.plot / W;
			if (hex())
			{
				// (hexagons: the plot and its six neighbours)
				if (map.plots[size_t(inst.plot)].revealed)
					return false;
				std::array<std::pair<int, int>, 8> around;
				const int count = grid().neighbours(x, y, around);
				for (int k = 0; k < count; ++k)
					if (const PlotView* q = map.plot(around[size_t(k)].first, around[size_t(k)].second); q && q->revealed)
						return false;
				return true;
			}
			for (int dy = -1; dy <= 1; ++dy)
				for (int dx = -1; dx <= 1; ++dx)
				{
					int px = x + dx, py = y + dy;
					if (map.wrapX)
						px = (px + W) % W;
					if (map.wrapY)
						py = (py + H) % H;
					if (px >= 0 && py >= 0 && px < W && py < H && map.plots[size_t(px) + size_t(py) * size_t(W)].revealed)
						return false;
				}
			return true;
		}

		bool fog = false;

		// A fighting figure at its battle's time: the clip it plays and where in it (none: as
		// usual), whether it is gone (it died and faded), how far the attacker has stepped up.
		struct BattlePose
		{
			bool fighting = false, gone = false;
			const anim::Sequence* clip = nullptr;
			float at = 0, step = 0;
			bool dying = false;
			float dieLeft = -1; // (in its death clip: how long until it ends)
		};
		// The battle's first rounds that are first strikes, one side's alone (CvUnit::planBattle: as
		// many as the strikes one has more, or the other's figures killed in them by that many);
		// the ranged rounds after them (both sides ranged) are both sides'.
		static int firstStrikeRounds(const BattleView& b)
		{
			const int more = std::abs(b.firstStrikes[0] - b.firstStrikes[1]);
			if (more == 0)
				return 0;
			const int struck = b.firstStrikes[0] > b.firstStrikes[1] ? 1 : 0;
			int killed = 0, ranged = 0;
			for (const BattleRoundView& r : b.rounds)
				if (r.ranged)
					killed += r.killed[struck], ++ranged;
			return std::min(std::max(more, killed / more), ranged);
		}
		BattlePose battlePose(const Instance& inst) const
		{
			BattlePose p;
			if (inst.battle < 0 || size_t(inst.battle) >= map.battles.size())
				return p;
			const BattleView& b = map.battles[size_t(inst.battle)];
			const auto began = battleStarts.find(b.serial);
			if (began == battleStarts.end() || (b.rounds.empty() && !b.surrender))
				return p;
			const float slice = kBattleSliceSeconds, t = time - began->second, end = float(b.slices) * slice;
			if (t < 0 || t > end + 1)
				return p; // (over: as usual again)
			p.fighting = true;
			if (b.surrender)
			{
				// Giving itself up, as the original shows it: the attacker steps up and stays; the
				// other surrenders (its clip, else it stands), fades out over the last half second (its
				// XFadeOut, else it is gone at the end) and is not seen again until the game takes it.
				constexpr float fade = 0.5f;
				if (inst.attacking)
				{
					p.step = std::clamp(t / 0.6f, 0.0f, 1.0f);
					return p;
				}
				const LoadedModel& lm = *inst.model;
				if (t >= end - fade && lm.fadeOut)
				{
					p.clip = &*lm.fadeOut, p.at = std::min((t - (end - fade)) / fade * lm.fadeOut->duration(), lm.fadeOut->duration());
					p.gone = t >= end;
				}
				else if (t >= end)
					p.gone = true;
				else if (lm.surrender)
					p.clip = &*lm.surrender, p.at = std::min(t, lm.surrender->duration());
				return p;
			}
			// (the attackers run up while it is set up; they stay to its end, when the survivors stand
			// in their places again, as the original's do)
			p.step = std::clamp(t / kBattleRunUp, 0.0f, 1.0f);
			// (the siege tower: rolled up with them, it stands there to the end)
			if (inst.role == 2)
			{
				p.gone = t >= end;
				return p;
			}
			const LoadedModel& lm = *inst.model;
			const int side = inst.attacking ? 0 : 1;
			const float roundsAt = float(kBattleSetupSlices) * slice, roundLength = float(kBattleRoundSlices) * slice;
			// A clip of the set (or the next there is), of its kind (or the other).
			const auto pick = [](const std::optional<anim::Sequence> (&clips)[3][2], int set, bool ranged) -> const anim::Sequence* {
				for (const int kind : { ranged ? 1 : 0, ranged ? 0 : 1 })
					for (int s = 0; s < 3; ++s)
						if (const auto& c = clips[(set + s) % 3][kind])
							return &*c;
				return nullptr;
			};
			// (figures past those alive when it began were dead before)
			if (inst.figureIndex >= b.rounds.front().alive[side] + b.rounds.front().killed[side])
			{
				p.gone = true;
				return p;
			}
			// Its death: in the first round after which no more than its place are alive, at that
			// round's end. Seen in Wine (battle start, end and each death timed in the films; rounds
			// of 6 slices of 0.25 s after 4 of setup): the deaths begin at the end of their round,
			// -0.27 to +0.2 s, in fm-cb01 (7.3, 9.3, 10.7 s against 7.57, 9.1, 10.6), fm-cb02 (9.2,
			// 10.8 against 9.17, 10.67), fm-cb13 (8.80 against 8.87) and fm-cb15 (8.87 against 8.85).
			for (size_t r = 0; r < b.rounds.size(); ++r)
				if (b.rounds[r].alive[side] <= inst.figureIndex)
				{
					const float died = roundsAt + float(r + 1) * roundLength;
					if (t < died)
						break;
					const int set = int(unitFloat(hash(inst.figureIndex, int(r), side)) * 3) % 3;
					const bool ranged = b.rounds[r].ranged || inst.ranged;
					const anim::Sequence* d = pick(lm.die, set, ranged);
					const float at = t - died;
					p.dying = true;
					// (then it lies as its death clip left it until the battle's end, when all the dead
					// are gone at once; no fading: seen in Wine, the spearmen of fm-cb02-axe-spear-hold30,
					// dead from 7.6 s, lying to the battle's end at 11.6 s, gone in one frame, and the tank
					// of fm-cb15, standing on after its death clip until the end)
					if (d && t < end)
					{
						p.clip = d, p.at = std::min(at, d->duration());
						if (at < d->duration())
							p.dieLeft = d->duration() - at;
						return p;
					}
					p.gone = true;
					return p;
				}
			// Over: those alive stand in their places again at once (the original's do).
			if (t >= end)
				return BattlePose{};
			// A round on: it strikes (the figures a little one after another), or now and then,
			// in a melee round, it is hit and staggers. The ranged rounds of first strikes are the
			// striker's alone: the other stands and takes them (the original: a crossbowman's or a
			// longbowman's volleys, the axemen not answering).
			if (t >= roundsAt)
				if (const int r = int((t - roundsAt) / roundLength); r < int(b.rounds.size()))
				{
					if (r < firstStrikeRounds(b) && b.firstStrikes[side] < b.firstStrikes[1 - side])
						return p;
					const bool ranged = b.rounds[size_t(r)].ranged || inst.ranged;
					const anim::Sequence* s = pick(lm.strike, r % 3, ranged);
					if (!ranged && unitFloat(hash(inst.figureIndex * 7 + side, r, int(b.serial & 0xFFFF))) < 0.35f)
						if (const anim::Sequence* h = pick(lm.hurt, r % 3, false))
							s = h;
					if (s)
						if (const float at = t - roundsAt - float(r) * roundLength - 0.1f * float(inst.figureIndex % 3); at >= 0)
							p.clip = s, p.at = std::min(at, s->duration());
				}
			return p;
		}

		// The sounds of a fighting figure's clip that it passed since the last frame (its text
		// keys "SOUND:...,AS3D_..."): the strikes' of its first two, every death's.
		void battleSounds(const Instance& inst, const BattlePose& p)
		{
			// (what its death clip sets off ends with the clip, all at once: seen in Wine, a tank's and a
			// modern armor's fire (EFFECT_PANZER_DEATH_EXPLOSION, its particles 1.3 to 1.7 s) gone between two
			// frames when their death clip ends, the vehicle still standing; films fm-cb15, fm-cb13)
			keyCut = p.dieLeft >= 0 ? time + p.dieLeft : -1.0f;
			if (p.clip)
				clipSounds(inst, *p.clip, p.at, p.dying || inst.figureIndex < 2); // (every figure's arrows fly)
			keyCut = -1;
		}

		// A figure acting (a mission's animation) at this time: pillaging (its melee strike,
		// again and again), bombarding and the ranged strikes (its ranged strike, else its
		// melee one), the air strikes and bombing (the plane's strike), captured (healing).
		std::pair<const anim::Sequence*, float> actionPose(const Instance& inst) const
		{
			if (inst.action < 0)
				return { nullptr, 0.0f };
			const float t = time - inst.actionStart;
			if (t < 0 || t > inst.actionLength)
				return { nullptr, 0.0f };
			// (a plane strikes over its plot, once, after it flew there; it flies back as it does)
			if (inst.air && inst.actionX >= 0)
			{
				// (intercepting another plane: it only flies out to meet it)
				if (inst.action == 6)
					return { nullptr, 0.0f };
				// (intercepted: hit as it comes over, it strikes nothing)
				if (inst.action == 5)
				{
					const LoadedModel& lm = *inst.model;
					const anim::Sequence* h = lm.hurt[0][0] ? &*lm.hurt[0][0] : nullptr;
					const float s = t - kFlightOut;
					if (!h || s < 0 || s > h->duration())
						return { nullptr, 0.0f };
					return { h, s };
				}
				const anim::Sequence* c = strikeClip(*inst.model);
				const float s = t - kFlightOut;
				if (!c || s < 0 || s > strikeTime(*inst.model))
					return { nullptr, 0.0f };
				return { c, std::min(s, c->duration()) };
			}
			const LoadedModel& lm = *inst.model;
			const auto first = [](const std::optional<anim::Sequence> (&clips)[3][2], int kind) -> const anim::Sequence* {
				for (int s = 0; s < 3; ++s)
					if (clips[s][kind])
						return &*clips[s][kind];
				return nullptr;
			};
			const anim::Sequence* clip = nullptr;
			switch (inst.action)
			{
			case 3: // captured
				clip = lm.heal ? &*lm.heal : nullptr;
				break;
			case 1: // pillaging
				clip = first(lm.strike, 0);
				break;
			case 4: // intercepting from the ground: once, as the plane comes over (its missile flies to it)
			{
				clip = lm.antiAir ? &*lm.antiAir : first(lm.strike, 1);
				if (!clip)
					clip = first(lm.strike, 0);
				const float at = t - 0.5f * kFlightOut;
				if (!clip || at < 0 || at > clip->duration())
					return { nullptr, 0.0f };
				return { clip, at };
			}
			default: // bombarding, a ranged attack, an air strike or bomb, a paradrop, recon, a nuke
				clip = first(lm.strike, 1);
				if (!clip)
					clip = first(lm.strike, 0);
				break;
			}
			if (!clip || clip->duration() <= 0)
				return { nullptr, 0.0f };
			const float at = t - 0.12f * float(inst.figureIndex % 3);
			return { clip, std::fmod(std::max(at, 0.0f), clip->duration()) };
		}

		// A plane's mission: it flies there (kFlightOut seconds), strikes over the plot (its
		// strike clip, as long as that is), flies back; how high it flies.
		static constexpr float kFlightOut = 0.8f, kFlightHeight = 0.35f;
		static const anim::Sequence* strikeClip(const LoadedModel& lm)
		{
			for (int kind : { 1, 0 })
				for (int s = 0; s < 3; ++s)
					if (lm.strike[s][kind])
						return &*lm.strike[s][kind];
			return nullptr;
		}
		static float strikeTime(const LoadedModel& lm)
		{
			const anim::Sequence* c = strikeClip(lm);
			return std::clamp(c ? c->duration() : 1.0f, 0.5f, 2.3f);
		}
		// Where a plane on a mission is then (on its plot when it flies none) and which way it
		// heads; its height over the ground.
		bool flight(const Instance& inst, Vec3& at, float& yaw, float& height) const
		{
			if (!inst.air || inst.action < 0 || inst.actionX < 0)
				return false;
			const float t = time - inst.actionStart, over = strikeTime(*inst.model), total = 2 * kFlightOut + over;
			if (t < 0 || t > total)
				return false;
			Vec3 target = centre(inst.actionX, inst.actionY);
			Vec3 d = target - inst.anchor;
			d.z = 0;
			if (map.wrapX && std::abs(d.x) > worldW() / 2)
				d.x -= std::copysign(worldW(), d.x);
			if (std::abs(d.x) + std::abs(d.y) < 0.01f)
				return false;
			const auto ease = [](float x) { return x * x * (3 - 2 * x); };
			const bool back = t > kFlightOut + over;
			float along = 1, up = 1;
			if (t < kFlightOut)
				along = ease(t / kFlightOut), up = std::min(1.0f, t / kFlightOut * 3);
			else if (back)
				along = ease((total - t) / kFlightOut), up = std::min(1.0f, (total - t) / kFlightOut * 3);
			at = inst.anchor + d * along;
			// (over the plot it heads on as it came: its strike flies it)
			yaw = std::atan2(back ? -d.y : d.y, back ? -d.x : d.x) + std::numbers::pi_v<float> / 2;
			height = kFlightHeight * S() * up;
			return true;
		}

		// Effects to set off later (a plane's at its target): when, its type, the plot.
		struct PendingEffect
		{
			float at;
			std::string type;
			int x, y;
			float fx = 0.5f, fy = 0.5f; // where in the plot
		};
		std::vector<PendingEffect> pendingEffects;

		// An effect by its type (CIV4EffectInfos) at the middle of a plot.
		std::unordered_set<uint64_t> actionsShown;
		void triggerEffectByType(const std::string& type, int x, int y, float fx = 0.5f, float fy = 0.5f)
		{
			const auto art = std::ranges::find_if(map.effects, [&](const auto& a) { return _stricmp(a.type.c_str(), type.c_str()) == 0; });
			if (art == map.effects.end())
				return;
			const Vec3 w = point(float(x) + fx, float(y) + fy);
			const float wx = w.x, wy = w.y;
			addBurst(model(art->nif, ""), placement({ wx, wy, ground(wx, wy) }, 0, art->scale > 0 ? art->scale : 1), art->rate);
		}

		// A worker's figure at work: its work's beginning once, then the work again and again,
		// now and then a pause (as the animation path's random test does); none: as usual.
		std::pair<const anim::Sequence*, float> workPose(const Instance& inst) const
		{
			const auto since = workSince.find(inst.unit);
			if (inst.work < 50 || inst.work > 65 || since == workSince.end())
				return { nullptr, 0.0f };
			const auto& w = inst.model->work[(inst.work - 50) / 3];
			float t = time - since->second.second + 0.37f * float(inst.figureIndex); // (not all in step)
			if (w[0] && t < w[0]->duration())
				return { &*w[0], t };
			t -= w[0] ? w[0]->duration() : 0;
			if (!w[1])
				return { nullptr, 0.0f };
			for (int i = 0; i < 400; ++i)
			{
				const bool pause = w[2] && unitFloat(hash(int(inst.unit & 0xFFFF), inst.figureIndex, i)) < 0.3f;
				const anim::Sequence& s = pause ? *w[2] : *w[1];
				if (t < s.duration() || s.duration() <= 0)
					return { &s, t };
				t -= s.duration();
			}
			return { &*w[1], std::fmod(t, std::max(w[1]->duration(), 0.01f)) };
		}

		// The sounds of a clip a figure plays that it passed since the last frame (its text
		// keys "SOUND:...,AS3D_..."); a clip begun again sounds again.
		void clipSounds(const Instance& inst, const anim::Sequence& seq, float now, bool sounds = true)
		{
			auto& [clip, last] = clipTimes[inst.unit * 31 + uint64_t(inst.figureIndex)];
			// (a little back is not a new start: a founding's clip time comes from the last capture,
			// which lags the frame by a moment, and steps back so at each one; its keys were heard)
			if (clip == &seq && now < last && last - now < 0.5f)
				return;
			const float from = clip == &seq && now >= last ? last : -1;
			clip = &seq, last = now;
			for (const auto& [keyTime, text] : seq.textKeys())
			{
				const float at = keyTime - seq.startTime();
				if (at <= from || at > now)
					continue;
				// (its effects: a line each)
				for (size_t e = 0; (e = text.find("ffect:", e)) != std::string::npos; e += 6)
				{
					if (e == 0 || (text[e - 1] != 'E' && text[e - 1] != 'e'))
						continue;
					const size_t colon = text.find(':', e + 6);
					if (colon == std::string::npos)
						break;
					const size_t end = std::min(text.find_first_of(" ,;\r\n", colon + 1), text.size());
					keyEffects.push_back({ text.substr(e + 6, colon - e - 6), text.substr(colon + 1, end - colon - 1), keyCut });
				}
				if (!sounds || !onSound || text.size() < 6 || _strnicmp(text.c_str(), "SOUND:", 6) != 0)
					continue;
				// (every comma-separated part that names a script plays, together, as the original's:
				// a settler's founding is "SOUND:AS3D_UN_FOUND_CITY,AS3D_UN_MOVE_SACK", a fall
				// "AS3D_UN_BODY_FALL,AS3D_UN_FOOT_UNIT"; an old key's other parts, a name and a time
				// as in "WarriorAttackA,316,AS3D_UN_SWOOSH_WEAPON", are none)
				size_t begin = 6;
				while (begin <= text.size())
				{
					const size_t comma = std::min(text.find(',', begin), text.size());
					std::string part = text.substr(begin, comma - begin);
					while (!part.empty() && part.front() == ' ')
						part.erase(part.begin());
					while (!part.empty() && (part.back() == ' ' || part.back() == '\r' || part.back() == '\n'))
						part.pop_back();
					if (part.rfind("AS", 0) == 0)
						onSound(part, inst.soundAt.x, inst.soundAt.y);
					begin = comma + 1;
				}
			}
		}

		// The Unit Debug Menu's clip (MapView::debugPlay) and how fast its unit's clips run.
		struct DebugPlay
		{
			uint64_t unit = 0;
			float rate = 1, clock = 0; // (the unit's own time, while it has another rate)
			bool playing = false, loop = false;
			int figure = -1;
			uint32_t code = 0;
			float start = 0, stagger = 0;
		};
		DebugPlay debugPlay;

		// The clip it plays on this figure now, and the time in it; none: as usual.
		std::pair<const anim::Sequence*, float> debugPose(const Instance& inst) const
		{
			if (!debugPlay.playing || inst.unit != debugPlay.unit || inst.role != 0 || (debugPlay.figure >= 0 && inst.figureIndex != debugPlay.figure))
				return { nullptr, 0.0f };
			const auto clip = inst.model->debugClips.find(debugPlay.code);
			if (clip == inst.model->debugClips.end())
				return { nullptr, 0.0f };
			const float length = std::max(clip->second.duration(), 0.01f);
			const float t = debugPlay.clock - debugPlay.start - (debugPlay.figure < 0 ? debugPlay.stagger * length * float(inst.figureIndex) : 0.0f);
			if (t < 0 || (t > length && !debugPlay.loop))
				return { nullptr, 0.0f };
			return { &clip->second, debugPlay.loop ? std::fmod(t, length) : t };
		}

		// Every clip of the model's KFM, bound to it (once).
		const std::map<uint32_t, anim::Sequence>& allClips(LoadedModel& lm)
		{
			if (!lm.debugClips.empty() || lm.kfmKey.empty())
				return lm.debugClips;
			try
			{
				const auto loc = assets.locate(lm.kfmKey);
				if (!loc)
					return lm.debugClips;
				for (const auto& a : nif::parseKfm(assets.read(*loc)).animations)
				{
					const std::string kfKey = makeAssetKey(folderOf(loc->key) + a.kfFile);
					auto& kf = kfCache[kfKey];
					if (!kf)
						if (const auto kfLoc = assets.locate(kfKey))
							kf = std::make_shared<nif::File>(nif::parseFile(assets.read(*kfLoc)));
					if (kf)
						lm.debugClips.emplace(a.eventCode, anim::Sequence::bind(kf, a.sequenceIndex, lm.model));
				}
			}
			catch (const std::exception& e)
			{
				problem(std::format("{}: {}", lm.kfmKey, e.what()));
			}
			return lm.debugClips;
		}

		Instance* unitFigure(uint64_t unit, int figure)
		{
			for (Instance& inst : units)
				if (inst.unit == unit && inst.role == 0 && (figure < 0 || inst.figureIndex == figure))
					return &inst;
			return nullptr;
		}

		// A model's particles under that key, on since it was last drawn (from a while back when
		// first seen: the smoke already up), as quads facing the camera.
		void drawParticlesOf(const LoadedModel& lm, uint64_t key, std::span<const Affine> world, std::span<const uint8_t> visible)
		{
			if (lm.model.particles.empty())
				return;
			auto [it, fresh] = effects.try_emplace(key);
			Effect& e = it->second;
			if (fresh)
			{
				e.particles = Particles(lm.model, uint32_t(key ^ key >> 32) | 1);
				float warm = 0;
				for (const auto& p : lm.model.particles)
					if (p.loop)
						warm = std::max(warm, std::min(p.lifeSpan + p.lifeSpanVariation * 0.5f, 30.0f));
				for (float t = 0; t < warm; t += 0.1f)
					e.particles.update(lm.model, 0.1f, world, visible);
			}
			else if (time > e.last)
				e.particles.update(lm.model, time - e.last, world, visible);
			e.last = time;
			e.drawn = effectFrame;
			const Camera& cam = renderer.camera();
			// (the screen's up from the camera, not from the world's Z: looking straight down, forward
			// is along Z and a right made from the two has no length, so the quads had no size)
			const Vec3 forward = normalize(cam.target - cam.eye()), up = cam.up(), right = normalize(cross(forward, up));
			for (size_t i = 0; i < e.particles.systems(); ++i)
			{
				std::vector<scene::Vertex> quads;
				e.particles.quads(i, world, right, up, quads);
				if (!quads.empty())
				{
					renderer.drawParticles(*lm.gpu, i, e.particles.material(i), std::move(quads));
				}
			}
		}

		// The attachables of a model's nodes, loaded (once: the map's art known).
		void resolveAttachments(LoadedModel& lm)
		{
			if (lm.attachResolved || !hasMap)
				return;
			lm.attachResolved = true;
			for (const auto& [node, type] : lm.attachTags)
				for (const auto& a : map.attachables)
					if (a.type == type)
					{
						if (LoadedModel* am = model(a.nif, ""))
						{
							lm.attachments.push_back({ am, node, a.scale > 0 ? a.scale : 1 });
							// The attachable takes the place of what the model itself keeps under
							// that node. Only GreatProphet.nif keeps anything there (of the 448
							// NIFs of the art defines): Greatprophet_glow, a halo plate behind the
							// head, under Attachable_Prophet_Highlight. Seen in Wine: a great
							// prophet shows the attachable's soft glow alone, asleep or selected,
							// from four sides, at three zooms and from straight above; the plate
							// drew a crisp white disc round the head.
							for (size_t n = 0; n < lm.model.nodes.size(); ++n)
								if (lm.model.nodes[n].parent == node)
								{
									lm.model.replaced.resize(lm.model.nodes.size(), 0);
									lm.model.replaced[n] = 1;
								}
						}
						break;
					}
			if (!lm.model.replaced.empty())
				lm.bindVisible = lm.model.visibility(lm.model.bindHidden());
		}

		// An instance's effects: its particles and the attachables on its nodes (each with its
		// own particles and animation).
		bool frozen = false, showEffects = true; // (MapView::Options)
		// Drawing only the improvements' ground patches (drawModel; "ContourGeometry": a mine's
		// rubble, a windmill's dirt, a lumbermill's shadow), before what stands on them and
		// without depth: a patch lies 1 to 4 units over the ground and, drawn after its building
		// with its depth, came over the building's low parts (a mine's deck, a windmill's foot, a
		// lumbermill's pile of stone). Seen in Wine those show whole over the patch
		// (wine-improvements/imp-mine.png, imp-windmill.png, imp-lumbermill.png).
		bool patchesOnly = false;
		bool laidDrawn = false; // (the improvements' ground patches: drawn in that pass already)

		// A model standing at a height (base: its place's): its parts marked ContourGeometry laid
		// on the terrain, as the original's ContourShader.fx does (their heights over the ground
		// there, not over the model's base), the rest as placed. A mine's ground patch sat at the
		// mine's base, over the ground in front of it, and covered the mine's wooden deck.
		void drawModel(const LoadedModel& lm, std::span<const Affine> world, std::span<const uint8_t> visible,
			std::span<const scene::Material> materials, Vec3 team, bool onGround, float base)
		{
			if (patchesOnly)
			{
				if (onGround || world.empty() || lm.contourNodes.empty())
					return;
				std::vector<uint8_t> laid(visible.size(), 0);
				for (size_t i = 0; i < laid.size() && i < lm.contourNodes.size(); ++i)
					laid[i] = lm.contourNodes[i] == 1 ? visible[i] : 0; // (the flat patches alone)
				std::vector<Affine> lowered(world.begin(), world.end());
				for (auto& w : lowered)
					w.translation.z -= base;
				std::vector<scene::Material> flat;
				flat.reserve(lm.model.items.size());
				for (size_t i = 0; i < lm.model.items.size(); ++i)
				{
					flat.push_back(i < materials.size() ? materials[i] : lm.model.items[i].material);
					flat.back().zWrite = false;
				}
				renderer.draw(*lm.gpu, lowered, laid, flat, team, true);
				return;
			}
			if (lm.contourNodes.empty() || onGround)
			{
				renderer.draw(*lm.gpu, world, visible, materials, team, onGround);
				return;
			}
			// The parts marked "ContourGeometryUseZ" (a forest preserve's cabin and fence) follow
			// the terrain too but are things with a height: drawn here with their depth, not with
			// the flat patches before everything. Seen in Wine (wine-improvements/
			// imp-forest-preserve.png): the cabin's walls stand lit over its shadow patch; drawn
			// with the patches, in the model's order, the shadow came over them, black.
			std::vector<uint8_t> standing(visible.begin(), visible.end()), laid(visible.size(), 0), stood(visible.size(), 0);
			bool anyStood = false;
			for (size_t i = 0; i < standing.size() && i < lm.contourNodes.size(); ++i)
				if (lm.contourNodes[i] == 2)
					stood[i] = standing[i], standing[i] = 0, anyStood = anyStood || stood[i];
				else if (lm.contourNodes[i])
					laid[i] = standing[i], standing[i] = 0;
			renderer.draw(*lm.gpu, world, standing, materials, team, false);
			std::vector<Affine> lowered(world.begin(), world.end());
			for (auto& w : lowered)
				w.translation.z -= base;
			if (!laidDrawn)
				renderer.draw(*lm.gpu, lowered, laid, materials, team, true);
			if (anyStood)
				renderer.draw(*lm.gpu, lowered, stood, materials, team, true);
		}

		void drawEffects(const Instance& inst, std::span<const Affine> world, std::span<const uint8_t> visible)
		{
			if (!showEffects || patchesOnly)
				return;
			LoadedModel& lm = *inst.model;
			if (lm.model.particles.empty() && lm.attachTags.empty())
				return;
			// (laid on the terrain: its nodes' heights are over it, as the shader puts them)
			std::vector<Affine> raised;
			if (inst.onGround)
			{
				raised.assign(world.begin(), world.end());
				for (auto& w : raised)
					w.translation.z += ground(w.translation.x, w.translation.y);
				world = raised;
			}
			uint64_t key = uint64_t(reinterpret_cast<uintptr_t>(&lm)) * 0x9E3779B97F4A7C15ull ^ uint64_t(uint32_t(inst.plot)) << 24 ^ uint64_t(uint32_t(inst.figureIndex));
			key += uint64_t(effectsThisFrame[key]++) * 0x100000001B3ull; // (the same model twice on a plot)
			drawParticlesOf(lm, key, world, visible);
			resolveAttachments(lm);
			std::vector<Affine> attached;
			std::vector<scene::Material> materials;
			for (size_t k = 0; k < lm.attachments.size(); ++k)
			{
				const auto& a = lm.attachments[k];
				if (size_t(a.node) >= world.size()) // (its node itself hidden, a helper: shown all the same)
					continue;
				// ... unless what plays hides it: a mine's smoke and fire, on in its On state, off in
				// NotWorked; a ship's damage smoke, off in all its clips, idle included (Galley_MD_Idle.kf).
				const auto drives = [&](const anim::Sequence* q) { return q && q->drivesVisibility(a.node); };
				const bool byDamage = std::ranges::any_of(lm.damage, [&](const auto& layer) {
					return std::ranges::any_of(layer, [&](const anim::Sequence& d) { return d.drivesVisibility(a.node); });
				});
				if ((drives(inst.sequence) || drives(lm.idle ? &*lm.idle : nullptr) || byDamage) && size_t(a.node) < visible.size() && !visible[size_t(a.node)])
					continue;
				// A node only the damage states switch is off unhurt: the gunship's oily smoke, "for
				// the 4th Damage State" (CIV4AttachableInfos.xml), off in its first (DamBody1.kf); in
				// Wine an unhurt gunship has none (film cb15).
				if (byDamage && inst.damage == 0)
					continue;
				const LoadedModel& am = *a.model;
				const Affine at = world[size_t(a.node)] * placement({}, 0, a.scale);
				anim::Pose pose = anim::Pose::bind(am.model);
				if (am.embedded)
					am.embedded->apply(time + float(key % 997) * 0.01f, pose);
				attached = am.model.worldTransforms(pose.locals);
				for (auto& w : attached)
					w = at * w;
				const auto shown = am.model.visibility(pose.hidden);
				if (!am.model.items.empty())
				{
					materials.clear();
					for (const auto& item : am.model.items)
						materials.push_back(anim::animatedMaterial(item, pose));
					renderer.draw(*am.gpu, attached, shown, materials, inst.team, false);
				}
				drawParticlesOf(am, key * 31 + k + 1, attached, shown);
			}
		}

		// An effect shown there for its time: its animation's, else its emitters' (a looping one:
		// once round; in Wine the mining spark, MiningSpark.nif, 0.9 s round, sprays once).
		void addBurst(LoadedModel* lm, const Affine& place, float rate = 1)
		{
			if (!lm || bursts.size() >= 48 || !showEffects)
				return;
			Burst b;
			b.model = lm;
			b.place = place;
			b.start = b.last = time;
			b.rate = rate > 0 ? rate : 1;
			float span = lm->embedded ? lm->embedded->duration() : 0;
			if (span <= 0)
				for (const auto& p : lm->model.particles)
					span = std::max(span, p.stop > p.start ? std::min((p.stop - p.start) / p.frequency, 10.0f) : p.loop ? 3.0f : 0.0f);
			b.until = time + std::max(span / b.rate, std::min(0.5f, span));
			// (then gone at once, its particles too: in the original a burning wreck 10 s after it was
			// set off, a city's fire 3.3 s, a great person's light 2.7 s, and the smokestack's smoke,
			// whose emitter goes round in 13.3 s, at 16.3 to 16.9 s: its longest controller, the smoke
			// texture's turning, is 16.667)
			if (span > 0)
				b.cut = b.until;
			b.particles = Particles(lm->model, uint32_t(bursts.size() * 2654435761u + uint32_t(time * 1000)) | 1);
			bursts.push_back(std::move(b));
		}

		// The effects a figure's clip set off since the last frame (its text keys'
		// "Effect:<node>:<type>" lines), at their nodes as the figure stands now.
		struct KeyEffect
		{
			std::string node, type;
			float cut = -1;
		};
		float keyCut = -1; // (the death clip's end, while its keys are read)
		std::vector<KeyEffect> keyEffects;
		void spawnKeyEffects(const LoadedModel& lm, std::span<const Affine> world)
		{
			if (!showEffects)
			{
				keyEffects.clear();
				return;
			}
			for (const KeyEffect& k : std::exchange(keyEffects, {}))
			{
				const auto art = std::ranges::find_if(map.effects, [&](const auto& a) { return _stricmp(a.type.c_str(), k.type.c_str()) == 0; });
				if (art == map.effects.end())
					continue;
				Affine at = world.empty() ? Affine{} : world[0];
				for (size_t n = 0; n < lm.model.nodes.size() && n < world.size(); ++n)
					if (_stricmp(lm.model.nodes[n].name.c_str(), k.node.c_str()) == 0)
					{
						at = world[n];
						break;
					}
				if (art->projectile)
					addProjectile(*art, at.translation, at.scale); // (as large as the figure that sets it off)
				else
				{
					const size_t before = bursts.size();
					addBurst(effectModel(art->nif), at * placement({}, 0, art->scale > 0 ? art->scale : 1), art->rate);
					if (bursts.size() > before && k.cut >= 0)
						bursts.back().cut = bursts.back().cut < 0 ? k.cut : std::min(bursts.back().cut, k.cut);
				}
			}
		}

		// What a figure's projectiles fly to (set before its clip's effects are set off): the plot
		// it attacks, the plane it shoots at; none: straight down to the ground.
		std::optional<Vec3> keyTarget;

		// An effect's model: a NIF, or a KFM's (with its clips).
		LoadedModel* effectModel(const std::string& path)
		{
			if (path.size() < 4 || _stricmp(path.c_str() + path.size() - 4, ".kfm") != 0)
				return model(path, "");
			const std::string key = makeAssetKey(path);
			const auto loc = assets.locate(key);
			if (!loc)
				return nullptr;
			try
			{
				const nif::KfmFile kfm = nif::parseKfm(assets.read(*loc));
				return model(folderOf(key) + kfm.nifFile, path);
			}
			catch (const std::exception&)
			{
				return nullptr;
			}
		}

		void addProjectile(const MapSnapshot::Attachable& art, const Vec3& from, float size = 1)
		{
			LoadedModel* lm = effectModel(art.nif);
			const size_t before = bursts.size();
			addBurst(lm, placement(from, 0, art.scale > 0 ? art.scale : 1));
			if (bursts.size() == before)
				return;
			Burst& b = bursts.back();
			b.projectile = true;
			b.from = from;
			b.to = keyTarget ? *keyTarget : Vec3{ from.x, from.y, ground(from.x, from.y) };
			b.scale = (art.scale > 0 ? art.scale : 1) * size;
			const float speed = std::max(art.speed, 50.0f) / 180.0f * S(); // (world units a second; a plot is 180)
			b.flight = std::clamp(length(b.to - b.from) / speed, 0.05f, 4.0f);
			const anim::Sequence* explode = lm->strike[0][0] ? &*lm->strike[0][0] : nullptr;
			b.until = b.start + b.flight + (explode ? explode->duration() : 0);
		}

		void drawBursts(const Frustum& frustum)
		{
			const Camera& cam = renderer.camera();
			// (the screen's up from the camera, not from the world's Z: looking straight down, forward
			// is along Z and a right made from the two has no length, so the quads had no size)
			const Vec3 forward = normalize(cam.target - cam.eye()), up = cam.up(), right = normalize(cross(forward, up));
			std::vector<Affine> world;
			std::vector<scene::Material> materials;
			for (Burst& b : bursts)
			{
				const LoadedModel& lm = *b.model;
				const float at = (time - b.start) * b.rate;
				anim::Pose pose = anim::Pose::bind(lm.model);
				if (lm.embedded)
					lm.embedded->apply(at, pose);
				const anim::Sequence* explode = b.projectile && lm.strike[0][0] ? &*lm.strike[0][0] : nullptr;
				if (b.projectile)
				{
					// (flying, it heads for its target; there, it explodes)
					const Vec3 d = b.to - b.from;
					const float f = std::clamp(at / b.flight, 0.0f, 1.0f);
					const float yaw = std::abs(d.x) + std::abs(d.y) > 0.01f ? std::atan2(d.y, d.x) + std::numbers::pi_v<float> / 2 : 0.0f;
					b.place = placement(b.from + d * f, yaw, b.scale);
					if (at < b.flight && lm.run)
						lm.run->apply(at, pose);
					else if (explode)
						explode->apply(at - b.flight, pose);
					for (const char* root : { "MD", "MD NonAccum" })
						if (const int n = lm.model.findNode(root); n >= 0 && size_t(n) < pose.locals.size())
							pose.locals[size_t(n)] = lm.model.nodes[size_t(n)].local;
				}
				world = lm.model.worldTransforms(pose.locals);
				for (auto& w : world)
					w = b.place * w;
				// (its explosion's effects and sounds: the text keys passed since the last frame)
				if (explode && at >= b.flight)
				{
					const float now = at - b.flight;
					for (const auto& [keyTime, text] : explode->textKeys())
					{
						const float k = keyTime - explode->startTime();
						if (k <= b.keysLast || k > now)
							continue;
						for (size_t e = 0; (e = text.find("ffect:", e)) != std::string::npos; e += 6)
						{
							const size_t colon = text.find(':', e + 6);
							if (colon == std::string::npos)
								break;
							const size_t end = std::min(text.find_first_of(" ,;\r\n", colon + 1), text.size());
							const std::string node = text.substr(e + 6, colon - e - 6), type = text.substr(colon + 1, end - colon - 1);
							Affine nodeAt = world.empty() ? b.place : world[0];
							for (size_t n = 0; n < lm.model.nodes.size() && n < world.size(); ++n)
								if (_stricmp(lm.model.nodes[n].name.c_str(), node.c_str()) == 0)
									nodeAt = world[n];
							explosions.push_back({ type, nodeAt });
						}
						if (onSound && text.size() > 6 && _strnicmp(text.c_str(), "SOUND:", 6) == 0)
						{
							std::string tag = text.substr(6);
							if (const size_t comma = tag.rfind(','); comma != std::string::npos)
								tag = tag.substr(comma + 1);
							while (!tag.empty() && tag.front() == ' ')
								tag.erase(tag.begin());
							onSound(tag, grid().units(b.to.x, b.to.y).x, grid().units(b.to.x, b.to.y).y);
						}
					}
					b.keysLast = now;
				}
				const auto shown = lm.model.visibility(pose.hidden);
				if (time >= b.until)
					b.particles.stopEmitting();
				if (time > b.last)
					b.particles.update(lm.model, (time - b.last) * b.rate, world, shown);
				b.last = time;
				if (!frustum.sphere(b.place.translation, std::max(lm.bounds.empty() ? 0.0f : length(lm.bounds.max - lm.bounds.min) * b.place.scale, 4 * S())))
					continue;
				if (time < b.until && !lm.model.items.empty())
				{
					materials.clear();
					for (const auto& item : lm.model.items)
						materials.push_back(anim::animatedMaterial(item, pose));
					renderer.draw(*lm.gpu, world, shown, materials, kDefaultTeamColor, false);
				}
				for (size_t i = 0; i < b.particles.systems(); ++i)
				{
					std::vector<scene::Vertex> quads;
					b.particles.quads(i, world, right, up, quads);
					if (!quads.empty())
						renderer.drawParticles(*lm.gpu, i, b.particles.material(i), std::move(quads));
				}
			}
			std::erase_if(bursts, [&](const Burst& b) { return (b.cut >= 0 && time >= b.cut) || (time >= b.until && (b.particles.alive() == 0 || time > b.until + 20)); });
			for (const auto& [type, at] : std::exchange(explosions, {}))
			{
				const auto art = std::ranges::find_if(map.effects, [&](const auto& a) { return _stricmp(a.type.c_str(), type.c_str()) == 0; });
				if (art != map.effects.end() && !art->projectile)
					addBurst(effectModel(art->nif), at * placement({}, 0, art->scale > 0 ? art->scale : 1), art->rate);
			}
		}
		std::vector<std::pair<std::string, Affine>> explosions; // (set off by projectiles this frame)

		// The original engine's showPromotionGlow: keep EFFECT_PROMOTION_UNIT at every unit
		// that can take a promotion. It is a looping blue aura and rising sparkles in BtS.
		void drawPromotionGlows(const Frustum& frustum)
		{
			if (!showEffects)
				return;
			const auto art = std::ranges::find_if(map.effects, [](const auto& a) { return _stricmp(a.type.c_str(), "EFFECT_PROMOTION_UNIT") == 0; });
			if (art == map.effects.end())
				return;
			LoadedModel* lm = model(art->nif, "");
			if (!lm)
				return;
			for (const UnitView& u : map.units)
			{
				const int plot = u.x + u.y * map.width;
				if (!u.promotionReady || (fog && !map.plots[size_t(plot)].visible))
					continue;
				const uint64_t unit = uint64_t(uint32_t(u.owner)) << 32 | uint32_t(u.id);
				Vec3 at = centre(u.x, u.y);
				if (const auto position = unitPositions.find(unit); position != unitPositions.end())
					at = position->second;
				if (const Motion* motion = activeMotion(unit))
					at = motionPoint(*motion);
				at.z = ground(at.x, at.y);
				at.x += wrapOffset(at.x);
				if (!frustum.sphere(at, S()))
					continue;
				const Affine place = placement(at, 0, art->scale > 0 ? art->scale : 1);
				std::vector<Affine> world = lm->bindWorld;
				for (auto& w : world)
					w = place * w;
				if (!lm->model.items.empty())
					renderer.draw(*lm->gpu, world, lm->bindVisible);
				// Keep a stable particle simulation for this unit while its ready state remains set.
				drawParticlesOf(*lm, unit ^ 0xA41F2D729C55E8BFull, world, lm->bindVisible);
			}
		}

		// laid: -1 every instance, 1 only those laid on the terrain (Instance::laid), 0 the others.
		bool hideRoutes = false, hideBonuses = false;
		int afloatPass = 0; // drawInstances: 1 only the figures afloat, 2 all but those, 0 all
		bool overSeam = false;
		float seamShift = 0;
		void drawInstances(const std::vector<Instance>& list, const Frustum& frustum, bool needsSight = false, int laid = -1)
		{
			// (the far picture holds the map once: what hangs over its seam comes in at the other side)
			if (overSeam && seamShift == 0 && map.wrapX)
				for (const float dx : { -worldW(), worldW() })
				{
					seamShift = dx;
					drawInstances(list, frustum, needsSight, laid);
					seamShift = 0;
				}
			std::vector<Affine> world;
			std::vector<scene::Material> materials, shadowMaterials;
			const float zoom = figureZoom();
			for (const Instance& inst : list)
			{
				if (laid >= 0 && inst.laid != (laid == 1))
					continue;
				if (fogged(inst, needsSight))
					continue;
				if ((inst.route && hideRoutes) || (inst.bonus && hideBonuses)) // (the Debug Menu)
					continue;
				// (afloat: a figure on a water plot, not in the air. Drawn before the sea's water,
				// drawFrame)
				if (afloatPass)
				{
					const bool afloat = inst.figure && inst.idleHeight == 0 && ground(inst.anchor.x, inst.anchor.y) < kWaterLevel;
					if (afloat != (afloatPass == 1))
						continue;
				}
				// (each figure of a walking stack a little behind the first: the original's figures
				// run one by one; a Wine stack of 3 axemen took 1.7 s where a scout takes 1 s)
				const Motion* motion = nullptr;
				float delay = 0;
				if (inst.unit)
				{
					// (it runs the whole order slower, to arrive up to spread later)
					if (const Motion* first = activeMotion(inst.unit, 1000); first && inst.figureIndex > 0 && first->orderSeconds > 0)
					{
						const float late = first->spread * unitFloat(hash(int(inst.unit), int(inst.unit >> 32), inst.figureIndex));
						delay = std::clamp((time - first->orderStart) * late / (first->orderSeconds + late), 0.0f, late);
					}
					motion = activeMotion(inst.unit, delay);
				}
				Vec3 anchor = inst.anchor;
				float yaw = inst.yaw;
				// Fighting: the attacker steps up to the defender; the dead are gone.
				const BattlePose battle = inst.figure ? battlePose(inst) : BattlePose{};
				if (battle.gone || (inst.role == 2 && !battle.fighting))
					continue;
				// (a settler founding a city: until its founding is done; without one, gone)
				if (inst.foundAt >= 0 && (!inst.model->found || time - inst.foundAt > inst.model->found->duration()))
					continue;
				// (a ship turns where it lies: its place off the shore is not turned with it)
				float battleTurn = 0;
				if (battle.fighting)
				{
					anchor = anchor + inst.step * battle.step;
					if (!std::isnan(inst.battleYaw))
						battleTurn = std::remainder(inst.battleYaw - yaw, 2 * std::numbers::pi_v<float>) * battle.step;
				}
				float lift = 0;
				const bool flying = inst.figure && flight(inst, anchor, yaw, lift);
				// (a plane idles in the air, and flies its missions no lower: as high as its figure is
				// large, AIR_IDLE_HEIGHT times the units' scale; measured in Wine at zoom 0.2, 141 world
				// units by its shadow, scale 1.32)
				lift = std::max(lift, inst.idleHeight * zoom);
				if (motion)
				{
					// Walking: from where it was, facing the way, on its way to the plot.
					const Vec3 d = motion->to - motion->from;
					anchor = motionPoint(*motion, delay) + (inst.anchor - inst.center);
					if (std::abs(d.x) + std::abs(d.y) > 0.01f)
						yaw = std::atan2(d.y, d.x) + std::numbers::pi_v<float> / 2;
				}
				const Vec3 center = motion || battle.fighting || flying ? anchor : inst.center;
				const float dx = wrapOffset(center.x) + seamShift;
				if (!frustum.sphere(center + Vec3{ dx, 0, 0 }, inst.radius * (inst.figure ? zoom : 1)))
					continue;
				// A unit's figure (and what it carries) in the units' own light, as the original's.
				renderer.setUnitLight(inst.figure);
				resolveAttachments(*inst.model); // (before it is drawn: what an attachable replaces)
				renderer.setMechLight(inst.figure && inst.mech);
				const LoadedModel& lm = *inst.model;
				Affine place = inst.place;
				if (inst.figure)
				{
					const float c = std::cos(yaw - inst.yaw), s = std::sin(yaw - inst.yaw);
					const Vec3 offset{ inst.offset.x * c - inst.offset.y * s, inst.offset.x * s + inst.offset.y * c, 0 };
					Vec3 at = anchor + offset * (inst.spread ? std::min(zoom, 1.6f) : 1.0f);
					// (on the water's surface, not its floor: a ship sat 0.05 plot deep, and the water hid
					// what reaches below its hull, the trireme's and galley's oars; in Wine they lie whole over
					// the water, film cb19)
					at.z = std::max(ground(at.x, at.y), kWaterLevel) + lift;
					// (standing, each as its formation turns it; walking and fighting, the way it goes)
					place = placement(at, (motion || battle.fighting || flying ? yaw : yaw + inst.turn) + battleTurn, inst.scale * zoom);
					if (!lm.bounds.empty())
					{
						// (as round as the figure is tall, a quarter of it: its weapons stick out of its bounds)
						const float size = inst.scale * zoom;
						figureHits.push_back({ at + Vec3{ dx, 0, lm.bounds.center().z * size }, std::max((lm.bounds.max.z - lm.bounds.min.z) * size * 0.25f, 0.05f * S()), inst.plot });
					}
				}
				if (inst.animated || inst.figure)
				{
					anim::Pose pose = anim::Pose::bind(lm.model);
					// Resting: its fortify once (its kind's, or the other's), then fortified.
					const size_t kind = inst.ranged ? 1 : 0;
					const anim::Sequence* fortify = lm.fortify[kind] ? &*lm.fortify[kind] : lm.fortify[1 - kind] ? &*lm.fortify[1 - kind] : nullptr;
					const anim::Sequence* fortified = lm.fortified[kind] ? &*lm.fortified[kind] : lm.fortified[1 - kind] ? &*lm.fortified[1 - kind] : nullptr;
					const auto since = inst.resting ? restingSince.find(inst.unit) : restingSince.end();
					const float rested = since != restingSince.end() ? time - since->second : -1;
					// (its own time: the Unit Debug Menu's update rate)
					const float clipTime = inst.unit && inst.unit == debugPlay.unit ? debugPlay.clock : time;
					if (const auto [shown, at] = debugPose(inst); shown)
					{
						shown->apply(at, pose);
						if (inst.figureIndex == std::max(debugPlay.figure, 0))
							clipSounds(inst, *shown, at);
					}
					else if (battle.clip)
					{
						battle.clip->apply(battle.at, pose);
						battleSounds(inst, battle);
					}
					else if (battle.fighting && inst.attacking && inst.role == 0 && battle.step > 0 && battle.step < 1 && lm.run)
						lm.run->apply(time, pose); // (stepping up, or back)
					else if (motion && lm.run)
					{
						lm.run->apply(time - delay - motion->start, pose);
						// (its effects, the footprints: each time round)
						if (const float d = lm.run->duration(); d > 0)
							clipSounds(inst, *lm.run, std::fmod(std::max(time - delay - motion->start, 0.0f), d), false);
					}
					else if (const auto [clip, at] = actionPose(inst); clip)
					{
						clip->apply(at, pose);
						// (a plane's strike flies it over the plot by its accumulation root: here
						// the flight does)
						if (inst.air)
							for (const char* root : { "MD", "MD NonAccum" })
								if (const int n = lm.model.findNode(root); n >= 0 && size_t(n) < pose.locals.size())
									pose.locals[size_t(n)] = lm.model.nodes[size_t(n)].local;
						if (inst.figureIndex < 2)
							clipSounds(inst, *clip, at);
					}
					else if (inst.foundAt >= 0)
					{
						lm.found->apply(time - inst.foundAt, pose);
						if (inst.figureIndex == 0)
							clipSounds(inst, *lm.found, time - inst.foundAt);
					}
					else if (const auto [work, at] = workPose(inst); work)
					{
						work->apply(at, pose);
						if (inst.figureIndex == 0)
							clipSounds(inst, *work, at);
					}
					else if (rested >= 0 && fortify && rested < fortify->duration())
						fortify->apply(rested, pose);
					else if (rested >= 0 && fortified)
						fortified->apply(rested + inst.phase, pose);
					else if (rested >= 0 && fortify)
						fortify->apply(fortify->duration(), pose);
					else if (inst.animated)
						(inst.sequence ? *inst.sequence : *lm.idle).apply(frozen ? 0 : clipTime + inst.phase, pose);
					if (inst.damage > 0)
						for (const anim::Sequence& d : lm.damage[inst.damage - 1])
							d.apply(std::fmod(time + inst.phase, std::max(d.duration(), 0.01f)), pose);
					if (lm.embedded)
						lm.embedded->apply(time + inst.phase, pose);
					world = lm.model.worldTransforms(pose.locals);
					place = translation({ dx, 0, 0 }) * place;
					for (auto& w : world)
						w = place * w;
					if (!keyEffects.empty())
					{
						// (its projectiles' target: the plot its action aims at, over it the plane a
						// SAM shoots at; in a battle, a figure on the other side's plot)
						keyTarget.reset();
						if (inst.action >= 0 && inst.actionX >= 0)
						{
							Vec3 c = centre(inst.actionX, inst.actionY) + Vec3{ dx, 0, 0 };
							c.z = ground(c.x - dx, c.y) + (inst.action == 4 ? kFlightHeight * S() : 0.0f);
							keyTarget = c;
						}
						else if (battle.fighting && inst.battle >= 0 && size_t(inst.battle) < map.battles.size())
						{
							const BattleView& b = map.battles[size_t(inst.battle)];
							const int ox = inst.attacking ? b.defenderX : b.attackerX, oy = inst.attacking ? b.defenderY : b.attackerY;
							const float jx = (unitFloat(hash(inst.figureIndex, ox, oy)) - 0.5f) * 0.3f, jy = (unitFloat(hash(oy, inst.figureIndex, ox)) - 0.5f) * 0.3f;
							Vec3 c = hex() ? centre(ox, oy) + Vec3{ jx * S() + dx, jy * S(), 0 } : Vec3{ (float(ox) + 0.5f + jx) * S() + dx, (float(oy) + 0.5f + jy) * S(), 0 };
							c.z = ground(c.x - dx, c.y) + 0.08f * S();
							keyTarget = c;
						}
						spawnKeyEffects(lm, world);
					}
					materials.clear();
					if (std::ranges::any_of(pose.materials, [](const anim::MaterialOverride& o) { return o.any; }))
						for (const auto& item : lm.model.items)
							materials.push_back(anim::animatedMaterial(item, pose));
					const auto shownNodes = lm.model.visibility(pose.hidden);
					drawModel(lm, world, shownNodes, materials, inst.team, inst.onGround, place.translation.z);
					drawEffects(inst, world, shownNodes);
					if (inst.shadow && !patchesOnly)
					{
						// On the ground under the node it follows (the pelvis, as the figure walks).
						const Vec3 p = inst.shadowNode >= 0 && size_t(inst.shadowNode) < world.size() ? world[size_t(inst.shadowNode)].translation : place.translation;
						const Affine at = placement({ p.x, p.y, 0.5f }, yaw, inst.scale * zoom * inst.shadowScale);
						std::vector<Affine> shadowWorld = inst.shadow->bindWorld;
						for (auto& w : shadowWorld)
							w = at * w;
						// As dark as its texture's alpha: the material's own alpha (0.6 in every shadow
						// NIF) is left out. Seen in Wine, each shadow over the same view without units:
						// the ground under a bomber's falls to 0.667 of itself (its texture's alpha
						// 85/255 at most; times 0.6 it would be 0.80), under a blob shadow to 0.60
						// (102/255; 0.76 with the 0.6), at zooms 0.12 to 0.3, on grass and on snow,
						// for nine in ten figures of 104 unit types; the rest show the 0.6.
						shadowMaterials.clear();
						for (const auto& item : inst.shadow->model.items)
						{
							shadowMaterials.push_back(item.material);
							shadowMaterials.back().alpha = 1;
						}
						renderer.draw(*inst.shadow->gpu, shadowWorld, inst.shadow->bindVisible, shadowMaterials, inst.team, true);
					}
					continue;
				}
				const auto& visible = inst.visible.empty() ? lm.bindVisible : inst.visible;
				if (lm.embedded)
				{
					// Its own controllers: materials over the placed pose, or the pose itself.
					anim::Pose pose = anim::Pose::bind(lm.model);
					lm.embedded->apply(time + inst.phase, pose);
					materials.clear();
					for (const auto& item : lm.model.items)
						materials.push_back(anim::animatedMaterial(item, pose));
					std::vector<uint8_t> shown = visible;
					if (lm.embeddedMoves)
					{
						world = lm.model.worldTransforms(pose.locals);
						const Affine at = translation({ dx, 0, 0 }) * inst.place;
						for (auto& w : world)
							w = at * w;
						const auto animated = lm.model.visibility(pose.hidden);
						for (size_t i = 0; i < shown.size() && i < animated.size(); ++i)
							shown[i] = shown[i] && animated[i];
					}
					else
					{
						world = inst.world;
						for (auto& w : world)
							w.translation.x += dx;
					}
					drawModel(lm, world, shown, materials, inst.team, inst.onGround, inst.place.translation.z);
					drawEffects(inst, world, shown);
					continue;
				}
				if (dx == 0)
				{
					drawModel(lm, inst.world, visible, inst.materials, inst.team, inst.onGround, inst.place.translation.z);
					drawEffects(inst, inst.world, visible);
					continue;
				}
				world = inst.world;
				for (auto& w : world)
					w.translation.x += dx;
				drawModel(lm, world, visible, inst.materials, inst.team, inst.onGround, inst.place.translation.z);
				drawEffects(inst, world, visible);
			}
			renderer.setUnitLight(false);
			renderer.setMechLight(false);
		}
	};

	MapView::MapView(Renderer& renderer, const AssetResolver& assets) : m(std::make_unique<Impl>(renderer, assets)) {}
	MapView::~MapView() = default;

	void MapView::setMap(const MapSnapshot& snapshot)
	{
		if (snapshot.width <= 0 || snapshot.height <= 0 || snapshot.plots.size() != size_t(snapshot.width) * size_t(snapshot.height))
			return;
		const bool newArt = snapshot.artGeneration != m->artGeneration;
		const bool resized = !m->hasMap || snapshot.width != m->map.width || snapshot.height != m->map.height || snapshot.wrapX != m->map.wrapX ||
			snapshot.wrapY != m->map.wrapY || snapshot.plotSize != m->map.plotSize || snapshot.hex != m->map.hex;
		std::vector<uint8_t> shape(snapshot.plots.size());
		std::vector<int32_t> featureKey(snapshot.plots.size());
		std::vector<uint64_t> decorKey(snapshot.plots.size());
		for (size_t i = 0; i < snapshot.plots.size(); ++i)
		{
			const PlotView& p = snapshot.plots[i];
			shape[i] = uint8_t((p.water ? 1 : 0) | (p.hills ? 2 : 0) | (p.peak ? 4 : 0) | (p.riverSouth ? 8 : 0) | (p.riverEast ? 16 : 0));
			// (the feature as unsigned: no feature, -1, would set every high bit, the city's bit 30 among them)
			featureKey[i] = int32_t(uint16_t(p.feature)) << 8 | p.featureVariety;
			// (the route's 8 bits and the layout's 16: two of them 256 or 65536 apart on a plot would look unchanged)
			decorKey[i] = uint64_t(uint16_t(p.improvement)) | uint64_t(uint16_t(p.bonus)) << 16 | uint64_t(uint8_t(p.route)) << 32 |
				uint64_t(p.riverSouth) << 40 | uint64_t(p.riverEast) << 41 | uint64_t(uint16_t(p.layout + 1)) << 42 |
				uint64_t(p.improvementState & 3) << 58 | uint64_t(p.bonusState & 3) << 60;
		}
		// (a city clears the trees round it: a new one cuts them again)
		for (const CityView& c : snapshot.cities)
			if (const int64_t at = int64_t(c.x) + int64_t(c.y) * snapshot.width; at >= 0 && size_t(at) < featureKey.size())
				featureKey[size_t(at)] |= 1 << 30;
		const bool reshaped = resized || shape != m->shape;
		const bool refeatured = reshaped || newArt || featureKey != m->featureKey;
		const bool redecorated = reshaped || newArt || decorKey != m->decorKey;

		m->map = snapshot;
		if (newArt || reshaped)
			m->cityLayouts.clear();
		if (newArt)
		{
			m->buildAtlas();
			m->buildDecals();
			m->buildWaterArt();
			m->readSunLight();
			m->artGeneration = snapshot.artGeneration;
		}
		if (reshaped)
		{
			m->shape = std::move(shape);
			m->buildTerrain();
			m->buildWater();
		}
		m->renderer.setWasVisible(m->map.wasVisible);
		m->updatePlots(resized);
		// Improvements, resources and roads first: they clear trees from the features.
		if (redecorated)
		{
			m->decorKey = std::move(decorKey);
			m->buildDecor();
		}
		m->updateBorders();
		if (refeatured || redecorated)
		{
			m->featureKey = std::move(featureKey);
			m->buildFeatures();
			m->cutTrees();
		}
		m->buildCities();
		m->buildUnits();
		m->updateMinimap();
		m->hasMap = true;
		// The plot each piece stands on, for the fog of war (a corner piece: the plot north-east of it).
		for (auto* list : { &m->features, &m->decor, &m->cities })
			for (auto& inst : *list)
				if (inst.plot < 0)
					if (const auto p = plotAt(inst.center))
						inst.plot = p->first + p->second * snapshot.width;
	}

	void MapView::reloadArt(const std::vector<std::string>& keys)
	{
		if (keys.empty())
			return;
		// (kept for the trees that stand in rivers; read again when next asked for)
		bool rivers = false;
		for (const std::string& key : keys)
			m->waterAlpha.erase(key);
		for (auto& [name, lm] : m->models)
			if (lm && lm->water && std::ranges::find(keys, lm->water->texture) != keys.end())
				if (const auto loc = m->assets.locate(lm->water->texture))
					rivers = m->setWaterAlpha(*lm->water, *loc) || rivers;
		if (!m->hasMap)
		{
			m->artGeneration = ~0ull; // (the next game's map reads it all)
			return;
		}
		const auto any = [&](std::string_view under) { return std::ranges::any_of(keys, [&](const std::string& k) { return k.starts_with(under); }); };
		++m->artReloads;
		if (any("art/terrain/textures/"))
			m->buildAtlas();
		if (any("art/terrain/features/"))
			m->buildDecals();
		if (any("art/terrain/water/"))
			m->buildWaterArt();
		if (rivers)
		{
			m->featureKey.clear();
			setMap(MapSnapshot(m->map));
		}
		else
			m->updateMinimap();
	}

	bool MapView::empty() const { return !m->hasMap; }
	void MapView::clear()
	{
		m->hasMap = false;
		m->effects.clear();
		m->bursts.clear();
		m->pendingBursts.clear();
		m->pendingEffects.clear();
		m->motions.clear();
		m->cityLayouts.clear();
	}
	const MapSnapshot& MapView::map() const { return m->map; }
	void MapView::triggerEffect(const std::string& nif, int x, int y, float fx, float fy, float degrees, float scale, float rate)
	{
		if (!m->hasMap)
		{
			if (m->pendingBursts.size() < 48)
				m->pendingBursts.push_back([=, this] { triggerEffect(nif, x, y, fx, fy, degrees, scale, rate); });
			return;
		}
		if (m->bursts.size() >= 48)
			return;
		const Vec3 w = m->point(float(x) + fx, float(y) + fy);
		const float wx = w.x, wy = w.y;
		m->addBurst(m->model(nif, ""), placement({ wx, wy, m->ground(wx, wy) }, degrees * std::numbers::pi_v<float> / 180, scale > 0 ? scale : 1), rate);
	}

	void MapView::settleFog()
	{
		if (m->hasMap)
			m->updatePlots(true);
	}

	void MapView::update(float dt)
	{
		m->fadeFog();
		dt *= debug.speed;
		m->time += dt;
		m->debugPlay.clock += dt * m->debugPlay.rate;
		if (m->hasMap && !m->pendingBursts.empty())
			for (const auto& set : std::exchange(m->pendingBursts, {}))
				set();
		if (m->hasMap && !m->pendingEffects.empty())
		{
			std::vector<Impl::PendingEffect> due;
			std::erase_if(m->pendingEffects, [&](const Impl::PendingEffect& e) {
				if (m->time < e.at)
					return false;
				due.push_back(e);
				return true;
			});
			for (const auto& e : due)
				m->triggerEffectByType(e.type, e.x, e.y, e.fx, e.fy);
		}
		if (m->ring.ok)
			m->ring.player.update(dt);
		m->finishMotions();
	}

	void MapView::draw()
	{
		drawScene(false);
	}

	void MapView::drawInset()
	{
		if (!m->hasMap)
			return;
		const bool effects = m->showEffects;
		m->showEffects = false;
		drawScene(true);
		m->showEffects = effects;
	}

	std::vector<MapView::DebugClip> MapView::debugClips(uint64_t unit, int figure)
	{
		std::vector<DebugClip> out;
		Impl::Instance* inst = m->unitFigure(unit, figure);
		if (!inst || !inst->model)
			return out;
		const auto& clips = m->allClips(*inst->model);
		try
		{
			// (in the KFM's order)
			const auto loc = m->assets.locate(inst->model->kfmKey);
			if (!loc)
				return out;
			for (const auto& a : nif::parseKfm(m->assets.read(*loc)).animations)
				if (const auto clip = clips.find(a.eventCode); clip != clips.end())
				{
					DebugClip& c = out.emplace_back();
					// (as the original's list has it: the file's name and "_clone")
					c.name = a.kfFile.substr(a.kfFile.find_last_of("/\\") + 1) + "_clone";
					c.code = a.eventCode;
					c.length = clip->second.duration();
					for (const auto& [at, text] : clip->second.textKeys())
						c.textKeys.emplace_back(at, text);
				}
		}
		catch (const std::exception&)
		{
		}
		return out;
	}

	void MapView::debugPlay(uint64_t unit, int figure, uint32_t code, bool loop, float stagger)
	{
		// (each figure's model, when they are not all of one)
		for (Impl::Instance& inst : m->units)
			if (inst.unit == unit && inst.model)
				m->allClips(*inst.model);
		if (m->debugPlay.unit != unit)
			m->debugPlay = { .unit = unit, .clock = m->time };
		auto& d = m->debugPlay;
		d.playing = true, d.loop = loop, d.figure = figure, d.code = code, d.start = d.clock, d.stagger = std::clamp(stagger, 0.0f, 1.0f);
	}

	void MapView::debugRate(uint64_t unit, float rate)
	{
		if (m->debugPlay.unit != unit)
			m->debugPlay = { .unit = unit, .clock = m->time };
		m->debugPlay.rate = std::max(0.0f, rate);
	}

	void MapView::debugStop() { m->debugPlay = {}; }

	void MapView::drawMinimapGround()
	{
		if (!m->hasMap)
			return;
		const Options kept = options;
		const bool fog = m->fog;
		options = {};
		options.borders = options.improvements = options.cities = options.units = options.banners = options.flags = options.healthBars = options.effects = false;
		options.frozen = true;
		m->fog = false;
		drawScene(true);
		options = kept;
		m->fog = fog;
	}

	void MapView::renderFarGround()
	{
		if (!m->hasMap || m->farShown() <= 0)
			return;
		const uint64_t key = m->farGroundKey();
		if (key == m->farKey && m->farTarget.color)
			return;
		m->farKey = key;
		Camera above = minimapCamera(true);
		above.aspect = m->worldW() / m->worldH(); // (the picture is square, the map is not)
		// (at the picture's own size: drawn larger and reduced, the rivers and roads come out sharper
		// than the original's)
		OffscreenTarget drawn;
		m->renderer.beginInset(drawn, Impl::kFarSize, Impl::kFarSize, above, { 0, 0, 0 });
		const Options kept = options;
		const bool fog = m->fog;
		options = {};
		options.borders = options.cities = options.units = options.banners = options.flags = options.healthBars = options.effects = false;
		options.fog = m->fog = false; // (laid over the sheet when it is drawn)
		options.frozen = true;
		m->overSeam = true;
		drawScene(true);
		m->overSeam = false;
		options = kept;
		m->fog = fog;
		m->renderer.endInset();
		m->renderer.reduce(drawn, m->farTarget, Impl::kFarSize, Impl::kFarSize, Impl::kFarLevels);
	}

	Camera MapView::minimapCamera(bool whole) const
	{
		const auto [sx, sy] = whole ? std::pair{ 0, 0 } : m->shift();
		const float w = m->worldW(), h = m->worldH();
		Camera c;
		c.target = { w / 2 + float(sx) * m->S(), h / 2 + float(sy) * m->S(), 0 };
		c.yaw = -std::numbers::pi_v<float> / 2;
		c.pitch = std::numbers::pi_v<float> / 2;
		// (from so high that the hills stand straight)
		c.distance = 8 * h;
		c.fovY = 2 * std::atan(0.5f * h / c.distance);
		return c;
	}

	uint64_t MapView::minimapGroundKey(bool whole) const
	{
		const auto [sx, sy] = whole ? std::pair{ 0, 0 } : m->shift();
		uint64_t k = 1469598103934665603ull;
		const auto add = [&](uint64_t v) { k = (k ^ v) * 1099511628211ull; };
		add(uint64_t(m->map.width)), add(uint64_t(m->map.height)), add(uint64_t(uint32_t(sx))), add(uint64_t(uint32_t(sy))), add(m->artReloads);
		for (const PlotView& p : m->map.plots)
			add(uint64_t(uint32_t(p.terrain)) << 32 ^ uint64_t(uint32_t(p.feature)) << 8 ^ uint64_t((p.water ? 1 : 0) | (p.hills ? 2 : 0) | (p.peak ? 4 : 0) |
				(p.riverSouth ? 8 : 0) | (p.riverEast ? 16 : 0)));
		return k;
	}

	void MapView::drawScene(bool inset)
	{
		if (!m->hasMap)
			return;
		static const Debug kNothing;
		const Debug& hide = inset ? kNothing : debug; // (what the Debug Menu hides)
		if (!inset)
		{
			m->frozen = options.frozen || debug.frozen;
			m->showEffects = options.effects && !debug.hideEffects;
		}
		m->hideRoutes = hide.hideRoutes, m->hideBonuses = hide.hideBonuses;
		if (m->fog != options.fog)
		{
			m->fog = options.fog;
			m->updateMinimap();
		}
		Frustum frustum(m->renderer.viewProjection());
		frustum.all = m->renderer.globe();
		if (!inset)
		{
			++m->effectFrame;
			m->effectsThisFrame.clear();
		}
		if (!inset)
			m->drawNightSky();
		// (far out: the ground's picture over the live ground, then in place of it; with something
		// hidden by the Debug Menu the live ground, which can leave it out)
		const bool parts = hide.hideTerrain || hide.hideWater || hide.hideFeatures || hide.hideImprovements || hide.hideRoutes || hide.hideBonuses;
		const float farShown = inset || parts || !options.improvements || !options.features ? 0 : m->farShown();
		const bool live = farShown < 1 || !m->farTarget.color;
		if (!hide.hideTerrain && live)
			m->drawTerrain(frustum, options);
		m->renderer.setFog(options.fog ? m->plotTex.get() : nullptr, m->S(), uint32_t(m->map.width), uint32_t(m->map.height), m->map.wrapX,
			m->map.wrapY, m->map.hex);
		// The culture borders over the ground and what is laid on it (the original: their line over
		// a river's water along its bank), under what stands on it (the soft dirt under resources
		// and improvements blends over the border as over the ground).
		if (options.improvements && !hide.hideImprovements && live)
		{
			m->drawInstances(m->decor, frustum, false, 1);
			m->drawHexRivers();
			m->renderer.drawGroundBlended();
		}
		const bool borders = inset || (m->skyShown() <= 0 && !hide.hideCulture); // (none in the world view)
		if (borders)
			m->drawBorders(frustum, options, 1);
		if (options.improvements && !hide.hideImprovements && live)
		{
			m->patchesOnly = true;
			m->drawInstances(m->decor, frustum, false, 0);
			m->patchesOnly = false;
			m->renderer.drawGroundBlended();
		}
		if (options.features && !hide.hideFeatures && live)
			m->drawInstances(m->features, frustum);
		if (options.improvements && !hide.hideImprovements && live)
		{
			m->laidDrawn = true;
			m->drawInstances(m->decor, frustum, false, 0);
			m->laidDrawn = false;
		}
		// The sea's water over what is under it: the rivers' water laid on the ground (a delta's,
		// out at sea, seen through the sea's) and what stands in the water.
		m->renderer.drawGroundBlended();
		// The ships, before the water: it is blended over what lies under its surface (Water.fx:
		// AlphaBlendEnable, SrcAlpha / InvSrcAlpha, f3WaterAlpha), so a submarine's hull and a
		// ship's below its waterline show through the water, and its shadow on the sea floor
		// faintly. Seen in Wine (testgames/shots/wine-allunits/ua-120-submarine.png,
		// ua-121-attack-submarine.png, ua-116-destroyer.png): the submarines' hulls pale blue
		// with the tower clear above, the destroyer's red bottom all but gone, the shadows soft.
		// Drawn after the water they stood whole and bright on it.
		const bool unitsDrawn = options.units && !hide.hideUnits && !options.cityScreen && !inset && m->skyShown() <= 0;
		if (!inset)
		{
			m->figureHits.clear();
			m->flagDraws.clear();
		}
		if (unitsDrawn)
		{
			const size_t mark = m->renderer.blendedMark();
			m->afloatPass = 1;
			m->drawInstances(m->units, frustum, true);
			m->afloatPass = 0;
			m->renderer.drawBlendedFrom(mark);
			m->renderer.setUnitLight(false);
			m->renderer.setMechLight(false);
		}
		if (!hide.hideWater && live)
			m->drawWater(frustum, options);
		if (borders)
			m->drawBorders(frustum, options, 2);
		m->drawFarGround(farShown);
		if (options.cities && !hide.hideCities && (options.globeBuildings || !m->renderer.globe()))
			m->drawInstances(m->cities, frustum);
		if (inset)
			return;
		// (the smoke and dust of the cities and improvements, before the units: a unit in an
		// angry or sick city is not behind them, whatever way it is seen from)
		m->renderer.drawParticlesNow();
		// (bright over the fog of war: the original's recommended city place in Advanced Start, whose
		// plots are all fogged, seen on Windows)
		if (borders && !m->groundCircles.empty())
		{
			m->renderer.setFog(nullptr, m->S(), uint32_t(m->map.width), uint32_t(m->map.height), m->map.wrapX, m->map.wrapY, m->map.hex);
			m->drawGroundCircles(frustum);
			m->renderer.drawBlendedNow();
			m->renderer.setFog(options.fog ? m->plotTex.get() : nullptr, m->S(), uint32_t(m->map.width), uint32_t(m->map.height),
				m->map.wrapX, m->map.wrapY, m->map.hex);
		}
		m->drawYieldSymbols(frustum, options, true);
		if (unitsDrawn)
		{
			// (the glow of units that can take a promotion now, not at the frame's end: it lies on the
			// ground, under the yield symbols and the figures; seen in the original on Windows)
			m->drawPromotionGlows(frustum);
			m->renderer.drawParticlesNow();
			// (the selection rings under the units: the figures on them cover them)
			m->ringsDrawn = hide.hideSelection || m->drawRings();
			m->afloatPass = 2;
			m->drawInstances(m->units, frustum, true);
			m->afloatPass = 0;
			m->drawYieldSymbols(frustum, options, false);
			if (options.flags && !hide.hideFlags && !options.battleZoom)
				m->drawFlags(frustum);
			if (options.flags && !hide.hideBars && !options.battleZoom && options.healthBars && m->renderer.camera().distance > m->map.cameraMinDistance + 0.5f)
				m->drawHealthBars(frustum);
		}
		else
			m->drawYieldSymbols(frustum, options, false);
		m->drawBursts(frustum);
		if (!hide.hideTerrain)
			m->drawIceCaps();
		m->drawClouds();
		// (the particles of what is no longer drawn: gone)
		std::erase_if(m->effects, [&](const auto& e) { return e.second.drawn != m->effectFrame; });
	}

	std::vector<uint8_t> MapView::territoryMinimap(float alpha, bool wholeMap) const
	{
		std::vector<uint8_t> pixels;
		if (m->hasMap)
			m->paintMinimap(pixels, alpha, false, wholeMap);
		return pixels;
	}

	std::optional<std::pair<int, int>> MapView::figureAt(Vec3 a, Vec3 b) const
	{
		if (!m->hasMap)
			return std::nullopt;
		const Vec3 d = b - a;
		const float dd = dot(d, d);
		if (dd <= 0)
			return std::nullopt;
		float best = std::numeric_limits<float>::max();
		int plot = -1;
		for (const auto& h : m->figureHits)
		{
			// (the ray's nearest point to the middle, within the radius)
			const float t = dot(h.center - a, d) / dd;
			if (t < 0)
				continue;
			const Vec3 p = a + d * t, off = p - h.center;
			if (dot(off, off) <= h.radius * h.radius && t < best)
				best = t, plot = h.plot;
		}
		if (plot < 0)
			return std::nullopt;
		return std::pair{ plot % m->map.width, plot / m->map.width };
	}

	namespace
	{
		std::wstring wide(std::string_view s)
		{
			if (s.empty())
				return {};
			const int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), int(s.size()), nullptr, 0);
			std::wstring w(size_t(n), L'\0');
			MultiByteToWideChar(CP_UTF8, 0, s.data(), int(s.size()), w.data(), n);
			return w;
		}
	}

	// The city bars of the game: population in the owner's colour, name, the food and
	// production bars and what is being built where the active player may see them.
	void MapView::drawOverlay(Overlay& overlay)
	{
		// (no bars drawn, none to click: a city's screen hides them where they were)
		m->cityBars.clear();
		if (!m->hasMap || !options.banners || debug.hideBillboards || !options.cities || options.cityScreen)
			return;
		const Overlay::MapFont mapFont(overlay);
		// (on the globe the cities' bars only, as the original: no units' flags)
		const bool onGlobe = m->renderer.globe();
		const float* vp = m->renderer.viewProjection();
		const float distance = m->renderer.camera().distance / m->S();
		const float scale = std::clamp(1.3f - distance / 60, 0.7f, 1.1f);
		const float W = overlay.screenWidth(), H = overlay.screenHeight();
		const auto toScreen = [&](Vec3 p, float& x, float& y) {
			const float cw = vp[12] * p.x + vp[13] * p.y + vp[14] * p.z + vp[15];
			if (cw <= 0)
				return false;
			x = ((vp[0] * p.x + vp[1] * p.y + vp[2] * p.z + vp[3]) / cw + 1) * 0.5f * W;
			y = (1 - (vp[4] * p.x + vp[5] * p.y + vp[6] * p.z + vp[7]) / cw) * 0.5f * H;
			return x > -50 && x < W + 50 && y > -50 && y < H + 50;
		};
		// The units' flags: the visible owner's decal and colours, health, and stack count.
		const UnitView* bubble = nullptr;
		std::pair<float, float> bubbleTip;
		// (none while the camera is in close over a battle: Combat Zoom, as drawFlags)
		if (!onGlobe && options.flags && !debug.hideUnits && !debug.hideFlags && !options.battleZoom && options.units && m->skyShown() <= 0 && m->renderer.camera().distance > m->map.cameraMinDistance + 0.5f)
			for (const UnitView& u : m->map.units)
			{
				const int plot = u.x + u.y * m->map.width;
				if (options.fog && !m->map.plots[size_t(plot)].visible)
					continue;
				// (a stack fighting shows no flag, nor a ring, while the battle is on: the original's)
				if (u.battle >= 0)
					continue;
				// (where the unit is: the original's flag stands there at once, while its figures
				// still walk there)
				Vec3 p = m->centre(u.x, u.y);
				const uint64_t key = uint64_t(uint32_t(u.owner)) << 32 | uint32_t(u.id);
				const bool walking = m->activeMotion(key) != nullptr;
				p.x += m->wrapOffset(p.x);
				if (u.selected && !m->ringsDrawn && !walking)
				{
					// The selection, without the game's art: a ring on the ground round the stack.
					Vec3 g = p;
					g.z = m->ground(p.x, p.y);
					float gx = 0, gy = 0, ex = 0, ey = 0;
					if (toScreen(g, gx, gy) && toScreen(g + Vec3{ 0.3f * m->S(), 0, 0 }, ex, ey))
					{
						const float rx = std::abs(ex - gx), ry = rx * 0.55f;
						const float pulse = 0.65f + 0.35f * std::sin(m->time * 5);
						overlay.ellipse(gx, gy, rx, ry, { 0, 0, 0 }, 0.6f, 4);
						overlay.ellipse(gx, gy, rx, ry, { 0.3f, 1, 0.4f }, pulse, 2.2f);
					}
				}
				p.z = m->ground(p.x, p.y);
				// (a selected unit whose plot's centre, on the ground, is under the top of the
				// interface's action buttons: its bubble, pointing at it from above)
				if (u.selected && !walking && options.bottomPanel > 0 && !u.button.empty())
				{
					float gx = 0, gy = 0;
					if (toScreen(p, gx, gy) && gy > H - options.bottomPanel)
						bubble = &u;
				}
				p.z += 0.3f * m->S() * m->figureZoom();
				float x = 0, y = 0;
				if (!toScreen(p, x, y))
					continue;
				if (bubble == &u)
					bubbleTip = { x, y };
				const PlayerView* owner = u.shownOwner >= 0 && size_t(u.shownOwner) < m->map.players.size() ? &m->map.players[size_t(u.shownOwner)] : nullptr;
				const Color primary = owner ? owner->primary : Color{}, secondary = owner ? owner->secondary : Color{ 0, 0, 0 };
				const float flagScale = scale * std::clamp(18 / std::max(distance, 1.0f), 0.8f, 2.0f);
				const float fw = 24 * flagScale, fh = 30 * flagScale;
				float topY = y - fh;
				if (const auto it = m->flagDraws.find(plot); it != m->flagDraws.end())
				{
					float topX = 0;
					if (!toScreen(it->second.clothBottom, x, y) || !toScreen(it->second.top, topX, topY))
						continue;
				}
				else
				{
					// Mods without usable flag models can still show the civilization's emblem.
					if (const ButtonArt::Icon* flag = owner ? m->flagArt.flag(owner->flagDecal, primary, secondary, owner->whiteFlag) : nullptr)
						overlay.image(flag->key, flag->bgra, flag->width, flag->height, 1, x - fw / 2, y - fh, x + fw / 2, y);
					else
						overlay.rect(x - fw / 2, y - fh, x + fw / 2, y, primary, 0.95f);
				}
				const auto drawn = m->flagDraws.find(plot);
				if (u.count > 1 && (drawn == m->flagDraws.end() || !drawn->second.medallions))
					overlay.text(std::to_wstring(u.count), x + fw / 2 + 2, topY - 1, 10 * scale, { 1, 1, 1 }, 0.95f, true);
			}
		if (bubble)
			m->drawUnitBubble(overlay, bubbleTip.first, bubbleTip.second, bubble->button);
		// The city bars, as CityBar.nif lays them out (cityBarLayout; in its units: the game's banner
		// 128 x 32 with its top at the origin, the population's circle at its left end, the
		// production symbol at its right end, the icon line above), facing the screen.
		// Placed as CIV4DetailManager's CITYBILLBOARD_RADIUS places it: its top on the ground
		// south of the city (towards the bottom of the screen), 90 units out up close, 35 at
		// 5000 and beyond; the original's grid shows it no closer than 70 there. Sized as
		// measured in the original (the star's width, at camera distances of 5 to 102 plots):
		// CITYBILLBOARD_SCALE's 1.5 up close to its 0.67 far out, in points a model unit.
		const float plots = m->renderer.camera().distance / m->S();
		const float civ = m->S() / 180; // (the original's units: 180 a plot)
		const float units = plots * 180;
		const float radius = std::max(70.0f, std::lerp(90.0f, 35.0f, std::clamp((units - 700) / 4300, 0.0f, 1.0f)));
		const float k = [&] {
			static constexpr std::array<std::pair<float, float>, 8> measured{ { { 3.89f, 1.39f }, { 5.18f, 1.327f }, { 8.8f, 1.16f },
				{ 12.3f, 0.962f }, { 14.85f, 0.913f }, { 28.5f, 0.743f }, { 47.5f, 0.718f }, { 102, 0.694f } } };
			if (plots <= measured.front().first)
				return measured.front().second;
			for (size_t i = 1; i < measured.size(); ++i)
				if (plots <= measured[i].first)
					return std::lerp(measured[i - 1].second, measured[i].second,
						(plots - measured[i - 1].first) / (measured[i].first - measured[i - 1].first));
			return measured.back().second;
		}();
		const float yaw = m->renderer.camera().yaw;
		const Vec3 towardsScreenBottom{ std::cos(yaw), std::sin(yaw), 0 };
		ButtonArt* art = overlay.buttonArt();
		const auto symbol = [&](const std::string& button) -> const ButtonArt::Icon* {
			if (!art || button.empty())
				return nullptr;
			if (const auto it = m->cityBarSymbols.find(button); it != m->cityBarSymbols.end())
				return it->second.width ? &it->second : nullptr;
			ButtonArt::Icon& out = m->cityBarSymbols[button];
			const ButtonArt::Icon* icon = art->icon(button);
			const ButtonArt::Icon* mask = art->icon("Art/Interface/CityBar/ProductionIconMask.tga");
			if (!icon || !mask || !mask->width || !mask->height)
				return nullptr;
			out = *icon;
			out.key = std::hash<std::string>{}("citybar-symbol:" + button);
			for (uint32_t y = 0; y < out.height; ++y)
				for (uint32_t x = 0; x < out.width; ++x)
				{
					const uint8_t* mp = mask->bgra.data() + (size_t(y * mask->height / out.height) * mask->width + x * mask->width / out.width) * 4;
					const float keep = float(mp[3]) / 255;
					uint8_t* p = out.bgra.data() + (size_t(y) * out.width + x) * 4;
					for (int i = 0; i < 4; ++i)
						p[i] = uint8_t(float(p[i]) * keep + 0.5f);
				}
			return &out;
		};
		const CityBarLayout& bar = m->cityBarLayout();
		for (const CityView& c : m->map.cities)
		{
			if (options.fog && !m->map.plots[size_t(c.x) + size_t(c.y) * size_t(m->map.width)].revealed)
				continue;
			Vec3 p = m->centre(c.x, c.y);
			p.x += m->wrapOffset(p.x);
			p.z = m->ground(p.x, p.y);
			p = p + towardsScreenBottom * (radius * civ);
			// On the globe: where it bends the place to, none round its far side, and smaller towards
			// its rim, by CIV4DetailManager's CITYBILLBOARD_ANGLE_SCALE (0 to 0.75 to 1; taken to be of
			// how much the globe faces the eye there, which the original's smaller bars near the rim
			// fit, pn50-globe).
			float shrink = 1;
			if (onGlobe)
			{
				const GlobeShape g = m->renderer.globeShape();
				const Vec3 eye = m->renderer.camera().eye();
				const GlobePoint flat{ p.x, p.y, p.z }, a = globeBend(g, flat), b = globeBend(g, { p.x, p.y, p.z + 10 });
				Vec3 up{ b.x - a.x, b.y - a.y, b.z - a.z }, to{ eye.x - a.x, eye.y - a.y, eye.z - a.z };
				const float facing = dot(up, to) / std::max(std::sqrt(dot(up, up) * dot(to, to)), 1e-6f);
				if (facing <= 0)
					continue;
				shrink = facing < 0.2f ? facing / 0.2f * 0.75f : 0.75f + (facing - 0.2f) / 0.8f * 0.25f;
				p = { a.x, a.y, a.z };
			}
			float ox = 0, oy = 0;
			if (!toScreen(p, ox, oy))
				continue;
			// (a point of the bar's model on the screen)
			const float kc = k * shrink;
			const auto X = [&](float u) { return ox + u * kc; };
			const auto Y = [&](float v) { return oy - v * kc; };

			// (a click on it is one on the city: the population's circle to the production symbol)
			m->cityBars.push_back({ X(bar.population.x0), Y(bar.outline.y0), X(bar.symbol.x1), Y(bar.outline.y1), c.x, c.y });

			// The glow of a selected city's bar, and of the bar under the mouse (seen in the original on
			// Windows): CityBar.nif's billboard_glow, behind the rest, where its corners put the whole
			// texture; the capital's with its star. Half as strong under the mouse; a selected city's
			// goes between half and full and back in 0.75 s (a film of the original at 60 a second).
			const std::pair at{ c.x, c.y };
			const bool chosen = std::ranges::find(options.selectedBars, at) != options.selectedBars.end();
			if (chosen || at == options.hoveredBar)
				overlay.art(c.capital ? "Art/Interface/CityBar/CityBar_Glow.dds" : "Art/Interface/CityBar/CityBar_Glow_no_star.dds", X(bar.glow.x0), Y(bar.glow.y0),
					X(bar.glow.x1), Y(bar.glow.y1), { 1, 1, 1 }, chosen ? 0.75f + 0.25f * float(std::sin(m->time * 2 * std::numbers::pi / 0.75)) : 0.5f);

			// The banner: its background, the growth (upper half) and production (lower half)
			// bars, then its outline.
			overlay.rect(X(bar.background.x0), Y(bar.background.y0), X(bar.background.x1), Y(bar.background.y1), { 0, 0, 0 }, 0.5f, 16 * kc); // (CityBar.nif's BaseBarBackground: its material's alpha)
			for (const auto& [stored, rate, color, top] :
				{ std::tuple{ c.foodStored, c.foodRate, c.foodBar, 0.0f }, std::tuple{ c.productionStored, c.productionRate, c.productionBar, -16.0f } })
			{
				if (stored < 0)
					continue;
				const float b0 = X(bar.bar0), b1 = X(bar.bar1);
				const float s = std::clamp(stored, 0.0f, 1.0f), e = std::clamp(stored + rate, 0.0f, 1.0f);
				overlay.rect(b0, Y(top - 1.5f), b0 + (b1 - b0) * s, Y(top - 15.5f), color, 1);
				overlay.rect(b0 + (b1 - b0) * s, Y(top - 1.5f), b0 + (b1 - b0) * e, Y(top - 15.5f), color, 0.5f);
			}
			overlay.art("Art/Interface/CityBar/CityBar_Base.dds", X(bar.outline.x0), Y(bar.outline.y0), X(bar.outline.x1), Y(bar.outline.y1));

			// The population: the star of a capital, else the circle, in the game's colour.
			overlay.art(c.capital ? "Art/Interface/CityBar/CityBar_Star.tga" : "Art/Interface/CityBar/CityBar_Circle.tga", X(bar.population.x0), Y(bar.population.y0),
				X(bar.population.x1), Y(bar.population.y1),
				c.sizeDot);
			const float popSize = 26 * kc;
			overlay.text(std::to_wstring(c.population), X(bar.size.x), Y((bar.population.y0 + bar.population.y1) / 2) - popSize * 0.71f, popSize, c.sizeText, 1, false, Overlay::Align::Center,
				false);

			// The production symbol: what it builds, cut round, under its bevel.
			if (c.ownTeam)
			{
				const float x0 = X(bar.symbol.x0), x1 = X(bar.symbol.x1), y0 = Y(bar.symbol.y0), y1 = Y(bar.symbol.y1);
				if (const ButtonArt::Icon* icon = symbol(c.productionArt))
					overlay.image(icon->key, icon->bgra, icon->width, icon->height, 0, x0, y0, x1, y1);
				overlay.art("Art/Interface/CityBar/ProductionIconBevel.tga", x0, y0, x1, y1);
			}

			// The name in the upper half, what it builds in the lower, the icons above; without a shadow
			// (seen in the original; the size as its words are wide at five zooms).
			const std::wstring name = wide(c.name);
			overlay.text(name, X(bar.name.x), Y(bar.name.y + 1.8f), 14.3f * kc, { 1, 1, 1 }, 1, false, Overlay::Align::Center, false);
			if (!c.production.empty())
				overlay.richText(wide(c.production), X(bar.production.x), Y(bar.production.y + 1.8f), 14.3f * kc, false, { 1, 1, 1 }, 1, Overlay::Align::Center, false);
			if (!c.icons.empty())
				overlay.richText(wide(c.icons), X(bar.icons.x), Y(bar.icons.y), 14.3f * kc, false, { 1, 1, 1 }, 1, Overlay::Align::Center, false);
		}
	}

	std::optional<std::pair<int, int>> MapView::cityBarAt(float x, float y) const
	{
		for (auto it = m->cityBars.rbegin(); it != m->cityBars.rend(); ++it)
			if (x >= it->x0 && x <= it->x1 && y >= it->y0 && y <= it->y1)
				return std::pair{ it->x, it->y };
		return std::nullopt;
	}

	const std::vector<uint32_t>& MapView::terrainColors() const { return m->terrainColors; }
	std::pair<int, int> MapView::minimapShift() const { return m->shift(); }

	std::optional<std::array<int, 4>> MapView::seenBounds() const { return m->hasMap ? m->seen : std::nullopt; }

	const std::vector<uint8_t>& MapView::minimap(uint64_t& version) const
	{
		version = m->minimapVersion;
		return m->minimapPixels;
	}

	PlotGrid MapView::grid() const { return m->grid(); }
	float MapView::plotSize() const { return m->S(); }
	Vec3 MapView::worldSize() const { return { m->worldW(), m->worldH(), 0 }; }
	float MapView::groundHeight(float x, float y) const { return m->ground(x, y); }

	std::pair<float, float> MapView::sidePoint(float x, float y) const
	{
		if (!m->hex())
			return { x, y };
		const auto [bx, by] = m->hexSidesBent(x / m->S(), y / m->S());
		return { bx * m->S(), by * m->S() };
	}

	std::optional<std::pair<int, int>> MapView::plotAt(Vec3 world) const
	{
		if (!m->hasMap)
			return std::nullopt;
		auto [x, y] = m->grid().plotAt(world.x, world.y);
		if (m->map.wrapX)
			x = (x % m->map.width + m->map.width) % m->map.width;
		if (x < 0 || y < 0 || x >= m->map.width || y >= m->map.height)
			return std::nullopt;
		return std::pair{ x, y };
	}

	const std::vector<std::string>& MapView::problems() const { return m->problems; }
	void MapView::setGroundCircles(std::vector<GroundCircle> circles) { m->groundCircles = std::move(circles); }
	void MapView::setSoundHandler(std::function<void(const std::string&, float, float)> handler) { m->onSound = std::move(handler); }
}
