#include <jettison/physics/PhysicsWorld.h>

#include "Fixture.h"

#include <jettison/physics/Flight.h>
#include <jettison/physics/SnapshotPicker.h>
#include <jettison/serialise/Archive.h>
#include <jettison/sim/Predictor.h>
#include <jettison/sim/SimWorld.h>
#include <jettison/sim/Snapshot.h>

#include <doctest/doctest.h>

#include <glm/geometric.hpp>
#include <glm/gtc/quaternion.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <functional>
#include <limits>
#include <memory>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

// Physics as a game of no star system has it: a room with its own gravity and a lift, the game's
// frame model (Physics::FrameModel), and nothing of celestial's.
using namespace Jettison;
using namespace Jettison::PhysicsTests;
using Physics::Body;
using Physics::BodyKind;

namespace
{
const std::uint64_t kRoom = Sim::FrameId("Room");

// The lift's speed along x, from the room's origin at the start.
constexpr double kLiftSpeed = 2.0;

class Room final : public Physics::FrameModel
{
  public:
	bool HasBody(std::string_view body) const override
	{
		return body == "lift";
	}


	Sim::Transform BodyAt(std::string_view /*body*/, double simSeconds) const override
	{
		++placed;
		return {{kLiftSpeed * simSeconds, 0.0, 0.0}, glm::dquat{1.0, 0.0, 0.0, 0.0}};
	}


	std::function<glm::dvec3(const glm::dvec3 &)> GravityAt(double /*simSeconds*/) const override
	{
		return [](const glm::dvec3 &) { return kGravity; };
	}

	// How many times the lift has been placed.
	mutable int placed{0};
};


// A room with no bodies, whose gravity is the one given until a time, and then another.
class Tipped final : public Physics::FrameModel
{
  public:
	Tipped(const glm::dvec3 &first, double until, const glm::dvec3 &then)
	    : m_first{first}, m_until{until}, m_then{then}
	{
	}


	bool HasBody(std::string_view /*body*/) const override
	{
		return false;
	}


	Sim::Transform BodyAt(std::string_view /*body*/, double /*simSeconds*/) const override
	{
		return {};
	}


	std::function<glm::dvec3(const glm::dvec3 &)> GravityAt(double simSeconds) const override
	{
		return [gravity = simSeconds < m_until ? m_first : m_then](const glm::dvec3 &)
		{ return gravity; };
	}

  private:
	glm::dvec3 m_first;
	double m_until;
	glm::dvec3 m_then;
};


// A service of the game's whose state no longer loads.
class Refusing final : public Sim::WorldService
{
  public:
	void Save(Serialise::BinaryWriter & /*writer*/) const override
	{
	}


	std::any Prepare(
	    Serialise::BinaryReader &reader, const entt::registry & /*loaded*/,
	    std::span<const entt::meta_any> /*queued*/, double /*simSeconds*/) const override
	{
		reader.Fail("the rules have changed");
	}


	void Commit(std::any & /*prepared*/) noexcept override
	{
	}
};


struct Fixture
{
	explicit Fixture(const Physics::PhysicsSettings &settings = {}) : physics{Setup(world, settings)}
	{
	}


	static Physics::PhysicsWorld &Setup(Sim::SimWorld &world, const Physics::PhysicsSettings &settings)
	{
		PhysicsTests::Prepare(world);
		Physics::PhysicsWorld &physics = Physics::PhysicsWorld::Attach(world, settings);
		physics.DefineShape("floor", Box({20.0f, 0.5f, 20.0f}));
		physics.DefineShape("plate", Box({2.0f, 0.25f, 2.0f}));
		physics.DefineShape("crate", Box({1.0f, 1.0f, 1.0f}));
		physics.DefineFrame(kRoom, std::make_unique<Room>());
		return physics;
	}


	entt::entity Add(BodyKind kind, std::string shape, const glm::dvec3 &position)
	{
		entt::registry &registry = world.Registry();
		const entt::entity entity = registry.create();
		registry.emplace<Sim::Transform>(
		    entity, Sim::Transform{position, glm::dquat{1.0, 0.0, 0.0, 0.0}});
		registry.emplace<Sim::InFrame>(entity, kRoom);
		Body body;
		body.kind = kind;
		body.shape = std::move(shape);
		body.mass = kind == BodyKind::Dynamic ? 50.0f : 0.0f;
		registry.emplace<Body>(entity, body);
		return entity;
	}


	// A floor whose top is at y = 0, and two crates dropped onto it, one above the other.
	void Stack()
	{
		floor = Add(BodyKind::Static, "floor", {0.0, -0.5, 0.0});
		lower = Add(BodyKind::Dynamic, "crate", {0.0, 4.0, 0.0});
		upper = Add(BodyKind::Dynamic, "crate", {0.0, 8.0, 0.0});
	}


	void Run(double seconds)
	{
		PhysicsTests::Run(world, seconds);
	}


	const glm::dvec3 &Position(entt::entity entity) const
	{
		return world.Registry().get<Sim::Transform>(entity).position;
	}


	bool Touches(entt::entity first, entt::entity second) const
	{
		const std::vector<entt::entity> touching = physics.Touching(first);
		return std::ranges::find(touching, second) != touching.end();
	}

	Sim::SimWorld world{kStep, 1};
	Physics::PhysicsWorld &physics;
	entt::entity floor{entt::null};
	entt::entity lower{entt::null};
	entt::entity upper{entt::null};
};
} // namespace


TEST_CASE("Physics: crates fall in a room of the game's own gravity and stack on its floor")
{
	Fixture fixture;
	fixture.Stack();
	CHECK(fixture.physics.Gravity(kRoom, {3.0, 1.0, -2.0}, 0.0) == kGravity);
	CHECK(fixture.physics.Gravity(Sim::FrameId("Cellar"), {}, 0.0) == glm::dvec3{0.0});

	fixture.Run(4.0);
	CHECK(fixture.Position(fixture.lower).y == doctest::Approx(1.0).epsilon(0.02));
	CHECK(fixture.Position(fixture.upper).y == doctest::Approx(3.0).epsilon(0.02));
	CHECK(fixture.Touches(fixture.floor, fixture.lower));
	CHECK(fixture.Touches(fixture.lower, fixture.upper));
	CHECK_FALSE(fixture.Touches(fixture.floor, fixture.upper));
	CHECK(fixture.physics.Frames() == std::vector{kRoom});
}


TEST_CASE("Physics: a settled stack stays asleep under gravity until its support changes")
{
	Fixture fixture;
	fixture.Stack();
	fixture.Run(4.0);
	entt::registry &registry = fixture.world.Registry();
	const auto asleep = [&fixture]
	{ return fixture.physics.Asleep(fixture.lower) && fixture.physics.Asleep(fixture.upper); };
	for (int step = 0; step < 300; ++step)
	{
		REQUIRE(asleep());
		fixture.world.Step();
	}
	CHECK(fixture.Touches(fixture.floor, fixture.lower));
	CHECK(fixture.Touches(fixture.lower, fixture.upper));

	SUBCASE("removed")
	{
		registry.destroy(fixture.lower);
		fixture.Run(2.0);
		CHECK(fixture.Position(fixture.upper).y == doctest::Approx(1.0).epsilon(0.02));
		CHECK(fixture.Touches(fixture.floor, fixture.upper));
	}
	SUBCASE("a static one moved away")
	{
		registry.get<Sim::Transform>(fixture.floor).position.y -= 5.0;
		fixture.Run(3.0);
		CHECK(fixture.Position(fixture.lower).y == doctest::Approx(-4.0).epsilon(0.02));
		CHECK(fixture.Position(fixture.upper).y == doctest::Approx(-2.0).epsilon(0.02));
	}
	SUBCASE("a dynamic one put elsewhere")
	{
		registry.get<Sim::Transform>(fixture.lower).position.x += 10.0;
		fixture.Run(2.0);
		CHECK(fixture.Position(fixture.upper).y == doctest::Approx(1.0).epsilon(0.02));
	}
	SUBCASE("a static body made in it pushes it out")
	{
		fixture.Add(BodyKind::Static, "crate", {1.5, 1.0, 0.0});
		fixture.Run(1.0);
		CHECK(fixture.Position(fixture.lower).x < -0.4);
	}
	SUBCASE("a static body moved into it pushes it out")
	{
		const entt::entity wall = fixture.Add(BodyKind::Static, "crate", {15.0, 1.0, 0.0});
		fixture.world.Step();
		CHECK(asleep());
		registry.get<Sim::Transform>(wall).position.x = 1.5;
		fixture.Run(1.0);
		CHECK(fixture.Position(fixture.lower).x < -0.4);
	}
	SUBCASE("loaded, it settles where it was")
	{
		Fixture loaded;
		loaded.world.Load(fixture.world.Save());
		loaded.Run(2.0);
		CHECK(loaded.physics.Asleep(fixture.lower));
		CHECK(loaded.physics.Asleep(fixture.upper));
		CHECK(glm::distance(loaded.Position(fixture.upper), fixture.Position(fixture.upper)) < 1.0e-3);
	}
}


