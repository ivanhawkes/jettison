// The particles' CPU half and the shaders' own source (render/Particles.h): each emitter's share of
// the pool and its births, and particles.glsl's births, steps, sort and soft edge, and
// particle_landing.glsl's landings before a camera and surfaces held here, compiled as C++.

#include <doctest/doctest.h>

#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <utility>
#include <vector>

#include <jettison/render/Particles.h>
#include <jettison/render/Plants.h>
#include <jettison/scene/Components.h>

// particles.glsl compiled as C++, the source particles.comp runs: it is written in the subset of GLSL
// that GLM accepts. SurfaceAt is the frame's depth and normals there, and the surfaces below here.
namespace Glsl
{
using namespace glm;
#include "particles.glsl"
vec4 SurfaceAt(vec3 at);
#include "particle_landing.glsl"
#include "particle_sheet.glsl"
#include "particle_volume.glsl"
} // namespace Glsl

using namespace Jettison::Render;
using doctest::Approx;
using Jettison::Scene::ParticleEmitterComponent;

namespace
{
// A box the camera may see, in the system frame.
struct Box
{
	glm::dvec3 min;
	glm::dvec3 max;
};

// What a landing particle meets: the boxes the camera sees, and the camera, which looks along its
// view's -Z.
struct Seen
{
	std::vector<Box> boxes;
	glm::dvec3 camera{0.0};
	glm::dmat3 view{1.0};
} g_seen;

// The breadth of the test camera's pixel, a metre off: 960 across a view of 90 degrees.
constexpr double kPixel = 2.0 / 960.0;


Glsl::Emitter ToShader(const GpuEmitter &emitter)
{
	Glsl::Emitter shader{
	    emitter.frameToRender,
	    emitter.origin,
	    emitter.previous,
	    emitter.axis,
	    emitter.motion,
	    emitter.inherited,
	    emitter.shape,
	    emitter.colorStart,
	    emitter.colorEnd,
	    emitter.albedo,
	    emitter.layering,
	    emitter.pull,
	    emitter.slots,
	    emitter.spawn,
	    emitter.picture,
	    emitter.wind,
	    {}};
	for (std::size_t point = 0; point < emitter.points.size(); ++point)
		shader.points[point] = {emitter.points[point].color, emitter.points[point].look};
	return shader;
}


GpuParticle SpawnParticle(
    const GpuEmitter &emitter, std::uint32_t serial, std::uint32_t birth, std::uint32_t births)
{
	const Glsl::Particle particle = Glsl::SpawnParticle(ToShader(emitter), serial, birth, births);
	return {particle.positionAge, particle.velocityLifetime};
}


GpuParticle StepParticle(
    const GpuParticle &particle, float seconds, float drag, const glm::vec3 &pull = glm::vec3{0.0f})
{
	const Glsl::Particle stepped =
	    Glsl::StepParticle({particle.positionAge, particle.velocityLifetime}, seconds, drag, pull);
	return {stepped.positionAge, stepped.velocityLifetime};
}


EmitterInput At(std::uint64_t key, const ParticleEmitterComponent &emitter, const glm::dvec3 &where)
{
	EmitterInput input;
	input.key = key;
	input.emitter = &emitter;
	input.world = glm::translate(glm::dmat4{1.0}, where);
	input.frameKey = key;
	input.frame = input.world;
	return input;
}


// particles.comp's main over a pool held here: an emitter's slots emptied when it says so, then each
// born into or stepped.
void Dispatch(std::vector<GpuParticle> &slots, const GpuEmitter &emitter)
{
	for (std::uint32_t local = 0; local < emitter.slots.y; ++local)
	{
		GpuParticle &particle = slots[emitter.slots.x + local];
		if (emitter.spawn.z != 0u)
			particle.velocityLifetime.w = 0.0f;
		const std::uint32_t birth = Glsl::BirthOf(local, emitter.slots.z, emitter.slots.y);
		if (static_cast<std::uint32_t>(emitter.layering.w) != Glsl::kLandingPasses)
		{
			const Glsl::Emitter shader = ToShader(emitter);
			const std::uint32_t serial = Glsl::SerialOf(shader, local);
			Glsl::Particle landing{particle.positionAge, particle.velocityLifetime};
			float seconds = glm::uintBitsToFloat(emitter.spawn.w);
			if (birth < emitter.slots.w)
			{
				landing = Glsl::BornParticle(shader, serial, birth, emitter.slots.w);
				seconds = Glsl::BirthAge(shader, birth, emitter.slots.w);
			}
			if (landing.velocityLifetime.w > 0.0f)
				landing = Glsl::StepLandingParticle(shader, landing, seconds, serial);
			particle = {landing.positionAge, landing.velocityLifetime};
		}
		else if (birth < emitter.slots.w)
			particle = SpawnParticle(emitter, emitter.spawn.x + birth, birth, emitter.slots.w);
		else if (particle.velocityLifetime.w > 0.0f)
			particle = StepParticle(
			    particle, glm::uintBitsToFloat(emitter.spawn.w), emitter.motion.z,
			    glm::vec3{emitter.pull});
	}
}


// particles_sort.comp's passes over an emitter's (key, slot) elements held here: a pair whose second
// is past them left alone, each run's steps taken in turn as its workgroup takes them between its
// barriers, and a step across runs pair by pair.
void Sort(std::vector<glm::uvec2> &elements)
{
	const auto count = static_cast<std::uint32_t>(elements.size());
	const auto exchange = [&](std::uint32_t low, std::uint32_t high)
	{
		if (high < count && Glsl::ParticleSortsBefore(elements[high], elements[low]))
			std::swap(elements[low], elements[high]);
	};
	for (const ParticleSortPass &pass : ParticleSortPasses(count))
	{
		if (pass.kind == ParticleSortKind::Across)
		{
			for (std::uint32_t pair = 0; pair < pass.groups * kParticleSortGroupSize; ++pair)
			{
				const std::uint32_t low = Glsl::ParticleSortFirst(pair, pass.stride);
				exchange(low, Glsl::ParticleSortPartner(low, pass.width, pass.stride));
			}
			continue;
		}
		const bool whole = pass.kind == ParticleSortKind::Blocks;
		const std::uint32_t lastWidth = whole ? kParticleSortBlock : pass.width;
		for (std::uint32_t run = 0; run < pass.groups; ++run)
		{
			const std::uint32_t start = run * kParticleSortBlock;
			for (std::uint32_t width = whole ? 2 : pass.width; width <= lastWidth; width *= 2)
				for (std::uint32_t stride = whole ? width / 2 : kParticleSortBlock / 2; stride > 0;
				     stride /= 2)
					for (std::uint32_t local = 0; local < kParticleSortGroupSize; ++local)
					{
						const std::uint32_t low = Glsl::ParticleSortFirst(local, stride);
						exchange(start + low, start + Glsl::ParticleSortPartner(low, width, stride));
					}
		}
	}
}


std::vector<EmitterDraw> Step(
    ParticlePool &pool, const std::vector<EmitterInput> &inputs, double seconds)
{
	std::vector<EmitterDraw> draws;
	pool.Update(inputs, glm::dvec3{0.0}, seconds, draws);
	return draws;
}


// Sparks thrown at a cue from a place upright over a deck, as a dying lamp's are, and seen by a camera
// that moves: each frame's slots, by frames so many a second. The camera is where `camera` says at a
// time.
template <typename Camera>
std::vector<std::vector<GpuParticle>> Throw(
    const ParticleEmitterComponent &emitter, const glm::dvec3 &from, int rate, double seconds,
    const Camera &camera)
{
	ParticlePool pool{256};
	std::vector<GpuParticle> slots(256);
	ParticleEmitterComponent thrown = emitter;
	thrown.active = false;
	thrown.pulses = 0;
	std::vector<std::vector<GpuParticle>> frames;
	for (int frame = 0; frame < static_cast<int>(seconds * rate); ++frame)
	{
		g_seen.camera = camera(static_cast<double>(frame) / rate);
		EmitterInput input = At(1, thrown, from);
		input.frameKey = 2;
		input.frame = glm::dmat4{1.0};
		std::vector<EmitterDraw> draws;
		pool.Update(std::vector{input}, g_seen.camera, 1.0 / rate, draws);
		for (const EmitterDraw &draw : draws)
			Dispatch(slots, draw.gpu);
		frames.push_back(slots);
		thrown.pulses = 1;
	}
	return frames;
}


ParticleEmitterComponent Sparks()
{
	ParticleEmitterComponent emitter;
	emitter.burst = 120;
	emitter.lifetime = 3.0f;
	emitter.lifetimeJitter = 0.3f;
	emitter.speed = 4.0f;
	emitter.speedJitter = 0.8f;
	emitter.spread = 1.3f;
	emitter.drag = 0.5f;
	emitter.size = {0.01f, 0.004f};
	emitter.pull = {0.0f, -9.81f, 0.0f};
	emitter.landing = Jettison::Scene::ParticleLanding::Bounce;
	emitter.capacity = 128;
	return emitter;
}


bool Alive(const GpuParticle &particle)
{
	return particle.velocityLifetime.w > 0.0f;
}


constexpr Box kDeck{{-20.0, -0.5, -40.0}, {20.0, 0.0, 10.0}};
} // namespace


