#include <jettison/transit/Passage.h>

#include "Fixture.h"

#include <jettison/physics/PhysicsWorld.h>
#include <jettison/serialise/Archive.h>
#include <jettison/sim/SimWorld.h>
#include <jettison/sim/Snapshot.h>
#include <jettison/test/Checks.h>
#include <jettison/time/FixedStep.h>
#include <jettison/transit/Path.h>
#include <jettison/transit/Profile.h>

#include <doctest/doctest.h>

#include <glm/geometric.hpp>
#include <glm/gtc/constants.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

// Passages as a game of no star system has them: a lift's car up its shaft on a profile, and a train
// along its line on a ferry that moves, the ferry placed by the game's frame model.
using namespace Jettison;
using namespace Jettison::TransitTests;

namespace
{
// ClearPlace as it was before it passed over the rings inside an occupant: every place of every ring
// from the first, to check that passing over them finds the same place.
glm::dvec3 EveryRing(
    std::span<const Transit::Occupant> occupants, std::uint64_t frame, const Sim::Transform &place,
    double radius, double clearance)
{
	const auto clear = [&](const glm::dvec3 &at)
	{
		return std::ranges::none_of(
		    occupants,
		    [&](const Transit::Occupant &occupant)
		    {
			    return occupant.frame == frame &&
			           glm::distance(occupant.position, at) < occupant.radius + radius + clearance;
		    });
	};
	if (clear(place.position))
		return place.position;
	const double spacing = 2.0 * radius + clearance;
	const glm::dvec3 right = place.orientation * glm::dvec3{1.0, 0.0, 0.0};
	const glm::dvec3 up = place.orientation * glm::dvec3{0.0, 1.0, 0.0};
	for (std::int64_t ring = 1;; ++ring)
		for (std::int64_t slot = 0; slot < 6 * ring; ++slot)
		{
			const double angle =
			    glm::two_pi<double>() * static_cast<double>(slot) / static_cast<double>(6 * ring);
			const glm::dvec3 at = place.position + (right * std::cos(angle) + up * std::sin(angle)) *
			                                           (spacing * static_cast<double>(ring));
			if (clear(at))
				return at;
		}
}

// A lift's: 1.2 m/s² for two seconds at each end, at its speed between.
constexpr Transit::MotionProfile kLift{1.2f, 4.0f, 0.0f};


struct Fixture
{
	Sim::SimWorld world{kStep, 7};
	Physics::PhysicsWorld &physics;


	// The game's carriers are its frame model's bodies.
	Transit::Passages &passages{Transit::Passages::Attach(
	    world, physics, [this](std::uint64_t frame, std::string_view carrier, double time)
	    { return physics.FrameOrigin(frame, carrier, time); })};


	Fixture() : physics{TransitTests::Setup(world)}
	{
	}


	entt::entity Car(std::uint64_t frame, const glm::dvec3 &at, Physics::BodyKind kind)
	{
		return TransitTests::Car(world.Registry(), frame, at, kind);
	}


	static Transit::Passage Way(
	    std::vector<glm::dvec3> path, std::optional<Transit::MotionProfile> profile = {},
	    std::string frame = {})
	{
		Transit::Passage passage;
		passage.frame = frame;
		passage.carrier = std::move(frame);
		passage.path = std::move(path);
		passage.profile = profile;
		return passage;
	}


	std::vector<Transit::PassageEnded> Ended()
	{
		return Sim::EventsOf<Transit::PassageEnded>(world.Events().Take());
	}
};
} // namespace