TEST_CASE("Physics: a sleeper is woken by gravity that changes, and one that nothing holds still falls")
{
	const std::uint64_t cellar = Sim::FrameId("Cellar");
	const auto add = [&](Fixture &fixture, BodyKind kind, std::string shape, const glm::dvec3 &at)
	{
		const entt::entity entity = fixture.Add(kind, std::move(shape), at);
		fixture.world.Registry().get<Sim::InFrame>(entity).frame = cellar;
		return entity;
	};
	SUBCASE("gravity tips over")
	{
		Fixture fixture;
		fixture.physics.DefineFrame(
		    cellar, std::make_unique<Tipped>(kGravity, 3.0, glm::dvec3{9.81, 0.0, 0.0}));
		add(fixture, BodyKind::Static, "floor", {0.0, -0.5, 0.0});
		const entt::entity crate = add(fixture, BodyKind::Dynamic, "crate", {0.0, 1.0, 0.0});
		fixture.Run(2.9);
		CHECK(fixture.physics.Asleep(crate));
		fixture.Run(1.1);
		CHECK(fixture.Position(crate).x > 4.0);
	}
	SUBCASE("a pull too weak to tell falling from resting")
	{
		const glm::dvec3 weak{0.0, -0.1, 0.0};
		Fixture fixture;
		fixture.physics.DefineFrame(cellar, std::make_unique<Tipped>(weak, 0.0, weak));
		const entt::entity crate = add(fixture, BodyKind::Dynamic, "crate", {0.0, 0.0, 0.0});
		fixture.Run(10.0);
		CHECK(fixture.Position(crate).y < -0.1);
	}
	SUBCASE("with no gravity, a support moved away no longer touches")
	{
		Fixture fixture;
		const entt::entity floor = add(fixture, BodyKind::Static, "floor", {0.0, -0.5, 0.0});
		const entt::entity crate = add(fixture, BodyKind::Dynamic, "crate", {0.0, 1.0, 0.0});
		fixture.Run(2.0);
		REQUIRE(fixture.physics.Asleep(crate));
		REQUIRE(fixture.Touches(floor, crate));
		fixture.world.Registry().get<Sim::Transform>(floor).position.y -= 10.0;
		fixture.world.Step();
		CHECK_FALSE(fixture.Touches(floor, crate));
		REQUIRE(fixture.physics.Contacts().size() == 1);
		CHECK(fixture.physics.Contacts().front().phase == Physics::ContactPhase::Ended);
	}
}


TEST_CASE("Physics: a heap that sleeps and is woken is the same on one thread as on several")
{
	const auto run = [](std::uint32_t threads)
	{
		Fixture fixture{Physics::PhysicsSettings{.threads = threads}};
		const entt::entity floor = fixture.Add(BodyKind::Static, "floor", {0.0, -0.5, 0.0});
		std::vector<entt::entity> crates;
		for (int x = 0; x < 5; ++x)
			for (int y = 0; y < 3; ++y)
				for (int z = 0; z < 5; ++z)
					crates.push_back(fixture.Add(
					    BodyKind::Dynamic, "crate",
					    {x * 3.0 - 6.0 + y * 0.4, 1.0 + y * 2.0, z * 3.0 - 6.0}));
		std::vector<std::uint64_t> hashes;
		const auto step = [&](int steps)
		{
			for (int index = 0; index < steps; ++index)
			{
				fixture.world.Step();
				hashes.push_back(fixture.world.StateHash());
			}
		};
		step(240);
		const auto slept = std::ranges::count_if(
		    crates, [&](entt::entity crate) { return fixture.physics.Asleep(crate); });
		fixture.world.Registry().destroy(crates.front());
		step(60);
		fixture.world.Registry().get<Sim::Transform>(floor).position.y -= 1.0;
		step(60);
		return std::pair{hashes, slept};
	};
	const auto alone = run(0);
	CHECK(alone.second > 60);
	for (const std::uint32_t threads : {1u, 3u, 8u})
		CHECK(run(threads) == alone);
}


TEST_CASE("Physics: a plate on the room's rails carries a crate in its local frame with the lift")
{
	Fixture fixture;
	entt::registry &registry = fixture.world.Registry();
	const entt::entity floor = fixture.Add(BodyKind::Static, "floor", {0.0, -10.0, 0.0});
	const entt::entity plate = fixture.Add(BodyKind::Kinematic, "plate", {0.0, 0.0, 0.0});
	registry.emplace<Physics::OnRails>(plate, "lift");
	registry.emplace<Physics::LocalFrame>(plate, "lift");
	const entt::entity crate = fixture.Add(BodyKind::Dynamic, "crate", {0.0, 1.3, 0.0});
	registry.emplace<Physics::LocalFrame>(crate, "lift");

	fixture.Run(2.0);
	CHECK(fixture.Position(plate).x == doctest::Approx(kLiftSpeed * 2.0));
	CHECK(fixture.Position(crate).x == doctest::Approx(kLiftSpeed * 2.0).epsilon(0.01));
	CHECK(fixture.Position(crate).y == doctest::Approx(1.25).epsilon(0.02));
	CHECK(fixture.Touches(plate, crate));
	CHECK(fixture.Position(floor).x == 0.0);

	// The room's own and the lift's.
	CHECK(fixture.physics.FrameCount(kRoom) == 2);
	CHECK(
	    fixture.physics.RailsPlace(kRoom, {"lift", {0.0, 1.0, 0.0}, {}}, 3.0).position ==
	    glm::dvec3{kLiftSpeed * 3.0, 1.0, 0.0});
	CHECK(fixture.physics.FrameOrigin(kRoom, "lift", 3.0) == glm::dvec3{kLiftSpeed * 3.0, 0.0, 0.0});
	CHECK(fixture.physics.FrameOrigin(kRoom, "", 3.0) == glm::dvec3{0.0});
}


TEST_CASE("Physics: a clock put elsewhere has the lift and its frame there, the crate riding it still")
{
	Fixture fixture;
	entt::registry &registry = fixture.world.Registry();
	(void)fixture.Add(BodyKind::Static, "floor", {0.0, -10.0, 0.0});
	const entt::entity plate = fixture.Add(BodyKind::Kinematic, "plate", {0.0, 0.0, 0.0});
	registry.emplace<Physics::OnRails>(plate, "lift");
	registry.emplace<Physics::LocalFrame>(plate, "lift");
	const entt::entity crate = fixture.Add(BodyKind::Dynamic, "crate", {0.0, 1.3, 0.0});
	registry.emplace<Physics::LocalFrame>(crate, "lift");
	fixture.Run(12.0);
	const glm::dvec3 riding = fixture.Position(crate) - fixture.Position(plate);

	// Back ten seconds, as a client that ran too far ahead joins its server again, then on ten.
	for (const std::int64_t by : {-600, 600})
	{
		fixture.world.StartAt(
		    static_cast<std::uint64_t>(static_cast<std::int64_t>(fixture.world.Clock().Step()) + by));
		fixture.world.Step();
		CHECK(fixture.Position(plate).x == doctest::Approx(kLiftSpeed * fixture.world.Clock().Now()));
		CHECK(glm::distance(fixture.Position(crate) - fixture.Position(plate), riding) < 0.01);
		fixture.Run(0.5);
		CHECK(glm::distance(fixture.Position(crate) - fixture.Position(plate), riding) < 0.01);
	}
}


