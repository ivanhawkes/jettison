#include <jettison/physics/Parts.h>

#include "Fixture.h"

#include <jettison/physics/Components.h>
#include <jettison/physics/PhysicsWorld.h>
#include <jettison/serialise/Archive.h>
#include <jettison/sim/DefinitionRegistry.h>
#include <jettison/sim/Events.h>
#include <jettison/sim/SimWorld.h>
#include <jettison/sim/Snapshot.h>
#include <jettison/test/Scratch.h>
#include <jettison/vfs/FileSystem.h>

#include <doctest/doctest.h>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <format>
#include <iterator>
#include <limits>
#include <memory>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

// A vehicle's own moving parts (docs/physics.md, "A vehicle's moving parts"): gear driven out and back,
// saved part way, and stood on, and a hatch that carries nothing.
using namespace Jettison;
using namespace Jettison::PhysicsTests;
using Physics::Body;
using Physics::BodyKind;
using Physics::Part;
using Physics::PartDefinition;
using Physics::Parts;
using Physics::PartsDefinition;
using Physics::PartState;

namespace
{
const std::uint64_t kRoom = Sim::FrameId("Room");

class Room final : public Physics::FrameModel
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


	std::function<glm::dvec3(const glm::dvec3 &)> GravityAt(double /*simSeconds*/) const override
	{
		return [](const glm::dvec3 &) { return kGravity; };
	}
};


// A hull 3 m by 1 m by 4 m, with gear of two seconds, four feet whose soles are 1.5 m below its middle,
// and a hatch of one.
PartsDefinition Skiff()
{
	PartDefinition gear{"gear", 2.0f, {}};
	for (const float x : {-1.2f, 1.2f})
		for (const float z : {-1.6f, 1.6f})
		{
			gear.shapes.push_back(Box({0.2f, 0.5f, 0.2f}));
			gear.shapes.back().offset = {x, -1.0f, z};
		}
	return {"hull", {gear, {"hatch", 1.0f, {}}}};
}


struct Fixture
{
	explicit Fixture(const Physics::PhysicsSettings &settings = {})
	    : physics{Setup(world, settings)}, parts{Physics::VehicleParts::Attach(world, physics)}
	{
		world.RegisterComponent<Sim::Helm>();
		parts.Define("skiff", Skiff());
		entt::registry &registry = world.Registry();
		const entt::entity floor = registry.create();
		registry.emplace<Sim::Transform>(floor, Sim::Transform{{0.0, -0.5, 0.0}});
		registry.emplace<Sim::InFrame>(floor, kRoom);
		registry.emplace<Body>(floor, Body{BodyKind::Static, "floor"});
	}


	static Physics::PhysicsWorld &Setup(Sim::SimWorld &world, const Physics::PhysicsSettings &settings)
	{
		PhysicsTests::Prepare(world);
		Physics::PhysicsWorld &physics = Physics::PhysicsWorld::Attach(world, settings);
		physics.DefineShape("hull", Box({1.5f, 0.5f, 2.0f}));
		physics.DefineShape("floor", Box({50.0f, 0.5f, 50.0f}));
		physics.DefineFrame(kRoom, std::make_unique<Room>());
		return physics;
	}


	entt::entity Vehicle(const glm::dvec3 &at, BodyKind kind = BodyKind::Dynamic)
	{
		entt::registry &registry = world.Registry();
		const entt::entity vehicle = registry.create();
		registry.emplace<Sim::Transform>(vehicle, Sim::Transform{at});
		registry.emplace<Sim::InFrame>(vehicle, kRoom);
		registry.emplace<Body>(vehicle, Body{kind, "hull", 4000.0f});
		registry.emplace<Parts>(vehicle, parts.Stowed("skiff"));
		return vehicle;
	}


	void Drive(entt::entity vehicle, std::string_view part, double target)
	{
		world.Commands().Push(Physics::DrivePart{{}, vehicle, std::string{part}, target});
	}


	const Part &PartOf(entt::entity vehicle, std::string_view name) const
	{
		const Part *part = Physics::FindPart(world.Registry().get<Parts>(vehicle), name);
		REQUIRE(part != nullptr);
		return *part;
	}


	double Height(entt::entity vehicle) const
	{
		return world.Registry().get<Sim::Transform>(vehicle).position.y;
	}


	const std::string &Shape(entt::entity vehicle) const
	{
		return world.Registry().get<Body>(vehicle).shape;
	}


