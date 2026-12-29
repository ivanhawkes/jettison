#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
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
};
static_assert(sizeof(ProbeFillPush) == 40);

// How far the filling of the probes has come. It goes by steps, each of which gives every probe rays
// and reads what the last step left where they end, so each is a bounce more. The first are whole, for
// the bounces; and the rest the mean of all since, for the noise. A frame does a part of a step.
//
// What is shown stays whole till the new is: the steps go from one to the other of two layers besides.
class ProbeFill
{
  public:
	static constexpr std::uint32_t kLayers = 3;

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
} // namespace Jettison::Render
