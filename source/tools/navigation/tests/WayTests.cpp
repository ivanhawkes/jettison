#include "Rooms.h"

#include <jettison/ai/Navigation.h>
#include <jettison/ai/Types.h>
#include <jettison/core/Hash.h>
#include <jettison/math/Random.h>
#include <jettison/serialise/Archive.h>

#include <doctest/doctest.h>

#include <glm/geometric.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>
#include <memory>
#include <optional>
#include <span>
#include <stdexcept>
#include <utility>
#include <vector>

// The meshes (docs/ai.md, "Navigation meshes"): the nearest place, the way there, what shuts a part of
// one, links, and what is refused.
using namespace Jettison;
using namespace Jettison::NavigationTests;
using Ai::Blocker;
using Ai::NavigationCuts;
using Ai::NavigationMesh;
using Ai::NavigationPlace;
using Ai::Way;

namespace
{
// Checks that a straight walk along the way never leaves the mesh, by more than a hair of a cell.
void CheckOn(
    const NavigationMesh &mesh, const NavigationCuts &cuts, const glm::dvec3 &from, const Way &way)
{
	glm::dvec3 at = from;
	for (const glm::dvec3 &corner : way.corners)
	{
		const int steps = static_cast<int>(glm::distance(at, corner) / 0.05) + 1;
		for (int step = 0; step <= steps; ++step)
		{
			glm::dvec3 on = glm::mix(at, corner, static_cast<double>(step) / steps);
			const std::optional<NavigationPlace> place = mesh.Nearest(on, 3.0, cuts);
			REQUIRE(place);
			on.y = place->point.y;
			REQUIRE(glm::distance(place->point, on) < 0.02);
		}
		at = corner;
	}
}


Blocker Door(float middle)
{
	return *Ai::BoxBlocker({-0.5f, 0.0f, -0.05f}, {0.5f, 2.0f, 0.05f}, {{middle, 0.0, 0.0}});
}


Way WayOf(
    const NavigationMesh &mesh, const glm::dvec3 &from, const glm::dvec3 &to,
    const NavigationCuts &cuts = {})
{
	const std::optional<NavigationPlace> start = mesh.Nearest(from, 1.0, cuts);
	const std::optional<NavigationPlace> end = mesh.Nearest(to, 1.0, cuts);
	REQUIRE(start);
	REQUIRE(end);
	const Way way = mesh.FindWay(*start, *end, cuts);
	CheckOn(mesh, cuts, start->point, way);
	return way;
}
} // namespace


TEST_CASE("Navigation: a way goes through the nearest door and round the furniture")
{
	const auto pMesh = MeshOf(CorridorAndLounge());
	MESSAGE("the corridor and the lounge are ", pMesh->PolygonCount(), " polygons");
	CHECK(pMesh->PolygonCount() < 120);

	// Straight where nothing is between them.
	const Way along = WayOf(*pMesh, {1.0, 0.0, -1.2}, {19.0, 0.0, -1.2});
	CHECK(along.whole);
	REQUIRE(along.corners.size() == 1);
	CHECK(glm::distance(along.corners.front(), glm::dvec3{19.0, 0.0, -1.2}) < 0.15);
	CHECK(along.cost == doctest::Approx(18.0).epsilon(0.01));

	const auto throughDoor = [](const Way &way, double door)
	{
		return std::ranges::any_of(
		    way.corners, [&](const glm::dvec3 &corner)
		    { return std::abs(corner.x - door) < 0.5 && std::abs(corner.z) < 0.5; });
	};
	const Way near = WayOf(*pMesh, {1.0, 0.0, -1.2}, {3.5, 0.0, 10.0});
	CHECK(near.whole);
	CHECK(throughDoor(near, kNearDoor));
	const Way far = WayOf(*pMesh, {19.0, 0.0, -1.2}, {16.5, 0.0, 10.0});
	CHECK(far.whole);
	CHECK(throughDoor(far, kFarDoor));

	// Any two places: never much longer than the shortest there is, which no way can be under.
	Math::Random random{7};
	double worst = 0.0;
	for (int trial = 0; trial < 200; ++trial)
	{
		const glm::dvec3 from{random.Range(0.5f, 19.5f), 0.0, random.Range(-2.0f, 11.5f)};
		const glm::dvec3 to{random.Range(0.5f, 19.5f), 0.0, random.Range(-2.0f, 11.5f)};
		const Way there = WayOf(*pMesh, from, to);
		const Way back = WayOf(*pMesh, to, from);
		CHECK(there.whole);
		CHECK(back.whole);
		worst = std::max(worst, std::max(there.cost, back.cost) / std::min(there.cost, back.cost));
	}
	MESSAGE("a way there and back differ by ", worst, " at most");
	CHECK(worst < 1.6);
}


