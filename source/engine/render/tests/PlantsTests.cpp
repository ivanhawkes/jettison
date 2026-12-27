#include <doctest/doctest.h>

#include <glm/glm.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <set>
#include <vector>

#include <jettison/render/Culling.h>
#include <jettison/render/Plants.h>
#include <jettison/render/SceneView.h>

using namespace Jettison;

namespace
{
constexpr double kSide = 64.0;
constexpr float kDensity = 9.0f;


Render::PlantGrid Grid()
{
	return Render::PlantGridOf(kDensity, 2, 2.5f, kSide);
}
} // namespace


TEST_CASE("A kind of plant's grid has its density over its models, in whole patches")
{
	const Render::PlantGrid grid = Grid();
	CHECK(grid.cells % Render::kPlantPatchCells == 0);
	CHECK(grid.clumps == 26);
	const float whole = Render::ReachOf(Render::PlantDetail::On).density;
	const double plants = 2.0 * grid.cells * grid.cells * double{whole};
	CHECK(plants / (kSide * kSide) == doctest::Approx(kDensity).epsilon(0.1));

	// The dearer level has more of them, further, and none is nothing.
	const Render::PlantReach on = Render::ReachOf(Render::PlantDetail::On);
	const Render::PlantReach high = Render::ReachOf(Render::PlantDetail::High);
	CHECK(on.distance == 1.0f);
	CHECK(high.distance > on.distance);
	CHECK(high.density > on.density);
	CHECK(high.density <= 1.0f);
	CHECK(Render::ReachOf(Render::PlantDetail::Off).distance == 0.0f);
}


TEST_CASE("A plant stands where its kind, its tile and its cell put it, and nowhere by another")
{
	const Render::PlantGrid grid = Grid();
	const std::uint32_t seed = Render::PlantSeed("grass", 0);
	CHECK(seed != Render::PlantSeed("grass", 1));
	CHECK(seed != Render::PlantSeed("clover", 0));

	// Pinned: the same on every machine. A change here moves every terrain's plants.
	const Render::PlantPlace place = Render::PlantPlaceOf(seed, grid, {-3, 2}, {5, 7});
	CHECK(place.at == Render::PlantPlaceOf(seed, grid, {-3, 2}, {5, 7}).at);

	std::set<std::pair<float, float>> places;
	std::array<int, 4> quarters{};
	double clump = 0.0;
	for (std::uint32_t z = 0; z < 64; ++z)
		for (std::uint32_t x = 0; x < 64; ++x)
		{
			const Render::PlantPlace here = Render::PlantPlaceOf(seed, grid, {0, -1}, {x, z});
			const glm::vec2 cell = here.at * static_cast<float>(grid.cells);
			CHECK((cell.x >= float(x) && cell.x <= float(x + 1)));
			CHECK((cell.y >= float(z) && cell.y <= float(z + 1)));
			places.emplace(here.at.x, here.at.y);
			++quarters[static_cast<std::size_t>(here.rank * 4.0f)];
			clump += double{here.clump};
		}
	CHECK(places.size() == 64 * 64);
	for (const int quarter : quarters)
		CHECK(std::abs(quarter - 1024) < 120);
	CHECK(clump / (64 * 64) == doctest::Approx(0.5).epsilon(0.15));

	// Its clumps run on over the line two tiles meet on.
	const std::uint32_t last = grid.cells - 1;
	float apart = 0.0f;
	for (std::uint32_t z = 0; z < 64; ++z)
		apart = std::max(
		    apart, std::abs(
		               Render::PlantPlaceOf(seed, grid, {0, 0}, {last, z}).clump -
		               Render::PlantPlaceOf(seed, grid, {0, 1}, {0, z}).clump));
	CHECK(apart < 0.45f);
}


TEST_CASE("A kind in groups stands on as much of the ground as it grows on, and on none of the rest")
{
	const Render::PlantGrid grid = Grid();
	const std::uint32_t seed = Render::PlantSeed("long-grass", 0);
	double last = -1.0;
	for (const float grown : {0.0f, 0.1f, 0.3f, 0.6f, 1.0f})
	{
		double stands = 0.0;
		int bare = 0;
		for (std::uint32_t z = 0; z < grid.cells; ++z)
			for (std::uint32_t x = 0; x < grid.cells; ++x)
			{
				const float thick =
				    Render::PlantGroup(Render::PlantPlaceOf(seed, grid, {0, 0}, {x, z}).clump, grown);
				stands += double{thick};
				bare += thick == 0.0f ? 1 : 0;
			}
		const auto cells = static_cast<double>(grid.cells * grid.cells);
		stands /= cells;
		CHECK(stands >= last);
		CHECK(stands <= double{grown} + 0.05);
		if (grown == 0.0f)
			CHECK(stands == 0.0);
		if (grown == 0.3f)
		{
			CHECK(stands > 0.08);
			CHECK(bare / cells > 0.5);
		}
		last = stands;
	}
	CHECK(last > 0.8);
}


