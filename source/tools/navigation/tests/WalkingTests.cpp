#include "Rooms.h"

#include <jettison/ai/Types.h>
#include <jettison/ai/Walking.h>
#include <jettison/math/Random.h>
#include <jettison/physics/Character.h>
#include <jettison/physics/Keepers.h>
#include <jettison/physics/PhysicsWorld.h>
#include <jettison/sim/Events.h>
#include <jettison/sim/SimWorld.h>
#include <jettison/sim/Snapshot.h>
#include <jettison/spatial/FrameIndices.h>

#include <doctest/doctest.h>

#include <glm/geometric.hpp>
#include <glm/gtc/quaternion.hpp>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <map>
#include <memory>
#include <numeric>
#include <string>
#include <utility>
#include <vector>

// Walkers over a baked mesh (docs/ai.md, "Walking"): twenty through the corridor and the lounge, doors
// that shut, two in a doorway, one off the mesh, a deck that turns, and the same to the bit every run.
using namespace Jettison;
using namespace Jettison::NavigationTests;
using Ai::WalkState;
using Ai::WalkTo;

namespace
{
const std::uint64_t kRoom = Sim::FrameId("Room");
const std::uint64_t kSea = Sim::FrameId("Sea");
const std::string kMesh = "rooms/person";

constexpr float kRadius = 0.2f;
constexpr float kHalfHeight = 0.65f;

// The deck crosses its frame along x as it turns about its up.
constexpr double kDeckSpeed = 3.0;
constexpr double kDeckTurn = 0.3;

// Land in pieces along X, each so many metres a side and with its top at 0.
constexpr int kPieces = 4;
constexpr float kSide = 32.0f;
const std::string kLand = "land/person";


std::string PieceName(int piece)
{
	return "land-" + std::to_string(piece);
}


Physics::ShapeDefinition PieceShape()
{
	return Solid({kSide / 2.0f, -0.25f, kSide / 2.0f}, {kSide / 2.0f, 0.25f, kSide / 2.0f});
}


// Baked a piece at a time, each looking at its neighbours, as a terrain's clusters are.
Ai::PiecedMeshes LandMeshes()
{
	static const std::map<std::string, std::shared_ptr<const Ai::NavigationPart>> parts = []
	{
		constexpr float kHalf = kSide * kPieces / 2.0f;
		std::vector<Bake::GroundTriangle> ground;
		Bake::AddSolid(
		    "land", Solid({kHalf, -0.25f, kSide / 2.0f}, {kHalf, 0.25f, kSide / 2.0f}), {}, {}, ground);
		std::map<std::string, std::shared_ptr<const Ai::NavigationPart>> made;
		for (int piece = 0; piece < kPieces; ++piece)
			made.emplace(
			    PieceName(piece),
			    std::make_shared<const Ai::NavigationPart>(
			        kLand, Ai::WalkerDefinition{},
			        Bake::BakePiece(
			            PieceName(piece), {}, ground, {0, piece, 1, 1, double{kSide}}, Serially)));
		return made;
	}();
	return {{kLand, {{}, {}, {}, [](const std::string &piece) { return parts.at(piece); }}}};
}


class Ground final : public Physics::FrameModel
{
  public:
	bool HasBody(std::string_view body) const override
	{
		return body == "deck";
	}


	Sim::Transform BodyAt(std::string_view /*body*/, double simSeconds) const override
	{
		return {
		    {kDeckSpeed * simSeconds, 0.0, 0.0},
		    glm::angleAxis(kDeckTurn * simSeconds, glm::dvec3{0.0, 1.0, 0.0})};
	}


	std::function<glm::dvec3(const glm::dvec3 &)> GravityAt(double /*simSeconds*/) const override
	{
		return [](const glm::dvec3 &) { return glm::dvec3{0.0, -9.81, 0.0}; };
	}
};


struct Fixture
{
	explicit Fixture(Place solids, const std::vector<Ai::NavigationLink> &links = {})
	    : place{std::move(solids)}, pMesh{MeshOf(place, {}, links)}
	{
		Ai::Walking::Attach(world, physics, indices, {{kMesh, pMesh}});
		physics.DefineFrame(kRoom, std::make_unique<Ground>());
		physics.DefineFrame(kSea, std::make_unique<Ground>());
		Physics::ShapeDefinition person;
		person.kind = Physics::ShapeKind::Capsule;
		person.radius = kRadius;
		person.halfHeight = kHalfHeight;
		physics.DefineShape("person", person);
		physics.DefineShape("door", Solid({0.0f, 1.0f, 0.0f}, {0.5f, 1.0f, 0.05f}));
		Physics::ShapeDefinition whole;
		whole.kind = Physics::ShapeKind::Compound;
		whole.parts = place;
		physics.DefineShape("place", whole);
	}