	// Steps the world, and says each event of a part's as "<step>: <what>", the steps counted from the
	// first of these.
	std::vector<std::string> Hear(int steps)
	{
		std::vector<std::string> heard;
		for (int step = 1; step <= steps; ++step)
		{
			world.Step();
			for (const Sim::SimEvent &event : world.Events().Take())
			{
				if (const auto *started = event.event.try_cast<Physics::PartStarted>())
					heard.push_back(std::format("{}: {} for {}", step, started->part, started->target));
				if (const auto *out = event.event.try_cast<Physics::PartOut>())
					heard.push_back(std::format("{}: {} out", step, out->part));
				if (const auto *stowed = event.event.try_cast<Physics::PartStowed>())
					heard.push_back(std::format("{}: {} stowed", step, stowed->part));
				if (const auto *stopped = event.event.try_cast<Physics::PartStopped>())
					heard.push_back(
					    std::format("{}: {} held at {}", step, stopped->part, stopped->position));
				if (const auto *refused = event.event.try_cast<Physics::DrivePartRefused>())
					heard.push_back(
					    std::format("{}: {} {}", step, refused->part, Sim::Describe(refused->reason)));
			}
		}
		return heard;
	}

	Sim::SimWorld world{kStep, 1};
	Physics::PhysicsWorld &physics;
	Physics::VehicleParts &parts;
};

using Heard = std::vector<std::string>;
} // namespace


TEST_CASE("Parts: gear is driven out and back at its own pace, and says so once each way")
{
	Fixture fixture;
	const entt::entity vehicle = fixture.Vehicle({0.0, 10.0, 0.0}, BodyKind::Kinematic);
	CHECK(Physics::StateOf(fixture.PartOf(vehicle, "gear")) == PartState::Stowed);
	CHECK(fixture.Hear(10).empty());

	fixture.Drive(vehicle, "gear", 1.0);
	CHECK(fixture.Hear(60) == Heard{"1: gear for 1"});
	CHECK(fixture.PartOf(vehicle, "gear").position == doctest::Approx(0.5));
	CHECK(Physics::StateOf(fixture.PartOf(vehicle, "gear")) == PartState::Moving);
	CHECK(fixture.Shape(vehicle) == "hull");
	CHECK(fixture.Hear(120) == Heard{"60: gear out"});
	CHECK(Physics::StateOf(fixture.PartOf(vehicle, "gear")) == PartState::Out);
	CHECK(fixture.PartOf(vehicle, "gear").position == 1.0);
	CHECK(fixture.Shape(vehicle) == "hull+gear");

	// Driven where it is, it does nothing; and it carries nothing from the step it starts back.
	fixture.Drive(vehicle, "gear", 1.0);
	CHECK(fixture.Hear(10).empty());
	fixture.Drive(vehicle, "gear", 0.0);
	CHECK(fixture.Hear(1) == Heard{"1: gear for 0"});
	CHECK(fixture.Shape(vehicle) == "hull");
	CHECK(fixture.Hear(200) == Heard{"119: gear stowed"});
	CHECK(fixture.PartOf(vehicle, "gear").position == 0.0);
	CHECK(Physics::StateOf(fixture.PartOf(vehicle, "hatch")) == PartState::Stowed);
}


TEST_CASE("Parts: a part turns back half way from where it is, and may be held part way")
{
	Fixture fixture;
	const entt::entity vehicle = fixture.Vehicle({0.0, 10.0, 0.0}, BodyKind::Kinematic);
	fixture.Drive(vehicle, "gear", 1.0);
	fixture.Hear(60);
	fixture.Drive(vehicle, "gear", 0.0);
	CHECK(fixture.Hear(1) == Heard{"1: gear for 0"});
	CHECK(fixture.PartOf(vehicle, "gear").position == doctest::Approx(59.0 / 120.0));
	CHECK(fixture.Hear(100) == Heard{"59: gear stowed"});

	fixture.Drive(vehicle, "gear", 0.25);
	CHECK(fixture.Hear(40) == Heard{"1: gear for 0.25", "30: gear held at 0.25"});
	CHECK(Physics::StateOf(fixture.PartOf(vehicle, "gear")) == PartState::Held);

	// Further the same way is one motion, and stopped where it is, it says so.
	fixture.Drive(vehicle, "gear", 0.5);
	fixture.Hear(10);
	fixture.Drive(vehicle, "gear", 1.0);
	CHECK(fixture.Hear(10).empty());
	const double here = fixture.PartOf(vehicle, "gear").position;
	fixture.Drive(vehicle, "gear", here);
	CHECK(fixture.Hear(10) == Heard{std::format("1: gear held at {}", here)});
}