// What a ray through the middle of the point's pixel meets first, as the prepass draws it.
glm::vec4 Glsl::SurfaceAt(glm::vec3 at)
{
	const glm::dvec3 inView = g_seen.view * glm::dvec3{at};
	if (inView.z >= 0.0)
		return glm::vec4{0.0f};
	const glm::dvec2 across = glm::dvec2{inView} / -inView.z;
	if (std::abs(across.x) >= 1.0 || std::abs(across.y) >= 1.0)
		return glm::vec4{0.0f};
	const glm::dvec2 middle = (glm::floor(across / kPixel) + 0.5) * kPixel;
	const glm::dvec3 ray = glm::transpose(g_seen.view) * glm::dvec3{middle, -1.0};
	double nearest = 1.0e9;
	glm::dvec3 normal{0.0};
	for (const Box &box : g_seen.boxes)
	{
		const glm::dvec3 one = (box.min - g_seen.camera) / ray;
		const glm::dvec3 two = (box.max - g_seen.camera) / ray;
		const glm::dvec3 in = glm::min(one, two);
		const glm::dvec3 out = glm::max(one, two);
		const double enters = std::max({in.x, in.y, in.z});
		if (enters <= 0.0 || enters >= nearest || enters > std::min({out.x, out.y, out.z}))
			continue;
		nearest = enters;
		const int axis = enters == in.x ? 0 : enters == in.y ? 1 : 2;
		normal = glm::dvec3{0.0};
		normal[axis] = ray[axis] > 0.0 ? -1.0 : 1.0;
	}
	return {glm::vec3{normal}, static_cast<float>(-glm::dot(normal, ray * nearest))};
}


TEST_CASE("Particles: an emitter keeps its share of the pool while it is drawn, and gives it up after")
{
	ParticlePool pool{256};
	ParticleEmitterComponent small;
	small.capacity = 10;

	// A particle each on its first frame, so each is drawn: one with nothing alive is not.
	small.burst = 1;
	ParticleEmitterComponent large;
	large.capacity = 150;
	large.burst = 1;

	// Shares start at a workgroup's multiple: 64 for ten, 192 for 150.
	auto draws = Step(pool, {At(1, small, {}), At(2, large, {})}, 0.0);
	REQUIRE(draws.size() == 2);
	CHECK(draws[0].gpu.slots.x == 0u);
	CHECK(draws[0].gpu.slots.y == 10u);
	CHECK(draws[1].gpu.slots.x == 64u);
	CHECK(pool.UsedSlots() == 256u);

	// A new emitter's slots are emptied on its first frame, and not after.
	CHECK(draws[0].gpu.spawn.z == 1u);
	draws = Step(pool, {At(1, small, {}), At(2, large, {})}, 0.0);
	CHECK(draws[0].gpu.spawn.z == 0u);

	// No room for a third; it is left out, and counted.
	ParticleEmitterComponent third;
	third.capacity = 1;
	third.burst = 1;
	draws = Step(pool, {At(1, small, {}), At(2, large, {}), At(3, third, {})}, 0.0);
	CHECK(draws.size() == 2);
	CHECK(pool.Refused() == 1u);

	// The first gone, the third fits where it was, and is emptied before its births.
	draws = Step(pool, {At(2, large, {}), At(3, third, {})}, 0.0);
	REQUIRE(draws.size() == 2);
	CHECK(draws[1].gpu.slots.x == 0u);
	CHECK(draws[1].gpu.spawn.z == 1u);
	CHECK(pool.Refused() == 0u);

	// All gone, the free ranges join up again: one emitter takes the whole pool.
	Step(pool, {}, 0.0);
	CHECK(pool.UsedSlots() == 0u);
	ParticleEmitterComponent whole;
	whole.capacity = 256;
	whole.burst = 1;
	CHECK(Step(pool, {At(4, whole, {})}, 0.0).size() == 1);

	// Asking for another capacity is new slots, emptied.
	whole.capacity = 64;
	draws = Step(pool, {At(4, whole, {})}, 0.0);
	REQUIRE(draws.size() == 1);
	CHECK(draws[0].gpu.slots.y == 64u);
	CHECK(draws[0].gpu.spawn.z == 1u);
}


TEST_CASE("Particles: births follow the rate across frames, with a burst first and on each pulse")
{
	ParticlePool pool{1024};
	ParticleEmitterComponent emitter;
	emitter.rate = 30.0f;
	emitter.burst = 5;
	emitter.capacity = 100;

	std::uint32_t born = 0;
	std::uint32_t serial = 0;
	std::uint32_t cursor = 0;
	for (int frame = 0; frame < 60; ++frame)
	{
		const auto draws = Step(pool, {At(1, emitter, {})}, 1.0 / 60.0);
		REQUIRE(draws.size() == 1);

		// Each frame's births follow on from the last's, round the ring, numbered in order.
		CHECK(draws[0].gpu.spawn.x == serial);
		CHECK(draws[0].gpu.slots.z == cursor);
		born += draws[0].gpu.slots.w;
		serial += draws[0].gpu.slots.w;
		cursor = (cursor + draws[0].gpu.slots.w) % emitter.capacity;
	}

	// A second at 30 a second, and the first frame's burst; the carry may hold back the last one.
	CHECK(born >= 34u);
	CHECK(born <= 35u);

	// A pulse is another burst; an emitter that is not active makes none at its rate.
	emitter.active = false;
	emitter.pulses = 2;
	auto draws = Step(pool, {At(1, emitter, {})}, 1.0);
	CHECK(draws[0].gpu.slots.w == 10u);
	draws = Step(pool, {At(1, emitter, {})}, 1.0);
	CHECK(draws[0].gpu.slots.w == 0u);

	// No more at once than it has slots, and a long frame counts as a quarter of a second.
	emitter.active = true;
	emitter.rate = 1000.0f;
	draws = Step(pool, {At(1, emitter, {})}, 10.0);
	CHECK(draws[0].gpu.slots.w == 100u);
	CHECK(draws[0].gpu.previous.w == Approx(0.25));

	// Stopped, it is drawn while what it made lives, its second, and not after: it keeps its slots.
	emitter.active = false;
	for (int frame = 0; frame < 3; ++frame)
		CHECK(Step(pool, {At(1, emitter, {})}, 0.25).size() == 1);
	Step(pool, {At(1, emitter, {})}, 0.25);
	CHECK(Step(pool, {At(1, emitter, {})}, 0.1).empty());
	CHECK(pool.UsedSlots() == 128u);

	// Born into again, its slots are emptied: the step that would have ended what they held was never
	// dispatched.
	emitter.pulses = 3;
	draws = Step(pool, {At(1, emitter, {})}, 0.1);
	REQUIRE(draws.size() == 1);
	CHECK(draws[0].gpu.slots.w == 5u);
	CHECK(draws[0].gpu.spawn.z == 1u);
}


