#include <jettison/transit/Link.h>

#include "Fixture.h"

#include <jettison/physics/Components.h>
#include <jettison/physics/PhysicsWorld.h>
#include <jettison/reflect/Reflect.h>
#include <jettison/serialise/Archive.h>
#include <jettison/sim/SimWorld.h>
#include <jettison/sim/Snapshot.h>
#include <jettison/transit/Passage.h>
#include <jettison/transit/Path.h>
#include <jettison/transit/Portal.h>

#include <doctest/doctest.h>

#include <cstddef>
#include <cstdint>
#include <format>
#include <limits>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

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

	// The exits are places that do not move, and the moorings published, which are physics' to place;
	// which one a trip comes out of is the links'.
	Transit::Portals &portals{Transit::Portals::Attach(
	    world, physics,
	    [this](std::uint64_t frame, std::string_view exit, double time) -> Transit::Exit
	    {
		    if (frame == kHarbour && exit == "slipway")
			    return {{kSlipwayAt, Transit::Facing({1.0, 0.0, 0.0})}, "", 0.0};
		    if (frame == kIsland && exit == "jetty")
			    return {{{0.0, 0.0, 0.0}, Transit::Facing({1.0, 0.0, 0.0})}, "", 0.0};
		    if (exit.starts_with("mooring"))
			    return {
			        {physics.FrameOrigin(frame, exit, time), Transit::Facing({1.0, 0.0, 0.0})},
			        std::string{exit},
			        0.0};
		    throw std::invalid_argument{"no such exit"};
	    })};


	Fixture() : physics{TransitTests::Setup(world)}
	{
		world.RegisterComponent<Transit::Link>();
	}
};
} // namespace


TEST_CASE("Link: joined while the world runs, saved with it, and gone with its entity")
{
	Fixture fixture;
	entt::registry &registry = fixture.world.Registry();
	CHECK_FALSE(Transit::Through(registry, kStreet));
	fixture.world.Step();
	const entt::entity ferry = Transit::Join(registry, {kStreet, kSlipway, 30.0});
	fixture.world.Step();
	const entt::entity causeway = Transit::Join(registry, {kPier, kJetty, 60.0});
	fixture.world.Step();

	Fixture loaded;
	loaded.world.Load(fixture.world.Save());
	CHECK(loaded.world.StateHash() == fixture.world.StateHash());

	// Each entered at either end.
	for (const Fixture *each : {&fixture, &loaded})
	{
		const entt::registry &links = each->world.Registry();
		CHECK(Transit::Through(links, kStreet) == Transit::Hop{ferry, kStreet, kSlipway});
		CHECK(Transit::Through(links, kSlipway) == Transit::Hop{ferry, kSlipway, kStreet});
		CHECK(Transit::Through(links, kPier) == Transit::Hop{causeway, kPier, kJetty});
		CHECK(Transit::Through(links, kJetty) == Transit::Hop{causeway, kJetty, kPier});
		CHECK(links.get<Transit::Link>(causeway).seconds == 60.0);
	}

	loaded.world.Registry().destroy(causeway);
	CHECK_FALSE(Transit::Through(loaded.world.Registry(), kPier));
	CHECK(Transit::Through(loaded.world.Registry(), kStreet));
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
}


namespace
{
const std::uint64_t kReef = Sim::FrameId("Reef");
const Transit::Place kDoor{kBuilding, "door"};

// The game's record of a frame's moorings, "mooring 1" on, 30 m apart along z; at the harbour, defined
// at start-up, beside its ferry.
struct Moorings
{
	std::uint32_t count{0};
};

// A frame's newest mooring published, the frame defined with it if it is not yet, joined to a place
// by a link of 60 s, and a car moored at it on rails, all in one command.
struct Publish
{
	std::uint64_t frame{0};
	Transit::Place from;
};


std::string Mooring(std::uint32_t number)
{
	return std::format("mooring {}", number);
}


class Moored final : public Physics::FrameModel
{
  public:
	Moored(std::uint64_t frame, std::uint32_t count) : m_harbour{frame == kHarbour}, m_count{count}
	{
	}


	bool HasBody(std::string_view body) const override
	{
		return Number(body) != 0 || (m_harbour && m_ferry.HasBody(body));
	}


	Sim::Transform BodyAt(std::string_view body, double simSeconds) const override
	{
		if (const std::uint32_t number = Number(body))
			return {{0.0, 0.0, 30.0 * number}, glm::dquat{1.0, 0.0, 0.0, 0.0}};
		return m_ferry.BodyAt(body, simSeconds);
	}

