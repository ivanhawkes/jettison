#include <jettison/transit/Link.h>

#include "Fixture.h"

#include <jettison/physics/PhysicsWorld.h>
#include <jettison/sim/SimWorld.h>
#include <jettison/sim/Snapshot.h>
#include <jettison/transit/Passage.h>
#include <jettison/transit/Path.h>
#include <jettison/transit/Portal.h>

#include <doctest/doctest.h>

#include <cstdint>
#include <limits>
#include <optional>
#include <stdexcept>
#include <string_view>

// Links as a game of no star system has them: a ferry route from a building's street door to a
// harbour's slipway, opened while the world runs, then a causeway from the harbour's pier to an
// island, and the cars that cross them through portals.
using namespace Jettison;
using namespace Jettison::TransitTests;

namespace
{
const std::uint64_t kIsland = Sim::FrameId("Island");
const Transit::Place kStreet{kBuilding, "street"};
const Transit::Place kSlipway{kHarbour, "slipway"};
const Transit::Place kPier{kHarbour, "pier"};
const Transit::Place kJetty{kIsland, "jetty"};
const glm::dvec3 kSlipwayAt{0.0, 0.0, 40.0};

struct Fixture
{
	Sim::SimWorld world{kStep, 7};
	Physics::PhysicsWorld &physics;

	// The exits are places that do not move; which one a trip comes out of is the links'.
	Transit::Portals &portals{Transit::Portals::Attach(
	    world, physics,
	    [](std::uint64_t frame, std::string_view exit, double /*time*/) -> Transit::Exit
	    {
		    if (frame == kHarbour && exit == "slipway")
			    return {{kSlipwayAt, Transit::Facing({1.0, 0.0, 0.0})}, "", 0.0};
		    if (frame == kIsland && exit == "jetty")
			    return {{{0.0, 0.0, 0.0}, Transit::Facing({1.0, 0.0, 0.0})}, "", 0.0};
		    throw std::invalid_argument{"no such exit"};
	    })};


	Fixture() : physics{TransitTests::Setup(world)}
	{
		world.RegisterComponent<Transit::Link>();
	}
};


// Crossing the harbour, from any place to another, takes 5 s.
double AcrossTheHarbour(std::uint64_t /*frame*/, std::string_view /*from*/, std::string_view /*to*/)
{
	return 5.0;
}
} // namespace


TEST_CASE("Link: joined while the world runs, saved with it, and routed over the same after a load")
{
	Fixture fixture;
	entt::registry &registry = fixture.world.Registry();
	const Transit::Place building{kBuilding, ""};
	const Transit::Place island{kIsland, ""};
	CHECK_FALSE(Transit::FindRoute(registry, building, island));
	fixture.world.Step();

	const entt::entity ferry = Transit::Join(registry, {kStreet, kSlipway, 30.0});
	fixture.world.Step();
	CHECK_FALSE(Transit::FindRoute(registry, building, island));
	const entt::entity causeway = Transit::Join(registry, {kPier, kJetty, 60.0});
	fixture.world.Step();

	const std::optional<Transit::Route> route =
	    Transit::FindRoute(registry, building, island, AcrossTheHarbour);
	REQUIRE(route);
	CHECK(route->seconds == 95.0);
	REQUIRE(route->hops.size() == 2);
	CHECK(route->hops[0] == Transit::Hop{ferry, kStreet, kSlipway});
	CHECK(route->hops[1] == Transit::Hop{causeway, kPier, kJetty});

	// Back, each link entered at its other end; with no crossing cost, the harbour is crossed free.
	const std::optional<Transit::Route> back = Transit::FindRoute(registry, island, building);
	REQUIRE(back);
	CHECK(back->seconds == 90.0);
	REQUIRE(back->hops.size() == 2);
	CHECK(back->hops[0] == Transit::Hop{causeway, kJetty, kPier});
	CHECK(back->hops[1] == Transit::Hop{ferry, kSlipway, kStreet});

	Fixture loaded;
	loaded.world.Load(fixture.world.Save());
	CHECK(loaded.world.StateHash() == fixture.world.StateHash());
	CHECK(Transit::FindRoute(loaded.world.Registry(), building, island, AcrossTheHarbour) == route);

	// A link goes with its entity.
	loaded.world.Registry().destroy(causeway);
	CHECK_FALSE(Transit::FindRoute(loaded.world.Registry(), building, island));
	CHECK(Transit::FindRoute(loaded.world.Registry(), building, {kHarbour, ""}));
}