TEST_CASE(
    "Physics: a save taken as the clock is put elsewhere loads, and the first step there is corrected")
{
	Fixture fixture;
	entt::registry &registry = fixture.world.Registry();
	const entt::entity plate = fixture.Add(BodyKind::Kinematic, "plate", {0.0, 0.0, 0.0});
	registry.emplace<Physics::OnRails>(plate, "lift");
	registry.emplace<Physics::LocalFrame>(plate, "lift");
	const entt::entity crate = fixture.Add(BodyKind::Dynamic, "crate", {0.0, 1.3, 0.0});
	registry.emplace<Physics::LocalFrame>(crate, "lift");
	fixture.Run(12.0);
	for (const std::int64_t by : {-600, 600})
	{
		CAPTURE(by);
		const glm::dvec3 riding = fixture.Position(crate) - fixture.Position(plate);
		fixture.world.StartAt(
		    static_cast<std::uint64_t>(static_cast<std::int64_t>(fixture.world.Clock().Step()) + by));
		CHECK(fixture.physics.PlacedAt() == fixture.world.Clock().Now());
		CHECK(fixture.Position(plate).x == doctest::Approx(kLiftSpeed * fixture.world.Clock().Now()));
		CHECK(glm::distance(fixture.Position(crate) - fixture.Position(plate), riding) < 1.0e-9);
		Fixture loaded;
		loaded.world.Load(fixture.world.Save());

		Sim::Predictor predictor{fixture.world};
		const std::uint64_t joined = fixture.world.Clock().Step();
		predictor.Step();
		loaded.world.Step();
		CHECK(glm::distance(loaded.Position(crate), fixture.Position(crate)) < 1.0e-4);
		CHECK(predictor.Correct(joined, [](Sim::SimWorld &) {}) == 1);
		CHECK(glm::distance(fixture.Position(crate) - fixture.Position(plate), riding) < 0.01);
	}
}


TEST_CASE("Physics: a kinematic body whose velocity the game takes away is given it again")
{
	Fixture kept;
	Fixture taken;
	for (Fixture *pFixture : {&kept, &taken})
	{
		const entt::entity plate = pFixture->Add(BodyKind::Kinematic, "plate", {0.0, 0.0, 0.0});
		pFixture->world.Registry().emplace<Physics::OnRails>(plate, "lift");
		pFixture->Run(0.1);
		pFixture->floor = plate;
	}
	taken.world.Registry().remove<Physics::Velocity>(taken.floor);
	kept.world.Step();
	taken.world.Step();
	CHECK(taken.world.Save() == kept.world.Save());

	// Passed over, as stepped.
	taken.world.Registry().remove<Physics::Velocity>(taken.floor);
	CHECK(taken.world.FastForward(taken.world.Clock().Step() + 10) == 10);
	kept.Run(10 * kStep);
	CHECK(taken.world.Save() == kept.world.Save());
}


TEST_CASE("Physics: every ray passes a mesh's back, the cursor's and a shape's alone as a command's")
{
	Fixture fixture;
	fixture.world.ShowInSnapshots<Body>();
	Physics::ShapeDefinition panel;
	panel.kind = Physics::ShapeKind::Mesh;
	panel.vertices = {
	    {0.0f, -2.0f, -2.0f}, {0.0f, 2.0f, -2.0f}, {0.0f, 2.0f, 2.0f}, {0.0f, -2.0f, 2.0f}};
	panel.indices = {0, 2, 1, 0, 3, 2};
	fixture.physics.DefineShape("panel", panel);
	const entt::entity front = fixture.Add(BodyKind::Static, "panel", {0.0, 0.0, 0.0});
	const entt::entity beyond = fixture.Add(BodyKind::Static, "crate", {-5.0, 0.0, 0.0});
	fixture.world.Step();
	const Sim::Snapshot snapshot = Sim::Capture(fixture.world);
	const Physics::SnapshotPicker picker{fixture.physics};

	const auto hits = [&](const glm::dvec3 &from, const glm::dvec3 &along)
	{
		return std::array{
		    fixture.physics.CastRay(kRoom, from, along, 50.0),
		    picker.CastRay(snapshot, snapshot, 1.0, kRoom, from, along, 50.0)};
	};
	for (const std::optional<Physics::CastHit> &hit : hits({-3.0, 0.5, 0.0}, {1.0, 0.0, 0.0}))
	{
		REQUIRE(hit);
		CHECK(hit->entity == front);
		CHECK(hit->distance == doctest::Approx(3.0));
	}
	for (const std::optional<Physics::CastHit> &hit : hits({3.0, 0.5, 0.0}, {-1.0, 0.0, 0.0}))
	{
		REQUIRE(hit);
		CHECK(hit->entity == beyond);
		CHECK(hit->distance == doctest::Approx(7.0));
	}
	CHECK(fixture.physics.CastRayOnShape("panel", {-3.0, 0.5, 0.0}, {1.0, 0.0, 0.0}, 50.0));
	CHECK_FALSE(fixture.physics.CastRayOnShape("panel", {3.0, 0.5, 0.0}, {-1.0, 0.0, 0.0}, 50.0));
}


TEST_CASE("Physics: a load keeps the gaps bodies left, so the next made take the same identifiers")
{
	Fixture fixture;
	std::array<entt::entity, 6> crates{};
	for (std::size_t index = 0; index < crates.size(); ++index)
		crates[index] =
		    fixture.Add(BodyKind::Static, "crate", {static_cast<double>(index) * 5.0, 0.0, 0.0});
	fixture.world.Step();
	for (const std::size_t index : {1u, 4u})
		fixture.world.Registry().destroy(crates[index]);
	fixture.world.Step();
	Fixture loaded;
	loaded.world.Load(fixture.world.Save());
	for (Fixture *pFixture : {&fixture, &loaded})
	{
		for (const double x : {-5.0, -10.0, -15.0})
			pFixture->Add(BodyKind::Static, "crate", {x, 0.0, 0.0});
		pFixture->world.Step();
	}
	CHECK(loaded.world.Save() == fixture.world.Save());
}


TEST_CASE("Physics: a body is placed once a step, however many entities ride on it")
{
	Fixture fixture;
	auto pHall = std::make_unique<Room>();
	const Room &hall = *pHall;
	const std::uint64_t kHall = Sim::FrameId("Hall");
	fixture.physics.DefineFrame(kHall, std::move(pHall));
	entt::registry &registry = fixture.world.Registry();
	std::vector<entt::entity> plates;
	for (const double x : {-5.0, 0.0, 5.0})
	{
		plates.push_back(fixture.Add(BodyKind::Kinematic, "plate", {x, 0.0, 0.0}));
		registry.get<Sim::InFrame>(plates.back()).frame = kHall;
		registry.emplace<Physics::OnRails>(
		    plates.back(), Physics::OnRails{.body = "lift", .offset = {x, 0.0, 0.0}});
	}
	fixture.world.Step();

	const int before = hall.placed;
	fixture.world.Step();
	CHECK(hall.placed - before == 1);
	CHECK(fixture.Position(plates[2]) == glm::dvec3{5.0 + kLiftSpeed * 2.0 * kStep, 0.0, 0.0});
}