	// The land, of which only what keepers hold is there.
	Fixture()
	{
		physics.AttachPieces(world, [](const std::string & /*piece*/) { return PieceShape(); });
		physics.AttachKeepers(world);
		Ai::Walking::Attach(world, physics, indices, {}, LandMeshes());
		physics.DefineFrame(kRoom, std::make_unique<Ground>());
		Physics::ShapeDefinition person;
		person.kind = Physics::ShapeKind::Capsule;
		person.radius = kRadius;
		person.halfHeight = kHalfHeight;
		physics.DefineShape("person", person);
		for (int piece = 0; piece < kPieces; ++piece)
			physics.DefinePiece(PieceName(piece), {0.0f, -0.5f, 0.0f}, {kSide, 0.0f, kSide});
	}


	void BuildLand()
	{
		for (int piece = 0; piece < kPieces; ++piece)
			world.Registry().emplace<Physics::Piece>(Add(
			    Physics::BodyKind::Static, PieceName(piece), kRoom, {double{kSide} * piece, 0.0, 0.0}));
	}


	entt::entity Keep(double x)
	{
		entt::registry &registry = world.Registry();
		const entt::entity keeper = registry.create();
		registry.emplace<Sim::Transform>(keeper, Sim::Transform{{x, 0.0, double{kSide} / 2.0}});
		registry.emplace<Sim::InFrame>(keeper, kRoom);
		registry.emplace<Physics::Keeper>(keeper, 4.0, 12.0);
		return keeper;
	}


	std::ptrdiff_t PiecesHeld() const
	{
		return std::ranges::count_if(
		    world.Registry().view<const Physics::Piece>().each(),
		    [](const auto &each) { return std::get<1>(each).held; });
	}


	static Physics::PhysicsWorld &Setup(Sim::SimWorld &world)
	{
		Sim::RegisterTypes();
		world.RegisterComponent<Sim::Transform>();
		world.RegisterComponent<Sim::InFrame>();
		Physics::PhysicsWorld &physics = Physics::PhysicsWorld::Attach(world);
		physics.AttachCharacters(world);
		return physics;
	}


	entt::entity Add(
	    Physics::BodyKind kind, std::string shape, std::uint64_t frame, const glm::dvec3 &position)
	{
		entt::registry &registry = world.Registry();
		const entt::entity entity = registry.create();
		registry.emplace<Sim::Transform>(entity, Sim::Transform{position});
		registry.emplace<Sim::InFrame>(entity, frame);
		Physics::Body body;
		body.kind = kind;
		body.shape = std::move(shape);
		body.mass = kind == Physics::BodyKind::Character ? 70.0f : 0.0f;
		registry.emplace<Physics::Body>(entity, body);
		return entity;
	}


	entt::entity Build()
	{
		return Add(Physics::BodyKind::Static, "place", kRoom, {});
	}


	// The place on rails of its own, at sea.
	entt::entity BuildDeck()
	{
		const entt::entity deck = Add(Physics::BodyKind::Kinematic, "place", kSea, {});
		world.Registry().emplace<Physics::OnRails>(deck, "deck", glm::dvec3{0.0});
		world.Registry().emplace<Physics::LocalFrame>(deck, "deck");
		return deck;
	}


	// Its feet there, by the mesh it walks.
	entt::entity Person(
	    const glm::dvec3 &feet, entt::entity on = entt::null, std::uint64_t frame = kRoom)
	{
		const entt::entity person =
		    Add(Physics::BodyKind::Character, "person", frame,
		        feet + glm::dvec3{0.0, double{kRadius} + double{kHalfHeight} + 0.02, 0.0});
		world.Registry().emplace<Ai::Walker>(person, kMesh, on);
		if (on != entt::null)
			world.Registry().emplace<Physics::LocalFrame>(person, "deck");
		return person;
	}


	entt::entity Door(float middle)
	{
		const entt::entity door = Add(Physics::BodyKind::Static, "door", kRoom, {middle, 0.0, 0.0});
		world.Registry().emplace<Ai::Blocks>(door);
		return door;
	}


	void Send(entt::entity person, const glm::dvec3 &destination)
	{
		world.Commands().Push(Ai::SetWalk{{}, person, destination});
	}


