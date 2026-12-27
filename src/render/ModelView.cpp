#include "render/ModelView.h"

#include "nif/KfmFile.h"
#include "nif/NifBlocks.h"

#include <DirectXMath.h>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <numbers>

using namespace DirectX;

namespace oc4::render
{
	namespace
	{
		std::string folderOf(const std::string& key)
		{
			const size_t slash = key.find_last_of("/\\");
			return slash == std::string::npos ? std::string() : key.substr(0, slash + 1);
		}
	}

	ModelView::ModelView(Renderer& renderer, const AssetResolver& assets, const std::string& nif, const std::string& kfm, float xRotation,
		float zRotation, float scale, bool animate, const std::string& layers, const GpuImage* decal, const std::string& backdrop, bool loops, int view, int clip)
		: m_renderer(renderer), m_xRotation(xRotation), m_zRotation(zRotation), m_scale(scale > 0 ? scale : 1), m_animate(animate), m_view(view)
	{
		try
		{
			std::optional<nif::KfmFile> anims;
			std::string folder;
			if (!kfm.empty())
				if (const auto at = assets.locate(kfm))
				{
					anims = nif::parseKfm(assets.read(*at));
					folder = folderOf(at->key);
				}
			const std::string model = !nif.empty() ? nif : anims ? folder + anims->nifFile : std::string();
			const auto at = model.empty() ? std::nullopt : assets.locate(model);
			if (!at)
				return;
			m_file = std::make_shared<const nif::File>(nif::parseFile(assets.read(*at)));
			m_model = scene::buildModel(*m_file);
			// (the engine's tree cutting spheres: never drawn)
			for (auto& node : m_model.nodes)
			{
				std::string name = node.name;
				for (char& c : name)
					c = char(std::tolower(static_cast<unsigned char>(c)));
				if (name.starts_with("treecut") || name.starts_with("cuttree"))
					node.hidden = true;
			}
			if (folder.empty())
				folder = folderOf(at->key);
			// Layers asked for: those clips of its KFM, the camera on that node.
			std::string cameraName;
			for (size_t at = 0; !layers.empty() && at < layers.size();)
			{
				const size_t end = std::min(layers.find(';', at), layers.size());
				const std::string token = layers.substr(at, end - at);
				at = end + 1;
				m_layered = true;
				if (token.starts_with("camera="))
				{
					cameraName = token.substr(7);
					continue;
				}
				const size_t colon = token.find(':');
				const uint32_t code = uint32_t(std::strtoul(token.c_str(), nullptr, 10));
				if (!anims)
					continue;
				// (by the event code's low 16 bits: the high ones carry more)
				const nif::KfmAnimation* a = anims->find(code);
				for (size_t k = 0; !a && k < anims->animations.size(); ++k)
					if ((anims->animations[k].eventCode & 0xFFFF) == code)
						a = &anims->animations[k];
				if (a)
					if (const auto kf = assets.locate(folder + a->kfFile))
						if (anim::Sequence s = anim::Sequence::bind(std::make_shared<const nif::File>(nif::parseFile(assets.read(*kf))), a->sequenceIndex, m_model);
							s.channelCount() > 0)
							m_layers.push_back({ std::move(s), colon == std::string::npos ? 'e' : token[colon + 1] });
			}
			// Its idle: the KFM's (event 1000 in the code's low 16 bits, as the map finds it), else the
			// one asked for, else the first; without one, its own controllers.
			std::vector<anim::Clip> clips;
			int best = 0; // (the clip's: 1 the first, 2 the one asked for, 3 an idle)
			if (anims && !m_layered)
				for (const auto& a : anims->animations)
				{
					const uint32_t code = a.eventCode & 0xFFFF;
					const int rank = code == 1000 ? 3 : int(code) == clip ? 2 : 1;
					if (rank <= best)
						continue;
					if (const auto kf = assets.locate(folder + a.kfFile))
						if (anim::Sequence s = anim::Sequence::bind(std::make_shared<const nif::File>(nif::parseFile(assets.read(*kf))), a.sequenceIndex, m_model);
							s.channelCount() > 0)
						{
							clips.clear();
							best = rank;
							clips.push_back({ a.kfFile, a.eventCode, std::move(s) });
						}
				}
			if (clips.empty() && !m_layered)
			{
				// (a scene with a camera of its own is a movie, a religion's founding: it plays once,
				// as its controllers say, and holds its last picture, as the original's does, seen in
				// Wine, wine-films/fm-rl01-confucianism-hold36: the camera comes close and stays)
				bool movie = false;
				for (const auto& b : m_file->blocks)
					movie = !loops && (movie || dynamic_cast<const nif::NiCamera*>(b.get()) != nullptr);
				if (anim::Sequence own = anim::Sequence::embedded(m_file, m_model, movie); own.channelCount() > 0)
					clips.push_back({ "embedded", 0, std::move(own) });
			}
			m_player = anim::Player(std::move(clips), std::move(anims));
			if (!m_player.clips().empty())
			{
				m_player.setFallback(0);
				m_player.play(0, false);
			}
			// (a camera of its own: under which node, where)
			for (size_t b = 0; b < m_file->blocks.size() && m_cameraNode < 0; ++b)
				if (const auto* node = dynamic_cast<const nif::NiNode*>(m_file->blocks[b].get()))
					for (const nif::Ref c : node->children)
						if (const auto* cam = m_file->get<nif::NiCamera>(c))
						{
							const int n = m_model.findNode(node->name);
							if (n < 0 || (!cameraName.empty() && node->name != cameraName))
								continue;
							m_cameraTarget = m_model.findNode(node->name + ".Target");
							m_cameraNode = n;
							m_cameraLocal = Affine{ cam->rotation, cam->translation, cam->scale };
							m_frustumTop = std::max(std::abs(cam->frustumTop), 0.05f);
							m_frustumRight = std::max(std::abs(cam->frustumRight), 0.05f);
							m_frustumNear = cam->frustumNear > 0 ? cam->frustumNear : 1;
							m_frustumFar = cam->frustumFar > m_frustumNear ? cam->frustumFar : m_frustumNear * 10000;
							break;
						}
			// (its bloom: the lights "BloomFactors" and "BloomColorChannelMix" carry the shader's
			// settings, "GSC:g_f3BloomFactors=diffuse" in their extra data, as diffuse times dimmer:
			// in Con_Found.nif (0, 0.22, 1) x 3.16 and (0.9, 0.9, 1) x 2, Civ4Bloom.fx's defaults)
			// (its own lights, as a leaderhead's: those its nodes hold in their effects lists, point
			// lights as Direct3D has them, not the two that carry the bloom's settings)
			if (m_cameraNode >= 0)
			{
				std::vector<nif::Ref> held;
				for (size_t b = 0; b < m_file->blocks.size(); ++b)
					if (const auto* node = m_file->get<nif::NiNode>(nif::Ref(b)))
						for (const nif::Ref e : node->effects)
							if (std::find(held.begin(), held.end(), e) == held.end())
								held.push_back(e);
				for (const nif::Ref r : held)
				{
					const auto* light = m_file->get<nif::NiLight>(r);
					if (!light || !light->switchState || light->name.starts_with("Bloom"))
						continue;
					m_lightsAmbient = m_lightsAmbient + Vec3{ light->ambient.r * light->dimmer, light->ambient.g * light->dimmer, light->ambient.b * light->dimmer };
					const bool sun = m_file->typeOf(r) == "NiDirectionalLight";
					if (m_file->typeOf(r) != "NiPointLight" && !(loops && sun))
						continue;
					for (size_t i = 0; i < m_model.nodes.size(); ++i)
						if (m_model.nodes[i].block == r)
							m_lights.push_back({ int(i), { light->diffuse.r * light->dimmer, light->diffuse.g * light->dimmer, light->diffuse.b * light->dimmer }, sun });
				}
			}
			if (m_cameraNode >= 0)
			{
				const auto bind = m_model.worldTransforms(m_model.bindLocals());
				const Vec3 centre = m_model.bounds.empty() ? Vec3{} : (m_model.bounds.min + m_model.bounds.max) * 0.5f;
				ViewLight sceneLight;
				bool key = false;
				for (size_t i = 0; i < m_model.nodes.size() && i < bind.size(); ++i)
					if (const auto* light = m_file->get<nif::NiLight>(m_model.nodes[i].block))
					{
						std::string name = m_model.nodes[i].name;
						std::ranges::transform(name, name.begin(), [](unsigned char c) { return char(std::tolower(c)); });
						const Vec3 colour{ light->diffuse.r * light->dimmer, light->diffuse.g * light->dimmer, light->diffuse.b * light->dimmer };
						if (name.find("key_diffuse") != std::string::npos)
						{
							sceneLight.direction = normalize(centre - bind[i].translation);
							sceneLight.color = colour;
							key = true;
						}
						else if (name.find("ambient") != std::string::npos)
							sceneLight.ambient = colour;
					}
				if (key)
					m_sceneLight = sceneLight;
			}
			if (m_cameraNode >= 0)
				for (const auto& block : m_file->blocks)
					if (const auto* light = dynamic_cast<const nif::NiLight*>(block.get()))
					{
						const Vec3 value{ light->diffuse.r * light->dimmer, light->diffuse.g * light->dimmer, light->diffuse.b * light->dimmer };
						if (light->name == "BloomFactors")
							m_bloom = true, m_bloomFactors = value;
						else if (light->name == "BloomColorChannelMix")
							m_bloom = true, m_bloomMix = value;
					}
			m_particles = Particles(m_model, 7);
			if (!backdrop.empty())
				if (m_backdrop = std::make_unique<ModelView>(renderer, assets, backdrop, "", 0.0f, 0.0f, 1.0f, true, "", nullptr, "", true); !m_backdrop->loaded())
					m_backdrop.reset();
			if (loops) // (a landscape: its cloud shadows, and its second pictures by their own coordinates)
				for (auto& item : m_model.items)
				{
					scene::Material& mat = item.material;
					mat.decalUvOwn = mat.decalUvFits;
					mat.decalIsLayer = !mat.decalTexture.empty(); // (the sea's second picture; not the ground's, which multiplies)
					mat.blendWritesDepth = mat.zWrite; // (the ground hides what of a model is under it)
					if (mat.decalTexture.empty() && !mat.darkTexture.empty())
						mat.decalTexture = mat.darkTexture, mat.decalUv = mat.darkUv, mat.decalClamp = mat.darkClamp, mat.decalSlot = nif::kTexDark, mat.decalMultiplies = true;
				}
			m_gpu = renderer.upload(m_model, assets, *at, decal);
		}
		catch (const std::exception&)
		{
			m_gpu.reset();
		}
	}

