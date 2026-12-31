// The particles' CPU half and the shaders' own source (render/Particles.h): each emitter's share of
// the pool and its births, and particles.glsl's births, steps, sort and soft edge, and
// particle_landing.glsl's landings before a camera and surfaces held here, compiled as C++.

#include <doctest/doctest.h>

#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <optional>
#include <span>
#include <utility>
#include <vector>

#include <jettison/jobs/WorkerPool.h>
#include <jettison/render/Debris.h>
#include <jettison/render/Particles.h>
#include <jettison/render/Plants.h>
#include <jettison/scene/Components.h>
#include <jettison/scene/Fields.h>

// particles.glsl compiled as C++, the source particles.comp runs: it is written in the subset of GLSL
// that GLM accepts. SurfaceAt is the frame's depth and normals there, and the surfaces below here.
namespace Glsl
{
using namespace glm;
#include "particles.glsl"
vec4 SurfaceAt(vec3 at);
#include "fields.glsl"
#include "particle_landing.glsl"
Field FieldOf(uint index);
#define LANDS
#include "particle_pushed.glsl"
#undef LANDS
#include "particle_sheet.glsl"
#include "particle_volume.glsl"
#include "ribbon.glsl"
} // namespace Glsl

using namespace Jettison::Render;
using doctest::Approx;
using Jettison::Scene::FieldInput;
using Jettison::Scene::GpuField;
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
	    {},
	    emitter.pushed,
	    emitter.form};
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
				landing = Glsl::StepLandingParticle(shader, landing, seconds, serial).particle;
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


// The frame's fields, as the shader has them.
std::span<const GpuField> g_fields;