TEST_CASE("Passage: a lift's car rises on its profile out of physics and comes out clear at the top")
{
	REQUIRE_NOTHROW(Transit::CheckProfile("The lift", kLift));
	Fixture fixture;
	entt::registry &registry = fixture.world.Registry();
	const entt::entity car = fixture.Car(kBuilding, {0.0, 0.0, 0.0}, Physics::BodyKind::Dynamic);

	// Another car already at the top, where the first would come out.
	const entt::entity parked = fixture.Car(kBuilding, {0.0, 40.0, 0.0}, Physics::BodyKind::Static);
	fixture.world.Step();

	const std::vector<glm::dvec3> shaft{{0.0, 0.0, 0.0}, {0.0, 40.0, 0.0}};
	const double seconds = Transit::Seconds(kLift, 40.0);
	fixture.passages.Begin(fixture.world, car, Fixture::Way(shaft, kLift), seconds);
	CHECK_THROWS_AS(
	    fixture.passages.Begin(fixture.world, car, Fixture::Way(shaft), seconds),
	    std::invalid_argument);
	CHECK_FALSE(registry.any_of<Physics::Body, Physics::Velocity, Physics::LocalFrame>(car));
	const Transit::Passage passage = registry.get<Transit::Passage>(car);
	CHECK(passage.body.shape == "car");
	CHECK(
	    passage.arrivalStep - passage.departureStep ==
	    *Time::StepsFor(seconds, kStep, Time::StepRounding::Up, 1));

	// Up the shaft, on the profile slowed to the whole steps, and nowhere else.
	double height = 0.0;
	while (registry.all_of<Transit::Passage>(car))
	{
		fixture.world.Step();
		if (!registry.all_of<Transit::Passage>(car))
			break;
		const Sim::Transform &at = registry.get<Sim::Transform>(car);
		const double share = static_cast<double>(fixture.world.Clock().Step() - passage.departureStep) /
		                     static_cast<double>(passage.arrivalStep - passage.departureStep);
		CHECK(at.position.y == doctest::Approx(Transit::Covered(kLift, 40.0, share * seconds)));
		CHECK(at.position.y > height);
		CHECK(at.position.x == 0.0);
		height = at.position.y;
	}
	CHECK(fixture.world.Clock().Step() == passage.arrivalStep);

	// Out at rest in the building's own frame, with its body back, beside the parked car.
	const std::vector<Transit::PassageEnded> ended = fixture.Ended();
	REQUIRE(ended.size() == 1);
	CHECK(ended[0].entity == car);
	CHECK(registry.get<Physics::Body>(car) == passage.body);
	CHECK(registry.get<Physics::LocalFrame>(car).body.empty());
	const glm::dvec3 out = registry.get<Sim::Transform>(car).position;
	const double apart = 2.0 * fixture.physics.ShapeRadius("car") + Transit::kArrivalClearance;
	CHECK(glm::distance(out, registry.get<Sim::Transform>(parked).position) >= apart - 1.0e-9);
	CHECK(out.y == doctest::Approx(40.0));
	fixture.world.Step();
	CHECK(glm::length(registry.get<Physics::Velocity>(car).linear) < 0.5);
}


