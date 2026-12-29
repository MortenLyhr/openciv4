#pragma once

// Renderer for scene::Model instances through SDL's GPU API: models are uploaded once and drawn
// any number of times per frame with their own node transforms, visibility, animated materials
// and team colour. Blended items of all instances are drawn last, back to front. Other passes
// (the map's terrain) draw between beginFrame and endFrame in pass() and share the frame
// constants (kFrameConstantsHlsl, uniform slot 0 of both stages).

#include "core/AssetResolver.h"
#include "render/GlobeBend.h"
#include "render/GpuFacts.h"
#include "scene/NifScene.h"

#include <atomic>
#include <deque>
#include <SDL3/SDL_gpu.h>

#include <DirectXMath.h>

#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <span>
#include <string>
#include <tuple>
#include <vector>

struct SDL_Window;

namespace oc4::render
{
	struct Camera
	{
		Vec3 target;
		float yaw = 0.6f;    // radians around Z (Civ4 is Z-up)
		float pitch = 0.35f; // radians above the XY plane
		float distance = 100;
		float fovY = 0.75f;
		float centreUp = 0.5f; // where on the screen what it looks at is drawn: 0 bottom, 1 top
		float aspect = 0;      // how much wider than high it sees, whatever the picture's size (0: as the picture)

		Vec3 eye() const;
		// The perspective (right-handed, DirectXMath's row-vector order), shifted up or down so
		// that the target is drawn at centreUp.
		DirectX::XMMATRIX projection(float aspect, float nearZ, float farZ) const;
		// The screen's up in the world: towards where the camera looks along the ground, so that
		// it still holds looking straight down.
		Vec3 up() const;
	};

	struct RenderStats
	{
		size_t drawItems = 0, vertices = 0, triangles = 0;
		size_t textures = 0, missingTextures = 0;
		std::vector<std::string> missing;
	};

	enum class TextureFormat : uint8_t
	{
		// RGBA16 is unorm: SDL GPU cannot sample integer formats, so shaders read whole values as round(v * 65535).
		BGRA8, BC1, BC2, BC3, R8, RG8, R32Float, RGBA16
	};

	// A texture (2D or an array of them) on the GPU, released with its last owner.
	class GpuImage
	{
	public:
		GpuImage(SDL_GPUDevice* device, SDL_GPUTexture* texture) : device(device), texture(texture) {}
		~GpuImage()
		{
			SDL_ReleaseGPUTexture(device, texture);
			s_bytes -= bytes;
		}
		GpuImage(const GpuImage&) = delete;
		GpuImage& operator=(const GpuImage&) = delete;

		SDL_GPUDevice* device;
		SDL_GPUTexture* texture;
		uint32_t width = 0, height = 0, layers = 1, mips = 1;
		TextureFormat format = TextureFormat::BGRA8;
		bool coverage = false; // (the overlay's: one byte of coverage a pixel)
		bool opaque = false;   // a model's texture with every texel's alpha 1 (its first level)
		uint64_t bytes = 0;    // its levels' bytes (createTexture's)
		// The bytes of every texture made by createTexture that is still there (the render targets not counted).
		static inline std::atomic<uint64_t> s_bytes{ 0 };
	};

	class GpuBuffer
	{
	public:
		GpuBuffer(SDL_GPUDevice* device, SDL_GPUBuffer* buffer, uint32_t size) : device(device), buffer(buffer), size(size) {}
		~GpuBuffer() { SDL_ReleaseGPUBuffer(device, buffer); }
		GpuBuffer(const GpuBuffer&) = delete;
		GpuBuffer& operator=(const GpuBuffer&) = delete;

		SDL_GPUDevice* device;
		SDL_GPUBuffer* buffer;
		uint32_t size;
	};

	// A mesh's part of a buffer that many meshes share.
	struct BufferShare
	{
		std::shared_ptr<GpuBuffer> buffer;
		uint32_t at = 0;
	};

	// A model's draw items on the GPU.
	class GpuModel
	{
	public:
		const RenderStats& stats() const { return m_stats; }

	private:
		friend class Renderer;