TEST_CASE("Particles: an emitter's births go on in the same order over frames that were not stepped")
{
	ParticleEmitterComponent emitter;
	emitter.rate = 60.0f;
	emitter.lifetime = 1.0f;
	emitter.capacity = 64;
	ParticlePool stepped{4096};
	ParticlePool skipped{4096};
	std::vector<EmitterDraw> draws;
	const std::vector<EmitterInput> inputs{At(1, emitter, {})};
	for (int frame = 0; frame < 30; ++frame)
	{
		draws.clear();
		stepped.Update(inputs, {}, 1.0 / 30.0, draws);
		draws.clear();
		skipped.Update(inputs, {}, 1.0 / 30.0, draws);
		skipped.LeaveUnstepped();
	}
	std::vector<EmitterDraw> left;
	stepped.Update(inputs, {}, 1.0 / 30.0, left);
	draws.clear();
	skipped.Update(inputs, {}, 1.0 / 30.0, draws);
	REQUIRE(left.size() == 1);
	REQUIRE(draws.size() == 1);
	CHECK(left[0].gpu.slots == draws[0].gpu.slots);
	CHECK(left[0].gpu.spawn.x == draws[0].gpu.spawn.x);

	// Its slots hold nothing it made meanwhile, and are emptied.
	CHECK(left[0].gpu.spawn.z == 0u);
	CHECK(draws[0].gpu.spawn.z == 1u);
}


TEST_CASE("Particles: a pulse after an idle frame inherits the velocity its emitter moved with")
{
	ParticlePool pool{kParticleGroupSize};
	ParticleEmitterComponent emitter;
	emitter.active = false;
	emitter.capacity = 2;
	emitter.burst = 1;
	const auto frame = [&](double along)
	{
		EmitterInput input = At(1, emitter, {along, 0.0, 0.0});
		input.frame = glm::dmat4{1.0};
		return Step(pool, {input}, 0.1);
	};

	// Idle a frame, then pulsed on the move: its slots are emptied first, and its births are spread
	// along the way it came.
	CHECK(frame(0.0).empty());
	emitter.pulses = 1;
	const auto draws = frame(2.0);
	REQUIRE(draws.size() == 1);
	CHECK(draws[0].gpu.spawn.z == 1u);
	CHECK(draws[0].gpu.previous.x == Approx(0.0));
	CHECK(draws[0].gpu.inherited.x == Approx(20.0));
}


TEST_CASE("Particles: a pulse after a pause leaves every slot it does not reach empty")
{
	ParticlePool pool{kParticleGroupSize};
	std::vector<GpuParticle> slots(kParticleGroupSize);
	ParticleEmitterComponent emitter;
	emitter.active = false;
	emitter.capacity = 2;
	emitter.burst = 1;
	emitter.lifetime = 1.0f;
	emitter.lifetimeJitter = 0.0f;
	const auto frame = [&](double seconds)
	{
		const auto draws = Step(pool, {At(1, emitter, {})}, seconds);
		for (const EmitterDraw &draw : draws)
			Dispatch(slots, draw.gpu);
		return draws.size();
	};

	// One particle, in the first slot, through its second; the frame that reaches its end is not
	// dispatched, so the slot still holds it, three quarters of a second old.
	frame(0.25);
	emitter.pulses = 1;
	CHECK(frame(0.25) == 1);
	for (int step = 0; step < 3; ++step)
		CHECK(frame(0.25) == 1);
	CHECK(frame(0.25) == 0);
	CHECK(slots[0].velocityLifetime.w > 0.0f);

	// The next pulse's particle goes in the second slot, and the first is not alive again.
	emitter.pulses = 2;
	CHECK(frame(0.1) == 1);
	CHECK(slots[1].velocityLifetime.w > 0.0f);
	CHECK(slots[0].velocityLifetime.w == 0.0f);

	// A shorter lifetime for the next births does not end the one alive: it is drawn to its end.
	emitter.lifetime = 0.1f;
	emitter.pulses = 3;
	CHECK(frame(0.25) == 1);
	CHECK(frame(0.25) == 1);
	CHECK(slots[1].velocityLifetime.w > 0.0f);
}


TEST_CASE("Particles: a warm emitter's first frame is born a lifetime, spread through it, or what fits")
{
	ParticlePool pool{1024};
	ParticleEmitterComponent emitter;
	emitter.rate = 30.0f;
	emitter.lifetime = 2.0f;
	emitter.capacity = 100;
	emitter.warm = true;

	// Two seconds at 30 a second, the oldest nearly a lifetime old and the youngest just born.
	auto draws = Step(pool, {At(1, emitter, {})}, 1.0 / 60.0);
	REQUIRE(draws.size() == 1);
	const GpuEmitter first = draws[0].gpu;
	CHECK(first.slots.w == 60u);
	CHECK(first.previous.w == Approx(2.0));
	CHECK(SpawnParticle(first, 0, 0, 60).positionAge.w == Approx(2.0 * 59.0 / 60.0));
	CHECK(SpawnParticle(first, 59, 59, 60).positionAge.w == Approx(0.0));
	CHECK(SpawnParticle(first, 0, 0, 60).velocityLifetime.w > 0.0f);

	// After it, a frame's births at its rate over the frame's seconds.
	draws = Step(pool, {At(1, emitter, {})}, 0.1);
	CHECK(draws[0].gpu.slots.w == 3u);
	CHECK(draws[0].gpu.previous.w == Approx(0.1));

	// One whose slots cannot hold a lifetime is born as many as they hold, over the time they last.
	ParticlePool small{1024};
	ParticleEmitterComponent narrow = emitter;
	narrow.capacity = 40;
	draws = Step(small, {At(1, narrow, {})}, 1.0 / 60.0);
	REQUIRE(draws.size() == 1);
	CHECK(draws[0].gpu.slots.w == 40u);
	CHECK(draws[0].gpu.previous.w == Approx(40.0 / 30.0));

	// A cold one starts with a frame's births.
	ParticlePool cold{1024};
	ParticleEmitterComponent started = emitter;
	started.warm = false;
	draws = Step(cold, {At(1, started, {})}, 0.1);
	REQUIRE(draws.size() == 1);
	CHECK(draws[0].gpu.slots.w == 3u);
}


TEST_CASE("Particles: a pulse while inactive leaves a warm emitter its first active frame's warm-up")
{
	ParticlePool pool{1024};
	ParticleEmitterComponent emitter;
	emitter.rate = 30.0f;
	emitter.lifetime = 2.0f;
	emitter.capacity = 100;
	emitter.burst = 1;
	emitter.warm = true;
	emitter.active = false;

	// Known to the pool, then pulsed once: a particle in slots that are no longer new.
	Step(pool, {At(1, emitter, {})}, 0.1);
	emitter.pulses = 1;
	auto draws = Step(pool, {At(1, emitter, {})}, 0.1);
	REQUIRE(draws.size() == 1);
	CHECK(draws[0].gpu.slots.w == 1u);
	CHECK(draws[0].gpu.spawn.z == 1u);

	// Made active, it is born the two seconds and its burst, and the pulse's particle, which no birth
	// reaches, is stepped by this frame's seconds and not the two.
	emitter.active = true;
	draws = Step(pool, {At(1, emitter, {})}, 0.1);
	REQUIRE(draws.size() == 1);
	CHECK(draws[0].gpu.slots.w == 61u);
	CHECK(draws[0].gpu.previous.w == Approx(2.0));
	CHECK(draws[0].gpu.spawn.z == 0u);
	CHECK(glm::uintBitsToFloat(draws[0].gpu.spawn.w) == Approx(0.1));
}


TEST_CASE("Particles: a warm emitter whose slots fill is born all of them, whatever the rounding")
{
	// The slots' time at the rate, multiplied back by the rate, is a whole number up to rounding:
	// 1 / 49 * 49 is 0.9999999999999999, which floors to none.
	for (std::uint32_t capacity = 1; capacity < 49; ++capacity)
	{
		ParticlePool pool{1024};
		ParticleEmitterComponent emitter;
		emitter.rate = 49.0f;
		emitter.lifetime = 1.0f;
		emitter.capacity = capacity;
		emitter.warm = true;
		const auto draws = Step(pool, {At(1, emitter, {})}, 1.0 / 60.0);
		CAPTURE(capacity);
		REQUIRE(draws.size() == 1);
		CHECK(draws[0].gpu.slots.w == capacity);
	}
}