TEST_CASE("Passage: a train on a moving ferry, fast-forwarded and loaded, arrives as one stepped does")
{
	// Along the deck and round its end, metres from the ferry's origin.
	const std::vector<glm::dvec3> line{{0.0, 1.0, 0.0}, {100.0, 1.0, 0.0}, {100.0, 1.0, 80.0}};
	Fixture forwarded;
	Fixture stepped;
	entt::entity train = entt::null;
	for (Fixture *fixture : {&forwarded, &stepped})
	{
		train = fixture->Car(kHarbour, line.front(), Physics::BodyKind::Dynamic);
		fixture->world.Registry().emplace<Physics::LocalFrame>(train, "ferry");
		fixture->world.Step();
		fixture->passages.Begin(fixture->world, train, Fixture::Way(line, {}, "ferry"), 30.0);
	}
	const std::uint64_t arrival = forwarded.world.Registry().get<Transit::Passage>(train).arrivalStep;
	const std::uint64_t end = arrival + 60;
	int calls = 0;
	std::vector<std::byte> midway;
	std::uint64_t underwayHash = 0;
	std::uint64_t arrivedHash = 0;
	while (forwarded.world.Clock().Step() < end)
	{
		forwarded.world.FastForward(end);
		++calls;
		while (stepped.world.Clock().Step() < forwarded.world.Clock().Step())
		{
			stepped.world.Step();
			if (stepped.world.Clock().Step() == arrival / 2)
			{
				midway = stepped.world.Save();
				underwayHash = stepped.world.StateHash();
			}
			if (stepped.world.Clock().Step() == arrival)
				arrivedHash = stepped.world.StateHash();
		}
		REQUIRE(forwarded.world.Save() == stepped.world.Save());
	}

	// Recorded from a Debug build and checked by the Release suite too: a change here is a change to
	// where a passage has its traveller or to the save layout, and either is a decision, not drift.
	CHECK(underwayHash == 0x62f6c51aaf20cc72ull);
	CHECK(arrivedHash == 0x552a59c51b955529ull);

	// The passage's 1,800 steps in a handful of calls, and each of the 60 after it run.
	MESSAGE("The train's passage and a second on in " << calls << " calls");
	CHECK(calls < 70);

	// Out at the line's end, about where the ferry was as it arrived, in the ferry's frame.
	const entt::registry &registry = stepped.world.Registry();
	CHECK(registry.get<Physics::LocalFrame>(train).body == "ferry");
	CHECK_FALSE(registry.all_of<Transit::Passage>(train));

	Fixture loaded;
	REQUIRE_FALSE(midway.empty());
	loaded.world.Load(midway);
	REQUIRE(loaded.world.Registry().all_of<Transit::Passage>(train));
	const Sim::Transform &underway = loaded.world.Registry().get<Sim::Transform>(train);
	const double ferry = kFerrySpeed * loaded.world.Clock().Now();
	CHECK(underway.position.x > ferry);
	CHECK(underway.position.x < ferry + 100.0);
	CHECK(underway.position.z == 0.0);
	while (loaded.world.Clock().Step() < end)
		loaded.world.Step();
	CHECK(loaded.world.StateHash() == stepped.world.StateHash());

	// A world that places no carrier refuses the save, as it was, and does not find out a step later.
	Sim::SimWorld uncarried{kStep, 7};
	Transit::Passages::Attach(uncarried, TransitTests::Setup(uncarried));
	const std::vector<std::byte> before = uncarried.Save();
	CHECK(
	    Test::Contains(
	        Test::Refusal<Serialise::FormatError>([&] { uncarried.Load(midway); }), "ferry"));
	CHECK(uncarried.Save() == before);
}


TEST_CASE("Passage: a save on its way in a body of a shape the world does not have is refused")
{
	Physics::ShapeDefinition van;
	van.halfExtents = {1.5f, 2.0f, 3.0f};
	Fixture fixture;
	fixture.physics.DefineShape("van", van);
	const entt::entity car = fixture.Car(kHarbour, {}, Physics::BodyKind::Dynamic);
	fixture.world.Registry().get<Physics::Body>(car).shape = "van";
	fixture.world.Step();
	fixture.passages.Begin(
	    fixture.world, car, Fixture::Way({{0.0, 0.0, 0.0}, {0.0, 10.0, 0.0}}), 3 * kStep);
	fixture.world.Step();
	const std::vector<std::byte> underway = fixture.world.Save();

	// Refused as it loads, the world as it was, and not as it arrives with physics already run.
	Fixture vanless;
	const std::vector<std::byte> before = vanless.world.Save();
	const std::string refused =
	    Test::Refusal<Serialise::FormatError>([&] { vanless.world.Load(underway); });
	CHECK(Test::Contains(refused, "'van'"));
	CHECK(Test::Contains(refused, Sim::Describe(car)));
	CHECK(vanless.world.Save() == before);

	// A world with the shape loads it, and it arrives.
	Fixture vans;
	vans.physics.DefineShape("van", van);
	vans.world.Load(underway);
	for (int step = 0; step < 4; ++step)
		vans.world.Step();
	CHECK_FALSE(vans.world.Registry().all_of<Transit::Passage>(car));
}


