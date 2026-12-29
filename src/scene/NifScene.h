#pragma once

// Turns a NIF scene graph into a runtime model: a flat node hierarchy with
// local transforms (so animations can drive it), and draw items whose vertices
// stay in their own space. Rigid items follow one node; skinned items carry up
// to four bone influences per vertex. Properties inherited down the graph are
// resolved into one material per item. Renderer-agnostic.

#include "core/Math.h"
#include "nif/NifBlocks.h"
#include "nif/NifFile.h"

#include <cstdint>
#include <span>
#include <string>
#include <unordered_map>
#include <vector>

namespace oc4::scene
{
	struct Vertex
	{
		Vec3 position;
		Vec3 normal;
		Vec2 uv;
		uint32_t color = 0xFFFFFFFF; // RGBA8, R in the low byte
		uint8_t bones[4]{};          // indices into DrawItem::bones
		uint8_t weights[4]{};        // UNORM, sum 255 for skinned vertices
	};

	// Gamebryo blend factors (NiAlphaProperty::AlphaFunction).
	enum class Blend : uint8_t
	{
		One, Zero, SrcColor, InvSrcColor, DestColor, InvDestColor, SrcAlpha, InvSrcAlpha, DestAlpha, InvDestAlpha, SrcAlphaSat
	};

	// Gamebryo test functions (NiAlphaProperty::TestFunction).
	enum class Compare : uint8_t
	{
		Always, Less, Equal, LessEqual, Greater, NotEqual, GreaterEqual, Never
	};

	enum class Cull : uint8_t
	{
		Back, Front, None
	};

	// NiTexturingProperty map transform. Gamebryo's 3ds Max method:
	// uv' = (uv - translation - center) * tiling + center (rotation about center).
	struct UvTransform
	{
		Vec2 translation;
		Vec2 tiling{ 1, 1 };
		float rotation = 0;
		Vec2 center{ 0.5f, 0.5f };
		uint32_t method = 1;   // 0 Maya (deprecated), 1 Max, 2 Maya
		bool enabled = false;

		Vec2 apply(Vec2 uv) const;
	};

	// TexDesc clamp modes.
	enum class TexClamp : uint8_t
	{
		ClampClamp = 0, ClampWrap = 1, WrapClamp = 2, WrapWrap = 3
	};

	struct Material
	{
		nif::Color3 ambient{ 1, 1, 1 };
		nif::Color3 diffuse{ 1, 1, 1 };
		nif::Color3 emissive{ 0, 0, 0 };
		float alpha = 1;
		// Set by animation (NiAlphaController): the item fades even without an alpha property.
		bool alphaAnimated = false;

		std::string baseTexture; // as referenced by the model; empty = untextured
		size_t baseSlot = 0;     // TexSlot the base texture came from (mech units: detail)
		UvTransform baseUv;
		TexClamp baseClamp = TexClamp::WrapWrap;
		// The base map's NiTexturingProperty filter mode: 2 trilinear, 6 anisotropic (Gamebryo's
		// TexFilterMode).
		uint32_t baseFilter = 2;
		// Civ4 units put a "TeamColor" placeholder in the base slot and the real
		// texture in decal 0; the decal's alpha reveals the player colour. Mech
		// units put a damage atlas there instead, windowed by animated UVs.
		bool baseIsTeamColor = false;
		// Mech units (TCiv4Mech* shaders, Civ4Mech.fx): the base map is the detail slot's, and its
		// alpha shows the player colour under it (BlendTextureAlpha with the team colour); opaque.
		bool mechTeamColor = false;
		// TCiv4SkinningGloss, TCiv4MechShaderGloss: the environment map (the glow slot) through
		// the gloss map, added to the lit colour (Civ4SkinningTeamColor.fx, Civ4Mech.fx).
		bool envGloss = false;
		// A NiTextureEffect environment map on the mesh's node (sphere mapped): envMap added to
		// the lit colour, through glossMap where the mesh has a gloss map (the ICBM's metal).
		bool envSphere = false;
		int envNode = -1; // the effect's own node: the map turns with it
		std::string glossMap;
		// The gloss map's coordinates where it has a set of its own (the rice's water mask lies in
		// another part of its picture): 2x3 rows from the mesh's base coordinates.
		bool glossUvOwn = false;
		float glossUv[2][3] = { { 1, 0, 0 }, { 0, 1, 0 } };
		bool mechUnlit = false; // TCiv4MechNonShader: fixed-function stages that never take the lighting
		// The glow map of a particle system, or of a mesh without a shader: light of its own, added to
		// the coloured base map (the flames' light on the smoke over a burning wreck; the gems' own
		// picture again).
		std::string glowTexture;
		std::string decalTexture;
		UvTransform decalUv;
		TexClamp decalClamp = TexClamp::WrapWrap;
		size_t decalSlot = nif::kTexDecal0; // TexSlot the decal came from (its animated coordinates')
		bool decalMultiplies = false;       // ... the dark map, the base's colour times its, not laid over it
		// The decal's coordinates where it has a set of its own that is the base set moved, turned or
		// stretched: 2x3 rows from the base set's. Used where decalUvOwn says so (a model's landscape).
		bool decalUvFits = false, decalUvOwn = false;
		float decalOwnUv[2][3] = { { 1, 0, 0 }, { 0, 1, 0 } };
		// The dark map (slot 1), kept for a model's landscape: the cloud shadows on its grass.
		std::string darkTexture;
		UvTransform darkUv;
		TexClamp darkClamp = TexClamp::WrapWrap;
		// The leaders' shader's maps (TLeaderheadShader*: the texturing property's shader maps,
		// Civ4LeaderheadShader.fx's order): the sphere map reflected, the tangent space normals,
		// the specular intensity (its red: the shininess too), the reflection's mask.
		std::string envMap, normalMap, specularMap, envMask;