TEST_CASE("Particles: an emitter is placed in its particles' frame, and moves through it")
{
	ParticlePool pool{256};
	ParticleEmitterComponent emitter;
	emitter.spread = 0.5f;

	// The frame a scaled, turned body far off; the emitter a little way from it, pointing along X.
	const glm::dvec3 centre{1.0e9, 0.0, 0.0};
	const glm::dmat4 frame = glm::scale(
	    glm::rotate(glm::translate(glm::dmat4{1.0}, centre), glm::half_pi<double>(), {0.0, 1.0, 0.0}),
	    glm::dvec3{6.0e6});
	EmitterInput input;
	input.key = 1;
	input.emitter = &emitter;
	input.frameKey = 2;
	input.frame = frame;
	input.world = glm::rotate(
	    glm::translate(glm::dmat4{1.0}, centre + glm::dvec3{0.0, 10.0, 0.0}), -glm::half_pi<double>(),
	    {0.0, 1.0, 0.0});
	const glm::dvec3 camera = centre + glm::dvec3{0.0, 0.0, 50.0};
	std::vector<EmitterDraw> draws;
	pool.Update(std::vector{input}, camera, 0.1, draws);
	REQUIRE(draws.size() == 1);
	const GpuEmitter &gpu = draws[0].gpu;

	// The frame's scale is not in it, and its centre is taken off the camera's in double precision.
	CHECK(glm::length(glm::vec3{gpu.frameToRender[0]}) == Approx(1.0));
	CHECK(gpu.frameToRender[3].z == Approx(-50.0));
	CHECK(gpu.origin.y == Approx(10.0));
	CHECK(gpu.axis.w == Approx(std::cos(0.5)));

	// Sent along the world's +X, the emitter's -Z: in the frame, turned a quarter about Y, that is +Z.
	CHECK(gpu.axis.z == Approx(1.0).epsilon(1e-6));
	CHECK(gpu.inherited.y == Approx(0.0));
	CHECK(draws[0].bounds.centre.z == Approx(-50.0));

	// Moved 2 m up through its frame in a tenth of a second: born at 20 m/s, spread from where it was.
	input.world[3].y += 2.0;
	draws.clear();
	pool.Update(std::vector{input}, camera, 0.1, draws);
	CHECK(draws[0].gpu.inherited.y == Approx(20.0));
	CHECK(draws[0].gpu.previous.y == Approx(10.0));
	CHECK(draws[0].gpu.origin.y == Approx(12.0));
}


TEST_CASE("Particles: particles.glsl's births are in the cone, the sphere and the speeds given")
{
	GpuEmitter emitter;
	emitter.origin = {1.0f, 2.0f, 3.0f, 0.5f};
	emitter.previous = {1.0f, 2.0f, 3.0f, 0.0f};
	emitter.axis = {0.0f, 1.0f, 0.0f, std::cos(0.3f)};
	emitter.motion = {10.0f, 0.5f, 0.0f, 2.0f};
	emitter.inherited = {0.0f, 0.0f, 0.0f, 0.25f};
	emitter.spawn = {0u, 7u, 0u, 0u};
	double meanRandom = 0.0;
	for (std::uint32_t serial = 0; serial < 2000; ++serial)
	{
		const GpuParticle particle = SpawnParticle(emitter, serial, 0, 1);
		const glm::vec3 position{particle.positionAge};
		const glm::vec3 velocity{particle.velocityLifetime};
		CHECK(glm::length(position - glm::vec3{emitter.origin}) <= 0.5f + 1e-5f);
		const float speed = glm::length(velocity);
		CHECK(speed >= 5.0f - 1e-4f);
		CHECK(speed <= 10.0f + 1e-4f);
		CHECK(glm::dot(velocity / speed, glm::vec3{emitter.axis}) >= emitter.axis.w - 1e-5f);
		CHECK(particle.velocityLifetime.w >= 1.5f - 1e-5f);
		CHECK(particle.velocityLifetime.w <= 2.0f);
		CHECK(particle.positionAge.w == 0.0f);
		const float random = Glsl::ParticleRandom(7u, serial, 0u);
		CHECK(random >= 0.0f);
		CHECK(random < 1.0f);
		meanRandom += random;
	}
	CHECK(meanRandom / 2000.0 == Approx(0.5).epsilon(0.03));

	// The same serial is the same particle, and another is not.
	CHECK(SpawnParticle(emitter, 3, 0, 1).positionAge == SpawnParticle(emitter, 3, 0, 1).positionAge);
	CHECK(SpawnParticle(emitter, 3, 0, 1).positionAge != SpawnParticle(emitter, 4, 0, 1).positionAge);

	// Births through a frame: the last at its end, the first a share of it earlier, and older.
	emitter.previous = {0.0f, 0.0f, 0.0f, 0.1f};
	emitter.origin = {1.0f, 0.0f, 0.0f, 0.0f};
	emitter.motion = {0.0f, 0.0f, 0.0f, 2.0f};
	const GpuParticle last = SpawnParticle(emitter, 0, 3, 4);
	const GpuParticle first = SpawnParticle(emitter, 1, 0, 4);
	CHECK(last.positionAge.x == Approx(1.0));
	CHECK(last.positionAge.w == Approx(0.0));
	CHECK(first.positionAge.x == Approx(0.25));
	CHECK(first.positionAge.w == Approx(0.075));
}


TEST_CASE(
    "Particles: particles.glsl steps the same path however the frames fall, and empties a slot at its "
    "lifetime")
{
	const GpuParticle start{{0.0f, 0.0f, 0.0f, 0.0f}, {10.0f, 0.0f, 0.0f, 5.0f}};
	const GpuParticle once = StepParticle(start, 1.0f, 0.7f);
	GpuParticle stepped = start;
	for (int frame = 0; frame < 10; ++frame)
		stepped = StepParticle(stepped, 0.1f, 0.7f);
	CHECK(stepped.positionAge.x == Approx(once.positionAge.x).epsilon(1e-5));
	CHECK(stepped.velocityLifetime.x == Approx(once.velocityLifetime.x).epsilon(1e-5));

	// Drag: e^-0.7 of the speed left, and the distance its integral.
	CHECK(once.velocityLifetime.x == Approx(10.0 * std::exp(-0.7)).epsilon(1e-5));
	CHECK(once.positionAge.x == Approx(10.0 * (1.0 - std::exp(-0.7)) / 0.7).epsilon(1e-5));

	// Without drag, it coasts.
	CHECK(StepParticle(start, 2.0f, 0.0f).positionAge.x == Approx(20.0));

	// At its lifetime the slot holds none.
	CHECK(StepParticle(start, 5.0f, 0.0f).velocityLifetime.w == 0.0f);
	CHECK(StepParticle(start, 4.9f, 0.0f).velocityLifetime.w == 5.0f);

	// A slot's birth counts round its ring from the frame's first.
	CHECK(Glsl::BirthOf(7, 7, 10) == 0u);
	CHECK(Glsl::BirthOf(2, 7, 10) == 5u);
	CHECK(Glsl::BirthOf(6, 7, 10) == 9u);
}


TEST_CASE("Particles: an emitter's bounds hold the trail it left in another frame, wherever it goes")
{
	ParticlePool pool{kParticleGroupSize};
	std::vector<GpuParticle> slots(kParticleGroupSize);
	ParticleEmitterComponent emitter;
	emitter.active = false;
	emitter.burst = 4;
	emitter.capacity = 8;
	emitter.lifetime = 2.0f;
	emitter.speed = 0.1f;
	emitter.radius = 0.5f;
	emitter.stretch = 0.5f;

	// Left in a frame of its own 5 m ahead of the camera, then moved 10 m aside and stopped there, a
	// second pulse on the way.
	const auto frame = [&](const glm::dvec3 &where, double seconds)
	{
		EmitterInput input = At(1, emitter, where);
		input.frameKey = 2;
		input.frame = glm::dmat4{1.0};
		std::vector<EmitterDraw> draws;
		pool.Update(std::vector{input}, glm::dvec3{0.0}, seconds, draws);
		if (draws.empty())
			return false;
		Dispatch(slots, draws[0].gpu);

		// Every particle alive, drawn its widest and longest, is inside.
		const Jettison::Math::DSphere &bounds = draws[0].bounds;
		for (const GpuParticle &particle : slots)
		{
			if (particle.velocityLifetime.w <= 0.0f)
				continue;
			const glm::dvec3 at{
			    draws[0].gpu.frameToRender * glm::vec4{glm::vec3{particle.positionAge}, 1.0f}};
			const double reach =
			    0.5 * double{emitter.size.x} +
			    double{glm::length(glm::vec3{particle.velocityLifetime})} * emitter.stretch;
			CHECK(glm::distance(at, bounds.centre) + reach <= bounds.radius + 1.0e-6);
		}
		return true;
	};
	CHECK_FALSE(frame({0.0, 0.0, -5.0}, 0.1));
	emitter.pulses = 1;
	CHECK(frame({0.0, 0.0, -5.0}, 0.1));
	CHECK(frame({0.0, 0.0, -5.0}, 0.1));
	emitter.pulses = 2;
	CHECK(frame({5.0, 0.0, -5.0}, 0.1));
	CHECK(frame({10.0, 0.0, -5.0}, 0.1));
	for (int step = 0; step < 5; ++step)
		CHECK(frame({10.0, 0.0, -5.0}, 0.1));
}