TEST_CASE(
    "Physics: a refused step or load leaves the rails, and when they are placed for, as they were")
{
	Fixture fixture;
	fixture.physics.DefineShape("barrel", Box({0.5f, 1.0f, 0.5f}));
	entt::registry &registry = fixture.world.Registry();
	const entt::entity plate = fixture.Add(BodyKind::Kinematic, "plate", {0.0, 0.0, 0.0});
	registry.emplace<Physics::OnRails>(plate, "lift");
	const entt::entity barrel = fixture.Add(BodyKind::Dynamic, "barrel", {0.0, 5.0, 0.0});
	fixture.world.Step();
	const std::vector<std::byte> before = fixture.world.Save();
	const std::optional<double> placed = fixture.physics.PlacedAt();
	REQUIRE(placed);

	// A body the game turned by no rotation, then one it can make nothing of.
	const glm::dquat turn = registry.get<Sim::Transform>(barrel).orientation;
	registry.get<Sim::Transform>(barrel).orientation = glm::dquat{0.0, 0.0, 0.0, 0.0};
	CHECK_THROWS_AS(fixture.world.Step(), std::invalid_argument);
	registry.get<Sim::Transform>(barrel).orientation = turn;
	CHECK(fixture.world.Save() == before);
	CHECK(fixture.physics.PlacedAt() == placed);
	registry.get<Body>(barrel).shape = "phantom";
	CHECK_THROWS_AS(fixture.world.Step(), std::invalid_argument);
	registry.get<Body>(barrel).shape = "barrel";
	CHECK(fixture.world.Save() == before);
	CHECK(fixture.physics.PlacedAt() == placed);

	// A save naming a shape the world does not have.
	Fixture other;
	other.world.Step();
	const std::optional<double> otherPlaced = other.physics.PlacedAt();
	REQUIRE(otherPlaced);
	CHECK_THROWS_AS(other.world.Load(before), Serialise::FormatError);
	CHECK(other.physics.PlacedAt() == otherPlaced);

	// One it loads is placed for its Now.
	fixture.world.Load(before);
	CHECK_FALSE(fixture.physics.PlacedAt());

	// A save that fits physics, and is refused by a service after it.
	fixture.world.AddService("ledger", std::make_unique<Refusing>());
	fixture.world.Step();
	const std::optional<double> again = fixture.physics.PlacedAt();
	REQUIRE(again);
	CHECK_THROWS_WITH_AS(
	    fixture.world.Load(fixture.world.Save()), doctest::Contains("the rules have changed"),
	    Serialise::FormatError);
	CHECK(fixture.physics.PlacedAt() == again);
}


TEST_CASE("Physics: a frame's model is defined once, and rails it has no body for are refused")
{
	Fixture fixture;
	CHECK(fixture.physics.HasFrame(kRoom));
	CHECK_FALSE(fixture.physics.HasFrame(Sim::FrameId("Cellar")));
	CHECK_THROWS_WITH_AS(
	    fixture.physics.DefineFrame(kRoom, std::make_unique<Room>()),
	    doctest::Contains("is already defined"), std::invalid_argument);
	CHECK_THROWS_WITH_AS(
	    fixture.physics.DefineFrame(Sim::FrameId("Cellar"), nullptr),
	    doctest::Contains("is defined as nothing"), std::invalid_argument);
	CHECK_THROWS_WITH_AS(
	    (void)fixture.physics.RailsPlace(Sim::FrameId("Cellar"), {"lift", {}, {}}, 0.0),
	    doctest::Contains("is not defined"), std::invalid_argument);

	const entt::entity stairs = fixture.Add(BodyKind::Kinematic, "plate", {0.0, 0.0, 0.0});
	fixture.world.Registry().emplace<Physics::OnRails>(stairs, "stairs");
	const std::uint64_t before = fixture.world.StateHash();
	CHECK_THROWS_WITH_AS(
	    fixture.world.Step(), doctest::Contains("has no body 'stairs'"), std::invalid_argument);
	CHECK(fixture.world.StateHash() == before);
}


// A turntable 1 km along x, drifting at 1 m/s and turning at half a radian a second, as a gate's ring
// turns after its planet; no gravity.
const std::uint64_t kCarousel = Sim::FrameId("Carousel");

class Carousel final : public Physics::FrameModel
{
  public:
	bool HasBody(std::string_view body) const override
	{
		return body == "turntable";
	}


	Sim::Transform BodyAt(std::string_view /*body*/, double simSeconds) const override
	{
		return {
		    {1000.0 + simSeconds, 0.0, 0.0},
		    glm::angleAxis(0.5 * simSeconds, glm::dvec3{0.0, 1.0, 0.0})};
	}
};


// A plate on the lift and a sensor on the turntable, each in its body's local frame, and a floor.
void Furnish(Fixture &fixture)
{
	fixture.physics.DefineFrame(kCarousel, std::make_unique<Carousel>());
	entt::registry &registry = fixture.world.Registry();
	fixture.floor = fixture.Add(BodyKind::Static, "floor", {0.0, -0.5, 0.0});
	const entt::entity plate = fixture.Add(BodyKind::Kinematic, "plate", {0.0, 0.0, 0.0});
	registry.emplace<Physics::OnRails>(
	    plate, Physics::OnRails{.body = "lift", .offset = {3.0, 1.0, 0.0}});
	registry.emplace<Physics::LocalFrame>(plate, "lift");
	const entt::entity ring = registry.create();
	const Physics::OnRails rails{.body = "turntable", .offset = {5.0, 0.0, 0.0}};
	registry.emplace<Sim::Transform>(ring, fixture.physics.RailsPlace(kCarousel, rails, 0.0));
	registry.emplace<Sim::InFrame>(ring, kCarousel);
	registry.emplace<Body>(ring, Body{.kind = BodyKind::Kinematic, .shape = "crate", .sensor = true});
	registry.emplace<Physics::OnRails>(ring, rails);
	registry.emplace<Physics::LocalFrame>(ring, "turntable");

	// A static body the lift's rails carry in the room's own frame: placed by each step, and by a skip.
	const entt::entity shelf = fixture.Add(BodyKind::Static, "plate", {0.0, 0.0, 0.0});
	registry.emplace<Physics::OnRails>(
	    shelf, Physics::OnRails{.body = "lift", .offset = {0.0, 3.0, 0.0}});
}


TEST_CASE("Physics: steps with nothing dynamic are passed over to the state stepping them leaves")
{
	Fixture forwarded;
	Fixture stepped;
	Furnish(forwarded);
	Furnish(stepped);

	// Three steps to rest (a body made, then two with nothing awake), then the rest in one.
	constexpr std::uint64_t kEnd = 20000;
	std::vector<std::uint64_t> advanced;
	while (forwarded.world.Clock().Step() < kEnd)
	{
		advanced.push_back(forwarded.world.FastForward(kEnd));
		while (stepped.world.Clock().Step() < forwarded.world.Clock().Step())
			stepped.world.Step();
		REQUIRE(forwarded.world.Save() == stepped.world.Save());
	}
	CHECK(advanced == std::vector<std::uint64_t>{1, 1, 1, kEnd - 3});

	// What a cast meets is where stepping left it: the shelf, 2 m/s along with the lift.
	const auto shelfHit = [](const Fixture &fixture)
	{
		const glm::dvec3 lift{kLiftSpeed * fixture.world.Clock().Now(), 3.0, 0.0};
		return fixture.physics.CastRay(
		    kRoom, lift + glm::dvec3{0.0, 10.0, 0.0}, {0.0, -1.0, 0.0}, 20.0);
	};
	REQUIRE(shelfHit(forwarded));
	CHECK(shelfHit(forwarded)->distance == shelfHit(stepped)->distance);

	// Held, the turntable's sensor still turns with it, as its velocity says.
	entt::entity ring = entt::null;
	for (const auto [entity, local] :
	     forwarded.world.Registry().view<const Physics::LocalFrame>().each())
		if (local.body == "turntable")
			ring = entity;
	CHECK(
	    glm::length(forwarded.world.Registry().get<Physics::Velocity>(ring).angular) ==
	    doctest::Approx(0.5));

	// Something dynamic in each frame: a crate falling onto the lift's plate, and one through the
	// sensor. Stepped from there, both worlds go on alike, and nothing is passed over meanwhile.
	for (Fixture *fixture : {&forwarded, &stepped})
	{
		entt::registry &registry = fixture->world.Registry();
		const entt::entity crate = fixture->Add(BodyKind::Dynamic, "crate", {0.0, 6.0, 0.0});
		registry.emplace<Physics::LocalFrame>(crate, "lift");
		const entt::entity through = registry.create();
		registry.emplace<Sim::Transform>(
		    through, Sim::Transform{
		                 fixture->physics
		                     .RailsPlace(
		                         kCarousel, {.body = "turntable", .offset = {5.0, 4.0, 0.0}},
		                         fixture->world.Clock().Now())
		                     .position,
		                 glm::dquat{1.0, 0.0, 0.0, 0.0}});
		registry.emplace<Sim::InFrame>(through, kCarousel);
		registry.emplace<Physics::LocalFrame>(through, "turntable");
		registry.emplace<Physics::Velocity>(through, Physics::Velocity{.linear = {0.0f, -5.0f, 0.0f}});
		registry.emplace<Body>(
		    through, Body{.kind = BodyKind::Dynamic, .shape = "crate", .mass = 50.0f});
	}
	bool sensed = false;
	for (int step = 0; step < 240; ++step)
	{
		CHECK(forwarded.world.FastForward(kEnd + 1000) == 1);
		stepped.world.Step();
		sensed = sensed || std::ranges::any_of(
		                       forwarded.physics.Contacts(),
		                       [&](const Physics::ContactEvent &contact) { return contact.sensor; });
	}
	CHECK(forwarded.world.Save() == stepped.world.Save());
	CHECK(sensed);
}