  private:
	std::uint32_t Number(std::string_view body) const
	{
		for (std::uint32_t number = 1; number <= m_count; ++number)
			if (body == Mooring(number))
				return number;
		return 0;
	}

	bool m_harbour;
	std::uint32_t m_count;
	Harbour m_ferry;
};


// The links' fixture, with frames and places published while the world runs.
struct Published : Fixture
{
	Transit::Passages &passages{Transit::Passages::Attach(
	    world, physics, [this](std::uint64_t frame, std::string_view carrier, double time)
	    { return physics.FrameOrigin(frame, carrier, time); })};


	Published()
	{
		static const bool registered = []
		{
			Reflect::RegisterType<Moorings>("LinkTests.Moorings")
			    .Field<&Moorings::count>("count", Reflect::Attribute::Saved);
			Reflect::RegisterType<Publish>("LinkTests.Publish")
			    .Field<&Publish::frame>("frame", Reflect::Attribute::Saved)
			    .Field<&Publish::from>("from", Reflect::Attribute::Saved);
			return true;
		}();
		(void)registered;
		physics.AttachRunTimeFrames(
		    world,
		    [](const entt::registry &registry, entt::entity holder)
		    {
			    return std::make_unique<Moored>(
			        registry.get<Physics::RunTimeFrame>(holder).frame,
			        registry.get<Moorings>(holder).count);
		    });
		world.RegisterComponent<Moorings>();
		world.RegisterCommand<Publish>(
		    [this](Sim::SimWorld &target, const Publish &command)
		    {
			    entt::registry &registry = target.Registry();
			    entt::entity holder = entt::null;
			    for (const auto [entity, frame] : registry.view<const Physics::RunTimeFrame>().each())
				    if (frame.frame == command.frame)
					    holder = entity;
			    if (holder == entt::null)
			    {
				    holder = registry.create();
				    registry.emplace<Physics::RunTimeFrame>(holder, command.frame);
				    registry.emplace<Moorings>(holder);
			    }
			    else
				    ++registry.get<Physics::RunTimeFrame>(holder).revision;
			    const Transit::Place mooring{
			        command.frame, Mooring(++registry.get<Moorings>(holder).count)};
			    Transit::Join(registry, {command.from, mooring, 60.0});
			    const entt::entity car =
			        TransitTests::Car(registry, command.frame, {}, Physics::BodyKind::Kinematic);
			    registry.emplace<Physics::OnRails>(car, mooring.name);
			    physics.MakeFrames(registry);
		    });
	}


	// Steps to the step, pushing each of the commands recorded for the steps on the way.
	void Replay(const std::vector<Sim::AppliedCommand> &recorded, std::uint64_t until)
	{
		for (std::size_t next = 0; world.Clock().Step() < until; world.Step())
			for (; next < recorded.size() && recorded[next].step <= world.Clock().Step(); ++next)
				if (recorded[next].step == world.Clock().Step())
					world.Commands().Push(recorded[next].command);
	}
};
} // namespace


