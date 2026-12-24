#include "scene/NifScene.h"

#include "nif/NifBlocks.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <charconv>
#include <cmath>
#include <cstring>
#include <format>
#include <map>

namespace oc4::scene
{
	std::vector<Affine> Model::bindLocals() const
	{
		std::vector<Affine> out;
		out.reserve(nodes.size());
		for (const auto& n : nodes)
			out.push_back(n.local);
		return out;
	}

	Vec2 UvTransform::apply(Vec2 uv) const
	{
		if (!enabled)
			return uv;
		// Max's transform works in 3ds Max's texture space, where V goes up: the file's V
		// flipped (a ship's damage atlas moves along U by +0.5 to its lightly damaged left half;
		// a flag's medallions along V by -0.2 a row, up the strip from its empty bottom row).
		const bool max = method == 1;
		if (max)
			uv.y = 1 - uv.y;
		Vec2 p;
		if (max)
			p = { (uv.x - translation.x - center.x) * tiling.x, (uv.y - translation.y - center.y) * tiling.y };
		else
			p = { (uv.x - center.x) * tiling.x + translation.x, (uv.y - center.y) * tiling.y + translation.y };
		if (rotation != 0)
		{
			const float c = std::cos(rotation), s = std::sin(rotation);
			p = { p.x * c - p.y * s, p.x * s + p.y * c };
		}
		p = { p.x + center.x, p.y + center.y };
		return max ? Vec2{ p.x, 1 - p.y } : p;
	}

	std::vector<uint8_t> Model::bindHidden() const
	{
		std::vector<uint8_t> out;
		out.reserve(nodes.size());
		for (const auto& n : nodes)
			out.push_back(n.hidden ? 1 : 0);
		return out;
	}

	std::vector<uint8_t> Model::visibility(std::span<const uint8_t> hidden) const
	{
		std::vector<uint8_t> visible(nodes.size());
		for (size_t i = 0; i < nodes.size(); ++i)
			visible[i] = !hidden[i] && !(i < replaced.size() && replaced[i]) && (nodes[i].parent < 0 || visible[size_t(nodes[i].parent)]);
		return visible;
	}

	std::vector<Affine> Model::worldTransforms(std::span<const Affine> locals) const
	{
		std::vector<Affine> world(nodes.size());
		for (size_t i = 0; i < nodes.size(); ++i)
			world[i] = nodes[i].parent < 0 ? locals[i] : world[size_t(nodes[i].parent)] * locals[i];
		return world;
	}

	int Model::findNode(std::string_view name) const
	{
		// Exporters write duplicate names as "name@#N" into the NIF itself, so try the exact name first.
		if (const auto it = nodesByName.find(std::string(name)); it != nodesByName.end())
			return it->second.front();
		const size_t at = name.rfind("@#");
		if (at == std::string_view::npos)
			return -1;
		size_t index = 0;
		std::from_chars(name.data() + at + 2, name.data() + name.size(), index);
		const auto it = nodesByName.find(std::string(name.substr(0, at)));
		if (it == nodesByName.end() || index >= it->second.size())
			return -1;
		return it->second[index];
	}

	namespace
	{
		using namespace nif;

		uint8_t toByte(float v) { return static_cast<uint8_t>(std::clamp(v, 0.0f, 1.0f) * 255.0f + 0.5f); }

		uint32_t packColor(const Color4& c)
		{
			return uint32_t(toByte(c.r)) | (uint32_t(toByte(c.g)) << 8) | (uint32_t(toByte(c.b)) << 16) | (uint32_t(toByte(c.a)) << 24);
		}

		Affine toAffine(const Transform& t) { return { t.rotation, t.translation, t.scale }; }

		scene::UvTransform toUv(const TexDesc& d)
		{
			scene::UvTransform t;
			t.enabled = d.hasTransform;
			t.translation = d.translation;
			t.tiling = d.tiling;
			t.rotation = d.rotation;
			t.center = d.center;
			t.method = d.transformMethod;
			return t;
		}

		// Properties are inherited down the graph; a child's property replaces the
		// parent's property of the same type.
		struct PropertyState
		{
			const NiMaterialProperty* material = nullptr;
			const NiTexturingProperty* texturing = nullptr;
			const NiAlphaProperty* alpha = nullptr;
			const NiVertexColorProperty* vertexColor = nullptr;
			const NiZBufferProperty* zbuffer = nullptr;
			const NiStencilProperty* stencil = nullptr;
			int materialOwner = -1, texturingOwner = -1;
			bool contour = false; // under (or on) an object marked "ContourGeometry..."
			bool contourUseZ = false; // ... "ContourGeometryUseZ"
			const NiTextureEffect* envEffect = nullptr; // a node's environment map: on all under it
			int envNode = -1;                           // ... and the effect's node

