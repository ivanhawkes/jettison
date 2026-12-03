#include <jettison/render/GeometryBudget.h>

#include <doctest/doctest.h>

#include <cstdint>
#include <vector>

using namespace Jettison::Render;

namespace
{
// A model of three levels: 100 bytes with its coarsest, 300 with two, 1,000 with all three.
LevelUse Model(std::uint32_t loaded, std::uint32_t wanted, std::uint64_t lastWant)
{
	return {{100, 300, 1000}, loaded, wanted, lastWant};
}


std::uint64_t Used(const std::vector<LevelUse> &models, const LevelPlan &plan)
{
	std::uint64_t used = 0;
	for (std::size_t index = 0; index < models.size(); ++index)
		used += models[index].bytes[plan.loaded[index] - 1];
	return used;
}
} // namespace


TEST_CASE("Geometry budget: a level more a plan for each model wanted finer, the fewest loaded first")
{
	const std::vector<LevelUse> models{Model(2, 3, 7), Model(1, 3, 7), Model(1, 1, 7), Model(1, 3, 6)};

	// Room for everything: each wanted finer loads one level, the one wanted last frame not at all.
	LevelPlan plan = PlanLevels(models, 10'000, 500, 7);
	CHECK(plan.loaded == std::vector<std::uint32_t>{3, 2, 1, 1});
	CHECK(plan.busy);

	// Room for 300 more: the one with one level loaded goes first, and the other's 700 does not fit.
	plan = PlanLevels(models, 800, 500, 7);
	CHECK(plan.loaded == std::vector<std::uint32_t>{2, 2, 1, 1});
	CHECK(plan.busy);

	// No room, and nothing to give up but the fourth's coarsest, which stays.
	plan = PlanLevels(models, 500, 500, 7);
	CHECK(plan.loaded == std::vector<std::uint32_t>{2, 1, 1, 1});
	CHECK_FALSE(plan.busy);

	// Everything as wanted: nothing to do.
	const std::vector<LevelUse> settled{Model(3, 3, 7), Model(1, 1, 7)};
	plan = PlanLevels(settled, 1'100, 1'100, 7);
	CHECK(plan.loaded == std::vector<std::uint32_t>{3, 1});
	CHECK_FALSE(plan.busy);
}


TEST_CASE(
    "Geometry budget: room made from levels not wanted, the least recently first, and only if enough")
{
	// The first two hold 2,000 that nobody wanted last frame; the third wants its second level.
	const std::vector<LevelUse> models{Model(3, 3, 4), Model(3, 3, 5), Model(1, 2, 7)};
	LevelPlan plan = PlanLevels(models, 2'100, 2'100, 7);
	CHECK(plan.loaded == std::vector<std::uint32_t>{1, 3, 2});
	CHECK(Used(models, plan) <= 2'100);
	CHECK(plan.busy);

	// A step larger than all there is to give up unloads nothing.
	const std::vector<LevelUse> large{Model(2, 2, 4), {{100, 5'000}, 1, 2, 7}};
	plan = PlanLevels(large, 1'000, 400, 7);
	CHECK(plan.loaded == std::vector<std::uint32_t>{2, 1});
	CHECK_FALSE(plan.busy);

	// One wanted at a coarser level than it holds gives up the finer ones, down to its want.
	const std::vector<LevelUse> coarser{Model(3, 2, 7), Model(1, 2, 7)};
	plan = PlanLevels(coarser, 1'100, 1'100, 7);
	CHECK(plan.loaded == std::vector<std::uint32_t>{2, 2});
	CHECK(Used(coarser, plan) <= 1'100);
}


TEST_CASE("Geometry budget: over it, levels nobody wanted go first, then wanted ones, a coarsest never")
{
	// Something else grew: 2,100 used of 1,500. The least recently wanted gives way first; the one
	// wanted last frame keeps its levels.
	const std::vector<LevelUse> models{Model(3, 3, 5), Model(3, 3, 4), Model(3, 3, 7)};
	LevelPlan plan = PlanLevels(models, 1'500, 3'100, 7);
	CHECK(plan.loaded == std::vector<std::uint32_t>{1, 1, 3});
	CHECK_FALSE(plan.busy);

	// Still over with nothing unwanted to give up: the wanted give way, the most loaded first, a level
	// at a time.
	const std::vector<LevelUse> wanted{Model(3, 3, 7), Model(2, 3, 7)};
	plan = PlanLevels(wanted, 700, 1'300, 7);
	CHECK(plan.loaded == std::vector<std::uint32_t>{2, 2});
	plan = PlanLevels(wanted, 500, 1'300, 7);
	CHECK(plan.loaded == std::vector<std::uint32_t>{1, 2});
	CHECK_FALSE(plan.busy);

	// A model that gave up its unwanted levels and then a wanted one has nothing more to free: no
	// other model grows into it, nor is it given its levels back.
	const std::vector<LevelUse> overflow{Model(3, 2, 7), {{100, 300}, 1, 2, 7}};
	plan = PlanLevels(overflow, 300, 1'100, 7);
	CHECK(plan.loaded == std::vector<std::uint32_t>{1, 1});
	CHECK(Used(overflow, plan) <= 300);

	// Still over with every coarsest alone: they stay.
	plan = PlanLevels(models, 10, 3'100, 7);
	CHECK(plan.loaded == std::vector<std::uint32_t>{1, 1, 1});

	// A model of one level, and counts out of range, are taken as they can be.
	const std::vector<LevelUse> odd{{{100}, 1, 3, 7}, {{100, 300}, 0, 0, 0}, {{100, 300}, 5, 2, 7}};
	plan = PlanLevels(odd, 10'000, 500, 7);
	CHECK(plan.loaded == std::vector<std::uint32_t>{1, 1, 2});
}


TEST_CASE(
    "Texture budget: the furthest short of its want served first, the least short giving way first")
{
	// Four levels: 100 bytes with the coarsest, then 300, 1,000 and 3,000.
	const auto texture = [](std::uint32_t loaded, std::uint32_t wanted)
	{ return LevelUse{{100, 300, 1'000, 3'000}, loaded, wanted, 7}; };

	// Room for 700 more: the first, two short, takes its 700 before the second, one short, its 200;
	// the geometry budget's order serves the fewest loaded, the second, first.
	const std::vector<LevelUse> growing{texture(2, 4), texture(1, 2)};
	LevelPlan plan = PlanLevels(growing, 1'100, 400, 7, LevelOrder::MostShort);
	CHECK(plan.loaded == std::vector<std::uint32_t>{3, 1});
	plan = PlanLevels(growing, 1'100, 400, 7);
	CHECK(plan.loaded == std::vector<std::uint32_t>{2, 2});

	// Over the budget with both wanted: the second, at its want, gives way first; the geometry budget's
	// order takes the first, the most loaded.
	const std::vector<LevelUse> over{texture(3, 4), texture(2, 2)};
	plan = PlanLevels(over, 1'200, 1'300, 7, LevelOrder::MostShort);
	CHECK(plan.loaded == std::vector<std::uint32_t>{3, 1});
	plan = PlanLevels(over, 1'200, 1'300, 7);
	CHECK(plan.loaded == std::vector<std::uint32_t>{2, 2});

	// Planned again until nothing grows: the shortfalls even out, a level a turn, within the budget.
	std::vector<LevelUse> settling{texture(1, 4), texture(1, 3), texture(1, 2)};
	std::uint64_t used = 300;
	for (plan = PlanLevels(settling, 2'300, used, 7, LevelOrder::MostShort); plan.busy;
	     plan = PlanLevels(settling, 2'300, used, 7, LevelOrder::MostShort))
	{
		for (std::size_t index = 0; index < settling.size(); ++index)
			settling[index].loaded = plan.loaded[index];
		used = Used(settling, plan);
	}
	CHECK(plan.loaded == std::vector<std::uint32_t>{3, 3, 2});
	CHECK(Used(settling, plan) == 2'300);
}


TEST_CASE("Texture budget: a texture whose levels cannot change keeps them, and the others make room")
{
	// The first has a read in flight or failed one, holding its two levels' 5 bytes; the second wants
	// its second level. Over the budget, the fixed one gives none up on paper, so the second is not
	// grown into bytes the first still holds.
	LevelUse fixed{{1, 5}, 2, 2, 7, true};
	const LevelUse growing{{1, 3}, 1, 2, 7};
	LevelPlan plan = PlanLevels(std::vector{fixed, growing}, 5, 6, 7, LevelOrder::MostShort);
	CHECK(plan.loaded == std::vector<std::uint32_t>{2, 1});
	CHECK_FALSE(plan.busy);

	// The wanted give way around it: the second, at its want, comes down to its coarsest.
	const LevelUse held{{1, 3}, 2, 2, 7};
	plan = PlanLevels(std::vector{fixed, held}, 6, 8, 7, LevelOrder::MostShort);
	CHECK(plan.loaded == std::vector<std::uint32_t>{2, 1});

	// Wanted finer than it holds, or not wanted at all, it is neither grown nor taken down.
	fixed.wanted = 0;
	fixed.lastWant = 3;
	plan = PlanLevels(std::vector{fixed}, 1, 5, 7, LevelOrder::MostShort);
	CHECK(plan.loaded == std::vector<std::uint32_t>{2});
	fixed.loaded = 1;
	fixed.wanted = 2;
	fixed.lastWant = 7;
	plan = PlanLevels(std::vector{fixed}, 100, 1, 7, LevelOrder::MostShort);
	CHECK(plan.loaded == std::vector<std::uint32_t>{1});
}