TEST_CASE("Link: a frame and its place published in one step, and a place added to a frame, recovered")
{
	Published session;
	entt::registry &registry = session.world.Registry();
	session.world.SetRecording(true);
	const std::vector<std::byte> start = session.world.Save();

	// A frame and its place, joined to the harbour's pier; a crash after this step recovers to here.
	session.Replay({}, 5);
	session.world.Commands().Push(Publish{kReef, kPier});
	session.world.Step();
	const std::uint64_t between = session.world.Clock().Step();
	const std::vector<std::byte> published = session.world.Save();

	// A place added to the harbour, defined at start-up, joined to the building's door.
	session.Replay({}, 10);
	session.world.Commands().Push(Publish{kHarbour, kDoor});
	session.Replay({}, 60);
	CHECK(session.physics.RailsPlace(kReef, {Mooring(1)}, 0.0).position.z == 30.0);
	CHECK(session.physics.RailsPlace(kHarbour, {Mooring(1)}, 0.0).position.z == 30.0);
	CHECK(session.physics.HasFrame(kHarbour));
	const Transit::Place atHarbour{kHarbour, Mooring(1)};
	const Transit::Place atReef{kReef, Mooring(1)};
	const std::optional<Transit::Hop> toHarbour = Transit::Through(registry, kDoor);
	const std::optional<Transit::Hop> toReef = Transit::Through(registry, kPier);
	REQUIRE(toHarbour);
	REQUIRE(toReef);
	CHECK(toHarbour->to == atHarbour);
	CHECK(toReef->to == atReef);

	// The save between the two holds the first whole and none of the second.
	Published recovered;
	recovered.world.Load(published);
	CHECK(recovered.physics.HasFrame(kReef));
	CHECK(recovered.physics.BodyCount(kReef) == 1);
	CHECK(Transit::Through(recovered.world.Registry(), atReef));
	CHECK_THROWS_AS(recovered.physics.RailsPlace(kHarbour, {Mooring(1)}, 0.0), std::invalid_argument);
	CHECK_FALSE(Transit::Through(recovered.world.Registry(), atHarbour));

	// From there, and from the start, the commands after give the same state.
	const std::vector<Sim::AppliedCommand> &recorded = session.world.Recorded();
	REQUIRE(recorded.size() == 2);
	CHECK(recorded[0].step < between);
	recovered.Replay(recorded, 60);
	CHECK(recovered.world.StateHash() == session.world.StateHash());
	Published replayed;
	replayed.world.Load(start);
	replayed.Replay(recorded, 60);
	CHECK(replayed.world.StateHash() == session.world.StateHash());
	CHECK(Transit::Through(replayed.world.Registry(), kDoor) == toHarbour);
	CHECK(Transit::Through(replayed.world.Registry(), kPier) == toReef);
}


TEST_CASE("Link: trips to a place published while the world runs load in a world that has not got it")
{
	// Two places, and one car on a passage carried by the second and one in a portal bound for it.
	Published session;
	entt::registry &registry = session.world.Registry();
	session.world.Commands().Push(Publish{kReef, kPier});
	session.world.Commands().Push(Publish{kReef, kDoor});
	const entt::entity carried =
	    TransitTests::Car(registry, kReef, {0.0, 0.0, -50.0}, Physics::BodyKind::Dynamic);
	const entt::entity sent =
	    TransitTests::Car(registry, kBuilding, {0.0, 0.0, 0.0}, Physics::BodyKind::Dynamic);
	session.world.Step();
	Transit::Passage trip;
	trip.frame = trip.carrier = Mooring(2);
	trip.path = {{0.0, 0.0, 0.0}, {0.0, 10.0, 0.0}};
	session.passages.Begin(session.world, carried, trip, 0.5);
	session.portals.Enter(session.world, sent, "street", kReef, Mooring(2), 0.5);
	session.world.Step();
	const std::vector<std::byte> underway = session.world.Save();
	while (session.world.Clock().Step() < 60)
		session.world.Step();

	// A world with no reef, and one whose reef has the first place alone.
	Published fresh;
	Published earlier;
	earlier.world.Commands().Push(Publish{kReef, kPier});
	earlier.world.Step();
	for (Published *loaded : {&fresh, &earlier})
	{
		loaded->world.Load(underway);
		while (loaded->world.Clock().Step() < 60)
			loaded->world.Step();
		CHECK_FALSE(loaded->world.Registry().any_of<Transit::Passage, Transit::InPortal>(carried));
		CHECK_FALSE(loaded->world.Registry().any_of<Transit::Passage, Transit::InPortal>(sent));
		CHECK(loaded->world.Registry().get<Physics::LocalFrame>(sent).body == Mooring(2));
		CHECK(loaded->world.StateHash() == session.world.StateHash());
	}

	// Refused by a check after the trips', physics answers by the world's own frames again.
	Published refusing;
	refusing.world.Commands().Push(Publish{kReef, kPier});
	refusing.world.Step();
	double foundWhileLoading = 0.0;
	refusing.world.AddLoadCheck(
	    [&](const entt::registry & /*loaded*/, double simSeconds) -> std::optional<std::string>
	    {
		    foundWhileLoading = refusing.physics.FrameOrigin(kReef, Mooring(2), simSeconds).z;
		    return "not today";
	    });
	const std::vector<std::byte> before = refusing.world.Save();
	CHECK_THROWS_AS(refusing.world.Load(underway), Serialise::FormatError);
	CHECK(foundWhileLoading == 60.0);
	CHECK(refusing.world.Save() == before);
	CHECK(refusing.physics.FrameOrigin(kReef, Mooring(1), 0.0).z == 30.0);
	CHECK_THROWS_AS((void)refusing.physics.FrameOrigin(kReef, Mooring(2), 0.0), std::invalid_argument);
}
