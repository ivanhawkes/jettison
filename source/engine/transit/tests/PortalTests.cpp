#include <jettison/transit/Portal.h>

#include "Fixture.h"

#include <jettison/physics/PhysicsWorld.h>
#include <jettison/serialise/Archive.h>
#include <jettison/sim/SimWorld.h>
#include <jettison/sim/Snapshot.h>
#include <jettison/test/Checks.h>
#include <jettison/time/FixedStep.h>
#include <jettison/transit/Passage.h>
#include <jettison/transit/Path.h>

#include <doctest/doctest.h>

#include <glm/geometric.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

// Portals as a game of no star system has them: a door from a building's street onto a ferry that
// moves, and a lift's door from the lobby to the roof of the same building.
using namespace Jettison;
using namespace Jettison::TransitTests;

namespace
{


// Metres past a door's frame that an arrival comes out.
constexpr double kDoorDepth = 0.5;
const glm::dvec3 kRoof{0.0, 40.0, 0.0};
const glm::dvec3 kGangway{10.0, 1.0, 0.0};

struct Fixture
{
	Sim::SimWorld world{kStep, 7};
	Physics::PhysicsWorld &physics;

	// The building's doors face along x, and the gangway, on the ferry, along z.
	Transit::Portals &portals{Transit::Portals::Attach(
	    world, physics,
	    [this](std::uint64_t frame, std::string_view exit, double time) -> Transit::Exit
	    {
		    if (frame == kBuilding && exit == "roof")
			    return {{kRoof, Transit::Facing({1.0, 0.0, 0.0})}, "", kDoorDepth};
		    if (frame == kHarbour && exit == "gangway")
			    return {
			        {physics.FrameOrigin(frame, "ferry", time) + kGangway,
			         Transit::Facing({0.0, 0.0, 1.0})},
			        "ferry",
			        kDoorDepth};

		    // Exits into local frames physics may not have: the deck's, which the building has only
		    // where a test gives it a ferry, the raft's, and the tender's, which is the raft's from 1 s
		    // on.
		    const Sim::Transform place{kGangway, Transit::Facing({0.0, 0.0, 1.0})};
		    if (frame == kBuilding && exit == "deck")
			    return {place, "ferry", kDoorDepth};
		    if (frame == kHarbour && (exit == "raft" || exit == "tender"))
			    return {place, exit == "raft" || time >= 1.0 ? "raft" : "ferry", kDoorDepth};
		    throw std::invalid_argument{"no such exit"};
	    })};


	Fixture() : physics{TransitTests::Setup(world)}
	{
	}


	entt::entity Car(const glm::dvec3 &at, Physics::BodyKind kind)
	{
		return TransitTests::Car(world.Registry(), kBuilding, at, kind);
	}


	std::vector<Transit::PortalLeft> Left()
	{
		return Sim::EventsOf<Transit::PortalLeft>(world.Events().Take());
	}
};
} // namespace