	void Step()
	{
		world.Step();
		const std::vector<Sim::SimEvent> events = world.Events().Take();
		for (const Ai::WalkArrived &event : Sim::EventsOf<Ai::WalkArrived>(events))
			arrived.push_back(event.walker);
		for (const Ai::WalkBlocked &event : Sim::EventsOf<Ai::WalkBlocked>(events))
			blocked.emplace_back(event.walker, event.reason);
		for (const Ai::WalkRefused &event : Sim::EventsOf<Ai::WalkRefused>(events))
			refused.push_back(event.reason);
		std::ranges::move(Sim::EventsOf<Ai::WalkerAtLink>(events), std::back_inserter(atLinks));
	}


	void Run(double seconds)
	{
		for (long step = 0; step < std::lround(seconds / kStep); ++step)
			Step();
	}


	// Steps until each has arrived, and gives the seconds that took, or none if it has not by then.
	std::optional<double> UntilArrived(const std::vector<entt::entity> &people, double most)
	{
		for (long step = 1; step <= std::lround(most / kStep); ++step)
		{
			Step();
			if (std::ranges::all_of(
			        people,
			        [&](entt::entity person) { return Walk(person).state == WalkState::Arrived; }))
				return static_cast<double>(step) * kStep;
		}
		return std::nullopt;
	}


	const WalkTo &Walk(entt::entity person) const
	{
		return world.Registry().get<WalkTo>(person);
	}


	glm::dvec3 Feet(entt::entity person) const
	{
		return world.Registry().get<Sim::Transform>(person).position -
		       glm::dvec3{0.0, double{kRadius} + double{kHalfHeight}, 0.0};
	}

	Place place;
	std::shared_ptr<const Ai::NavigationMesh> pMesh;
	Sim::SimWorld world{kStep, 5};
	Physics::PhysicsWorld &physics{Setup(world)};
	Spatial::FrameIndices &indices{Spatial::FrameIndices::Attach(world)};
	std::vector<entt::entity> arrived;
	std::vector<std::pair<entt::entity, Sim::Reason>> blocked;
	std::vector<Ai::WalkerAtLink> atLinks;
	std::vector<Sim::Reason> refused;
};


double Across(const glm::dvec3 &a, const glm::dvec3 &b)
{
	return std::sqrt(((a.x - b.x) * (a.x - b.x)) + ((a.z - b.z) * (a.z - b.z)));
}


// Ten down the corridor and ten in the lounge, each sent to a place of its own in the other.
std::vector<entt::entity> Twenty(Fixture &fixture)
{
	std::vector<entt::entity> people;
	for (int index = 0; index < 10; ++index)
	{
		const double x = 1.0 + (2.0 * index);
		people.push_back(fixture.Person({x, 0.0, index % 2 == 0 ? -0.8 : -1.7}));
		people.push_back(fixture.Person({x, 0.0, index % 2 == 0 ? 5.6 : 9.6}));
	}
	for (int index = 0; index < 10; ++index)
	{
		const double x = 19.0 - (2.0 * index);
		fixture.Send(people[std::size_t(index) * 2], {x, 0.0, index % 2 == 0 ? 9.6 : 5.6});
		fixture.Send(people[(std::size_t(index) * 2) + 1], {x, 0.0, index % 2 == 0 ? -1.7 : -0.8});
	}
	return people;
}
} // namespace


TEST_CASE("Walking: twenty cross the corridor and the lounge, round the furniture and each other")
{
	Fixture fixture{CorridorAndLounge()};
	fixture.Build();
	const std::vector<entt::entity> people = Twenty(fixture);
	const std::optional<double> seconds = fixture.UntilArrived(people, 120.0);
	REQUIRE(seconds);
	MESSAGE("the last arrived after ", *seconds, " s");
	CHECK(*seconds < 60.0);
	CHECK(fixture.blocked.empty());
	for (const entt::entity person : people)
		CHECK(Across(fixture.Feet(person), fixture.Walk(person).destination) < 2.6);
}


