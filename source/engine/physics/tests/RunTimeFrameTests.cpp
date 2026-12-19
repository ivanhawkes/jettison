#include <jettison/physics/PhysicsWorld.h>

#include "Fixture.h"

#include <jettison/physics/Components.h>
#include <jettison/reflect/Reflect.h>
#include <jettison/serialise/Archive.h>
#include <jettison/sim/SimWorld.h>
#include <jettison/sim/Snapshot.h>

#include <doctest/doctest.h>

#include <glm/gtc/quaternion.hpp>

#include <cstdint>
#include <format>
#include <memory>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

// Frames defined while the world runs, as a game of no star system has them: islands raised from the
// sea, each with its jetties, which drift along x, a jetty built on one later, and a boat moored at
// each on rails.
using namespace Jettison;
using namespace Jettison::PhysicsTests;

namespace
{
const std::uint64_t kNorth = Sim::FrameId("North");
const std::uint64_t kBay = Sim::FrameId("Bay");

// The game's record of an island: its jetties, "jetty 1" on.
struct Island
{
	std::uint32_t jetties{0};
};


std::string Jetty(std::uint32_t number)
{
	return std::format("jetty {}", number);
}


// Jetty n is n * 50 m along x, and the island drifts along x at 0.5 m/s.
class IslandModel final : public Physics::FrameModel
{
  public:
	explicit IslandModel(std::uint32_t jetties) : m_jetties{jetties}
	{
	}


	bool HasBody(std::string_view body) const override
	{
		return Number(body) != 0;
	}


	Sim::Transform BodyAt(std::string_view body, double simSeconds) const override
	{
		return {{50.0 * Number(body) + 0.5 * simSeconds, 0.0, 0.0}, glm::dquat{1.0, 0.0, 0.0, 0.0}};
	}

  private:
	std::uint32_t Number(std::string_view body) const
	{
		for (std::uint32_t number = 1; number <= m_jetties; ++number)
			if (body == Jetty(number))
				return number;
		return 0;
	}

	std::uint32_t m_jetties;
};


// A bay defined at start-up, with no jetties.
class EmptyBay final : public Physics::FrameModel
{
  public:
	bool HasBody(std::string_view /*body*/) const override
	{
		return false;
	}


	Sim::Transform BodyAt(std::string_view /*body*/, double /*simSeconds*/) const override
	{
		return {};
	}
};


std::unique_ptr<const Physics::FrameModel> MakeIsland(
    const entt::registry &registry, entt::entity holder)
{
	const auto *island = registry.try_get<Island>(holder);
	if (!island || island->jetties == 0)
		throw std::invalid_argument{"an island needs a jetty"};
	return std::make_unique<IslandModel>(island->jetties);
}


Physics::PhysicsWorld &Setup(Sim::SimWorld &world)
{
	PhysicsTests::Prepare(world);
	static const bool registered = []
	{
		Reflect::RegisterType<Island>("RunTimeFrameTests.Island")
		    .Field<&Island::jetties>("jetties", Reflect::Attribute::Saved);
		return true;
	}();
	(void)registered;
	Physics::PhysicsWorld &physics = Physics::PhysicsWorld::Attach(world);
	physics.DefineShape("boat", Box({2.0f, 1.0f, 4.0f}));
	physics.DefineFrame(kBay, std::make_unique<EmptyBay>());
	physics.AttachRunTimeFrames(world, MakeIsland);
	world.RegisterComponent<Island>();
	return physics;
}


// A kinematic boat moored on rails at the jetty.
entt::entity Moor(entt::registry &registry, std::uint64_t frame, std::uint32_t jetty)
{
	const entt::entity boat = registry.create();
	registry.emplace<Sim::Transform>(boat);
	registry.emplace<Sim::InFrame>(boat, frame);
	registry.emplace<Physics::OnRails>(boat, Physics::OnRails{Jetty(jetty)});
	Physics::Body body;
	body.kind = Physics::BodyKind::Kinematic;
	body.shape = "boat";
	registry.emplace<Physics::Body>(boat, body);
	return boat;
}
} // namespace