TEST_CASE("Portal: a door from a building's street comes out on a moving ferry, in its frame")
{
	Fixture fixture;
	entt::registry &registry = fixture.world.Registry();
	const entt::entity car = fixture.Car({0.0, 0.0, 0.0}, Physics::BodyKind::Dynamic);
	fixture.world.Step();

	fixture.portals.Enter(fixture.world, car, "street", kHarbour, "gangway", 2.0);
	const Transit::InPortal portal = registry.get<Transit::InPortal>(car);
	CHECK(portal.from == kBuilding);
	CHECK(portal.entrance == "street");
	CHECK(
	    portal.arrivalStep - fixture.world.Clock().Step() ==
	    *Time::StepsFor(2.0, kStep, Time::StepRounding::Up, 1));
	CHECK(registry.get<Sim::InFrame>(car).frame == Sim::kNoFrame);
	CHECK(registry.all_of<Physics::Body>(car));

	// In no frame, it is in no doorway to go through again.
	CHECK_THROWS_AS(
	    fixture.portals.Enter(fixture.world, car, "street", kHarbour, "gangway", 2.0),
	    std::invalid_argument);

	while (registry.all_of<Transit::InPortal>(car))
	{
		CHECK(registry.get<Sim::InFrame>(car).frame == Sim::kNoFrame);
		fixture.world.Step();
	}
	CHECK(fixture.world.Clock().Step() == portal.arrivalStep);
	const std::vector<Transit::PortalLeft> left = fixture.Left();
	REQUIRE(left.size() == 1);
	CHECK(left[0].entity == car);
	CHECK(left[0].frame == kHarbour);
	CHECK(left[0].exit == "gangway");

	// Out past the gangway's frame along z, where the ferry was as the step ended, on board.
	CHECK(registry.get<Sim::InFrame>(car).frame == kHarbour);
	CHECK(registry.get<Physics::LocalFrame>(car).body == "ferry");
	const glm::dvec3 gangway =
	    fixture.physics.FrameOrigin(kHarbour, "ferry", fixture.world.Clock().Now()) + kGangway;
	const double out = kDoorDepth + fixture.physics.ShapeRadius("car") + Transit::kArrivalClearance;
	const glm::dvec3 at = registry.get<Sim::Transform>(car).position;
	CHECK(at.x == doctest::Approx(gangway.x));
	CHECK(at.y == doctest::Approx(gangway.y));
	CHECK(at.z == doctest::Approx(gangway.z + out));
}


TEST_CASE("Portal: two through a lift's door at once come out apart on the roof, forwarded as stepped")
{
	Fixture forwarded;
	Fixture stepped;
	entt::entity first = entt::null;
	entt::entity second = entt::null;
	entt::entity parked = entt::null;
	for (Fixture *fixture : {&forwarded, &stepped})
	{
		first = fixture->Car({0.0, 0.0, 0.0}, Physics::BodyKind::Dynamic);
		second = fixture->Car({0.0, 0.0, 10.0}, Physics::BodyKind::Dynamic);

		// Already where the first would come out.
		const double out =
		    kDoorDepth + fixture->physics.ShapeRadius("car") + Transit::kArrivalClearance;
		parked = fixture->Car(kRoof + glm::dvec3{out, 0.0, 0.0}, Physics::BodyKind::Static);
		fixture->world.Step();
		for (const entt::entity car : {first, second})
			fixture->portals.Enter(fixture->world, car, "lobby", kBuilding, "roof", 3.0);
	}
	const std::uint64_t end = forwarded.world.Registry().get<Transit::InPortal>(first).arrivalStep + 30;
	int calls = 0;
	while (forwarded.world.Clock().Step() < end)
	{
		forwarded.world.FastForward(end);
		++calls;
		while (stepped.world.Clock().Step() < forwarded.world.Clock().Step())
			stepped.world.Step();
		REQUIRE(forwarded.world.Save() == stepped.world.Save());
	}
	MESSAGE("Through the lift's door and half a second on in " << calls << " calls");
	CHECK(calls < 40);

	const entt::registry &registry = stepped.world.Registry();
	const std::vector<Transit::PortalLeft> left = stepped.Left();
	REQUIRE(left.size() == 2);
	CHECK(left[0].entity == first);
	CHECK(left[1].entity == second);
	const double apart = 2.0 * stepped.physics.ShapeRadius("car") + Transit::kArrivalClearance - 1.0e-9;
	const double out = kDoorDepth + stepped.physics.ShapeRadius("car") + Transit::kArrivalClearance;
	std::vector<glm::dvec3> places;
	for (const entt::entity car : {first, second})
	{
		CHECK(registry.get<Sim::InFrame>(car).frame == kBuilding);
		CHECK(registry.get<Physics::LocalFrame>(car).body.empty());
		CHECK(glm::length(registry.get<Physics::Velocity>(car).linear) < 0.5);
		places.push_back(registry.get<Sim::Transform>(car).position);

		// On rings across the way the door faces, so as far along x as the door's out.
		CHECK(places.back().x == doctest::Approx(out).epsilon(0.01));
	}

	// Apart from each other and from the parked car, give or take what physics has done since.
	CHECK(glm::distance(places[0], places[1]) >= apart - 0.1);
	CHECK(glm::distance(places[0], registry.get<Sim::Transform>(parked).position) >= apart - 0.1);
}


