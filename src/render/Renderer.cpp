#include "Renderer.h"

#include "gfx/DdsImage.h"

#include <DirectXMath.h>
#ifdef _WIN32
#include <d3dcompiler.h>
#include <wrl/client.h>
#endif

#include <SDL3/SDL_init.h>
#include <SDL3/SDL_cpuinfo.h>
#ifdef __EMSCRIPTEN__
#include <emscripten/emscripten.h>

// Until the browser takes the next frame. A hidden page is given none: a timer ends the wait there, and the game (and who plays along) goes on.
EM_ASYNC_JS(void, waitForScreen, (), {
	await new Promise(go => {
		const late = setTimeout(go, document.hidden ? 0 : 100);
		requestAnimationFrame(() => { clearTimeout(late); setTimeout(go); });
	});
});
#endif

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <format>
#include <stdexcept>

using namespace DirectX;
#ifdef _WIN32
using Microsoft::WRL::ComPtr;
#endif

namespace oc4::render
{
	namespace
	{
#if defined(__APPLE__) || defined(__EMSCRIPTEN__)
		// Metal and WebGPU: the same HLSL as text, translated ahead of time by tools/shaders/gen_msl.py and gen_wgsl.py.
		struct TranslatedShader
		{
			const char* file;
			const char* entry;
			const char* source;
		};
		const TranslatedShader kTranslatedShaders[] = {
#ifdef __APPLE__
#include "MslShaders.inc"
#else
#include "WgslShaders.inc"
#endif
		};
#endif
#ifdef OC4_SPIRV_SHADERS
		// Vulkan, chosen with OC4_GPU=vulkan (macOS through MoltenVK, or Windows): the same HLSL, translated
		// ahead of time by tools/shaders/gen_spirv.py.
		struct SpirvShader
		{
			const char* file;
			const char* entry;
			const uint32_t* code;
			size_t size;
		};
#include "SpirvShaders.inc"

		bool useVulkan()
		{
#if !defined(_WIN32) && !defined(__APPLE__) && !defined(__EMSCRIPTEN__)
			return true; // Linux: Vulkan is the only GPU backend with shaders
#else
			const char* gpu = std::getenv("OC4_GPU");
			return gpu && std::strcmp(gpu, "vulkan") == 0;
#endif
		}
#elif !defined(_WIN32) && !defined(__APPLE__) && !defined(__EMSCRIPTEN__)
#error "Linux draws through Vulkan only: configure with -DOC4_SPIRV_SHADERS=ON"
#endif
		constexpr char kShaderBody[] = R"hlsl(

cbuffer Object : register(b1, UNIFORMS)
{
	float4 matDiffuse;  // rgb + alpha
	float4 matAmbient;
	float4 matEmissive;
	float4 teamColor;
	float4 world[3];    // rigid items: 3x4 rows, p' = (dot(row0,p), dot(row1,p), dot(row2,p))
	float4 baseUv[2];   // 2x3 rows: uv' = (dot(row0.xyz, (u,v,1)), dot(row1.xyz, (u,v,1)))
	float4 decalUv[2];
	uint flags;         // bit0 base map, bit1 alpha test, bits2-3 vertex color mode, bit4 lit, bit5 decal, bit6 team colour base, bit7 skinned, bit8 on the ground, bit11 a leader's shading, bit12 flag, bit13 alpha twice, bit14 the units' light, bit15 fixed light, bit18 a unit's gloss shader, bit19 the mech units' light, bit20 a node's environment map, bit16 mech team colour
	uint alphaFunc;
	float alphaRef;
	uint treesCut;      // a forest piece (its vertices' red: the tree, 1-based): trees 1..32 by bit not drawn
	float4 fogPoint;    // xy: with flags bit 25, the point whose fog of war the whole draw takes
	float4 envAxes[2];  // with flags bit 20: the environment map's own z and y axes, in the world
};

cbuffer Bones : register(b2, UNIFORMS)
{
	float4 bones[128 * 3]; // world(bone) * skinToBone, 3x4 rows each
};

// A model's own lights (flags bit 15: a leader's parts without its shader), as Direct3D's
// fixed-function pipeline lights them: point lights without falloff, the ambient lights' sum, at
// the vertices (VSMain), the lit colour blended between them.
cbuffer FixedLights : register(b3, UNIFORMS)
{
	float4 fixedLightPos[8];   // world position; w 1: a light
	float4 fixedLightColor[8]; // diffuse * dimmer
	float4 fixedAmbient;
};

Texture2D<float> groundHeights : register(t0, space0); // vertex shader: the terrain's heights
SamplerState groundSampler : register(s0, space0);
Texture2D baseMap : register(t0, space2);
Texture2D decalMap : register(t1, space2);
Texture2D fogPlots : register(t2, space2);             // the plots (16-bit unorm), for the fog of war
Texture2D leaderEnv : register(t3, space2);            // a leader's maps (flags bit 11)
Texture2D leaderNormals : register(t4, space2);
Texture2D leaderSpecular : register(t5, space2);
Texture2D leaderEnvMask : register(t6, space2);
SamplerState baseSampler : register(s0, space2);
SamplerState decalSampler : register(s1, space2);

// Height of the terrain under a world position (groundGrid: 1 / cell size, columns, rows, wrap width).
float groundAt(float2 xy)
{
	if (groundGrid.y <= 0)
		return 0;
	if (groundGrid.w > 0)
		xy.x -= floor(xy.x / groundGrid.w) * groundGrid.w;
	// (on the terrain's own two triangles a quad, split from its south-west to its north-east
	// point as MapView's index buffer: a blend of the four points would lie above or below the
	// drawn ground between them, by much on the coarse grid without High Detail Terrain)
	const float2 g = clamp(xy * groundGrid.x, 0, groundGrid.yz - 1.001);
	const int2 c = int2(floor(g));
	const float2 f = g - float2(c);
	// (each point read at its texel's centre, where the sampler's blend is that point alone)
	const float2 t = (float2(c) + 0.5) / groundGrid.yz, d = 1 / groundGrid.yz;
	const float h00 = groundHeights.SampleLevel(groundSampler, t, 0), h10 = groundHeights.SampleLevel(groundSampler, t + float2(d.x, 0), 0);
	const float h01 = groundHeights.SampleLevel(groundSampler, t + float2(0, d.y), 0), h11 = groundHeights.SampleLevel(groundSampler, t + d, 0);
	return f.x >= f.y ? h00 + f.x * (h10 - h00) + f.y * (h11 - h10) : h00 + f.y * (h01 - h00) + f.x * (h11 - h01);
}

// What the active team knows where a pixel is, blended between plot centres as on the terrain:
// black where it has not been, dimmed where it does not see now.
float fogAt(float2 xy)
{
	if (fogGrid.x <= 0)
		return 1;
	const int2 size = int2(fogGrid.yz);
	const uint wrap = uint(fogGrid.w);
	const float2 c = xy / fogGrid.x - 0.5;
	const int2 cell = int2(floor(c));
	const float2 w = smoothstep(0, 1, c - cell);
	float2 k[4];
	[unroll] for (int i = 0; i < 4; ++i)
	{
		int2 q = cell + int2(i & 1, i >> 1);
		// (in floats: an integer modulo is slow on some GPUs, Maxwell's among them; exact for map sizes)
		int2 m = q - int2(float2(size) * floor((float2(q) + 0.5) / float2(size)));
		q.x = (wrap & 1) ? m.x : clamp(q.x, 0, size.x - 1);
		q.y = (wrap & 2) ? m.y : clamp(q.y, 0, size.y - 1);
		// (as the terrain's fogKnown)
		const float shade = fogPlots.Load(int3(q, 0)).b;
		k[i] = float2(saturate(shade / max(wasVisible, 0.0001)), saturate((shade - wasVisible) / max(1 - wasVisible, 0.0001)));
	}
	const float2 v = lerp(lerp(k[0], k[1], w.x), lerp(k[2], k[3], w.x), w.y);
	return v.x * lerp(wasVisible, 1, v.y);
}

float2 uvXform(float4 rows[2], float2 uv) { float3 h = float3(uv, 1); return float2(dot(rows[0].xyz, h), dot(rows[1].xyz, h)); }

struct VSIn
{
	float3 pos : TEXCOORD0;
	float3 nrm : TEXCOORD1;
	float2 uv  : TEXCOORD2;
	float4 col : TEXCOORD3;
	uint4 boneIdx : TEXCOORD4;
	float4 boneW  : TEXCOORD5;
};

struct PSIn
{
	float4 pos : SV_Position;
	float3 nrm : NORMAL;
	float2 uv  : TEXCOORD0;
	float4 col : COLOR0;
	float3 world : TEXCOORD1;
	float2 flat : TEXCOORD2; // the world position before the globe bends it
	float3 lit : TEXCOORD3;  // flags bit 15: the fixed lights' colour, at the vertex
	float2 env : TEXCOORD4;  // flags bit 20: where on a node's environment map
};

float3 xformPoint(float4 r0, float4 r1, float4 r2, float3 p) { float4 h = float4(p, 1); return float3(dot(r0, h), dot(r1, h), dot(r2, h)); }
float3 xformVector(float4 r0, float4 r1, float4 r2, float3 v) { return float3(dot(r0.xyz, v), dot(r1.xyz, v), dot(r2.xyz, v)); }

PSIn VSMain(VSIn i)
{
	float3 p, n;
	if (flags & 128)
	{
		p = 0;
		n = 0;
		[unroll] for (int k = 0; k < 4; ++k)
		{
			uint b = i.boneIdx[k] * 3;
			p += i.boneW[k] * xformPoint(bones[b], bones[b + 1], bones[b + 2], i.pos);
			n += i.boneW[k] * xformVector(bones[b], bones[b + 1], bones[b + 2], i.nrm);
		}
	}
	else
	{
		p = xformPoint(world[0], world[1], world[2], i.pos);
		n = xformVector(world[0], world[1], world[2], i.nrm);
	}
	if (flags & 256) // laid on the terrain (roads): heights are over it
		p.z += groundAt(p.xy);
	PSIn o;
	o.flat = p.xy;
	p = globeBend(p);
	// (laid on the terrain: a few units towards the eye, which moves it nowhere on screen. Its
	// points follow the terrain, but between them a hill bulges over its straight edges: roads
	// had holes on hills.)
	const float3 toEye = eyePos - p;
	if ((flags & 256) && dot(toEye, toEye) > 1)
		p += normalize(toEye) * 6;
	o.pos = mul(float4(p, 1), viewProj);
	o.nrm = n;
	o.uv = i.uv;
	o.col = i.col;
	o.world = p;
	o.lit = 0;
	o.env = 0;
	if (flags & 1048576)
	{
		// A node's environment map (NiTextureEffect): where the eye's ray reflects to, on the map as it
		// is turned: across along its z axis, down against its y axis. Measured in the original with a
		// map whose colours are its coordinates (gems within 0.005). At the vertices, as Direct3D's
		// fixed-function pipeline makes coordinates.
		const float3 r = reflect(normalize(p - eyePos), normalize(n));
		o.env = float2(dot(r, envAxes[0].xyz), -dot(r, envAxes[1].xyz)) * 0.5 + 0.5;
	}
	if (flags & 32768)
	{
		// At the vertices, as Direct3D's fixed-function lighting does: a light in among a model's
		// big triangles (the Civilopedia's "green bounce") makes no bright spot on their middles.
		// (Its lighting has no back face's normal: the vertex's, as it is.)
		const float3 vn = normalize(n);
		float3 d = 0;
		[unroll] for (int l = 0; l < 8; ++l)
			if (fixedLightPos[l].w > 0)
				d += saturate(dot(vn, normalize(fixedLightPos[l].xyz - p))) * fixedLightColor[l].rgb;
		const uint mode = (flags >> 2) & 3;
		const float3 emi = mode == 1 ? i.col.rgb : matEmissive.rgb;
		const float3 amb = mode == 2 ? i.col.rgb : matAmbient.rgb, dif = mode == 2 ? i.col.rgb : matDiffuse.rgb;
		o.lit = saturate(emi + amb * fixedAmbient.rgb + dif * d);
	}
	if (treesCut != 0)
	{
		const uint tree = uint(round(i.col.r * 255));
		if (tree >= 1 && tree <= 32 && ((treesCut >> (tree - 1)) & 1))
			o.pos = float4(0, 0, -1, 1); // (all its vertices to one point behind the near plane: nothing)
	}
	return o;
}

bool passes(uint func, float a, float ref)
{
	switch (func)
	{
	case 0: return true;
	case 1: return a < ref;
	case 2: return a == ref;
	case 3: return a <= ref;
	case 4: return a > ref;
	case 5: return a != ref;
	case 6: return a >= ref;
	default: return false;
	}
}

float4 PSMain(PSIn i, bool front : SV_IsFrontFace) : SV_Target
{
	// A piece laid on the terrain (a river at the map's edge, its delta) ends where the map does.
	// (the map: the terrain's heights grid; around the globe it wraps, and across the poles where
	// the fog of war says so)
	if ((flags & 256) && groundGrid.y > 0)
	{
		const float2 size = (groundGrid.yz - 1) / groundGrid.x;
		const bool wrapY = fogGrid.x > 0 && (uint(fogGrid.w) & 2);
		if ((groundGrid.w <= 0 && (i.flat.x < 0 || i.flat.x > size.x)) || (!wrapY && (i.flat.y < 0 || i.flat.y > size.y)))
			discard;
	}
	float3 n = normalize(i.nrm);
	if (!front)
		n = -n;
	// (a unit: the units' own light)
	const bool unitLit = (flags & 16384) != 0;
	float ndl = saturate(dot(n, -((flags & 524288) ? mechLightDir : unitLit ? unitLightDir : lightDir)));

	float3 amb = matAmbient.rgb;
	float3 dif = matDiffuse.rgb;
	float3 emi = matEmissive.rgb;
	float alpha = matDiffuse.a;
	uint vcMode = (flags >> 2) & 3;
	if (vcMode == 1)
		emi = i.col.rgb;
	else if (vcMode == 2)
	{
		amb = i.col.rgb;
		dif = i.col.rgb;
		alpha *= i.col.a;
	}

	float3 lit = (flags & 16) ? emi + amb * (unitLit ? unitAmbientLight : ambientLight) + dif * (unitLit ? unitLightColor : lightColor) * ndl : emi;
	if ((flags & 32768) && (flags & 16))
		lit = i.lit;
	float4 c = float4(saturate(lit), alpha);
	if (flags & 2048)
	{
		// A leader as Civ4LeaderheadShader.fx lights one: the normal map's normals in the
		// surface's tangent frame (from the derivatives), a key light above left of the camera,
		// a fill from its right, a back light; specular by the intensity map (its red the
		// shininess), the sphere map reflected through the mask; the base map's colour lit.
		const float2 uv = uvXform(baseUv, i.uv);
		const float3 dp1 = ddx(i.world), dp2 = ddy(i.world);
		const float2 du1 = ddx(uv), du2 = ddy(uv);
		const float3 dp2perp = cross(dp2, n), dp1perp = cross(n, dp1);
		float3 t = dp2perp * du1.x + dp1perp * du2.x, b = dp2perp * du1.y + dp1perp * du2.y;
		const float inv = rsqrt(max(max(dot(t, t), dot(b, b)), 1e-20));
		float3 tn = leaderNormals.Sample(baseSampler, uv).xyz * 2 - 1;
		float3 N = normalize(t * inv * tn.x - b * inv * tn.y + n * tn.z);
		const float3 V = normalize(eyePos - i.world);
		const float3 up0 = abs(V.z) < 0.95 ? float3(0, 0, 1) : float3(0, 1, 0);
		const float3 right = normalize(cross(V, up0)), up = cross(right, V);
		const float3 L[3] = { normalize(V - right * 0.6 + up * 0.7), normalize(V + right * 0.9), normalize(-V + up * 0.8) };
		const float3 C[3] = { float3(0.95, 0.92, 0.86), float3(0.30, 0.32, 0.36), float3(0.45, 0.45, 0.5) };
		const float3 spec = leaderSpecular.Sample(baseSampler, uv).rgb;
		float3 diffuse = 0, specular = 0;
		[unroll] for (int k = 0; k < 3; ++k)
		{
			diffuse += saturate(dot(N, L[k])) * C[k];
			specular += pow(saturate(dot(N, normalize(L[k] + V))), max(spec.r * 90, 1)) * C[k] * 0.7;
		}
		const float2 sphere = float2(dot(N, right), -dot(N, up)) * 0.5 + 0.5;
		const float3 env = leaderEnv.Sample(baseSampler, sphere).rgb * leaderEnvMask.Sample(baseSampler, uv).rgb;
		float4 baseColor = (flags & 1) ? baseMap.Sample(baseSampler, uv) : float4(1, 1, 1, 1);
		if (flags & 32)
		{
			const float4 decal = decalMap.Sample(decalSampler, uvXform(decalUv, i.uv));
			baseColor.rgb = lerp(baseColor.rgb, decal.rgb, decal.a);
		}
		float4 o = float4(spec * saturate(specular) + env + (saturate(diffuse) + ambientLight * 0.8) * baseColor.rgb, baseColor.a * alpha);
		if ((flags & 2) && !passes(alphaFunc, round(o.a * 255.0), alphaRef))
			discard;
		if (flags & 1024)
			o.a = 1;
		return o;
	}
	if (flags & 512)
		c = i.col; // (a particle: its colour, unlit)
	float4 base = float4(1, 1, 1, 1);
	if (flags & 64)
		base = teamColor;
	else if (flags & 1)
		base = baseMap.Sample(baseSampler, uvXform(baseUv, i.uv));
	if (flags & 65536)
		base = float4(lerp(teamColor.rgb, base.rgb, base.a), 1); // (a mech unit: Civ4Mech.fx's team colour)
	if (flags & 131072)
		c.rgb = 1; // (its NonShader technique: unlit, Civ4Mech.fx)
	if (flags & 32)
	{
		float4 decal = decalMap.Sample(decalSampler, uvXform(decalUv, i.uv));
		// Flags keep the cloth's shading and cutout alpha; their decal is the composed
		// civilization colours. Other models use their usual decal-over-base blend.
		base.rgb = (flags & 4096) ? base.rgb * decal.rgb : lerp(base.rgb, decal.rgb, decal.a);
	}
	// A blended water's second picture is a second layer over the first, each as see-through as
	// its own alpha times the material's (and the vertex's). Seen in the original: the oasis's pond
	// shows through two layers, and the Civilopedia's sea has this colour over its background.
	if (flags & 16777216)
	{
		const float4 under = baseMap.Sample(baseSampler, uvXform(baseUv, i.uv)), over = decalMap.Sample(decalSampler, uvXform(decalUv, i.uv));
		const float u = under.a * c.a, o = over.a * c.a;
		const float both = 1 - (1 - u) * (1 - o);
		base = float4((under.rgb * u * (1 - o) + over.rgb * o) / max(both, 0.001), both);
		c.a = 1;
	}
	c *= base;
	if (flags & 67108864) // (a model's glow map, without a shader)
		c.rgb += leaderNormals.Sample(baseSampler, uvXform(baseUv, i.uv)).rgb;
	if (flags & 262144)
	{
		// A unit's gloss shader (TCiv4SkinningGloss, TCiv4MechShaderGloss): the environment map
		// where the eye's ray reflects to, (0.5 r.x + 0.5, -(0.5 r.z + 0.5)) wrapped, through the
		// gloss map, added to the lit colour.
		const float3 r = reflect(normalize(i.world - eyePos), normalize(i.nrm));
		c.rgb += leaderEnv.Sample(baseSampler, float2(0.5 * r.x + 0.5, frac(-(0.5 * r.z + 0.5)))).rgb * leaderEnvMask.Sample(baseSampler, uvXform(baseUv, i.uv)).rgb;
	}
	if (flags & 1048576)
	{
		// A node's environment map (NiTextureEffect), through the gloss map, added.
		// (the gloss map by its own coordinates: in the decal's rows where the mesh has no decal)
		float2 glossUv = uvXform(baseUv, i.uv);
		if (!(flags & 32))
			glossUv = uvXform(decalUv, i.uv);
		c.rgb += leaderEnv.Sample(baseSampler, i.env).rgb * leaderEnvMask.Sample(baseSampler, glossUv).rgb;
	}
	if (flags & 2097152) // (a particle's glow map: not coloured, faded with it by its alpha)
		c.rgb += leaderEnv.Sample(baseSampler, uvXform(baseUv, i.uv)).rgb;
	if ((flags & 2) && !passes(alphaFunc, round(c.a * 255.0), alphaRef))
		discard;
	c.rgb *= fogAt((flags & 33554432) ? fogPoint.xy : i.flat) * distanceFog(i.world);
	if (flags & 1024)
		c.a = 1; // (opaque in a picture: its texture's alpha is no coverage, or the page showed through the vine's trunk)
	if (flags & 8192)
		c = float4(c.rgb * c.a, c.a * c.a); // (blended by its alpha squared: colour times alpha cubed)
	return c;
}
)hlsl";