			void apply(const File& f, const std::vector<Ref>& props, int node)
			{
				for (const Ref ref : props)
				{
					if (assign(f, ref, material))
						materialOwner = node;
					else if (assign(f, ref, texturing))
						texturingOwner = node;
					else
						assign(f, ref, alpha) || assign(f, ref, vertexColor) || assign(f, ref, zbuffer) || assign(f, ref, stencil);
				}
			}

			template <class T>
			static bool assign(const File& f, Ref ref, const T*& slot)
			{
				if (const auto* p = f.get<T>(ref))
				{
					slot = p;
					return true;
				}
				return false;
			}
		};

		class Builder
		{
		public:
			explicit Builder(const File& f) : m_file(f) {}

			Model run()
			{
				for (const Ref root : m_file.roots)
					addNodes(root, -1);
				m_bindWorld = m_model.worldTransforms(m_model.bindLocals());
				for (const Ref root : m_file.roots)
					visit(root, PropertyState{});
				const auto visible = m_model.visibility(m_model.bindHidden());
				for (const auto& item : m_model.items)
					if (!item.bindBounds.empty() && visible[size_t(item.node)])
					{
						m_model.bounds.add(item.bindBounds.min);
						m_model.bounds.add(item.bindBounds.max);
					}
				return std::move(m_model);
			}

		private:
			// Every NiAVObject becomes a node so bones, attachment points and
			// geometry can all be animated by name.
			void addNodes(Ref ref, int parent)
			{
				const auto* obj = m_file.get<NiAVObject>(ref);
				if (!obj || m_nodeOf.contains(ref))
					return;
				const int index = int(m_model.nodes.size());
				m_model.nodes.push_back({ obj->name, parent, { obj->rotation, obj->translation, obj->scale }, obj->hidden(), ref });
				if (const auto* bb = dynamic_cast<const NiBillboardNode*>(obj))
					m_model.nodes.back().billboard = bb->billboardMode & 7;
				m_model.nodesByName[obj->name].push_back(index);
				m_nodeOf[ref] = index;
				if (const auto* node = dynamic_cast<const NiNode*>(obj))
					for (const Ref child : node->children)
						addNodes(child, index);
			}

			// Hidden subtrees are built too: visibility controllers can reveal them.
			void visit(Ref ref, PropertyState props)
			{
				const auto* obj = m_file.get<NiAVObject>(ref);
				if (!obj)
					return;
				if (obj->hidden())
					++m_model.hiddenNodes;
				props.apply(m_file, obj->properties, m_nodeOf.at(ref));
				for (const Ref e : obj->extraData)
					if (const auto* s = m_file.get<NiStringExtraData>(e); s && s->value.starts_with("ContourGeometry"))
					{
						props.contour = true;
						props.contourUseZ = s->value.starts_with("ContourGeometryUseZ");
					}

				if (const auto* ps = dynamic_cast<const NiParticleSystem*>(obj))
				{
					++m_model.particleSystems;
					addParticles(ref, *ps, props);
					return;
				}
				if (const auto* geom = dynamic_cast<const NiGeometry*>(obj))
				{
					// (the shape a building clears the forest under, "CutTree": the engine's, never drawn)
					for (const Ref e : obj->extraData)
						if (const auto* s = m_file.get<NiStringExtraData>(e); s && s->value.starts_with("CutTree"))
						{
							if (const auto* data = m_file.get<NiGeometryData>(geom->data); data && data->radius > 0)
								m_model.cutShapes.push_back({ m_nodeOf.at(ref), data->center, data->radius, obj->hidden() });
							return;
						}
					addGeometry(ref, *geom, props);
					return;
				}
				if (const auto* node = dynamic_cast<const NiNode*>(obj))
				{
					// (texture type 2: an environment map; coordinates 2: a sphere map)
					for (const Ref e : node->effects)
						if (const auto* effect = m_file.get<NiTextureEffect>(e); effect && effect->switchState && effect->textureType == 2 && effect->coordGenType == 2)
							props.envEffect = effect, props.envNode = m_nodeOf.contains(e) ? m_nodeOf.at(e) : -1;
					for (const Ref child : node->children)
						visit(child, props);
				}
			}