TEST_CASE("Walking: thirty sent on from place to place for two minutes, and none is ever stuck")
{
	Fixture fixture{CorridorAndLounge()};
	fixture.Build();
	Math::Random random{17};
	const auto draw = [&]
	{
		for (;;)
			if (const auto at = fixture.pMesh->Nearest(
			        {random.Range(0.5f, 19.5f), 0.0, random.Range(-2.0f, 11.5f)}, 0.1))
				return at->point;
	};
	for (int index = 0; index < 30; ++index)
	{
		const entt::entity person = fixture.Person(
		    {1.0 + (1.8 * (index % 10)), 0.0, std::array{-1.2, 5.6, 9.6}.at(std::size_t(index) / 10)});
		fixture.Send(person, draw());
	}
	std::size_t arrivals = 0;
	for (int step = 0; step < 7200; ++step)
	{
		fixture.Step();
		for (const entt::entity person : std::exchange(fixture.arrived, {}))
		{
			++arrivals;
			fixture.Send(person, draw());
		}
	}
	MESSAGE(arrivals, " arrivals, and ", fixture.blocked.size(), " stood 5 s");
	CHECK(arrivals > 250);
	CHECK(fixture.blocked.empty());
}


TEST_CASE("Walking: a door that shuts turns them round, and both shut stop them until one opens")
{
	Fixture fixture{CorridorAndLounge()};
	fixture.Build();
	const entt::entity person = fixture.Person({1.0, 0.0, -1.2});
	fixture.Send(person, {3.5, 0.0, 10.0});
	fixture.Run(1.5);
	const double before = fixture.Feet(person).x;
	CHECK(before > 2.0);

	// Shut as it comes to it: it goes round by the other.
	const entt::entity near = fixture.Door(kNearDoor);
	fixture.Run(6.0);
	CHECK(fixture.Feet(person).x > 9.0);
	CHECK(fixture.Feet(person).z < 0.0);

	// The other shut too: it goes as near as it can get, says so once, and waits.
	const entt::entity far = fixture.Door(kFarDoor);
	fixture.Run(20.0);
	REQUIRE(fixture.blocked.size() == 1);
	CHECK(fixture.blocked.front().first == person);
	CHECK(fixture.blocked.front().second == Sim::MakeReason(Ai::Reason::NoWay));
	CHECK(fixture.Walk(person).state == WalkState::Blocked);
	CHECK(fixture.Feet(person).z < 0.0);
	CHECK(fixture.arrived.empty());

	// Opened, it goes on of itself.
	fixture.world.Registry().destroy(far);
	const std::optional<double> seconds = fixture.UntilArrived({person}, 60.0);
	CHECK(seconds);
	CHECK(fixture.arrived == std::vector{person});
	fixture.world.Registry().destroy(near);
}


TEST_CASE("Walking: one whose destination is covered waits beside it, and arrives once it is not")
{
	Fixture fixture{{Solid({10.0f, -0.25f, 10.0f}, {10.0f, 0.25f, 10.0f})}};
	fixture.physics.DefineShape("crate", Solid({0.0f, 1.0f, 0.0f}, {3.0f, 1.0f, 3.0f}));
	fixture.Build();
	const entt::entity crate =
	    fixture.Add(Physics::BodyKind::Static, "crate", kRoom, {10.0, 0.0, 10.0});
	fixture.world.Registry().emplace<Ai::Blocks>(crate);
	const entt::entity person = fixture.Person({2.0, 0.0, 10.0});
	const glm::dvec3 covered{9.0, 0.0, 10.0};
	fixture.Send(person, covered);
	fixture.Run(12.0);
	CHECK(fixture.arrived.empty());
	REQUIRE(fixture.blocked.size() == 1);
	CHECK(fixture.blocked.front().second == Sim::MakeReason(Ai::Reason::NoWay));
	CHECK(fixture.Feet(person).x > 6.0);

	fixture.world.Registry().destroy(crate);
	CHECK(fixture.UntilArrived({person}, 8.0));
	CHECK(Across(fixture.Feet(person), covered) <= 0.5);
	CHECK(fixture.arrived == std::vector{person});
	CHECK(fixture.blocked.size() == 1);

	// No further off than it would arrive: there.
	const entt::entity beside =
	    fixture.Add(Physics::BodyKind::Static, "crate", kRoom, {6.7, 0.0, 10.0});
	fixture.world.Registry().emplace<Ai::Blocks>(beside);
	fixture.world.Registry().get<Sim::Transform>(person).position.x = 14.0;
	fixture.Send(person, {9.6, 0.0, 10.0});
	CHECK(fixture.UntilArrived({person}, 8.0));
}