TEST_CASE(
    "Passage: one arriving in a local frame physics does not have is refused, whatever carries it")
{
	const std::vector<glm::dvec3> up{{0.0, 0.0, 0.0}, {0.0, 10.0, 0.0}};
	Fixture fixture;
	fixture.physics.DefineFrame(kBuilding, std::make_unique<Harbour>());
	entt::registry &registry = fixture.world.Registry();
	const entt::entity car = fixture.Car(kBuilding, up.front(), Physics::BodyKind::Dynamic);
	fixture.world.Step();

	// On a fixed way, so no carrier is asked for.
	Transit::Passage passage;
	passage.path = up;
	passage.frame = "raft";
	const std::vector<std::byte> ashore = fixture.world.Save();
	const std::string refused = Test::Refusal<std::invalid_argument>(
	    [&] { fixture.passages.Begin(fixture.world, car, passage, 3 * kStep); });
	CHECK(Test::Contains(refused, "'raft'"));
	CHECK(Test::Contains(refused, Sim::Describe(car)));
	CHECK(fixture.world.Save() == ashore);

	passage.frame = "ferry";
	fixture.passages.Begin(fixture.world, car, passage, 3 * kStep);
	fixture.world.Step();
	const std::vector<std::byte> underway = fixture.world.Save();

	// Refused as it loads, the world as it was, and not in the step after it arrives.
	Fixture ferryless;
	const std::vector<std::byte> before = ferryless.world.Save();
	const std::string unloaded =
	    Test::Refusal<Serialise::FormatError>([&] { ferryless.world.Load(underway); });
	CHECK(Test::Contains(unloaded, "'ferry'"));
	CHECK(Test::Contains(unloaded, Sim::Describe(car)));
	CHECK(ferryless.world.Save() == before);

	for (int step = 0; step < 4; ++step)
		fixture.world.Step();
	CHECK_FALSE(registry.all_of<Transit::Passage>(car));
	CHECK(fixture.physics.BodyCount(kBuilding) == 1);
}


TEST_CASE("Path: Facing turns -z along any direction, a unit turn however near it is to y")
{
	// Each pole, a direction off one by a hair either side of where Facing takes x as up instead, and
	// one that is off it by a little more than glm::quatLookAtRH normalises its right side for.
	const std::vector<glm::dvec3> directions{
	    {0.0, 1.0, 0.0},
	    {0.0, -1.0, 0.0},
	    glm::normalize(glm::dvec3{0.0, 1.0, 0.0099}),
	    glm::normalize(glm::dvec3{0.0, 1.0, 0.0101}),
	    glm::normalize(glm::dvec3{0.0099, -1.0, 0.0}),
	    glm::normalize(glm::dvec3{0.0, 500.0, -1.0}),
	    glm::normalize(glm::dvec3{1.0, 2.0, 2.0}),
	    {0.0, 0.0, -1.0}};
	for (const glm::dvec3 &direction : directions)
	{
		CAPTURE(direction.x);
		CAPTURE(direction.y);
		CAPTURE(direction.z);
		const glm::dquat facing = Transit::Facing(direction);
		CHECK(glm::length(facing) == doctest::Approx(1.0).epsilon(1e-12));
		CHECK(glm::distance(facing * glm::dvec3{0.0, 0.0, -1.0}, direction) < 1e-9);
	}
}


TEST_CASE("Passage: one carried by what the game does not place is refused as it sets out")
{
	const std::vector<glm::dvec3> line{{0.0, 1.0, 0.0}, {100.0, 1.0, 0.0}};
	Fixture fixture;
	entt::registry &registry = fixture.world.Registry();
	const entt::entity train = fixture.Car(kHarbour, line.front(), Physics::BodyKind::Dynamic);
	fixture.world.Step();
	const std::string refused = Test::Refusal<std::invalid_argument>(
	    [&] { fixture.passages.Begin(fixture.world, train, Fixture::Way(line, {}, "raft"), 30.0); });
	CHECK(Test::Contains(refused, "raft"));
	CHECK(Test::Contains(refused, Sim::Describe(train)));
	CHECK_FALSE(registry.all_of<Transit::Passage>(train));
	CHECK(registry.all_of<Physics::Body>(train));

	// With no carriers placed at all, before the clock is moved on by a skip.
	Sim::SimWorld world{kStep, 7};
	Transit::Passages &uncarried = Transit::Passages::Attach(world, TransitTests::Setup(world));
	const entt::entity car =
	    TransitTests::Car(world.Registry(), kHarbour, line.front(), Physics::BodyKind::Dynamic);
	CHECK_THROWS_AS(
	    uncarried.Begin(world, car, Fixture::Way(line, {}, "ferry"), 30.0), std::invalid_argument);
	CHECK(world.Registry().all_of<Physics::Body>(car));
}