	anim::Pose ModelView::pose() const
	{
		if (m_layered)
		{
			anim::Pose p = anim::Pose::bind(m_model);
			for (const Layer& l : m_layers)
			{
				const float d = std::max(l.sequence.duration(), 0.001f);
				l.sequence.apply(l.mode == 'l' ? std::fmod(m_time, d) : l.mode == 'o' ? std::min(m_time, d) : d, p);
			}
			return p;
		}
		return m_player.clips().empty() ? anim::Pose::bind(m_model) : m_player.evaluate(m_model);
	}

	// Where the scenes are seen from, the model at their middle (its own size there). The scenes' files have cameras, but the original does not use those. These and the lens
	// are fitted: our picture of each scene against the original's (seen in Wine, 303x200), with two to
	// four models in it, until they lay on each other.
	struct SceneCamera
	{
		Vec3 eye;
		float yaw, pitch;     // degrees: from +x to +y, up
		bool modelFirst = false; // drawn before its scene
		float turn = 0;          // the model's, degrees
		float lift = 0;          // the model's
	};
	constexpr float kSceneLens = 26; // degrees, up and down
	const SceneCamera kSceneCameras[] = {
		{ { -51.5f, -141.3f, 41.5f }, 70.1f, -7.02f },        // SceneView::Land
		{ { -75.5f, -131.3f, 27.9f }, 60.22f, 0.05f },        // LandUnit
		{ { -51.5f, -141.3f, 41.5f }, 70.1f, -7.02f, true },  // Sea (as on land)
		{ { 51.4f, -138.4f, 50.6f }, 110.5f, -15.35f, true }, // SeaUnit
		{ { 105.3f, 280.5f, 60.0f }, -110.4f, -7.0f, false, 225, 0.03f }, // Coast (its models stand turned: the Moai, the harbour, the drydock; a hair over the water, for the lighthouse's shadow lies at its very height, and shows in the original)
		{ { 68.0f, -114.5f, 76.5f }, 120.95f, -29.86f },      // Sky
	};
	static const SceneCamera& sceneCamera(int view) { return kSceneCameras[std::clamp(view, 0, int(std::size(kSceneCameras)) - 1)]; }