TEST_CASE("Parts: two vehicles' parts move apart, and a part no vehicle has is refused")
{
	Fixture fixture;
	const entt::entity first = fixture.Vehicle({0.0, 10.0, 0.0}, BodyKind::Kinematic);
	const entt::entity second = fixture.Vehicle({20.0, 10.0, 0.0}, BodyKind::Kinematic);
	fixture.Drive(first, "gear", 1.0);
	fixture.Drive(second, "hatch", 1.0);
	fixture.Hear(30);
	CHECK(fixture.PartOf(first, "gear").position == doctest::Approx(0.25));
	CHECK(fixture.PartOf(first, "hatch").position == 0.0);
	CHECK(fixture.PartOf(second, "gear").position == 0.0);
	CHECK(fixture.PartOf(second, "hatch").position == doctest::Approx(0.5));
	fixture.Hear(200);
	CHECK(fixture.Shape(first) == "hull+gear");
	CHECK(fixture.Shape(second) == "hull");

	fixture.Drive(first, "wings", 1.0);
	fixture.Drive(first, "hatch", 1.5);
	fixture.Drive(first, "hatch", std::numeric_limits<double>::quiet_NaN());

	// A player not at its helm, and then at it.
	const Sim::Controller player{Sim::ControllerKind::Player, 0};
	fixture.world.Commands().Push(Physics::DrivePart{player, first, "hatch", 1.0});
	CHECK(
	    fixture.Hear(2) ==
	    Heard{
	        "1: wings reason.physics.no_such_part()", "1: hatch reason.physics.not_a_position()",
	        "1: hatch reason.physics.not_a_position()", "1: hatch reason.physics.not_at_helm()"});
	CHECK(fixture.PartOf(first, "hatch").target == 0.0);
	fixture.world.Registry().emplace<Sim::Helm>(first, player);
	fixture.world.Commands().Push(Physics::DrivePart{player, first, "hatch", 1.0});
	CHECK(fixture.Hear(1) == Heard{"1: hatch for 1"});
}


TEST_CASE("Parts: feet out carry a vehicle's weight, and in or on the way they carry none")
{
	Fixture fixture;
	const entt::entity vehicle = fixture.Vehicle({0.0, 6.0, 0.0});
	entt::registry &registry = fixture.world.Registry();
	registry.get<Parts>(vehicle).parts[0] = {"gear", 1.0, 1.0};
	Run(fixture.world, 4.0);
	CHECK(fixture.Height(vehicle) == doctest::Approx(1.5).epsilon(0.02));
	const glm::dvec3 up = registry.get<Sim::Transform>(vehicle).orientation * glm::dvec3{0.0, 1.0, 0.0};
	CHECK(up.y > 0.999);

	// The gear drawn in under it lets it down on its hull at once.
	fixture.Drive(vehicle, "gear", 0.0);
	Run(fixture.world, 1.0);
	CHECK(Physics::StateOf(fixture.PartOf(vehicle, "gear")) == PartState::Moving);
	CHECK(fixture.Height(vehicle) == doctest::Approx(0.5).epsilon(0.05));

	// Driven out under it as it lies there, it has no room to lock, and lies there still, until it is
	// lifted clear.
	Run(fixture.world, 2.0);
	fixture.world.Events().Take();
	fixture.Drive(vehicle, "gear", 1.0);
	CHECK(fixture.Hear(180) == Heard{"1: gear for 1"});
	CHECK(Physics::StateOf(fixture.PartOf(vehicle, "gear")) == PartState::Moving);
	CHECK(fixture.PartOf(vehicle, "gear").position > 0.99);
	CHECK(fixture.Shape(vehicle) == "hull");
	CHECK(fixture.Height(vehicle) == doctest::Approx(0.5).epsilon(0.05));
	registry.get<Sim::Transform>(vehicle).position.y = 2.0;
	CHECK(fixture.Hear(120) == Heard{"1: gear out"});
	CHECK(fixture.Height(vehicle) == doctest::Approx(1.5).epsilon(0.02));
}


namespace
{
// Vehicles dropped, driving their parts as they fall and land.
std::vector<std::uint64_t> Fall(std::uint32_t threads)
{
	Fixture fixture{Physics::PhysicsSettings{.threads = threads}};
	std::vector<entt::entity> vehicles;
	for (int index = 0; index < 24; ++index)
		vehicles.push_back(
		    fixture.Vehicle({5.0 * (index % 6) - 12.0, 4.0 + index / 6 * 2.5, 6.0 * (index % 4)}));
	std::vector<std::uint64_t> hashes;
	for (int second = 0; second < 6; ++second)
	{
		for (std::size_t index = 0; index < vehicles.size(); ++index)
			fixture.Drive(vehicles[index], index % 2 == 0 ? "gear" : "hatch", (second + 1) % 3 / 2.0);
		Run(fixture.world, 1.0);
		hashes.push_back(fixture.world.StateHash());
	}
	return hashes;
}
} // namespace