			// A particle system: its emitter, modifiers and emitter controller (their fields in the
			// order NifBlocks reads them: a modifier's order and active first).
			void addParticles(Ref ref, const NiParticleSystem& ps, const PropertyState& props)
			{
				ParticleSystem p;
				p.nodeName = ps.name;
				p.node = m_nodeOf.at(ref);
				uint32_t uvSet = 0;
				p.material = makeMaterial(ps, props, uvSet);
				if (props.texturing && props.texturing->maps[kTexGlow])
					if (const auto* src = m_file.get<NiSourceTexture>(props.texturing->maps[kTexGlow]->source); src && named(*src))
						p.material.glowTexture = src->fileName;
				p.worldSpace = ps.worldSpace;
				if (const auto* data = m_file.get<NiPSysData>(ps.data))
					p.maxParticles = std::clamp<size_t>(data->numVertices, 1, 2000);
				const auto node = [&](Ref r) {
					const auto it = m_nodeOf.find(r);
					return it == m_nodeOf.end() ? -1 : it->second;
				};
				bool hasEmitter = false;
				for (const Ref mref : ps.modifiers)
				{
					const auto* o = m_file.get<NiPSysObject>(mref);
					if (!o || mref < 0)
						continue;
					const std::string& type = m_file.typeOf(mref);
					const auto& v = o->params;
					const auto at = [&](size_t i) { return i < v.size() ? v[i] : 0.0f; };
					const bool active = at(1) != 0;
					if (!active)
						continue;
					if (type == "NiPSysBoxEmitter" || type == "NiPSysSphereEmitter" || type == "NiPSysCylinderEmitter")
					{
						hasEmitter = true;
						p.shape = type == "NiPSysBoxEmitter" ? ParticleSystem::Shape::Box
							: type == "NiPSysSphereEmitter" ? ParticleSystem::Shape::Sphere : ParticleSystem::Shape::Cylinder;
						p.speed = at(2), p.speedVariation = at(3);
						p.declination = at(4), p.declinationVariation = at(5);
						p.planarAngle = at(6), p.planarAngleVariation = at(7);
						p.color = { at(8), at(9), at(10), at(11) };
						p.radius = at(12), p.radiusVariation = at(13);
						p.lifeSpan = at(14), p.lifeSpanVariation = at(15);
						p.size = { at(16), at(17), at(18) };
						p.emitterNode = o->refs.size() > 1 ? node(o->refs[1]) : -1;
					}
					else if (type == "NiPSysGrowFadeModifier")
						p.growTime = at(2), p.fadeTime = at(4);
					else if (type == "NiPSysColorModifier")
					{
						if (o->refs.size() > 1)
							if (const auto* c = m_file.get<NiColorData>(o->refs[1]))
								p.colorKeys = c->data;
					}
					else if (type == "NiPSysRotationModifier")
					{
						p.spins = true;
						p.spinSpeed = at(2), p.spinSpeedVariation = at(3), p.spinAngle = at(4), p.spinAngleVariation = at(5);
						p.spinRandomSign = at(6) != 0;
					}
					else if (type == "NiPSysGravityModifier")
					{
						ParticleSystem::Gravity g;
						g.node = o->refs.size() > 1 ? node(o->refs[1]) : -1;
						g.axis = { at(2), at(3), at(4) };
						g.decay = at(5), g.strength = at(6);
						g.point = at(7) == 1;
						g.turbulence = at(8); // (at(9), its scale, 0.02 in the one effect where it shows: not used)
						p.gravity.push_back(g);
					}
				}
				if (!hasEmitter)
					return; // (a mesh emitter, or none: not drawn)
				// The emitter controller among the system's controllers: how many are born, when.
				for (Ref c = ps.controller; c >= 0;)
				{
					const auto* o = m_file.get<NiPSysObject>(c);
					if (!o)
						break;
					if (m_file.typeOf(c) == "NiPSysEmitterCtlr")
					{
						p.start = o->startTime, p.stop = o->stopTime, p.frequency = o->frequency > 0 ? o->frequency : 1;
						p.loop = ((o->flags >> 1) & 3) != 2; // (cycle: loop, reverse; clamp)
						if (!o->refs.empty())
							if (const auto* fi = m_file.get<NiFloatInterpolator>(o->refs[0]))
							{
								p.birthRate = std::isfinite(fi->value) && std::abs(fi->value) < 1e30f ? fi->value : 0.0f;
								if (const auto* d = m_file.get<NiFloatData>(fi->data))
									p.birthRateKeys = d->data;
							}
						if (o->refs.size() > 1)
							if (const auto* bi = m_file.get<NiBoolInterpolator>(o->refs[1]))
								if (const auto* d = m_file.get<NiBoolData>(bi->data))
									p.activeKeys = d->data;
						// (older files: the rate's and the on/off keys in its data, NiPSysEmitterCtlrData)
						if (o->refs.size() > 1 && o->refs[1] >= 0 && m_file.typeOf(o->refs[1]) == "NiPSysEmitterCtlrData")
							if (const auto* d = m_file.get<NiPSysObject>(o->refs[1]))
							{
								const auto& v = d->params;
								size_t i = 0;
								const auto next = [&] { return i < v.size() ? v[i++] : 0.0f; };
								for (size_t n = size_t(next()); n > 0 && i + 1 < v.size(); --n)
								{
									nif::Key<float> k;
									k.time = next(), k.value = next();
									p.birthRateKeys.keys.push_back(k);
								}
								p.birthRateKeys.interpolation = nif::KeyType::Linear;
								for (size_t n = size_t(next()); n > 0 && i + 1 < v.size(); --n)
								{
									nif::Key<uint8_t> k;
									k.time = next(), k.value = next() != 0;
									p.activeKeys.keys.push_back(k);
								}
							}
					}
					c = o->nextController;
				}
				// The material's controllers: its alpha's and its emissive colour's keys.
				if (props.material)
					for (Ref c = props.material->controller; c >= 0;)
					{
						const auto* o = m_file.get<NiSingleInterpController>(c);
						if (!o)
							break;
						const auto timed = [&](auto& track) {
							track.start = o->startTime, track.stop = o->stopTime;
							track.frequency = o->frequency > 0 ? o->frequency : 1;
							track.loop = ((o->flags >> 1) & 3) != 2; // (cycle: loop, reverse; clamp)
						};
						const std::string& type = m_file.typeOf(c);
						if (type == "NiAlphaController")
						{
							Ref keys = o->data;
							if (const auto* fi = m_file.get<NiFloatInterpolator>(o->interpolator))
								keys = fi->data;
							if (const auto* d = m_file.get<NiFloatData>(keys))
								p.alpha.keys = d->data, timed(p.alpha);
						}
						else if (type == "NiMaterialColorController" && o->targetColor == 3) // (3: emissive)
						{
							Ref keys = o->data;
							if (const auto* pi = m_file.get<NiPoint3Interpolator>(o->interpolator))
								keys = pi->data;
							if (const auto* d = m_file.get<NiPosData>(keys))
								p.emissive.keys = d->data, timed(p.emissive);
						}
						c = o->nextController;
					}
				m_model.particles.push_back(std::move(p));
			}