		constexpr char kOverlayHlsl[] = R"hlsl(
cbuffer Overlay : register(b1, UNIFORMS)
{
	float2 invSize;
	float coverage;
	float pad;
};
Texture2D picture : register(t0, space2);
SamplerState linearClamp : register(s0, space2);
struct In { float2 pos : TEXCOORD0; float2 uv : TEXCOORD1; float4 color : TEXCOORD2; };
struct Out { float4 pos : SV_Position; float2 uv : TEXCOORD0; float4 color : TEXCOORD1; };
Out VSOverlay(In v)
{
	Out o;
	o.pos = float4(v.pos.x * invSize.x * 2 - 1, 1 - v.pos.y * invSize.y * 2, 0, 1);
	o.uv = v.uv;
	o.color = v.color;
	return o;
}
float4 PSOverlay(Out p) : SV_Target
{
	const float4 t = picture.Sample(linearClamp, p.uv);
	return coverage > 0.5 ? p.color * t.r : p.color * t;
}
)hlsl";

		// The original's bloom (Beyond the Sword/Shaders/FX/Civ4Bloom.fx, its shader 2.0 techniques
		// TBloom_T1..T3): a high pass of the picture, blurred across then down (13 taps, a tap
		// every 2/256 of the picture), added back to it by its brightness times the channel mix.
		constexpr char kPostHlsl[] = R"hlsl(
cbuffer Bloom : register(b0, UNIFORMS)
{
	float4 factors;    // g_f3BloomFactors: .y the high pass's floor, .z its scale
	float4 channelMix; // g_f3BloomColorChannelMix
};
Texture2D picture : register(t0, space2);
SamplerState pictureSampler : register(s0, space2);
Texture2D blurred : register(t1, space2);
SamplerState blurredSampler : register(s1, space2);
struct Out { float4 pos : SV_Position; float2 uv : TEXCOORD0; };
Out VSPost(uint id : SV_VertexID)
{
	Out o;
	o.uv = float2((id << 1) & 2, id & 2);
	o.pos = float4(o.uv.x * 2 - 1, 1 - o.uv.y * 2, 0, 1);
	return o;
}
static const float kTexel = 2.0 / 256.0;
static const float kBlur[13] = { 0.017996989, 0.033159046, 0.054670025, 0.080656908, 0.106482669, 0.125794409, 0.13298076,
	0.125794409, 0.106482669, 0.080656908, 0.054670025, 0.033159046, 0.017996989 };