	// Where its nodes are: as they are, or in a landscape as large and turned as it stands there
	// (its particles are born there too: the Colossus's torch).
	std::vector<Affine> ModelView::placedInScene(std::vector<Affine> world) const
	{
		if (!m_backdrop)
			return world;
		const float turn = sceneCamera(m_view).turn * std::numbers::pi_v<float> / 180;
		Affine scaled{ Mat33{}, Vec3{}, m_scale };
		scaled.rotation.m[0][0] = scaled.rotation.m[1][1] = std::cos(turn);
		scaled.rotation.m[1][0] = std::sin(turn), scaled.rotation.m[0][1] = -std::sin(turn);
		scaled.translation.z = sceneCamera(m_view).lift;
		for (Affine& a : world)
			a = scaled * a;
		return world;
	}

	void ModelView::setShadow(const AssetResolver& assets, const std::string& nif, const std::string& node, float scale)
	{
		m_shadow = std::make_unique<ModelView>(m_renderer, assets, nif, "", 0.0f, 0.0f, 1.0f, false);
		if (!m_shadow->loaded())
			m_shadow.reset();
		m_shadowNode = node.empty() ? -1 : m_model.findNode(node);
		m_shadowScale = scale;
	}

	void ModelView::update(float dt)
	{
		if (!loaded() || !m_animate)
			return;
		m_time += dt;
		if (m_backdrop)
			m_backdrop->update(dt);
		m_player.update(dt);
		if (m_particles.any())
		{
			const anim::Pose p = pose();
			m_particles.update(m_model, dt, placedInScene(m_model.worldTransforms(p.locals)), m_model.visibility(p.hidden));
		}
	}