			// A texture by its name: an external one, or an internal one by the name it has (the
			// leaderheads' are in their NIFs and beside them).
			static bool named(const NiSourceTexture& src) { return !src.fileName.empty(); }

			// A forest piece: its text holds "OFFSETCOUNT = n", and the red of its vertices' colour
			// numbers its trees (that text's "OFFSETi = x,y" lines are not always in that order).
			const NiStringExtraData* treeText(const NiGeometry& geom) const
			{
				for (const Ref e : geom.extraData)
					if (const auto* s = m_file.get<NiStringExtraData>(e); s && s->value.contains("OFFSETCOUNT"))
						return s;
				return nullptr;
			}

			// Where each tree of a forest piece stands: the middle of its vertices (tree i at
			// [i - 1], the first 32; none: not a number).
			static std::vector<Vec2> treePositions(const std::vector<Vertex>& vertices)
			{
				std::array<double, 32> x{}, y{}, n{};
				for (const Vertex& v : vertices)
					if (const uint32_t tree = v.color & 0xFF; tree >= 1 && tree <= 32)
					{
						x[tree - 1] += v.position.x;
						y[tree - 1] += v.position.y;
						n[tree - 1] += 1;
					}
				std::vector<Vec2> trees;
				for (size_t t = 0; t < 32; ++t)
					if (n[t] > 0)
					{
						trees.resize(t + 1, Vec2{ std::nanf(""), std::nanf("") });
						trees[t] = { float(x[t] / n[t]), float(y[t] / n[t]) };
					}
				return trees;
			}

