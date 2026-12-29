#include <jettison/render/Probes.h>

#include <algorithm>
#include <cmath>
#include <numbers>

#include <jettison/scene/Components.h>

namespace Jettison::Render
{
double ProbeVolume::Distance(const glm::dvec3 &place) const
{
	return std::max(glm::length(place - middle) - glm::length(halfSides), 0.0);
}


bool ProbeVolume::HasProbesOf(const ProbeVolume &other) const
{
	// A turn or a scale read back from a matrix is not the same to the last bit.
	constexpr double kSame = 1.0e-3;
	return entity == other.entity && grid == other.grid && first == other.first &&
	       glm::all(glm::lessThan(glm::abs(halfSides - other.halfSides), glm::dvec3{kSame}));
}


std::vector<ProbeVolume> PlaceProbes(const entt::registry &registry, std::uint32_t &leftOut)
{
	std::vector<ProbeVolume> volumes;
	leftOut = 0;
	const auto view =
	    registry.view<const Scene::ProbeVolumeComponent, const Scene::WorldTransformComponent>(
	        entt::exclude<Scene::HiddenComponent>);
	std::vector<entt::entity> entities{view.begin(), view.end()};
	std::ranges::sort(entities, {}, [](entt::entity entity) { return entt::to_integral(entity); });
	std::uint32_t probes = 0;
	for (const entt::entity entity : entities)
	{
		const auto &[component, world] = view.get(entity);
		ProbeVolume volume;
		volume.entity = entity;
		volume.middle = glm::dvec3{world.matrix[3]};
		volume.margin = component.margin;
		double count = 1.0;
		for (glm::length_t axis = 0; axis < 3; ++axis)
		{
			const glm::dvec3 side{world.matrix[axis]};
			volume.halfSides[axis] = glm::length(side);
			volume.axes[axis] = side / std::max(volume.halfSides[axis], 1.0e-9);

			// As near the spacing as whole cells come.
			const double cells =
			    std::max(std::round(2.0 * volume.halfSides[axis] / double{component.spacing}), 1.0);
			count *= cells;
			volume.grid[axis] = static_cast<std::uint32_t>(std::min(cells, double{kMostProbes}));
		}
		if (volumes.size() == kMostProbeVolumes || count > static_cast<double>(kMostProbes - probes))
		{
			++leftOut;
			continue;
		}
		volume.first = probes;
		probes += volume.Probes();
		volumes.push_back(volume);
	}
	return volumes;
}


GpuProbeVolume PackProbes(const ProbeVolume &volume, const glm::dvec3 &camera)
{
	GpuProbeVolume gpu;
	const glm::dvec3 origin = camera - volume.middle;
	for (glm::length_t axis = 0; axis < 3; ++axis)
		gpu.toBox.at(static_cast<std::size_t>(axis)) = glm::vec4{
		    glm::vec3{volume.axes[axis]}, static_cast<float>(glm::dot(volume.axes[axis], origin))};
	const glm::vec3 steps{2.0 * volume.halfSides / glm::dvec3{volume.grid}};
	gpu.halfSides = glm::vec4{glm::vec3{volume.halfSides}, volume.margin};
	gpu.steps = glm::vec4{steps, std::min({steps.x, steps.y, steps.z})};
	gpu.grid = glm::uvec4{volume.grid, volume.first};
	return gpu;
}


namespace
{
// A turn for each step, any as likely as any other (Shoemake, "Uniform Random Rotations", Graphics Gems
// III, 1992), by three numbers that no two steps have near one another (the additive recurrence of the
// root of x^4 = x + 1).
glm::vec4 TurnOf(std::uint32_t step)
{
	constexpr double kRoot = 1.2207440846057596;
	const auto share = [step](double by)
	{
		const double along = 0.5 + by * (step + 1.0);
		return along - std::floor(along);
	};
	const double first = share(1.0 / kRoot);
	const double second = 2.0 * std::numbers::pi * share(1.0 / (kRoot * kRoot));
	const double third = 2.0 * std::numbers::pi * share(1.0 / (kRoot * kRoot * kRoot));
	const double less = std::sqrt(1.0 - first);
	const double more = std::sqrt(first);
	return glm::vec4{glm::dvec4{
	    less * std::sin(second), less * std::cos(second), more * std::sin(third),
	    more * std::cos(third)}};
}
} // namespace


ProbeFill::Part ProbeFill::Next(std::uint32_t probes)
{
	Part part;
	const std::uint32_t one = (m_shown + 1) % kLayers;
	const std::uint32_t other = (m_shown + 2) % kLayers;
	part.push.turn = TurnOf(m_step);
	part.push.firstProbe = m_first;
	part.push.source = m_step % 2 == 0 ? one : other;
	part.push.target = m_step % 2 == 0 ? other : one;

	// The last whole step is the first of the mean.
	part.push.share =
	    m_step < kBounceSteps ? 1.0f : 1.0f / static_cast<float>(m_step - kBounceSteps + 2);
	part.probes = std::min(probes - m_first, kProbesAFrame);
	part.first = m_step == 0 && m_first == 0;
	m_first += part.probes;
	if (m_first < probes)
		return part;
	m_first = 0;
	if (++m_step < kSteps)
		return part;
	part.last = true;
	m_shown = part.push.target;
	m_filling = false;
	return part;
}
} // namespace Jettison::Render
