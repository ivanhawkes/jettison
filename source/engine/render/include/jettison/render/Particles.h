#pragma once

#include <glm/glm.hpp>

#include <cstdint>
#include <map>
#include <optional>
#include <span>
#include <vector>

#include <jettison/math/Bounds.h>
#include <jettison/render/Culling.h>
#include <jettison/render/FrameData.h>
#include <jettison/scene/Fields.h>

namespace Jettison::Scene
{
struct ParticleEmitterComponent;
}

namespace Jettison::Render
{
// The particle emitters' CPU half (docs/rendering-effects.md, "Particles"). The particles themselves
// are the GPU's: a pool of slots, device-local and kept from frame to frame, that particles.comp steps
// in place and particle.vert draws. What the CPU keeps is each emitter's share of the pool, a ring its
// births go round, and the count of what it has made, so it is told each frame only how many are
// born and where; nothing is read back. Nothing here touches the device, so the render suite checks
// the bookkeeping, and the shaders' own source compiled as C++, without one.

// The workgroup particles.comp steps an emitter's slots in (particles.glsl); an emitter's share of
// the pool starts at a multiple of it.
inline constexpr std::uint32_t kParticleGroupSize = 64;

// The workgroup particles_sort.comp sorts in, and the run of an emitter's slots it sorts whole in
// shared memory, two an invocation (particles.glsl).
inline constexpr std::uint32_t kParticleSortGroupSize = 256;
inline constexpr std::uint32_t kParticleSortBlock = 2 * kParticleSortGroupSize;

// What a dispatch of particles_sort.comp does, as particles.glsl numbers them.
enum class ParticleSortKind : std::uint32_t
{
	// Every run of kParticleSortBlock slots sorted whole, its keys read from the pool.
	Blocks,
	// One step of a merge, its stride a run or longer.
	Across,
	// The steps of a merge whose strides are within a run.
	Within,
};

// One dispatch of an emitter's sort, and the workgroups it takes.
struct ParticleSortPass
{
	ParticleSortKind kind{ParticleSortKind::Blocks};
	std::uint32_t width{0};
	std::uint32_t stride{0};
	std::uint32_t groups{0};
};

// The dispatches that sort an emitter's slots furthest first, each to wait on the one before: its
// runs sorted, then each merge wider than a run, its steps across runs one at a time and those within
// a run together; none for no slots. An emitter of more slots takes the same steps as one of fewer
// and then more, so the frame's sorted emitters are dispatched together, a step of each at a time.
std::vector<ParticleSortPass> ParticleSortPasses(std::uint32_t slots);

// One emitter as the frame found it.
struct EmitterInput
{
	// What keeps its slots from frame to frame: its entity.
	std::uint64_t key{0};
	const Scene::ParticleEmitterComponent *emitter{};

	// The emitter's world transform, and the entity its particles are at rest in, and that entity's
	// world transform (the emitter's own, when it names none), in the system frame.
	glm::dmat4 world{1.0};
	std::uint64_t frameKey{0};
	glm::dmat4 frame{1.0};

	// Which of the frame's emitters its particles leave others in, by its place among them.
	std::optional<std::size_t> leavesIn;
};

// One emitter that has slots this frame: what the GPU is told, and how far its particles can reach in
// render space, which the frame culls it against and sorts it by.
struct EmitterDraw
{
	GpuEmitter gpu;
	Math::DSphere bounds;
	const Scene::ParticleEmitterComponent *emitter{};

	// Its input's.
	std::uint64_t key{0};
};

// How far off a draw's fringe, the blended edge of what is cut out softly, is sorted: as far as its
// bounds' centre, and no nearer than an emitter whose particles reach about them, which are then drawn
// over it. Drawn over them, the strands of hair standing in mist would be dark against the rest of it,
// which is opaque and has the mist over it.
double FringeDistance(const Math::DSphere &bounds, std::span<const EmitterDraw> emitters);

class ParticlePool
{
  public:
	// The pool's slots. An emitter's share starts at a multiple of particles.comp's workgroup.
	explicit ParticlePool(std::uint32_t slots);