TEST_CASE("Passage: a way is any game's, and an arrival comes out on rings clear of what is there")
{
	const std::vector<glm::dvec3> way{
	    {0.0, 0.0, 0.0}, {3.0, 4.0, 0.0}, {3.0, 4.0, 0.0}, {3.0, 4.0, 12.0}};
	CHECK(Transit::Length(way) == 17.0);
	CHECK(Transit::Along(way, 0.0).first == glm::dvec3{0.0});
	CHECK(Transit::Along(way, 5.0 / 17.0).first.y == doctest::Approx(4.0));
	CHECK(Transit::Along(way, 1.0).first == glm::dvec3{3.0, 4.0, 12.0});
	CHECK(Transit::Along(way, 1.0).second == glm::dvec3{0.0, 0.0, 1.0});
	CHECK(Transit::Eased(0.0) == 0.0);
	CHECK(Transit::Eased(0.5) == 0.5);
	CHECK(Transit::Eased(1.0) == 1.0);

	const Sim::Transform place{{0.0, 0.0, 0.0}, glm::dquat{1.0, 0.0, 0.0, 0.0}};
	const std::vector<Transit::Occupant> occupants{
	    {kBuilding, {0.0, 0.0, 0.0}, 1.0}, {kHarbour, {}, 50.0}};

	// The other frame's occupant is nowhere near; this one's moves it a ring out.
	const glm::dvec3 out = Transit::ClearPlace(occupants, kBuilding, place, 1.0, 0.5);
	CHECK(glm::length(out) == doctest::Approx(2.5));
	CHECK(out.z == 0.0);
	CHECK(Transit::ClearPlace(occupants, Sim::FrameId("Elsewhere"), place, 1.0, 0.5) == place.position);
}


TEST_CASE(
    "Passage: an arrival deep inside an occupant passes over the rings inside it, to the same place")
{
	const Sim::Transform place{
	    {10.0, -4.0, 7.0}, Transit::Facing(glm::normalize(glm::dvec3{1.0, 2.0, 2.0}))};
	const glm::dvec3 right = place.orientation * glm::dvec3{1.0, 0.0, 0.0};
	const glm::dvec3 up = place.orientation * glm::dvec3{0.0, 1.0, 0.0};
	const glm::dvec3 ahead = place.orientation * glm::dvec3{0.0, 0.0, 1.0};

	// The reach is 20 + 0.5 + 1 m and the rings 2 m apart: centred, off centre and out of the plane,
	// and with the disc's edge a hair either side of the tenth ring.
	const std::vector<glm::dvec3> offsets{
	    {},
	    right * 7.0 + up * 3.0,
	    right * -4.0 + ahead * 12.0,
	    right * (1.5 + 1.0e-9),
	    up * (1.5 - 1.0e-9),
	    right * 1.5,
	};
	for (const glm::dvec3 &offset : offsets)
	{
		const std::vector<Transit::Occupant> occupants{
		    {kBuilding, place.position + offset, 20.0},
		    {kBuilding, place.position + right * 30.0, 4.0},
		    {kHarbour, place.position, 500.0}};
		CHECK(
		    Transit::ClearPlace(occupants, kBuilding, place, 0.5, 1.0) ==
		    EveryRing(occupants, kBuilding, place, 0.5, 1.0));
	}

	// A 1,000 km deck: half a million rings inside it, which every place of every ring would take
	// hours of tries to pass, and the first place of the first ring past its edge.
	const std::vector<Transit::Occupant> deck{{kBuilding, place.position, 1.0e6}};
	const glm::dvec3 out = Transit::ClearPlace(deck, kBuilding, place, 0.5, 1.0);
	CHECK(glm::distance(out, place.position + right * 1'000'002.0) < 1.0e-6);
}