		struct Mesh
		{
			BufferShare vb, ib;
			uint32_t indexCount = 0;
			scene::Material material;
			const GpuImage* texture = nullptr; // owned by the renderer's texture cache
			const GpuImage* decal = nullptr;
			bool solid = false; // nothing see-through in its texture and vertex colours: blended, it draws as not
			bool glow = false;      // leader[1] a glow map
			bool envSphere = false; // leader[0] a node's environment map (sphere mapped), leader[3] the gloss map or none
			bool envGloss = false; // leader[0] the environment map, leader[3] the gloss map: a unit's gloss shader
			const GpuImage* leader[4]{}; // the leaders' shader's maps: environment, normals, specular, environment mask
			int node = -1;
			bool skinned = false;
			std::vector<int> bones;
			std::vector<Affine> skinToBone;
			Vec3 localCenter; // rigid: in node space
			Vec3 bindCenter;  // skinned: model space, bind pose
		};

		std::vector<Mesh> m_meshes;
		std::vector<const GpuImage*> m_particleTextures, m_particleGlows; // by scene::Model::particles
		// The model's nodes' parents and billboard modes (-1: none), if it has a billboard node.
		std::vector<int> m_parents, m_billboards;
		bool m_glowsOnly = true; // no particle system of it tests or writes depth
		RenderStats m_stats;
	};

