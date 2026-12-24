#include <jettison/render/RayTracing.h>

#include <doctest/doctest.h>

#include <algorithm>
#include <cstdint>
#include <vector>

using namespace Jettison::Render;

namespace
{
std::vector<std::uint32_t> Draws(const std::vector<RayCandidate> &kept)
{
	std::vector<std::uint32_t> draws;
	for (const RayCandidate &candidate : kept)
		draws.push_back(candidate.draw);
	return draws;
}
} // namespace


TEST_CASE("Ray levels: each model has its cook's while they fit, then the largest drop first")
{
	const std::vector<RayModelUse> models{{{10, 40, 100}, 3}, {{5, 30}, 2}, {{20}, 1}};
	CHECK(PlanRayLevels(models, 150) == std::vector<std::uint32_t>{3, 2, 1});

	// The first is the largest until it takes 40, and again, at 40 against 30.
	CHECK(PlanRayLevels(models, 149) == std::vector<std::uint32_t>{2, 2, 1});
	CHECK(PlanRayLevels(models, 89) == std::vector<std::uint32_t>{1, 2, 1});
	CHECK(PlanRayLevels(models, 59) == std::vector<std::uint32_t>{1, 1, 1});

	// None drops past its coarsest, and none is given a level it has not.
	CHECK(PlanRayLevels(models, 0) == std::vector<std::uint32_t>{1, 1, 1});
	CHECK(
	    PlanRayLevels(std::vector<RayModelUse>{{{10}, 4}, {{10, 20}, 0}}, 100) ==
	    std::vector<std::uint32_t>{1, 1});
}


TEST_CASE("Ray instances: the farthest leave first, a structure counted once however many share it")
{
	const std::vector<RayCandidate> candidates{
	    {0, 30.0, 7, 100}, {1, 10.0, 7, 100}, {2, 20.0, 8, 50}, {3, 40.0, 9, 10}, {4, 40.0, 7, 100}};
	constexpr std::uint64_t kEnough = 1000;
	CHECK(
	    Draws(PlanRayInstances(candidates, 165, 1, kEnough)) ==
	    std::vector<std::uint32_t>{0, 1, 2, 3, 4});

	// The last of two as far goes first; then the one whose structure is its own.
	CHECK(
	    Draws(PlanRayInstances(candidates, 164, 1, kEnough)) == std::vector<std::uint32_t>{0, 1, 2, 3});
	CHECK(Draws(PlanRayInstances(candidates, 163, 1, kEnough)) == std::vector<std::uint32_t>{0, 1, 2});
	CHECK(Draws(PlanRayInstances(candidates, 151, 1, kEnough)) == std::vector<std::uint32_t>{1});
	CHECK(Draws(PlanRayInstances(candidates, 100, 1, kEnough)).empty());

	// No more of them than the device takes.
	CHECK(Draws(PlanRayInstances(candidates, 165, 1, 2)) == std::vector<std::uint32_t>{1, 2});

	// One partly cut out is two instances, in the room and among those the device takes.
	std::vector<RayCandidate> split = candidates;
	split[1].instances = 2;
	CHECK(Draws(PlanRayInstances(split, 166, 1, kEnough)).size() == 5);
	CHECK(Draws(PlanRayInstances(split, 165, 1, kEnough)).size() == 4);
	CHECK(Draws(PlanRayInstances(split, 166, 1, 3)) == std::vector<std::uint32_t>{1, 2});
	CHECK(Draws(PlanRayInstances(split, 166, 1, 2)) == std::vector<std::uint32_t>{1});
}


TEST_CASE(
    "Ray stray: two levels are out by both their strays, at the instance's scale, and one by none")
{
	const std::vector<ModelLod> levels{{0, 1, 0.0f, 0.0f}, {1, 1, 0.1f, 0.25f}, {2, 1, 0.2f, 0.5f}};
	CHECK(RayStray(levels, 2, 2, 4.0f) == 0.0f);
	CHECK(RayStray(levels, 0, 1, 4.0f) == 1.0f);
	CHECK(RayStray(levels, 2, 1, 4.0f) == 3.0f);

	// A cut of meshlets is no level, the traced one's own triangles included.
	CHECK(RayStray(levels, std::nullopt, 1, 4.0f) == 1.0f);
}


TEST_CASE("Bodies before the sun: one sunwards whose shadow reaches the range, and no other")
{
	constexpr glm::dvec3 kSun{0.0, 0.0, 1.0};
	constexpr double kRange = 2'000.0;
	constexpr double kRadius = 6.0e6;
	CHECK(MayShade({{0.0, 0.0, 1.0e7}, kRadius}, kSun, kRange));
	CHECK(MayShade({{kRadius + 1'999.0, 0.0, 1.0e7}, kRadius}, kSun, kRange));
	CHECK_FALSE(MayShade({{kRadius + 2'001.0, 0.0, 1.0e7}, kRadius}, kSun, kRange));

	// The sun is overhead: the planet is behind whatever is over its day side.
	CHECK_FALSE(MayShade({{0.0, 0.0, -kRadius - 4.0e5}, kRadius}, kSun, kRange));

	// A camera on the terminator, some of what is about it in the light and some past it.
	CHECK(MayShade({{0.0, -kRadius, -1.0}, kRadius}, kSun, kRange));

	// Before a local light, whichever way it is: what reaches into the range.
	constexpr glm::dvec3 kAnyWay{0.0};
	CHECK(MayShade({{0.0, 0.0, -kRadius - 1'999.0}, kRadius}, kAnyWay, kRange));
	CHECK_FALSE(MayShade({{0.0, 0.0, kRadius + 2'001.0}, kRadius}, kAnyWay, kRange));
}
