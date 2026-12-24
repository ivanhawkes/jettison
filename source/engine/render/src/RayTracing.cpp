#include <jettison/render/RayTracing.h>

#include <algorithm>
#include <cstddef>
#include <utility>

namespace Jettison::Render
{
std::vector<std::uint32_t> PlanRayLevels(std::span<const RayModelUse> models, std::uint64_t room)
{
	std::vector<std::uint32_t> levels;
	std::uint64_t total = 0;
	const auto bytesOf = [&](std::size_t model) { return models[model].bytes[levels[model] - 1]; };
	for (const RayModelUse &model : models)
	{
		levels.push_back(
		    std::clamp<std::uint32_t>(model.wanted, 1, static_cast<std::uint32_t>(model.bytes.size())));
		total += bytesOf(levels.size() - 1);
	}
	while (total > room)
	{
		std::size_t largest = models.size();
		for (std::size_t model = 0; model < models.size(); ++model)
			if (levels[model] > 1 && (largest == models.size() || bytesOf(model) > bytesOf(largest)))
				largest = model;
		if (largest == models.size())
			break;
		total -= bytesOf(largest);
		--levels[largest];
		total += bytesOf(largest);
	}
	return levels;
}


std::vector<RayCandidate> PlanRayInstances(
    std::vector<RayCandidate> candidates, std::uint64_t room, std::uint64_t instanceBytes,
    std::uint64_t mostInstances)
{
	std::uint32_t structures = 0;
	for (const RayCandidate &candidate : candidates)
		structures = std::max(structures, candidate.structure + 1);
	std::vector<bool> counted(structures);
	std::uint64_t used = 0;
	std::uint64_t instances = 0;
	const auto fits = [&](const RayCandidate &candidate)
	{
		used += (instanceBytes * candidate.instances) +
		        (counted[candidate.structure] ? 0 : candidate.bytes);
		instances += candidate.instances;
		counted[candidate.structure] = true;
		return used <= room && instances <= mostInstances;
	};

	// All of them in the common case, unsorted: the sorts of 10,000 take over a millisecond.
	if (std::ranges::all_of(candidates, fits))
		return candidates;
	counted.assign(structures, false);
	used = 0;
	instances = 0;
	std::ranges::sort(
	    candidates, {},
	    [](const RayCandidate &candidate) { return std::pair{candidate.distance, candidate.draw}; });
	std::size_t kept = 0;
	while (kept < candidates.size() && fits(candidates[kept]))
		++kept;
	candidates.resize(kept);
	std::ranges::sort(candidates, {}, &RayCandidate::draw);
	return candidates;
}


float RayStray(
    std::span<const ModelLod> levels, std::optional<std::uint32_t> drawn, std::uint32_t traced,
    float largestScale)
{
	if (drawn == traced)
		return 0.0f;
	return ((drawn ? levels[*drawn].stray : 0.0f) + levels[traced].stray) * largestScale;
}


bool MayShade(const Math::DSphere &body, const glm::dvec3 &towardsSun, double range)
{
	const double along = glm::dot(body.centre, towardsSun);
	return along > -range && glm::length(body.centre - along * towardsSun) < body.radius + range;
}
} // namespace Jettison::Render