TEST_CASE("Physics: a frame defined while the world runs, a place added to it, saved and loaded")
{
	Sim::SimWorld world{kStep, 1};
	Physics::PhysicsWorld &physics = Setup(world);
	entt::registry &registry = world.Registry();
	Run(world, 1.0);
	const std::vector<std::byte> before = world.Save();
	CHECK_FALSE(physics.HasFrame(kNorth));

	// The frame, its jetties and its boats in one step.
	const entt::entity north = registry.create();
	registry.emplace<Physics::RunTimeFrame>(north, kNorth);
	registry.emplace<Island>(north, 2u);
	const entt::entity first = Moor(registry, kNorth, 1);
	const entt::entity second = Moor(registry, kNorth, 2);
	world.Step();
	CHECK(physics.HasFrame(kNorth));
	CHECK(physics.BodyCount(kNorth) == 2);
	const double end = world.Clock().Now();
	CHECK(registry.get<Sim::Transform>(first).position.x == doctest::Approx(50.0 + 0.5 * end));
	CHECK(registry.get<Sim::Transform>(second).position.x == doctest::Approx(100.0 + 0.5 * end));
	CHECK_THROWS_AS(physics.RailsPlace(kNorth, {Jetty(3)}, end), std::invalid_argument);

	// A jetty added: the model made again at the next revision, and a boat moored at it.
	registry.get<Island>(north).jetties = 3;
	++registry.get<Physics::RunTimeFrame>(north).revision;
	physics.MakeFrames(registry);
	CHECK(physics.RailsPlace(kNorth, {Jetty(3)}, end).position.x == doctest::Approx(150.0 + 0.5 * end));
	const entt::entity third = Moor(registry, kNorth, 3);
	Run(world, 1.0);
	CHECK(physics.BodyCount(kNorth) == 3);
	CHECK(
	    registry.get<Sim::Transform>(third).position.x ==
	    doctest::Approx(150.0 + 0.5 * world.Clock().Now()));

	// A load makes the save's frames, and drops those it does not have.
	const std::vector<std::byte> after = world.Save();
	Sim::SimWorld loaded{kStep, 2};
	const Physics::PhysicsWorld &restored = Setup(loaded);
	loaded.Load(after);
	CHECK(loaded.Save() == after);
	CHECK(restored.HasFrame(kNorth));
	Run(world, 1.0);
	Run(loaded, 1.0);
	CHECK(loaded.StateHash() == world.StateHash());
	loaded.Load(before);
	CHECK_FALSE(restored.HasFrame(kNorth));
	CHECK(loaded.Save() == before);
}


// Rails are checked as they change, not every step: what they are on, and the frame's model, each
// change between steps without the registry being told.
TEST_CASE("Physics: rails are checked again as they or their frame's model change")
{
	Sim::SimWorld world{kStep, 1};
	Setup(world);
	entt::registry &registry = world.Registry();
	const entt::entity north = registry.create();
	registry.emplace<Physics::RunTimeFrame>(north, kNorth);
	registry.emplace<Island>(north, 2u);
	const entt::entity boat = Moor(registry, kNorth, 1);
	world.Step();

	registry.get<Physics::OnRails>(boat).body = Jetty(2);
	world.Step();
	CHECK(
	    registry.get<Sim::Transform>(boat).position.x ==
	    doctest::Approx(100.0 + 0.5 * world.Clock().Now()));

	registry.get<Physics::OnRails>(boat).body = Jetty(3);
	const std::uint64_t before = world.StateHash();
	CHECK_THROWS_WITH_AS(
	    world.Step(), doctest::Contains("has no body 'jetty 3'"), std::invalid_argument);
	CHECK(world.StateHash() == before);

	registry.get<Island>(north).jetties = 3;
	++registry.get<Physics::RunTimeFrame>(north).revision;
	world.Step();
	CHECK(
	    registry.get<Sim::Transform>(boat).position.x ==
	    doctest::Approx(150.0 + 0.5 * world.Clock().Now()));

	registry.get<Island>(north).jetties = 2;
	++registry.get<Physics::RunTimeFrame>(north).revision;
	CHECK_THROWS_WITH_AS(
	    world.Step(), doctest::Contains("has no body 'jetty 3'"), std::invalid_argument);
}