TEST_CASE(
    "Portal: portals need the game's exits, and one bound for an exit it does not have is refused")
{
	Sim::SimWorld world{kStep, 7};
	Physics::PhysicsWorld &physics = TransitTests::Setup(world);
	CHECK_THROWS_AS(Transit::Portals::Attach(world, physics, {}), std::invalid_argument);

	// Refused as it enters, before the step whose physics would already have run as it came out.
	Fixture fixture;
	entt::registry &registry = fixture.world.Registry();
	const entt::entity car = fixture.Car({0.0, 0.0, 0.0}, Physics::BodyKind::Dynamic);
	fixture.world.Step();
	const std::string refused = Test::Refusal<std::invalid_argument>(
	    [&] { fixture.portals.Enter(fixture.world, car, "lobby", kBuilding, "cellar", 0.0); });
	CHECK(Test::Contains(refused, "cellar"));
	CHECK(Test::Contains(refused, Sim::Describe(car)));
	CHECK_FALSE(registry.all_of<Transit::InPortal>(car));
	CHECK(registry.get<Sim::InFrame>(car).frame == kBuilding);

	// And as a save on its way to an exit the game no longer has is loaded, the world as it was.
	fixture.portals.Enter(fixture.world, car, "street", kHarbour, "gangway", 2.0);
	const std::vector<std::byte> underway = fixture.world.Save();
	Transit::Portals::Attach(
	    world, physics,
	    [](std::uint64_t /*frame*/, std::string_view /*exit*/, double /*time*/) -> Transit::Exit
	    { throw std::invalid_argument{"no such exit"}; });
	const std::vector<std::byte> before = world.Save();
	CHECK(
	    Test::Contains(
	        Test::Refusal<Serialise::FormatError>([&] { world.Load(underway); }), "gangway"));
	CHECK(world.Save() == before);
}


TEST_CASE("Portal: a save in a portal in a body of a shape the world does not have is refused")
{
	Physics::ShapeDefinition van;
	van.halfExtents = {1.5f, 2.0f, 3.0f};
	Fixture fixture;
	fixture.physics.DefineShape("van", van);
	const entt::entity car = fixture.Car({0.0, 0.0, 0.0}, Physics::BodyKind::Dynamic);
	fixture.world.Registry().get<Physics::Body>(car).shape = "van";
	fixture.world.Step();
	fixture.portals.Enter(fixture.world, car, "street", kHarbour, "gangway", 2.0);
	fixture.world.Step();
	const std::vector<std::byte> underway = fixture.world.Save();

	Fixture vanless;
	const std::vector<std::byte> before = vanless.world.Save();
	const std::string refused =
	    Test::Refusal<Serialise::FormatError>([&] { vanless.world.Load(underway); });
	CHECK(Test::Contains(refused, "'van'"));
	CHECK(Test::Contains(refused, Sim::Describe(car)));
	CHECK(vanless.world.Save() == before);

	Fixture vans;
	vans.physics.DefineShape("van", van);
	vans.world.Load(underway);
	while (vans.world.Registry().all_of<Transit::InPortal>(car))
		vans.world.Step();
	CHECK(vans.world.Registry().get<Sim::InFrame>(car).frame == kHarbour);
}