			Material makeMaterial(const NiGeometry& geom, const PropertyState& p, uint32_t& uvSet)
			{
				Material m;
				m.shaderName = geom.shaderName;
				if (p.material)
				{
					m.ambient = p.material->ambient;
					m.diffuse = p.material->diffuse;
					m.emissive = p.material->emissive;
					m.alpha = p.material->alpha;
				}
				// Civ4 mech units (TCiv4Mech* shaders) take their colour texture from the detail
				// slot (Civ4Mech.fx: BaseMap is NTM "detail"), even where the base slot holds
				// another map (the trireme's Trireme_256_Alpha.dds, which the shader leaves unused).
				const bool mech = m.shaderName.starts_with("TCiv4Mech");
				const size_t baseSlot = p.texturing && (mech || !p.texturing->maps[kTexBase]) && p.texturing->maps[kTexDetail] ? kTexDetail : kTexBase;
				m.mechTeamColor = mech && baseSlot == kTexDetail;
				// Its NonShader technique (every unit's: trireme, galley, frigate, destroyer, battleship,
				// tank, gunship) is fixed-function: stage 0 blends the texture over the team colour
				// (BlendTextureAlpha of Texture and TFactor), stage 1 the decal over that, and no stage
				// takes the vertex lighting (Civ4Mech.fx), so the model is drawn unlit.
				m.mechUnlit = m.mechTeamColor && m.shaderName == "TCiv4MechNonShader";
				// The units' shader models (an art define's SHADERNIF), as Civ4SkinningTeamColor.fx
				// draws them: TCiv4Skinning and TCiv4SkinningGloss put the player's colour under the
				// base map's alpha (lerp(f3TeamColor, base.rgb, base.a)) and are opaque;
				// TCiv4SkinningNoTeamColor keeps the base map and its alpha.
				const bool skinTeam = m.shaderName == "TCiv4Skinning" || m.shaderName == "TCiv4SkinningGloss";
				// Lit by the units' light alone (ComputeCiv4UnitLighting / ComputeCiv4MechLighting:
				// N.L * diffuse + ambient): no material colours, no vertex colours.
				const bool shaderLit = m.shaderName.starts_with("TCiv4Skinning") || m.shaderName.starts_with("TCiv4MechShader");
				const bool gloss = m.shaderName == "TCiv4SkinningGloss" || m.shaderName == "TCiv4MechShaderGloss";
				if (p.texturing && p.texturing->maps[baseSlot])
				{
					const TexDesc& baseDesc = *p.texturing->maps[baseSlot];
					uvSet = baseDesc.uvSet;
					m.baseSlot = baseSlot;
					m.baseUv = toUv(baseDesc);
					m.baseClamp = static_cast<TexClamp>(std::min<uint32_t>(baseDesc.clampMode, 3));
					m.baseFilter = baseDesc.filterMode;
					if (const auto* src = m_file.get<NiSourceTexture>(baseDesc.source); src && named(*src))
					{
						m.baseTexture = src->fileName;
						std::string lower = src->fileName;
						for (char& c : lower)
							c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
						m.baseIsTeamColor = lower.starts_with("teamcolor");
					}
				}
				if (skinTeam && !m.baseTexture.empty() && !m.baseIsTeamColor)
					m.mechTeamColor = true;
				if (gloss && p.texturing && p.texturing->maps[kTexGloss] && p.texturing->maps[kTexGlow])
				{
					const auto* g = m_file.get<NiSourceTexture>(p.texturing->maps[kTexGloss]->source);
					const auto* e = m_file.get<NiSourceTexture>(p.texturing->maps[kTexGlow]->source);
					if (g && e && named(*g) && named(*e))
					{
						m.glossMap = g->fileName;
						m.envMap = e->fileName;
						m.envGloss = true;
					}
				}
				if (p.texturing && p.texturing->maps[kTexDecal0])
				{
					const TexDesc& decal = *p.texturing->maps[kTexDecal0];
					if (const auto* src = m_file.get<NiSourceTexture>(decal.source); src && named(*src))
					{
						m.decalTexture = src->fileName;
						m.decalUv = toUv(decal);
						m.decalClamp = static_cast<TexClamp>(std::min<uint32_t>(decal.clampMode, 3));
						// A vertex keeps one set of coordinates. Over the team colour (one colour,
						// any coordinates) it is the decal's: the work boat's hull
						// (Workboat_Ancient.nif) has TeamColor.bmp on set 0 and its picture as the
						// decal on set 1; on set 0 the picture came out wrong and the hull all
						// team colour, where in Wine it is red and white.
						if (m.baseIsTeamColor)
							uvSet = decal.uvSet;
					}
				}
				if (p.texturing && p.texturing->maps[kTexDark] && p.texturing->maps[kTexDark]->uvSet == uvSet)
					if (const auto* src = m_file.get<NiSourceTexture>(p.texturing->maps[kTexDark]->source); src && named(*src))
					{
						m.darkTexture = src->fileName;
						m.darkUv = toUv(*p.texturing->maps[kTexDark]);
						m.darkClamp = static_cast<TexClamp>(std::min<uint32_t>(p.texturing->maps[kTexDark]->clampMode, 3));
					}
				if (p.texturing && m.shaderName.empty() && p.texturing->maps[kTexGlow])
					if (const auto* src = m_file.get<NiSourceTexture>(p.texturing->maps[kTexGlow]->source); src && named(*src))
						m.glowTexture = src->fileName;
				// A node's environment map (NiTextureEffect) on a mesh without a shader: added to the
				// lit, textured colour, through the mesh's gloss map where it has one.
				if (p.envEffect && m.shaderName.empty())
					if (const auto* e = m_file.get<NiSourceTexture>(p.envEffect->sourceTexture); e && named(*e))
					{
						m.envMap = e->fileName;
						m.envSphere = true;
						m.envNode = p.envNode;
						if (p.texturing && p.texturing->maps[kTexGloss])
							if (const auto* g = m_file.get<NiSourceTexture>(p.texturing->maps[kTexGloss]->source); g && named(*g))
								m.glossMap = g->fileName;
					}
				if (p.texturing && m.shaderName.starts_with("TLeaderheadShader"))
					for (size_t s = 0; s < p.texturing->shaderMaps.size() && s < 4; ++s)
						if (const auto& sm = p.texturing->shaderMaps[s]; sm.map)
							if (const auto* src = m_file.get<NiSourceTexture>(sm.map->source); src && named(*src))
								(s == 0 ? m.envMap : s == 1 ? m.normalMap : s == 2 ? m.specularMap : m.envMask) = src->fileName;
				if (p.alpha)
				{
					m.alphaBlend = p.alpha->blendEnabled();
					m.srcBlend = static_cast<Blend>(std::min<uint32_t>(p.alpha->srcBlend(), 10));
					m.dstBlend = static_cast<Blend>(std::min<uint32_t>(p.alpha->dstBlend(), 10));
					m.alphaTest = p.alpha->testEnabled();
					m.alphaFunc = static_cast<Compare>(p.alpha->testFunc());
					m.alphaRef = p.alpha->threshold;
					m.alphaNoSorter = p.alpha->noSorter();
				}
				// A forest piece numbers each tree's vertices in the red of their colour (green and
				// blue 1): no colour, the game's trees keep the texture's own.
				if (p.vertexColor && !treeText(geom))
				{
					m.vertexColorMode = p.vertexColor->vertexMode;
					m.lightingMode = p.vertexColor->lightingMode;
				}
				if (shaderLit)
				{
					m.ambient = m.diffuse = { 1, 1, 1 };
					m.emissive = { 0, 0, 0 };
					m.vertexColorMode = 0;
					m.lightingMode = 1;
				}
				// (a texture that replaces the colour, Gamebryo's APPLY_REPLACE: no light on it. In the
				// files: the bananas, Banana.nif; seen in Wine, bright yellow)
				if (p.texturing && p.texturing->applyMode == 0 && m.shaderName.empty())
				{
					m.emissive = { 1, 1, 1 };
					m.ambient = m.diffuse = { 0, 0, 0 };
					m.vertexColorMode = 0;
					m.lightingMode = 1;
				}
				if (p.zbuffer)
				{
					m.zTest = p.zbuffer->testEnabled();
					m.zWrite = m.zWriteFile = p.zbuffer->writeEnabled();
				}
				// An additive layer (One, One: the rivers' rapids, glows) only adds light, in any
				// order: its depth would hide what is drawn under it after it (a river's water, the
				// sea at its mouth), as the blended meshes go by their distance from the eye.
				if (m.alphaBlend && m.srcBlend == Blend::One && m.dstBlend == Blend::One)
					m.zWrite = false;
				if (p.stencil)
					m.cull = p.stencil->drawMode == 3 ? Cull::None : p.stencil->drawMode == 2 ? Cull::Front : Cull::Back;
				// The leaders' shaders (TLeaderheadShader*) set their own state, whatever the
				// properties say (Civ4LeaderheadShader.fx's pass): every mesh blended by its colour
				// map's alpha (SrcAlpha, InvSrcAlpha), no alpha test, depth tested and written (Pacal's
				// face has the property's "no depth writes", and drawn so its lips and teeth showed
				// through it). Their skin's alpha is 1; brows, beards and fringes fade into it (Zara
				// Yaqob's "zara_hair", Louis XIV's "hair_jobber"). Which order they go in is still the
				// alpha property's: as the model has them (its "no sorter", or none), or sorted by
				// distance with the rest.
				if (m.shaderName.starts_with("TLeaderheadShader"))
				{
					m.blendUnsorted = !(m.alphaBlend && !p.alpha->noSorter());
					m.alphaBlend = true;
					m.srcBlend = Blend::SrcAlpha;
					m.dstBlend = Blend::InvSrcAlpha;
					m.alphaTest = false;
					m.zTest = m.zWrite = true;
					m.blendWritesDepth = true;
				}
				return m;
			}

