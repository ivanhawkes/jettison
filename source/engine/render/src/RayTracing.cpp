#include <jettison/render/RayTracing.h>

#include <algorithm>
#include <cstddef>
#include <set>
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
	std::ranges::sort(
	    candidates, {},
	    [](const RayCandidate &candidate) { return std::pair{candidate.distance, candidate.draw}; });
	std::set<std::uint32_t> structures;
	std::uint64_t used = 0;
	std::size_t kept = 0;
	for (; kept < candidates.size() && kept < mostInstances; ++kept)
	{
		const RayCandidate &candidate = candidates[kept];
		const bool first = structures.insert(candidate.structure).second;
		used += instanceBytes + (first ? candidate.bytes : 0);
		if (used > room)
			break;
	}
	candidates.resize(kept);
	std::ranges::sort(candidates, {}, &RayCandidate::draw);
	return candidates;
}
} // namespace Jettison::Render