TEST_CASE("Portal: an exit in a local frame physics does not have takes no body")
{
	Fixture fixture;
	fixture.physics.DefineFrame(kBuilding, std::make_unique<Harbour>());
	entt::registry &registry = fixture.world.Registry();
	const entt::entity car = TransitTests::Car(registry, kHarbour, {}, Physics::BodyKind::Dynamic);
	fixture.world.Step();
	const std::vector<std::byte> ashore = fixture.world.Save();

	// The tender is the ferry's as the car enters and the raft's as it would come out.
	for (const char *exit : {"raft", "tender"})
	{
		CAPTURE(exit);
		const std::string refused = Test::Refusal<std::invalid_argument>(
		    [&] { fixture.portals.Enter(fixture.world, car, "quay", kHarbour, exit, 2.0); });
		CHECK(Test::Contains(refused, "'raft'"));
		CHECK(Test::Contains(refused, Sim::Describe(car)));
		CHECK(fixture.world.Save() == ashore);
	}

	// One with no body has none for physics to make there.
	const entt::entity walker = registry.create();
	registry.emplace<Sim::Transform>(walker);
	registry.emplace<Sim::InFrame>(walker, kHarbour);
	fixture.portals.Enter(fixture.world, walker, "quay", kHarbour, "raft", 2 * kStep);
	fixture.portals.Enter(fixture.world, car, "quay", kBuilding, "deck", 2 * kStep);
	const std::vector<std::byte> underway = fixture.world.Save();

	// Refused as it loads, the world as it was, and not in the step after it comes out.
	Fixture ferryless;
	const std::vector<std::byte> before = ferryless.world.Save();
	const std::string refused =
	    Test::Refusal<Serialise::FormatError>([&] { ferryless.world.Load(underway); });
	CHECK(Test::Contains(refused, "'ferry'"));
	CHECK(Test::Contains(refused, Sim::Describe(car)));
	CHECK(ferryless.world.Save() == before);

	for (int step = 0; step < 4; ++step)
		fixture.world.Step();
	CHECK(registry.get<Sim::InFrame>(walker).frame == kHarbour);
	CHECK(fixture.physics.BodyCount(kBuilding) == 1);
}


TEST_CASE(
    "Portal: a traveller on a passage takes no portal, and one in a portal sets out on no passage")
{
	Fixture fixture;
	Transit::Passages &passages = Transit::Passages::Attach(fixture.world, fixture.physics);
	entt::registry &registry = fixture.world.Registry();
	const entt::entity lift = fixture.Car({0.0, 0.0, 0.0}, Physics::BodyKind::Dynamic);
	const entt::entity door = fixture.Car({0.0, 0.0, 10.0}, Physics::BodyKind::Dynamic);
	fixture.world.Step();
	Transit::Passage shaft;
	shaft.path = {{0.0, 0.0, 0.0}, {0.0, 40.0, 0.0}};

	// The lift first, then the door, and the door first, then the lift, in one batch.
	passages.Begin(fixture.world, lift, shaft, 10.0);
	CHECK_THROWS_AS(
	    fixture.portals.Enter(fixture.world, lift, "lobby", kBuilding, "roof", 2.0),
	    std::invalid_argument);
	CHECK_FALSE(registry.all_of<Transit::InPortal>(lift));
	CHECK(registry.get<Sim::InFrame>(lift).frame == kBuilding);

	fixture.portals.Enter(fixture.world, door, "lobby", kBuilding, "roof", 2.0);
	CHECK_THROWS_AS(passages.Begin(fixture.world, door, shaft, 10.0), std::invalid_argument);
	CHECK_FALSE(registry.all_of<Transit::Passage>(door));
	CHECK(registry.all_of<Physics::Body>(door));
}


TEST_CASE("Portal: the step before an arrival's is the one whose end it is, and never before 0")
{
	CHECK(Transit::StepBefore(10) == 9);
	CHECK(Transit::StepBefore(1) == 0);
	CHECK(Transit::StepBefore(0) == 0);
}