TEST_CASE("Parts: the same steps give the same world on any number of threads")
{
	const std::vector<std::uint64_t> alone = Fall(0);
	CHECK(Fall(0) == alone);
	CHECK(Fall(3) == alone);
	CHECK(Fall(8) == alone);
}


TEST_CASE("Parts: a save half way carries on to the same place, and one of other parts is refused")
{
	Fixture first;
	const entt::entity vehicle = first.Vehicle({0.0, 40.0, 0.0});
	first.Drive(vehicle, "gear", 1.0);
	first.Hear(60);
	const std::vector<std::byte> saved = first.world.Save();
	const auto rest = [vehicle](Fixture &fixture)
	{
		Heard heard = fixture.Hear(100);
		fixture.Drive(vehicle, "gear", 0.0);
		std::ranges::copy(fixture.Hear(30), std::back_inserter(heard));
		return heard;
	};
	const Heard heard = rest(first);
	CHECK(heard == Heard{"60: gear out", "1: gear for 0"});

	Fixture loaded;
	loaded.world.Load(saved);
	CHECK(loaded.PartOf(vehicle, "gear").position == doctest::Approx(0.5));
	CHECK(rest(loaded) == heard);
	CHECK(loaded.world.StateHash() == first.world.StateHash());

	const auto refuses = [&](const Parts &parts)
	{
		first.world.Registry().get<Parts>(vehicle) = parts;
		CHECK_THROWS_AS(loaded.world.Load(first.world.Save()), Serialise::FormatError);
	};
	refuses({"barge", {{"gear"}, {"hatch"}}});
	refuses({"skiff", {{"gear"}}});
	refuses({"skiff", {{"gear", 0.0, 2.0}, {"hatch"}}});
	refuses({"skiff", {{"gear", std::numeric_limits<double>::quiet_NaN(), 0.0}, {"hatch"}}});

	// And a step of them, naming the vehicle.
	CHECK_THROWS_WITH_AS(
	    first.world.Step(), doctest::Contains("has its 'gear' at nan"), std::invalid_argument);
}


TEST_CASE("Parts: at rest they let the steps be passed over, and moving they do not")
{
	Fixture fixture;
	const entt::entity vehicle = fixture.Vehicle({0.0, 10.0, 0.0}, BodyKind::Static);
	Run(fixture.world, 0.5);
	CHECK(fixture.world.FastForward(fixture.world.Clock().Step() + 600) == 600);
	fixture.Drive(vehicle, "gear", 1.0);
	fixture.world.Step();
	CHECK(fixture.world.FastForward(fixture.world.Clock().Step() + 600) == 1);
}


TEST_CASE("Parts: definitions are read from data, and one that cannot be is refused")
{
	const Test::Scratch content{"parts-tests"};
	content.Put("defs/parts/lifter.yaml", R"(version: 1
shape: hull
parts:
  - name: feet
    seconds: 3.5
    shapes:
      - {kind: Cylinder, radius: 0.3, halfHeight: 0.5, offset: [0, -1, 0]}
  - name: ramp
    seconds: 4
)");
	Vfs::FileSystem files;
	files.AddMount({"base", content.Directory(), false});
	Fixture fixture;
	Sim::DefinitionRegistry definitions{files};
	definitions.Load<PartsDefinition>(
	    Physics::kPartsDirectory, Serialise::FormatVersion{Physics::kPartsVersion});
	fixture.parts.Define(definitions);
	CHECK(fixture.parts.Stowed("lifter") == Parts{"lifter", {{"feet"}, {"ramp"}}});
	REQUIRE(fixture.physics.FindShapeDefinition("hull+feet") != nullptr);
	CHECK(fixture.physics.FindShapeDefinition("hull+feet")->parts.size() == 2);
	CHECK_FALSE(fixture.physics.HasShape("hull+ramp"));

	const auto refused = [&](const PartsDefinition &definition)
	{ CHECK_THROWS_AS(fixture.parts.Define("other", definition), std::invalid_argument); };
	refused({"no-such-hull", {{"gear"}}});
	refused({"hull", {}});
	refused({"hull", {{""}}});
	refused({"hull", {{"gear"}, {"gear"}}});
	refused({"hull", {{"gear", 0.0f}}});
	refused({"hull", {{"gear", std::numeric_limits<float>::infinity()}}});
	std::vector<PartDefinition> many;
	for (std::size_t leg = 0; leg <= Physics::kMaxCarryingParts; ++leg)
		many.push_back({std::format("leg-{}", leg), 1.0f, {Box(glm::vec3{0.5f})}});
	refused({"hull", many});
	CHECK_THROWS_AS(fixture.parts.Define("skiff", Skiff()), std::invalid_argument);
	CHECK_THROWS_AS(fixture.parts.Stowed("barge"), std::invalid_argument);
}