			// Keeps the four strongest influences per vertex, renormalised to 255.
			static void packWeights(Vertex& v, std::span<const std::pair<float, uint8_t>> influences)
			{
				std::array<std::pair<float, uint8_t>, 4> top{};
				for (const auto& inf : influences)
				{
					auto weakest = std::ranges::min_element(top, {}, &std::pair<float, uint8_t>::first);
					if (inf.first > weakest->first)
						*weakest = inf;
				}
				float sum = 0;
				for (const auto& t : top)
					sum += t.first;
				if (sum <= 0)
					return;
				int total = 0;
				for (int i = 0; i < 4; ++i)
				{
					v.bones[i] = top[i].second;
					v.weights[i] = static_cast<uint8_t>(std::lround(top[i].first / sum * 255.0f));
					total += v.weights[i];
				}
				// Put rounding error on the strongest influence so weights sum to 255.
				auto strongest = std::max_element(v.weights, v.weights + 4);
				*strongest = static_cast<uint8_t>(*strongest + (255 - total));
			}

			void addGeometry(Ref ref, const NiGeometry& geom, const PropertyState& props)
			{
				const auto* data = m_file.get<NiTriBasedGeomData>(geom.data);
				if (!data || data->vertices.empty())
					return;

				DrawItem item;
				item.nodeName = geom.name;
				item.node = m_nodeOf.at(ref);
				uint32_t uvSet = 0;
				item.material = makeMaterial(geom, props, uvSet);
				item.materialOwner = props.materialOwner;
				item.texturingOwner = props.texturingOwner;
				item.contour = props.contour;
				item.contourUseZ = props.contour && props.contourUseZ;

				const size_t n = data->vertices.size();
				item.vertices.resize(n);
				const std::vector<Vec2>* uvs = data->uvSets.empty() ? nullptr : &data->uvSets[std::min<size_t>(uvSet, data->uvSets.size() - 1)];
				for (size_t i = 0; i < n; ++i)
				{
					Vertex& v = item.vertices[i];
					v.position = data->vertices[i];
					v.normal = data->normals.empty() ? Vec3{ 0, 0, 1 } : normalize(data->normals[i]);
					if (uvs)
						v.uv = (*uvs)[i]; // map transforms are applied at draw time (they animate)
					if (!data->colors.empty())
						v.color = packColor(data->colors[i]);
				}

				// With the vertex colours as the source of ambient and diffuse, the alpha is theirs too and
				// the material's is not used; without any vertex colours the material's is (Microsoft's
				// Direct3D 9 pages "Vertex Alpha" and "Diffuse Lighting").  Seen in Wine: the beams over a
				// great person's birth (material alpha 0.01) and the wind swirl's curls (0.05) are plain
				// to see.
				if (item.material.vertexColorMode == 2 && !data->colors.empty())
				{
					item.material.vertexAlpha = true;
					item.material.alpha = 1;
				}

				// An environment map's gloss map on a set of coordinates of its own: a vertex carries
				// one set, so the gloss map's are kept as what they are of the base ones (a part of
				// the same picture: an affine map; fitted, and left alone where it is none).
				const auto fitUv = [&](const TexDesc& map, const UvTransform* t, float (&rows)[2][3]) {
					if (!uvs || map.uvSet == uvSet || map.uvSet >= data->uvSets.size() || n < 3)
						return false;
					const std::vector<Vec2>& to = data->uvSets[map.uvSet];
					// (least squares: [u v 1] rows against each target coordinate)
					double m[3][3] = {}, r[2][3] = {};
					for (size_t i = 0; i < n; ++i)
					{
						const double a[3] = { (*uvs)[i].x, (*uvs)[i].y, 1 };
						const Vec2 q = t ? t->apply(to[i]) : to[i];
						for (int j = 0; j < 3; ++j)
						{
							for (int k = 0; k < 3; ++k)
								m[j][k] += a[j] * a[k];
							r[0][j] += a[j] * q.x;
							r[1][j] += a[j] * q.y;
						}
					}
					const auto det3 = [](const double q[3][3]) {
						return q[0][0] * (q[1][1] * q[2][2] - q[1][2] * q[2][1]) - q[0][1] * (q[1][0] * q[2][2] - q[1][2] * q[2][0]) + q[0][2] * (q[1][0] * q[2][1] - q[1][1] * q[2][0]);
					};
					const double d = det3(m);
					if (std::abs(d) <= 1e-9)
						return false;
					for (int c = 0; c < 2; ++c)
						for (int j = 0; j < 3; ++j)
						{
							double q[3][3];
							for (int y = 0; y < 3; ++y)
								for (int x = 0; x < 3; ++x)
									q[y][x] = x == j ? r[c][y] : m[y][x];
							rows[c][j] = float(det3(q) / d);
						}
					float worst = 0;
					for (size_t i = 0; i < n; ++i)
					{
						const Vec2 q = t ? t->apply(to[i]) : to[i];
						worst = std::max({ worst, std::abs(rows[0][0] * (*uvs)[i].x + rows[0][1] * (*uvs)[i].y + rows[0][2] - q.x),
							std::abs(rows[1][0] * (*uvs)[i].x + rows[1][1] * (*uvs)[i].y + rows[1][2] - q.y) });
					}
					return worst < 0.01f;
				};
				if (item.material.envSphere && !item.material.glossMap.empty() && props.texturing && props.texturing->maps[kTexGloss])
				{
					const UvTransform own = toUv(*props.texturing->maps[kTexGloss]);
					if (float rows[2][3]; fitUv(*props.texturing->maps[kTexGloss], &own, rows))
					{
						item.material.glossUvOwn = true;
						std::memcpy(item.material.glossUv, rows, sizeof(rows));
					}
				}
				if (!item.material.decalTexture.empty() && props.texturing && props.texturing->maps[kTexDecal0])
					item.material.decalUvFits = fitUv(*props.texturing->maps[kTexDecal0], nullptr, item.material.decalOwnUv);

				const auto* skin = m_file.get<NiSkinInstance>(geom.skinInstance);
				const auto* skinData = skin ? m_file.get<NiSkinData>(skin->data) : nullptr;
				if (skin && skinData && skinData->bones.size() == skin->bones.size() && skin->bones.size() <= 255)
				{
					std::vector<std::vector<std::pair<float, uint8_t>>> influences(n);
					for (size_t b = 0; b < skin->bones.size(); ++b)
					{
						const auto it = m_nodeOf.find(skin->bones[b]);
						item.bones.push_back(it == m_nodeOf.end() ? item.node : it->second);
						item.skinToBone.push_back(toAffine(skinData->bones[b].skinTransform));
						for (const auto& w : skinData->bones[b].weights)
							if (w.vertex < n && w.weight > 0)
								influences[w.vertex].push_back({ w.weight, uint8_t(b) });
					}
					item.skinned = true;
					for (size_t i = 0; i < n; ++i)
					{
						if (influences[i].empty())
							influences[i].push_back({ 1.0f, uint8_t(0) }); // unweighted: follow the first bone
						packWeights(item.vertices[i], influences[i]);
					}
				}

				for (const Triangle& t : data->triangleList())
					if (t[0] < n && t[1] < n && t[2] < n)
						item.indices.insert(item.indices.end(), { t[0], t[1], t[2] });
				if (item.indices.empty())
					return;

				// Bind-pose bounds for framing the camera.
				for (const Vertex& v : item.vertices)
				{
					if (!item.skinned)
					{
						item.bindBounds.add(m_bindWorld[size_t(item.node)].point(v.position));
						continue;
					}
					Vec3 p;
					for (int i = 0; i < 4; ++i)
						if (v.weights[i])
						{
							const Affine m = m_bindWorld[size_t(item.bones[v.bones[i]])] * item.skinToBone[v.bones[i]];
							p += m.point(v.position) * (v.weights[i] / 255.0f);
						}
					item.bindBounds.add(p);
				}
				if (treeText(geom))
					item.trees = treePositions(item.vertices);
				m_model.items.push_back(std::move(item));
			}