	// The frame's emitters, given the seconds since the last frame (clamped to a quarter of a second,
	// so a hitch is not made up for by a quarter second's births at once). An emitter keeps its slots
	// while every frame lists it, is given them when it comes (emptied before its first births) and
	// loses them in a frame that leaves it out; one asking for another capacity is given new ones. One
	// that does not fit is left out, and counted. `draws` gets one for each emitter with slots and
	// something alive in them, or born this frame, in the inputs' order, its positions taken off the
	// camera's in double precision; one with nothing alive keeps its slots, unstepped, and has them
	// emptied before it is born into again. `draws` comes empty. Those that others leave particles in
	// (GpuEmitter::pushed) come after all the rest, to be stepped once those are. A field reaches the
	// emitters whose particles can be within it.
	void Update(
	    std::span<const EmitterInput> inputs, const glm::dvec3 &camera, double seconds,
	    std::vector<EmitterDraw> &draws, std::span<const Scene::FieldInput> fields = {});

	// The last Update's fields, each once for each emitter it reaches, from that emitter's frame.
	std::span<const Scene::GpuField> Fields() const
	{
		return m_fields;
	}

	// That what the last Update gave was not stepped on the device: every emitter's slots are emptied
	// before its next births, and its count of what it has made goes on.
	void LeaveUnstepped();

	// Every emitter's slots given up, as a replaced scene's are.
	void Clear();

	std::uint32_t Slots() const
	{
		return m_slots;
	}

	std::uint32_t UsedSlots() const
	{
		return m_used;
	}

	// The emitters left out for want of room in the last frame.
	std::uint32_t Refused() const
	{
		return m_refused;
	}

  private:
	struct Range
	{
		std::uint32_t first{0};
		std::uint32_t count{0};
	};

	// Where a run of an emitter's births can be until the last of them dies, in its particles' frame:
	// the box of the places they were born in, grown by how far the fastest can go in its lifetime.
	struct Births
	{
		Math::DAabb box;
		double opened{0.0};
		double until{0.0};

		// The fastest any was sent, with the emitter's own speed.
		double fastest{0.0};

		// The most the fields that have reached them add to that, by their air and by their pull, and
		// how far they can have been pushed out of the box.
		double blown{0.0};
		double pulled{0.0};
		double pushed{0.0};
	};

	struct State
	{
		Range range;
		std::uint32_t capacity{0};

		// The slot, as an index into its own, its next birth takes; and how many it has made.
		std::uint32_t cursor{0};
		std::uint32_t serial{0};

		// The share of a birth carried from frame to frame at its rate.
		double carry{0.0};
		std::uint32_t pulses{0};

		// Its burst has been made, on its first frame active.
		bool burst{false};

		// Its slots are to be emptied before its next births: they are new, or were left unstepped
		// holding what was alive.
		bool fresh{true};

		// The pool's clock when the last particle it made dies, and where its live particles can be.
		double liveUntil{0.0};
		std::vector<Births> births;

		// Where it was in its frame at the last frame, once it has been given one, and which frame that
		// was.
		bool placed{false};
		glm::dvec3 previous{0.0};
		std::uint64_t frameKey{0};
		std::uint64_t seen{0};
	};

	bool Allocate(std::uint32_t count, Range &range);

	void Free(const Range &range);

	// Gives the emitter the fields that reach where its particles can be, and lets that out by how far
	// each can push them in the seconds.
	void Push(
	    std::span<const Scene::FieldInput> fields, const glm::dmat4 &frame, double seconds,
	    State &state, GpuEmitter &gpu);

	std::uint32_t m_slots{0};
	std::uint32_t m_used{0};
	std::uint32_t m_refused{0};
	std::uint64_t m_frame{0};

	// The seconds the pool has stepped through.
	double m_clock{0.0};

	// Ordered by key, so which emitter is given room first is the same every run.
	std::map<std::uint64_t, State> m_emitters;

	// The free ranges, by their first slot, none touching another.
	std::vector<Range> m_free;

	std::vector<Scene::GpuField> m_fields;

	// The frame's emitters in the order they are given slots in, and which of them leaves particles in
	// each.
	std::vector<std::size_t> m_order;
	std::vector<std::optional<std::size_t>> m_leavers;
};
} // namespace Jettison::Render