		bool alphaBlend = false;
		Blend srcBlend = Blend::SrcAlpha;
		Blend dstBlend = Blend::InvSrcAlpha;
		bool alphaTest = false;
		Compare alphaFunc = Compare::Greater;
		uint8_t alphaRef = 0;

		bool zTest = true;
		bool zWrite = true;
		// With zTest off, its depth written all the same (D3D9's ZENABLE with ZFUNC_ALWAYS; SDL's GPU
		// API writes no depth with the test off, so the test stays on and always passes).
		bool zWriteUntested = false;
		// Blended, and its depth written all the same (the leaders' shader: what it draws hides
		// what comes after it, its see-through parts too).
		bool blendWritesDepth = false;
		bool zWriteFile = true; // what the file says of writing depth, for an additive layer too (zWrite: never)
		// Blended, but drawn where its model has it, not sorted by distance with the scene's
		// other blended things (Gamebryo's alpha property's "no sorter", or no such property).
		bool blendUnsorted = false;
		bool decalIsLayer = false; // blended: its decal a second layer over it, as see-through as itself
		// The alpha property's "no sorter" (Gamebryo draws such a blended mesh where its model has
		// it, not sorted by distance with the rest).
		bool alphaNoSorter = false;
		Cull cull = Cull::Back;

		// NiVertexColorProperty: 0 ignore, 1 emissive, 2 ambient+diffuse
		uint32_t vertexColorMode = 0;
		// Its alpha is the vertex colours' alone, not the material's or its animation's.
		bool vertexAlpha = false;
		// 0: emissive only (unlit), 1: emissive + ambient + diffuse
		uint32_t lightingMode = 1;

		std::string shaderName;

		// A forest piece's trees not drawn (DrawItem::trees): tree i by bit i - 1.
		uint32_t treesCut = 0;

		// The whole draw takes the fog of war of this one point of the map (x, y), not each
		// pixel its own: a yield symbol, its plot's.
		bool fogAtPoint = false;
		float fogPoint[2] = { 0, 0 };
	};

	struct Node
	{
		std::string name;
		int parent = -1; // parents always precede children
		Affine local;    // bind (file) transform
		bool hidden = false; // APP_CULLED flag in the file; animations may toggle it
		nif::Ref block = nif::kNoRef;
		int billboard = -1; // an NiBillboardNode's mode (its low three bits), turned to the camera as it is drawn
	};

	struct DrawItem
	{
		std::string nodeName;
		int node = -1; // rigid items: placed by this node's world transform
		std::vector<Vertex> vertices;
		std::vector<uint32_t> indices;
		Material material;
		// Nodes the material / texturing properties are attached to; animation
		// channels address properties through these nodes.
		int materialOwner = -1;
		int texturingOwner = -1;

		// Skinned items: world = sum(weight * world(bones[i]) * skinToBone[i]) * v
		bool skinned = false;
		std::vector<int> bones;
		std::vector<Affine> skinToBone;

		Bounds bindBounds; // world space, bind pose

		// Laid on the terrain where it stands ("ContourGeometry" / "ContourGeometryUseZ" text on it
		// or a node over it: the original's ContourShader.fx adds the ground's height to its
		// heights): a mine's ground patch, a resource's piles.
		bool contour = false;
		// "ContourGeometryUseZ": a thing with a height of its own standing on the terrain (a
		// fence, a cabin), not a flat patch on it (a shadow, rubble).
		bool contourUseZ = false;

