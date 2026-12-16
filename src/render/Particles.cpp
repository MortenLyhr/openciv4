#include "render/Particles.h"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace oc4::render
{
	namespace
	{
		// How much harder a gravity modifier pulls than its strength says. Measured in Wine's films: the
		// fireworks' stars (1.59 to 1.60 in four of four: 1 % off either way and they hang too long
		// or too short), a mining spark's fall (1.6).
		constexpr float kGravity = 1.6f;

		// How hard a gravity's turbulence pushes: a push in a random direction every moment, each on
		// its own, so that a particle's speed wanders with the square root of the time. Measured in
		// Wine's film of a burning city's embers: eight of them, so 0.85 to 1.35 would fit as well.
		constexpr float kTurbulence = 1.1f;

		// A float key group at t: linear between its keys, held before the first and after the last.
		float sample(const nif::KeyGroup<float>& g, float t)
		{
			const auto& k = g.keys;
			if (k.empty())
				return 0;
			if (t <= k.front().time)
				return k.front().value;
			if (t >= k.back().time)
				return k.back().value;
			const auto it = std::upper_bound(k.begin(), k.end(), t, [](float v, const auto& key) { return v < key.time; });
			const auto& b = *it;
			const auto& a = *(it - 1);
			const float s = b.time > a.time ? (t - a.time) / (b.time - a.time) : 0;
			return a.value + (b.value - a.value) * s;
		}

		Vec3 sample(const nif::KeyGroup<nif::Vec3>& g, float t)
		{
			const auto& k = g.keys;
			if (k.empty())
				return {};
			if (t <= k.front().time)
				return k.front().value;
			if (t >= k.back().time)
				return k.back().value;
			const auto it = std::upper_bound(k.begin(), k.end(), t, [](float v, const auto& key) { return v < key.time; });
			const Vec3 a = (it - 1)->value, b = it->value;
			const float from = (it - 1)->time;
			return a + (b - a) * (it->time > from ? (t - from) / (it->time - from) : 0.0f);
		}

		// A controller's own time, so long after its effect began.
		float timeOf(float start, float stop, float frequency, bool loop, float seconds)
		{
			const float t = start + seconds * frequency, span = stop - start;
			return span <= 0 ? t : loop ? start + std::fmod(seconds * frequency, span) : std::min(t, stop);
		}

		nif::Color4 sample(const nif::KeyGroup<nif::Color4>& g, float t)
		{
			const auto& k = g.keys;
			if (k.empty())
				return { 1, 1, 1, 1 };
			if (t <= k.front().time)
				return k.front().value;
			if (t >= k.back().time)
				return k.back().value;
			const auto it = std::upper_bound(k.begin(), k.end(), t, [](float v, const auto& key) { return v < key.time; });
			const auto& b = it->value;
			const auto& a = (it - 1)->value;
			const float s = it->time > (it - 1)->time ? (t - (it - 1)->time) / (it->time - (it - 1)->time) : 0;
			return { a.r + (b.r - a.r) * s, a.g + (b.g - a.g) * s, a.b + (b.b - a.b) * s, a.a + (b.a - a.a) * s };
		}

		// On/off keys at t: the last at or before it.
		bool step(const nif::KeyGroup<uint8_t>& g, float t)
		{
			bool on = true;
			for (const auto& k : g.keys)
				if (k.time <= t)
					on = k.value != 0;
				else
					break;
			return on;
		}

		// How long, in the controller's time, its emitter is on between a and b (a <= b).
		float onTime(const nif::KeyGroup<uint8_t>& g, float a, float b)
		{
			bool on = step(g, a);
			float from = a, sum = 0;
			for (const auto& k : g.keys)
				if (k.time > a && k.time <= b)
				{
					if (on)
						sum += k.time - from;
					from = k.time;
					on = k.value != 0;
				}
			return on ? sum + (b - from) : sum;
		}

		Affine inverse(const Affine& a)
		{
			Affine i;
			i.rotation = transpose(a.rotation);
			i.scale = a.scale != 0 ? 1 / a.scale : 1;
			i.translation = i.rotation * (a.translation * -i.scale);
			return i;
		}

		uint32_t pack(float r, float g, float b, float a)
		{
			const auto c = [](float v) { return uint32_t(std::clamp(v, 0.0f, 1.0f) * 255 + 0.5f); };
			return c(r) | c(g) << 8 | c(b) << 16 | c(a) << 24;
		}
	}

	Particles::Particles(const scene::Model& model, uint32_t seed) : m_state(seed ? seed : 1)
	{
		for (const auto& p : model.particles)
			m_systems.push_back({ &p, {}, 0, 0 });
	}

	float Particles::random()
	{
		// (xorshift: the effects look different from instance to instance, not from run to run)
		m_state ^= m_state << 13;
		m_state ^= m_state >> 17;
		m_state ^= m_state << 5;
		return float(m_state & 0xFFFFFF) / float(0x1000000);
	}

	size_t Particles::alive() const
	{
		size_t n = 0;
		for (const auto& s : m_systems)
			n += s.particles.size();
		return n;
	}

	void Particles::update(const scene::Model& model, float dt, std::span<const Affine> world, std::span<const uint8_t> visible)
	{
		(void)model;
		dt = std::clamp(dt, 0.0f, 0.25f);
		for (System& s : m_systems)
		{
			const scene::ParticleSystem& d = *s.desc;
			const auto nodeWorld = [&](int n) { return n >= 0 && size_t(n) < world.size() ? world[size_t(n)] : Affine{}; };
			const Affine frame = nodeWorld(d.node), toFrame = inverse(frame);
			// Age, pull and move the living.
			// (a pull that weakens with the distance in steps of 1/240 s at most: the fireworks' only
			// just stops their stars; at 30 pictures a second nearly every other one flew past it, and
			// coarser steps let a burst's stars fall apart, their sparks no longer in rows)
			const bool decays = std::ranges::any_of(d.gravity, [](const auto& g) { return g.decay > 0; });
			const int steps = decays ? std::max(1, int(std::ceil(dt * 240 - 1e-3f))) : 1;
			const float part = dt / float(steps);
			for (Particle& p : s.particles)
			{
				p.age += dt;
				for (int k = 0; k < steps; k++)
				{
					for (const auto& g : d.gravity)
					{
						const Affine gw = nodeWorld(g.node >= 0 ? g.node : d.node);
						const Vec3 at = d.worldSpace ? p.position : frame.point(p.position);
						const Vec3 to = gw.translation - at;
						Vec3 pull;
						float away = length(to); // (how far it is from a point's pull, or from a plane's)
						if (g.point)
							pull = away > 1e-4f ? to * (1 / away) : Vec3{};
						else
						{
							pull = normalize(gw.vector(g.axis));
							away = std::abs(dot(to, pull));
						}
						// (weaker with the distance, by its decay, in the system's own units: in Wine a smokestack's
						// smoke stands over it, and a firework's star hangs 0.6 s before it falls)
						if (g.decay > 0)
							pull = pull * std::exp(-g.decay * away / std::max(frame.scale, 1e-6f));
						// (in the world: as strong as the system is scaled, like the speeds)
						if (!d.worldSpace)
							pull = toFrame.vector(pull);
						else
							pull = pull * frame.scale;
						p.velocity = p.velocity + pull * (g.strength * kGravity * part);
						if (g.turbulence > 0)
						{
							const Vec3 push{ random() * 2 - 1, random() * 2 - 1, random() * 2 - 1 };
							p.velocity = p.velocity + push * (g.turbulence * kTurbulence * std::sqrt(part) * (d.worldSpace ? frame.scale : 1));
						}
					}
					p.position = p.position + p.velocity * part;
				}
				p.spin += p.spinSpeed * dt;
			}
			std::erase_if(s.particles, [](const Particle& p) { return p.age >= p.life; });

			// Birth: as many a second as the controller's rate, while it emits and shows.
			s.time += dt;
			const float t = timeOf(d.start, d.stop, d.frequency, d.loop, s.time);
			const bool shown = d.node < 0 || size_t(d.node) >= visible.size() || visible[size_t(d.node)];
			// (an "on" key passed since the last step: a burst, even when "off" follows at once)
			bool burst = false;
			// (a clock held at its end passes none: the omen horseman's fire, off at 3.33 s as its time
			// ends, burst there again every frame)
			for (const auto& k : d.activeKeys.keys)
				if (k.value && (s.last <= t ? k.time > s.last && k.time <= t : k.time <= t || k.time > s.last))
					burst = true;
			// As many as its rate for the time it was on in this step: the rifle blast's big flash
			// (fx_rifleblast_modern.nif, 'pss blast': 30 a second, on 0.033 to 0.100 s) makes two, not a
			// second's worth; only an "on" lasting no time at all still bursts a second's worth.
			float on = 0;
			if (!d.activeKeys.keys.empty())
			{
				if (s.last <= t)
					on = onTime(d.activeKeys, std::max(s.last, d.start), t);
				else
					on = onTime(d.activeKeys, s.last, d.stop) + onTime(d.activeKeys, d.start, t);
			}
			s.last = t;
			const float rate = std::max(d.birthRateKeys.keys.empty() ? d.birthRate : sample(d.birthRateKeys, t), 0.0f);
			const float seconds = d.activeKeys.keys.empty() ? dt : burst && on <= 0 ? 1.0f : on / std::max(d.frequency, 1e-6f);
			const bool emits = !m_stopped && shown && (d.activeKeys.keys.empty() || on > 0 || burst);
			s.toBirth = emits ? std::min(s.toBirth + rate * seconds, float(d.maxParticles) + 1) : 0;
			const Affine emitter = nodeWorld(d.emitterNode >= 0 ? d.emitterNode : d.node);
			// (born through the step, not all at its end: a moving stream stays a line, the rifle
			// blast's stars, rather than one clump a frame)
			const int born = int(s.toBirth);
			int bornIndex = 0;
			while (s.toBirth >= 1)
			{
				s.toBirth -= 1;
				const float early = d.activeKeys.keys.empty() || !(burst && on <= 0) ? std::min(dt, 0.1f) * (float(born - ++bornIndex) + 0.5f) / float(std::max(born, 1)) : 0;
				if (s.particles.size() >= d.maxParticles)
					continue;
				Vec3 local;
				switch (d.shape)
				{
				case scene::ParticleSystem::Shape::Box:
					local = { (random() - 0.5f) * d.size.x, (random() - 0.5f) * d.size.y, (random() - 0.5f) * d.size.z };
					break;
				case scene::ParticleSystem::Shape::Sphere:
				{
					const float r = d.size.x * std::cbrt(random()), a = random() * 2 * std::numbers::pi_v<float>, z = random() * 2 - 1, h = std::sqrt(1 - z * z);
					local = { r * h * std::cos(a), r * h * std::sin(a), r * z };
					break;
				}
				case scene::ParticleSystem::Shape::Cylinder:
				{
					const float r = d.size.x * std::sqrt(random()), a = random() * 2 * std::numbers::pi_v<float>;
					local = { r * std::cos(a), r * std::sin(a), (random() - 0.5f) * d.size.y };
					break;
				}
				default:
					break;
				}
				const float decl = d.declination + (random() * 2 - 1) * d.declinationVariation;
				const float planar = d.planarAngle + (random() * 2 - 1) * d.planarAngleVariation;
				const Vec3 dir{ std::sin(decl) * std::cos(planar), std::sin(decl) * std::sin(planar), std::cos(decl) };
				const float speed = d.speed + (random() - 0.5f) * d.speedVariation;
				Particle p;
				// (the emitter's size, speed and particles are in the system's scale, not the emitter
				// node's: the nuclear explosion's, fx_explosion_nuke.nif, emitter nodes 1, systems 0.21
				// to 0.25; in Wine its dust stays close round the stalk)
				p.position = emitter.translation + emitter.rotation * (local * frame.scale);
				p.velocity = normalize(emitter.vector(dir)) * (speed * frame.scale);
				if (!d.worldSpace)
				{
					p.position = toFrame.point(p.position);
					p.velocity = toFrame.vector(p.velocity) * toFrame.scale;
				}
				p.life = std::max(0.05f, d.lifeSpan + (random() - 0.5f) * d.lifeSpanVariation);
				p.age = early;
				p.position = p.position + p.velocity * early;
				p.radius = std::max(0.0f, d.radius + (random() - 0.5f) * d.radiusVariation) * (d.worldSpace ? frame.scale : 1);
				if (d.spins)
				{
					p.spinSpeed = d.spinSpeed + (random() * 2 - 1) * d.spinSpeedVariation;
					if (d.spinRandomSign && random() < 0.5f)
						p.spinSpeed = -p.spinSpeed;
					p.spin = d.spinAngle + (random() * 2 - 1) * d.spinAngleVariation;
				}
				s.particles.push_back(p);
			}
		}
	}

	scene::Material Particles::material(size_t system) const
	{
		if (system >= m_systems.size())
			return {};
		const System& s = m_systems[system];
		scene::Material m = s.desc->material;
		const auto now = [&](const auto& track) { return sample(track.keys, timeOf(track.start, track.stop, track.frequency, track.loop, s.time)); };
		if (!s.desc->alpha.keys.keys.empty())
			m.alpha = now(s.desc->alpha);
		if (!s.desc->emissive.keys.keys.empty())
		{
			const Vec3 c = now(s.desc->emissive);
			m.emissive = { c.x, c.y, c.z };
		}
		return m;
	}

	void Particles::quads(size_t system, std::span<const Affine> world, Vec3 right, Vec3 up, std::vector<scene::Vertex>& out) const
	{
		if (system >= m_systems.size())
			return;
		const System& s = m_systems[system];
		const scene::ParticleSystem& d = *s.desc;
		const Affine frame = d.node >= 0 && size_t(d.node) < world.size() ? world[size_t(d.node)] : Affine{};
		const Vec3 normal = normalize(cross(up, right));
		const scene::Material material = this->material(system);
		for (const Particle& p : s.particles)
		{
			// (grown in, faded out: its size)
			float grow = 1;
			if (d.growTime > 0 && p.age < d.growTime)
				grow = p.age / d.growTime;
			if (d.fadeTime > 0 && p.life - p.age < d.fadeTime)
				grow = std::min(grow, (p.life - p.age) / d.fadeTime);
			const float r = p.radius * grow * (d.worldSpace ? 1 : frame.scale);
			if (r <= 0)
				continue;
			const Vec3 at = d.worldSpace ? p.position : frame.point(p.position);
			nif::Color4 c = d.colorKeys.keys.empty() ? d.color : sample(d.colorKeys, p.age / p.life);
			// Lit with its colour as the material's ambient and diffuse (NiVertexColorProperty: source
			// AMB_DIFF, lighting E_A_D), a particle is emissive + light * colour, cut at 1.  In Wine
			// the light counts as 1: the great people's highlights add emissive + colour track (the
			// prophet's, emissive 1 1 1, the same light to red, green and blue though its track's
			// blue falls to 0.6; the scientist's, emissive 0 0.71 1, as much green as blue; the
			// merchant's, emissive 1 1 0, a quarter as much blue as red).
			if (material.vertexColorMode == 2 && material.lightingMode == 1)
			{
				c.r = std::min(1.0f, material.emissive.r + c.r);
				c.g = std::min(1.0f, material.emissive.g + c.g);
				c.b = std::min(1.0f, material.emissive.b + c.b);
			}
			// With the vertex colour ignored (source IGNORE) its colour is the material's own, however its
			// colour track goes: emissive + light * diffuse, the light counted as 1 as above.  Seen in
			// Wine: the rifle shot's star and streak (fx_rifleblast_modern.nif: emissive 0.65 0.29 0,
			// diffuse 0, its track white) are yellow.  Its diffuse counts with lighting E too: the omen
			// horseman's fire (OMEN_HORSEMAN_EFFECT.nif: emissive 0.22 0.27 0, diffuse 1 1 1) has its
			// texture's own colours in Wine, white to orange, not yellow-green.
			// The track's alpha is left out with its colours: in Wine the flash and its streaks stay as
			// bright and shrink away, they do not fade.
			if (material.vertexColorMode == 0)
			{
				c.r = std::min(1.0f, material.emissive.r + material.diffuse.r);
				c.g = std::min(1.0f, material.emissive.g + material.diffuse.g);
				c.b = std::min(1.0f, material.emissive.b + material.diffuse.b);
				c.a = material.alpha;
			}
			const uint32_t color = pack(c.r, c.g, c.b, c.a);
			const float cs = std::cos(p.spin), sn = std::sin(p.spin);
			const Vec3 rx = (right * cs + up * sn) * r, uy = (up * cs - right * sn) * r;
			const Vec3 corners[4] = { at - rx - uy, at + rx - uy, at + rx + uy, at - rx + uy };
			const Vec2 uvs[4] = { { 0, 1 }, { 1, 1 }, { 1, 0 }, { 0, 0 } };
			for (const int i : { 0, 1, 2, 0, 2, 3 })
			{
				scene::Vertex v;
				v.position = corners[i];
				v.normal = normal;
				v.uv = uvs[i];
				v.color = color;
				v.weights[0] = 255;
				out.push_back(v);
			}
		}
	}
}