TEST_CASE("Walking: two who meet in a doorway one wide get by each other")
{
	// Head on, wide enough for one: at 0.7 m two of 0.4 cannot pass.
	for (const float width : {0.7f, 0.9f, 1.2f})
		for (const double aside : {0.0, 0.05, -0.3})
		{
			CAPTURE(width);
			CAPTURE(aside);
			Fixture fixture{TwoRooms(width)};
			fixture.Build();
			const entt::entity one = fixture.Person({0.0, 0.0, -2.0});
			const entt::entity other = fixture.Person({aside, 0.0, 2.0});
			fixture.Send(one, {0.0, 0.0, 3.5});
			fixture.Send(other, {0.0, 0.0, -3.5});
			const std::optional<double> seconds = fixture.UntilArrived({one, other}, 30.0);
			CHECK(seconds);
			MESSAGE(width, " m, ", aside, " m aside: ", seconds.value_or(-1.0), " s");
			CHECK(fixture.blocked.empty());
		}

	// Five a side, through one door.
	Fixture fixture{TwoRooms(0.7f)};
	fixture.Build();
	std::vector<entt::entity> people;
	for (int index = 0; index < 10; ++index)
	{
		const double side = index % 2 == 0 ? 1.0 : -1.0;
		const double x = (0.9 * (index / 2)) - 1.8;
		people.push_back(fixture.Person({x, 0.0, 3.0 * side}));
		fixture.Send(people.back(), {-x, 0.0, -4.0 * side});
	}
	const std::optional<double> seconds = fixture.UntilArrived(people, 120.0);
	CHECK(seconds);
	MESSAGE("five a side through one door: ", seconds.value_or(-1.0), " s");
}


TEST_CASE("Walking: two in a corridor only one wide, the one makes way for the other")
{
	// 0.8 m wide and 12 long, a room at each end.
	const Place place{
	    Solid({0.0f, -0.25f, 0.0f}, {10.0f, 0.25f, 3.0f}),
	    Solid({0.0f, 1.0f, 1.7f}, {6.0f, 1.0f, 1.3f}), Solid({0.0f, 1.0f, -1.7f}, {6.0f, 1.0f, 1.3f})};
	Fixture fixture{place};
	fixture.Build();
	const entt::entity one = fixture.Person({-7.5, 0.0, 0.0});
	const entt::entity other = fixture.Person({7.5, 0.0, 0.0});
	fixture.Send(one, {8.5, 0.0, 0.0});
	fixture.Send(other, {-8.5, 0.0, 0.0});
	const std::optional<double> seconds = fixture.UntilArrived({one, other}, 90.0);
	CHECK(seconds);
	MESSAGE("a corridor one wide: ", seconds.value_or(-1.0), " s");

	// One standing in it is asked aside, and comes back.
	const entt::entity stands = fixture.Person({0.0, 0.0, 0.0});
	fixture.Send(stands, {0.0, 0.0, 0.0});
	fixture.Run(1.0);
	fixture.Send(one, {-8.5, 0.0, 2.0});
	CHECK(fixture.UntilArrived({one, stands}, 90.0));
	CHECK(Across(fixture.Feet(stands), {0.0, 0.0, 0.0}) < 0.6);
}


TEST_CASE("Walking: one off the mesh gets back onto it, or says it is blocked")
{
	Fixture fixture{CorridorAndLounge()};
	fixture.Build();

	// Put down on a table, whose top is no part of the mesh.
	const entt::entity high = fixture.Person({3.5, 0.75, 3.4});
	fixture.Send(high, {18.0, 0.0, -1.2});

	// Pushed off it, against a wall.
	const entt::entity pushed = fixture.Person({10.0, 0.0, 5.6});
	fixture.Send(pushed, {1.0, 0.0, 11.0});
	fixture.Run(1.0);
	fixture.world.Registry().get<Sim::Transform>(pushed).position = glm::dvec3{19.79, 0.87, 11.0};
	CHECK(fixture.UntilArrived({high, pushed}, 60.0));
	CHECK(fixture.blocked.empty());

	// Far off any of it: it says so, and goes once it is put back.
	const entt::entity lost = fixture.Person({10.0, 0.0, 5.6});
	fixture.world.Registry().get<Sim::Transform>(lost).position = glm::dvec3{60.0, 0.87, 0.0};
	fixture.Send(lost, {1.0, 0.0, -1.2});
	fixture.Run(2.0);
	REQUIRE(fixture.blocked.size() == 1);
	CHECK(fixture.blocked.front().first == lost);
	CHECK(fixture.blocked.front().second == Sim::MakeReason(Ai::Reason::OffMesh));
	fixture.world.Registry().get<Sim::Transform>(lost).position = glm::dvec3{10.0, 0.87, 5.6};
	CHECK(fixture.UntilArrived({lost}, 30.0));

	// One held where the mesh knows of nothing in the way says so too.
	const entt::entity held = fixture.Person({1.0, 0.0, -0.8});
	fixture.Add(Physics::BodyKind::Static, "door", kRoom, {2.0, 0.0, -0.8});
	const entt::entity across = fixture.Add(Physics::BodyKind::Static, "door", kRoom, {2.0, 0.0, -1.2});
	fixture.world.Registry().get<Sim::Transform>(across).orientation =
	    glm::angleAxis(glm::radians(90.0), glm::dvec3{0.0, 1.0, 0.0});
	fixture.Send(held, {9.0, 0.0, -1.2});
	fixture.Run(12.0);
	CHECK(
	    (fixture.Walk(held).state == WalkState::Arrived ||
	     fixture.blocked.back() == std::pair{held, Sim::MakeReason(Ai::Reason::InTheWay)}));
}


