#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <string_view>
#include <utility>
#include <vector>

#include <entt/entt.hpp>
#include <glm/glm.hpp>

namespace Jettison::Render
{
// A volume of probes (Scene::ProbeVolumeComponent) as it stands (docs/rendering.md, "Rooms lit by
// probes"): a box, and the grid of probes in it, each in the middle of a cell, so that none is in a
// wall the box ends at.
struct ProbeVolume
{
	entt::entity entity{entt::null};
	glm::dvec3 middle{0.0};

	// The box's axes, unit length, and half its sides along them, in metres.
	glm::dmat3 axes{1.0};
	glm::dvec3 halfSides{0.0};
	float margin{0.0f};
	glm::uvec3 grid{0};

	// Its first probe among them all.
	std::uint32_t first{0};

	std::uint32_t Probes() const
	{
		return grid.x * grid.y * grid.z;
	}

	// The metres from a place to the ball about its box, 0 within.
	double Distance(const glm::dvec3 &place) const;

	// How far outside its box a place is, by the side it is furthest past, in metres: under 0 within.
	double Past(const glm::dvec3 &place) const;

	// Whether another has its probes where this one's are, by the box, whose place may differ: it
	// carries them as it moves.
	bool HasProbesOf(const ProbeVolume &other) const;
};

// The most probes a scene has, and the most volumes a frame reads or fills at once.
inline constexpr std::uint32_t kMostProbes = 16384;
inline constexpr std::uint32_t kMostProbeVolumes = 32;

// The scene's volumes, in the order of their entities. One that the rest leave no room for is left out,
// and counted in leftOut.
std::vector<ProbeVolume> PlaceProbes(const entt::registry &registry, std::uint32_t &leftOut);

// probes.glsl's ProbeVolume, std430.
struct GpuProbeVolume
{
	std::array<glm::vec4, 3> toBox{};
	glm::vec4 halfSides{0.0f};
	glm::vec4 steps{0.0f};
	glm::uvec4 grid{0};
};
static_assert(sizeof(GpuProbeVolume) == 96);
static_assert(offsetof(GpuProbeVolume, halfSides) == 48);
static_assert(offsetof(GpuProbeVolume, steps) == 64);
static_assert(offsetof(GpuProbeVolume, grid) == 80);

GpuProbeVolume PackProbes(const ProbeVolume &volume, const glm::dvec3 &camera);

// What a round of rays is to do with a probe, as probe.glsl has it (kProbeFillsMoving and its like).
enum class ProbeTask : std::uint32_t
{
	FillMoving,
	Fill,
	FillLast,
	Follow,
	AskBeside,
	AskAnew
};

// probe_fill.comp's push constants.
struct ProbeFillPush
{
	glm::vec4 turn{0.0f, 0.0f, 0.0f, 1.0f};
	std::uint32_t firstVolume{0};
	std::uint32_t volumes{0};
	std::uint32_t firstProbe{0};
	std::uint32_t source{0};
	std::uint32_t target{0};
	float share{1.0f};
	ProbeTask does{ProbeTask::Fill};
	std::uint32_t place{0};
};
static_assert(sizeof(ProbeFillPush) == 48);

// Whether the probes follow what changes once they are filled, and how well (docs/rendering.md, "Rooms
// lit by probes"), with the names on the command line and in the settings (--probe-updates,
// render.probeUpdates): off, they stay as they were filled.
enum class ProbeUpdates : std::uint8_t
{
	Off,
	On,
	High
};
inline constexpr std::array<std::pair<std::string_view, ProbeUpdates>, 3> kProbeUpdatesNames{
    {{"high", ProbeUpdates::High}, {"on", ProbeUpdates::On}, {"off", ProbeUpdates::Off}}};

// How far the filling of the probes has come. It goes by steps, each of which gives every probe rays
// and reads what the last step left where they end, so each is a bounce more. The first are whole, for
// the bounces; and the rest the mean of all since, for the noise. A frame does a part of a step.
//
// What is shown stays whole till the new is: the steps go from one to the other of two layers besides.
class ProbeFill
{
  public:
	static constexpr std::uint32_t kLayers = 3;

	// With what those kept up go by: the light's (probe.glsl, kProbeAskedLayer), and the distances'.
	static constexpr std::uint32_t kLightLayers = 5;
	static constexpr std::uint32_t kDistanceLayers = 4;

	// In a white room each bounce has some seven tenths of the last; and the rays of so many steps come
	// to 4,700 a probe.
	static constexpr std::uint32_t kBounceSteps = 12;
	static constexpr std::uint32_t kMeanSteps = 36;
	static constexpr std::uint32_t kSteps = kBounceSteps + kMeanSteps;