TEST_CASE("Navigation: what stands on a mesh shuts it, for ways alone")
{
	const auto pMesh = MeshOf(CorridorAndLounge());
	const glm::dvec3 from{1.0, 0.0, -1.2};
	const glm::dvec3 to{3.5, 0.0, 10.0};
	const Way open = WayOf(*pMesh, from, to);

	const std::vector<Blocker> near{Door(kNearDoor)};
	const NavigationCuts nearShut{*pMesh, near};
	const Way round = WayOf(*pMesh, from, to, nearShut);
	CHECK(round.whole);
	CHECK(round.cost > open.cost + 10.0);

	// Both: as near as it can get, which is this side of the wall.
	const std::vector<Blocker> both{Door(kNearDoor), Door(kFarDoor)};
	const NavigationCuts shut{*pMesh, both};
	const Way none = WayOf(*pMesh, from, to, shut);
	CHECK_FALSE(none.whole);
	REQUIRE_FALSE(none.corners.empty());
	CHECK(none.corners.back().z < 0.0);

	// The mesh itself is as it was.
	CHECK(WayOf(*pMesh, from, to).corners == open.corners);

	// A crate put down in the open is walked round, by its walls and the walker's breadth.
	const std::vector<Blocker> crate{
	    *Ai::BoxBlocker({-0.5f, 0.0f, -0.5f}, {0.5f, 1.0f, 0.5f}, {{10.0, 0.0, -1.2}})};
	const NavigationCuts crated{*pMesh, crate};
	const Way past = WayOf(*pMesh, {1.0, 0.0, -1.2}, {19.0, 0.0, -1.2}, crated);
	CHECK(past.whole);
	CHECK(past.corners.size() == 3);
	CHECK(past.cost > 18.02);
	CHECK(past.cost < 18.4);

	// One a floor above shuts nothing.
	const std::vector<Blocker> above{
	    *Ai::BoxBlocker({-0.5f, 0.0f, -0.5f}, {0.5f, 1.0f, 0.5f}, {{10.0, 3.0, -1.2}})};
	CHECK(NavigationCuts{*pMesh, above}.Empty());
	CHECK_FALSE(
	    Ai::BoxBlocker(
	        {-0.5f, 0.0f, -0.5f}, {0.5f, 1.0f, 0.5f},
	        {{std::numeric_limits<double>::quiet_NaN(), 0.0, 0.0}}));
}


TEST_CASE("Navigation: no way goes through ground that is shut whole")
{
	// Three squares of 10 m in a row along X, joined by their sides.
	constexpr std::uint16_t kSide = 100;
	constexpr std::uint16_t kGround = 1000;
	Ai::NavigationPiece piece;
	piece.tileCells = kSide;
	for (std::int32_t square = 0; square < 3; ++square)
	{
		Ai::NavigationTile &tile = piece.tiles.emplace_back();
		tile.column = square;
		tile.vertices = {0, 0, 0, kSide, 0, 0, kSide, 0, kSide, 0, 0, kSide};
		tile.sides = {4};
		tile.surfaces = {0};
		tile.corners = {0, 1, 2, 3};
		tile.triangleCounts = {2};
		tile.triangles = {0, 1, 2, 0, 2, 3};
		tile.points = {0, 0, 0, kGround, 0, 0, kGround, 0, kGround, 0, 0, kGround};
	}
	const NavigationMesh mesh{"three", {}, std::span{&piece, 1}};
	const glm::dvec3 from{5.0, 0.0, 5.0};
	const glm::dvec3 to{25.0, 0.0, 5.0};
	CHECK(WayOf(mesh, from, to).whole);

	// Widened by the walker's radius, over the middle one alone.
	const std::vector<Blocker> middle{*Ai::BoxBlocker({10.2f, 0.0f, 0.0f}, {19.8f, 2.0f, 10.0f}, {})};
	const NavigationCuts cuts{mesh, middle};
	CHECK_FALSE(cuts.Empty());
	const Way way = WayOf(mesh, from, to, cuts);
	CHECK_FALSE(way.whole);
	REQUIRE_FALSE(way.corners.empty());
	CHECK(way.corners.back().x < 10.1);
}