TEST_CASE("Passage: a sensor arriving in the same batch as a car leaves the car its exit")
{
	Fixture fixture;
	entt::registry &registry = fixture.world.Registry();

	// The sensor's entity is first, so it is placed before the car in the batch.
	const entt::entity sensor = fixture.Car(kBuilding, {}, Physics::BodyKind::Dynamic);
	const entt::entity car = fixture.Car(kBuilding, {}, Physics::BodyKind::Dynamic);
	registry.get<Physics::Body>(sensor).sensor = true;
	fixture.world.Step();

	const std::vector<glm::dvec3> way{{0.0, 0.0, 0.0}, {0.0, 0.0, -10.0}};
	fixture.passages.Begin(fixture.world, sensor, Fixture::Way(way), 0.0);
	fixture.passages.Begin(fixture.world, car, Fixture::Way(way), 0.0);
	while (registry.any_of<Transit::Passage>(sensor) || registry.any_of<Transit::Passage>(car))
		fixture.world.Step();

	CHECK(registry.get<Sim::Transform>(car).position == glm::dvec3{0.0, 0.0, -10.0});
}


TEST_CASE("Passage: a traveller on rails is refused, changing nothing")
{
	Fixture fixture;
	entt::registry &registry = fixture.world.Registry();
	const entt::entity car = fixture.Car(kHarbour, {}, Physics::BodyKind::Kinematic);
	registry.emplace<Physics::OnRails>(car, "ferry");
	fixture.world.Step();
	const std::vector<std::byte> before = fixture.world.Save();
	CHECK_THROWS_AS(
	    fixture.passages.Begin(
	        fixture.world, car, Fixture::Way({{0.0, 0.0, 0.0}, {50.0, 0.0, 0.0}}), 1.0),
	    std::invalid_argument);
	CHECK(fixture.world.Save() == before);

	// Off them, it goes.
	registry.remove<Physics::OnRails>(car);
	fixture.passages.Begin(fixture.world, car, Fixture::Way({{0.0, 0.0, 0.0}, {50.0, 0.0, 0.0}}), 1.0);
	CHECK(registry.all_of<Transit::Passage>(car));
}


TEST_CASE("Passage: one begun after physics counts from the step's end, whichever system begins it")
{
	for (const bool before : {true, false})
	{
		CAPTURE(before);
		Sim::SimWorld world{kStep, 7};
		Physics::PhysicsWorld &physics = TransitTests::Setup(world);
		Transit::Passages *pPassages = nullptr;
		const entt::entity car =
		    TransitTests::Car(world.Registry(), kBuilding, {}, Physics::BodyKind::Dynamic);
		const auto platform = [&]
		{
			world.RegisterSystem(
			    {"platform",
			     Ecs::TickPhase::Simulation,
			     Ecs::Access::Of<Sim::InFrame>()
			         .Writing<
			             Transit::Passage, Physics::Body, Physics::LocalFrame, Physics::Velocity>(),
			     {std::string{Physics::PhysicsWorld::kSystemName}},
			     [&](entt::registry & /*registry*/, double /*fixedStep*/)
			     {
				     if (world.Clock().Step() == 1)
					     pPassages->Begin(
					         world, car, Fixture::Way({{0.0, 0.0, 0.0}, {50.0, 0.0, 0.0}}), 0.0);
			     }});
		};
		if (before)
			platform();
		pPassages = &Transit::Passages::Attach(world, physics, {});
		if (!before)
			platform();

		world.Step();
		world.Step();
		REQUIRE(world.Registry().all_of<Transit::Passage>(car));
		CHECK(world.Registry().get<Transit::Passage>(car).departureStep == 2);
		CHECK(world.Registry().get<Transit::Passage>(car).arrivalStep == 3);
		world.Step();
		CHECK_FALSE(world.Registry().all_of<Transit::Passage>(car));
		CHECK(physics.BodyCount(kBuilding) == 0);
	}
}