// particles.comp's main built with PUSHED and LANDS over a pool held here, for each of the frame's
// emitters in their order.
void DispatchPushed(std::vector<GpuParticle> &slots, const std::vector<EmitterDraw> &draws)
{
	for (const EmitterDraw &draw : draws)
	{
		const Glsl::Emitter shader = ToShader(draw.gpu);
		for (std::uint32_t local = 0; local < shader.slots.y; ++local)
		{
			GpuParticle &held = slots[shader.slots.x + local];
			if (shader.spawn.z != 0u)
				held.velocityLifetime.w = 0.0f;
			const std::uint32_t birth = Glsl::BirthOf(local, shader.slots.z, shader.slots.y);
			const std::uint32_t serial = Glsl::SerialOf(shader, local);
			Glsl::Particle particle{held.positionAge, held.velocityLifetime};
			float seconds = glm::uintBitsToFloat(shader.spawn.w);
			if (birth < shader.slots.w)
			{
				particle = Glsl::BornParticle(shader, serial, birth, shader.slots.w);
				seconds = Glsl::BirthAge(shader, birth, shader.slots.w);
			}
			if (particle.velocityLifetime.w <= 0.0f)
				continue;
			const Glsl::Landing landing = Glsl::StepPushedParticle(shader, particle, seconds, serial);
			held = {landing.particle.positionAge, landing.particle.velocityLifetime};
			const glm::vec4 where = Glsl::LeavesAt(shader, landing);
			if (shader.pushed.z == 0u || where.w == 0.0f)
				continue;
			const Glsl::Emitter left = ToShader(draws[shader.pushed.z - 1].gpu);
			const std::uint32_t into = Glsl::LeftSlot(local, shader.slots.y, left.slots.y);
			if (into == Glsl::kNoSlot || left.spawn.z != 0u ||
			    slots[left.slots.x + into].velocityLifetime.w > 0.0f)
				continue;
			const Glsl::Particle wisp = Glsl::LeftParticle(
			    left, serial, glm::vec3{shader.frameToRender * glm::vec4{glm::vec3{where}, 1.0f}});
			slots[left.slots.x + into] = {wisp.positionAge, wisp.velocityLifetime};
		}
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


Glsl::Field Glsl::FieldOf(glm::uint index)
{
	const GpuField &field = g_fields[index];
	return {field.toOwn, field.shape, field.moment};
}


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
		const Glsl::Particle held =
		    Glsl::StepLandingParticle(
		        emitter, {particle.positionAge, particle.velocityLifetime}, 0.0f, 7)
		        .particle;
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


namespace
{
using Jettison::Scene::ForceFieldComponent;
using Jettison::Scene::ForceFieldKind;
using Jettison::Scene::ParticleLanding;
using Jettison::Scene::ParticleLeaving;


// What a field does at a place of the system frame, asked from a frame of a reader's own.
Glsl::Push PushAt(
    const ForceFieldComponent &field, const glm::dmat4 &world, const glm::dvec3 &place,
    const glm::dmat4 &reader = glm::dmat4{1.0}, double seconds = 0.0)
{
	const GpuField from = FieldFrom(FieldAt(field, world, seconds), reader);
	const Glsl::Push push = Glsl::PushAt(
	    {from.toOwn, from.shape, from.moment},
	    glm::vec3{glm::inverse(reader) * glm::dvec4{place, 1.0}});
	const glm::mat3 back{reader};
	return {back * push.air, back * push.pull};
}


// The frames of a pool's emitters under fields, from a camera at a place, each handed over once
// stepped.
template <typename Emitters, typename Each>
void Run(
    const Emitters &emitters, const std::vector<FieldInput> &fields, int rate, double seconds,
    const Each &each)
{
	ParticlePool pool{4096};
	std::vector<GpuParticle> slots(4096);
	for (int frame = 0; frame < static_cast<int>(seconds * rate); ++frame)
	{
		std::vector<EmitterDraw> draws;
		pool.Update(emitters(frame), g_seen.camera, 1.0 / rate, draws, fields);
		g_fields = pool.Fields();
		DispatchPushed(slots, draws);
		each(draws, slots);
	}
}


// Dust that hangs in the air, and goes with it.
ParticleEmitterComponent Dust()
{
	ParticleEmitterComponent dust;
	dust.rate = 60.0f;
	dust.lifetime = 4.0f;
	dust.speed = 0.1f;
	dust.spread = 3.0f;
	dust.radius = 0.5f;
	dust.drag = 3.0f;
	dust.capacity = 256;
	return dust;
}


FieldInput Placed(ForceFieldKind kind, float reach, float strength, const glm::dvec3 &where)
{
	ForceFieldComponent field;
	field.kind = kind;
	field.reach = reach;
	field.strength = strength;
	return FieldAt(field, glm::translate(glm::dmat4{1.0}, where), 0.0);
}
} // namespace


TEST_CASE("Fields: a wind, a pull and a whirl go their ways, and none does anything past its reach")
{
	// The entity turned to point up, and scaled, which its reach does not go by.
	const glm::dmat4 up = glm::translate(glm::dmat4{1.0}, glm::dvec3{10.0, 0.0, 0.0}) *
	                      glm::rotate(glm::dmat4{1.0}, glm::radians(90.0), glm::dvec3{1.0, 0.0, 0.0}) *
	                      glm::scale(glm::dmat4{1.0}, glm::dvec3{3.0});
	const auto near = [](const glm::vec3 &one, const glm::vec3 &other)
	{ return glm::distance(one, other) < 1e-4f; };
	ForceFieldComponent field;
	field.reach = 2.0f;
	field.strength = 3.0f;
	CHECK(near(PushAt(field, up, {10.0, 0.0, 0.0}).air, {0.0f, 3.0f, 0.0f}));
	CHECK(near(PushAt(field, up, {10.0, 1.0, 0.0}).air, {0.0f, 1.5f, 0.0f}));
	CHECK(near(PushAt(field, up, {10.0, 0.0, 1.5}).air, {0.0f, -0.796875f, 0.0f}));
	CHECK(PushAt(field, up, {10.0, 2.0, 0.0}).air == glm::vec3{0.0f});
	CHECK(PushAt(field, up, {10.0, 1.0, 0.0}).pull == glm::vec3{0.0f});

	field.kind = ForceFieldKind::Pull;
	CHECK(near(PushAt(field, up, {10.8, 0.0, 0.0}).pull, {-3.0f, 0.0f, 0.0f}));
	CHECK(near(PushAt(field, up, {10.0, 0.0, 0.1}).pull, {0.0f, 0.0f, -1.5f}));
	CHECK(PushAt(field, up, {10.8, 0.0, 0.0}).air == glm::vec3{0.0f});

	// About the way up as a right hand's fingers: from x towards -z.
	field.kind = ForceFieldKind::Whirl;
	CHECK(near(PushAt(field, up, {10.5, 0.3, 0.0}).air, {0.0f, 0.0f, -3.0f}));
	CHECK(near(PushAt(field, up, {10.0, 0.7, 0.0}).air, {0.0f, 0.0f, 0.0f}));
	CHECK(PushAt(field, up, {10.25, 0.0, 0.0}).air.z == Approx(-3.0f * 0.8f));
}


TEST_CASE(
    "Fields: a turbulence never outruns its strength, gathers nothing, and comes round without a jump")
{
	ForceFieldComponent field;
	field.kind = ForceFieldKind::Turbulence;
	field.reach = 100.0f;
	field.strength = 2.0f;
	field.size = 0.8f;
	const glm::dmat4 at{1.0};
	double squares = 0.0;
	float fastest = 0.0f;
	constexpr int kPlaces = 400;
	for (int place = 0; place < kPlaces; ++place)
	{
		const glm::dvec3 where{0.043 * place - 8.0, 0.11 * (place % 37), 0.23 * (place % 53)};
		const double seconds = 0.1 * place;
		const glm::vec3 air = PushAt(field, at, where, at, seconds).air;
		fastest = std::max(fastest, glm::length(air));
		squares += double{glm::dot(air, air)};
		constexpr double kApart = 0.002;
		float gathers = 0.0f;
		for (int axis = 0; axis < 3; ++axis)
		{
			glm::dvec3 step{0.0};
			step[axis] = kApart;
			gathers += (PushAt(field, at, where + step, at, seconds).air[axis] -
			            PushAt(field, at, where - step, at, seconds).air[axis]) /
			           static_cast<float>(2.0 * kApart);
		}
		CHECK(std::abs(gathers) < 0.05f);
	}
	CHECK(fastest <= 2.0f * 1.001f);
	CHECK(std::sqrt(squares / kPlaces) > 0.5);

	// The turn ends after size x 3 / 0.25 seconds.
	const double turn = 0.8 * 3.0 / 0.25;
	const glm::vec3 before = PushAt(field, at, {1.0, 2.0, 3.0}, at, turn - 1e-3).air;
	const glm::vec3 after = PushAt(field, at, {1.0, 2.0, 3.0}, at, turn + 1e-3).air;
	CHECK(glm::distance(before, after) < 0.05f);
}


TEST_CASE("Fields: a wind and a whirl take in as much air as they give out, to their very edge")
{
	for (const ForceFieldKind kind : {ForceFieldKind::Wind, ForceFieldKind::Whirl})
	{
		ForceFieldComponent field;
		field.kind = kind;
		field.reach = 2.0f;
		for (int place = 0; place < 200; ++place)
		{
			const glm::dvec3 where{
			    0.019 * place - 1.9, 0.08 * (place % 17) - 0.6, 0.07 * (place % 23) - 0.8};
			constexpr double kApart = 0.01;
			float gathers = 0.0f;
			for (int axis = 0; axis < 3; ++axis)
			{
				glm::dvec3 step{0.0};
				step[axis] = kApart;
				gathers += (PushAt(field, glm::dmat4{1.0}, where + step).air[axis] -
				            PushAt(field, glm::dmat4{1.0}, where - step).air[axis]) /
				           static_cast<float>(2.0 * kApart);
			}
			CHECK(std::abs(gathers) < 0.02f);
			CHECK(glm::length(PushAt(field, glm::dmat4{1.0}, where).air) <= 1.0f);
		}
	}
}


TEST_CASE("Fields: one place is told the same whatever frame it is asked from")
{
	const glm::dmat4 world =
	    glm::translate(glm::dmat4{1.0}, glm::dvec3{5.0, 1.0, -2.0}) *
	    glm::rotate(glm::dmat4{1.0}, 0.8, glm::normalize(glm::dvec3{1.0, 2.0, 0.5}));
	const glm::dmat4 reader =
	    glm::translate(glm::dmat4{1.0}, glm::dvec3{3.0, 0.0, 1.0}) *
	    glm::rotate(glm::dmat4{1.0}, -1.9, glm::normalize(glm::dvec3{0.2, 1.0, 0.7}));
	for (const ForceFieldKind kind :
	     {ForceFieldKind::Wind, ForceFieldKind::Pull, ForceFieldKind::Whirl,
	      ForceFieldKind::Turbulence})
	{
		ForceFieldComponent field;
		field.kind = kind;
		const glm::dvec3 place{4.7, 1.3, -1.6};
		const Glsl::Push one = PushAt(field, world, place);
		const Glsl::Push other = PushAt(field, world, place, reader);
		CHECK(glm::length(one.air) + glm::length(one.pull) > 0.05f);
		CHECK(glm::distance(one.air, other.air) < 1e-4f);
		CHECK(glm::distance(one.pull, other.pull) < 1e-4f);
	}
}


TEST_CASE("Fields: an emitter is told of those that reach it alone, and of air only where it has drag")
{
	const std::vector<FieldInput> fields{
	    Placed(ForceFieldKind::Wind, 2.0f, 1.0f, {0.0, 0.0, 0.0}),
	    Placed(ForceFieldKind::Pull, 2.0f, 1.0f, {1.0, 0.0, 0.0}),
	    Placed(ForceFieldKind::Whirl, 2.0f, 1.0f, {50.0, 0.0, 0.0})};
	const ParticleEmitterComponent dust = Dust();
	ParticleEmitterComponent heavy = Dust();
	heavy.drag = 0.0f;
	ParticlePool pool{4096};
	std::vector<EmitterDraw> draws;
	pool.Update(
	    std::vector{
	        At(1, dust, {}), At(2, heavy, {}), At(3, dust, {20.0, 0.0, 0.0}),
	        At(4, dust, {50.0, 0.0, 0.0})},
	    {}, 0.1, draws, fields);
	REQUIRE(draws.size() == 4);
	CHECK(draws[0].gpu.pushed == glm::uvec4{0, 2, 0, 0});
	CHECK(draws[1].gpu.pushed == glm::uvec4{2, 1, 0, 0});
	CHECK(draws[2].gpu.pushed.y == 0);
	CHECK(draws[3].gpu.pushed == glm::uvec4{3, 1, 0, 0});
	REQUIRE(pool.Fields().size() == 4);
	CHECK(pool.Fields()[2].shape.x == static_cast<float>(ForceFieldKind::Pull));

	// With no field about it an emitter's bounds are what they were.
	std::vector<EmitterDraw> free;
	ParticlePool other{4096};
	other.Update(std::vector{At(3, dust, {20.0, 0.0, 0.0})}, {}, 0.1, free);
	REQUIRE(free.size() == 1);
	CHECK(free[0].bounds.radius == draws[2].bounds.radius);
	CHECK(free[0].bounds.centre == draws[2].bounds.centre);
}


TEST_CASE(
    "Particles: a field carries them within the bounds they are culled by, and a warm start is no "
    "other")
{
	g_seen = {};
	const std::vector<FieldInput> fields{
	    Placed(ForceFieldKind::Wind, 3.0f, 4.0f, {1.0, 0.0, 0.0}),
	    Placed(ForceFieldKind::Pull, 4.0f, 3.0f, {0.0, 1.0, -3.0}),
	    Placed(ForceFieldKind::Whirl, 5.0f, 3.0f, {0.0, 0.0, -2.0}),
	    Placed(ForceFieldKind::Turbulence, 6.0f, 1.0f, {0.0, 0.0, 0.0})};
	for (const bool warm : {false, true})
	{
		ParticleEmitterComponent dust = Dust();
		dust.warm = warm;
		int alive = 0;
		float furthest = 0.0f;
		Run([&](int) { return std::vector{At(1, dust, {})}; }, fields, 60, warm ? 0.05 : 5.0,
		    [&](const std::vector<EmitterDraw> &draws, const std::vector<GpuParticle> &slots)
		    {
			    for (const EmitterDraw &draw : draws)
				    for (std::uint32_t slot = 0; slot < draw.gpu.slots.y; ++slot)
				    {
					    const GpuParticle &particle = slots[draw.gpu.slots.x + slot];
					    if (!Alive(particle))
						    continue;
					    ++alive;
					    const glm::dvec3 where{particle.positionAge};
					    furthest = std::max(furthest, static_cast<float>(glm::length(where)));
					    REQUIRE(glm::distance(where, draw.bounds.centre) <= draw.bounds.radius);
				    }
		    });
		CHECK(alive > 200);

		// Further than any goes by itself.
		CHECK(furthest > 1.5f);
	}
}


TEST_CASE("Particles: a whirl and a pull turn one about the same whatever the frame rate")
{
	g_seen = {};
	ParticleEmitterComponent mote = Dust();
	mote.rate = 0.0f;
	mote.burst = 1;
	mote.speed = 0.0f;
	mote.radius = 0.0f;
	mote.lifetime = 6.0f;
	const auto after = [&](const std::vector<FieldInput> &fields, int rate)
	{
		glm::vec3 where{0.0f};
		Run([&](int) { return std::vector{At(1, mote, {0.6, 0.0, 0.0})}; }, fields, rate, 5.0,
		    [&](const std::vector<EmitterDraw> &draws, const std::vector<GpuParticle> &slots)
		    {
			    where = glm::vec3{
			        draws[0].gpu.frameToRender * glm::vec4{glm::vec3{slots[0].positionAge}, 1.0f}};
		    });
		return where;
	};
	const std::vector<FieldInput> whirl{
	    Placed(ForceFieldKind::Whirl, 3.0f, 1.5f, {}), Placed(ForceFieldKind::Pull, 3.0f, 3.0f, {})};
	const glm::vec3 coarse = after(whirl, 30);
	CHECK(glm::distance(coarse, after(whirl, 480)) < 0.05f);
	CHECK(glm::length(coarse) > 0.1f);
	CHECK(glm::length(coarse) < 1.0f);

	// With no drag it swings through the middle for ever, and gains nothing by it.
	mote.drag = 0.0f;
	const std::vector<FieldInput> pull{Placed(ForceFieldKind::Pull, 3.0f, 2.0f, {})};
	float most = 0.0f;
	Run([&](int) { return std::vector{At(1, mote, {0.6, 0.0, 0.0})}; }, pull, 30, 5.9,
	    [&](const std::vector<EmitterDraw> &, const std::vector<GpuParticle> &slots)
	    { most = std::max(most, std::abs(slots[0].positionAge.x + 0.6f)); });
	CHECK(most < 0.63f);
	CHECK(most > 0.55f);
}


TEST_CASE("Particles: one that slides is held by the surface and stops, and goes on down a steeper one")
{
	g_seen = {.boxes = {kDeck}, .camera = {0.0, 1.5, 0.0}};
	const auto slid = [](const glm::vec3 &pull, int rate, double seconds)
	{
		ParticleEmitterComponent chip = Sparks();
		chip.landing = ParticleLanding::Slide;
		chip.speed = 3.0f;
		chip.speedJitter = 0.0f;
		chip.spread = 0.0f;
		chip.drag = 0.0f;
		chip.lifetime = 10.0f;
		chip.lifetimeJitter = 0.0f;
		chip.pull = pull;

		// Let go just over the deck, along it.
		const auto frames = Throw(
		    chip, {0.0, 0.05, -3.0}, rate, seconds, [](double) { return glm::dvec3{0.0, 1.5, 0.0}; });
		for (const GpuParticle &particle : frames.back())
			CHECK((!Alive(particle) || std::abs(particle.positionAge.y - 0.005f) < 0.002f));
		return frames.back()[0];
	};
	const GpuParticle still = slid({0.0f, -9.81f, 0.0f}, 60, 2.0);
	CHECK(still.positionAge.w < 0.0f);

	// v squared over twice what holds it back, less what the first touch takes, and it had fallen 5 cm.
	CHECK(-3.0f - still.positionAge.z == Approx(1.15f).epsilon(0.15));
	CHECK(std::abs(slid({0.0f, -9.81f, 0.0f}, 240, 2.0).positionAge.z - still.positionAge.z) < 0.05f);

	// The deck as a slope of 11 degrees to the side, and of 31.
	CHECK(slid({2.0f, -9.81f, 0.0f}, 60, 2.0).positionAge.w < 0.0f);
	const GpuParticle going = slid({6.0f, -9.81f, 0.0f}, 60, 1.4);
	CHECK(going.positionAge.w > 0.0f);
	CHECK(going.velocityLifetime.x > 2.0f);
}


TEST_CASE("Particles: one that sticks stays where it touched for all the life it has")
{
	g_seen = {.boxes = {kDeck}};
	ParticleEmitterComponent emitter = Sparks();
	emitter.landing = ParticleLanding::Stick;
	emitter.lifetimeJitter = 0.0f;
	const auto frames =
	    Throw(emitter, {0.0, 3.0, -8.0}, 60, 2.9, [](double) { return glm::dvec3{0.0, 1.5, 0.0}; });
	int stuck = 0;
	for (std::size_t slot = 0; slot < emitter.burst; ++slot)
	{
		CHECK(frames.back()[slot].velocityLifetime.w == emitter.lifetime);
		for (std::size_t frame = 1; frame < frames.size(); ++frame)
			if (frames[frame - 1][slot].positionAge.w < 0.0f)
				CHECK(
				    glm::vec3{frames[frame][slot].positionAge} ==
				    glm::vec3{frames[frame - 1][slot].positionAge});
		stuck += frames.back()[slot].positionAge.w < 0.0f ? 1 : 0;
	}
	CHECK(stuck == 120);
}


TEST_CASE(
    "Particles: what leaves another has a slot of its own there, shared out evenly where there are "
    "fewer")
{
	for (const auto [slots, left] :
	     {std::pair{10000u, 2500u},
	      {100u, 100u},
	      {64u, 200u},
	      {1000u, 7u},
	      {65536u, 65536u},
	      {65536u, 1u}})
	{
		CAPTURE(slots);
		CAPTURE(left);
		std::vector<std::uint32_t> from(left, 0);
		std::uint32_t last = 0;
		std::uint32_t widest = 0;
		for (std::uint32_t local = 0; local < slots; ++local)
		{
			const std::uint32_t into = Glsl::LeftSlot(local, slots, left);
			if (into == Glsl::kNoSlot)
				continue;
			REQUIRE(into < left);
			++from[into];
			widest = std::max(widest, local - last);
			last = local;
		}
		CHECK(std::ranges::max(from) == 1);
		CHECK(std::ranges::count(from, 1u) == std::min(slots, left));
		if (left > 1)
			CHECK(widest <= slots / std::min(slots, left) + 1);
	}
}


TEST_CASE("Particles: a spark leaves a wisp where it lands, or where it goes out, and one at a time")
{
	g_seen = {.boxes = {kDeck}, .camera = {0.0, 1.5, 0.0}};
	ParticleEmitterComponent spark = Sparks();
	spark.burst = 0;
	spark.rate = 60.0f;
	spark.lifetime = 1.6f;
	spark.lifetimeJitter = 0.8f;
	spark.speed = 1.0f;
	ParticleEmitterComponent wisp;
	wisp.rate = 0.0f;
	wisp.speed = 0.2f;
	wisp.lifetime = 1.2f;
	wisp.radius = 0.02f;
	wisp.capacity = 64;
	for (const ParticleLeaving at : {ParticleLeaving::Landing, ParticleLeaving::Death})
	{
		CAPTURE(static_cast<int>(at));
		spark.leavesAt = at;

		// The wisps' emitter listed first, some way off and turned to send them up.
		const auto emitters = [&](int frame)
		{
			spark.active = frame < 120;
			EmitterInput wisps = At(1, wisp, {4.0, 0.0, 0.0});
			wisps.world = glm::rotate(wisps.world, glm::radians(90.0), glm::dvec3{1.0, 0.0, 0.0});
			wisps.frame = wisps.world;
			EmitterInput sparks = At(2, spark, {0.0, 1.0, -6.0});
			sparks.frameKey = 3;
			sparks.frame = glm::dmat4{1.0};
			sparks.leavesIn = 0;
			return std::vector{wisps, sparks};
		};
		int left = 0;
		int high = 0;
		std::vector<std::vector<GpuParticle>> runs[2];
		for (auto &run : runs)
			Run(emitters, {}, 60, 5.0,
			    [&](const std::vector<EmitterDraw> &draws, const std::vector<GpuParticle> &slots)
			    {
				    if (draws.empty())
				    {
					    run.emplace_back();
					    return;
				    }
				    const EmitterDraw &into = draws.back();
				    CHECK(into.emitter == &wisp);
				    if (draws.size() == 2)
					    CHECK(draws[0].gpu.pushed.z == 2);
				    std::vector<GpuParticle> held(
				        slots.begin() + into.gpu.slots.x,
				        slots.begin() + into.gpu.slots.x + into.gpu.slots.y);
				    for (std::size_t slot = 0; slot < held.size(); ++slot)
				    {
					    const GpuParticle &now = held[slot];
					    if (!Alive(now))
						    continue;
					    const glm::dvec3 where{
					        into.gpu.frameToRender * glm::vec4{glm::vec3{now.positionAge}, 1.0f}};
					    REQUIRE(glm::distance(where, into.bounds.centre) <= into.bounds.radius);
					    const double height = where.y + g_seen.camera.y;
					    high += height > 0.2 && now.positionAge.w < 0.1f ? 1 : 0;

					    // A wisp is left to itself until it is gone.
					    if (run.empty() || run.back().empty() || !Alive(run.back()[slot]))
						    ++left;
					    else
						    CHECK(now.positionAge.w > run.back()[slot].positionAge.w);
				    }
				    run.push_back(std::move(held));
			    });
		CHECK(left > 30);

		// One that goes out may do so in the air; none lands there.
		CHECK((high == 0) == (at == ParticleLeaving::Landing));

		// Every run the same, and at the last nothing is stepped.
		CHECK(runs[0].back().empty());
		REQUIRE(runs[0].size() == runs[1].size());
		for (std::size_t frame = 0; frame < runs[0].size(); ++frame)
			REQUIRE(
			    std::ranges::equal(
			        runs[0][frame], runs[1][frame], [](const GpuParticle &one, const GpuParticle &other)
			        { return one.positionAge == other.positionAge; }));
	}
}


TEST_CASE(
    "Ribbons: a trail is whole and where its emitter was, at any frame rate, and has a gap where it "
    "was off")
{
	for (const double rate : {24.0, 60.0, 144.0})
	{
		CAPTURE(rate);
		ParticlePool pool{kParticleGroupSize};
		std::vector<GpuParticle> slots(kParticleGroupSize);
		ParticleEmitterComponent trail;
		trail.ribbon.emplace();
		trail.rate = 40.0f;
		trail.lifetime = 1.5f;
		trail.speed = 0.0f;
		trail.size = {0.4f, 0.4f};
		trail.capacity = 60;

		// Round a ring of 5 m, once in three seconds, which turns it through 120 degrees a second.
		const auto placed = [](double time)
		{ return glm::dvec3{5.0 * std::cos(time * 2.1), 0.0, 5.0 * std::sin(time * 2.1)}; };
		const int off = static_cast<int>(rate * 2.0);
		const int on = static_cast<int>(rate * 2.5);
		for (int frame = 0; frame < static_cast<int>(rate * 3.2); ++frame)
		{
			const double time = frame / rate;
			trail.active = frame < off || frame >= on;
			EmitterInput input = At(1, trail, placed(time));
			input.frameKey = 2;
			input.frame = glm::dmat4{1.0};
			std::vector<EmitterDraw> draws;
			pool.Update(std::vector{input}, glm::dvec3{0.0}, frame == 0 ? 0.0 : 1.0 / rate, draws);
			if (draws.empty())
				continue;
			const GpuEmitter &gpu = draws[0].gpu;
			Dispatch(slots, gpu);
			CHECK(gpu.form.w == (trail.active ? 1.0f : 0.0f));

			// From the oldest to the newest, and to the emitter where it goes on.
			int gaps = 0;
			int joints = 0;
			float last = 0.0f;
			for (std::uint32_t birth = 0; birth < gpu.slots.y; ++birth)
			{
				const std::uint32_t local = (gpu.slots.z + gpu.slots.w + birth) % gpu.slots.y;
				const GpuParticle &particle = slots[gpu.slots.x + local];
				if (!Alive(particle))
					continue;
				const float age = particle.positionAge.w;
				const glm::dvec3 at{particle.positionAge};

				// Off the ring by no more than a frame's straight way across it.
				const double across = 2.1 / rate;
				CHECK(glm::distance(at, placed(time - double{age})) < 5.0 * across * across);
				CHECK(glm::distance(at, draws[0].bounds.centre) + 0.2 <= draws[0].bounds.radius);
				if (joints++ != 0)
					gaps += last - age > gpu.form.x ? 1 : 0;
				last = age;
			}
			if (trail.active)
				CHECK(
				    glm::distance(glm::dvec3{gpu.origin}, draws[0].bounds.centre) + 0.2 <=
				    draws[0].bounds.radius);
			if (trail.active && frame < off && joints != 0)
				CHECK(last <= gpu.form.x);
			CHECK(gaps <= (frame < on ? 0 : 1));
			if (time > 1.6 && frame < off)
				CHECK(joints >= 58);
			if (time > 2.7)
				CHECK(gaps == 1);
		}
	}
}


TEST_CASE(
    "Ribbons: no part is folded over, however sharply it turns, and a straight one keeps its width")
{
	const auto ahead = [](float x, float y) { return glm::vec3{x, y, -10.0f}; };
	const Glsl::RibbonSides straight =
	    Glsl::RibbonSidesAt(ahead(-1.0f, 0.0f), ahead(0.0f, 0.0f), ahead(1.0f, 0.0f), 0.25f);
	CHECK(glm::distance(straight.left, ahead(0.0f, 0.25f)) < 1.0e-5f);
	CHECK(glm::distance(straight.right, ahead(0.0f, -0.25f)) < 1.0e-5f);

	// Three parts with every turn between them, of lengths down to a twentieth of the width, one end on
	// among them; and the parts that go away from the camera or come at it.
	const std::array lengths{0.0f, 0.05f, 0.4f, 1.0f, 6.0f};
	for (int first = 0; first <= 36; ++first)
		for (int second = 0; second <= 36; ++second)
			for (const float middle : lengths)
				for (const float end : lengths)
					for (const float deep : {0.0f, 2.0f})
					{
						const float one = glm::radians(10.0f * static_cast<float>(first) - 180.0f);
						const float two =
						    one + glm::radians(10.0f * static_cast<float>(second) - 180.0f);
						const glm::vec3 a = ahead(-1.0f, 0.0f);
						const glm::vec3 b = ahead(0.0f, 0.0f);
						const glm::vec3 c = b + glm::vec3{std::cos(one), std::sin(one), deep} * middle;
						const glm::vec3 d = c + glm::vec3{std::cos(two), std::sin(two), -deep} * end;
						if (!Glsl::RibbonShows(b, c))
							continue;
						const Glsl::RibbonSides from =
						    Glsl::RibbonSidesAt(Glsl::RibbonBeyond(a, b, c), b, c, 0.5f);
						const Glsl::RibbonSides to =
						    Glsl::RibbonSidesAt(b, c, Glsl::RibbonBeyond(d, c, b), 0.5f);
						const bool left = Glsl::RibbonCutLeft(from, to);
						const float one2 = left ? Glsl::RibbonFacing(from.left, from.right, to.left)
						                        : Glsl::RibbonFacing(from.left, from.right, to.right);
						const float two2 = left ? Glsl::RibbonFacing(from.right, to.right, to.left)
						                        : Glsl::RibbonFacing(from.left, to.right, to.left);
						CAPTURE(first);
						CAPTURE(second);
						CAPTURE(middle);
						CAPTURE(end);
						CAPTURE(deep);
						CHECK(std::min(one2, two2) >= -0.05f);
						for (const glm::vec3 &side : {from.left, from.right})
							CHECK(glm::distance(side, b) <= 0.5f * Glsl::kRibbonMitre + 1.0e-4f);
					}

	// Where it turns back on itself, each part ends square, as wide as it is, and is not drawn to a
	// point.
	for (const float turned : {100.0f, 150.0f, 180.0f, 210.0f, 260.0f})
	{
		CAPTURE(turned);
		const glm::vec3 before = ahead(-1.0f, 0.0f);
		const glm::vec3 tip = ahead(0.0f, 0.0f);
		const glm::vec3 way{std::cos(glm::radians(turned)), std::sin(glm::radians(turned)), 0.0f};
		const Glsl::RibbonSides sides =
		    Glsl::RibbonSidesAt(Glsl::RibbonBeyond(before, tip, tip + way), tip, tip + way, 0.5f);
		CHECK(glm::distance(sides.left, sides.right) == Approx(1.0f).epsilon(1.0e-3));
		CHECK(std::abs(glm::dot(sides.left - sides.right, way)) < 1.0e-3f);
	}
}


TEST_CASE("Debris: a piece tumbles as it flies and lies flat where it lands, until it has shrunk away")
{
	constexpr float kRest = 0.1f;
	constexpr double kStep = 1.0 / 60.0;
	g_seen = {{kDeck}, {0.0, 3.0, 8.0}};
	ParticleEmitterComponent emitter = Sparks();
	emitter.rate = 0.0f;
	emitter.debris = {.model = "models/a.glb", .tumble = 12.0f, .sizeJitter = 0.5f};
	emitter.overLife = {
	    {.at = 0.0f, .size = 0.2f}, {.at = 0.8f, .size = 0.2f}, {.at = 1.0f, .size = 0.0f}};
	ParticlePool pool{256};
	std::vector<GpuParticle> slots(256);
	DebrisChips debris;
	Jettison::Jobs::WorkerPool workers{2};
	std::vector<DebrisChip> last;
	int turned = 0;
	int lying = 0;
	int resting = 0;
	int shrunk = 0;
	for (int frame = 0; frame < 300; ++frame)
	{
		EmitterInput input = At(1, emitter, {0.0, 1.0, 0.0});
		input.frameKey = 2;
		input.frame = glm::dmat4{1.0};
		std::vector<EmitterDraw> draws;
		pool.Update(std::vector{input}, g_seen.camera, kStep, draws);
		std::vector<DebrisRead> reads;
		for (EmitterDraw &draw : draws)
		{
			draw.gpu.form.x = kRest;
			Dispatch(slots, draw.gpu);
			reads.push_back({draw.key, draw.gpu, emitter.debris->tumble, emitter.debris->sizeJitter});
		}
		debris.Update(reads, slots, workers);
		const std::span<const DebrisChip> chips = debris.Of(1);
		REQUIRE(chips.size() == (draws.empty() ? 0 : emitter.capacity));
		for (std::size_t slot = 0; slot < chips.size(); ++slot)
		{
			const DebrisChip &chip = chips[slot];
			const GpuParticle &particle = slots[slot];
			CHECK(chip.alive == Alive(particle));
			if (!chip.alive)
				continue;
			CHECK(chip.serial == slot);
			CHECK(chip.position == glm::vec3{particle.positionAge});
			CHECK(chip.size <= 0.2001f);
			const float life = std::abs(particle.positionAge.w) / particle.velocityLifetime.w;
			if (life < 0.8f)
				CHECK(chip.size >= 0.0999f);
			shrunk += chip.size < 0.05f ? 1 : 0;
			if (particle.positionAge.w >= 0.0f)
			{
				if (last.empty())
					continue;
				const float by = glm::angle(glm::normalize(chip.turn * glm::inverse(last[slot].turn)));
				const float least = std::min(by, 2.0f * glm::pi<float>() - by);
				CHECK(least <= emitter.debris->tumble * static_cast<float>(kStep) + 1.0e-2f);
				turned += least > 0.02f ? 1 : 0;
				continue;
			}

			// It keeps the floor's way, and is laid as high as it is thick.
			CHECK(glm::distance(chip.normal, glm::vec3{0.0f, 1.0f, 0.0f}) < 1.0e-3f);
			CHECK(chip.position.y == Approx(chip.height).epsilon(0.02));
			if (last[slot].atRest)
			{
				++resting;
				CHECK(chip.turn == last[slot].turn);
				CHECK(chip.settled == last[slot].settled);
			}
			if (last[slot].settled > 0.999f)
			{
				++lying;
				CHECK(std::abs((chip.turn * glm::vec3{0.0f, 1.0f, 0.0f}).y) > 0.999f);
			}
		}
		last.assign(chips.begin(), chips.end());
	}
	CHECK(turned > 2000);
	CHECK(lying > 2000);
	CHECK(resting > 1000);
	CHECK(shrunk > 100);
	debris.Update({}, {}, workers);
	CHECK(debris.Of(1).empty());
}