TEST_CASE(
    "Link: a car crosses one through a portal, and one joined meanwhile leaves its trip as it was")
{
	Fixture fixture;
	entt::registry &registry = fixture.world.Registry();
	const entt::entity car = TransitTests::Car(registry, kBuilding, {}, Physics::BodyKind::Dynamic);
	const entt::entity ferry = Transit::Join(registry, {kStreet, kSlipway, 2.0});
	fixture.world.Step();

	const std::optional<Transit::Hop> hop = Transit::Through(registry, kStreet);
	REQUIRE(hop);
	CHECK(*hop == Transit::Hop{ferry, kStreet, kSlipway});
	fixture.portals.Enter(
	    fixture.world, car, hop->from.name, hop->to.frame, hop->to.name,
	    registry.get<Transit::Link>(hop->link).seconds);
	const std::uint64_t arrival = registry.get<Transit::InPortal>(car).arrivalStep;
	fixture.world.Step();
	Transit::Join(registry, {kPier, kJetty, 60.0});

	Fixture loaded;
	loaded.world.Load(fixture.world.Save());
	for (Fixture *each : {&fixture, &loaded})
		while (each->world.Clock().Step() < arrival)
			each->world.Step();
	CHECK(loaded.world.Save() == fixture.world.Save());
	CHECK(registry.get<Sim::InFrame>(car).frame == kHarbour);
	const double out = fixture.physics.ShapeRadius("car") + Transit::kArrivalClearance;
	CHECK(registry.get<Sim::Transform>(car).position.x == doctest::Approx(kSlipwayAt.x + out));
}


TEST_CASE("Link: Join refuses what is not a link, and an end another link has, changing nothing")
{
	Fixture fixture;
	entt::registry &registry = fixture.world.Registry();
	const double nan = std::numeric_limits<double>::quiet_NaN();
	for (const Transit::Link &link :
	     {Transit::Link{{Sim::kNoFrame, "street"}, kSlipway, 1.0},
	      Transit::Link{kStreet, {kHarbour, ""}, 1.0}, Transit::Link{kStreet, kStreet, 1.0},
	      Transit::Link{kStreet, kSlipway, -1.0}, Transit::Link{kStreet, kSlipway, nan}})
		CHECK_THROWS_AS(Transit::Join(registry, link), std::invalid_argument);
	CHECK(registry.view<Transit::Link>().empty());

	CHECK_FALSE(Transit::Through(registry, kStreet));
	Transit::Join(registry, {kStreet, kSlipway, 1.0});
	CHECK_THROWS_AS(Transit::Join(registry, {kJetty, kSlipway, 1.0}), std::invalid_argument);
	CHECK(registry.view<Transit::Link>().size() == 1);
	CHECK_FALSE(Transit::Through(registry, kJetty));

	CHECK_THROWS_AS(Transit::FindRoute(registry, {Sim::kNoFrame, ""}, kStreet), std::invalid_argument);
	const auto backward = [](std::uint64_t, std::string_view, std::string_view) { return -1.0; };
	CHECK_THROWS_AS(Transit::FindRoute(registry, kStreet, kPier, backward), std::invalid_argument);
}


TEST_CASE(
    "Link: of routes as quick, the first link joined's; one in a frame when not slower than crossing")
{
	Fixture fixture;
	entt::registry &registry = fixture.world.Registry();
	const Transit::Place door{kBuilding, "door"};
	const entt::entity first = Transit::Join(registry, {kStreet, kSlipway, 30.0});
	Transit::Join(registry, {door, kPier, 30.0});
	const std::optional<Transit::Route> route =
	    Transit::FindRoute(registry, {kBuilding, ""}, {kHarbour, ""});
	REQUIRE(route);
	REQUIRE(route->hops.size() == 1);
	CHECK(route->hops[0].link == first);

	// From the boathouse to the quay, 5 s by a link, against crossing the harbour.
	const Transit::Place quay{kHarbour, "quay"};
	const entt::entity along = Transit::Join(registry, {{kHarbour, "boathouse"}, quay, 5.0});
	const std::optional<Transit::Route> linked =
	    Transit::FindRoute(registry, {kHarbour, "boathouse"}, quay, AcrossTheHarbour);
	REQUIRE(linked);
	REQUIRE(linked->hops.size() == 1);
	CHECK(linked->hops[0].link == along);
	CHECK(linked->seconds == 5.0);
	const auto quick = [](std::uint64_t, std::string_view, std::string_view) { return 1.0; };
	const std::optional<Transit::Route> crossed =
	    Transit::FindRoute(registry, {kHarbour, "boathouse"}, quay, quick);
	REQUIRE(crossed);
	CHECK(crossed->hops.empty());
	CHECK(crossed->seconds == 1.0);
}
