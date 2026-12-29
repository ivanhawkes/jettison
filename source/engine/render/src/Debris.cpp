#include <jettison/render/Debris.h>

#include <glm/gtx/quaternion.hpp>

#include <algorithm>
#include <bit>
#include <cmath>
#include <numbers>
#include <utility>

#include <jettison/core/Assert.h>
#include <jettison/jobs/WorkerPool.h>

namespace Jettison::Render
{
// particles.glsl as C++, by a name of its own beside Particles.cpp's.
namespace Glsl::Chips
{
using namespace glm;
#include "particles.glsl"
} // namespace Glsl::Chips

namespace
{
// Mixed into an emitter's seed for a chip's own draws, which are not the step's.
constexpr std::uint32_t kDebrisSeed = 0x64656272u;

// The draws a chip has of its own, by ParticleRandom's number.
enum Draw : std::uint32_t
{
	AxisAround,
	AxisUp,
	Rate,
	TurnAround,
	TurnUp,
	TurnBy,
	Size,
	Which,
};

// In how many seconds a chip that comes to lie has gone all but a third of the way to lying flat.
constexpr float kSettleSeconds = 0.05f;

// The chips a worker takes at a time: moving a thousand on costs little more than waking one to.
constexpr std::size_t kChipsAChunk = 1024;


Glsl::Chips::Emitter ToShader(const GpuEmitter &emitter)
{
	return std::bit_cast<Glsl::Chips::Emitter>(emitter);
}


// A direction, every one as likely, from two random numbers.
glm::vec3 Direction(float around, float up)
{
	const float height = 2.0f * up - 1.0f;
	const float out = std::sqrt(std::max(1.0f - height * height, 0.0f));
	const float angle = 2.0f * std::numbers::pi_v<float> * around;
	return {out * std::cos(angle), height, out * std::sin(angle)};
}


void MoveOn(
    DebrisChip &chip, const DebrisRead &read, const Glsl::Chips::Emitter &emitter,
    const Glsl::Chips::Particle &particle, std::uint32_t serial)
{
	const auto draw = [&](Draw which)
	{ return Glsl::Chips::ParticleRandom(read.gpu.spawn.y ^ kDebrisSeed, serial, which); };
	const float age = std::abs(particle.positionAge.w);
	float seconds = glm::uintBitsToFloat(read.gpu.spawn.w);
	if (!chip.alive || chip.serial != serial)
	{
		chip = {.serial = serial, .alive = true, .which = draw(Which)};
		chip.turn = glm::angleAxis(
		    2.0f * std::numbers::pi_v<float> * draw(TurnBy), Direction(draw(TurnAround), draw(TurnUp)));
		seconds = age;
	}
	const float across = Glsl::Chips::ParticleDiameter(emitter, Glsl::Chips::ParticleLife(particle));
	chip.position = glm::vec3{particle.positionAge};
	chip.size = across * (1.0f - read.sizeJitter * draw(Size));
	if (particle.positionAge.w >= 0.0f)
	{
		chip.atRest = false;
		chip.turn = glm::normalize(
		    glm::angleAxis(
		        read.tumble * draw(Rate) * seconds, Direction(draw(AxisAround), draw(AxisUp))) *
		    chip.turn);
		return;
	}
	if (chip.normal == glm::vec3{0.0f})
	{
		chip.normal = glm::vec3{particle.velocityLifetime};
		chip.height = emitter.form.x * across;
	}

	if (chip.atRest)
		return;

	// Onto whichever of its two flat sides is nearer.
	const float share = 1.0f - std::exp(-seconds / kSettleSeconds);
	const glm::vec3 up = chip.turn * glm::vec3{0.0f, 1.0f, 0.0f};
	const glm::quat flat =
	    glm::rotation(up, glm::dot(up, chip.normal) < 0.0f ? -chip.normal : chip.normal);
	const glm::quat turn =
	    glm::normalize(glm::slerp(glm::quat{1.0f, 0.0f, 0.0f, 0.0f}, flat, share) * chip.turn);
	const float settled = chip.settled + (1.0f - chip.settled) * share;
	chip.atRest = turn == chip.turn && settled == chip.settled;
	chip.turn = turn;
	chip.settled = settled;
}
} // namespace

void DebrisChips::Update(
    std::span<const DebrisRead> reads, std::span<const GpuParticle> particles,
    Jobs::WorkerPool &workers)
{
	std::map<std::uint64_t, std::vector<DebrisChip>> last;
	last.swap(m_emitters);
	std::size_t first = 0;
	for (const DebrisRead &read : reads)
	{
		const std::uint32_t slots = read.gpu.slots.y;
		JETTISON_ASSERT(first + slots <= particles.size());
		std::vector<DebrisChip> &chips = m_emitters[read.key];
		if (const auto found = last.find(read.key); found != last.end() && read.gpu.spawn.z == 0u)
			chips = std::move(found->second);
		chips.resize(slots);
		const Glsl::Chips::Emitter emitter = ToShader(read.gpu);
		workers.ParallelFor(
		    slots, kChipsAChunk,
		    [&](std::size_t begin, std::size_t end)
		    {
			    for (std::size_t slot = begin; slot < end; ++slot)
			    {
				    const auto particle = std::bit_cast<Glsl::Chips::Particle>(particles[first + slot]);
				    if (particle.velocityLifetime.w > 0.0f)
					    MoveOn(
					        chips[slot], read, emitter, particle,
					        Glsl::Chips::SerialOf(emitter, static_cast<std::uint32_t>(slot)));
				    else
					    chips[slot] = {};
			    }
		    });
		first += slots;
	}
}


std::span<const DebrisChip> DebrisChips::Of(std::uint64_t key) const
{
	const auto found = m_emitters.find(key);
	return found != m_emitters.end() ? std::span<const DebrisChip>{found->second}
	                                 : std::span<const DebrisChip>{};
}
} // namespace Jettison::Render
