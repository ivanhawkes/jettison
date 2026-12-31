#include <jettison/render/Particles.h>

#include <algorithm>
#include <bit>
#include <cmath>

#include <jettison/math/Integer.h>
#include <jettison/render/Plants.h>
#include <jettison/scene/Components.h>

namespace Jettison::Render
{
// The shaders' own source, as C++: particles.glsl is written in the subset of GLSL that GLM accepts.
namespace Glsl
{
using namespace glm;
#include "particles.glsl"
#include "ribbon.glsl"
} // namespace Glsl

static_assert(Glsl::kParticleGroupSize == kParticleGroupSize);
static_assert(Glsl::kParticleSortGroupSize == kParticleSortGroupSize);
static_assert(Glsl::kParticleSortBlock == kParticleSortBlock);
static_assert(Glsl::kParticleSortBlocks == static_cast<std::uint32_t>(ParticleSortKind::Blocks));
static_assert(Glsl::kParticleSortAcross == static_cast<std::uint32_t>(ParticleSortKind::Across));
static_assert(Glsl::kParticleSortWithin == static_cast<std::uint32_t>(ParticleSortKind::Within));
static_assert(Glsl::kMostParticlePoints == Scene::kMostParticlePoints);
static_assert(kGpuParticlePoints == Scene::kMostParticlePoints);
static_assert(Glsl::kLandingPasses == static_cast<std::uint32_t>(Scene::ParticleLanding::Pass));
static_assert(Glsl::kLandingDies == static_cast<std::uint32_t>(Scene::ParticleLanding::Die));
static_assert(Glsl::kLandingBounces == static_cast<std::uint32_t>(Scene::ParticleLanding::Bounce));
static_assert(Glsl::kLandingSlides == static_cast<std::uint32_t>(Scene::ParticleLanding::Slide));
static_assert(Glsl::kLandingSticks == static_cast<std::uint32_t>(Scene::ParticleLanding::Stick));
static_assert(Glsl::kParticleDebris == kParticleDebris);
static_assert(Glsl::kLeavesLanding == static_cast<std::uint32_t>(Scene::ParticleLeaving::Landing));
static_assert(Glsl::kLeavesDeath == static_cast<std::uint32_t>(Scene::ParticleLeaving::Death));

namespace
{
// The longest frame made up for.
constexpr double kMostSeconds = 0.25;

// The runs of births an emitter's bounds are kept in, a lifetime: a run is dropped when its last
// particle dies, so the bounds lose a trail's oldest part within this share of a lifetime of it going.
constexpr double kRunsALifetime = 8.0;

// How many times its own width a second a particle is sent at to be passing: most of its width a frame,
// at sixty frames a second.
constexpr float kPassingWidths = 50.0f;

// The most births' time at its rate between two that a ribbon joins: a birth is at the end of its share
// of its frame, so with a frame in which none is due they can be nearly so far apart. Past it the
// emitter was not sending.
constexpr float kRibbonGap = 3.0f;


// The widest an emitter's particles come to, and the most any hides.
float Widest(const Scene::ParticleEmitterComponent &emitter)
{
	if (emitter.overLife.empty())
		return std::max(emitter.size.x, emitter.size.y);
	return std::ranges::max(emitter.overLife, {}, &Scene::ParticlePoint::size).size;
}


float MostOpaque(const Scene::ParticleEmitterComponent &emitter)
{
	if (emitter.overLife.empty())
		return emitter.opacity;
	return std::ranges::max(emitter.overLife, {}, &Scene::ParticlePoint::opacity).opacity;
}
} // namespace


std::vector<ParticleSortPass> ParticleSortPasses(std::uint32_t slots)
{
	std::vector<ParticleSortPass> passes;
	if (slots == 0)
		return passes;
	const std::uint32_t runs = Math::DivideUp(slots, kParticleSortBlock);
	passes.push_back({ParticleSortKind::Blocks, 0, 0, runs});
	const std::uint32_t width = std::bit_ceil(slots);
	const std::uint32_t pairGroups = width / 2 / kParticleSortGroupSize;
	for (std::uint32_t merge = 2 * kParticleSortBlock; merge <= width; merge *= 2)
	{
		for (std::uint32_t stride = merge / 2; stride >= kParticleSortBlock; stride /= 2)
			passes.push_back({ParticleSortKind::Across, merge, stride, pairGroups});
		passes.push_back({ParticleSortKind::Within, merge, 0, runs});
	}
	return passes;
}


ParticlePool::ParticlePool(std::uint32_t slots) : m_slots{slots}
{
	Clear();
}


void ParticlePool::Clear()
{
	m_emitters.clear();
	m_free.clear();
	if (m_slots != 0)
		m_free.push_back({0, m_slots});
	m_used = 0;
}


bool ParticlePool::Allocate(std::uint32_t count, Range &range)
{
	const auto rounded = Math::AlignUp<std::uint32_t>(count, kParticleGroupSize);
	for (auto free = m_free.begin(); free != m_free.end(); ++free)
	{
		if (free->count < rounded)
			continue;
		range = {free->first, rounded};
		free->first += rounded;
		free->count -= rounded;
		if (free->count == 0)
			m_free.erase(free);
		m_used += rounded;
		return true;
	}
	return false;
}


void ParticlePool::Free(const Range &range)
{
	m_used -= range.count;
	const auto after = std::ranges::lower_bound(m_free, range.first, {}, &Range::first);
	const auto at = m_free.insert(after, range);

	// Joined to the free range after it, then to the one before.
	if (const auto next = at + 1; next != m_free.end() && at->first + at->count == next->first)
	{
		at->count += next->count;
		m_free.erase(next);
	}
	if (at != m_free.begin())
		if (const auto previous = at - 1; previous->first + previous->count == at->first)
		{
			previous->count += at->count;
			m_free.erase(at);
		}
}


void ParticlePool::Push(
    std::span<const Scene::FieldInput> fields, const glm::dmat4 &frame, double seconds, State &state,
    GpuEmitter &gpu)
{
	gpu.pushed.x = static_cast<std::uint32_t>(m_fields.size());
	const glm::dmat3 fromWorld = glm::transpose(glm::dmat3{frame});
	const auto pulls = [](const Scene::FieldInput &field)
	{ return field.field.shape.x == static_cast<float>(Scene::ForceFieldKind::Pull); };
	const auto reaches = [&](const Scene::FieldInput &field, const Births &run)
	{
		// Air carries nothing that has no drag.
		if (!pulls(field) && gpu.motion.z == 0.0f)
			return false;
		const glm::dvec3 middle = fromWorld * (glm::dvec3{field.placed[3]} - glm::dvec3{frame[3]});
		const glm::dvec3 nearest =
		    glm::clamp(middle, run.box.min - run.pushed, run.box.max + run.pushed);
		return glm::distance(middle, nearest) < double{field.field.shape.y};
	};
	for (const Scene::FieldInput &field : fields)
		if (std::ranges::any_of(state.births, [&](const Births &run) { return reaches(field, run); }))
			m_fields.push_back(Scene::FieldFrom(field, frame));
	gpu.pushed.y = static_cast<std::uint32_t>(m_fields.size()) - gpu.pushed.x;
	if (gpu.pushed.y == 0)
		return;
	for (Births &run : state.births)
	{
		double air = 0.0;
		double pull = 0.0;
		for (const Scene::FieldInput &field : fields)
			if (reaches(field, run))
				(pulls(field) ? pull : air) += std::abs(double{field.field.shape.z});
		run.blown = std::max(run.blown, air);
		run.pulled += pull * seconds;
	}
}


void ParticlePool::Update(
    std::span<const EmitterInput> inputs, const glm::dvec3 &camera, double seconds,
    std::vector<EmitterDraw> &draws, std::span<const Scene::FieldInput> fields)
{
	++m_frame;
	m_refused = 0;
	m_fields.clear();
	const double step = std::clamp(seconds, 0.0, kMostSeconds);
	m_clock += step;

	// The ones gone, and the ones asking for another capacity, give up their slots before any are
	// given, so a scene's emitters swapping round fit where they did.
	for (const EmitterInput &input : inputs)
		if (const auto found = m_emitters.find(input.key);
		    found != m_emitters.end() && found->second.capacity != input.emitter->capacity)
		{
			Free(found->second.range);
			m_emitters.erase(found);
		}
	for (const EmitterInput &input : inputs)
		if (const auto found = m_emitters.find(input.key); found != m_emitters.end())
			found->second.seen = m_frame;
	for (auto state = m_emitters.begin(); state != m_emitters.end();)
		if (state->second.seen != m_frame)
		{
			Free(state->second.range);
			state = m_emitters.erase(state);
		}
		else
			++state;

	// Those that others leave particles in after the rest. One leaves in one that leaves none itself
	// and that no other does, as a scene file is held to.
	m_leavers.assign(inputs.size(), std::nullopt);
	for (std::size_t at = 0; at < inputs.size(); ++at)
		if (const auto into = inputs[at].leavesIn;
		    into && *into < inputs.size() && !inputs[*into].leavesIn && !m_leavers[*into])
			m_leavers[*into] = at;
	m_order.clear();
	for (const bool left : {false, true})
		for (std::size_t at = 0; at < inputs.size(); ++at)
			if (m_leavers[at].has_value() == left)
				m_order.push_back(at);

	std::vector<std::optional<std::size_t>> drawnAs(inputs.size());
	for (const std::size_t place : m_order)
	{
		const EmitterInput &input = inputs[place];
		const Scene::ParticleEmitterComponent &emitter = *input.emitter;

		// Where the particles can be that may leave some in it this frame, in render space.
		std::optional<Math::DSphere> leaver;
		if (m_leavers[place] && drawnAs[*m_leavers[place]])
			leaver = draws[*drawnAs[*m_leavers[place]]].bounds;
		auto found = m_emitters.find(input.key);
		if (found == m_emitters.end())
		{
			State state;
			state.capacity = emitter.capacity;
			state.pulses = emitter.pulses;
			if (!Allocate(emitter.capacity, state.range))
			{
				++m_refused;
				continue;
			}
			found = m_emitters.emplace(input.key, state).first;
		}
		State &state = found->second;
		state.seen = m_frame;

		// The emitter in its particles' frame, the scale taken off the frame so a planet's six
		// million is not in every particle's metres.
		const glm::dmat4 frame = Scene::WithoutScale(input.frame);
		const glm::dmat3 turn{frame};
		const glm::dmat3 fromWorld = glm::transpose(turn);
		const glm::dvec3 at = fromWorld * (glm::dvec3{input.world[3]} - glm::dvec3{frame[3]});
		glm::dvec3 axis = -glm::dvec3{input.world[2]};
		axis = glm::length(axis) > 0.0 ? fromWorld * glm::normalize(axis) : glm::dvec3{0.0, 0.0, -1.0};
		if (!state.placed || state.frameKey != input.frameKey)
			state.previous = at;
		state.placed = true;
		state.frameKey = input.frameKey;

		// A ribbon's stay where the emitter was, and are not carried on by its speed.
		const glm::dvec3 velocity =
		    step > 0.0 && !emitter.ribbon ? (at - state.previous) / step : glm::dvec3{0.0};

		// The seconds this frame's births are spread through: a warm emitter's first active frame's, a
		// lifetime or as much of one as its slots hold at its rate, in which they were never stepped.
		// Whether its slots are new is another matter: a pulse while inactive may have used them.
		double spread = step;

		// Whether they are all of one moment, and how long before now the last of them was.
		bool atOnce = false;
		double latest = 0.0;
		std::uint64_t births = 0;
		if (emitter.active)
		{
			bool filled = false;
			if (emitter.warm && !state.burst)
			{
				spread = double{emitter.lifetime};
				if (emitter.rate > 0.0f)
				{
					const double toFill = static_cast<double>(emitter.capacity) / double{emitter.rate};
					filled = toFill <= spread;
					spread = std::min(spread, toFill);
				}
			}

			// The slots that fill are all of them: not their time at the rate, whose rounding can
			// leave one short of a whole number.
			if (filled)
			{
				births = emitter.capacity;
				state.carry = 0.0;
			}
			else
			{
				state.carry += double{emitter.rate} * spread;
				const double whole = std::floor(state.carry);
				births = static_cast<std::uint64_t>(whole);
				state.carry -= whole;
			}
			if (!state.burst)
			{
				births += emitter.burst;
				state.burst = true;
			}
		}
		else
			state.carry = 0.0;
		if (emitter.pulses != state.pulses)
		{
			// A cue's burst is all of one moment, so it is the same however the frames fall about it.
			if (births == 0 && !emitter.burstOn.empty())
			{
				atOnce = true;
				spread = 0.0;
				latest = std::clamp(emitter.pulseAge, 0.0, kMostSeconds);
			}
			births += std::uint64_t{emitter.burst} * (emitter.pulses - state.pulses);
			state.pulses = emitter.pulses;
		}
		const auto born = static_cast<std::uint32_t>(std::min<std::uint64_t>(births, state.capacity));

		// One with nothing alive is neither stepped nor drawn: a parked vehicle's plume costs nothing.
		// What it made dies within the longest lifetime it was born with, which the jitter only
		// shortens. The step that would end the last of them is not dispatched, so its slots are
		// emptied when it is born into again.
		if (born != 0 || leaver)
			state.liveUntil = std::max(state.liveUntil, m_clock + double{emitter.lifetime});
		if (born == 0 && !leaver && m_clock >= state.liveUntil)
		{
			state.previous = at;
			state.fresh = true;
			state.births.clear();
			continue;
		}

		EmitterDraw draw;
		draw.emitter = &emitter;
		draw.key = input.key;
		GpuEmitter &gpu = draw.gpu;
		glm::dmat4 toRender = frame;
		toRender[3] = glm::dvec4{glm::dvec3{frame[3]} - camera, 1.0};
		gpu.frameToRender = glm::mat4{toRender};
		const glm::dvec3 then = at - velocity * latest;
		gpu.origin = glm::vec4{glm::vec3{then}, emitter.radius};
		gpu.previous = glm::vec4{glm::vec3{atOnce ? then : state.previous}, static_cast<float>(spread)};
		gpu.pull = glm::vec4{emitter.pull, static_cast<float>(latest)};
		gpu.axis = glm::vec4{glm::vec3{axis}, std::cos(emitter.spread)};
		gpu.motion = glm::vec4{emitter.speed, emitter.speedJitter, emitter.drag, emitter.lifetime};
		gpu.inherited = glm::vec4{glm::vec3{velocity}, emitter.lifetimeJitter};
		const float opacity = MostOpaque(emitter);
		gpu.shape = glm::vec4{emitter.size, emitter.stretch, opacity};
		gpu.colorStart = emitter.color;
		gpu.colorEnd = emitter.colorEnd;
		gpu.picture.x =
		    static_cast<std::uint32_t>(std::min(emitter.overLife.size(), gpu.points.size()));
		for (std::size_t point = 0; point < gpu.picture.x; ++point)
		{
			const Scene::ParticlePoint &look = emitter.overLife[point];
			gpu.points.at(point) = {look.color, {look.at, look.size, look.opacity, 0.0f}};
		}
		gpu.wind = {emitter.wind, emitter.windLean, 0.0f, 0.0f};
		const bool drawnTo = emitter.ribbon && emitter.active && emitter.rate > 0.0f;
		if (emitter.ribbon)
		{
			const double repeat{emitter.ribbon->repeat};
			gpu.form = {
			    emitter.rate > 0.0f ? kRibbonGap / emitter.rate : emitter.lifetime,
			    emitter.ribbon->repeat, static_cast<float>(std::fmod(m_clock, repeat) / repeat),
			    drawnTo ? 1.0f : 0.0f};
		}
		if (emitter.debris)
		{
			// As a ball lies, until its model says how thick it is.
			gpu.picture.z = kParticleDebris;
			gpu.form.x = 0.5f;
		}
		gpu.pushed.w = static_cast<std::uint32_t>(emitter.leavesAt);
		const bool lit = emitter.albedo.x > 0.0f || emitter.albedo.y > 0.0f || emitter.albedo.z > 0.0f;
		gpu.albedo = glm::vec4{emitter.albedo, lit ? 1.0f : 0.0f};

		// One that hides what is behind it is drawn furthest first; light alone adds up the same in
		// any order, so it is not sorted.
		const bool passing = !emitter.ribbon && emitter.speed > kPassingWidths * Widest(emitter);
		gpu.layering = glm::vec4{
		    opacity > 0.0f ? 1.0f : 0.0f, emitter.soft, passing ? 1.0f : 0.0f,
		    static_cast<float>(emitter.landing)};
		gpu.slots = glm::uvec4{state.range.first, state.capacity, state.cursor, born};
		gpu.spawn = glm::uvec4{
		    state.serial, emitter.seed, state.fresh ? 1u : 0u,
		    glm::floatBitsToUint(static_cast<float>(step))};

		// Where this frame's births can get to: born along the way from where the emitter was to where
		// it is, at the edge of its sphere, and sent at their fastest, with the emitter's own speed
		// through the frame, which they keep or are left behind by, for their longest life. They join
		// the latest run unless it is a share of a lifetime old; runs whose particles are all dead go.
		// A ribbon is drawn to its emitter in the frames between its births too.
		std::erase_if(state.births, [this](const Births &run) { return run.until <= m_clock; });
		if (born != 0 || leaver || drawnTo)
		{
			// A pull adds to its speed for all its life, and half of that to how far it goes in it.
			const double pulled = double{glm::length(emitter.pull)} * double{emitter.lifetime};
			// The wind carries none faster than itself, nor a picture's top further than it leans.
			const double gust = glm::length(kBreeze) * kStrongestGust;
			const double blown = emitter.drag > 0.0f ? gust * double{emitter.wind} : 0.0;
			const double fastest = double{emitter.speed} + glm::length(velocity) + pulled + blown;
			const double reach = (fastest - 0.5 * pulled) * double{emitter.lifetime} +
			                     double{emitter.radius} +
			                     gust * double{emitter.windLean} * double{Widest(emitter)};
			Math::DAabb box{glm::min(state.previous, at) - reach, glm::max(state.previous, at) + reach};
			if (leaver)
			{
				const glm::dvec3 middle = fromWorld * (leaver->centre + camera - glm::dvec3{frame[3]});
				box = {
				    glm::min(box.min, middle - leaver->radius - reach),
				    glm::max(box.max, middle + leaver->radius + reach)};
			}
			const double until = m_clock + double{emitter.lifetime};
			if (state.births.empty() ||
			    m_clock - state.births.back().opened >= double{emitter.lifetime} / kRunsALifetime)
				state.births.push_back({box, m_clock, until, fastest});
			else
			{
				Births &run = state.births.back();
				run.box = {glm::min(run.box.min, box.min), glm::max(run.box.max, box.max)};
				run.until = std::max(run.until, until);
				run.fastest = std::max(run.fastest, fastest);
			}
		}

		// The fields, for as long as the longest lived of what is stepped this frame has been.
		const double lived = std::max({step, born != 0 ? spread : 0.0, latest});
		if (!fields.empty())
			Push(fields, frame, lived, state, gpu);

		// Every run's place, in render space, with each particle drawn its widest and longest now.
		Math::DAabb box = state.births.front().box;
		double fastest = 0.0;
		for (Births &run : state.births)
		{
			run.pushed += (run.blown + run.pulled) * lived;
			box = {
			    glm::min(box.min, run.box.min - run.pushed),
			    glm::max(box.max, run.box.max + run.pushed)};
			fastest = std::max(fastest, run.fastest + run.blown + run.pulled);
		}
		const double drawn =
		    0.5 * double{Widest(emitter)} * double{emitter.ribbon ? Glsl::kRibbonMitre : 1.0f} +
		    fastest * double{emitter.stretch};
		draw.bounds = {
		    glm::dvec3{toRender * glm::dvec4{0.5 * (box.min + box.max), 1.0}},
		    0.5 * glm::distance(box.min, box.max) + drawn};
		drawnAs[place] = draws.size();
		if (leaver)
			draws[*drawnAs[*m_leavers[place]]].gpu.pushed.z =
			    static_cast<std::uint32_t>(draws.size()) + 1;
		draws.push_back(draw);

		state.cursor = (state.cursor + born) % state.capacity;
		state.serial += born;
		state.previous = at;
		state.fresh = false;
	}
}


void ParticlePool::LeaveUnstepped()
{
	for (auto &[key, state] : m_emitters)
		state.fresh = true;
}


double FringeDistance(const Math::DSphere &bounds, std::span<const EmitterDraw> emitters)
{
	double furthest = glm::length(bounds.centre);
	for (const EmitterDraw &emitter : emitters)
		if (glm::distance(emitter.bounds.centre, bounds.centre) < emitter.bounds.radius + bounds.radius)
			furthest = std::max(furthest, glm::length(emitter.bounds.centre));
	return furthest;
}
} // namespace Jettison::Render
