// Checks the pull on a firework's star (src/render/Particles.cpp) with the numbers of the original's
// fx_fireworks_red.nif, drawn at half its size as CIV4EffectInfos.xml has it: it rises to the plane
// of its gravity, hangs there and falls, however many pictures a second there are (the pull only
// just stops it, so a coarse step would let it fly past).

#include "render/Particles.h"

#include <cstdio>

using namespace oc4;

namespace
{
	int failures = 0;

	void check(bool ok, const char* what, int fps, float height)
	{
		if (!ok)
		{
			std::printf("FAILED: %s at %d pictures a second: height %.1f\n", what, fps, height);
			++failures;
		}
	}
}

int main()
{
	scene::Model model;
	scene::ParticleSystem star;
	star.node = 0;
	star.emitterNode = 0;
	star.maxParticles = 1;
	star.speed = 37.5f;
	star.radius = 1;
	star.lifeSpan = 6.67f;
	star.birthRate = 1000;
	star.start = 0;
	star.stop = 100;
	scene::ParticleSystem::Gravity gravity;
	gravity.node = 1;
	gravity.axis = { 0, 0, -1 };
	gravity.decay = 0.72f;
	gravity.strength = 162;
	star.gravity.push_back(gravity);
	model.particles.push_back(star);

	// (its emitter at the ground, its gravity's plane 33.492 over it, all at half size)
	Affine emitter, plane;
	emitter.scale = plane.scale = 0.5f;
	plane.translation = { 0, 0, 16.746f };
	const std::vector<Affine> world{ emitter, plane };
	const std::vector<uint8_t> visible{ 1, 1 };

	for (const int fps : { 240, 120, 60, 45, 30, 25, 20, 15, 10, 6 })
	{
		render::Particles particles(model, 1);
		const auto height = [&]
		{
			std::vector<scene::Vertex> quad;
			particles.quads(0, world, { 1, 0, 0 }, { 0, 0, 1 }, quad);
			Bounds box;
			for (const scene::Vertex& v : quad)
				box.add(v.position);
			return quad.empty() ? -1000.0f : box.center().z;
		};
		float at = 0, hung = 0, fell = 0;
		// (half again as fast as the clock, the effect's fUpdateRate)
		while (at < 5)
		{
			particles.update(model, 1.5f / float(fps), world, visible);
			at += 1.5f / float(fps);
			if (at <= 1.65f)
				hung = height();
			fell = height();
		}
		check(hung > 14 && hung < 23, "hangs at the plane after 1.6 s", fps, hung);
		check(fell > -45 && fell < -25, "has fallen after 5 s", fps, fell);
	}

	if (failures == 0)
		std::printf("particle gravity: ok\n");
	return failures == 0 ? 0 : 1;
}