TEST_CASE("Physics: a place on rails moves as a kinematic body on them is given its velocity")
{
	Fixture fixture;
	Furnish(fixture);
	fixture.Run(1.0);
	const Physics::OnRails rails{.body = "turntable", .offset = {5.0, 0.0, 0.0}};
	const double now = fixture.world.Clock().Now();

	// Across at the turntable's half a radian a second, 5 m out, relative to its own local frame; the
	// sensor on those rails was given the same over the step just gone.
	const Physics::Velocity velocity =
	    fixture.physics.RailsVelocity(kCarousel, rails, "turntable", now - kStep, kStep);
	CHECK(glm::length(velocity.linear) == doctest::Approx(2.5).epsilon(1.0e-4));
	CHECK(velocity.angular.y == doctest::Approx(0.5));
	entt::registry &registry = fixture.world.Registry();
	for (const auto [entity, onRails, moving] :
	     registry.view<const Physics::OnRails, const Physics::Velocity>().each())
		if (onRails.body == "turntable")
			CHECK(glm::distance(moving.linear, velocity.linear) < 1.0e-4f);

	// Relative to the frame's own, it drifts with the turntable too; and a place on a body that does
	// not turn is still in that body's local frame, to the bit.
	CHECK(
	    fixture.physics.RailsVelocity(kCarousel, rails, "", now - kStep, kStep).linear.x ==
	    doctest::Approx(1.0 + velocity.linear.x).epsilon(1.0e-3));
	CHECK(
	    fixture.physics.RailsVelocity(
	        kRoom, {.body = "lift", .offset = {3.0, 1.0, 0.0}}, "lift", now, kStep) ==
	    Physics::Velocity{});
}


TEST_CASE("Physics: rails changed after the physics step are a step to run, not to pass over")
{
	Fixture forwarded;
	Fixture stepped;
	for (Fixture *fixture : {&forwarded, &stepped})
	{
		Furnish(*fixture);

		// A game's system after physics moves the plate along the lift's rails at step 5.
		Sim::SimWorld &world = fixture->world;
		world.RegisterSystem(
		    {"shift",
		     Ecs::TickPhase::Simulation,
		     Ecs::Access::Of<>().Writing<Physics::OnRails>(),
		     {std::string{Physics::PhysicsWorld::kSystemName}},
		     [&world](entt::registry &registry, double)
		     {
			     if (world.Clock().Step() == 5)
				     for (const auto [entity, rails, local] :
				          registry.view<Physics::OnRails, const Physics::LocalFrame>().each())
					     if (local.body == "lift")
						     rails.offset.x += 10.0;
		     }},
		    {.next = [](const Sim::SimWorld &target)
		     {
			     return target.Clock().Step() <= 5 ? std::uint64_t{5}
			                                       : std::numeric_limits<std::uint64_t>::max();
		     }});
	}
	for (int step = 0; step < 6; ++step)
	{
		forwarded.world.FastForward(6);
		while (stepped.world.Clock().Step() < forwarded.world.Clock().Step())
			stepped.world.Step();
	}
	REQUIRE(forwarded.world.Clock().Step() == 6);

	// The step after the change places the plate by its new rails, its velocity the jump's; then the
	// lift's rails carry it, quiet again.
	CHECK(forwarded.world.FastForward(1000) == 1);
	stepped.world.Step();
	CHECK(forwarded.world.Save() == stepped.world.Save());
	CHECK(forwarded.world.FastForward(1000) > 1);
	while (stepped.world.Clock().Step() < forwarded.world.Clock().Step())
		stepped.world.Step();
	CHECK(forwarded.world.Save() == stepped.world.Save());
}


TEST_CASE("Physics: flight's change to a kinematic body in no frame is a step to run, not to pass over")
{
	Fixture forwarded;
	Fixture stepped;
	for (Fixture *fixture : {&forwarded, &stepped})
	{
		entt::registry &registry = fixture->world.Registry();
		const entt::entity ship = fixture->Add(BodyKind::Kinematic, "crate", {0.0, 0.0, 0.0});
		registry.get<Sim::InFrame>(ship).frame = Sim::kNoFrame;
		registry.emplace<Physics::Velocity>(ship);
		registry.emplace<Physics::Handling>(ship);
		registry.emplace<Physics::FlightControls>(
		    ship, Physics::FlightControls{.linear = {1.0f, 0.0f, 0.0f}, .assist = false});
	}
	for (int call = 0; call < 20; ++call)
	{
		CHECK(forwarded.world.FastForward(1000) == 1);
		stepped.world.Step();
	}
	CHECK(forwarded.world.Save() == stepped.world.Save());
}


TEST_CASE("Physics: a ship flown against a reference on rails is flown every step")
{
	Fixture forwarded;
	Fixture stepped;
	for (Fixture *fixture : {&forwarded, &stepped})
	{
		Furnish(*fixture);
		Sim::SimWorld &world = fixture->world;
		entt::registry &registry = world.Registry();

		// Held to the carousel's turning sensor, whose velocity turns with it: flown, with no body.
		entt::entity ring = entt::null;
		for (const auto [entity, local] : registry.view<const Physics::LocalFrame>().each())
			if (local.body == "turntable")
				ring = entity;
		const entt::entity ship = registry.create();
		registry.emplace<Sim::Transform>(ship);
		registry.emplace<Physics::Velocity>(ship);
		registry.emplace<Physics::Handling>(ship);
		registry.emplace<Physics::FlightControls>(ship, Physics::FlightControls{.reference = ring});

		// Its velocity the ring's at step 5, after physics: at that moment the flight model would
		// change nothing, but the ring's goes on turning.
		world.RegisterSystem(
		    {"match",
		     Ecs::TickPhase::Simulation,
		     Ecs::Access::Of<>().Writing<Physics::Velocity>(),
		     {std::string{Physics::PhysicsWorld::kSystemName}},
		     [&world, ship, ring](entt::registry &target, double)
		     {
			     if (world.Clock().Step() == 5)
				     target.get<Physics::Velocity>(ship).linear =
				         target.get<Physics::Velocity>(ring).linear;
		     }},
		    {.next = [](const Sim::SimWorld &target)
		     {
			     return target.Clock().Step() <= 5 ? std::uint64_t{5}
			                                       : std::numeric_limits<std::uint64_t>::max();
		     }});
	}
	while (forwarded.world.Clock().Step() < 200)
	{
		forwarded.world.FastForward(200);
		while (stepped.world.Clock().Step() < forwarded.world.Clock().Step())
			stepped.world.Step();
		REQUIRE(forwarded.world.Save() == stepped.world.Save());
	}
}


// A spindle at the origin turning at a radian a second, square to the room as the third step ends.
const std::uint64_t kSpindle = Sim::FrameId("Spindle");

class Spindle final : public Physics::FrameModel
{
  public:
	bool HasBody(std::string_view body) const override
	{
		return body == "spindle";
	}


	Sim::Transform BodyAt(std::string_view /*body*/, double simSeconds) const override
	{
		return {{0.0, 0.0, 0.0}, glm::angleAxis(simSeconds - 3.0 * kStep, glm::dvec3{0.0, 1.0, 0.0})};
	}
};