	// The model in its scene, lit by the scene's lights. Its turn and tilt are passed over (the
	// original does: the same picture for every angle, seen in Wine).
	const GpuImage* ModelView::renderInScene(uint32_t width, uint32_t height, const anim::Pose& pose, const std::vector<Affine>& world)
	{
		ModelView& scene = *m_backdrop;
		const anim::Pose scenePose = scene.pose();
		const auto sceneWorld = scene.m_model.worldTransforms(scenePose.locals);
		const SceneCamera& camera = sceneCamera(m_view);
		const Vec3 eye = camera.eye, up{ 0, 0, 1 };
		const float yaw = camera.yaw * std::numbers::pi_v<float> / 180, pitch = camera.pitch * std::numbers::pi_v<float> / 180;
		const Vec3 forward{ std::cos(yaw) * std::cos(pitch), std::sin(yaw) * std::cos(pitch), std::sin(pitch) };
		const XMMATRIX view = XMMatrixLookToRH(XMVectorSet(eye.x, eye.y, eye.z, 1), XMVectorSet(forward.x, forward.y, forward.z, 0), XMVectorSet(up.x, up.y, up.z, 0));
		const XMMATRIX proj = XMMatrixPerspectiveFovRH(kSceneLens * std::numbers::pi_v<float> / 180, float(width) / float(height), scene.m_frustumNear, scene.m_frustumFar);
		XMFLOAT4X4 m;
		XMStoreFloat4x4(&m, view * proj);
		std::vector<PointLight> lights;
		ViewLight light;
		light.ambient = scene.m_lightsAmbient;
		for (const SceneLight& l : scene.m_lights)
		{
			const Affine& at = sceneWorld[size_t(l.node)];
			const Vec3 direction = normalize(at.vector({ 1, 0, 0 }));
			lights.push_back({ l.sun ? direction * -1e6f : at.translation, l.color });
			if (l.sun)
				light.direction = direction, light.color = l.color;
			else
				light.ambient = light.ambient + l.color * 0.25f;
		}
		m_renderer.beginView(m_target, width, height, std::span<const float, 16>(&m._11, 16), eye, light, { 154 / 255.0f, 200 / 255.0f, 254 / 255.0f });
		m_renderer.setFixedLights(lights, scene.m_lightsAmbient);
		const auto drawPart = [&](const ModelView& v, const anim::Pose& p, const std::vector<Affine>& w) {
			std::vector<scene::Material> materials;
			materials.reserve(v.m_model.items.size());
			for (const auto& item : v.m_model.items)
				if (materials.push_back(anim::animatedMaterial(item, p)); &v != this)
					// The landscape in its file's order, also what the file marks for sorting: the water
					// comes first there and hides by its depth the coast's slope under it and the sea's
					// lower sheet, with the background showing through it (seen in the original).
					materials.back().blendUnsorted = true;
				else if (camera.modelFirst)
				{
					materials.back().blendWritesDepth = materials.back().zWrite = materials.back().zWriteFile; // (the water stays away from it, the boats' foam too)
					// (what its file marks as not for sorting comes at its place in the file: the offshore
					// platform's shadow, a sheet over the water, before the legs, whose ends it hides)
					materials.back().blendUnsorted = materials.back().blendUnsorted || item.material.alphaNoSorter;
				}
			m_renderer.draw(*v.m_gpu, w, v.m_model.visibility(p.hidden), materials, m_teamColor);
		};
		const std::vector<Affine> placed = placedInScene(world);
		const auto drawShadow = [&] {
			if (!m_shadow)
				return;
			// (half a unit over the ground, as on the map; its material's alpha, 0.6, counts here, on
			// the map it does not: seen in Wine under the gunship and the warrior)
			const Vec3 p = m_shadowNode >= 0 && size_t(m_shadowNode) < placed.size() ? placed[size_t(m_shadowNode)].translation : Vec3{};
			const Affine at{ Mat33{}, Vec3{ p.x, p.y, 0.5f }, m_scale * m_shadowScale };
			std::vector<Affine> under = m_shadow->m_model.worldTransforms(m_shadow->pose().locals);
			for (Affine& a : under)
				a = at * a;
			std::vector<scene::Material> materials;
			for (const auto& item : m_shadow->m_model.items)
				materials.push_back(item.material);
			m_renderer.draw(*m_shadow->m_gpu, under, m_shadow->m_model.visibility(m_shadow->pose().hidden), materials, m_teamColor);
			m_renderer.drawBlendedNow();
		};
		// On land and on the coast the scene first, so that its ground hides what of a model is under
		// it; at sea the model first, so that the water lies over a submarine's hull and stays away
		// from what a model has on it (the pale rim round an oil slick, the nets' foam).
		if (camera.modelFirst)
			drawShadow(), drawPart(*this, pose, placed), m_renderer.drawBlendedNow(); // (a ship's shadow under the water too)
		drawPart(scene, scenePose, sceneWorld);
		m_renderer.drawBlendedNow();
		if (!camera.modelFirst)
			drawShadow(), drawPart(*this, pose, placed);
		const Vec3 right = normalize(cross(forward, up));
		for (size_t i = 0; i < m_particles.systems(); ++i)
		{
			std::vector<scene::Vertex> quads;
			m_particles.quads(i, placed, right, up, quads);
			if (!quads.empty())
				m_renderer.drawParticles(*m_gpu, i, m_model.particles[i].material, std::move(quads));
		}
		m_renderer.endView();
		return m_renderer.targetImage(m_target);
	}

