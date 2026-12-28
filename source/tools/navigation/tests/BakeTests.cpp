#include "Rooms.h"

#include <jettison/core/Hash.h>
#include <jettison/jobs/WorkerPool.h>

#include <doctest/doctest.h>

#include <cmath>
#include <cstdint>
#include <optional>
#include <span>
#include <stdexcept>
#include <vector>

// The bake (docs/ai.md, "Navigation meshes"): what is walked on and what is not, tiles that meet, and
// the same bytes every time.
using namespace Jettison;
using namespace Jettison::NavigationTests;

namespace
{
bool Walked(const Ai::NavigationMesh &mesh, const glm::dvec3 &at)
{
	return mesh.Nearest(at, 0.1).has_value();
}
} // namespace


TEST_CASE("Navigation bake: the same bytes in every build and on any number of threads")
{
	Place place = CorridorAndLounge();

	// Ground that rises and falls over several tiles as well, in no whole numbers.
	Physics::ShapeDefinition hills;
	hills.kind = Physics::ShapeKind::Mesh;
	constexpr int kSide = 40;
	for (int row = 0; row <= kSide; ++row)
		for (int column = 0; column <= kSide; ++column)
			hills.vertices.push_back(
			    {30.0f + (static_cast<float>(column) * 1.7f),
			     static_cast<float>(((row * row) + (3 * column * row)) % 11) * 0.13f,
			     static_cast<float>(row) * 1.9f});
	for (std::uint32_t row = 0; row < kSide; ++row)
		for (std::uint32_t column = 0; column < kSide; ++column)
		{
			const std::uint32_t corner = (row * (kSide + 1)) + column;
			for (const std::uint32_t index :
			     {corner, corner + kSide + 1, corner + 1, corner + 1, corner + kSide + 1,
			      corner + kSide + 2})
				hills.indices.push_back(index);
		}
	place.push_back(hills);
	Jobs::WorkerPool pool{7};
	const auto threaded = [&](std::size_t count, const std::function<void(std::size_t)> &body)
	{
		pool.ParallelFor(
		    count, 1,
		    [&](std::size_t begin, std::size_t end)
		    {
			    for (std::size_t index = begin; index < end; ++index)
				    body(index);
		    });
	};
	const Ai::NavigationPiece piece = PieceOf(place);
	CHECK(piece.tiles.size() > 4);
	const std::vector<std::byte> bytes = Ai::WriteNavigationPiece(piece, "place");
	CHECK(Ai::WriteNavigationPiece(PieceOf(place, {}, threaded), "place") == bytes);

	// Pinned over Debug and Release.
	CHECK(Core::Fnv1a64(bytes) == 0x7c12b982e5ca5055ULL);
}


TEST_CASE("Navigation bake: a step and a slope a walker can, and no more, and room for its head")
{
	const Place place{
	    Solid({0.0f, -0.25f, 0.0f}, {10.0f, 0.25f, 10.0f}),

	    // A step of 35 cm, and one of 60.
	    Solid({-6.0f, 0.175f, -6.0f}, {2.0f, 0.175f, 2.0f}),
	    Solid({6.0f, 0.3f, -6.0f}, {2.0f, 0.3f, 2.0f}),

	    // A roof 1.9 m up, and one 1.5 m.
	    Solid({-6.0f, 2.0f, 6.0f}, {2.0f, 0.1f, 2.0f}), Solid({6.0f, 1.6f, 6.0f}, {2.0f, 0.1f, 2.0f})};
	const auto pMesh = MeshOf(place);
	const auto from = pMesh->Nearest({0.0, 0.0, 0.0}, 0.1);
	REQUIRE(from);
	const auto reached = [&](const glm::dvec3 &at)
	{
		const auto to = pMesh->Nearest(at, 0.1);
		return to && pMesh->FindWay(*from, *to).whole;
	};
	CHECK(reached({-6.0, 0.35, -6.0}));
	CHECK_FALSE(reached({6.0, 0.6, -6.0}));
	CHECK(reached({-6.0, 0.0, 6.0}));
	CHECK_FALSE(Walked(*pMesh, {6.0, 0.0, 6.0}));

	// Inside a solid is nowhere, though its floor is walked on elsewhere and there is room to stand.
	for (const float turned : {0.0f, 30.0f})
	{
		const auto pBlock = MeshOf(
		    {Solid({0.0f, -0.25f, 0.0f}, {8.0f, 0.25f, 8.0f}),
		     Solid({0.0f, 2.0f, 0.0f}, {2.0f, 2.0f, 3.0f}, turned)});
		CHECK_FALSE(pBlock->Nearest({0.0, 0.0, 0.0}, 1.5));
		CHECK(Walked(*pBlock, {0.0, 0.0, 6.0}));
	}

	// No nearer an edge than its radius, by a cell.
	CHECK(Walked(*pMesh, {0.0, 0.0, 9.7}));
	CHECK_FALSE(Walked(*pMesh, {0.0, 0.0, 9.95}));

	for (const auto &[degrees, walked] : {std::pair{40.0f, true}, std::pair{60.0f, false}})
	{
		CAPTURE(degrees);
		Physics::ShapeDefinition ramp = Solid({}, {4.0f, 0.1f, 4.0f});
		ramp.turn = glm::angleAxis(glm::radians(degrees), glm::vec3{1.0f, 0.0f, 0.0f});
		const auto pRamp = MeshOf({ramp});
		CHECK(pRamp->Nearest({0.0, 0.1, 0.0}, 1.0).has_value() == walked);
	}
}


TEST_CASE("Navigation bake: tiles meet, and the height is the ground's")
{
	// A slope of one in five over three tiles each way, its origin in the middle of one's edge.
	Physics::ShapeDefinition ground;
	ground.kind = Physics::ShapeKind::Mesh;
	ground.vertices = {
	    {-40.0f, -8.0f, -40.0f}, {40.0f, 8.0f, -40.0f}, {-40.0f, -8.0f, 40.0f}, {40.0f, 8.0f, 40.0f}};
	ground.indices = {0, 2, 1, 1, 2, 3};
	const Ai::NavigationPiece piece = PieceOf({ground});
	CHECK(piece.tiles.size() == 16);
	const auto pMesh = MeshOf({ground});
	const auto from = pMesh->Nearest({-39.0, -7.8, -39.0}, 0.5);
	const auto to = pMesh->Nearest({39.0, 7.8, 37.0}, 0.5);
	REQUIRE(from);
	REQUIRE(to);
	const Ai::Way way = pMesh->FindWay(*from, *to);
	CHECK(way.whole);
	CHECK(way.corners.size() == 1);
	for (int at = -390; at <= 390; at += 7)
	{
		const double x = at / 10.0;
		const auto place = pMesh->Nearest({x, x / 5.0, x / 2.0}, 0.5);
		REQUIRE(place);
		REQUIRE(std::abs(place->point.y - (x / 5.0)) < 0.15);
	}
}


TEST_CASE("Navigation bake: what cannot be baked says so")
{
	Ai::WalkerDefinition walker;
	walker.radius = 0.0f;
	CHECK_THROWS_AS((void)PieceOf(TwoRooms(1.0f), walker), std::invalid_argument);
	const Place tall{
	    Solid({0.0f, 0.0f, 0.0f}, {1.0f, 0.1f, 1.0f}), Solid({1.0f, 900.0f, 0.0f}, {1.0f, 0.1f, 1.0f})};
	CHECK_THROWS_WITH_AS(
	    (void)PieceOf(tall), doctest::Contains("from its lowest to its highest"), std::runtime_error);
	CHECK(PieceOf({}).tiles.empty());
}