TEST_CASE("Physics: a ship its rails turn is flown every step")
{
	Fixture forwarded;
	Fixture stepped;
	for (Fixture *fixture : {&forwarded, &stepped})
	{
		fixture->physics.DefineFrame(kSpindle, std::make_unique<Spindle>());
		Sim::SimWorld &world = fixture->world;
		entt::registry &registry = world.Registry();

		// Flown full ahead to starboard at its top speed, with no body, on the spindle's rails.
		const entt::entity ship = registry.create();
		registry.emplace<Sim::Transform>(ship);
		registry.emplace<Sim::InFrame>(ship, kSpindle);
		registry.emplace<Physics::OnRails>(ship, Physics::OnRails{.body = "spindle"});
		registry.emplace<Physics::Velocity>(ship);
		registry.emplace<Physics::Handling>(ship, Physics::Handling{.maxSpeed = 1.0f});
		registry.emplace<Physics::FlightControls>(
		    ship, Physics::FlightControls{.linear = {1.0f, 0.0f, 0.0f}});

		// At that speed as the third step ends, square to the room: the flight model's next change
		// is nothing, but the rails go on turning what it is held to.
		world.RegisterSystem(
		    {"match",
		     Ecs::TickPhase::Simulation,
		     Ecs::Access::Of<>().Writing<Physics::Velocity>(),
		     {std::string{Physics::PhysicsWorld::kSystemName}},
		     [&world, ship](entt::registry &target, double)
		     {
			     if (world.Clock().Step() == 2)
				     target.get<Physics::Velocity>(ship) =
				         Physics::Velocity{.linear = {1.0f, 0.0f, 0.0f}};
		     }},
		    {.next = [](const Sim::SimWorld &target)
		     {
			     return target.Clock().Step() <= 2 ? std::uint64_t{2}
			                                       : std::numeric_limits<std::uint64_t>::max();
		     }});
	}
	while (forwarded.world.Clock().Step() < 100)
	{
		forwarded.world.FastForward(100);
		while (stepped.world.Clock().Step() < forwarded.world.Clock().Step())
			stepped.world.Step();
		REQUIRE(forwarded.world.Save() == stepped.world.Save());
	}
}


TEST_CASE("Physics: a save whose local frame's world is not where its rails put it is refused")
{
	Fixture original;
	entt::registry &registry = original.world.Registry();
	const entt::entity plate = original.Add(BodyKind::Kinematic, "plate", {0.0, 0.0, 0.0});
	registry.emplace<Physics::OnRails>(plate, "lift");
	registry.emplace<Physics::LocalFrame>(plate, "lift");
	const entt::entity crate = original.Add(BodyKind::Dynamic, "crate", {0.0, 1.3, 0.0});
	registry.emplace<Physics::LocalFrame>(crate, "lift");
	original.Run(1.0);
	const std::vector<std::byte> save = original.world.Save();

	// The lift's world, the physics state's one: its origin, where the rails put the lift.
	std::array<std::byte, 2 + 4 + 8> head{};
	const std::uint16_t layout = 6;
	const std::uint32_t worlds = 1;
	std::memcpy(&head[0], &layout, sizeof layout);
	std::memcpy(&head[2], &worlds, sizeof worlds);
	std::memcpy(&head[6], &kRoom, sizeof kRoom);
	const auto physics = std::ranges::search(save, head);
	REQUIRE_FALSE(physics.empty());
	const glm::dvec3 origin =
	    original.physics.RailsPlace(kRoom, Physics::OnRails{"lift"}, original.world.Clock().Now())
	        .position;
	const auto *pOrigin = reinterpret_cast<const std::byte *>(&origin);
	const auto found = std::ranges::search(physics.end(), save.end(), pOrigin, pOrigin + sizeof origin);
	REQUIRE_FALSE(found.empty());
	const auto at = static_cast<std::size_t>(found.begin() - save.begin());
	const auto moved = [&](double by)
	{
		std::vector<std::byte> bytes = save;
		const double x = origin.x + by;
		std::memcpy(&bytes[at], &x, sizeof x);
		return bytes;
	};

	Fixture loaded;
	CHECK_THROWS_WITH_AS(
	    loaded.world.Load(moved(1000.0)), doctest::Contains("where its rails put it"),
	    Serialise::FormatError);
	CHECK_THROWS_AS(
	    loaded.world.Load(moved(std::numeric_limits<double>::quiet_NaN())), Serialise::FormatError);
	loaded.world.Load(moved(1.0e-6));
	loaded.world.Load(save);
	CHECK(loaded.world.Save() == save);
}


TEST_CASE("Physics: a room saved part-way and loaded saves the same, and steps on near the original")
{
	Fixture original;
	original.Stack();
	original.Run(1.0);
	const std::vector<std::byte> save = original.world.Save();

	Fixture loaded;
	loaded.world.Load(save);
	CHECK(loaded.world.Save() == save);
	CHECK(loaded.physics.BodyCount() == 3);
	original.Run(2.0);
	loaded.Run(2.0);

	// Without the contacts Jolt warm-starts from, the stack settles a little differently: 12 µm out
	// after two seconds (measured).
	double farthest = 0.0;
	for (auto [entity, transform] : original.world.Registry().view<const Sim::Transform>().each())
		farthest = std::max(farthest, glm::distance(transform.position, loaded.Position(entity)));
	CHECK(farthest < 1.0e-4);
}


TEST_CASE("Physics: a pick against the snapshots hits what a cast does, where the frame draws it")
{
	Fixture fixture;
	fixture.world.ShowInSnapshots<Body>();
	fixture.Stack();
	fixture.Run(0.5);
	const Sim::Snapshot previous = Sim::Capture(fixture.world);
	fixture.world.Step();
	const Sim::Snapshot current = Sim::Capture(fixture.world);
	const Physics::SnapshotPicker picker{fixture.physics};
	const glm::dvec3 down{0.0, -1.0, 0.0};
	const glm::dvec3 above{0.0, 20.0, 0.0};

	// At the newest snapshot, the upper crate, as the world's own cast finds it.
	const std::optional<Physics::CastHit> picked =
	    picker.CastRay(previous, current, 1.0, kRoom, above, down, 50.0);
	const std::optional<Physics::CastHit> cast = fixture.physics.CastRay(kRoom, above, down, 50.0);
	REQUIRE(picked);
	REQUIRE(cast);
	CHECK(picked->entity == fixture.upper);
	CHECK(picked->entity == cast->entity);
	CHECK(picked->distance == doctest::Approx(cast->distance).epsilon(1e-6));
	CHECK(picked->normal.y == doctest::Approx(1.0f));

	// Between the two, where the crate is drawn: its top as Sim::Interpolate places it.
	const std::optional<Sim::Transform> drawn = Sim::Interpolate(previous, current, fixture.upper, 0.5);
	REQUIRE(drawn);
	const std::optional<Physics::CastHit> between =
	    picker.CastRay(previous, current, 0.5, kRoom, above, down, 50.0);
	REQUIRE(between);
	CHECK(between->distance == doctest::Approx(above.y - (drawn->position.y + 1.0)).epsilon(1e-5));

	// Beside the crates, the floor, which a pick of what moves leaves out.
	const glm::dvec3 beside{10.0, 20.0, 0.0};
	const std::optional<Physics::CastHit> floor =
	    picker.CastRay(previous, current, 1.0, kRoom, beside, down, 50.0);
	REQUIRE(floor);
	CHECK(floor->entity == fixture.floor);
	CHECK_FALSE(picker.CastRay(previous, current, 1.0, kRoom, beside, down, 50.0, {.statics = false}));

	// The one it passes through, and a ray of nothing.
	const std::optional<Physics::CastHit> past =
	    picker.CastRay(previous, current, 1.0, kRoom, above, down, 50.0, {.ignore = fixture.upper});
	REQUIRE(past);
	CHECK(past->entity == fixture.lower);
	CHECK_FALSE(picker.CastRay(previous, current, 1.0, kRoom, above, {0.0, 0.0, 0.0}, 50.0));
	CHECK_FALSE(picker.CastRay(previous, current, 1.0, Sim::FrameId("Elsewhere"), above, down, 50.0));

	// A picker of its own shapes passes over a body whose shape it has not been given.
	Physics::SnapshotPicker own;
	own.DefineShape("floor", Box({20.0f, 0.5f, 20.0f}));
	const std::optional<Physics::CastHit> ownHit =
	    own.CastRay(previous, current, 1.0, kRoom, above, down, 50.0);
	REQUIRE(ownHit);
	CHECK(ownHit->entity == fixture.floor);
}


Physics::CastOptions Ignoring(entt::entity entity)
{
	Physics::CastOptions options;
	options.ignore = entity;
	return options;
}