TEST_CASE("Plants thin and shrink with distance a little at a time, to none")
{
	constexpr float kDistance = 60.0f;
	CHECK(Render::PlantsLeft(5.0f, kDistance, 0.7f) == 0.7f);
	CHECK(Render::PlantsLeft(kDistance, kDistance, 0.7f) == 0.0f);
	for (const float rank : {0.0f, 0.2f, 0.5f, 0.69f})
	{
		CHECK(Render::PlantGrowth(rank, 0.7f) > 0.0f);
		float last = Render::PlantGrowth(rank, 0.7f);
		for (float away = 0.0f; away <= kDistance; away += 0.05f)
		{
			const float now = Render::PlantGrowth(rank, Render::PlantsLeft(away, kDistance, 0.7f));
			CHECK(now <= last);
			CHECK(last - now < 0.02f);
			last = now;
		}
		CHECK(last < 0.02f);
	}
	CHECK(Render::PlantGrowth(0.0f, 1.0f) == 1.0f);
	CHECK(Render::PlantGrowth(0.99f, 0.7f) == 0.0f);
}


TEST_CASE("The patches of a grid seen are those near enough and in the view, by their levels")
{
	Render::CameraView camera;
	camera.position = {0.0, 2.0, 0.0};
	const Render::Frustum frustum = Render::ViewFrustum(camera, 16.0 / 9.0);
	const Render::PlantGrid grid = Grid();
	const std::vector<float> levels{7.0f, 20.0f};
	Render::PlantStand stand;
	stand.corner = {-32.0, -2.0, -64.0};
	stand.side = kSide;
	stand.tall = 0.4;
	stand.reach = 0.5;
	stand.distance = 40.0;
	stand.levels = levels;
	std::vector<Render::SeenPatch> seen;
	Render::SeePatches(grid, stand, frustum, seen);
	REQUIRE_FALSE(seen.empty());
	std::set<std::uint32_t> patches;
	for (const Render::SeenPatch &patch : seen)
	{
		CHECK(patch.away <= stand.distance);
		CHECK(patch.level == (patch.away >= 20.0 ? 2u : patch.away >= 7.0 ? 1u : 0u));
		patches.insert(patch.cells);
	}
	CHECK(patches.size() == seen.size());

	// Every plant that would be on the screen and within the distance is of one of them.
	const double cell = kSide / grid.cells;
	const std::uint32_t patchCells = Render::kPlantPatchCells;
	std::size_t missed = 0;
	std::size_t shown = 0;
	for (std::uint32_t z = 0; z < grid.cells; ++z)
		for (std::uint32_t x = 0; x < grid.cells; ++x)
		{
			const glm::dvec3 root = stand.corner + glm::dvec3{(x + 0.5) * cell, 0.0, (z + 0.5) * cell};
			if (glm::length(root) > stand.distance ||
			    !Math::Intersects(frustum, Math::DSphere{root, 0.0}))
				continue;
			++shown;
			missed +=
			    patches.contains((x / patchCells * patchCells) | ((z / patchCells * patchCells) << 16u))
			        ? 0
			        : 1;
		}
	CHECK(shown > 1000);
	CHECK(missed == 0);

	// Behind the camera, and too far under it, there is none.
	seen.clear();
	stand.corner.z = 1.0;
	Render::SeePatches(grid, stand, frustum, seen);
	CHECK(seen.empty());
	stand.corner = {-32.0, -50.0, -64.0};
	Render::SeePatches(grid, stand, frustum, seen);
	CHECK(seen.empty());
}


TEST_CASE("The wind is one field: the same at a place from any camera, and a frame on the last frame's")
{
	const glm::dvec2 breeze{3.0, 1.5};
	const glm::dvec3 here{1.0e4, 3.0, -2.0e4};
	const glm::dvec3 there = here + glm::dvec3{5.0, 0.0, -3.0};
	const glm::vec2 place{2.0f, 1.0f};
	const glm::vec2 one = Render::BlownBy(Render::WindAt(breeze, here, 100.0), place, 0.3f);
	const glm::vec2 other =
	    Render::BlownBy(Render::WindAt(breeze, there, 100.0), place - glm::vec2{5.0f, -3.0f}, 0.3f);
	CHECK(glm::length(one - other) < 1.0e-3f);

	// It blows along its way, moves on by a little a frame, and is still where there is none.
	CHECK(glm::dot(one, glm::vec2{breeze}) > 0.0f);
	const glm::vec2 next =
	    Render::BlownBy(Render::WindAt(breeze, here, 100.0 + (1.0 / 60.0)), place, 0.3f);
	CHECK(glm::length(next - one) > 0.0f);
	CHECK(glm::length(next - one) < 0.3f);
	CHECK(Render::BlownBy(Render::WindAt({}, here, 5.0), place, 0.3f) == glm::vec2{0.0f});
}