float4 PSHighPass(Out p) : SV_Target
{
	const float3 c = picture.Sample(pictureSampler, p.uv).rgb;
	return float4(saturate(c * (c - factors.yyy) * factors.z), 1);
}
float4 PSBlurH(Out p) : SV_Target
{
	float3 c = 0;
	for (int i = 0; i < 13; ++i)
		c += picture.Sample(pictureSampler, p.uv + float2((i - 6) * kTexel, 0)).rgb * kBlur[i];
	return float4(c, 1);
}
float4 PSBlurVRecombine(Out p) : SV_Target
{
	float3 c = 0;
	for (int i = 0; i < 13; ++i)
		c += blurred.Sample(blurredSampler, p.uv + float2(0, (i - 6) * kTexel)).rgb * kBlur[i];
	const float4 base = picture.Sample(pictureSampler, p.uv);
	const float luminosity = (c.r + c.g + c.b) / 3.0;
	return float4(base.rgb + luminosity * (c * channelMix.rgb), base.a);
}
)hlsl";

		struct FrameConstants
		{
			XMFLOAT4X4 viewProj;
			XMFLOAT3 lightDir;
			float pad0;
			XMFLOAT3 lightColor;
			float pad1;
			XMFLOAT3 ambientLight;
			float pad2;
			XMFLOAT3 eyePos;
			float fogDistance;
			XMFLOAT4 groundGrid;
			XMFLOAT4 fogGrid;
			XMFLOAT4 globe;
			XMFLOAT4 globeMap;
			XMFLOAT3 unitLightDir;
			float wasVisible;
			XMFLOAT3 unitLightColor;
			float pad5;
			XMFLOAT3 unitAmbientLight;
			float pad6;
			XMFLOAT3 mechLightDir;
			float pad7;
		};

		// The units' light, as the original lights them (Art/Terrain/Lights/UnitLight.nif, the
		// art define LIGHTING_UNITS): a directional light from the south, a little east and low
		// (its node at (21529, -50212, 15940), shining at the origin), diffuse (1, 1, 0.863) at
		// dimmer 0.8, and an ambient light (0.431, 0.431, 0.353). The scene's light comes from
		// the north-east: the side of a unit the camera sees (from the south) was in its shade.
		void writeUnitLight(FrameConstants& fc)
		{
			const Vec3 dir = normalize(Vec3{ -21529.342f, 50212.477f, -15940.541f });
			fc.unitLightDir = { dir.x, dir.y, dir.z };
			fc.unitLightColor = { 0.8f, 0.8f, 0.8f * 0.86275f };
			fc.unitAmbientLight = { 0.43137f, 0.43137f, 0.35294f };
			// The mech units' light (Art/Terrain/Lights/mechlight.nif, the art define
			// LIGHTING_MECHLIGHT; Civ4Mech.fx's shaders light by it, ComputeCiv4MechLighting):
			// from the south-east and high, the unit light's colours.
			const Vec3 mech = normalize(Vec3{ -0.545f, 0.516f, -0.661f });
			fc.mechLightDir = { mech.x, mech.y, mech.z };
			// (a mechanized unit's meshes without a shader take it too: seen in Wine, the ICBM's
			// west side has the ambient light alone and its south-east the most)
		}

		struct ObjectConstants
		{
			XMFLOAT4 diffuse;
			XMFLOAT4 ambient;
			XMFLOAT4 emissive;
			XMFLOAT4 teamColor;
			XMFLOAT4 world[3];
			XMFLOAT4 baseUv[2];
			XMFLOAT4 decalUv[2];
			uint32_t flags;
			uint32_t alphaFunc;
			float alphaRef;
			uint32_t treesCut;
			XMFLOAT4 fogPoint;
			XMFLOAT4 envAxes[2];
		};

		struct OverlayConstants
		{
			float invSize[2];
			float coverage, pad;
		};

		// The map transform is affine; recover its matrix from three points.
		void writeUvRows(const scene::UvTransform& t, XMFLOAT4* rows)
		{
			const Vec2 o = t.apply({ 0, 0 }), ex = t.apply({ 1, 0 }), ey = t.apply({ 0, 1 });
			rows[0] = { ex.x - o.x, ey.x - o.x, o.x, 0 };
			rows[1] = { ex.y - o.y, ey.y - o.y, o.y, 0 };
		}

		// Without an alpha property Gamebryo ignores material alpha unless it is animated.
		bool blended(const scene::Material& m) { return m.alphaBlend || (m.alphaAnimated && m.alpha < 0.999f); }

		// Is every texel's alpha 1? (BC1: no block in its three-colour mode uses the see-through
		// index; BC2: every 4-bit alpha 15; BC3: both end alphas 255 and no texel on the index for 0.)
		bool allOpaque(gfx::PixelFormat format, std::span<const uint8_t> d)
		{
			if (format == gfx::PixelFormat::BGRA8)
			{
				for (size_t i = 3; i < d.size(); i += 4)
					if (d[i] != 255)
						return false;
				return !d.empty();
			}
			const size_t block = format == gfx::PixelFormat::BC1 ? 8 : 16;
			for (size_t i = 0; i + block <= d.size(); i += block)
			{
				const uint8_t* b = d.data() + i;
				if (format == gfx::PixelFormat::BC1)
				{
					const uint16_t c0 = uint16_t(b[0] | (b[1] << 8)), c1 = uint16_t(b[2] | (b[3] << 8));
					if (c0 > c1)
						continue;
					for (int k = 4; k < 8; ++k)
						for (int s = 0; s < 8; s += 2)
							if (((b[k] >> s) & 3) == 3)
								return false;
				}
				else if (format == gfx::PixelFormat::BC2)
				{
					for (int k = 0; k < 8; ++k)
						if (b[k] != 0xFF)
							return false;
				}
				else
				{
					// (both ends 255: its six-alpha mode, where index 6 is alpha 0)
					if (b[0] != 255 || b[1] != 255)
						return false;
					uint64_t bits = 0;
					for (int k = 0; k < 6; ++k)
						bits |= uint64_t(b[2 + k]) << (8 * k);
					for (int k = 0; k < 16; ++k)
						if (((bits >> (3 * k)) & 7) == 6)
							return false;
				}
			}
			return !d.empty();
		}

		void writeRows(const Affine& a, XMFLOAT4* rows)
		{
			for (int r = 0; r < 3; ++r)
				rows[r] = { a.rotation.m[r][0] * a.scale, a.rotation.m[r][1] * a.scale, a.rotation.m[r][2] * a.scale,
					r == 0 ? a.translation.x : r == 1 ? a.translation.y : a.translation.z };
		}

		SDL_GPUBlendFactor toSdl(scene::Blend b)
		{
			using B = scene::Blend;
			switch (b)
			{
			case B::One: return SDL_GPU_BLENDFACTOR_ONE;
			case B::Zero: return SDL_GPU_BLENDFACTOR_ZERO;
			case B::SrcColor: return SDL_GPU_BLENDFACTOR_SRC_COLOR;
			case B::InvSrcColor: return SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_COLOR;
			case B::DestColor: return SDL_GPU_BLENDFACTOR_DST_COLOR;
			case B::InvDestColor: return SDL_GPU_BLENDFACTOR_ONE_MINUS_DST_COLOR;
			case B::SrcAlpha: return SDL_GPU_BLENDFACTOR_SRC_ALPHA;
			case B::InvSrcAlpha: return SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_ALPHA;
			case B::DestAlpha: return SDL_GPU_BLENDFACTOR_DST_ALPHA;
			case B::InvDestAlpha: return SDL_GPU_BLENDFACTOR_ONE_MINUS_DST_ALPHA;
			case B::SrcAlphaSat: return SDL_GPU_BLENDFACTOR_SRC_ALPHA_SATURATE;
			}
			return SDL_GPU_BLENDFACTOR_ONE;
		}

		SDL_GPUTextureFormat toSdl(TextureFormat f)
		{
			switch (f)
			{
			case TextureFormat::BGRA8: return SDL_GPU_TEXTUREFORMAT_B8G8R8A8_UNORM;
			case TextureFormat::BC1: return SDL_GPU_TEXTUREFORMAT_BC1_RGBA_UNORM;
			case TextureFormat::BC2: return SDL_GPU_TEXTUREFORMAT_BC2_RGBA_UNORM;
			case TextureFormat::BC3: return SDL_GPU_TEXTUREFORMAT_BC3_RGBA_UNORM;
			case TextureFormat::R8: return SDL_GPU_TEXTUREFORMAT_R8_UNORM;
			case TextureFormat::RG8: return SDL_GPU_TEXTUREFORMAT_R8G8_UNORM;
			case TextureFormat::R32Float: return SDL_GPU_TEXTUREFORMAT_R32_FLOAT;
			case TextureFormat::RGBA16: return SDL_GPU_TEXTUREFORMAT_R16G16B16A16_UNORM;
			}
			return SDL_GPU_TEXTUREFORMAT_INVALID;
		}

		TextureFormat toFormat(gfx::PixelFormat f)
		{
			switch (f)
			{
			case gfx::PixelFormat::BC1: return TextureFormat::BC1;
			case gfx::PixelFormat::BC2: return TextureFormat::BC2;
			case gfx::PixelFormat::BC3: return TextureFormat::BC3;
			case gfx::PixelFormat::BGRA8: return TextureFormat::BGRA8;
			}
			return TextureFormat::BGRA8;
		}

		[[noreturn]] void fail(const char* what) { throw std::runtime_error(std::format("{} failed: {}", what, SDL_GetError())); }
	}

	Vec3 Camera::eye() const
	{
		const float cp = std::cos(pitch);
		return target + Vec3{ cp * std::cos(yaw), cp * std::sin(yaw), std::sin(pitch) } * distance;
	}

	Vec3 Camera::up() const
	{
		const float sp = std::sin(pitch);
		return { -sp * std::cos(yaw), -sp * std::sin(yaw), std::cos(pitch) };
	}

	DirectX::XMMATRIX Camera::projection(float aspect, float nearZ, float farZ) const
	{
		using namespace DirectX;
		// (y + 2 * (centreUp - 0.5) * w: a shift on the screen that does not change with depth)
		return XMMatrixPerspectiveFovRH(fovY, this->aspect > 0 ? this->aspect : aspect, nearZ, farZ) * XMMatrixSet(1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 2 * (centreUp - 0.5f), 0, 1);
	}

	Renderer::Renderer(SDL_Window* window, uint32_t width, uint32_t height) : m_window(window), m_width(width), m_height(height)
	{
		static_assert(sizeof(FrameConstants) == sizeof(m_frame));
#ifndef NDEBUG
		const bool debug = true;
#else
		const bool debug = std::getenv("OC4_GPU_DEBUG") != nullptr;
#endif
		// (the GPU devices are the video subsystem's, with a window or without)
		if (!SDL_InitSubSystem(SDL_INIT_VIDEO))
			fail("SDL_InitSubSystem");
#ifdef OC4_SPIRV_SHADERS
		if (useVulkan())
			m_device = SDL_CreateGPUDevice(SDL_GPU_SHADERFORMAT_SPIRV, debug, "vulkan");
		else
#endif
#ifdef __APPLE__
		m_device = SDL_CreateGPUDevice(SDL_GPU_SHADERFORMAT_MSL, debug, nullptr);
#elif defined(__EMSCRIPTEN__)
		m_device = SDL_CreateGPUDevice(SDL_GPU_SHADERFORMAT_PRIVATE, debug, "webgpu"); // (WGSL text, src/render/webgpu)
#elif defined(_WIN32)
		m_device = SDL_CreateGPUDevice(SDL_GPU_SHADERFORMAT_DXBC, debug, nullptr);
#else
		m_device = nullptr; // (unreachable: useVulkan() is always true on Linux)
#endif
		if (!m_device)
			fail("SDL_CreateGPUDevice");
		if (const char* driver = SDL_GetGPUDeviceDriver(m_device); driver && std::string_view(driver) == "direct3d12")
			m_rowAlign = 256, m_samplerHeap = true;
#ifdef OC4_SPIRV_SHADERS
		std::printf("  GPU driver: %s\n", SDL_GetGPUDeviceDriver(m_device));
#endif
		if (m_window && !SDL_ClaimWindowForGPUDevice(m_device, m_window))
			fail("SDL_ClaimWindowForGPUDevice");
		// (Firefox has no such format, 162 on Windows: asking for one ended the program before its first picture)
		m_wideRgba16 = !SDL_GPUTextureSupportsFormat(m_device, toSdl(TextureFormat::RGBA16), SDL_GPU_TEXTURETYPE_2D, SDL_GPU_TEXTUREUSAGE_SAMPLER);
		if (!SDL_GPUTextureSupportsFormat(m_device, m_depthFormat, SDL_GPU_TEXTURETYPE_2D, SDL_GPU_TEXTUREUSAGE_DEPTH_STENCIL_TARGET))
			m_depthFormat = SDL_GPU_TEXTUREFORMAT_D32_FLOAT_S8_UINT;
		createTargets();
		createPipelines();
	}


	GpuFacts Renderer::gpuFacts() const
	{
		GpuFacts f;
#ifdef __EMSCRIPTEN__
		// (the page's, on its own thread; the text is the heap's, which every thread shares)
		char* text = reinterpret_cast<char*>(intptr_t(MAIN_THREAD_EM_ASM_INT({
			const g = Module['oc4Gpu'] || {};
			return stringToNewUTF8([g.vendor || '', g.architecture || '', g.description || '', g.fallback ? '1' : '0',
				String(Math.round(screen.width * (globalThis.devicePixelRatio || 1))), String(navigator.hardwareConcurrency || 0)].join('\n'));
		})));
		std::vector<std::string> parts;
		for (std::string_view rest = text ? text : ""; ; )
		{
			const size_t at = rest.find('\n');
			parts.emplace_back(rest.substr(0, at));
			if (at == std::string_view::npos)
				break;
			rest.remove_prefix(at + 1);
		}
		std::free(text);
		parts.resize(6);
		f.vendor = parts[0], f.architecture = parts[1], f.name = parts[2], f.fallback = parts[3] == "1";
		f.screenWidth = std::atoi(parts[4].c_str()), f.threads = std::atoi(parts[5].c_str());
#else
		if (const char* name = SDL_GetStringProperty(SDL_GetGPUDeviceProperties(m_device), SDL_PROP_GPU_DEVICE_NAME_STRING, nullptr))
			f.name = name;
		const SDL_DisplayID display = m_window ? SDL_GetDisplayForWindow(m_window) : SDL_GetPrimaryDisplay();
		if (const SDL_DisplayMode* mode = SDL_GetDesktopDisplayMode(display))
			f.screenWidth = int(std::lround(mode->w * (mode->pixel_density > 0 ? mode->pixel_density : 1.0f)));
		f.threads = SDL_GetNumLogicalCPUCores();
#endif
		return f;
	}

	Renderer::~Renderer()
	{
		if (m_cmd)
			submit(m_cmd);
		SDL_WaitForGPUIdle(m_device);
		for (SDL_GPUFence* fence : m_unshown)
			SDL_ReleaseGPUFence(m_device, fence);
		for (auto& [key, p] : m_pipelines)
			SDL_ReleaseGPUGraphicsPipeline(m_device, p);
		for (SDL_GPUGraphicsPipeline* p : m_postPipelines)
			if (p)
				SDL_ReleaseGPUGraphicsPipeline(m_device, p);
		for (SDL_GPUShader* s : { m_postVs, m_postPs[0], m_postPs[1], m_postPs[2] })
			if (s)
				SDL_ReleaseGPUShader(m_device, s);
		for (SDL_GPUShader* s : { m_vs, m_ps, m_overlayVs, m_overlayPs })
			SDL_ReleaseGPUShader(m_device, s);
		for (SDL_GPUSampler* s : m_samplers)
			SDL_ReleaseGPUSampler(m_device, s);
		for (SDL_GPUSampler* s : m_trilinearSamplers)
			SDL_ReleaseGPUSampler(m_device, s);
		SDL_ReleaseGPUSampler(m_device, m_linearClamp);
		if (m_stage)
			SDL_ReleaseGPUTransferBuffer(m_device, m_stage);
		m_meshVertices = m_meshIndices = {};
		m_textures.clear();
		m_white.reset();
		m_noHeights.reset();
		m_noPlots.reset();
		m_color.reset();
		m_depth.reset();
		m_msColor.reset();
		m_msDepth.reset();
		m_particleVb.reset();
		m_overlayVb.reset();
		if (m_window)
			SDL_ReleaseWindowFromGPUDevice(m_device, m_window);
		SDL_DestroyGPUDevice(m_device);
		SDL_QuitSubSystem(SDL_INIT_VIDEO);
	}

	void Renderer::createTargets()
	{
		SDL_GPUTextureCreateInfo ci{};
		ci.type = SDL_GPU_TEXTURETYPE_2D;
		ci.format = colorFormat();
		ci.usage = SDL_GPU_TEXTUREUSAGE_COLOR_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER;
		ci.width = m_width;
		ci.height = m_height;
		ci.layer_count_or_depth = 1;
		ci.num_levels = 1;
		SDL_GPUTexture* color = SDL_CreateGPUTexture(m_device, &ci);
		if (!color)
			fail("SDL_CreateGPUTexture(color)");
		m_color = std::make_shared<GpuImage>(m_device, color);
		m_color->width = m_width, m_color->height = m_height;
		ci.format = m_depthFormat;
		ci.usage = SDL_GPU_TEXTUREUSAGE_DEPTH_STENCIL_TARGET;
		SDL_GPUTexture* depth = SDL_CreateGPUTexture(m_device, &ci);
		if (!depth)
			fail("SDL_CreateGPUTexture(depth)");
		m_depth = std::make_shared<GpuImage>(m_device, depth);
		m_target = { m_color->texture, m_depth->texture, m_width, m_height };
		createSceneTargets();
		createSampleTargets();
	}

	void Renderer::createSceneTargets()
	{
		m_sceneColor.reset();
		m_sceneDepth.reset();
		m_sceneWidth = m_width, m_sceneHeight = m_height;
		if (m_sceneScale >= 1)
			return;
		const uint32_t w = std::max(1u, uint32_t(std::lround(float(m_width) * m_sceneScale))), h = std::max(1u, uint32_t(std::lround(float(m_height) * m_sceneScale)));
		SDL_GPUTextureCreateInfo ci{};
		ci.type = SDL_GPU_TEXTURETYPE_2D;
		ci.format = colorFormat();
		ci.usage = SDL_GPU_TEXTUREUSAGE_COLOR_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER;
		ci.width = w;
		ci.height = h;
		ci.layer_count_or_depth = 1;
		ci.num_levels = 1;
		SDL_GPUTexture* color = SDL_CreateGPUTexture(m_device, &ci);
		ci.format = m_depthFormat;
		ci.usage = SDL_GPU_TEXTUREUSAGE_DEPTH_STENCIL_TARGET;
		SDL_GPUTexture* depth = color ? SDL_CreateGPUTexture(m_device, &ci) : nullptr;
		if (!color || !depth)
		{
			if (color)
				SDL_ReleaseGPUTexture(m_device, color);
			m_sceneScale = 1; // (none: drawn at the window's size)
			return;
		}
		m_sceneColor = std::make_shared<GpuImage>(m_device, color);
		m_sceneColor->width = w, m_sceneColor->height = h;
		m_sceneDepth = std::make_shared<GpuImage>(m_device, depth);
		m_sceneWidth = w, m_sceneHeight = h;
	}

	Renderer::Target Renderer::mainTarget() const
	{
		if (m_inScene && m_sceneColor)
			return { m_sceneColor->texture, m_sceneDepth->texture, m_sceneWidth, m_sceneHeight };
		return { m_color->texture, m_depth->texture, m_width, m_height };
	}

	void Renderer::endScene()
	{
		if (!m_inScene)
			return;
		if (m_clearColor || m_clearDepth)
			pass();
		m_inScene = false;
		if (!m_sceneColor)
			return; // (drawn into the window's target already)
		endPass();
		SDL_GPUBlitInfo blit{};
		blit.source = { m_sceneColor->texture, 0, 0, 0, 0, m_sceneWidth, m_sceneHeight };
		blit.destination = { m_color->texture, 0, 0, 0, 0, m_width, m_height };
		blit.load_op = SDL_GPU_LOADOP_DONT_CARE;
		blit.filter = SDL_GPU_FILTER_LINEAR;
		SDL_BlitGPUTexture(commands(), &blit);
		m_target = { m_color->texture, m_depth->texture, m_width, m_height };
		m_clearColor = false;
		m_clearDepth = true;
	}

	SDL_GPUSampleCount Renderer::sampleCount(uint32_t samples)
	{
		return samples >= 8 ? SDL_GPU_SAMPLECOUNT_8 : samples >= 4 ? SDL_GPU_SAMPLECOUNT_4 : samples >= 2 ? SDL_GPU_SAMPLECOUNT_2 : SDL_GPU_SAMPLECOUNT_1;
	}

	void Renderer::createSampleTargets()
	{
		m_msColor.reset();
		m_msDepth.reset();
		// (as many samples as asked for that the device can do with both formats)
		while (m_samples > 1 && !(SDL_GPUTextureSupportsSampleCount(m_device, colorFormat(), sampleCount(m_samples)) &&
				   SDL_GPUTextureSupportsSampleCount(m_device, m_depthFormat, sampleCount(m_samples))))
			m_samples /= 2;
		if (m_samples <= 1)
		{
			m_samples = 1;
			return;
		}
		SDL_GPUTextureCreateInfo ci{};
		ci.type = SDL_GPU_TEXTURETYPE_2D;
		ci.format = colorFormat();
		ci.usage = SDL_GPU_TEXTUREUSAGE_COLOR_TARGET;
		ci.width = m_sceneColor ? m_sceneWidth : m_width; // (render scale: the map's target's size)
		ci.height = m_sceneColor ? m_sceneHeight : m_height;
		ci.layer_count_or_depth = 1;
		ci.num_levels = 1;
		ci.sample_count = sampleCount(m_samples);
		SDL_GPUTexture* color = SDL_CreateGPUTexture(m_device, &ci);
		ci.format = m_depthFormat;
		ci.usage = SDL_GPU_TEXTUREUSAGE_DEPTH_STENCIL_TARGET;
		SDL_GPUTexture* depth = color ? SDL_CreateGPUTexture(m_device, &ci) : nullptr;
		if (!color || !depth)
		{
			if (color)
				SDL_ReleaseGPUTexture(m_device, color);
			m_samples = 1; // (none: drawn without)
			return;
		}
		m_msColor = std::make_shared<GpuImage>(m_device, color);
		m_msColor->width = ci.width, m_msColor->height = ci.height;
		m_msDepth = std::make_shared<GpuImage>(m_device, depth);
	}

	void Renderer::resize(uint32_t width, uint32_t height)
	{
		if (width == 0 || height == 0 || (width == m_width && height == m_height))
			return;
		endPass();
		const bool main = m_target.color == m_color->texture || m_target.color == sceneColor();
		m_width = width;
		m_height = height;
		createTargets();
		if (!main)
			m_target = {};
		else
			m_target = mainTarget();
	}

	SDL_GPUShader* Renderer::compile(std::string_view source, const char* name, const char* entry, SDL_GPUShaderStage stage, uint32_t samplers,
		uint32_t storageBuffers, uint32_t uniformBuffers) const
	{
#ifdef OC4_SPIRV_SHADERS
		if (useVulkan())
		{
			(void)source;
			const SpirvShader* spirv = nullptr;
			for (const SpirvShader& candidate : kSpirvShaders)
				if (std::strcmp(candidate.file, name) == 0 && std::strcmp(candidate.entry, entry) == 0)
					spirv = &candidate;
			if (!spirv)
				throw std::runtime_error(std::format("{} {}: no SPIR-V translation (run tools/shaders/gen_spirv.py)", name, entry));
			SDL_GPUShaderCreateInfo ci{};
			ci.code = reinterpret_cast<const Uint8*>(spirv->code);
			ci.code_size = spirv->size;
			ci.entrypoint = entry;
			ci.format = SDL_GPU_SHADERFORMAT_SPIRV;
			ci.stage = stage;
			ci.num_samplers = samplers;
			ci.num_storage_buffers = storageBuffers;
			ci.num_uniform_buffers = uniformBuffers;
			SDL_GPUShader* shader = SDL_CreateGPUShader(m_device, &ci);
			if (!shader)
				throw std::runtime_error(std::format("{} {}: {}", name, entry, SDL_GetError()));
			return shader;
		}
#endif
#if defined(__APPLE__) || defined(__EMSCRIPTEN__)
		(void)source;
		const TranslatedShader* translated = nullptr;
		for (const TranslatedShader& candidate : kTranslatedShaders)
			if (std::strcmp(candidate.file, name) == 0 && std::strcmp(candidate.entry, entry) == 0)
				translated = &candidate;
		if (!translated)
			throw std::runtime_error(std::format("{} {}: no translation (run tools/shaders/gen_msl.py or gen_wgsl.py)", name, entry));
		SDL_GPUShaderCreateInfo ci{};
		ci.code = reinterpret_cast<const Uint8*>(translated->source);
		ci.code_size = std::strlen(translated->source);
		ci.entrypoint = entry;
#ifdef __APPLE__
		ci.format = SDL_GPU_SHADERFORMAT_MSL;
#else
		ci.format = SDL_GPU_SHADERFORMAT_PRIVATE;
#endif
#elif !defined(_WIN32)
		(void)source;
		SDL_GPUShaderCreateInfo ci{}; // (unreachable: useVulkan() is always true on Linux)
		throw std::runtime_error(std::format("{} {}: Linux draws through Vulkan only", name, entry));
#else
		const bool vertex = stage == SDL_GPU_SHADERSTAGE_VERTEX;
		const D3D_SHADER_MACRO defines[] = { { "UNIFORMS", vertex ? "space1" : "space3" }, { nullptr, nullptr } };
		ComPtr<ID3DBlob> blob, errors;
		if (FAILED(D3DCompile(source.data(), source.size(), name, defines, nullptr, entry, vertex ? "vs_5_1" : "ps_5_1", D3DCOMPILE_OPTIMIZATION_LEVEL3, 0,
				&blob, &errors)))
			throw std::runtime_error(std::format("{} {}: {}", name, entry, errors ? static_cast<const char*>(errors->GetBufferPointer()) : "compile failed"));
		SDL_GPUShaderCreateInfo ci{};
		ci.code = static_cast<const Uint8*>(blob->GetBufferPointer());
		ci.code_size = blob->GetBufferSize();
		ci.entrypoint = entry;
		ci.format = SDL_GPU_SHADERFORMAT_DXBC;
#endif
		ci.stage = stage;
		ci.num_samplers = samplers;
		ci.num_storage_buffers = storageBuffers;
		ci.num_uniform_buffers = uniformBuffers;
		SDL_GPUShader* shader = SDL_CreateGPUShader(m_device, &ci);
		if (!shader)
			throw std::runtime_error(std::format("{} {}: {}", name, entry, SDL_GetError()));
		return shader;
	}

	void Renderer::createPipelines()
	{
		const std::string source = std::string(kFrameConstantsHlsl) + kShaderBody;
		m_vs = compile(source, "model.hlsl", "VSMain", SDL_GPU_SHADERSTAGE_VERTEX, 1, 0, 4);
		m_ps = compile(source, "model.hlsl", "PSMain", SDL_GPU_SHADERSTAGE_FRAGMENT, 7, 0, 2);
		m_overlayVs = compile(kOverlayHlsl, "overlay.hlsl", "VSOverlay", SDL_GPU_SHADERSTAGE_VERTEX, 0, 0, 2);
		m_overlayPs = compile(kOverlayHlsl, "overlay.hlsl", "PSOverlay", SDL_GPU_SHADERSTAGE_FRAGMENT, 1, 0, 2);
		m_postVs = compile(kPostHlsl, "post.hlsl", "VSPost", SDL_GPU_SHADERSTAGE_VERTEX, 0, 0, 0);
		m_postPs[0] = compile(kPostHlsl, "post.hlsl", "PSHighPass", SDL_GPU_SHADERSTAGE_FRAGMENT, 2, 0, 1);
		m_postPs[1] = compile(kPostHlsl, "post.hlsl", "PSBlurH", SDL_GPU_SHADERSTAGE_FRAGMENT, 2, 0, 1);
		m_postPs[2] = compile(kPostHlsl, "post.hlsl", "PSBlurVRecombine", SDL_GPU_SHADERSTAGE_FRAGMENT, 2, 0, 1);

		makeSamplers();
		SDL_GPUSamplerCreateInfo gd{};
		gd.min_filter = gd.mag_filter = SDL_GPU_FILTER_LINEAR;
		gd.mipmap_mode = SDL_GPU_SAMPLERMIPMAPMODE_LINEAR;
		gd.address_mode_u = gd.address_mode_v = gd.address_mode_w = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE;
		gd.max_lod = 1000;
		if (!(m_linearClamp = SDL_CreateGPUSampler(m_device, &gd)))
			fail("SDL_CreateGPUSampler(linear)");

		const uint8_t white[4]{ 255, 255, 255, 255 };
		m_white = createImage(1, 1, false, white);
		const float zero = 0;
		const std::span<const uint8_t> heights(reinterpret_cast<const uint8_t*>(&zero), 4);
		m_noHeights = createTexture(1, 1, 1, 1, TextureFormat::R32Float, std::span(&heights, 1));
		const uint16_t seen[4]{ 0, 0, 0xFFFF, 0 };
		const std::span<const uint8_t> plots(reinterpret_cast<const uint8_t*>(seen), 8);
		m_noPlots = createTexture(1, 1, 1, 1, TextureFormat::RGBA16, std::span(&plots, 1));
	}

	SDL_GPUGraphicsPipeline* Renderer::pipeline(const PipelineKey& asked)
	{
		PipelineKey key = asked;
		key.samples = passSamples(); // (as many samples as the pass it is drawn in)
		if (const auto it = m_pipelines.find(key); it != m_pipelines.end())
			return it->second;
		const bool overlay = key.kind == 1;
		SDL_GPUGraphicsPipelineCreateInfo ci{};
		ci.vertex_shader = overlay ? m_overlayVs : m_vs;
		ci.fragment_shader = overlay ? m_overlayPs : m_ps;
		SDL_GPUVertexBufferDescription vb{};
		vb.slot = 0;
		vb.pitch = overlay ? sizeof(OverlayVertex) : sizeof(scene::Vertex);
		vb.input_rate = SDL_GPU_VERTEXINPUTRATE_VERTEX;
		std::vector<SDL_GPUVertexAttribute> attributes;
		if (overlay)
			attributes = { { 0, 0, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT2, offsetof(OverlayVertex, x) },
				{ 1, 0, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT2, offsetof(OverlayVertex, u) },
				{ 2, 0, SDL_GPU_VERTEXELEMENTFORMAT_UBYTE4_NORM, offsetof(OverlayVertex, color) } };
		else
			attributes = { { 0, 0, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT3, offsetof(scene::Vertex, position) },
				{ 1, 0, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT3, offsetof(scene::Vertex, normal) },
				{ 2, 0, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT2, offsetof(scene::Vertex, uv) },
				{ 3, 0, SDL_GPU_VERTEXELEMENTFORMAT_UBYTE4_NORM, offsetof(scene::Vertex, color) },
				{ 4, 0, SDL_GPU_VERTEXELEMENTFORMAT_UBYTE4, offsetof(scene::Vertex, bones) },
				{ 5, 0, SDL_GPU_VERTEXELEMENTFORMAT_UBYTE4_NORM, offsetof(scene::Vertex, weights) } };
		ci.vertex_input_state.vertex_buffer_descriptions = &vb;
		ci.vertex_input_state.num_vertex_buffers = 1;
		ci.vertex_input_state.vertex_attributes = attributes.data();
		ci.vertex_input_state.num_vertex_attributes = uint32_t(attributes.size());
		ci.primitive_type = SDL_GPU_PRIMITIVETYPE_TRIANGLELIST;
		ci.rasterizer_state.fill_mode = SDL_GPU_FILLMODE_FILL;
		ci.rasterizer_state.cull_mode = key.cull == int(scene::Cull::None) ? SDL_GPU_CULLMODE_NONE
			: key.cull == int(scene::Cull::Front)                          ? SDL_GPU_CULLMODE_FRONT
																		   : SDL_GPU_CULLMODE_BACK;
		ci.rasterizer_state.front_face = SDL_GPU_FRONTFACE_COUNTER_CLOCKWISE; // Gamebryo: right-handed, CCW front faces
		ci.rasterizer_state.enable_depth_clip = true;
		ci.depth_stencil_state.enable_depth_test = key.zTest;
		ci.depth_stencil_state.enable_depth_write = key.zWrite;
		ci.depth_stencil_state.compare_op = key.zAlways ? SDL_GPU_COMPAREOP_ALWAYS : SDL_GPU_COMPAREOP_LESS_OR_EQUAL;
		SDL_GPUColorTargetDescription target{};
		target.format = colorFormat();
		auto& b = target.blend_state;
		b.enable_blend = key.blend;
		b.src_color_blendfactor = SDL_GPUBlendFactor(key.src);
		b.dst_color_blendfactor = SDL_GPUBlendFactor(key.dst);
		b.color_blend_op = b.alpha_blend_op = SDL_GPU_BLENDOP_ADD;
		b.src_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ONE;
		b.dst_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_ALPHA;
		ci.target_info.color_target_descriptions = &target;
		ci.target_info.num_color_targets = 1;
		ci.target_info.depth_stencil_format = m_depthFormat;
		ci.target_info.has_depth_stencil_target = true;
		ci.multisample_state.sample_count = sampleCount(key.samples);
		SDL_GPUGraphicsPipeline* p = SDL_CreateGPUGraphicsPipeline(m_device, &ci);
		if (!p)
			fail("SDL_CreateGPUGraphicsPipeline");
		return m_pipelines[key] = p;
	}

	SDL_GPUGraphicsPipeline* Renderer::modelPipeline(const scene::Material& m, bool particles)
	{
		// Animated alpha on an opaque material fades it with standard blending. Blended geometry
		// writes no depth (no per-triangle sorting yet), but for what its alpha test cuts out (a
		// figure's edges smoothed: the rest of it hides what is behind it).
		PipelineKey key;
		key.blend = blended(m);
		key.src = int(toSdl(m.alphaBlend ? m.srcBlend : scene::Blend::SrcAlpha));
		key.dst = int(toSdl(m.alphaBlend ? m.dstBlend : scene::Blend::InvSrcAlpha));
		key.zTest = m.zTest;
		key.zWrite = !particles && m.zWrite && (!blended(m) || m.alphaTest || m.blendWritesDepth);
		if (!m.zTest && m.zWriteUntested && key.zWrite)
			key.zTest = key.zAlways = true;
		key.cull = particles ? int(scene::Cull::None) : int(m.cull);
		return pipeline(key);
	}

	SDL_GPUCommandBuffer* Renderer::commands()
	{
		if (m_cmd)
			return m_cmd;
		if (!(m_cmd = SDL_AcquireGPUCommandBuffer(m_device)))
			fail("SDL_AcquireGPUCommandBuffer");
		m_samplersUsed = 0;
		return m_cmd;
	}

	void Renderer::submit(SDL_GPUCommandBuffer* cmd)
	{
		if (!SDL_SubmitGPUCommandBuffer(cmd))
			refused();
	}

	// What was sent to the card with a refused frame is lost (pictures, letters), so the log says it: the first few.
	void Renderer::refused()
	{
		if (++m_refused <= 5)
			std::fprintf(stderr, "the graphics card's driver refused a frame: %s\n", SDL_GetError());
	}

	bool Renderer::reserveSamplers(uint32_t count)
	{
		constexpr uint32_t kSamplerHeap = 2048; // (SDL's D3D12 SAMPLER_GPU_DESCRIPTOR_COUNT)
		// (only that backend has the heap: elsewhere a new command buffer and pass every 256 models was work for
		// nothing, in the browser a twentieth of the main thread's time for a picture: docs/performance-plan.md)
		if (!m_samplerHeap || m_samplersUsed + count < kSamplerHeap)
		{
			m_samplersUsed += count;
			return false;
		}
		const bool open = m_pass != nullptr;
		endPass();
		if (m_cmd)
			submit(m_cmd);
		m_cmd = nullptr;
		commands();
		m_samplersUsed = count;
		if (open)
			pass();
		return true;
	}

	void Renderer::endPass()
	{
		if (!m_pass)
			return;
		SDL_EndGPURenderPass(m_pass);
		m_pass = nullptr;
		m_bound = nullptr;
	}

	SDL_GPURenderPass* Renderer::pass()
	{
		if (m_pass)
			return m_pass;
		if (!m_target.color)
			m_target = { m_color->texture, m_depth->texture, m_width, m_height };
		SDL_GPUColorTargetInfo color{};
		color.texture = m_target.color;
		color.load_op = m_clearColor ? SDL_GPU_LOADOP_CLEAR : SDL_GPU_LOADOP_LOAD;
		color.clear_color = { m_clear[0], m_clear[1], m_clear[2], m_clear[3] };
		color.store_op = SDL_GPU_STOREOP_STORE;
		SDL_GPUDepthStencilTargetInfo depth{};
		depth.texture = m_target.depth;
		if (passSamples() > 1)
		{
			// (anti-aliasing: drawn into the samples, kept for the next pass, resolved into the target)
			color.texture = m_msColor->texture;
			color.resolve_texture = m_target.color;
			color.store_op = SDL_GPU_STOREOP_RESOLVE_AND_STORE;
			depth.texture = m_msDepth->texture;
		}
		depth.load_op = depth.stencil_load_op = m_clearDepth ? SDL_GPU_LOADOP_CLEAR : SDL_GPU_LOADOP_LOAD;
		depth.store_op = depth.stencil_store_op = SDL_GPU_STOREOP_STORE;
		depth.clear_depth = 1;
		m_pass = SDL_BeginGPURenderPass(commands(), &color, 1, &depth);
		if (!m_pass)
			fail("SDL_BeginGPURenderPass");
		m_clearColor = m_clearDepth = false;
		const SDL_GPUViewport vp{ 0, 0, float(m_target.width), float(m_target.height), 0, 1 };
		SDL_SetGPUViewport(m_pass, &vp);
		pushFrameConstants();
		return m_pass;
	}

	void Renderer::pushFrameConstants()
	{
		SDL_PushGPUVertexUniformData(commands(), 0, m_frame, sizeof(m_frame));
		SDL_PushGPUFragmentUniformData(commands(), 0, m_frame, sizeof(m_frame));
		SDL_PushGPUVertexUniformData(commands(), 3, m_fixedLights, sizeof(m_fixedLights));
	}

	void Renderer::setFixedLights(std::span<const PointLight> lights, Vec3 ambient)
	{
		std::fill(std::begin(m_fixedLights), std::end(m_fixedLights), 0.0f);
		for (size_t k = 0; k < lights.size() && k < 8; ++k)
		{
			const PointLight& l = lights[k];
			float* pos = m_fixedLights + k * 4;
			float* color = m_fixedLights + 32 + k * 4;
			pos[0] = l.position.x, pos[1] = l.position.y, pos[2] = l.position.z, pos[3] = 1;
			color[0] = l.color.x, color[1] = l.color.y, color[2] = l.color.z;
		}
		m_fixedLights[64] = ambient.x, m_fixedLights[65] = ambient.y, m_fixedLights[66] = ambient.z;
		m_fixedLit = true;
		if (m_cmd)
			SDL_PushGPUVertexUniformData(m_cmd, 3, m_fixedLights, sizeof(m_fixedLights));
	}

	void Renderer::clearFixedLights()
	{
		m_fixedLit = false;
	}

	// Room for data on its way to the graphics card, in an area of 16 MB shared by many uploads: on Windows (D3D12)
	// making an area takes up to a millisecond, and a map needs thousands. Never written twice: a new one when it is full.
	SDL_GPUTransferBufferLocation Renderer::stage(uint32_t bytes, const std::function<void(uint8_t*)>& write)
	{
		constexpr uint32_t kArea = 16u << 20, kAlign = 512; // (D3D12 wants a texture's data at multiples of 512)
		if (bytes > kArea - m_stageUsed || !m_stage)
		{
			if (m_stage)
				SDL_ReleaseGPUTransferBuffer(m_device, m_stage); // (SDL keeps it until the card has read it)
			const SDL_GPUTransferBufferCreateInfo ti{ SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD, std::max(bytes, kArea) };
			if (!(m_stage = SDL_CreateGPUTransferBuffer(m_device, &ti)))
				fail("SDL_CreateGPUTransferBuffer");
			m_stageUsed = 0;
		}
		auto* mapped = static_cast<uint8_t*>(SDL_MapGPUTransferBuffer(m_device, m_stage, false));
		if (!mapped)
			fail("SDL_MapGPUTransferBuffer");
		write(mapped + m_stageUsed);
		SDL_UnmapGPUTransferBuffer(m_device, m_stage);
		const SDL_GPUTransferBufferLocation at{ m_stage, m_stageUsed };
		m_stageUsed = std::min(m_stageUsed + (bytes + kAlign - 1) / kAlign * kAlign, kArea);
		return at;
	}

	// How a picture's rows lie in stage()'s area. D3D12 wants each to begin at a multiple of 256 bytes, or SDL makes an
	// area of its own for every picture; SDL's Metal takes them without gaps only.
	Renderer::Rows Renderer::rowsOf(SDL_GPUTextureFormat format, uint32_t width, uint32_t height) const
	{
		const uint32_t block = SDL_GPUTextureFormatTexelBlockSize(format);
		const uint32_t side = SDL_CalculateGPUTextureFormatSize(format, 4, 1, 1) == block ? 4 : 1; // (compressed: blocks of 4 x 4)
		Rows r;
		r.side = side;
		r.count = (height + side - 1) / side;
		r.bytes = (width + side - 1) / side * block;
		r.pitch = (r.bytes + m_rowAlign - 1) / m_rowAlign * m_rowAlign;
		r.pixels = m_rowAlign > 1 ? r.pitch / block * side : 0; // (0: as wide as the picture)
		return r;
	}

	void Renderer::upload(SDL_GPUTexture* texture, uint32_t layer, uint32_t mip, uint32_t x, uint32_t y, uint32_t w, uint32_t h,
		SDL_GPUTextureFormat format, const void* data)
	{
		const Rows rows = rowsOf(format, w, h);
		const SDL_GPUTransferBufferLocation at = stage(rows.pitch * rows.count, [&](uint8_t* to) {
			for (uint32_t r = 0; r < rows.count; ++r)
				std::memcpy(to + size_t(r) * rows.pitch, static_cast<const uint8_t*>(data) + size_t(r) * rows.bytes, rows.bytes);
		});
		endPass();
		SDL_GPUCopyPass* copy = SDL_BeginGPUCopyPass(commands());
		const SDL_GPUTextureTransferInfo src{ at.transfer_buffer, at.offset, rows.pixels, 0 };
		// (D3D12 wants whole blocks of a compressed picture, of its 2 x 2 and 1 x 1 sizes too, or it refuses the
		// frame with all that was sent in it: a black map and letters missing, on Windows 10. SDL sees to it
		// itself from 3.4.24, libsdl-org/SDL#15348; Vulkan and Metal want the picture's own size.)
		const uint32_t side = m_rowAlign > 1 ? rows.side : 1;
		const SDL_GPUTextureRegion dst{ texture, mip, layer, x, y, 0, (w + side - 1) / side * side, (h + side - 1) / side * side, 1 };
		SDL_UploadToGPUTexture(copy, &src, &dst, false);
		SDL_EndGPUCopyPass(copy);
	}

	void Renderer::upload(SDL_GPUBuffer* buffer, uint32_t offset, const void* data, uint32_t bytes)
	{
		const SDL_GPUTransferBufferLocation src = stage(bytes, [&](uint8_t* to) { std::memcpy(to, data, bytes); });
		endPass();
		SDL_GPUCopyPass* copy = SDL_BeginGPUCopyPass(commands());
		const SDL_GPUBufferRegion dst{ buffer, offset, bytes };
		// (written whole when at 0: the draws before it keep what they had)
		SDL_UploadToGPUBuffer(copy, &src, &dst, offset == 0);
		SDL_EndGPUCopyPass(copy);
	}

	// Room for a mesh's vertices or indices in a buffer it shares with others (as the areas above, and for the same reason).
	Renderer::Share Renderer::share(SDL_GPUBufferUsageFlags usage, const void* data, uint32_t bytes)
	{
		constexpr uint32_t kShared = 4u << 20;
		Share& open = usage == SDL_GPU_BUFFERUSAGE_VERTEX ? m_meshVertices : m_meshIndices;
		if (!open.buffer || bytes > open.buffer->size - open.at)
			open = { createBuffer(usage, nullptr, std::max(bytes, kShared)), 0 };
		const Share mine = open;
		if (bytes)
			upload(mine.buffer->buffer, mine.at, data, bytes);
		open.at = std::min(open.at + (bytes + 15) / 16 * 16, open.buffer->size);
		return mine;
	}

	std::shared_ptr<GpuImage> Renderer::createMipmapped(uint32_t width, uint32_t height, std::span<const uint8_t> bgra)
	{
		if (width == 0 || height == 0 || bgra.size() < size_t(width) * height * 4)
			return nullptr;
		std::vector<std::vector<uint8_t>> levels{ std::vector<uint8_t>(bgra.begin(), bgra.begin() + ptrdiff_t(width) * height * 4) };
		for (uint32_t w = width, h = height; w > 1 || h > 1;)
		{
			const uint32_t nw = std::max(w / 2, 1u), nh = std::max(h / 2, 1u);
			const std::vector<uint8_t>& above = levels.back();
			std::vector<uint8_t> next(size_t(nw) * nh * 4);
			for (uint32_t y = 0; y < nh; ++y)
				for (uint32_t x = 0; x < nw; ++x)
					for (uint32_t c = 0; c < 4; ++c)
					{
						const uint32_t x0 = std::min(x * 2, w - 1), x1 = std::min(x * 2 + 1, w - 1), y0 = std::min(y * 2, h - 1), y1 = std::min(y * 2 + 1, h - 1);
						const auto at = [&](uint32_t px, uint32_t py) { return unsigned(above[(size_t(py) * w + px) * 4 + c]); };
						next[(size_t(y) * nw + x) * 4 + c] = uint8_t((at(x0, y0) + at(x1, y0) + at(x0, y1) + at(x1, y1) + 2) / 4);
					}
			levels.push_back(std::move(next));
			w = nw, h = nh;
		}
		std::vector<std::span<const uint8_t>> spans;
		for (const auto& l : levels)
			spans.emplace_back(l);
		return createTexture(width, height, 1, uint32_t(levels.size()), TextureFormat::BGRA8, spans);
	}

	std::shared_ptr<GpuImage> Renderer::createTexture(uint32_t width, uint32_t height, uint32_t layers, uint32_t mips, TextureFormat format,
		std::span<const std::span<const uint8_t>> subresources, bool array)
	{
		SDL_GPUTextureCreateInfo ci{};
		ci.type = array || layers > 1 ? SDL_GPU_TEXTURETYPE_2D_ARRAY : SDL_GPU_TEXTURETYPE_2D;
		ci.format = toSdl(format);
		ci.usage = SDL_GPU_TEXTUREUSAGE_SAMPLER;
		ci.width = width;
		ci.height = height;
		ci.layer_count_or_depth = layers;
		ci.num_levels = mips;
		const bool wide = format == TextureFormat::RGBA16 && m_wideRgba16;
		if (wide)
			ci.format = SDL_GPU_TEXTUREFORMAT_R32G32B32A32_FLOAT;
		SDL_GPUTexture* texture = SDL_CreateGPUTexture(m_device, &ci);
		if (!texture)
			return nullptr;
		auto image = std::make_shared<GpuImage>(m_device, texture);
		image->width = width, image->height = height, image->layers = layers, image->mips = mips, image->format = format;
		for (uint32_t mip = 0; mip < mips; ++mip)
		{
			const Rows rows = rowsOf(toSdl(format), std::max(width >> mip, 1u), std::max(height >> mip, 1u));
			image->bytes += uint64_t(rows.bytes) * rows.count * layers;
		}
		GpuImage::s_bytes += image->bytes;
		if (subresources.empty())
			return image;
		const size_t count = std::min(subresources.size(), size_t(layers) * mips);
		for (size_t i = 0; i < count; ++i)
		{
			const uint32_t mip = uint32_t(i % mips);
			const uint32_t w = std::max(width >> mip, 1u), h = std::max(height >> mip, 1u);
			if (const Rows rows = rowsOf(toSdl(format), w, h); subresources[i].size() >= size_t(rows.bytes) * rows.count)
				updateTexture(*image, uint32_t(i / mips), mip, 0, 0, w, h, subresources[i].data());
		}
		return image;
	}

	void Renderer::updateTexture(GpuImage& image, uint32_t layer, uint32_t mip, uint32_t x, uint32_t y, uint32_t width, uint32_t height, const void* pixels)
	{
		if (width == 0 || height == 0)
			return;
		if (image.format == TextureFormat::RGBA16 && m_wideRgba16)
		{
			// (the shaders read the same numbers: v / 65535 comes back as v in a float)
			const uint16_t* const from = static_cast<const uint16_t*>(pixels);
			std::vector<float> wide(size_t(width) * height * 4);
			std::transform(from, from + wide.size(), wide.begin(), [](uint16_t v) { return float(v) / 65535.0f; });
			upload(image.texture, layer, mip, x, y, width, height, SDL_GPU_TEXTUREFORMAT_R32G32B32A32_FLOAT, wide.data());
			return;
		}
		upload(image.texture, layer, mip, x, y, width, height, toSdl(image.format), pixels);
	}

	std::shared_ptr<GpuBuffer> Renderer::createBuffer(SDL_GPUBufferUsageFlags usage, const void* data, uint32_t size)
	{
		const SDL_GPUBufferCreateInfo ci{ usage, std::max(size, 4u), 0 };
		SDL_GPUBuffer* buffer = SDL_CreateGPUBuffer(m_device, &ci);
		if (!buffer)
			fail("SDL_CreateGPUBuffer");
		auto b = std::make_shared<GpuBuffer>(m_device, buffer, ci.size);
		if (data && size)
			upload(buffer, 0, data, size);
		return b;
	}

	std::shared_ptr<GpuImage> Renderer::createImage(uint32_t width, uint32_t height, bool coverage, const uint8_t* pixels)
	{
		const std::span<const uint8_t> data(pixels, pixels ? size_t(width) * height * (coverage ? 1 : 4) : 0);
		auto image = createTexture(width, height, 1, 1, coverage ? TextureFormat::R8 : TextureFormat::BGRA8,
			pixels ? std::span(&data, 1) : std::span<const std::span<const uint8_t>>{});
		if (image)
			image->coverage = coverage;
		return image;
	}

	// A model's texture from its file; none when it cannot be read.
	std::shared_ptr<GpuImage> Renderer::loadImage(const AssetResolver& assets, const AssetLocation& loc)
	{
		std::shared_ptr<GpuImage> image;
		try
		{
			const gfx::Image img = gfx::loadTexture(assets.read(loc));
			// (block-compressed top levels must be multiples of 4)
			const bool bc = img.format != gfx::PixelFormat::BGRA8;
			if (!bc || (img.width % 4 == 0 && img.height % 4 == 0))
			{
				std::vector<std::span<const uint8_t>> levels;
				for (size_t i = 0; i < img.mips.size(); ++i)
				{
					const auto d = img.mipData(i);
					levels.emplace_back(reinterpret_cast<const uint8_t*>(d.data()), d.size());
				}
				const uint32_t drop = (m_halfTextures & textureGroup(loc.key)) ? 1 : 0;
				image = createSmallerTexture(drop, img.width, img.height, 1, uint32_t(img.mips.size()), toFormat(img.format), levels);
				if (image && !levels.empty())
					image->opaque = allOpaque(img.format, levels[0]);
			}
		}
		catch (const std::exception&)
		{
		}
		return image;
	}

	Renderer::TextureGroup Renderer::textureGroup(std::string_view key)
	{
		// (where the game keeps its art: CIV4ArtDefines_*.xml's paths)
		if (key.starts_with("art/leaderheads/"))
			return kLeaderTextures;
		if (key.starts_with("art/terrain/") && !key.starts_with("art/terrain/features/"))
			return kTerrainTextures;
		return kUnitTextures;
	}

	std::vector<std::string> Renderer::textureKeys(uint32_t groups) const
	{
		std::vector<std::string> keys;
		for (const auto& [key, image] : m_textures)
			if (image && (groups & textureGroup(key)))
				keys.push_back(key);
		return keys;
	}

	std::shared_ptr<GpuImage> Renderer::createSmallerTexture(uint32_t drop, uint32_t width, uint32_t height, uint32_t layers, uint32_t mips,
		TextureFormat format, std::span<const std::span<const uint8_t>> subresources, bool array)
	{
		const bool bc = format == TextureFormat::BC1 || format == TextureFormat::BC2 || format == TextureFormat::BC3;
		uint32_t n = 0;
		while (n < drop && n + 1 < mips && (width >> (n + 1)) >= 1 && (height >> (n + 1)) >= 1 &&
			(!bc || ((width >> (n + 1)) % 4 == 0 && (height >> (n + 1)) % 4 == 0)))
			++n;
		if (n == 0 || subresources.size() < size_t(layers) * mips)
			return createTexture(width, height, layers, mips, format, subresources, array);
		std::vector<std::span<const uint8_t>> kept;
		kept.reserve(size_t(layers) * (mips - n));
		for (uint32_t l = 0; l < layers; ++l)
			for (uint32_t m = n; m < mips; ++m)
				kept.push_back(subresources[size_t(l) * mips + m]);
		return createTexture(width >> n, height >> n, layers, mips - n, format, kept, array);
	}

	void Renderer::reloadTextures(const AssetResolver& assets, const std::vector<std::string>& keys)
	{
		for (const std::string& key : keys)
		{
			const auto it = m_textures.find(key);
			if (it == m_textures.end() || !it->second)
				continue;
			const auto loc = assets.locate(key);
			const auto fresh = loc ? loadImage(assets, *loc) : nullptr;
			if (!fresh)
				continue;
			// (the models hold the image itself, so it takes the new one's picture; the old one goes
			// with `fresh`, once the frames that draw it are done: SDL sees to that)
			GpuImage& image = *it->second;
			std::swap(image.texture, fresh->texture);
			std::swap(image.width, fresh->width);
			std::swap(image.height, fresh->height);
			std::swap(image.mips, fresh->mips);
			std::swap(image.format, fresh->format);
			std::swap(image.opaque, fresh->opaque);
			std::swap(image.bytes, fresh->bytes);
		}
	}

	const GpuImage* Renderer::texture(const AssetResolver& assets, const AssetLocation& loc, RenderStats* stats)
	{
		if (const auto it = m_textures.find(loc.key); it != m_textures.end())
			return it->second.get();

		std::shared_ptr<GpuImage> image = loadImage(assets, loc);
		if (stats)
		{
			if (image)
				++stats->textures;
			else
			{
				++stats->missingTextures;
				stats->missing.push_back(loc.key + " (unsupported)");
			}
		}
		auto* raw = image.get();
		m_textures.emplace(loc.key, std::move(image));
		return raw;
	}

	const GpuImage* Renderer::texture(const AssetResolver& assets, const AssetLocation& model, const std::string& name, RenderStats* stats)
	{
		const auto loc = assets.locateTexture(model, name);
		if (!loc)
		{
			if (stats)
			{
				++stats->missingTextures;
				stats->missing.push_back(name);
			}
			return nullptr;
		}
		return texture(assets, *loc, stats);
	}

	std::unique_ptr<GpuModel> Renderer::upload(const scene::Model& model, const AssetResolver& assets, const AssetLocation& modelLocation,
		const GpuImage* decalOverride)
	{
		auto gpu = std::make_unique<GpuModel>();
		RenderStats& stats = gpu->m_stats;
		if (std::ranges::any_of(model.nodes, [](const scene::Node& n) { return n.billboard >= 0; }))
			for (const scene::Node& n : model.nodes)
				gpu->m_parents.push_back(n.parent), gpu->m_billboards.push_back(n.billboard);
		for (const auto& item : model.items)
		{
			GpuModel::Mesh mesh;
			mesh.vb = share(SDL_GPU_BUFFERUSAGE_VERTEX, item.vertices.data(), uint32_t(item.vertices.size() * sizeof(scene::Vertex)));
			mesh.ib = share(SDL_GPU_BUFFERUSAGE_INDEX, item.indices.data(), uint32_t(item.indices.size() * sizeof(uint32_t)));
			mesh.indexCount = static_cast<uint32_t>(item.indices.size());
			mesh.material = item.material;
			mesh.node = item.node;
			mesh.skinned = item.skinned;
			mesh.bones = item.bones;
			mesh.skinToBone = item.skinToBone;
			mesh.bindCenter = item.bindBounds.center();
			Bounds local;
			for (const auto& v : item.vertices)
				local.add(v.position);
			mesh.localCenter = local.center();
			if (mesh.skinned && mesh.bones.size() > kMaxBones)
				stats.missing.push_back(std::format("{}: {} bones exceed the palette", item.nodeName, mesh.bones.size()));
			if (!item.material.baseTexture.empty() && !item.material.baseIsTeamColor)
				mesh.texture = texture(assets, modelLocation, item.material.baseTexture, &stats);
			if (!item.material.decalTexture.empty())
				mesh.decal = decalOverride ? decalOverride : texture(assets, modelLocation, item.material.decalTexture, &stats);
			mesh.solid = !mesh.decal
				&& std::ranges::all_of(item.vertices, [](const scene::Vertex& v) { return (v.color >> 24) == 255; });
			// (a leader's maps: all four, or its usual look)
			const std::string* maps[] = { &item.material.envMap, &item.material.normalMap, &item.material.specularMap, &item.material.envMask };
			if (std::ranges::all_of(maps, [](const std::string* s) { return !s->empty(); }))
			{
				for (size_t k = 0; k < 4; ++k)
					mesh.leader[k] = texture(assets, modelLocation, *maps[k], &stats);
				if (!std::ranges::all_of(mesh.leader, [](auto* t) { return t != nullptr; }))
					std::ranges::fill(mesh.leader, nullptr);
			}
			if (item.material.envGloss)
			{
				const GpuImage* env = texture(assets, modelLocation, item.material.envMap, &stats);
				const GpuImage* gloss = texture(assets, modelLocation, item.material.glossMap, &stats);
				if (env && gloss)
					mesh.leader[0] = env, mesh.leader[3] = gloss, mesh.envGloss = true;
			}
			else if (item.material.envSphere)
			{
				if (const GpuImage* env = texture(assets, modelLocation, item.material.envMap, &stats))
				{
					mesh.leader[0] = env;
					mesh.leader[3] = item.material.glossMap.empty() ? nullptr : texture(assets, modelLocation, item.material.glossMap, &stats);
					mesh.envSphere = true;
				}
			}
			if (!item.material.glowTexture.empty() && !mesh.leader[1])
				if (const GpuImage* glow = texture(assets, modelLocation, item.material.glowTexture, &stats))
					mesh.leader[1] = glow, mesh.glow = true;
			stats.drawItems++;
			stats.vertices += item.vertices.size();
			stats.triangles += item.indices.size() / 3;
			gpu->m_meshes.push_back(std::move(mesh));
		}
		for (const auto& p : model.particles)
		{
			gpu->m_particleTextures.push_back(p.material.baseTexture.empty() ? nullptr : texture(assets, modelLocation, p.material.baseTexture, &stats));
			gpu->m_glowsOnly &= !p.material.zTest && !p.material.zWrite;
			gpu->m_particleGlows.push_back(p.material.glowTexture.empty() ? nullptr : texture(assets, modelLocation, p.material.glowTexture, &stats));
		}
		return gpu;
	}

	void Renderer::bindModelTextures(const GpuImage* base, const GpuImage* decal, const scene::Material& m, const GpuImage* const* leader)
	{
		// Trilinear, without anisotropy, as every sampler in the game's shaders is, and as its
		// models' files ask (NiTexturingProperty's filter mode: of their base textures 8,437 ask
		// for trilinear, 119 for bilinear or nearest, which are drawn trilinear too, none for
		// anisotropic). A texture seen at a slant so shows a smaller mip than with anisotropy:
		// the road pieces' hand-painted mips, for one, go darker and yellower, an olive road with
		// soft edges. A file that does ask for anisotropic filtering (6) gets it.
		SDL_GPUSampler* baseSampler = m.baseFilter == 6 ? sampler(int(m.baseClamp)) : m_trilinearSamplers[int(m.baseClamp)];
		const auto tex = [&](const GpuImage* i) { return (i ? i : m_white.get())->texture; };
		const SDL_GPUTextureSamplerBinding fragment[7] = {
			{ tex(base), baseSampler },
			{ tex(decal), m_trilinearSamplers[int(m.decalClamp)] }, // (decals: trilinear or bilinear in their files)
			{ (m_fog ? m_fog : m_noPlots.get())->texture, m_linearClamp },
			{ tex(leader ? leader[0] : nullptr), baseSampler },
			{ tex(leader ? leader[1] : nullptr), baseSampler },
			{ tex(leader ? leader[2] : nullptr), baseSampler },
			{ tex(leader ? leader[3] : nullptr), baseSampler },
		};
		SDL_BindGPUFragmentSamplers(m_pass, 0, fragment, 7);
		const SDL_GPUTextureSamplerBinding vertex{ (m_ground ? m_ground : m_noHeights.get())->texture, m_linearClamp };
		SDL_BindGPUVertexSamplers(m_pass, 0, &vertex, 1);
	}

	void Renderer::drawMesh(const GpuModel::Mesh& mesh, const scene::Material& m, std::span<const Affine> world, Vec3 teamColor, bool onGround, uint8_t unitLight)
	{
		reserveSamplers(8);
		pass();
		ObjectConstants oc{};
		writeUvRows(m.baseUv, oc.baseUv);
		writeUvRows(m.decalUv, oc.decalUv);
		if (m.decalUvOwn)
			for (XMFLOAT4& row : oc.decalUv)
				row = { row.x * m.decalOwnUv[0][0] + row.y * m.decalOwnUv[1][0], row.x * m.decalOwnUv[0][1] + row.y * m.decalOwnUv[1][1],
					row.x * m.decalOwnUv[0][2] + row.y * m.decalOwnUv[1][2] + row.z, 0 };
		if (mesh.envSphere)
		{
			const Affine at = m.envNode >= 0 && size_t(m.envNode) < world.size() ? world[size_t(m.envNode)] : Affine{};
			const Vec3 z = normalize(at.vector({ 0, 0, 1 })), y = normalize(at.vector({ 0, 1, 0 }));
			oc.envAxes[0] = { z.x, z.y, z.z, 0 }, oc.envAxes[1] = { y.x, y.y, y.z, 0 };
		}
		if (mesh.envSphere && !mesh.decal)
		{
			// (no decal: its rows carry the gloss map's coordinates, the base map's unless it has its own)
			if (m.glossUvOwn)
				for (int r = 0; r < 2; ++r)
					oc.decalUv[r] = { m.glossUv[r][0], m.glossUv[r][1], m.glossUv[r][2], 0 };
			else
				oc.decalUv[0] = oc.baseUv[0], oc.decalUv[1] = oc.baseUv[1];
		}
		oc.diffuse = { m.diffuse.r, m.diffuse.g, m.diffuse.b, m.alpha };
		oc.ambient = { m.ambient.r, m.ambient.g, m.ambient.b, 1 };
		// A civilization flag's cloth as Civ4FlagDecal.fx draws it (TFlagShader): unlit, its
		// colours times the cloth's base map, no material or light on it.
		const bool clothFlag = m.shaderName.starts_with("TFlagShader");
		oc.emissive = clothFlag ? XMFLOAT4{ 1, 1, 1, 1 } : XMFLOAT4{ m.emissive.r, m.emissive.g, m.emissive.b, 1 };
		oc.teamColor = { teamColor.x, teamColor.y, teamColor.z, 1 };
		writeRows(mesh.node >= 0 && size_t(mesh.node) < world.size() ? world[size_t(mesh.node)] : Affine{}, oc.world);
		const bool alphaTwice = m_inView && m_viewAlphaTwice && m.alphaBlend && m.srcBlend == scene::Blend::SrcAlpha && m.dstBlend == scene::Blend::InvSrcAlpha;
		const bool leaderShaded = mesh.leader[0] && !mesh.envGloss && !mesh.envSphere;
		// The animal resources' shader (TCiv4SkinningNoTColorFOW, Civ4SkinningTeamColor.fx) lights
		// by the units' light (ComputeCiv4UnitLighting) on the map.
		// In a model box too, as every unit shader there: their light is the game's, not the box's
		// (the .fx files' f3UnitLight* and f3MechLight* are globals).
		const bool animalLight = m.shaderName == "TCiv4SkinningNoTColorFOW" || (m_inView && (m.shaderName.starts_with("TCiv4Skinning") || m.shaderName.starts_with("TCiv4MechShader")));
		oc.flags = (mesh.texture ? 1u : 0u) | (m.alphaTest ? 2u : 0u) | (clothFlag ? 0u : (m.vertexColorMode & 3u) << 2) | (m.lightingMode && !clothFlag ? 16u : 0u) |
			(mesh.decal ? 32u : 0u) | (m.baseIsTeamColor ? 64u : 0u) | (mesh.skinned ? 128u : 0u) | (onGround ? 256u : 0u) |
			(m_inView && !m.alphaBlend ? 1024u : 0u) | (leaderShaded ? 2048u : 0u) | (unitLight || animalLight ? 16384u : 0u) | (clothFlag || m.decalMultiplies ? 4096u : 0u) | (alphaTwice ? 8192u : 0u) |
			(m_fixedLit && !leaderShaded && !animalLight ? 32768u : 0u) | (mesh.envGloss ? 262144u : 0u) | (mesh.envSphere ? 1048576u : 0u) | (mesh.glow ? 67108864u : 0u) |
			((unitLight || m_inView) && (m.shaderName.starts_with("TCiv4MechShader") || (unitLight == 2 && m.shaderName.empty())) ? 524288u : 0u) | (m.mechTeamColor && mesh.texture ? 65536u : 0u) | (m.mechUnlit && mesh.texture ? 131072u : 0u) |
			(mesh.decal && (mesh.decal == mesh.texture || m.decalIsLayer) && m.alphaBlend ? 16777216u : 0u);
		oc.alphaFunc = static_cast<uint32_t>(m.alphaFunc);
		oc.alphaRef = m.alphaRef;
		oc.treesCut = m.treesCut;
		if (m.fogAtPoint)
		{
			oc.flags |= 33554432u; // (bit 25)
			oc.fogPoint = { m.fogPoint[0], m.fogPoint[1], 0, 0 };
		}
		SDL_PushGPUVertexUniformData(m_cmd, 1, &oc, sizeof(oc));
		SDL_PushGPUFragmentUniformData(m_cmd, 1, &oc, sizeof(oc));
		if (mesh.skinned)
		{
			static XMFLOAT4 rows[kMaxBones * 3];
			const size_t count = std::min(mesh.bones.size(), kMaxBones);
			for (size_t b = 0; b < count; ++b)
			{
				const size_t node = size_t(mesh.bones[b]);
				writeRows((node < world.size() ? world[node] : Affine{}) * mesh.skinToBone[b], &rows[b * 3]);
			}
			SDL_PushGPUVertexUniformData(m_cmd, 2, rows, uint32_t(std::max<size_t>(count, 1) * 3 * sizeof(XMFLOAT4)));
		}
		if (SDL_GPUGraphicsPipeline* p = modelPipeline(m); p != m_bound)
			SDL_BindGPUGraphicsPipeline(m_pass, m_bound = p);
		bindModelTextures(mesh.texture, mesh.decal, m, mesh.leader[0] || mesh.glow ? mesh.leader : nullptr);
		const SDL_GPUBufferBinding vb{ mesh.vb.buffer->buffer, mesh.vb.at }, ib{ mesh.ib.buffer->buffer, mesh.ib.at };
		SDL_BindGPUVertexBuffers(m_pass, 0, &vb, 1);
		SDL_BindGPUIndexBuffer(m_pass, &ib, SDL_GPU_INDEXELEMENTSIZE_32BIT);
		SDL_DrawGPUIndexedPrimitives(m_pass, mesh.indexCount, 1, 0, 0, 0);
	}

	void Renderer::makeSamplers()
	{
		for (int clamp = 0; clamp < 4; ++clamp)
		{
			for (SDL_GPUSampler* s : { m_samplers[clamp], m_trilinearSamplers[clamp] })
				if (s)
					SDL_ReleaseGPUSampler(m_device, s);
			// TexClamp: bit1 = S wraps, bit0 = T wraps.
			SDL_GPUSamplerCreateInfo sd{};
			sd.min_filter = sd.mag_filter = SDL_GPU_FILTER_LINEAR;
			sd.mipmap_mode = SDL_GPU_SAMPLERMIPMAPMODE_LINEAR;
			sd.address_mode_u = (clamp & 2) ? SDL_GPU_SAMPLERADDRESSMODE_REPEAT : SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE;
			sd.address_mode_v = (clamp & 1) ? SDL_GPU_SAMPLERADDRESSMODE_REPEAT : SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE;
			sd.address_mode_w = SDL_GPU_SAMPLERADDRESSMODE_REPEAT;
			sd.max_lod = 1000;
			if (!(m_trilinearSamplers[clamp] = SDL_CreateGPUSampler(m_device, &sd)))
				fail("SDL_CreateGPUSampler");
			sd.enable_anisotropy = true;
			sd.max_anisotropy = 8;
			if (!(m_samplers[clamp] = SDL_CreateGPUSampler(m_device, &sd)))
				fail("SDL_CreateGPUSampler");
		}
		++m_samplerGeneration;
	}

	void Renderer::beginFrame(const Camera& camera, Vec3 clearColor)
	{
		endPass();
		if (m_sceneScaleWanted != m_sceneScale && !m_inView)
		{
			endPass();
			m_sceneScale = m_sceneScaleWanted;
			createSceneTargets();
			createSampleTargets();
		}
		if (m_samplesWanted != m_samplesAsked && !m_inView)
		{
			// (as many as asked for, or the device's most)
			m_samplesAsked = m_samples = m_samplesWanted;
			createSampleTargets();
		}
		m_inScene = true;
		m_camera = camera;
		m_deferred.clear();
		m_deferredWorlds.clear();
		m_deferredMaterials.clear();
		m_target = mainTarget();
		m_clearColor = m_clearDepth = true;
		m_clear[0] = clearColor.x, m_clear[1] = clearColor.y, m_clear[2] = clearColor.z, m_clear[3] = 1;
		uploadFrameConstants();
	}

	// The camera, the light, and where the terrain and the fog are: for the frame (again when
	// the fog changes during it).
	void Renderer::uploadFrameConstants()
	{
		const Camera& camera = m_camera;
		const Vec3 eye = camera.eye();
		const float nearZ = std::max(0.01f, camera.distance * 0.01f);
		const Vec3 up = camera.up();
		const XMMATRIX view = XMMatrixLookAtRH(XMVectorSet(eye.x, eye.y, eye.z, 1),
			XMVectorSet(camera.target.x, camera.target.y, camera.target.z, 1), XMVectorSet(up.x, up.y, up.z, 0));
		const uint32_t w = m_target.color ? m_target.width : m_width, h = m_target.color ? m_target.height : m_height;
		const XMMATRIX proj = camera.projection(float(w) / float(std::max(h, 1u)), nearZ, camera.distance * 20 + 1000);

		FrameConstants fc{};
		XMStoreFloat4x4(&fc.viewProj, XMMatrixTranspose(view * proj));
		std::memcpy(m_viewProj, &fc.viewProj, sizeof(m_viewProj));
		// The map's light on its models: the original's sun (setSunLight).
		const Vec3 light = normalize(m_sun.direction);
		fc.lightDir = { light.x, light.y, light.z };
		fc.lightColor = { m_sun.color.x, m_sun.color.y, m_sun.color.z };
		fc.ambientLight = { m_sun.ambient.x, m_sun.ambient.y, m_sun.ambient.z };
		writeUnitLight(fc);
		fc.eyePos = { eye.x, eye.y, eye.z };
		fc.wasVisible = m_wasVisible;
		// (none on the globe: its far side and limb are as bright as its middle, seen in Wine)
		fc.fogDistance = globe() || !m_distanceFog ? 0 : camera.distance;
		fc.globe = { m_globe[0], m_globe[1], m_globe[2], m_globe[3] };
		fc.globeMap = { m_globeMap[0], m_globeMap[1], m_globeMap[2], m_globeMap[3] };
		fc.groundGrid = m_ground ? XMFLOAT4{ 1.0f / m_groundCell, float(m_groundColumns), float(m_groundRows), m_groundWrap } : XMFLOAT4{ 0, 0, 0, 0 };
		fc.fogGrid = m_fog ? XMFLOAT4{ m_fogPlot, float(m_fogColumns), float(m_fogRows), float(m_fogWrap) } : XMFLOAT4{ 0, 0, 0, 0 };
		std::memcpy(m_frame, &fc, sizeof(fc));
		if (m_pass)
			pushFrameConstants();
	}

	void Renderer::bendWithGlobe(bool on)
	{
		// (nor is it in the fog of war, or darker the farther away it is)
		const float morph = m_globeMap[2];
		const GpuImage* fog = m_fog;
		const bool distanceFog = m_distanceFog;
		if (!on)
			m_globeMap[2] = 0, m_fog = nullptr, m_distanceFog = false;
		uploadFrameConstants();
		m_globeMap[2] = morph, m_fog = fog, m_distanceFog = distanceFog;
	}

	void Renderer::setFog(const GpuImage* plots, float plotSize, uint32_t columns, uint32_t rows, bool wrapX, bool wrapY)
	{
		const uint32_t wrap = (wrapX ? 1u : 0u) | (wrapY ? 2u : 0u);
		if (m_fog == plots && m_fogPlot == plotSize && m_fogColumns == columns && m_fogRows == rows && m_fogWrap == wrap)
			return;
		m_fog = plots;
		m_fogPlot = plotSize;
		m_fogColumns = columns;
		m_fogRows = rows;
		m_fogWrap = wrap;
		uploadFrameConstants();
	}

	void Renderer::setGround(const GpuImage* heights, float cellSize, uint32_t columns, uint32_t rows, float wrapWidth)
	{
		m_ground = heights;
		m_groundCell = cellSize;
		m_groundColumns = columns;
		m_groundRows = rows;
		m_groundWrap = wrapWidth;
	}

	void Renderer::draw(const GpuModel& model, std::span<const Affine> world, std::span<const uint8_t> visible,
		std::span<const scene::Material> materials, Vec3 teamColor, bool onGround)
	{
		const Vec3 eye = m_inView ? m_viewEye : m_camera.eye();
		// Billboard nodes (NiBillboardNode) turned to the camera, their children with them: the
		// plane under one lies in its x-y, facing +z (the ICBM's green glow, GlowPlane06 in
		// ICBM.nif, a quad at z 6.4), so +z is turned to the eye (modes 0 and 3, "always face the
		// camera / centre") or back along the view (2 and 4, "rigid"), x across the screen. Seen
		// in Wine: the glow a round disc over the ICBM's tip from every side; flat in the model's
		// own plane it was a sliver. Mode 1 ("rotate about up") turns the node about its own y only.
		std::vector<Affine> turned;
		if (!model.m_billboards.empty() && world.size() == model.m_billboards.size())
		{
			turned.assign(world.begin(), world.end());
			const auto inverse = [](const Affine& a) {
				const auto& m = a.rotation.m;
				const float det = m[0][0] * (m[1][1] * m[2][2] - m[1][2] * m[2][1]) - m[0][1] * (m[1][0] * m[2][2] - m[1][2] * m[2][0]) +
					m[0][2] * (m[1][0] * m[2][1] - m[1][1] * m[2][0]);
				Affine r;
				if (std::abs(det) < 1e-12f || a.scale == 0)
					return r;
				const float k = 1 / det;
				auto& o = r.rotation.m;
				o[0][0] = (m[1][1] * m[2][2] - m[1][2] * m[2][1]) * k, o[0][1] = (m[0][2] * m[2][1] - m[0][1] * m[2][2]) * k, o[0][2] = (m[0][1] * m[1][2] - m[0][2] * m[1][1]) * k;
				o[1][0] = (m[1][2] * m[2][0] - m[1][0] * m[2][2]) * k, o[1][1] = (m[0][0] * m[2][2] - m[0][2] * m[2][0]) * k, o[1][2] = (m[0][2] * m[1][0] - m[0][0] * m[1][2]) * k;
				o[2][0] = (m[1][0] * m[2][1] - m[1][1] * m[2][0]) * k, o[2][1] = (m[0][1] * m[2][0] - m[0][0] * m[2][1]) * k, o[2][2] = (m[0][0] * m[1][1] - m[0][1] * m[1][0]) * k;
				r.scale = 1 / a.scale;
				r.translation = (r.rotation * a.translation) * -r.scale;
				return r;
			};
			// (in an offscreen view, which keeps only its eye, every mode faces the eye)
			const Vec3 back = normalize(m_camera.eye() - m_camera.target);
			const Vec3 up = m_camera.up();
			// (the change each node underwent, carried down to its children)
			std::vector<Affine> change(turned.size());
			std::vector<uint8_t> changed(turned.size(), 0);
			for (size_t i = 0; i < turned.size(); ++i)
			{
				const int parent = model.m_parents[i];
				if (parent >= 0 && changed[size_t(parent)])
				{
					turned[i] = change[size_t(parent)] * turned[i];
					change[i] = change[size_t(parent)], changed[i] = 1;
				}
				const int mode = model.m_billboards[i];
				if (mode < 0 || mode > 4)
					continue;
				const Affine before = turned[i];
				const Vec3 column{ before.rotation.m[0][0], before.rotation.m[1][0], before.rotation.m[2][0] };
				Vec3 x, y, z;
				if (mode == 1)
				{
					// (about its own y only: an arrow or a bolt keeps its line, its face turned as
					// far to the eye as that allows; the bolt, CrossbowBolt.nif, a quad along y)
					y = normalize(Vec3{ before.rotation.m[0][1], before.rotation.m[1][1], before.rotation.m[2][1] });
					const Vec3 toEye = eye - before.translation;
					z = toEye - y * dot(toEye, y);
					if (length(z) < 1e-4f)
						continue;
					z = normalize(z);
					x = cross(y, z);
				}
				else
				{
					z = mode == 0 || mode == 3 || m_inView ? normalize(eye - before.translation) : back;
					x = cross(up, z);
					x = length(x) > 1e-4f ? normalize(x) : normalize(cross(Vec3{ 0, 0, 1 }, z));
					y = cross(z, x);
				}
				Affine after = before;
				after.scale = before.scale * length(column);
				for (int r = 0; r < 3; ++r)
				{
					after.rotation.m[size_t(r)][0] = r == 0 ? x.x : r == 1 ? x.y : x.z;
					after.rotation.m[size_t(r)][1] = r == 0 ? y.x : r == 1 ? y.y : y.z;
					after.rotation.m[size_t(r)][2] = r == 0 ? z.x : r == 1 ? z.y : z.z;
				}
				turned[i] = after;
				change[i] = after * inverse(before), changed[i] = 1;
			}
			world = std::span<const Affine>(turned);
		}
		const auto centerOf = [&](const GpuModel::Mesh& m) {
			if (!m.skinned && m.node >= 0 && size_t(m.node) < world.size())
				return world[size_t(m.node)].point(m.localCenter);
			// Skinned: the first bone stands for the item.
			return !m.bones.empty() && size_t(m.bones[0]) < world.size() ? world[size_t(m.bones[0])].translation : m.bindCenter;
		};
		size_t deferredWorld = SIZE_MAX;
		// A piece laid on the ground (a river's water and its rapids over it, a road) is drawn in
		// its own order, all at one distance: by each mesh's own centre a river's rapids came
		// before its water whenever they lay beyond it, and the water hid them.
		float groundDistance = -1;
		const uint8_t unitLight = m_unitLight ? (m_mechLight ? 2 : 1) : 0;
		for (size_t i = 0; i < model.m_meshes.size(); ++i)
		{
			const GpuModel::Mesh& mesh = model.m_meshes[i];
			if (mesh.node >= 0 && size_t(mesh.node) < visible.size() && !visible[size_t(mesh.node)])
				continue;
			const scene::Material& given = i < materials.size() ? materials[i] : mesh.material;
			if (given.alphaAnimated && given.alpha <= 0.001f)
				continue;
			// Blended by its texture's alpha with nothing see-through in it: the same picture drawn
			// as not blended, and its faces hide each other by depth, as the original's do (a
			// blended mesh writes depth there; here it writes none). Seen in Wine: the modern
			// pasture's trough shows its blue water, which our drawing order put under its floor.
			scene::Material solid;
			const bool asSolid = mesh.solid && mesh.texture && mesh.texture->opaque && given.alphaBlend && !given.alphaTest && !given.alphaAnimated && given.alpha >= 0.999f && given.zWrite
				&& given.srcBlend == scene::Blend::SrcAlpha && given.dstBlend == scene::Blend::InvSrcAlpha;
			if (asSolid)
			{
				solid = given;
				solid.alphaBlend = false;
			}
			const scene::Material& material = asSolid ? solid : given;
			if (!blended(material) || material.blendUnsorted)
			{
				drawMesh(mesh, material, world, teamColor, onGround, unitLight);
				continue;
			}
			if (deferredWorld == SIZE_MAX)
			{
				deferredWorld = m_deferredWorlds.size();
				m_deferredWorlds.emplace_back(world.begin(), world.end());
			}
			if (onGround && groundDistance < 0)
				groundDistance = length(centerOf(mesh) - eye);
			m_deferred.push_back({ onGround ? groundDistance : length(centerOf(mesh) - eye), &mesh, deferredWorld, m_deferredMaterials.size(), teamColor, onGround, unitLight });
			m_deferredMaterials.push_back(material);
		}
	}

	void Renderer::drawParticles(const GpuModel& model, size_t system, const scene::Material& material, std::vector<scene::Vertex>&& vertices)
	{
		if (vertices.empty())
			return;
		ParticleDraw d;
		d.texture = system < model.m_particleTextures.size() ? model.m_particleTextures[system] : nullptr;
		d.glow = system < model.m_particleGlows.size() ? model.m_particleGlows[system] : nullptr;
		d.material = material;
		d.under = model.m_glowsOnly;
		d.vertices = std::move(vertices);
		m_particleDraws.push_back(std::move(d));
	}

	void Renderer::drawGroundBlended()
	{
		std::vector<Deferred> ground;
		std::erase_if(m_deferred, [&](const Deferred& d) {
			if (d.onGround)
				ground.push_back(d);
			return d.onGround;
		});
		std::ranges::stable_sort(ground, std::greater<>(), &Deferred::distance);
		for (const auto& d : ground)
			drawMesh(*d.mesh, m_deferredMaterials[d.material], m_deferredWorlds[d.world], d.teamColor, d.onGround, d.unitLight);
	}

	void Renderer::drawBlendedNow()
	{
		std::ranges::stable_sort(m_deferred, std::greater<>(), &Deferred::distance);
		for (const auto& d : m_deferred)
			drawMesh(*d.mesh, m_deferredMaterials[d.material], m_deferredWorlds[d.world], d.teamColor, d.onGround, d.unitLight);
		m_deferred.clear();
	}

	void Renderer::drawBlendedFrom(size_t mark)
	{
		if (mark >= m_deferred.size())
			return;
		std::ranges::stable_sort(m_deferred.begin() + std::ptrdiff_t(mark), m_deferred.end(), std::greater<>(), &Deferred::distance);
		for (size_t i = mark; i < m_deferred.size(); ++i)
		{
			const Deferred& d = m_deferred[i];
			drawMesh(*d.mesh, m_deferredMaterials[d.material], m_deferredWorlds[d.world], d.teamColor, d.onGround, d.unitLight);
		}
		m_deferred.resize(mark);
	}

	void Renderer::endFrame()
	{
		// (a frame nothing was drawn in, the Debug Menu's Hide all: cleared all the same)
		if (m_clearColor)
			pass();
		flushParticles(true);
	}

	void Renderer::drawParticlesNow()
	{
		if (!m_particleDraws.empty())
			flushParticles(false);
	}

	// The particles queued so far and, between those that leave depth alone and the others,
	// the blended models (blended: at the frame's end).
	void Renderer::flushParticles(bool blended)
	{
		// Far to near, as the blended models (by the middle of each cloud): in Wine a burning wreck's
		// smoke, higher and so nearer the eye, covers its flames.
		const Vec3 eye = m_inView ? m_viewEye : m_camera.eye();
		for (auto& p : m_particleDraws)
		{
			// (where its particles are, six vertices each, not their sizes: the big turning puffs of
			// the wreck's dark smoke would shift its middle over and under the lit smoke's)
			Bounds b;
			for (size_t i = 0; i + 6 <= p.vertices.size(); i += 6)
			{
				Bounds one;
				for (size_t k = i; k < i + 6; ++k)
					one.add(p.vertices[k].position);
				b.add(one.center());
			}
			p.distance = length(b.center() - eye);
		}
		std::ranges::stable_sort(m_particleDraws, std::greater<>(), &ParticleDraw::distance);
		// (the particles' vertices first, in one buffer: an upload ends the pass)
		std::vector<scene::Vertex> particles;
		for (const auto& p : m_particleDraws)
			particles.insert(particles.end(), p.vertices.begin(), p.vertices.end());
		if (!particles.empty())
		{
			const uint32_t bytes = uint32_t(particles.size() * sizeof(scene::Vertex));
			if (!m_particleVb || m_particleVb->size < bytes)
				m_particleVb = createBuffer(SDL_GPU_BUFFERUSAGE_VERTEX, nullptr, std::max(bytes * 2, 256u * 1024));
			upload(m_particleVb->buffer, 0, particles.data(), bytes);
		}
		// (where each particle draw's vertices start in that buffer)
		std::vector<uint32_t> firsts;
		for (uint32_t first = 0; const auto& p : m_particleDraws)
			firsts.push_back(first), first += uint32_t(p.vertices.size());
		const auto drawParticle = [&](const ParticleDraw& p, uint32_t first) {
			reserveSamplers(8);
			pass();
			scene::Material m = p.material;
			if (!m.alphaBlend && !m.alphaTest)
			{
				// (no alpha property: as the game blends a particle's picture)
				m.alphaBlend = true;
				m.srcBlend = scene::Blend::SrcAlpha;
				m.dstBlend = scene::Blend::InvSrcAlpha;
			}
			ObjectConstants oc{};
			writeUvRows(m.baseUv, oc.baseUv);
			writeUvRows(m.decalUv, oc.decalUv);
			oc.diffuse = { 1, 1, 1, m.alpha };
			oc.ambient = { 1, 1, 1, 1 };
			oc.emissive = { 1, 1, 1, 1 };
			oc.teamColor = { 1, 1, 1, 1 };
			writeRows(Affine{}, oc.world);
			oc.flags = (p.texture ? 1u : 0u) | (m.alphaTest ? 2u : 0u) | 512u | (p.glow ? 2097152u : 0u);
			oc.alphaFunc = static_cast<uint32_t>(m.alphaFunc);
			oc.alphaRef = m.alphaRef;
			SDL_PushGPUVertexUniformData(m_cmd, 1, &oc, sizeof(oc));
			SDL_PushGPUFragmentUniformData(m_cmd, 1, &oc, sizeof(oc));
			if (SDL_GPUGraphicsPipeline* pl = modelPipeline(m, true); pl != m_bound)
				SDL_BindGPUGraphicsPipeline(m_pass, m_bound = pl);
			const GpuImage* const glow[4] = { p.glow };
			bindModelTextures(p.texture, nullptr, m, p.glow ? glow : nullptr);
			const SDL_GPUBufferBinding vb{ m_particleVb->buffer, 0 };
			SDL_BindGPUVertexBuffers(m_pass, 0, &vb, 1);
			SDL_DrawGPUPrimitives(m_pass, uint32_t(p.vertices.size()), 1, first, 0);
		};
		// An effect whose particles all neither test nor write depth (their NiZBufferProperty off: a
		// great person's highlight, fx_GreatPeople_*_Highlight.nif) goes under the blended models: in
		// Wine the Great General stands in front of his glow, olive; drawn last, it tinted him brown.
		// Beside particles that do test it, such a glow takes its turn by its distance: in Wine the
		// omen horseman's orange glow (OMEN_HORSEMAN_EFFECT.nif) lies over his fire, whose white core
		// it makes creamy.
		for (size_t k = 0; k < m_particleDraws.size(); ++k)
			if (m_particleDraws[k].under)
				drawParticle(m_particleDraws[k], firsts[k]);
		// The other particles (unlit, their texture by their colour, without writing depth) and the
		// blended models, far to near together: in Wine the nuclear explosion's stalk (a model) stands
		// out of its dust (particles), the dust behind it hidden, some in front.
		size_t k = 0;
		const auto drawParticlesTo = [&](float distance) {
			for (; k < m_particleDraws.size() && m_particleDraws[k].distance >= distance; ++k)
				if (!m_particleDraws[k].under)
					drawParticle(m_particleDraws[k], firsts[k]);
		};
		if (blended)
		{
			std::ranges::stable_sort(m_deferred, std::greater<>(), &Deferred::distance);
			for (const auto& d : m_deferred)
			{
				drawParticlesTo(d.distance);
				drawMesh(*d.mesh, m_deferredMaterials[d.material], m_deferredWorlds[d.world], d.teamColor, d.onGround, d.unitLight);
			}
			m_deferred.clear();
		}
		drawParticlesTo(-1);
		m_particleDraws.clear();
	}

	void Renderer::makeTarget(OffscreenTarget& t, uint32_t width, uint32_t height, uint32_t levels)
	{
		if (!t.color || t.width != width || t.height != height)
		{
			t = {};
			SDL_GPUTextureCreateInfo ci{};
			ci.type = SDL_GPU_TEXTURETYPE_2D;
			ci.format = colorFormat();
			ci.usage = SDL_GPU_TEXTUREUSAGE_COLOR_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER;
			ci.width = width;
			ci.height = height;
			ci.layer_count_or_depth = 1;
			ci.num_levels = levels;
			SDL_GPUTexture* color = SDL_CreateGPUTexture(m_device, &ci);
			if (!color)
				fail("SDL_CreateGPUTexture(view)");
			t.color = std::make_shared<GpuImage>(m_device, color);
			t.color->width = width, t.color->height = height, t.color->mips = levels;
			ci.format = m_depthFormat;
			ci.num_levels = 1;
			ci.usage = SDL_GPU_TEXTUREUSAGE_DEPTH_STENCIL_TARGET;
			SDL_GPUTexture* depth = SDL_CreateGPUTexture(m_device, &ci);
			if (!depth)
				fail("SDL_CreateGPUTexture(view depth)");
			t.depth = std::make_shared<GpuImage>(m_device, depth);
			t.width = width;
			t.height = height;
		}
	}

	void Renderer::beginInset(OffscreenTarget& t, uint32_t width, uint32_t height, const Camera& camera, Vec3 clearColor)
	{
		width = std::max(width, 1u);
		height = std::max(height, 1u);
		endPass();
		makeTarget(t, width, height);
		m_frameCamera = m_camera;
		m_camera = camera;
		m_deferred.clear();
		m_deferredWorlds.clear();
		m_deferredMaterials.clear();
		m_particleDraws.clear();
		m_target = { t.color->texture, t.depth->texture, width, height };
		m_clearColor = m_clearDepth = true;
		m_clear[0] = clearColor.x, m_clear[1] = clearColor.y, m_clear[2] = clearColor.z, m_clear[3] = 1;
		uploadFrameConstants();
	}

	void Renderer::endInset()
	{
		endFrame();
		pass(); // (an inset with nothing drawn is still cleared)
		endPass();
		m_camera = m_frameCamera;
		m_target = mainTarget();
		uploadFrameConstants();
	}

	void Renderer::reduce(const OffscreenTarget& from, OffscreenTarget& to, uint32_t width, uint32_t height, uint32_t levels)
	{
		endPass();
		makeTarget(to, width, height, levels);
		SDL_GPUBlitInfo blit{};
		blit.source.texture = from.color->texture;
		blit.source.w = from.width, blit.source.h = from.height;
		blit.destination.texture = to.color->texture;
		blit.destination.w = width, blit.destination.h = height;
		blit.load_op = SDL_GPU_LOADOP_DONT_CARE;
		blit.filter = SDL_GPU_FILTER_LINEAR;
		SDL_BlitGPUTexture(commands(), &blit);
		if (levels > 1)
			SDL_GenerateMipmapsForGPUTexture(commands(), to.color->texture);
	}

	void Renderer::setPicture(GpuModel& model, const OffscreenTarget& target)
	{
		for (auto& mesh : model.m_meshes)
			mesh.texture = target.color.get();
	}

	void Renderer::beginView(OffscreenTarget& t, uint32_t width, uint32_t height, std::span<const float, 16> viewProj, Vec3 eye, const ViewLight& light,
		Vec3 clearColor, float clearAlpha, bool alphaTwice)
	{
		width = std::max(width, 1u);
		height = std::max(height, 1u);
		endPass();
		makeTarget(t, width, height);
		m_inView = true;
		m_viewEye = eye;
		m_deferred.clear();
		m_deferredWorlds.clear();
		m_deferredMaterials.clear();
		m_particleDraws.clear();
		m_viewAlphaTwice = alphaTwice;
		m_target = { t.color->texture, t.depth->texture, width, height };
		m_clearColor = m_clearDepth = true;
		m_clear[0] = clearColor.x * clearAlpha, m_clear[1] = clearColor.y * clearAlpha, m_clear[2] = clearColor.z * clearAlpha, m_clear[3] = clearAlpha;

		FrameConstants fc{};
		XMFLOAT4X4 m;
		std::memcpy(&m, viewProj.data(), sizeof(m));
		XMStoreFloat4x4(&fc.viewProj, XMMatrixTranspose(XMLoadFloat4x4(&m)));
		const Vec3 dir = normalize(light.direction);
		fc.lightDir = { dir.x, dir.y, dir.z };
		fc.lightColor = { light.color.x, light.color.y, light.color.z };
		fc.ambientLight = { light.ambient.x, light.ambient.y, light.ambient.z };
		writeUnitLight(fc);
		fc.eyePos = { eye.x, eye.y, eye.z };
		std::memcpy(m_frame, &fc, sizeof(fc));
	}

	void Renderer::viewLayer()
	{
		if (!m_inView)
			return;
		endFrame();
		pass();
		endPass();
		m_clearDepth = true;
	}

	void Renderer::endView()
	{
		endFrame();
		pass(); // (a view with nothing drawn is still cleared)
		endPass();
		m_inView = false;
		m_fixedLit = false;
		m_target = mainTarget();
		uploadFrameConstants();
	}

	void Renderer::postPass(SDL_GPUTexture* into, uint32_t width, uint32_t height, int stage, SDL_GPUTexture* picture, SDL_GPUTexture* blurred,
		const float (&uniforms)[8])
	{
		if (!m_postPipelines[stage])
		{
			SDL_GPUGraphicsPipelineCreateInfo ci{};
			ci.vertex_shader = m_postVs;
			ci.fragment_shader = m_postPs[stage];
			ci.primitive_type = SDL_GPU_PRIMITIVETYPE_TRIANGLELIST;
			ci.rasterizer_state.fill_mode = SDL_GPU_FILLMODE_FILL;
			ci.rasterizer_state.cull_mode = SDL_GPU_CULLMODE_NONE;
			SDL_GPUColorTargetDescription target{};
			target.format = colorFormat();
			ci.target_info.color_target_descriptions = &target;
			ci.target_info.num_color_targets = 1;
			if (!(m_postPipelines[stage] = SDL_CreateGPUGraphicsPipeline(m_device, &ci)))
				fail("SDL_CreateGPUGraphicsPipeline(bloom)");
		}
		SDL_GPUColorTargetInfo color{};
		color.texture = into;
		color.load_op = SDL_GPU_LOADOP_DONT_CARE;
		color.store_op = SDL_GPU_STOREOP_STORE;
		SDL_GPURenderPass* p = SDL_BeginGPURenderPass(commands(), &color, 1, nullptr);
		if (!p)
			fail("SDL_BeginGPURenderPass(bloom)");
		const SDL_GPUViewport vp{ 0, 0, float(width), float(height), 0, 1 };
		SDL_SetGPUViewport(p, &vp);
		SDL_BindGPUGraphicsPipeline(p, m_postPipelines[stage]);
		const SDL_GPUTextureSamplerBinding samplers[2]{ { picture, m_linearClamp }, { blurred ? blurred : picture, m_linearClamp } };
		SDL_BindGPUFragmentSamplers(p, 0, samplers, 2);
		SDL_PushGPUFragmentUniformData(commands(), 0, uniforms, sizeof(uniforms));
		SDL_DrawGPUPrimitives(p, 3, 1, 0, 0);
		SDL_EndGPURenderPass(p);
	}

	const GpuImage* Renderer::bloom(OffscreenTarget& t, Vec3 factors, Vec3 channelMix)
	{
		if (!t.color)
			return nullptr;
		endPass();
		const auto make = [&](std::shared_ptr<GpuImage>& image, uint32_t width, uint32_t height) {
			if (image && image->width == width && image->height == height)
				return;
			SDL_GPUTextureCreateInfo ci{};
			ci.type = SDL_GPU_TEXTURETYPE_2D;
			ci.format = colorFormat();
			ci.usage = SDL_GPU_TEXTUREUSAGE_COLOR_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER;
			ci.width = width;
			ci.height = height;
			ci.layer_count_or_depth = 1;
			ci.num_levels = 1;
			SDL_GPUTexture* texture = SDL_CreateGPUTexture(m_device, &ci);
			if (!texture)
				fail("SDL_CreateGPUTexture(bloom)");
			image = std::make_shared<GpuImage>(m_device, texture);
			image->width = width, image->height = height;
		};
		// (the high pass and its blur at 256 x 256: Civ4Bloom.fx's taps are 2/256 of the picture apart)
		make(t.highPass, 256, 256);
		make(t.blurred, 256, 256);
		make(t.bloomed, t.width, t.height);
		const float uniforms[8]{ factors.x, factors.y, factors.z, 0, channelMix.x, channelMix.y, channelMix.z, 0 };
		postPass(t.highPass->texture, 256, 256, 0, t.color->texture, nullptr, uniforms);
		postPass(t.blurred->texture, 256, 256, 1, t.highPass->texture, nullptr, uniforms);
		postPass(t.bloomed->texture, t.width, t.height, 2, t.color->texture, t.blurred->texture, uniforms);
		m_bound = nullptr;
		return t.bloomed.get();
	}

	void Renderer::drawOverlay(std::span<const OverlayVertex> vertices, std::span<const OverlayDraw> draws)
	{
		if (vertices.empty() || draws.empty())
			return;
		const uint32_t bytes = uint32_t(vertices.size_bytes());
		if (!m_overlayVb || m_overlayVb->size < bytes)
			m_overlayVb = createBuffer(SDL_GPU_BUFFERUSAGE_VERTEX, nullptr, std::max(bytes * 2, 256u * 1024));
		endScene(); // (the interface at the window's own pixels)
		upload(m_overlayVb->buffer, 0, vertices.data(), bytes);
		pass();
		PipelineKey key;
		key.kind = 1;
		key.blend = true;
		key.src = SDL_GPU_BLENDFACTOR_ONE;
		key.dst = SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_ALPHA;
		key.zTest = key.zWrite = false;
		key.cull = int(scene::Cull::None);
		SDL_BindGPUGraphicsPipeline(m_pass, m_bound = pipeline(key));
		const SDL_GPUBufferBinding vb{ m_overlayVb->buffer, 0 };
		SDL_BindGPUVertexBuffers(m_pass, 0, &vb, 1);
		int coverage = -1;
		for (const OverlayDraw& d : draws)
		{
			if (reserveSamplers(1))
			{
				SDL_BindGPUGraphicsPipeline(m_pass, m_bound = pipeline(key));
				SDL_BindGPUVertexBuffers(m_pass, 0, &vb, 1);
				coverage = -1;
			}
			const GpuImage& image = d.image ? *d.image : *m_white;
			if (int(image.coverage) != coverage)
			{
				coverage = int(image.coverage);
				const OverlayConstants oc{ { 1.0f / float(m_width), 1.0f / float(m_height) }, float(coverage), 0 };
				SDL_PushGPUVertexUniformData(m_cmd, 1, &oc, sizeof(oc));
				SDL_PushGPUFragmentUniformData(m_cmd, 1, &oc, sizeof(oc));
			}
			const int32_t x0 = std::max(d.clip[0], 0), y0 = std::max(d.clip[1], 0);
			const int32_t x1 = std::min(d.clip[2], int32_t(m_width)), y1 = std::min(d.clip[3], int32_t(m_height));
			if (x1 <= x0 || y1 <= y0)
				continue;
			const SDL_Rect clip{ x0, y0, x1 - x0, y1 - y0 };
			SDL_SetGPUScissor(m_pass, &clip);
			const SDL_GPUTextureSamplerBinding binding{ image.texture, m_linearClamp };
			SDL_BindGPUFragmentSamplers(m_pass, 0, &binding, 1);
			SDL_DrawGPUPrimitives(m_pass, d.count, 1, d.first, 0);
		}
		const SDL_Rect all{ 0, 0, int(m_width), int(m_height) };
		SDL_SetGPUScissor(m_pass, &all);
	}

	void Renderer::present()
	{
		endScene();
		if (m_clearColor || m_clearDepth)
			pass();
		endPass();
		SDL_GPUCommandBuffer* cmd = commands();
		m_cmd = nullptr;
		SDL_GPUTexture* swapchain = nullptr;
		uint32_t w = 0, h = 0;
		if (m_window && SDL_WaitAndAcquireGPUSwapchainTexture(cmd, m_window, &swapchain, &w, &h) && swapchain)
		{
			SDL_GPUBlitInfo blit{};
			blit.source = { m_color->texture, 0, 0, 0, 0, m_width, m_height };
			blit.destination = { swapchain, 0, 0, 0, 0, w, h };
			blit.load_op = SDL_GPU_LOADOP_DONT_CARE;
			blit.filter = SDL_GPU_FILTER_LINEAR;
			SDL_BlitGPUTexture(cmd, &blit);
		}
		if (swapchain)
			submit(cmd);
		else
		{
			// (no window, or one that is minimised: nothing waits for the screen then, and pictures sent
			// faster than the card draws them pile up until it has no room for more, which ended the
			// program on D3D12. Two on the way at most.)
			if (SDL_GPUFence* fence = SDL_SubmitGPUCommandBufferAndAcquireFence(cmd))
				m_unshown.push_back(fence);
			else
				refused();
			while (m_unshown.size() > 2)
			{
				SDL_WaitForGPUFences(m_device, true, &m_unshown.front(), 1);
				SDL_ReleaseGPUFence(m_device, m_unshown.front());
				m_unshown.pop_front();
			}
		}
#ifdef __EMSCRIPTEN__
		// The browser shows the frame (and delivers input) only once the page's code returns to it: suspended here through JSPI,
		// until the screen takes the next one.
		if (m_window)
			waitForScreen();
		// (the first pictures are on the screen: the page takes its own away, tools/wasm/start.js)
		if (static int shown = 0; m_window && shown < 3 && ++shown == 3)
			EM_ASM({ Module['oc4Shown']?.(); });
#endif
	}

	std::vector<uint8_t> Renderer::readback(uint32_t& width, uint32_t& height)
	{
		endScene();
		if (m_clearColor || m_clearDepth)
			pass();
		endPass();
		width = m_width;
		height = m_height;
		const uint32_t bytes = width * height * 4;
		SDL_GPUTransferBufferCreateInfo ti{ SDL_GPU_TRANSFERBUFFERUSAGE_DOWNLOAD, bytes };
		SDL_GPUTransferBuffer* tb = SDL_CreateGPUTransferBuffer(m_device, &ti);
		if (!tb)
			fail("SDL_CreateGPUTransferBuffer(readback)");
		SDL_GPUCommandBuffer* cmd = commands();
		m_cmd = nullptr;
		SDL_GPUCopyPass* copy = SDL_BeginGPUCopyPass(cmd);
		const SDL_GPUTextureRegion src{ m_color->texture, 0, 0, 0, 0, 0, width, height, 1 };
		const SDL_GPUTextureTransferInfo dst{ tb, 0, 0, 0 };
		SDL_DownloadFromGPUTexture(copy, &src, &dst);
		SDL_EndGPUCopyPass(copy);
		SDL_GPUFence* fence = SDL_SubmitGPUCommandBufferAndAcquireFence(cmd);
		if (!fence)
			fail("SDL_SubmitGPUCommandBufferAndAcquireFence");
		SDL_WaitForGPUFences(m_device, true, &fence, 1);
		SDL_ReleaseGPUFence(m_device, fence);
		std::vector<uint8_t> pixels(bytes);
		std::memcpy(pixels.data(), SDL_MapGPUTransferBuffer(m_device, tb, false), bytes);
		SDL_UnmapGPUTransferBuffer(m_device, tb);
		SDL_ReleaseGPUTransferBuffer(m_device, tb);
		for (size_t i = 3; i < pixels.size(); i += 4)
			pixels[i] = 255;
		return pixels;
	}
}