TEST_CASE("Physics: casts that return every hit, and overlaps, find the stack in order")
{
	Fixture fixture;
	fixture.Stack();
	fixture.Run(4.0);
	const glm::dvec3 down{0.0, -1.0, 0.0};
	const glm::dvec3 above{0.0, 20.0, 0.0};
	const std::vector<entt::entity> stack{fixture.upper, fixture.lower, fixture.floor};
	const auto entities = [](const std::vector<Physics::CastHit> &hits)
	{
		std::vector<entt::entity> found;
		found.reserve(hits.size());
		for (const Physics::CastHit &hit : hits)
			found.push_back(hit.entity);
		return found;
	};

	// A ray down through the stack: the upper crate, the lower and the floor, the first as CastRay.
	const std::vector<Physics::CastHit> ray = fixture.physics.CastRayAll(kRoom, above, down, 50.0);
	const std::optional<Physics::CastHit> first = fixture.physics.CastRay(kRoom, above, down, 50.0);
	REQUIRE(first);
	CHECK(entities(ray) == stack);
	CHECK(ray.front().entity == first->entity);
	CHECK(ray.front().distance == first->distance);
	CHECK(ray.front().point == first->point);
	CHECK(ray.front().normal == first->normal);
	CHECK(ray[1].distance == doctest::Approx(18.0).epsilon(0.01));
	CHECK(ray[2].distance == doctest::Approx(20.0).epsilon(0.01));
	CHECK(
	    entities(fixture.physics.CastRayAll(kRoom, above, down, 50.0, Ignoring(fixture.lower))) ==
	    std::vector{fixture.upper, fixture.floor});
	CHECK(
	    entities(fixture.physics.CastRayAll(kRoom, above, down, 19.0)) ==
	    std::vector{fixture.upper, fixture.lower});
	CHECK(fixture.physics.CastRayAll(kRoom, above, {0.0, 1.0, 0.0}, 50.0).empty());
	CHECK(fixture.physics.CastRayAll(Sim::FrameId("Elsewhere"), above, down, 50.0).empty());
	CHECK_THROWS_AS(
	    (void)fixture.physics.CastRayAll(kRoom, above, {0.0, 0.0, 0.0}, 50.0), std::invalid_argument);
	CHECK_THROWS_AS((void)fixture.physics.CastRayAll(kRoom, above, down, 0.0), std::invalid_argument);

	// A plate swept down the same way meets the same bodies, each once.
	const Sim::Transform start{above, glm::dquat{1.0, 0.0, 0.0, 0.0}};
	const std::vector<Physics::CastHit> sweep =
	    fixture.physics.CastShapeAll(kRoom, "plate", start, down, 50.0);
	const std::optional<Physics::CastHit> swept =
	    fixture.physics.CastShape(kRoom, "plate", start, down, 50.0);
	REQUIRE(swept);
	CHECK(entities(sweep) == stack);
	CHECK(sweep.front().entity == swept->entity);
	CHECK(sweep.front().distance == swept->distance);
	CHECK(sweep.front().point == swept->point);
	CHECK(
	    entities(
	        fixture.physics.CastShapeAll(kRoom, "plate", start, down, 50.0, Ignoring(fixture.upper))) ==
	    std::vector{fixture.lower, fixture.floor});
	CHECK_THROWS_AS(
	    (void)fixture.physics.CastShapeAll(kRoom, "nothing", start, down, 50.0), std::invalid_argument);
	CHECK_THROWS_AS(
	    (void)fixture.physics.CastShapeAll(kRoom, "plate", start, {}, 50.0), std::invalid_argument);

	// A crate's volume placed across the join of the two crates overlaps both and not the floor.
	const Sim::Transform across{{0.0, 2.0, 0.0}, glm::dquat{1.0, 0.0, 0.0, 0.0}};
	CHECK(fixture.physics.Overlap(kRoom, "crate", across) == std::vector{fixture.lower, fixture.upper});
	CHECK(
	    fixture.physics.Overlap(kRoom, "crate", across, Ignoring(fixture.lower)) ==
	    std::vector{fixture.upper});
	CHECK(
	    fixture.physics.Overlap(kRoom, "crate", {{0.0, -0.5, 0.0}, glm::dquat{1.0, 0.0, 0.0, 0.0}}) ==
	    std::vector{fixture.floor, fixture.lower});
	CHECK(fixture.physics.Overlap(kRoom, "crate", {{30.0, 10.0, 0.0}, glm::dquat{1.0, 0.0, 0.0, 0.0}})
	          .empty());
	CHECK_THROWS_AS((void)fixture.physics.Overlap(kRoom, "nothing", across), std::invalid_argument);
	CHECK_THROWS_AS(
	    (void)fixture.physics.Overlap(
	        kRoom, "crate", {{std::nan(""), 0.0, 0.0}, glm::dquat{1.0, 0.0, 0.0, 0.0}}),
	    std::invalid_argument);

	// A sphere needs no shape defined, and around nothing finds nothing.
	CHECK(
	    fixture.physics.OverlapSphere(kRoom, {0.0, 2.0, 0.0}, 0.5) ==
	    std::vector{fixture.lower, fixture.upper});
	CHECK(fixture.physics.OverlapSphere(kRoom, {0.0, 10.0, 0.0}, 1.0).empty());
	CHECK_THROWS_AS((void)fixture.physics.OverlapSphere(kRoom, {}, 0.0, {}), std::invalid_argument);
	CHECK_THROWS_AS(
	    (void)fixture.physics.OverlapSphere(kRoom, {}, std::numeric_limits<double>::infinity()),
	    std::invalid_argument);
	CHECK_THROWS_AS(
	    (void)fixture.physics.OverlapSphere(kRoom, {0.0, std::nan(""), 0.0}, 1.0),
	    std::invalid_argument);

	// The same again, in a world made the same way, is the same answers.
	Fixture again;
	again.Stack();
	again.Run(4.0);
	CHECK(entities(again.physics.CastRayAll(kRoom, above, down, 50.0)) == stack);
	CHECK(again.physics.CastRayAll(kRoom, above, down, 50.0).back().distance == ray.back().distance);
	CHECK(again.physics.Overlap(kRoom, "crate", across) == std::vector{again.lower, again.upper});
}


TEST_CASE("Physics: a ray from kilometres off meets a small body where it is, and not beside it")
{
	// As far as the shell picks, from as far as 40 km.
	constexpr double kReach = 50000.0;
	Fixture fixture;
	fixture.world.ShowInSnapshots<Body>();
	Physics::ShapeDefinition ball;
	ball.kind = Physics::ShapeKind::Sphere;
	ball.radius = 1.0f;
	fixture.physics.DefineShape("ball", ball);
	fixture.Add(BodyKind::Static, "ball", {0.0, 0.0, 0.0});
	fixture.world.Step();
	const Sim::Snapshot snapshot = Sim::Capture(fixture.world);
	const Physics::SnapshotPicker picker{fixture.physics};
	const glm::dvec3 along{1.0, 0.0, 0.0};
	for (const double away : {5.0, 1000.0, 5000.0, 40000.0})
	{
		CAPTURE(away);
		for (int centimetres = -150; centimetres <= 150; ++centimetres)
		{
			const double aside = centimetres * 0.01;
			const glm::dvec3 from{-away, aside, 0.0};
			const std::optional<Physics::CastHit> cast =
			    fixture.physics.CastRay(kRoom, from, along, kReach);
			const std::optional<Physics::CastHit> picked =
			    picker.CastRay(snapshot, snapshot, 1.0, kRoom, from, along, kReach);
			const std::optional<Physics::CastHit> alone =
			    fixture.physics.CastRayOnShape("ball", from, along, kReach);
			if (std::abs(centimetres) > 100)
			{
				REQUIRE_FALSE(cast);
				REQUIRE_FALSE(picked);
				REQUIRE_FALSE(alone);
			}
			else if (std::abs(centimetres) < 100)
			{
				const double surface = away - std::sqrt(1.0 - aside * aside);
				for (const std::optional<Physics::CastHit> &hit : {cast, picked, alone})
				{
					REQUIRE(hit);
					REQUIRE(std::abs(hit->distance - surface) < 1.0e-4);
					REQUIRE(std::abs(hit->point.x - (surface - away)) < 1.0e-4);
				}
			}
		}
	}

	// From inside, at once, however far it reaches.
	const std::optional<Physics::CastHit> inside =
	    fixture.physics.CastRay(kRoom, {0.5, 0.0, 0.0}, along, kReach);
	REQUIRE(inside);
	CHECK(inside->distance == 0.0);
	CHECK(
	    picker.CastRay(snapshot, snapshot, 1.0, kRoom, {0.5, 0.0, 0.0}, along, kReach)->distance ==
	    0.0);
}


