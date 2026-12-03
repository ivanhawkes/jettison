#include <jettison/render/GeometryBudget.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <numeric>

namespace Jettison::Render
{
namespace
{
// The bytes the model's finer levels take that it could give up: down to the coarsest when the frame
// did not want it, and down to its want when it is finer than that.
std::uint32_t KeepLevels(const LevelUse &model, std::uint64_t frame)
{
	if (model.fixed)
		return std::max(model.loaded, 1u);
	return model.lastWant == frame ? std::max(model.wanted, 1u) : 1u;
}


// How many levels short of its want the frame's draws left the model, by its levels loaded.
std::int64_t Short(const LevelUse &model, std::uint32_t loaded, std::uint64_t frame)
{
	const std::int64_t wanted = model.lastWant == frame ? model.wanted : 0;
	return wanted - std::int64_t{loaded};
}
} // namespace


LevelPlan PlanLevels(
    std::span<const LevelUse> models, std::uint64_t budget, std::uint64_t used, std::uint64_t frame,
    LevelOrder order)
{
	LevelPlan plan;
	plan.loaded.reserve(models.size());
	for (const LevelUse &model : models)
		plan.loaded.push_back(
		    std::clamp<std::uint32_t>(
		        model.loaded, 1,
		        static_cast<std::uint32_t>(std::max<std::size_t>(model.bytes.size(), 1))));
	const auto bytesAt = [&](std::size_t index, std::uint32_t loaded)
	{ return models[index].bytes.empty() ? 0 : models[index].bytes[loaded - 1]; };

	// Those that could give levels up, the least recently wanted first, then the largest share first.
	std::vector<std::size_t> victims(models.size());
	std::iota(victims.begin(), victims.end(), std::size_t{0});
	std::erase_if(
	    victims,
	    [&](std::size_t index) { return plan.loaded[index] <= KeepLevels(models[index], frame); });
	std::ranges::sort(
	    victims,
	    [&](std::size_t left, std::size_t right)
	    {
		    if (models[left].lastWant != models[right].lastWant)
			    return models[left].lastWant < models[right].lastWant;
		    return left < right;
	    });
	const auto freeable = [&](std::size_t except)
	{
		std::uint64_t bytes = 0;
		for (const std::size_t victim : victims)
			if (victim != except && plan.loaded[victim] > KeepLevels(models[victim], frame))
				bytes += bytesAt(victim, plan.loaded[victim]) -
				         bytesAt(victim, KeepLevels(models[victim], frame));
		return bytes;
	};
	const auto free = [&](std::uint64_t needed, std::size_t except)
	{
		for (const std::size_t victim : victims)
		{
			if (used + needed <= budget)
				return;
			// A victim the wanted levels' giving way took below its keep has nothing left to free.
			const std::uint32_t keep = KeepLevels(models[victim], frame);
			if (victim == except || plan.loaded[victim] <= keep)
				continue;
			used -= bytesAt(victim, plan.loaded[victim]) - bytesAt(victim, keep);
			plan.loaded[victim] = keep;
		}
	};
	free(0, models.size());

	// Still over, the fixed share having grown into the budget (the deformed vertices, a model added):
	// the levels wanted give way too, a level at a time, in the order's turn.
	const auto givesWayBefore = [&](std::size_t left, std::size_t right)
	{
		if (order == LevelOrder::MostShort)
		{
			const std::int64_t leftShort = Short(models[left], plan.loaded[left], frame);
			const std::int64_t rightShort = Short(models[right], plan.loaded[right], frame);
			if (leftShort != rightShort)
				return leftShort < rightShort;
		}
		return plan.loaded[left] > plan.loaded[right];
	};
	while (used > budget)
	{
		std::size_t most = models.size();
		for (std::size_t index = 0; index < models.size(); ++index)
			if (plan.loaded[index] > 1 && !models[index].fixed &&
			    (most == models.size() || givesWayBefore(index, most)))
				most = index;
		if (most == models.size())
			break;
		used -= bytesAt(most, plan.loaded[most]) - bytesAt(most, plan.loaded[most] - 1);
		--plan.loaded[most];
	}

	std::vector<std::size_t> growers;
	for (std::size_t index = 0; index < models.size(); ++index)
		if (!models[index].fixed && models[index].lastWant == frame &&
		    models[index].wanted > plan.loaded[index] &&
		    plan.loaded[index] < models[index].bytes.size())
			growers.push_back(index);
	std::ranges::stable_sort(
	    growers,
	    [&](std::size_t left, std::size_t right)
	    {
		    if (order == LevelOrder::MostShort)
		    {
			    const std::int64_t leftShort = Short(models[left], plan.loaded[left], frame);
			    const std::int64_t rightShort = Short(models[right], plan.loaded[right], frame);
			    if (leftShort != rightShort)
				    return leftShort > rightShort;
		    }
		    return plan.loaded[left] < plan.loaded[right];
	    });
	for (const std::size_t index : growers)
	{
		const std::uint64_t step =
		    bytesAt(index, plan.loaded[index] + 1) - bytesAt(index, plan.loaded[index]);
		const std::uint64_t room = budget > used ? budget - used : 0;
		if (step > room && step > room + freeable(index))
			continue;
		free(step, index);
		used += step;
		++plan.loaded[index];
		plan.busy = true;
	}
	return plan;
}
} // namespace Jettison::Render