		// A forest piece: where its trees stand (its node's space), tree i (the red of its
		// vertices' colour) at [i - 1]; not a number where there is none.
		std::vector<nif::Vec2> trees;
	};

	// A particle system (NiParticleSystem) as its emitter, modifiers and controllers have it:
	// what it takes to run it (render::Particles) and draw it (quads facing the camera, in its
	// material). Times are seconds, angles radians, sizes the model's units.
	struct ParticleSystem
	{
		std::string nodeName;
		int node = -1;           // its own node (where it is placed; its particles' frame unless worldSpace)
		Material material;
		bool worldSpace = true;  // the particles stay where they were born (else they go with the node)
		size_t maxParticles = 64;
		// The emitter: its shape, centred on its emitter object's node (or the system's).
		enum class Shape : uint8_t
		{
			Point, Box, Sphere, Cylinder
		};
		Shape shape = Shape::Point;
		int emitterNode = -1;
		Vec3 size;               // box: width, height, depth; sphere: radius (x); cylinder: radius (x), height (y)
		float speed = 0, speedVariation = 0;
		float declination = 0, declinationVariation = 0; // from the emitter's z axis
		float planarAngle = 0, planarAngleVariation = 0; // round it
		nif::Color4 color{ 1, 1, 1, 1 };
		float radius = 1, radiusVariation = 0;
		float lifeSpan = 1, lifeSpanVariation = 0;
		// Its emitter controller: particles born a second (keys over its time, else the value),
		// whether it emits (keys, else on); its time runs start..stop, looping or not.
		float birthRate = 0;
		nif::KeyGroup<float> birthRateKeys;
		nif::KeyGroup<uint8_t> activeKeys;
		float start = 0, stop = 0, frequency = 1;
		bool loop = true;
		// Modifiers: growing in and fading out (seconds of a particle's age), its colour over
		// its life (key times: parts of it), its spin, the pulls on it.
		float growTime = 0, fadeTime = 0;
		nif::KeyGroup<nif::Color4> colorKeys;
		bool spins = false;
		float spinSpeed = 0, spinSpeedVariation = 0, spinAngle = 0, spinAngleVariation = 0;
		bool spinRandomSign = false;
		struct Gravity
		{
			int node = -1;   // the gravity object (its axis is in its frame; a point force pulls to it)
			Vec3 axis{ 0, 0, 1 };
			float decay = 0, strength = 0;
			bool point = false;
			float turbulence = 0; // how hard its particles are pushed about at random
		};
		std::vector<Gravity> gravity;
		// Its material's alpha and emissive colour over the system's time (its NiAlphaController and
		// NiMaterialColorController: the fireworks' glow dims, their sparks redden), one for all its
		// particles. No keys: the material's own.
		template <typename T> struct Track
		{
			nif::KeyGroup<T> keys;
			float start = 0, stop = 0, frequency = 1;
			bool loop = true;
		};
		Track<float> alpha;
		Track<nif::Vec3> emissive;
	};

	struct Model
	{
		std::vector<Node> nodes;
		std::unordered_map<std::string, std::vector<int>> nodesByName; // duplicates in graph order
		// Per node (or empty): never shown, whatever an animation says. The nodes a model's attach
		// point holds of its own once an attachable stands there (see MapView's resolveAttachments).
		std::vector<uint8_t> replaced;
		std::vector<DrawItem> items;
		Bounds bounds; // bind pose
		// The shapes that only say where trees go ("CutTree" in their extra data, never drawn):
		// their node and their bounding sphere (the data's centre and radius).
		struct CutShape { int node = -1; Vec3 center; float radius = 0; bool hidden = false; };
		std::vector<CutShape> cutShapes;
		size_t hiddenNodes = 0;
		size_t particleSystems = 0;
		std::vector<ParticleSystem> particles;
		std::vector<std::string> warnings;

		std::vector<Affine> bindLocals() const;
		std::vector<uint8_t> bindHidden() const;
		// World transforms for the given local transforms (one per node).
		std::vector<Affine> worldTransforms(std::span<const Affine> locals) const;
		// A node is visible when neither it nor any ancestor is hidden.
		std::vector<uint8_t> visibility(std::span<const uint8_t> hidden) const;
		// Accepts Gamebryo's "name@#N" form for the N-th (0-based) node sharing a name.
		int findNode(std::string_view name) const;
	};

	Model buildModel(const nif::File& file);

	// Cuts the item's triangles in four at their edges' middles, at most `times` times over, until
	// no edge is longer than `edge`: the same picture, with points enough to follow the terrain.
	void subdivide(DrawItem& item, float edge, int times);
}