			const File& m_file;
			Model m_model;
			std::unordered_map<Ref, int> m_nodeOf;
			std::vector<Affine> m_bindWorld;
		};
	}

	Model buildModel(const nif::File& file)
	{
		Model m = Builder(file).run();
		if (!file.complete())
			m.warnings.push_back(std::format("partial file: {}", *file.error));
		return m;
	}

	void subdivide(DrawItem& item, float edge, int times)
	{
		for (; times > 0; --times)
		{
			float longest = 0;
			for (size_t i = 0; i + 2 < item.indices.size(); i += 3)
				for (int k = 0; k < 3; ++k)
					longest = std::max(longest, length(item.vertices[item.indices[i + size_t(k)]].position - item.vertices[item.indices[i + size_t((k + 1) % 3)]].position));
			if (longest <= edge)
				return;
			std::map<std::pair<uint32_t, uint32_t>, uint32_t> middles; // (one for both triangles at an edge)
			const auto middle = [&](uint32_t a, uint32_t b) {
				const auto [it, fresh] = middles.try_emplace(std::minmax(a, b), uint32_t(item.vertices.size()));
				if (fresh)
				{
					Vertex v = item.vertices[a];
					const Vertex& w = item.vertices[b];
					v.position = (v.position + w.position) * 0.5f;
					v.normal = normalize(v.normal + w.normal);
					v.uv = { (v.uv.x + w.uv.x) * 0.5f, (v.uv.y + w.uv.y) * 0.5f };
					item.vertices.push_back(v);
				}
				return it->second;
			};
			std::vector<uint32_t> indices;
			indices.reserve(item.indices.size() * 4);
			for (size_t i = 0; i + 2 < item.indices.size(); i += 3)
			{
				const uint32_t a = item.indices[i], b = item.indices[i + 1], c = item.indices[i + 2];
				const uint32_t ab = middle(a, b), bc = middle(b, c), ca = middle(c, a);
				for (const uint32_t n : { a, ab, ca, ab, b, bc, ca, bc, c, ab, bc, ca })
					indices.push_back(n);
			}
			item.indices = std::move(indices);
		}
	}
}