TEST_CASE("Particles: a fringe is sorted behind an emitter whose particles reach about its draw")
{
	std::vector<EmitterDraw> emitters(2);
	emitters[0].bounds = {{0.0, 0.0, -6.0}, 1.5};
	emitters[1].bounds = {{0.0, 0.0, -20.0}, 2.0};
	CHECK(FringeDistance({{0.0, 0.0, -5.0}, 0.2}, emitters) == doctest::Approx(6.0));
	CHECK(FringeDistance({{0.0, 0.0, -7.0}, 0.2}, emitters) == doctest::Approx(7.0));
	CHECK(FringeDistance({{0.0, 0.0, -4.0}, 0.2}, emitters) == doctest::Approx(4.0));
	CHECK(FringeDistance({{0.0, 0.0, -5.0}, 0.2}, {}) == doctest::Approx(5.0));
}


TEST_CASE("Particles: a sort puts an emitter's slots furthest first, equal depths by slot, empty last")
{
	// Few distinct depths, so many are equal, and every seventh slot empty; counts short of a run, a
	// run, past one, and many runs, short of a power of two and at one.
	for (const std::uint32_t count : {1u, 2u, 3u, 100u, 511u, 512u, 513u, 1000u, 1024u, 3000u, 65536u})
	{
		CAPTURE(count);
		std::vector<glm::uvec2> elements(count);
		std::uint32_t state = count;
		for (std::uint32_t slot = 0; slot < count; ++slot)
		{
			state = state * 1664525u + 1013904223u;
			const float key = slot % 7 == 0 ? Glsl::kParticleNoneKey
			                                : -static_cast<float>((state >> 16) % 50) * 0.25f;
			elements[slot] = {glm::floatBitsToUint(key), 1000u + slot};
		}
		std::vector<glm::uvec2> expected = elements;
		std::ranges::sort(
		    expected, [](const glm::uvec2 &element, const glm::uvec2 &other)
		    { return Glsl::ParticleSortsBefore(element, other); });
		Sort(elements);
		CHECK(elements == expected);
	}

	// The furthest first: a key is the depth in view space, most negative furthest.
	CHECK(
	    Glsl::ParticleSortsBefore(
	        {glm::floatBitsToUint(-10.0f), 5u}, {glm::floatBitsToUint(-5.0f), 1u}));
	CHECK(
	    Glsl::ParticleSortsBefore(
	        {glm::floatBitsToUint(-5.0f), 1u}, {glm::floatBitsToUint(-5.0f), 2u}));
	CHECK_FALSE(
	    Glsl::ParticleSortsBefore(
	        {glm::floatBitsToUint(-5.0f), 2u}, {glm::floatBitsToUint(-5.0f), 2u}));
}


TEST_CASE(
    "Particles: a sort's passes are its runs, then each wider merge's steps across them and within")
{
	CHECK(ParticleSortPasses(0).empty());
	const auto one = ParticleSortPasses(kParticleSortBlock);
	REQUIRE(one.size() == 1);
	CHECK(one[0].kind == ParticleSortKind::Blocks);
	CHECK(one[0].groups == 1u);

	// 3000 slots: six runs, merged at 1024, 2048 and 4096 wide, the widest's pairs 2048.
	const auto many = ParticleSortPasses(3000);
	REQUIRE(many.size() == 10);
	CHECK(many[0].groups == 6u);
	CHECK(many[1].kind == ParticleSortKind::Across);
	CHECK(many[1].width == 1024u);
	CHECK(many[1].stride == 512u);
	CHECK(many[1].groups == 2048u / kParticleSortGroupSize);
	CHECK(many[2].kind == ParticleSortKind::Within);
	CHECK(many[2].groups == 6u);
	CHECK(many[9].kind == ParticleSortKind::Within);
	CHECK(many[9].width == 4096u);

	// A shorter list's steps begin a longer one's, so the frame's emitters are sorted side by side.
	const auto fewer = ParticleSortPasses(600);
	REQUIRE(fewer.size() == 3);
	for (std::size_t index = 0; index < fewer.size(); ++index)
	{
		CHECK(fewer[index].kind == many[index].kind);
		CHECK(fewer[index].width == many[index].width);
		CHECK(fewer[index].stride == many[index].stride);
	}
}


TEST_CASE("Particles: a particle's key is its depth in view space, and an empty slot's is past all")
{
	GpuEmitter emitter;
	emitter.frameToRender = glm::translate(glm::mat4{1.0f}, glm::vec3{0.0f, 0.0f, -10.0f});
	const Glsl::Emitter shader = ToShader(emitter);

	// A particle 2 m along its frame's +z is 8 m ahead of the camera, which looks along -z; with the
	// view turned half about y, it is 8 m behind.
	const Glsl::Particle particle{glm::vec4{0.0f, 0.0f, 2.0f, 0.0f}, glm::vec4{0.0f, 0.0f, 0.0f, 1.0f}};
	CHECK(Glsl::ParticleSortKey(particle, shader, glm::mat4{1.0f}) == Approx(-8.0f));
	const glm::mat4 turned =
	    glm::rotate(glm::mat4{1.0f}, glm::pi<float>(), glm::vec3{0.0f, 1.0f, 0.0f});
	CHECK(Glsl::ParticleSortKey(particle, shader, turned) == Approx(8.0f));

	const Glsl::Particle empty{glm::vec4{0.0f}, glm::vec4{0.0f}};
	CHECK(Glsl::ParticleSortKey(empty, shader, glm::mat4{1.0f}) == Glsl::kParticleNoneKey);
}


TEST_CASE("Particles: a spark is passing, and a plume and a glow that stays are not")
{
	ParticlePool pool{256};
	ParticleEmitterComponent spark;
	spark.capacity = 8;
	spark.burst = 1;
	spark.speed = 5.0f;
	spark.size = {0.05f, 0.02f};
	ParticleEmitterComponent plume = spark;
	plume.speed = 18.0f;
	plume.size = {0.15f, 0.6f};
	ParticleEmitterComponent glow = spark;
	glow.speed = 0.0f;
	const auto draws = Step(pool, {At(1, spark, {}), At(2, plume, {}), At(3, glow, {})}, 0.0);
	REQUIRE(draws.size() == 3);
	CHECK(draws[0].gpu.layering.z == 1.0f);
	CHECK(draws[1].gpu.layering.z == 0.0f);
	CHECK(draws[2].gpu.layering.z == 0.0f);
}


TEST_CASE(
    "Particles: a smoky emitter is sorted and light alone is not, and a soft one fades at a surface")
{
	ParticlePool pool{256};
	ParticleEmitterComponent smoke;
	smoke.capacity = 8;
	smoke.burst = 1;
	smoke.opacity = 0.5f;
	smoke.soft = 0.75f;
	ParticleEmitterComponent flame;
	flame.capacity = 8;
	flame.burst = 1;
	const auto draws = Step(pool, {At(1, smoke, {}), At(2, flame, {})}, 0.0);
	REQUIRE(draws.size() == 2);
	CHECK(draws[0].gpu.layering == glm::vec4{1.0f, 0.75f, 0.0f, 0.0f});
	CHECK(draws[1].gpu.layering == glm::vec4{0.0f});

	// None of it at the surface, all of it its softness in front, none behind; a hard one all of it.
	CHECK(Glsl::ParticleSoftFade(0.0f, 0.5f) == 0.0f);
	CHECK(Glsl::ParticleSoftFade(0.25f, 0.5f) == Approx(0.5f));
	CHECK(Glsl::ParticleSoftFade(2.0f, 0.5f) == 1.0f);
	CHECK(Glsl::ParticleSoftFade(-1.0f, 0.5f) == 0.0f);
	CHECK(Glsl::ParticleSoftFade(0.0f, 0.0f) == 1.0f);
}