TEST_CASE("Walking: a place that is none is refused, and one that commands nothing")
{
	Fixture fixture{TwoRooms(1.0f)};
	fixture.Build();
	const entt::entity person = fixture.Person({0.0, 0.0, 2.0});
	const double nan = std::numeric_limits<double>::quiet_NaN();
	for (const glm::dvec3 &place :
	     {glm::dvec3{nan, 0.0, 0.0}, glm::dvec3{0.0, std::numeric_limits<double>::infinity(), 0.0},
	      glm::dvec3{1.0e300}, glm::dvec3{500.0, 0.0, 0.0}})
		fixture.Send(person, place);
	fixture.Step();
	REQUIRE(fixture.refused.size() == 4);
	for (const Sim::Reason &reason : fixture.refused)
		CHECK(reason == Sim::MakeReason(Ai::Reason::NotOnMesh));
	CHECK_FALSE(fixture.world.Registry().all_of<WalkTo>(person));

	const entt::entity none =
	    fixture.Add(Physics::BodyKind::Character, "person", kRoom, {1.0, 0.9, 2.0});
	fixture.Send(none, {0.0, 0.0, -2.0});
	fixture.Step();
	REQUIRE(fixture.refused.size() == 5);

	// Stopped, it stands.
	fixture.Send(person, {0.0, 0.0, -2.0});
	fixture.Run(1.0);
	fixture.world.Commands().Push(Ai::ClearWalk{{}, person});
	fixture.Run(0.5);
	const glm::dvec3 at = fixture.Feet(person);
	fixture.Run(1.0);
	CHECK(glm::distance(at, fixture.Feet(person)) < 0.01);
	CHECK(fixture.arrived.empty());
}


TEST_CASE("Walking: a link is the game's to take, and the walker goes on from its end")
{
	const Place place{
	    Solid({0.0f, -0.25f, 0.0f}, {5.0f, 0.25f, 5.0f}),
	    Solid({0.0f, 3.75f, 12.0f}, {5.0f, 0.25f, 5.0f})};
	Fixture fixture{place, {{{0.0, 0.0, 4.5}, {0.0, 4.0, 7.5}, "ladder", 6.0f, true}}};
	fixture.Build();
	const entt::entity person = fixture.Person({0.0, 0.0, 0.0});
	fixture.Send(person, {0.0, 4.0, 10.0});
	fixture.Run(6.0);
	REQUIRE(fixture.atLinks.size() == 1);
	CHECK(fixture.atLinks.front().walker == person);
	CHECK(fixture.atLinks.front().kind == "ladder");
	CHECK(fixture.Walk(person).state == WalkState::AtLink);
	CHECK(Across(fixture.Feet(person), {0.0, 0.0, 4.5}) < 0.3);
	fixture.world.Registry().get<Sim::Transform>(person).position =
	    fixture.atLinks.front().to + glm::dvec3{0.0, 0.87, 0.0};
	fixture.Send(person, {0.0, 4.0, 10.0});
	CHECK(fixture.UntilArrived({person}, 10.0));
}


TEST_CASE("Walking: on a deck that moves and turns, and blocked once it is gone")
{
	Fixture fixture{CorridorAndLounge()};
	const entt::entity deck = fixture.BuildDeck();
	const entt::entity person = fixture.Person({1.0, 0.0, -1.2}, deck, kSea);
	const entt::entity other = fixture.Person({16.0, 0.0, 9.6}, deck, kSea);
	fixture.Send(person, {16.0, 0.0, 9.6});
	fixture.Send(other, {1.0, 0.0, -1.2});
	CHECK(fixture.UntilArrived({person, other}, 60.0));
	const Sim::Transform &on = fixture.world.Registry().get<Sim::Transform>(deck);
	const glm::dvec3 feet = glm::conjugate(on.orientation) * (fixture.Feet(person) - on.position);
	CHECK(Across(feet, {16.0, 0.0, 9.6}) < 0.6);

	fixture.Send(person, {1.0, 0.0, -1.2});
	fixture.Run(1.0);
	fixture.world.Registry().destroy(deck);
	fixture.Run(1.0);
	REQUIRE(fixture.blocked.size() == 1);
	CHECK(fixture.blocked.front().second == Sim::MakeReason(Ai::Reason::DestinationGone));
}