TEST_CASE(
    "Portal: one held out of every frame for as long as the game likes comes out where no exit is")
{
	Fixture fixture;
	entt::registry &registry = fixture.world.Registry();
	const entt::entity car = fixture.Car({0.0, 0.0, 0.0}, Physics::BodyKind::Dynamic);
	fixture.world.Step();

	// Out of its frame with no trip, as a game's own journey takes it: no step brings it out.
	Transit::Depart(registry, car);
	for (int step = 0; step < 600; ++step)
		fixture.world.Step();
	CHECK(fixture.physics.BodyCount() == 0);

	Fixture loaded;
	loaded.world.Load(fixture.world.Save());
	entt::registry &world = loaded.world.Registry();
	CHECK(world.get<Sim::InFrame>(car).frame == Sim::kNoFrame);

	// Where the game puts it, in a frame no exit of which it came through, beside a car parked there.
	const Sim::Transform landing{{50.0, 0.0, 0.0}, Transit::Facing({1.0, 0.0, 0.0})};
	const double out = loaded.physics.ShapeRadius("car") + Transit::kArrivalClearance;
	const entt::entity parked = TransitTests::Car(
	    world, kHarbour, landing.position + glm::dvec3{out, 0.0, 0.0}, Physics::BodyKind::Static);
	loaded.world.Step();
	const std::array<entt::entity, 1> arriving{car};
	const std::array<std::uint64_t, 1> frames{kHarbour};
	std::array<Transit::Exit, 1> exits{Transit::Exit{landing, "", 0.0}};
	Transit::ComeOut(world, loaded.physics, arriving, frames, exits, Transit::kArrivalClearance);

	CHECK(world.get<Sim::InFrame>(car).frame == kHarbour);
	CHECK(world.get<Physics::LocalFrame>(car).body.empty());
	CHECK(glm::length(world.get<Physics::Velocity>(car).linear) == 0.0);
	const double apart = 2.0 * loaded.physics.ShapeRadius("car") + Transit::kArrivalClearance - 1.0e-9;
	CHECK(
	    glm::distance(
	        world.get<Sim::Transform>(car).position, world.get<Sim::Transform>(parked).position) >=
	    apart);
	loaded.world.Step();
	CHECK(loaded.physics.BodyCount(kHarbour) == 2);
}


TEST_CASE("Portal: a traveller on rails is refused, changing nothing")
{
	Fixture fixture;
	entt::registry &registry = fixture.world.Registry();
	const entt::entity car = TransitTests::Car(registry, kHarbour, {}, Physics::BodyKind::Kinematic);
	registry.emplace<Physics::OnRails>(car, "ferry");
	fixture.world.Step();
	const std::vector<std::byte> before = fixture.world.Save();
	CHECK_THROWS_AS(
	    fixture.portals.Enter(fixture.world, car, "gangway", kBuilding, "roof", 1.0),
	    std::invalid_argument);
	CHECK(fixture.world.Save() == before);
}


TEST_CASE("Portal: one entered after physics counts from the step's end, whichever system enters it")
{
	for (const bool before : {true, false})
	{
		CAPTURE(before);
		Sim::SimWorld world{kStep, 7};
		Physics::PhysicsWorld &physics = TransitTests::Setup(world);
		Transit::Portals *pPortals = nullptr;
		const entt::entity car =
		    TransitTests::Car(world.Registry(), kBuilding, {}, Physics::BodyKind::Dynamic);
		const auto gate = [&]
		{
			world.RegisterSystem(
			    {"gate",
			     Ecs::TickPhase::Simulation,
			     Ecs::Access::Of<Physics::Body>().Writing<Transit::InPortal, Sim::InFrame>(),
			     {std::string{Physics::PhysicsWorld::kSystemName}},
			     [&](entt::registry & /*registry*/, double /*fixedStep*/)
			     {
				     if (world.Clock().Step() == 1)
					     pPortals->Enter(world, car, "lobby", kBuilding, "roof", 0.0);
			     }});
		};
		if (before)
			gate();
		pPortals = &Transit::Portals::Attach(
		    world, physics,
		    [](std::uint64_t /*frame*/, std::string_view /*exit*/, double /*time*/) -> Transit::Exit
		    { return {{kRoof, Transit::Facing({1.0, 0.0, 0.0})}, "", kDoorDepth}; });
		if (!before)
			gate();

		world.Step();
		world.Step();
		REQUIRE(world.Registry().all_of<Transit::InPortal>(car));
		CHECK(world.Registry().get<Transit::InPortal>(car).arrivalStep == 3);
		world.Step();
		CHECK_FALSE(world.Registry().all_of<Transit::InPortal>(car));

		// Physics has seen it gone, and makes its body where it came out in the step after.
		CHECK(physics.BodyCount(kBuilding) == 0);
	}
}