TEST_CASE("Navigation: a place that is none is refused")
{
	const auto pMesh = MeshOf(TwoRooms(1.0f));
	const double nan = std::numeric_limits<double>::quiet_NaN();
	const double infinity = std::numeric_limits<double>::infinity();
	for (const glm::dvec3 &at :
	     {glm::dvec3{nan, 0.0, 0.0}, glm::dvec3{0.0, nan, 0.0}, glm::dvec3{0.0, 0.0, infinity},
	      glm::dvec3{-infinity, 0.0, 0.0}, glm::dvec3{1.0e300, 0.0, -1.0e300}, glm::dvec3{1.0e12},
	      glm::dvec3{0.0, 50.0, 0.0}, glm::dvec3{20.0, 0.0, 0.0}})
	{
		CAPTURE(at.x);
		CHECK_FALSE(pMesh->Nearest(at, 2.0));
	}
	CHECK_FALSE(pMesh->Nearest({0.0, 0.0, 2.0}, nan));
	CHECK_FALSE(pMesh->Nearest({0.0, 0.0, 2.0}, -1.0));
	CHECK_FALSE(pMesh->Nearest({0.0, 0.0, 2.0}, infinity));
	CHECK(pMesh->Nearest({0.0, 0.0, 2.0}, 1.0e12));

	const NavigationPlace good = *pMesh->Nearest({0.0, 0.0, 2.0}, 1.0);
	NavigationPlace bad = good;
	bad.point.x = nan;
	CHECK_THROWS_AS(pMesh->FindWay(good, bad), std::invalid_argument);
	CHECK_THROWS_AS(pMesh->FindWay(bad, good), std::invalid_argument);
	bad = good;
	bad.polygon = 100000;
	CHECK_THROWS_AS(pMesh->FindWay(good, bad), std::invalid_argument);

	const Way here = pMesh->FindWay(good, good);
	CHECK(here.whole);
	CHECK(here.cost == 0.0);
	REQUIRE(here.corners.size() == 1);
	CHECK(here.corners.front() == good.point);
}


TEST_CASE("Navigation: links are taken where they are worth it, and one way if they say so")
{
	// Two floors 4 m apart, with nothing between them to walk.
	Place place{
	    Solid({0.0f, -0.25f, 0.0f}, {5.0f, 0.25f, 5.0f}),
	    Solid({0.0f, 3.75f, 12.0f}, {5.0f, 0.25f, 5.0f})};
	const Ai::NavigationLink ladder{{0.0, 0.0, 4.5}, {0.0, 4.0, 7.5}, "ladder", 6.0f, false};
	const auto pMesh = MeshOf(place, {}, {ladder});
	const std::optional<NavigationPlace> below = pMesh->Nearest({0.0, 0.0, 0.0}, 1.0);
	const std::optional<NavigationPlace> above = pMesh->Nearest({0.0, 4.0, 10.0}, 1.0);
	REQUIRE(below);
	REQUIRE(above);
	const Way up = pMesh->FindWay(*below, *above);
	CHECK(up.whole);
	REQUIRE(up.link);
	CHECK(up.link->link == 0);
	CHECK_FALSE(up.link->back);
	CHECK(glm::distance(up.corners.at(up.link->corner), ladder.from) < 0.2);
	CHECK(up.cost == doctest::Approx(4.5 + 6.0 + 2.5).epsilon(0.05));
	const Way down = pMesh->FindWay(*above, *below);
	CHECK_FALSE(down.whole);
	CHECK_FALSE(down.link);

	Ai::NavigationLink both = ladder;
	both.both = true;
	const auto pBoth = MeshOf(place, {}, {both});
	const Way back =
	    pBoth->FindWay(*pBoth->Nearest({0.0, 4.0, 10.0}, 1.0), *pBoth->Nearest({0.0, 0.0, 0.0}, 1.0));
	CHECK(back.whole);
	REQUIRE(back.link);
	CHECK(back.link->back);

	// One that ends nowhere is left out.
	Ai::NavigationLink lost = ladder;
	lost.to = {0.0, 40.0, 0.0};
	const auto pLost = MeshOf(place, {}, {lost});
	CHECK_FALSE(
	    pLost->FindWay(*pLost->Nearest({0.0, 0.0, 0.0}, 1.0), *pLost->Nearest({0.0, 4.0, 10.0}, 1.0))
	        .whole);
}