TEST_CASE("Walking: the same to the bit on any number of threads, and saved on the way")
{
	// Twenty, two doors that shut and open, and one off the mesh.
	constexpr int kSteps = 1500;
	const auto play = [](Fixture &fixture, int from, int to)
	{
		for (int step = from; step < to; ++step)
		{
			entt::registry &registry = fixture.world.Registry();
			if (step == 180)
				fixture.Door(kNearDoor);
			if (step == 600)
				for (const entt::entity door : registry.view<Ai::Blocks>())
					registry.destroy(door);
			if (step == 700)
				fixture.Door(kFarDoor);
			fixture.Step();
		}
		return fixture.world.StateHash();
	};
	const auto start = [](Fixture &fixture, std::size_t workers)
	{
		fixture.world.SetWorkerThreads(workers);
		fixture.Build();
		Twenty(fixture);
		fixture.Send(fixture.Person({3.5, 0.75, 3.4}), {18.0, 0.0, -1.2});
	};
	Fixture one{CorridorAndLounge()};
	start(one, 0);
	const std::uint64_t hash = play(one, 0, kSteps);

	// Pinned over Debug and Release.
	CHECK(hash == 0x9f74dd09287c4a26ULL);

	Fixture eight{CorridorAndLounge()};
	start(eight, 7);
	CHECK(play(eight, 0, kSteps) == hash);

	for (const int saved : {100, 185, 601, 900})
	{
		CAPTURE(saved);
		Fixture first{CorridorAndLounge()};
		start(first, 0);
		play(first, 0, saved);
		Fixture loaded{CorridorAndLounge()};
		loaded.world.Load(first.world.Save());
		CHECK(loaded.world.StateHash() == first.world.StateHash());
		CHECK(play(loaded, saved, kSteps) == hash);
	}
}


TEST_CASE("Walking: a keeper walks the length of land it holds a piece or two of, saved on the way")
{
	const auto start = [](Fixture &fixture)
	{
		fixture.BuildLand();
		const entt::entity person = fixture.Person({4.0, 0.0, 16.0});
		fixture.world.Registry().get<Ai::Walker>(person).mesh = kLand;
		fixture.world.Registry().emplace<Physics::Keeper>(person, 4.0, 12.0);

		// Over ground that is not held, as none is yet.
		fixture.Send(person, {124.0, 0.0, 20.0});
		return person;
	};
	Fixture whole;
	const entt::entity person = start(whole);
	std::vector<std::uint64_t> hashes;
	std::vector<std::vector<std::byte>> saves;
	std::vector<std::size_t> changes;
	std::ptrdiff_t held = 0;
	std::ptrdiff_t most = 0;
	while (whole.arrived.empty() && hashes.size() < 9000)
	{
		saves.push_back(whole.world.Save());
		whole.Step();
		hashes.push_back(whole.world.StateHash());
		if (const std::ptrdiff_t now = whole.PiecesHeld(); now != std::exchange(held, now))
			changes.push_back(hashes.size() - 1);
		most = std::max(most, held);
	}
	MESSAGE(
	    "arrived after ", hashes.size(), " steps, and what is held changed ", changes.size(), " times");
	CHECK(whole.arrived == std::vector{person});
	CHECK(whole.blocked.empty());
	CHECK(whole.refused.empty());
	CHECK(most == 2);
	CHECK(changes.size() == 7);
	CHECK(Across(whole.Feet(person), {124.0, 0.0, 20.0}) < 0.5);

	// From just before and just after each change, and on through the next.
	for (const std::size_t change : changes)
		for (const std::size_t from : {change, change + 1})
		{
			CAPTURE(from);
			Fixture loaded;
			loaded.world.SetWorkerThreads(3);
			loaded.world.Load(saves[from]);
			std::size_t alike = 0;
			const std::size_t to = std::min(from + 1500, hashes.size());
			for (std::size_t step = from; step < to; ++step)
			{
				loaded.Step();
				alike += loaded.world.StateHash() == hashes[step] ? 1 : 0;
			}
			CHECK(alike == to - from);
		}
}