TEST_CASE("Particles: a pull moves a particle as the time it has had says, however it was cut")
{
	const glm::vec3 pull{0.0f, -9.81f, 0.0f};
	const GpuParticle born{{0.0f, 3.0f, 0.0f, 0.0f}, {4.0f, 1.0f, 0.0f, 2.0f}};
	for (const float drag : {0.0f, 0.3f, 0.9f})
	{
		CAPTURE(drag);
		GpuParticle cut = born;
		for (int step = 0; step < 50; ++step)
			cut = StepParticle(cut, 0.01f, drag, pull);
		const GpuParticle whole = StepParticle(born, 0.5f, drag, pull);
		CHECK(glm::distance(glm::vec3{cut.positionAge}, glm::vec3{whole.positionAge}) < 1e-3f);
		CHECK(
		    glm::distance(glm::vec3{cut.velocityLifetime}, glm::vec3{whole.velocityLifetime}) < 1e-3f);
		if (drag == 0.0f)
			CHECK(whole.positionAge.y == Approx(3.0f + 0.5f - 0.5f * 9.81f * 0.25f).epsilon(1e-3));
	}

	// None is no pull, to the bit.
	const GpuParticle free = StepParticle(born, 0.1f, 0.0f);
	CHECK(free.positionAge.y == 3.0f + 1.0f * 0.1f);
}


TEST_CASE(
    "Particles: the wind carries one to its own speed, by its emitter's share, whatever way that is "
    "turned")
{
	// Its frame a quarter turn about the vertical from the wind's.
	GpuEmitter emitter;
	emitter.frameToRender =
	    glm::mat4{glm::rotate(glm::dmat4{1.0}, glm::half_pi<double>(), glm::dvec3{0.0, 1.0, 0.0})};
	emitter.motion.z = 0.8f;
	emitter.pull = {0.0f, 0.4f, 0.0f, 0.0f};
	const glm::vec2 wind{3.0f, 1.0f};
	CHECK(Glsl::BlownPull(ToShader(emitter), wind) == glm::vec3{0.0f, 0.4f, 0.0f});
	emitter.wind.x = 0.5f;
	const glm::vec3 pull = Glsl::BlownPull(ToShader(emitter), wind);

	const GpuParticle born{glm::vec4{0.0f}, {0.0f, 1.0f, 0.0f, 60.0f}};
	const GpuParticle carried = StepParticle(born, 30.0f, emitter.motion.z, pull);
	const glm::vec3 velocity = glm::mat3{emitter.frameToRender} * glm::vec3{carried.velocityLifetime};
	CHECK(velocity.x == Approx(1.5f).epsilon(1e-3));
	CHECK(velocity.y == Approx(0.5f).epsilon(1e-3));
	CHECK(velocity.z == Approx(0.5f).epsilon(1e-3));

	// None of what it is carried is outside what it is culled by.
	ParticleEmitterComponent blown;
	blown.rate = 10.0f;
	blown.speed = 0.0f;
	blown.drag = 5.0f;
	blown.lifetime = 4.0f;
	blown.wind = 1.0f;
	ParticlePool pool{256};
	const auto draws = Step(pool, {At(1, blown, {})}, 1.0);
	REQUIRE(draws.size() == 1);
	CHECK(draws[0].gpu.wind.x == 1.0f);
	CHECK(draws[0].bounds.radius >= glm::length(kBreeze) * 4.0);
}


TEST_CASE("Particles: a burst on a cue is of the cue's own moment, the same however frames fall")
{
	ParticleEmitterComponent emitter;
	emitter.active = false;
	emitter.burst = 40;
	emitter.burstOn = "tube.strike";
	emitter.lifetime = 1.0f;
	emitter.lifetimeJitter = 0.5f;
	emitter.speed = 5.0f;
	emitter.speedJitter = 0.8f;
	emitter.spread = 1.3f;
	emitter.radius = 0.02f;
	emitter.pull = {0.0f, -9.81f, 0.0f};
	emitter.capacity = 64;

	// The moment 0.105 s in, seen half a second in, by frames so many a second.
	const auto after = [&](int rate)
	{
		ParticlePool pool{64};
		std::vector<GpuParticle> slots(64);
		ParticleEmitterComponent played = emitter;
		for (int frame = 1; frame <= rate / 2; ++frame)
		{
			const double now = static_cast<double>(frame) / rate;
			if (played.pulses == 0 && now >= 0.105)
			{
				played.pulses = 1;
				played.pulseAge = now - 0.105;
			}
			for (const EmitterDraw &draw : Step(pool, {At(1, played, {})}, 1.0 / rate))
			{
				Dispatch(slots, draw.gpu);
				for (const GpuParticle &particle : slots)
					if (particle.velocityLifetime.w > 0.0f)
						CHECK(
						    glm::length(glm::dvec3{particle.positionAge} - draw.bounds.centre) <=
						    draw.bounds.radius + 1e-3);
			}
		}
		return slots;
	};
	const std::vector<GpuParticle> coarse = after(30);
	const std::vector<GpuParticle> fine = after(480);
	int alive = 0;
	for (std::size_t slot = 0; slot < coarse.size(); ++slot)
	{
		CHECK((coarse[slot].velocityLifetime.w > 0.0f) == (fine[slot].velocityLifetime.w > 0.0f));
		if (!(coarse[slot].velocityLifetime.w > 0.0f))
			continue;
		++alive;
		CHECK(coarse[slot].positionAge.w == Approx(0.395f).epsilon(1e-3));
		CHECK(
		    glm::distance(glm::vec3{coarse[slot].positionAge}, glm::vec3{fine[slot].positionAge}) <
		    2e-3f);
	}
	CHECK(alive > 20);
}


TEST_CASE("Particles: sparks skip off a deck, lower each time, lie still on it and go out")
{
	g_seen = {.boxes = {kDeck}};
	const ParticleEmitterComponent emitter = Sparks();
	const auto frames =
	    Throw(emitter, {0.0, 3.0, -8.0}, 60, 3.5, [](double) { return glm::dvec3{0.0, 1.5, 0.0}; });
	int skipped = 0;
	int lain = 0;
	for (std::size_t slot = 0; slot < emitter.burst; ++slot)
	{
		CAPTURE(slot);
		float highest = 100.0f;
		float top = 0.0f;
		int landings = 0;
		bool lies = false;
		for (std::size_t frame = 1; frame < frames.size() && Alive(frames[frame][slot]); ++frame)
		{
			const GpuParticle &now = frames[frame][slot];
			const GpuParticle &last = frames[frame - 1][slot];
			CHECK(now.positionAge.y >= 0.0f);

			// Where it lies it does not move at all.
			if (last.positionAge.w < 0.0f)
			{
				CHECK(glm::vec3{now.positionAge} == glm::vec3{last.positionAge});
				CHECK(now.positionAge.w < last.positionAge.w);
				CHECK(now.positionAge.y < 0.006f);
				lies = true;
				continue;
			}
			top = std::max(top, now.positionAge.y);

			// A landing shortens the life it has left, and the hop after one is lower than what it fell
			// from.
			if (now.velocityLifetime.w < last.velocityLifetime.w && Alive(last))
			{
				if (landings++ != 0)
					CHECK(top < highest);
				highest = top;
				top = 0.0f;
				CHECK(
				    glm::length(glm::vec3{now.velocityLifetime}) <
				    glm::length(glm::vec3{last.velocityLifetime}));
			}
		}
		skipped += landings > 1 ? 1 : 0;
		lain += lies ? 1 : 0;
	}
	CHECK(skipped > 100);
	CHECK(lain > 50);
	CHECK(std::ranges::none_of(frames.back(), Alive));
}