TEST_CASE("Navigation: a way to ground that is not here leaves by the edge that makes it shortest")
{
	// Four parts of 32 m, and the first of them not here.
	constexpr double kSide = 32.0;
	std::vector<Bake::GroundTriangle> ground;
	Bake::AddSolid("land", Solid({32.0f, -0.25f, 32.0f}, {32.0f, 0.25f, 32.0f}), {}, {}, ground);
	Ai::NavigationParts parts;
	for (const auto &[row, column] : {std::pair{0, 1}, std::pair{1, 0}, std::pair{1, 1}})
		parts.push_back(
		    std::make_shared<const Ai::NavigationPart>(
		        "land", Ai::WalkerDefinition{},
		        Bake::BakePiece("land", {}, ground, {row, column, 1, 1, kSide}, Serially)));
	const std::vector<NavigationMesh::Beyond> beyond{{glm::dvec2{0.0}, glm::dvec2{kSide}}};
	const NavigationMesh mesh{"land", {}, parts, {}, beyond};

	// The edge nearest the goal is 2 m from it, and 30 m round the corner from a step off the other.
	const glm::dvec3 goal{6.0, 0.0, 30.0};
	const auto from = mesh.Nearest({34.0, 0.0, 20.0}, 0.5);
	REQUIRE(from);
	CHECK_FALSE(mesh.Nearest(goal, 0.5));
	const Way way = mesh.FindWay(*from, {NavigationMesh::kNoPolygon, goal});
	CHECK_FALSE(way.whole);
	REQUIRE_FALSE(way.corners.empty());
	CHECK(std::abs(way.corners.back().x - kSide) < 0.01);
	CHECK(std::abs(way.corners.back().z - 20.7) < 0.5);
	CHECK(way.cost < 2.2);

	// With no ground past any edge, as near as it gets.
	const NavigationMesh alone{"land", {}, parts};
	const Way near = alone.FindWay(*from, {NavigationMesh::kNoPolygon, goal});
	CHECK_FALSE(near.whole);
	CHECK(glm::distance(near.corners.back(), {6.0, 0.0, 32.0}) < 0.5);
}


TEST_CASE("Navigation: a dear surface is walked round, and only one that costs is kept apart")
{
	// A path of planks in mud, bent: 8 m out and 8 m along, against 11.3 m through the mud.
	const auto named = [](Physics::ShapeDefinition solid, const char *pSurface)
	{
		solid.surface = pSurface;
		return solid;
	};
	const Place place{
	    named(Solid({4.0f, -0.25f, 4.0f}, {5.0f, 0.25f, 5.0f}), "mud"),
	    named(Solid({4.0f, -0.2f, 0.0f}, {5.0f, 0.25f, 0.8f}), "planks"),
	    named(Solid({8.0f, -0.2f, 4.0f}, {0.8f, 0.25f, 5.0f}), "planks")};
	Ai::WalkerDefinition walker;
	walker.costs = {{"mud", 3.0f}};
	const glm::dvec3 from{0.0, 0.05, 0.0};
	const glm::dvec3 to{8.0, 0.05, 8.0};
	const auto pDear = MeshOf(place, walker);
	const Way round = WayOf(*pDear, from, to);
	CHECK(round.whole);
	CHECK(round.corners.size() >= 2);
	CHECK(round.cost < 17.0);
	const Way straight = WayOf(*MeshOf(place), from, to);
	CHECK(straight.cost < 11.8);
}


TEST_CASE("Navigation: a file that is damaged is refused or read, never worse")
{
	const Ai::NavigationPiece piece = PieceOf(TwoRooms(1.0f));
	const std::vector<std::byte> bytes = Ai::WriteNavigationPiece(piece, "rooms");
	const Ai::NavigationPiece read = Ai::ReadNavigationPiece(bytes, "rooms");
	CHECK(Ai::WriteNavigationPiece(read, "rooms") == bytes);
	const auto use = [](std::span<const std::byte> file)
	{
		try
		{
			const Ai::NavigationPiece changed = Ai::ReadNavigationPiece(file, "rooms");
			const NavigationMesh mesh{"rooms", {}, std::span{&changed, 1}};
			const auto from = mesh.Nearest({0.0, 0.0, -2.0}, 5.0);
			const auto to = mesh.Nearest({0.0, 0.0, 2.0}, 5.0);
			if (from && to)
				(void)mesh.FindWay(*from, *to);
		}
		catch (const Serialise::FormatError &)
		{
		}
		catch (const std::invalid_argument &)
		{
		}
	};
	for (std::size_t length = 0; length < bytes.size(); length += 7)
		use(std::span{bytes}.first(length));
	Math::Random random{3};
	for (int trial = 0; trial < 4000; ++trial)
	{
		std::vector<std::byte> changed = bytes;
		for (int change = 0; change < 3; ++change)
			changed[static_cast<std::size_t>(
			    random.Range(0, static_cast<std::int32_t>(bytes.size()) - 1))] =
			    static_cast<std::byte>(random.Range(0, 255));
		use(changed);
	}
}