TEST_CASE("Walking: to the edge of what is held and no farther, and on once more is")
{
	Fixture fixture;
	fixture.BuildLand();
	const entt::entity keeper = fixture.Keep(10.0);
	const entt::entity person = fixture.Person({4.0, 0.0, 16.0});
	fixture.world.Registry().get<Ai::Walker>(person).mesh = kLand;
	fixture.Step();
	REQUIRE(fixture.PiecesHeld() == 1);

	// Past the edge by less than a walker looks for its mesh from, which is not to have arrived.
	fixture.Send(person, {34.0, 0.0, 16.0});
	fixture.Run(40.0);
	CHECK(fixture.arrived.empty());
	CHECK(fixture.refused.empty());
	CHECK(fixture.blocked.empty());

	// Put by there, its body's reach and a metre from ground that is not held.
	CHECK(fixture.world.Registry().all_of<Physics::Stopped>(person));
	CHECK(fixture.Feet(person).x > 30.0);
	CHECK(fixture.Feet(person).x < 32.0);
	const auto place = [&](double x)
	{ fixture.world.Registry().get<Sim::Transform>(keeper).position.x = x; };
	place(32.0);
	CHECK(fixture.UntilArrived({person}, 10.0));

	// On its way with nobody by, it waits, for longer than one held up does before it says so.
	fixture.Send(person, {60.0, 0.0, 16.0});
	fixture.Run(3.0);
	place(120.0);
	fixture.Run(1.0);
	REQUIRE(fixture.world.Registry().all_of<Physics::Stopped>(person));
	const glm::dvec3 waits = fixture.Feet(person);
	fixture.Run(20.0);
	CHECK(fixture.Feet(person) == waits);
	CHECK(fixture.blocked.empty());
	CHECK(fixture.Walk(person).state == WalkState::Going);
	place(40.0);
	CHECK(fixture.UntilArrived({person}, 30.0));
	CHECK(fixture.blocked.empty());

	// Off the land altogether is a place that is none, held or not.
	fixture.Send(person, {60.0, 0.0, 60.0});
	fixture.Step();
	CHECK(fixture.refused == std::vector{Sim::MakeReason(Ai::Reason::NotOnMesh)});
}


// Run by name: a hundred over open ground with walls, on ways of some 50 m, against a world of the same
// hundred standing.
TEST_CASE("Walking benchmark: a hundred walkers, ways of 50 m" * doctest::skip())
{
	Place place{Solid({0.0f, -0.25f, 0.0f}, {40.0f, 0.25f, 40.0f})};
	Math::Random random{11};
	for (int wall = 0; wall < 120; ++wall)
		place.push_back(Solid(
		    {random.Range(-38.0f, 38.0f), 1.0f, random.Range(-38.0f, 38.0f)},
		    {random.Range(0.3f, 3.0f), 1.0f, 0.15f}, random.Range(0.0f, 180.0f)));
	const auto run = [&](bool walk)
	{
		Fixture fixture{place};
		fixture.Build();
		Math::Random places{13};
		const auto draw = [&]
		{
			for (;;)
				if (const auto at = fixture.pMesh->Nearest(
				        {places.Range(-38.0f, 38.0f), 0.0, places.Range(-38.0f, 38.0f)}, 0.5))
					return at->point;
		};
		std::vector<entt::entity> people;
		for (int index = 0; index < 100; ++index)
			people.push_back(fixture.Person(draw()));
		const auto send = [&](entt::entity person)
		{
			glm::dvec3 to = draw();
			while (std::abs(Across(to, fixture.Feet(person)) - 45.0) > 8.0)
				to = draw();
			fixture.Send(person, to);
		};
		if (walk)
			for (const entt::entity person : people)
				send(person);
		fixture.Run(1.0);
		std::vector<double> times;
		for (int step = 0; step < 1200; ++step)
		{
			for (const entt::entity person : std::exchange(fixture.arrived, {}))
				send(person);
			const auto began = std::chrono::steady_clock::now();
			fixture.Step();
			times.push_back(
			    std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - began)
			        .count());
		}
		std::ranges::sort(times);
		return std::pair{
		    std::accumulate(times.begin(), times.end(), 0.0) / static_cast<double>(times.size()),
		    times[times.size() * 99 / 100]};
	};
	const auto [standing, standingWorst] = run(false);
	const auto [walking, walkingWorst] = run(true);
	MESSAGE(
	    "a step: standing ", standing, " ms, 99th ", standingWorst, "; walking ", walking, " ms, 99th ",
	    walkingWorst);
}