	// The probes given rays in a frame, by the time that takes (docs/rendering.md).
	static constexpr std::uint32_t kProbesAFrame = 2048;

	// From the start, whatever was under way.
	void Begin()
	{
		m_step = 0;
		m_first = 0;
		m_filling = true;
	}

	void Stop()
	{
		m_filling = false;
	}

	bool Filling() const
	{
		return m_filling;
	}

	// The layer that is shown, once one has been filled.
	std::uint32_t Shown() const
	{
		return m_shown;
	}

	struct Part
	{
		// All but its volumes.
		ProbeFillPush push{};
		std::uint32_t probes{0};

		// Its first reads a layer that holds no light yet, which is to be cleared.
		bool first{false};

		// It is the last, and what it writes is shown from now.
		bool last{false};
	};

	// The next frame's, of so many probes, at least one, while it is filling.
	Part Next(std::uint32_t probes);

  private:
	bool m_filling{false};
	std::uint32_t m_shown{0};
	std::uint32_t m_step{0};
	std::uint32_t m_first{0};
};

// What a level of ProbeUpdates spends on a frame: rounds, each of which goes on from what the last
// left, so is a bounce more; the probes given rays in one; and of those of the last, one in how many is
// asked new rays besides, for as long as something changes.
struct ProbeUpkeep
{
	std::uint32_t rounds{0};
	std::uint32_t probes{0};
	std::uint32_t besides{1};
};

constexpr ProbeUpkeep UpkeepOf(ProbeUpdates level)
{
	// Best guesses: the everyday level's come to under a millisecond on an RTX 5060 Ti, and the dear
	// one's follow three times as fast and are asked anew four times as often.
	switch (level)
	{
		case ProbeUpdates::Off: return {};
		case ProbeUpdates::On: return {.rounds = 1, .probes = 896, .besides = 4};
		case ProbeUpdates::High: return {.rounds = 3, .probes = 1280, .besides = 1};
	}
	return {};
}

// Which of the filled probes the rounds of a frame give rays, once something they are lit by changes:
// those of the volume the camera is in or nearest first, and the rest in turn. A volume's are asked the
// same rays over, whose light changes only where the room's does, until the change is well past; then
// new ones, for a mean; and then rest, so a still room costs nothing and does not stir.
class ProbeKeep
{
  public:
	struct Part
	{
		// Its first volume is the list's.
		ProbeFillPush push{};
		std::uint32_t probes{0};

		// The first of its probes in the atlases.
		std::uint32_t stored{0};
	};

	// Something changed: every volume's begin again.
	void Stir()
	{
		for (Kept &kept : m_volumes)
		{
			kept.passes = 0;
			kept.resting = false;
		}
	}

	// They are as they are to be, as just filled.
	void Rest()
	{
		m_volumes.clear();
	}

	// The volumes that are read, before Next. One that is new is at rest.
	void Take(const std::vector<ProbeVolume> &volumes);

	bool Resting() const;

	// The next round's, each a run of one volume's probes, the layers left to the caller. A frame's
	// last has those asked new rays besides after all it follows: by the same light, before that is
	// shown.
	std::vector<Part> Next(
	    const std::vector<ProbeVolume> &volumes, const glm::dvec3 &camera, const ProbeUpkeep &upkeep,
	    bool last);

  private:
	struct Kept
	{
		entt::entity entity{entt::null};

		// The first of its probes still to be given rays in the pass over them all that is under way,
		// and how many of those are done since it was stirred.
		std::uint32_t next{0};
		std::uint32_t passes{0};
		bool resting{true};
	};

	std::vector<Kept> m_volumes;

	// The rounds, and whose turn it is after the nearest volume.
	std::uint32_t m_round{0};
	std::uint32_t m_turn{0};
};

// Something the probes' rays find or are lit by: which it is, where it stands and is turned by the axes
// of the volume it is in, what it shines with, and all else of it, as a hash; and the furthest it may
// have moved each way, in metres, for that to be no change.
struct ProbeSight
{
	std::uint64_t which{0};
	glm::mat4x3 stands{1.0f};
	glm::vec3 shines{0.0f};
	std::uint64_t looks{0};
	float least{0.002f};
};

// Tells when any of those has changed since the last time one had, by more than would be seen.
class ProbeWatch
{
  public:
	void See(const ProbeSight &sight)
	{
		m_now.push_back(sight);
	}

	// Once a frame's are all seen, in the same order every frame.
	bool Changed();

  private:
	std::vector<ProbeSight> m_now;
	std::vector<ProbeSight> m_last;
};
} // namespace Jettison::Render