	const GpuImage* ModelView::render(uint32_t width, uint32_t height)
	{
		if (!loaded() || width == 0 || height == 0)
			return nullptr;
		const anim::Pose pose = this->pose();
		const auto world = m_model.worldTransforms(pose.locals);
		if (m_backdrop)
			return renderInScene(width, height, pose, world);
		// Framed by its box as it first stands (not its bind pose's: a figure's arms out),
		// filling the picture, times the scale; seen from its front (Gamebryo's models face
		// -Y), turned and tilted as asked.
		if (m_frame.empty())
		{
			const auto shown = m_model.visibility(pose.hidden);
			for (const auto& item : m_model.items)
			{
				// (what is drawn: not hidden, nor faded out, as a paratrooper's parachute)
				if (item.node >= 0 && size_t(item.node) < shown.size() && !shown[size_t(item.node)])
					continue;
				if (const scene::Material mat = anim::animatedMaterial(item, pose); mat.alphaAnimated && mat.alpha <= 0.001f)
					continue;
				for (size_t v = 0; v < item.vertices.size(); v += 3)
				{
					const scene::Vertex& vx = item.vertices[v];
					if (!item.skinned)
					{
						if (item.node >= 0 && size_t(item.node) < world.size())
						{
							m_frame.add(world[size_t(item.node)].point(vx.position));
							m_framePoints.push_back(world[size_t(item.node)].point(vx.position));
						}
						continue;
					}
					Vec3 p{};
					for (int k = 0; k < 4; ++k)
						if (vx.weights[k] && vx.bones[k] < item.bones.size() && size_t(item.bones[vx.bones[k]]) < world.size())
							p = p + (world[size_t(item.bones[vx.bones[k]])] * item.skinToBone[vx.bones[k]]).point(vx.position) * (float(vx.weights[k]) / 255.0f);
					m_frame.add(p);
					m_framePoints.push_back(p);
				}
			}
			if (m_frame.empty())
				m_frame = m_model.bounds;
		}
		if (m_cameraNode >= 0 && size_t(m_cameraNode) < world.size())
		{
			// Through its own camera: Gamebryo's look along their X axis, up their Y.
			const Affine cam = world[size_t(m_cameraNode)] * m_cameraLocal;
			const Vec3 eye = cam.translation;
			Vec3 forward = normalize(cam.vector({ 1, 0, 0 })), up = normalize(cam.vector({ 0, 1, 0 }));
			// (aimed at its target, as the scene's look-at keeps it, the world's up its up)
			if (m_cameraTarget >= 0 && size_t(m_cameraTarget) < world.size())
				if (const Vec3 d = world[size_t(m_cameraTarget)].translation - eye; length(d) > 0.001f)
				{
					forward = normalize(d);
					up = std::abs(forward.z) < 0.98f ? Vec3{ 0, 0, 1 } : up;
				}
			const XMMATRIX view = XMMatrixLookToRH(XMVectorSet(eye.x, eye.y, eye.z, 1), XMVectorSet(forward.x, forward.y, forward.z, 0), XMVectorSet(up.x, up.y, up.z, 0));
			const float aspect = float(width) / float(height), top = m_fillWidth ? std::min(m_frustumTop, m_frustumRight / aspect) : m_frustumTop;
			// (never more off above than at 16:9, where the menu's title just fits: the rest is cut off below)
			const float above = m_fillWidth ? std::max(top, std::min(m_frustumTop, m_frustumRight * 9 / 16)) : top, z = m_frustumNear;
			const XMMATRIX proj = XMMatrixPerspectiveOffCenterRH(-top * aspect * z, top * aspect * z, (above - 2 * top) * z, above * z, z, m_frustumFar);
			XMFLOAT4X4 m;
			XMStoreFloat4x4(&m, view * proj);
			ViewLight light;
			light.direction = normalize(forward + Vec3{ 0.3f, 0.2f, -0.5f });
			if (m_sceneLight)
				light = *m_sceneLight;
			m_renderer.beginView(m_target, width, height, std::span<const float, 16>(&m._11, 16), eye, light, { 0, 0, 0 }, 0.0f);
			if (!m_lights.empty())
			{
				std::vector<PointLight> lights;
				for (const SceneLight& l : m_lights)
					lights.push_back({ world[size_t(l.node)].translation, l.color });
				m_renderer.setFixedLights(lights, m_lightsAmbient);
			}
			std::vector<scene::Material> materials;
			materials.reserve(m_model.items.size());
			for (const auto& item : m_model.items)
				materials.push_back(anim::animatedMaterial(item, pose));
			m_renderer.draw(*m_gpu, world, m_model.visibility(pose.hidden), materials, m_teamColor);
			const Vec3 right = normalize(cross(forward, up));
			for (size_t i = 0; i < m_particles.systems(); ++i)
			{
				std::vector<scene::Vertex> quads;
				m_particles.quads(i, world, right, up, quads);
				if (!quads.empty())
					m_renderer.drawParticles(*m_gpu, i, m_particles.material(i), std::move(quads));
			}
			m_renderer.endView();
			if (m_bloom)
				return m_renderer.bloom(m_target, m_bloomFactors, m_bloomMix);
			return m_renderer.targetImage(m_target);
		}
		const Bounds& b = m_frame;
		if (m_flag && !b.empty())
		{
			// (the original's banner, measured in Wine at 1600x900: the cloth's top 32 px below
			// the 250 px picture's top, the cloth 78 px high, the pole in the middle; the pole
			// stands 160 units, so 1.06 of the model's height fills the picture, centred 0.53 of it up)
			const float tall = std::max(b.max.z - b.min.z, 1.0f), span = tall * 1.06f;
			const float fov = 0.5f, aspect = float(width) / float(height);
			const Vec3 centre{ 0, (b.min.y + b.max.y) * 0.5f, b.min.z + tall * 0.53f };
			const float distance = span * 0.5f / std::tan(fov / 2);
			const Vec3 eye = centre + Vec3{ 0, -distance, 0 };
			const float depth = std::max({ b.max.y - b.min.y, b.max.x - b.min.x, tall });
			const XMMATRIX view = XMMatrixLookAtRH(XMVectorSet(eye.x, eye.y, eye.z, 1), XMVectorSet(centre.x, centre.y, centre.z, 1), XMVectorSet(0, 0, 1, 0));
			const XMMATRIX proj = XMMatrixPerspectiveFovRH(fov, aspect, std::max(distance - depth, distance * 0.01f), distance + depth);
			XMFLOAT4X4 m;
			XMStoreFloat4x4(&m, view * proj);
			ViewLight light;
			light.direction = normalize(Vec3{ 0.35f, 1.2f, -0.6f });
			m_renderer.beginView(m_target, width, height, std::span<const float, 16>(&m._11, 16), eye, light, { 0, 0, 0 }, 0.0f, true);
			std::vector<scene::Material> materials;
			materials.reserve(m_model.items.size());
			for (const auto& item : m_model.items)
				materials.push_back(anim::animatedMaterial(item, pose));
			m_renderer.draw(*m_gpu, world, m_model.visibility(pose.hidden), materials, m_teamColor);
			m_renderer.endView();
			return m_renderer.targetImage(m_target);
		}
		const Vec3 centre = b.empty() ? Vec3{} : (b.min + b.max) * 0.5f;
		const float radius = b.empty() ? 50.0f : std::max(length(b.max - b.min) * 0.5f, 1.0f);
		const float fov = 0.5f, aspect = float(width) / float(height);
		const float yaw = m_zRotation * std::numbers::pi_v<float> / 180, pitch = -m_xRotation * std::numbers::pi_v<float> / 180;
		// (turned the way the original turns it: seen in Wine, the selected settler's portrait at
		// 30 degrees shows his left side, the bag on his back to the picture's left)
		const Vec3 back{ -std::sin(yaw) * std::cos(pitch), -std::cos(yaw) * std::cos(pitch), std::sin(pitch) };
		// (as near as its box's corners all stay in the picture, a little room round it)
		const float tanV = std::tan(fov / 2), tanH = tanV * aspect;
		const Vec3 viewRight = normalize(cross(Vec3{ -back.x, -back.y, -back.z }, Vec3{ 0, 0, 1 })), viewUp = cross(viewRight, Vec3{ -back.x, -back.y, -back.z });
		float distance = radius * 0.2f;
		// (the model's own points where it has them, its box's corners else: a figure fills the
		// box as the original's does; seen in Wine, the selected settler stands 0.93 of the
		// portrait's height, where the box's corners kept him at 0.73)
		const auto fit = [&](Vec3 c) {
			const Vec3 d = c - centre;
			const float z = dot(d, back);
			distance = std::max({ distance, std::abs(dot(d, viewRight)) / tanH + z, std::abs(dot(d, viewUp)) / tanV + z });
		};
		if (!m_framePoints.empty())
			for (const Vec3& c : m_framePoints)
				fit(c);
		else if (!b.empty())
			for (int k = 0; k < 8; ++k)
				fit({ k & 1 ? b.max.x : b.min.x, k & 2 ? b.max.y : b.min.y, k & 4 ? b.max.z : b.min.z });
		// (round a box's corners a little room; its own points to the picture's edge: the settler's
		// 0.93 of the height in Wine, his staff's ends not at equal distances from the middle)
		distance = distance * (m_framePoints.empty() ? 1.08f : 1.0f) / m_scale;
		const Vec3 eye = centre + back * distance;
		const XMMATRIX view = XMMatrixLookAtRH(XMVectorSet(eye.x, eye.y, eye.z, 1), XMVectorSet(centre.x, centre.y, centre.z, 1), XMVectorSet(0, 0, 1, 0));
		const XMMATRIX proj = XMMatrixPerspectiveFovRH(fov, aspect, std::max(distance - radius * 2, distance * 0.01f), distance + radius * 2);
		XMFLOAT4X4 m;
		XMStoreFloat4x4(&m, view * proj);
		ViewLight light;
		light.direction = normalize(Vec3{ -back.x, -back.y, -back.z } + Vec3{ 0.35f, 0.2f, -0.6f });
		m_renderer.beginView(m_target, width, height, std::span<const float, 16>(&m._11, 16), eye, light, { 0, 0, 0 }, 0.0f);
		std::vector<scene::Material> materials;
		materials.reserve(m_model.items.size());
		for (const auto& item : m_model.items)
			materials.push_back(anim::animatedMaterial(item, pose));
		m_renderer.draw(*m_gpu, world, m_model.visibility(pose.hidden), materials, m_teamColor);
		const Vec3 forward = normalize(centre - eye), right = normalize(cross(forward, Vec3{ 0, 0, 1 })), up = cross(right, forward);
		for (size_t i = 0; i < m_particles.systems(); ++i)
		{
			std::vector<scene::Vertex> quads;
			m_particles.quads(i, world, right, up, quads);
			if (!quads.empty())
				m_renderer.drawParticles(*m_gpu, i, m_particles.material(i), std::move(quads));
		}
		m_renderer.endView();
		return m_renderer.targetImage(m_target);
	}
}