TEST_CASE(
    "Particles: sparks land the same whether the camera stands or moves, and however often it is asked")
{
	g_seen = {.boxes = {kDeck}};
	const auto still = [](double) { return glm::dvec3{0.0, 1.5, 0.0}; };
	const auto moving = [](double time)
	{ return glm::dvec3{1.5 * time, 1.5 + 0.3 * time, -2.0 * time}; };
	const auto one = Throw(Sparks(), {0.0, 3.0, -8.0}, 60, 2.0, still);
	const auto other = Throw(Sparks(), {0.0, 3.0, -8.0}, 60, 2.0, moving);
	int apart = 0;
	for (std::size_t slot = 0; slot < one[0].size(); ++slot)
	{
		float furthest = 0.0f;
		for (std::size_t frame = 0; frame < one.size(); ++frame)
			if (Alive(one[frame][slot]) && Alive(other[frame][slot]))
				furthest = std::max(
				    furthest, glm::distance(
				                  glm::vec3{one[frame][slot].positionAge},
				                  glm::vec3{other[frame][slot].positionAge}));
		apart += furthest < 2e-3f ? 0 : 1;
	}

	// The odd one that lies by one camera's pixels has a last short hop by the other's.
	CHECK(apart <= 2);

	// Twice is the same to the bit, and a frame drawn again with its time standing moves nothing.
	const auto again = Throw(Sparks(), {0.0, 3.0, -8.0}, 60, 2.0, moving);
	const Glsl::Emitter emitter = ToShader({});
	for (std::size_t slot = 0; slot < again.back().size(); ++slot)
	{
		const GpuParticle &particle = again.back()[slot];
		CHECK(particle.positionAge == other.back()[slot].positionAge);
		if (!Alive(particle))
			continue;
		const Glsl::Particle held = Glsl::StepLandingParticle(
		    emitter, {particle.positionAge, particle.velocityLifetime}, 0.0f, 7);
		CHECK(held.positionAge == particle.positionAge);
		CHECK(held.velocityLifetime == particle.velocityLifetime);
	}
}


TEST_CASE(
    "Particles: sparks land where they do whatever the frame rate, so a recording's lead leaves them "
    "where they were")
{
	g_seen = {.boxes = {kDeck}};
	const auto still = [](double) { return glm::dvec3{0.0, 1.5, 0.0}; };
	ParticleEmitterComponent emitter = Sparks();
	emitter.burstOn = "tube.strike";

	// The cue is a frame in, which is 1/60 s of the one and 8/480 of the other.
	constexpr int kFiner = 8;
	const auto coarse = Throw(emitter, {0.0, 3.0, -8.0}, 60, 2.0, still);
	const auto fine = Throw(emitter, {0.0, 3.0, -8.0}, 60 * kFiner, 2.0, still);
	int apart = 0;
	for (std::size_t slot = 0; slot < emitter.burst; ++slot)
	{
		bool same = true;
		for (std::size_t frame = 1; frame < coarse.size(); ++frame)
		{
			const GpuParticle &one = coarse[frame][slot];
			const GpuParticle &other = fine[(frame - 1) * kFiner + 1][slot];
			if (Alive(one) && Alive(other))
				same = same &&
				       glm::distance(glm::vec3{one.positionAge}, glm::vec3{other.positionAge}) < 5e-3f;
		}
		apart += same ? 0 : 1;
	}

	// The odd one has a last short hop at one rate and lies at the other.
	CHECK(apart <= 2);
}


TEST_CASE("Particles: a spark that passes behind a pillar, or past a table's edge, meets neither")
{
	const auto camera = [](double time) { return glm::dvec3{0.5 * time, 1.5, 0.0}; };
	ParticleEmitterComponent thrown = Sparks();
	const auto same = [&](const glm::dvec3 &from, double seconds)
	{
		const auto lands = Throw(thrown, from, 60, seconds, camera);
		ParticleEmitterComponent passing = thrown;
		passing.landing = Jettison::Scene::ParticleLanding::Pass;
		const auto free = Throw(passing, from, 60, seconds, camera);
		for (std::size_t frame = 0; frame < free.size(); ++frame)
			for (std::size_t slot = 0; slot < free[frame].size(); ++slot)
				if (free[frame][slot].positionAge != lands[frame][slot].positionAge)
					return false;
		return true;
	};

	// The pillar two metres before them, and no deck: the sparks go behind it and out again.
	g_seen = {.boxes = {{{-0.4, -5.0, -5.0}, {0.4, 5.0, -4.5}}}};
	CHECK(same({0.0, 3.0, -8.0}, 1.5));
	CHECK(same({-1.0, 2.0, -8.0}, 1.5));

	// On a deck they do not go as those that pass, so the check is one.
	g_seen = {.boxes = {kDeck}};
	CHECK_FALSE(same({0.0, 3.0, -8.0}, 1.5));

	// Dropped a hand's breadth past the far edge of a table, a floor far below: under its top, the
	// table is what is seen before them, whose plane they have just come through. A hand's breadth this
	// side of it they land.
	g_seen = {
	    .boxes = {{{-20.0, 0.4, -5.0}, {20.0, 0.5, -1.0}}, {{-90.0, -9.0, -90.0}, {90.0, -8.0, 10.0}}}};
	thrown.speed = 0.0f;
	thrown.radius = 0.04f;
	CHECK(same({0.0, 3.0, -5.1}, 1.2));
	CHECK_FALSE(same({0.0, 3.0, -4.9}, 1.2));
}


TEST_CASE("Particles: a shower breaks up as it lands, and one that dies there goes no further")
{
	g_seen = {.boxes = {kDeck}};
	const auto camera = [](double) { return glm::dvec3{0.0, 1.5, 0.0}; };

	// All dropped from one place, so all land in one: a line, but for the scatter.
	ParticleEmitterComponent emitter = Sparks();
	emitter.speed = 0.0f;
	const auto frames = Throw(emitter, {0.0, 3.0, -8.0}, 60, 1.4, camera);
	glm::vec2 least{100.0f};
	glm::vec2 most{-100.0f};
	for (const GpuParticle &particle : frames.back())
		if (Alive(particle))
		{
			least = glm::min(least, glm::vec2{particle.positionAge.x, particle.positionAge.z});
			most = glm::max(most, glm::vec2{particle.positionAge.x, particle.positionAge.z});
		}
	CHECK(most.x - least.x > 0.3f);
	CHECK(most.y - least.y > 0.3f);

	emitter.landing = Jettison::Scene::ParticleLanding::Die;
	const auto dying = Throw(emitter, {0.0, 3.0, -8.0}, 60, 1.4, camera);
	CHECK(std::ranges::count_if(dying[30], Alive) == 120);
	CHECK(std::ranges::none_of(dying.back(), Alive));
}


TEST_CASE("Particles: a slot's serial number is that of its last birth, as its ring goes round")
{
	ParticlePool pool{64};
	ParticleEmitterComponent emitter;
	emitter.rate = 7.0f;
	emitter.lifetime = 100.0f;
	emitter.capacity = 10;
	std::vector<std::uint32_t> held(10, 0);
	for (int frame = 0; frame < 9; ++frame)
	{
		const auto draws = Step(pool, {At(1, emitter, {})}, 1.0 / 4.0);
		if (draws.empty())
			continue;
		const Glsl::Emitter shader = ToShader(draws[0].gpu);
		for (std::uint32_t birth = 0; birth < shader.slots.w; ++birth)
			held[(shader.slots.z + birth) % 10] = shader.spawn.x + birth;
		for (std::uint32_t slot = 0; slot < 10; ++slot)
			if (held[slot] != 0)
				CHECK(Glsl::SerialOf(shader, slot) == held[slot]);
	}
	CHECK(held[0] >= 10);
}


TEST_CASE(
    "Particles: an emitter with points of its life mixes each into the next, and reaches as its widest")
{
	ParticlePool pool{256};
	ParticleEmitterComponent smoke;
	smoke.capacity = 8;
	smoke.burst = 1;
	smoke.size = {90.0f, 90.0f};
	smoke.overLife = {
	    {0.0f, 0.5f, {1.0f, 0.5f, 0.0f, 100.0f}, 0.0f},
	    {0.25f, 1.5f, {0.0f, 0.5f, 1.0f, 0.0f}, 0.6f},
	    {0.75f, 4.0f, {0.0f, 0.5f, 1.0f, 0.0f}, 0.2f},
	    {1.0f, 2.0f, {0.0f, 0.0f, 0.0f, 0.0f}, 0.0f}};
	const auto draws = Step(pool, {At(1, smoke, {})}, 0.0);
	REQUIRE(draws.size() == 1);
	CHECK(draws[0].gpu.picture.x == 4);

	// The most any hides sorts it, and the widest is how far it reaches, whatever the two ends say.
	CHECK(draws[0].gpu.shape.w == 0.6f);
	CHECK(draws[0].gpu.layering.x == 1.0f);
	CHECK(draws[0].bounds.radius < 10.0);
	CHECK(draws[0].bounds.radius >= 2.0);

	const Glsl::Emitter shader = ToShader(draws[0].gpu);
	for (const Jettison::Scene::ParticlePoint &point : smoke.overLife)
	{
		const Glsl::ParticlePoint look = Glsl::ParticleLookAt(shader, point.at);
		CHECK(look.look.y == Approx(point.size));
		CHECK(look.look.z == Approx(point.opacity));
		CHECK(look.color.a == Approx(point.color.a));
	}
	CHECK(Glsl::ParticleLookAt(shader, 0.125f).look.y == Approx(1.0f));
	CHECK(Glsl::ParticleLookAt(shader, 0.125f).color.a == Approx(50.0f));
	CHECK(Glsl::ParticleLookAt(shader, 0.5f).look.z == Approx(0.4f));
}