TEST_CASE("Physics: casts side by side at one distance come in entity order, from any distance")
{
	// Crates across the ray's way, their faces level, the one at the middle on the lift: the ray meets
	// it and the one above.
	Fixture fixture;
	std::vector<entt::entity> crates;
	for (const double y : {-1.5, 1.5, 0.0})
	{
		crates.push_back(fixture.Add(BodyKind::Kinematic, "crate", {0.0, y, 0.0}));
		if (y == 0.0)
			fixture.world.Registry().emplace<Physics::LocalFrame>(crates.back(), "lift");
	}
	fixture.world.Step();
	for (int index = 0; index < 100; ++index)
	{
		const glm::dvec3 from{-7.123 - index * 13.7, 0.5, 0.3};
		const std::vector<Physics::CastHit> hits =
		    fixture.physics.CastRayAll(kRoom, from, {1.0, 0.0, 0.0}, 5000.0);
		REQUIRE(hits.size() == 2);
		CHECK(hits[0].entity == crates[1]);
		CHECK(hits[1].entity == crates[2]);
		CHECK(hits[0].distance == hits[1].distance);
		CHECK(fixture.physics.CastRay(kRoom, from, {1.0, 0.0, 0.0}, 5000.0)->entity == crates[1]);
	}
}


TEST_CASE("Physics: a pick meets a hull off its body's centre where the world's cast does")
{
	Fixture fixture;
	fixture.world.ShowInSnapshots<Body>();
	Physics::ShapeDefinition hull;
	hull.kind = Physics::ShapeKind::ConvexHull;
	for (const float x : {9.0f, 11.0f})
		for (const float y : {-1.0f, 1.0f})
			for (const float z : {-1.0f, 1.0f})
				hull.points.emplace_back(x, y, z);
	fixture.physics.DefineShape("off", hull);
	fixture.Add(BodyKind::Static, "off", {0.0, 5.0, 0.0});
	fixture.world.Step();
	const Sim::Snapshot snapshot = Sim::Capture(fixture.world);
	const Physics::SnapshotPicker picker{fixture.physics};
	const glm::dvec3 above{10.0, 20.0, 0.0};
	const std::optional<Physics::CastHit> cast =
	    fixture.physics.CastRay(kRoom, above, {0.0, -1.0, 0.0}, 50.0);
	const std::optional<Physics::CastHit> picked =
	    picker.CastRay(snapshot, snapshot, 1.0, kRoom, above, {0.0, -1.0, 0.0}, 50.0);
	REQUIRE(cast);
	REQUIRE(picked);
	CHECK(picked->distance == doctest::Approx(cast->distance).epsilon(1e-6));
}


TEST_CASE("Physics: casts tied in two local frames give the lower entity, as their all-hit lists do")
{
	// A crate in the room and one on the lift, their tops level: whichever frame is searched first.
	Fixture fixture;
	const entt::entity room = fixture.Add(BodyKind::Static, "crate", {0.0, 0.0, 0.0});
	const entt::entity lift = fixture.Add(BodyKind::Kinematic, "crate", {0.0, 0.0, 0.0});
	fixture.world.Registry().emplace<Physics::LocalFrame>(lift, "lift");
	fixture.world.Step();
	const glm::dvec3 above{0.5, 20.0, 0.0};
	const std::optional<Physics::CastHit> first =
	    fixture.physics.CastRay(kRoom, above, {0.0, -1.0, 0.0}, 50.0);
	const std::vector<Physics::CastHit> all =
	    fixture.physics.CastRayAll(kRoom, above, {0.0, -1.0, 0.0}, 50.0);
	REQUIRE(first);
	REQUIRE(all.size() >= 2);
	CHECK(all[0].distance == doctest::Approx(all[1].distance));
	CHECK(first->entity == all[0].entity);
	CHECK(first->entity == std::min(room, lift));
}


TEST_CASE("Physics: a cast in one local frame, or as a group, leaves out what a body so would not meet")
{
	// Along x: one of group 5 and one of none in the room, and one on the lift.
	Fixture fixture;
	const entt::entity grouped = fixture.Add(BodyKind::Static, "crate", {5.0, 0.0, 0.0});
	fixture.world.Registry().get<Body>(grouped).group = 5;
	const entt::entity lift = fixture.Add(BodyKind::Kinematic, "crate", {10.0, 0.0, 0.0});
	fixture.world.Registry().emplace<Physics::LocalFrame>(lift, "lift");
	const entt::entity room = fixture.Add(BodyKind::Static, "crate", {15.0, 0.0, 0.0});
	fixture.world.Step();

	const auto swept = [&](const Physics::CastOptions &options)
	{
		std::vector<entt::entity> found;
		for (const Physics::CastHit &hit : fixture.physics.CastShapeAll(
		         kRoom, "crate", {{0.0, 0.0, 0.0}, glm::dquat{1.0, 0.0, 0.0, 0.0}}, {1.0, 0.0, 0.0},
		         30.0, options))
			found.push_back(hit.entity);
		return found;
	};
	CHECK(swept({}) == std::vector{grouped, lift, room});
	CHECK(swept({.localFrame = ""}) == std::vector{grouped, room});
	CHECK(swept({.localFrame = "lift"}) == std::vector{lift});
	CHECK(swept({.localFrame = "barge"}).empty());
	CHECK(swept({.group = 5}) == std::vector{lift, room});
	CHECK(swept({.group = 6}) == std::vector{grouped, lift, room});

	// Left out before the nearest is chosen, so what is behind is found.
	const std::optional<Physics::CastHit> first = fixture.physics.CastRay(
	    kRoom, {0.0, 0.0, 0.0}, {1.0, 0.0, 0.0}, 30.0, {.localFrame = "", .group = 5});
	REQUIRE(first);
	CHECK(first->entity == room);
	CHECK(
	    fixture.physics.OverlapSphere(kRoom, {10.0, 0.0, 0.0}, 6.0, {.localFrame = "", .group = 5}) ==
	    std::vector{room});
}


TEST_CASE("Physics: a sphere too small for a float to hold is refused, not handed to Jolt")
{
	Fixture fixture;
	CHECK_THROWS_AS(
	    (void)fixture.physics.OverlapSphere(kRoom, {0.0, 0.0, 0.0}, 1.0e-100), std::invalid_argument);
	CHECK_THROWS_AS(
	    (void)fixture.physics.OverlapSphere(kRoom, {0.0, 0.0, 0.0}, 1.0e100), std::invalid_argument);
}


TEST_CASE("Physics: casts tied within one local frame give the lower entity, whichever body came first")
{
	// The higher entity's body made a step before the lower one's, level with it.
	Fixture fixture;
	entt::registry &registry = fixture.world.Registry();
	const entt::entity lower = registry.create();
	const entt::entity higher = fixture.Add(BodyKind::Static, "crate", {0.0, 0.0, 0.0});
	fixture.world.Step();
	registry.emplace<Sim::Transform>(lower, Sim::Transform{{0.0, 0.0, 0.0}});
	registry.emplace<Sim::InFrame>(lower, kRoom);
	registry.emplace<Body>(lower, Body{.kind = BodyKind::Static, .shape = "crate"});
	fixture.world.Step();
	const glm::dvec3 above{0.5, 20.0, 0.0};
	const std::optional<Physics::CastHit> ray =
	    fixture.physics.CastRay(kRoom, above, {0.0, -1.0, 0.0}, 50.0);
	REQUIRE(ray);
	CHECK(ray->entity == lower);
	CHECK(fixture.physics.CastRayAll(kRoom, above, {0.0, -1.0, 0.0}, 50.0).front().entity == lower);
	const std::optional<Physics::CastHit> swept =
	    fixture.physics.CastShape(kRoom, "plate", Sim::Transform{above}, {0.0, -1.0, 0.0}, 50.0);
	REQUIRE(swept);
	CHECK(swept->entity == lower);
	(void)higher;
}