	// The frame constants (uniform slot 0) as HLSL, for other passes' shaders; UNIFORMS is the
	// stage's space (space1 in a vertex shader, space3 in a pixel shader).
	inline constexpr char kFrameConstantsHlsl[] = R"hlsl(
cbuffer Frame : register(b0, UNIFORMS)
{
	float4x4 viewProj;
	float3 lightDir;     float pad0;
	float3 lightColor;   float pad1;
	float3 ambientLight; float pad2;
	float3 eyePos;       float fogDistance; // the distance fog: the camera's distance from what it looks at (0: none)
	float4 groundGrid;   // terrain heights: 1 / cell size, columns, rows, wrap width (0: none)
	float4 fogGrid;      // the fog of war: plot size (0: none), columns, rows, wrap (1 X, 2 Y)
	float4 globe;        // the globe view: the point it is centred on (xy), its radius (z, 0: flat), the map's wrap width (w)
	float4 globeMap;     // ... the map's middle row (x), the radius of its curve from south to north (y), how far the
	                     // flat map has bent into it (z: 0 flat, 1 the globe), a world unit of the map eastwards (w: units of arc)
	float3 unitLightDir;     float wasVisible; // (the fog of war: how bright what was seen but is not now is)
	                         // the units' own light (flags bit 14): Art/Terrain/Lights/UnitLight.nif
	float3 unitLightColor;   float pad5;
	float3 unitAmbientLight; float pad6;
	float3 mechLightDir;     float pad7; // the mech units' light (flags bit 19): Art/Terrain/Lights/mechlight.nif, the unit light's colours
};

// The globe view (a map that wraps east-west): the flat map laid round a globe, its middle row on
// the equator and the point looked at on top (heights above the surface); morphed from the flat map
// by globeMap.z. Each copy of a wrapping map goes on round the globe. The shape is GlobeBend.h's.
float3 globeBend(float3 p)
{
	if (globe.z <= 0 || globeMap.z <= 0)
		return p;
	const float lon = (p.x - globe.x) * globeMap.w / globe.z;
	const float lat = (p.y - globeMap.x) / globeMap.y, lat0 = (globe.y - globeMap.x) / globeMap.y;
	const float rim = globe.z - globeMap.y + (globeMap.y + p.z) * cos(lat), rim0 = globe.z - globeMap.y + globeMap.y * cos(lat0);
	const float north = (globeMap.y + p.z) * sin(lat) - globeMap.y * sin(lat0), up = rim * cos(lon) - rim0;
	const float3 s = float3(globe.x + rim * sin(lon), globe.y + north * cos(lat0) - up * sin(lat0), north * sin(lat0) + up * cos(lat0));
	return lerp(p, s, globeMap.z);
}

// The globe's light: the original lights it with a spotlight of its own (CIV4DetailManager.xml's
// GLOBE_SPOTLIGHT_*, GLOBE_MATERIAL_*), so it is darker towards its rim. How those numbers are used
// is not in any file; this is fitted to pictures of the original on Windows (pn50-globe): the light
// from the eye, a part of it ambient. The globe's normal at a point as drawn, found by undoing
// globeBend; 1 off the globe (the night sky is drawn unbent) and while it is still flat.
static const float kGlobeLit = 0.95, kGlobeAmbient = 0.4;
float globeShade(float3 s)
{
	if (globe.z <= 0 || globeMap.z <= 0)
		return 1;
	const float lat0 = (globe.y - globeMap.x) / globeMap.y, c0 = cos(lat0), s0 = sin(lat0);
	const float dy = s.y - globe.y, north = dy * c0 + s.z * s0, up = s.z * c0 - dy * s0;
	const float X = s.x - globe.x, Z = up + globe.z - globeMap.y + globeMap.y * c0;
	const float lon = atan2(X, Z);
	const float lat = atan2(north + globeMap.y * s0, length(float2(X, Z)) - (globe.z - globeMap.y));
	const float3 n0 = float3(cos(lat) * sin(lon), sin(lat), cos(lat) * cos(lon));
	const float3 n = float3(n0.x, n0.y * c0 - n0.z * s0, n0.y * s0 + n0.z * c0);
	const float lit = kGlobeLit * (kGlobeAmbient + (1 - kGlobeAmbient) * saturate(dot(n, normalize(eyePos - s))));
	return lerp(1, lit, globeMap.z);
}

// The original's distance fog (the landscape's iFogR/G/B: black), linear in the distance from the
// eye: none up to 1.2 times the camera's distance from the point it looks at, black at 1.8 times.
// So it scales with the zoom: seen straight down nothing is that far; at the tilted zooms the top
// of the view (its corners most) darkens. The multiplier for a colour at p (bent: as drawn), the
// globe's light in it.
float distanceFog(float3 p)
{
	if (fogDistance <= 0)
		return globeShade(p);
	return saturate((1.8 - length(p - eyePos) / fogDistance) / 0.6) * globeShade(p);
}
)hlsl";

	inline constexpr Vec3 kDefaultTeamColor{ 0.75f, 0.12f, 0.10f };

	// The overlay's triangles: in pixels, their colour premultiplied (RGBA8, red in the low byte).
	struct OverlayVertex
	{
		float x = 0, y = 0, u = 0, v = 0;
		uint32_t color = 0;
	};
	struct OverlayDraw
	{
		const GpuImage* image = nullptr; // (none: the colour alone)
		uint32_t first = 0, count = 0;
		int32_t clip[4]{}; // x0, y0, x1, y1
	};

	// A picture of its own the renderer draws models into (a leader's head on the screens), and
	// the overlay's picture of it.
	struct OffscreenTarget
	{
		std::shared_ptr<GpuImage> color, depth;
		uint32_t width = 0, height = 0;
		// (Renderer::bloom's: the high pass and its blur, 256 x 256, and the bloomed picture)
		std::shared_ptr<GpuImage> highPass, blurred, bloomed;
	};

	// The light of a view: the direction it shines in, its colour, the ambient light.
	// A light as Gamebryo's fixed-function pipeline has it: a point light (no falloff, as all
	// the leaders' are), its diffuse colour times its dimmer.
	struct PointLight
	{
		Vec3 position;
		Vec3 color;
	};

	struct ViewLight
	{
		Vec3 direction{ -0.4f, -0.6f, -0.7f };
		Vec3 color{ 0.85f, 0.82f, 0.75f };
		Vec3 ambient{ 0.45f, 0.47f, 0.52f };
	};

	class Renderer
	{
	public:
		// window may be null for offscreen rendering.
		Renderer(SDL_Window* window, uint32_t width, uint32_t height);
		~Renderer();
		Renderer(const Renderer&) = delete;
		Renderer& operator=(const Renderer&) = delete;

		void resize(uint32_t width, uint32_t height);
		uint32_t width() const { return m_width; }
		uint32_t height() const { return m_height; }

		// decalOverride replaces the model's decal maps (runtime civilization flags); its owner
		// must keep the image alive while the uploaded model is used.
		std::unique_ptr<GpuModel> upload(const scene::Model& model, const AssetResolver& assets, const AssetLocation& modelLocation,
			const GpuImage* decalOverride = nullptr);

		void beginFrame(const Camera& camera, Vec3 clearColor = { 0.18f, 0.22f, 0.27f });
		// world / visible: one entry per model node (scene::Model::worldTransforms / visibility).
		// materials: one per model draw item (animated), or empty for the static ones.
		// onGround: the model's heights are over the terrain set with setGround (roads).
		void draw(const GpuModel& model, std::span<const Affine> world, std::span<const uint8_t> visible,
			std::span<const scene::Material> materials = {}, Vec3 teamColor = kDefaultTeamColor, bool onGround = false);
		// Particles: camera-facing quads (six vertices each, in the world, their colour in the
		// vertices') of a model's particle system in its material; drawn with the blended items.
		void drawParticles(const GpuModel& model, size_t system, const scene::Material& material, std::vector<scene::Vertex>&& vertices);
		// The map's light on all models but units', from the next beginFrame: LIGHTING_SUNLIGHT's file.
		// The default is the one the original has with Beyond the Sword (Warlords' own
		// Assets/Art/Terrain/Lights/SunLight.nif, which takes the place of the first game's white one).
		void setSunLight(const ViewLight& light) { m_sun = light; }
		// What draw lights the models with from now on: the units' own light (true; the original's
		// Art/Terrain/Lights/UnitLight.nif, LIGHTING_UNITS) or the scene's (false, the default).
		void setUnitLight(bool on) { m_unitLight = on; }
		// (a mechanized unit's figure: the mech units' light on its meshes without a shader)
		void setMechLight(bool on) { m_mechLight = on; }
		// Draws the blended items of this frame's instances, back to front, then the particles.
		void endFrame();
		// Draws now the particles queued so far, so that what is drawn next (the units) goes
		// over them.
		void drawParticlesNow();
		// Draws now the blended items laid on the ground (rivers' water, roads) queued so far, back
		// to front, so that what is drawn next (the sea's water) goes over them.
		void drawGroundBlended();
		// Everything blended drawn so far, now (farthest first), instead of at endFrame: what comes
		// after it is drawn over it.
		void drawBlendedNow();
		// How many blended meshes wait to be drawn, and those from a mark on drawn now, far to near
		// (what was drawn since the mark, before what covers it: the ships before the sea's water).
		size_t blendedMark() const { return m_deferred.size(); }
		void drawBlendedFrom(size_t mark);
		// Draws models into a target of its own (made width x height), as a camera of its own
		// sees them: viewProj is its view * projection (DirectXMath's row vectors, p * M), at eye;
		// no ground, no fog. endView draws its blended items and goes back to the frame's own
		// target and camera.
		// (clearAlpha 0: on nothing, what is under the picture shows through; alphaTwice: its
		// blended items cover it as the original's widgets' pictures do, their alpha counted twice,
		// colour times alpha cubed over what is under it times 1 - alpha squared: a flag's fringe)
		void beginView(OffscreenTarget& target, uint32_t width, uint32_t height, std::span<const float, 16> viewProj, Vec3 eye, const ViewLight& light,
			Vec3 clearColor, float clearAlpha = 1.0f, bool alphaTwice = false);
		void endView();
		// The map drawn into a target of its own (made width x height) as this camera sees it (a
		// screen's live picture of a plot): as beginFrame, with the ground and the fog, into the
		// target. endInset draws its blended items and goes back to the frame's target and camera.
		void beginInset(OffscreenTarget& target, uint32_t width, uint32_t height, const Camera& camera, Vec3 clearColor);
		void endInset();
		// A target's picture into another of this size, with its smaller levels (after endInset).
		void reduce(const OffscreenTarget& from, OffscreenTarget& to, uint32_t width, uint32_t height, uint32_t levels);
		// A target's picture in place of a model's own textures (the target outlives the model's use).
		void setPicture(GpuModel& model, const OffscreenTarget& target);
		// In a view: what was drawn so far (its blended items too) becomes the backdrop of what
		// comes next, which nothing of it hides (a leader in front of the scene behind him).
		void viewLayer();
		// What is drawn from now on without a shader of its own (fixed function: no leader
		// shading) is lit by these lights, as Direct3D's fixed-function pipeline lights it (up to
		// 8; the vertex normal as it is, back faces too), plus the ambient lights' sum; until
		// clearFixedLights.
		void setFixedLights(std::span<const PointLight> lights, Vec3 ambient);
		void clearFixedLights();
		const GpuImage* targetImage(OffscreenTarget& target) { return target.color.get(); }
		// After endView: the target's picture bloomed as the original blooms a scene
		// (Civ4Bloom.fx): factors its g_f3BloomFactors (.y the high pass's floor, .z its scale),
		// channelMix its g_f3BloomColorChannelMix. Returns the bloomed picture.
		const GpuImage* bloom(OffscreenTarget& target, Vec3 factors, Vec3 channelMix);
		void present();

		static constexpr size_t kMaxBones = 128;

		// BGRA8, alpha forced to 255.
		std::vector<uint8_t> readback(uint32_t& width, uint32_t& height);

		// The terrain's heights (R32Float, sample (i, j) at (i, j) * cellSize) for models drawn on the ground.
		void setGround(const GpuImage* heights, float cellSize, uint32_t columns, uint32_t rows, float wrapWidth);
		// How bright what lies in the fog of war, seen before but not now, is (setFog).
		void setWasVisible(float brightness) { m_wasVisible = brightness; }
		// The fog of war over the models, as the terrain shows it: the plots (RGBA16, their
		// brightness in blue: 0 never seen, wasVisible seen before, 1 seen now) of plotSize; nullptr for none.
		void setFog(const GpuImage* plots, float plotSize, uint32_t columns, uint32_t rows, bool wrapX, bool wrapY);

		// Textures: subresources layer by layer, each layer's mips from the largest, rows tightly packed.
		// array retains an array view even with one layer (Texture2DArray in the shader).
		std::shared_ptr<GpuImage> createTexture(uint32_t width, uint32_t height, uint32_t layers, uint32_t mips, TextureFormat format,
			std::span<const std::span<const uint8_t>> subresources, bool array = false);
		// A BGRA picture made here (a flag's composed cloth) with its mips, each the mean of four
		// texels of the one above, as a DDS file has them.
		std::shared_ptr<GpuImage> createMipmapped(uint32_t width, uint32_t height, std::span<const uint8_t> bgra);
		void updateTexture(GpuImage& image, uint32_t layer, uint32_t mip, uint32_t x, uint32_t y, uint32_t width, uint32_t height, const void* pixels);
		std::shared_ptr<GpuBuffer> createBuffer(SDL_GPUBufferUsageFlags usage, const void* data, uint32_t size);

		// Pictures for the overlay: BGRA8 with premultiplied alpha, or a byte of coverage a pixel (the glyphs').
		std::shared_ptr<GpuImage> createImage(uint32_t width, uint32_t height, bool coverage, const uint8_t* pixels);
		void updateImage(GpuImage& image, uint32_t x, uint32_t y, uint32_t width, uint32_t height, const uint8_t* pixels)
		{
			updateTexture(image, 0, 0, x, y, width, height, pixels);
		}
		// Over the frame's colour, after endFrame.
		void drawOverlay(std::span<const OverlayVertex> vertices, std::span<const OverlayDraw> draws);

		// For other passes: the render pass on the current target (begun when needed), its formats.
		SDL_GPUDevice* device() const { return m_device; }
		SDL_GPUCommandBuffer* commands();
		SDL_GPURenderPass* pass();
		// Before a draw's sampler bindings. (SDL's D3D12 backend switches a full descriptor heap without
		// rebinding the tables already set: the pass goes on in a new command buffer instead; true if it did.)
		bool reserveSamplers(uint32_t count);
		void bindPipeline(SDL_GPUGraphicsPipeline* p)
		{
			if (p != m_bound)
				SDL_BindGPUGraphicsPipeline(pass(), m_bound = p);
		}
		SDL_GPUTextureFormat colorFormat() const { return SDL_GPU_TEXTUREFORMAT_B8G8R8A8_UNORM; }
		SDL_GPUTextureFormat depthFormat() const { return m_depthFormat; }
		// HLSL compiled for a stage (UNIFORMS defined as its space); throws with the compiler's message.
		SDL_GPUShader* compile(std::string_view source, const char* name, const char* entry, SDL_GPUShaderStage stage, uint32_t samplers,
			uint32_t storageBuffers, uint32_t uniformBuffers) const;
		const Camera& camera() const { return m_camera; }
		// The globe view: the map bent round a sphere (GlobeBend.h; radius or morph 0: flat).
		void setGlobe(const GlobeShape& g)
		{
			m_globe[0] = g.x, m_globe[1] = g.y, m_globe[2] = g.radius, m_globe[3] = g.wrapWidth;
			m_globeMap[0] = g.equator, m_globeMap[1] = g.curve, m_globeMap[2] = g.morph, m_globeMap[3] = g.across;
		}
		GlobeShape globeShape() const { return { m_globe[0], m_globe[1], m_globe[2], m_globe[3], m_globeMap[0], m_globeMap[2], m_globeMap[1], m_globeMap[3] }; }
		bool globe() const { return m_globe[2] > 0 && m_globeMap[2] > 0; }
		// What is drawn while this is off stands where it is put, not bent with the map (the sky
		// round the globe). What is drawn later, sorted or blended, is not affected: draw opaque.
		void bendWithGlobe(bool on);
		GpuFacts gpuFacts() const; // (GpuFacts.h)
		uint32_t samplerGeneration() const { return m_samplerGeneration; } // (changes as the samplers are made again)
		// Textures at half size (Low Resolution Textures, the options' OpenCiv4 tab): the groups whose
		// textures are loaded from now on without their largest level, a quarter of the memory. What
		// is loaded already stays as it is: reloadTextures(textureKeys(changed)) loads it again.
		enum TextureGroup : uint32_t
		{
			kTerrainTextures = 1, // the ground, water, roads and rivers (Art/Terrain, but its Features)
			kUnitTextures = 2, // units, buildings, improvements, trees, effects: every other model's
			kInterfaceTextures = 4, // the interface's pictures (Overlay)
			kLeaderTextures = 8, // the 3D leaders (Art/LeaderHeads) and the screens' big pictures (Overlay)
		};
		// The group of a model's texture, by its asset key (lower case, '/').
		static TextureGroup textureGroup(std::string_view key);
		void setHalfTextures(uint32_t groups) { m_halfTextures = groups; }
		uint32_t halfTextures() const { return m_halfTextures; }
		// The keys of the textures loaded so far that are in these groups.
		std::vector<std::string> textureKeys(uint32_t groups) const;
		// A texture's subresources (as createTexture takes them) without the largest `drop` levels of
		// each layer: the same texture at half (a quarter ...) the size. As many as can go: one level is
		// kept, and a block-compressed one stays a multiple of 4.
		std::shared_ptr<GpuImage> createSmallerTexture(uint32_t drop, uint32_t width, uint32_t height, uint32_t layers, uint32_t mips,
			TextureFormat format, std::span<const std::span<const uint8_t>> subresources, bool array = false);
		// Anti-aliasing (the game's option): the main target drawn with this many samples a pixel
		// (1, 2, 4, 8: as many as the device can), resolved into it at the end of each pass; from
		// the next beginFrame. The views (setView) are drawn with one.
		void setSamples(uint32_t samples) { m_samplesWanted = std::max(1u, samples); }
		uint32_t samples() const { return m_samples; }
		// The samples of the pass drawn now (a pipeline for it must have as many).
		uint32_t passSamples() const { return (!m_target.color || m_target.color == sceneColor()) ? m_samples : 1; }
		// Render scale (the option Map resolution): the map drawn into a target this part of the window's
		// size (1, 0.5, 0.25), stretched over the window before the interface, which keeps the window's
		// own pixels. From the next beginFrame. 1: drawn straight into the window's target, as before.
		void setSceneScale(float scale) { m_sceneScaleWanted = scale >= 0.99f ? 1.0f : std::max(0.125f, scale); }
		float sceneScale() const { return m_sceneScale; }
		// The map's picture is done: stretched over the window's target (beginFrame's scale), and what is
		// drawn next goes there. Called by itself before the interface, readback and present.
		void endScene();
		static SDL_GPUSampleCount sampleCount(uint32_t samples);
		// Row-major view-projection of the current frame (p_clip = M * p).
		const float* viewProjection() const { return m_viewProj; }
		// Cached by asset key; null when missing or unsupported (recorded in stats).
		const GpuImage* texture(const AssetResolver& assets, const AssetLocation& location, RenderStats* stats = nullptr);
		// These assets (keys) are to be read again (their files changed, or how they are loaded): the
		// textures made of them get the new pictures, for every model that has them too. One that
		// cannot be read stays as it was.
		void reloadTextures(const AssetResolver& assets, const std::vector<std::string>& keys);
		const GpuImage* texture(const AssetResolver& assets, const AssetLocation& model, const std::string& name, RenderStats* stats);

	private:
		struct Target
		{
			SDL_GPUTexture* color = nullptr;
			SDL_GPUTexture* depth = nullptr;
			uint32_t width = 0, height = 0;
		};
		struct PipelineKey
		{
			int kind = 0; // 0 a model's, 1 the overlay's
			bool blend = false;
			int src = 0, dst = 0;
			bool zTest = true, zWrite = true, zAlways = false;
			int cull = 0;
			uint32_t samples = 1;
			auto operator<=>(const PipelineKey&) const = default;
		};

		void createTargets();
		void createSampleTargets();
		void makeTarget(OffscreenTarget& target, uint32_t width, uint32_t height, uint32_t levels = 1);
		void createPipelines();
		SDL_GPUGraphicsPipeline* pipeline(const PipelineKey& key);
		SDL_GPUGraphicsPipeline* modelPipeline(const scene::Material& m, bool particles = false);
		void endPass();
		void beginTarget(const Target& target, const float* clearColor, bool clearDepth);
		void pushFrameConstants();
		void uploadFrameConstants();
		void upload(SDL_GPUTexture* texture, uint32_t layer, uint32_t mip, uint32_t x, uint32_t y, uint32_t w, uint32_t h,
			SDL_GPUTextureFormat format, const void* data);
		void upload(SDL_GPUBuffer* buffer, uint32_t offset, const void* data, uint32_t bytes);
		SDL_GPUTransferBufferLocation stage(uint32_t bytes, const std::function<void(uint8_t*)>& write);
		void submit(SDL_GPUCommandBuffer* cmd);
		void refused();
		struct Rows
		{
			uint32_t count, bytes, pitch, pixels, side; // how many, a row's own bytes, the bytes to the next, those as pixels, a block's side
		};
		Rows rowsOf(SDL_GPUTextureFormat format, uint32_t width, uint32_t height) const;
		using Share = BufferShare;
		Share share(SDL_GPUBufferUsageFlags usage, const void* data, uint32_t bytes);
		void drawMesh(const GpuModel::Mesh& mesh, const scene::Material& material, std::span<const Affine> world, Vec3 teamColor, bool onGround, uint8_t unitLight);
		void bindModelTextures(const GpuImage* base, const GpuImage* decal, const scene::Material& m, const GpuImage* const* leader);
		SDL_GPUSampler* sampler(int clamp) const { return m_samplers[clamp]; }

		SDL_Window* m_window = nullptr;
		SDL_GPUDevice* m_device = nullptr;
		uint32_t m_width = 0, m_height = 0;
		bool m_wideRgba16 = false; // TextureFormat::RGBA16 kept as 32-bit floats: the device has no 16-bit unorm
		SDL_GPUTextureFormat m_depthFormat = SDL_GPU_TEXTUREFORMAT_D24_UNORM_S8_UINT;
		std::shared_ptr<GpuImage> m_color, m_depth;
		std::shared_ptr<GpuImage> m_msColor, m_msDepth; // (anti-aliasing: the main target's samples, resolved into m_color)
		uint32_t m_samples = 1, m_samplesWanted = 1, m_samplesAsked = 1;
		// (render scale: the map's own smaller target, none at 1; m_inScene between beginFrame and endScene)
		std::shared_ptr<GpuImage> m_sceneColor, m_sceneDepth;
		uint32_t m_sceneWidth = 0, m_sceneHeight = 0;
		float m_sceneScale = 1, m_sceneScaleWanted = 1;
		bool m_inScene = false;
		void createSceneTargets();
		SDL_GPUTexture* sceneColor() const { return m_sceneColor ? m_sceneColor->texture : m_color->texture; }
		Target mainTarget() const;

		SDL_GPUCommandBuffer* m_cmd = nullptr;
		std::deque<SDL_GPUFence*> m_unshown; // pictures sent to the graphics card for no window to show (present)
		uint32_t m_samplersUsed = 0; // (in m_cmd)
		bool m_samplerHeap = false; // (the driver has a sampler heap that fills: D3D12; see reserveSamplers)
		SDL_GPURenderPass* m_pass = nullptr;
		Target m_target;
		bool m_clearColor = false, m_clearDepth = false;
		float m_clear[4]{};
		SDL_GPUGraphicsPipeline* m_bound = nullptr; // (the pass's)

		SDL_GPUShader* m_vs = nullptr;
		SDL_GPUShader* m_ps = nullptr;
		SDL_GPUShader* m_overlayVs = nullptr;
		SDL_GPUShader* m_overlayPs = nullptr;
		SDL_GPUShader* m_postVs = nullptr;
		SDL_GPUShader* m_postPs[3]{}; // the high pass, the blur across, the blur down and recombine
		SDL_GPUGraphicsPipeline* m_postPipelines[3]{};
		void postPass(SDL_GPUTexture* into, uint32_t width, uint32_t height, int stage, SDL_GPUTexture* picture, SDL_GPUTexture* blurred,
			const float (&uniforms)[8]);
		std::map<PipelineKey, SDL_GPUGraphicsPipeline*> m_pipelines;
		SDL_GPUSampler* m_samplers[4]{}; // by scene::TexClamp
		SDL_GPUSampler* m_trilinearSamplers[4]{}; // the same without anisotropy
		uint32_t m_halfTextures = 0; // (TextureGroup bits)
		uint32_t m_samplerGeneration = 0;
		void makeSamplers();
		SDL_GPUSampler* m_linearClamp = nullptr;
		std::shared_ptr<GpuImage> m_white, m_noHeights, m_noPlots;
		SDL_GPUTransferBuffer* m_stage = nullptr; // (stage()'s area, and how much of it is used)
		uint32_t m_stageUsed = 0, m_rowAlign = 1, m_refused = 0;
		Share m_meshVertices, m_meshIndices; // (share()'s buffers with room left)
		const GpuImage* m_ground = nullptr;
		float m_groundCell = 1, m_groundWrap = 0;
		uint32_t m_groundColumns = 0, m_groundRows = 0;
		const GpuImage* m_fog = nullptr;
		float m_fogPlot = 0;
		float m_wasVisible = 0.43f;
		uint32_t m_fogColumns = 0, m_fogRows = 0, m_fogWrap = 0;
		std::map<std::string, std::shared_ptr<GpuImage>> m_textures; // by asset key
		std::shared_ptr<GpuImage> loadImage(const AssetResolver& assets, const AssetLocation& location);

		Camera m_camera, m_frameCamera; // (m_frameCamera: the frame's, kept while an inset draws)
		float m_frame[64]{}; // the frame constants pushed with each pass
		float m_viewProj[16]{};
		float m_globe[4]{};
		bool m_distanceFog = true; // (bendWithGlobe)
		float m_globeMap[4]{};
		bool m_inView = false;        // between beginView and endView
		bool m_fixedLit = false;      // setFixedLights: m_fixedLights hold the lights
		float m_fixedLights[8 * 4 * 2 + 4]{};
		bool m_viewAlphaTwice = false; // ... its blended items' alpha counted twice (beginView)
		ViewLight m_sun{ { -0.567f, 0.434f, -0.700f }, { 0.96f, 0.94f, 0.87f }, { 0.35f, 0.40f, 0.52f } };
		bool m_unitLight = false;     // setUnitLight
		bool m_mechLight = false;     // setMechLight
		Vec3 m_viewEye;

		// Blended items of the current frame, drawn by endFrame.
		struct Deferred
		{
			float distance;
			const GpuModel::Mesh* mesh;
			size_t world;    // into m_deferredWorlds
			size_t material; // into m_deferredMaterials
			Vec3 teamColor;
			bool onGround;
			uint8_t unitLight; // 1 the units' light, 2 a mechanized unit's
		};
		std::vector<Deferred> m_deferred;
		struct ParticleDraw
		{
			const GpuImage* texture = nullptr;
			const GpuImage* glow = nullptr;
			scene::Material material;
			std::vector<scene::Vertex> vertices;
			float distance = 0; // from the eye to its middle
			bool under = false; // under the blended models, whatever its distance
		};
		std::vector<ParticleDraw> m_particleDraws;
		void flushParticles(bool blended);
		std::shared_ptr<GpuBuffer> m_particleVb, m_overlayVb;
		std::vector<std::vector<Affine>> m_deferredWorlds;
		std::vector<scene::Material> m_deferredMaterials;
	};
}