TEST_CASE("Particles: a sheet's frames run one into the next, once over a life or round and round")
{
	// Once: the first at birth, the last at death, and never a step greater than the time is.
	const glm::vec4 once{8.0f, 8.0f, 64.0f, 0.0f};
	const auto at = [](const Glsl::SheetFrames &frames, std::uint32_t count)
	{
		CHECK(frames.first < count);
		CHECK(frames.second < count);
		CHECK((frames.second == (frames.first + 1) % count || frames.second == frames.first));
		return static_cast<float>(frames.first) + frames.share;
	};
	CHECK(at(Glsl::SheetFramesAt(once, 0.0f, 9.0f, 0.7f), 64) == 0.0f);
	CHECK(at(Glsl::SheetFramesAt(once, 1.0f, 9.0f, 0.7f), 64) == 63.0f);
	for (int step = 0; step <= 1000; ++step)
	{
		const float life = static_cast<float>(step) / 1000.0f;
		CHECK(
		    at(Glsl::SheetFramesAt(once, life, 0.0f, 0.0f), 64) == Approx(life * 63.0f).epsilon(1e-4));
	}

	// Round: the last runs into the first.
	const glm::vec4 round{4.0f, 2.0f, 7.0f, 0.5f};
	float last = at(Glsl::SheetFramesAt(round, 0.0f, 0.0f, 0.25f), 7);
	CHECK(last == Approx(1.75f));
	for (int step = 1; step <= 1000; ++step)
	{
		const float now =
		    at(Glsl::SheetFramesAt(round, 0.0f, static_cast<float>(step) * 0.004f, 0.25f), 7);
		CHECK(std::fmod(now - last + 7.0f, 7.0f) == Approx(0.014f).epsilon(0.02));
		last = now;
	}

	// A plain picture is its one frame.
	const Glsl::SheetFrames plain = Glsl::SheetFramesAt({1.0f, 1.0f, 1.0f, 0.0f}, 0.5f, 3.0f, 0.9f);
	CHECK(plain.first == 0);
	CHECK(plain.second == 0);
}


TEST_CASE("Particles: a volume's heights run through its levels, a channel and then a tile at a time")
{
	constexpr std::uint32_t kTiles = 3;
	const auto at = [](float up)
	{
		const Glsl::VolumeLevels levels = Glsl::VolumeLevelsAt(up, kTiles);
		CHECK(levels.channel < Glsl::kVolumeLevelsATile);
		// The level above is in a tile there is.
		const std::uint32_t below = levels.tile * Glsl::kVolumeLevelsATile + levels.channel;
		CHECK(below + 1 < kTiles * Glsl::kVolumeLevelsATile);
		CHECK(levels.share >= 0.0f);
		CHECK(levels.share <= 1.0f);
		return static_cast<float>(below) + levels.share;
	};
	// Each level is at its own middle, and there is nothing past the first's and the last's.
	CHECK(at(-1.0f) == 0.0f);
	CHECK(at(0.0f) == 0.0f);
	CHECK(at(0.5f / 12.0f) == Approx(0.0f));
	CHECK(at(4.5f / 12.0f) == Approx(4.0f));
	CHECK(at(0.5f) == Approx(5.5f));
	CHECK(at(1.0f) == Approx(11.0f));
	CHECK(at(2.0f) == Approx(11.0f));
}


TEST_CASE("Particles: a volume stands as its emitter sends, and a ray is in it from side to side")
{
	// An emitter turned to face up, about its own right, has the volume's right and front as the
	// world's.
	const glm::mat3 turned{glm::rotate(glm::mat4{1.0f}, glm::half_pi<float>(), {1.0f, 0.0f, 0.0f})};
	const glm::mat3 stood = turned * Glsl::VolumeAxes({0.0f, 0.0f, -1.0f});
	for (int axis = 0; axis < 3; ++axis)
		CHECK(glm::distance(stood[axis], glm::mat3{1.0f}[axis]) < 1.0e-6f);
	for (const glm::vec3 up :
	     {glm::vec3{1.0f, 0.0f, 0.0f}, glm::normalize(glm::vec3{1.0f, -2.0f, 0.5f})})
	{
		const glm::mat3 axes = Glsl::VolumeAxes(up);
		CHECK(glm::distance(axes[1], up) < 1.0e-6f);
		CHECK(glm::determinant(axes) == Approx(1.0f));
		CHECK(glm::length(axes[0]) == Approx(1.0f));
	}

	// Through it, from within it, down it and past it.
	const glm::vec2 through = Glsl::VolumeSpan({0.5f, 0.5f, 3.0f}, {0.0f, 0.0f, -0.5f});
	CHECK(through.x == Approx(4.0f));
	CHECK(through.y == Approx(6.0f));
	const glm::vec2 within = Glsl::VolumeSpan({0.5f, 0.5f, 0.5f}, {1.0f, 0.0f, 0.0f});
	CHECK(within.x < 0.0f);
	CHECK(within.y == Approx(0.5f));
	const glm::vec2 down = Glsl::VolumeSpan({0.5f, 2.0f, 0.5f}, {0.0f, -1.0f, 0.0f});
	CHECK(down.x == Approx(1.0f));
	CHECK(down.y == Approx(2.0f));
	for (const glm::vec3 from :
	     {glm::vec3{0.5f, 1.5f, 3.0f}, glm::vec3{0.05f, 0.5f, 3.0f} - glm::vec3{0.1f, 0.0f, 0.0f}})
	{
		const glm::vec2 past = Glsl::VolumeSpan(from, {0.0f, 0.0f, -1.0f});
		CHECK(past.y <= past.x);
	}
	// The drum's edge is inside the box's corner.
	const glm::vec2 corner = Glsl::VolumeSpan({0.05f, 0.5f, 3.0f}, {0.0f, 0.0f, -1.0f});
	CHECK(corner.x > 2.0f);
	CHECK(corner.y < 3.0f);
}


TEST_CASE("Particles: no texel of a sheet's frame is read from its neighbour, at any level")
{
	const glm::vec4 sheet{8.0f, 4.0f, 32.0f, 0.0f};
	const glm::vec2 texels{64.0f};
	for (const float framesAPixel : {0.0001f, 0.01f, 0.03f, 0.2f, 5.0f})
	{
		const float level = Glsl::SheetLevel(texels.x, framesAPixel, 0.0f);
		CAPTURE(level);
		CHECK(level >= 0.0f);

		// The coarser of the levels mixed still has a block of its own to a frame.
		const float coarse = std::exp2(std::ceil(level));
		CHECK(texels.x / coarse >= Glsl::kLeastFrameTexels);
		for (const std::uint32_t frame : {0u, 7u, 13u, 31u})
			for (const float within : {0.0f, 0.3f, 1.0f})
			{
				const glm::vec2 read =
				    Glsl::SheetCoordinate(
				        sheet, frame, glm::vec2{within, 1.0f - within}, texels, level) *
				    glm::vec2{sheet};
				const glm::vec2 cell{static_cast<float>(frame % 8u), static_cast<float>(frame / 8u)};
				const float half = 0.5f * coarse / texels.x;
				CHECK(glm::all(glm::greaterThanEqual(read, cell + half - 1.0e-5f)));
				CHECK(glm::all(glm::lessThanEqual(read, cell + 1.0f - half + 1.0e-5f)));
			}
	}

	// No finer than what has streamed in, and no coarser than a block a frame for that.
	CHECK(Glsl::SheetLevel(64.0f, 0.0001f, 2.5f) == 2.5f);
	CHECK(Glsl::SheetLevel(64.0f, 0.0001f, 9.0f) == 4.0f);

	// Flown into, a puff is gone by its middle and whole its own radius off.
	CHECK(Glsl::ParticleNearFade(-1.0f, 2.0f) == 0.0f);
	CHECK(Glsl::ParticleNearFade(1.0f, 2.0f) == 0.5f);
	CHECK(Glsl::ParticleNearFade(3.0f, 2.0f) == 1.0f);
}