TEST_CASE("Physics: a frame defined while the world runs is refused, changing nothing, unless whole")
{
	Sim::SimWorld world{kStep, 1};
	Physics::PhysicsWorld &physics = Setup(world);
	entt::registry &registry = world.Registry();
	CHECK_THROWS_AS(physics.AttachRunTimeFrames(world, MakeIsland), std::logic_error);
	const entt::entity north = registry.create();
	registry.emplace<Physics::RunTimeFrame>(north, kNorth);
	registry.emplace<Island>(north, 1u);
	physics.MakeFrames(registry);
	REQUIRE(physics.HasFrame(kNorth));

	SUBCASE("two of one frame, one of none and one the game's maker refuses")
	{
		const entt::entity other = registry.create();
		for (const Physics::RunTimeFrame &frame :
		     {Physics::RunTimeFrame{kNorth}, Physics::RunTimeFrame{Sim::kNoFrame},
		      Physics::RunTimeFrame{Sim::FrameId("South")}})
		{
			registry.emplace_or_replace<Physics::RunTimeFrame>(other, frame);
			CHECK_THROWS_AS(physics.MakeFrames(registry), std::invalid_argument);
			CHECK_THROWS_AS(world.Step(), std::invalid_argument);
			CHECK(physics.HasFrame(kNorth));
			CHECK_FALSE(physics.HasFrame(Sim::FrameId("South")));
		}

		// A save holding what the maker refuses does not load, and the world is as it was.
		const std::vector<std::byte> refused = world.Save();
		Sim::SimWorld loaded{kStep, 2};
		const Physics::PhysicsWorld &restored = Setup(loaded);
		CHECK_THROWS_AS(loaded.Load(refused), Serialise::FormatError);
		CHECK_FALSE(restored.HasFrame(kNorth));
	}
	SUBCASE("a frame defined at start-up answers with the model made while it is held")
	{
		CHECK_THROWS_AS(physics.RailsPlace(kBay, {Jetty(1)}, 0.0), std::invalid_argument);
		const entt::entity bay = registry.create();
		registry.emplace<Physics::RunTimeFrame>(bay, kBay);
		registry.emplace<Island>(bay, 1u);
		physics.MakeFrames(registry);
		CHECK(physics.RailsPlace(kBay, {Jetty(1)}, 0.0).position.x == 50.0);
		registry.destroy(bay);
		physics.MakeFrames(registry);
		CHECK(physics.HasFrame(kBay));
		CHECK_THROWS_AS(physics.RailsPlace(kBay, {Jetty(1)}, 0.0), std::invalid_argument);
	}
}


TEST_CASE(
    "Physics: a local frame whose body goes is refused while a body is in it, and goes with the last")
{
	Sim::SimWorld world{kStep, 1};
	Physics::PhysicsWorld &physics = Setup(world);
	entt::registry &registry = world.Registry();
	const entt::entity north = registry.create();
	registry.emplace<Physics::RunTimeFrame>(north, kNorth);
	registry.emplace<Island>(north, 2u);
	const entt::entity boat = Moor(registry, kNorth, 1);
	registry.emplace<Physics::LocalFrame>(boat, Jetty(2));
	Run(world, 0.1);

	SUBCASE("the place gone, the steps quiet")
	{
		registry.get<Island>(north).jetties = 1;
		++registry.get<Physics::RunTimeFrame>(north).revision;
		physics.MakeFrames(registry);
		const std::uint64_t before = world.StateHash();
		CHECK_THROWS_WITH_AS(
		    world.FastForward(1000), doctest::Contains("the local frame of 'jetty 2'"),
		    std::invalid_argument);
		CHECK(world.StateHash() == before);
		registry.get<Physics::LocalFrame>(boat).body = Jetty(1);
		world.Step();
		CHECK(physics.BodyCount(kNorth) == 1);
	}
	SUBCASE("the frame gone")
	{
		registry.remove<Physics::OnRails>(boat);
		world.Step();
		const glm::dvec3 place = registry.get<Sim::Transform>(boat).position;
		registry.destroy(north);
		physics.MakeFrames(registry);

		// Cast at a time the frame has no place for, it is where the last step left it.
		const auto hit = physics.CastRay(
		    kNorth, place + glm::dvec3{0.0, 20.0, 0.0}, {0.0, -1.0, 0.0}, 50.0, {.framesAt = 0.0});
		REQUIRE(hit);
		CHECK(hit->entity == boat);

		const std::uint64_t before = world.StateHash();
		CHECK_THROWS_WITH_AS(
		    world.Step(), doctest::Contains("the local frame of 'jetty 2'"), std::invalid_argument);
		CHECK(world.StateHash() == before);
		registry.destroy(boat);
		world.Step();
		CHECK(physics.BodyCount() == 0);
	}
}
