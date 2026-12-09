#include <jettison/physics/PhysicsWorld.h>

#include "Fixture.h"

#include <jettison/reflect/Reflect.h>
#include <jettison/sim/Snapshot.h>

#include <doctest/doctest.h>

#include <glm/geometric.hpp>
#include <glm/gtc/quaternion.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <limits>
#include <span>
#include <string>
#include <tuple>
#include <vector>

using namespace Jettison;
using Physics::Body;
using Physics::BodyKind;
using Physics::ShapeDefinition;
using Physics::ShapeKind;
using Physics::Velocity;
using PhysicsTests::kStep;
using Reflect::Attribute;

namespace
{
// A cargo bay in Halcyon, closed on every side, with a paddle turning in it and cargo of every
// shape thrown about it, and two crates meeting in Vesper; then the commands a session would give,
// changing all of it. Every kind of body, every kind of shape, and every way a body changes are in
// the run, so its state hash covers what physics saves.

// Turns a kinematic body about its Y axis, as the game's systems move a station.
struct Spin
{
	double rate{0.0};
};

struct Launch
{
	std::string shape;
	BodyKind kind{BodyKind::Dynamic};
	float mass{0.0f};
	glm::dvec3 position{0.0};
	glm::vec3 linear{0.0f};
	glm::vec3 angular{0.0f};
	double spin{0.0};
	std::uint64_t system{0};
};
struct Push
{
	entt::entity body{entt::null};
	glm::vec3 linear{0.0f};
};
struct Scrap
{
	entt::entity body{entt::null};
};
struct Refit
{
	entt::entity body{entt::null};
	float mass{0.0f};
};
struct Transfer
{
	entt::entity body{entt::null};
	std::uint64_t system{0};
	glm::dvec3 position{0.0};
};


void RegisterTypes()
{
	static const bool registered = []
	{
		using namespace Reflect;
		Physics::RegisterTypes();
		RegisterType<Spin>("ReplayTests.Spin").Field<&Spin::rate>("rate", Attribute::Saved);
		RegisterType<Launch>("ReplayTests.Launch")
		    .Field<&Launch::shape>("shape", Attribute::Saved)
		    .Field<&Launch::kind>("kind", Attribute::Saved)
		    .Field<&Launch::mass>("mass", Attribute::Saved)
		    .Field<&Launch::position>("position", Attribute::Saved)
		    .Field<&Launch::linear>("linear", Attribute::Saved)
		    .Field<&Launch::angular>("angular", Attribute::Saved)
		    .Field<&Launch::spin>("spin", Attribute::Saved)
		    .Field<&Launch::system>("system", Attribute::Saved);
		RegisterType<Push>("ReplayTests.Push")
		    .Field<&Push::body>("body", Attribute::Saved)
		    .Field<&Push::linear>("linear", Attribute::Saved);
		RegisterType<Scrap>("ReplayTests.Scrap").Field<&Scrap::body>("body", Attribute::Saved);
		RegisterType<Refit>("ReplayTests.Refit")
		    .Field<&Refit::body>("body", Attribute::Saved)
		    .Field<&Refit::mass>("mass", Attribute::Saved);
		RegisterType<Transfer>("ReplayTests.Transfer")
		    .Field<&Transfer::body>("body", Attribute::Saved)
		    .Field<&Transfer::system>("system", Attribute::Saved)
		    .Field<&Transfer::position>("position", Attribute::Saved);
		return true;
	}();
	(void)registered;
}

constexpr std::uint64_t kSeed = 0x0b0d1e5;
constexpr std::uint64_t kSteps = 300;
const std::uint64_t kHalcyon = Sim::FrameId("Halcyon");
const std::uint64_t kVesper = Sim::FrameId("Vesper");

// The bay's half width, inside.
constexpr float kBay = 30.0f;


// A closed cube of twelve triangles, each facing in.
ShapeDefinition Bay()
{
	ShapeDefinition shape;
	shape.kind = ShapeKind::Mesh;
	for (const float x : {-kBay, kBay})
		for (const float y : {-kBay, kBay})
			for (const float z : {-kBay, kBay})
				shape.vertices.emplace_back(x, y, z);

	// Vertex index bits: 4 is x, 2 is y, 1 is z. Each face is wound counter-clockwise seen from
	// inside the cube.
	shape.indices = {0, 2, 3, 0, 3, 1, 4, 5, 7, 4, 7, 6, 0, 1, 5, 0, 5, 4,
	                 2, 6, 7, 2, 7, 3, 0, 4, 6, 0, 6, 2, 1, 3, 7, 1, 7, 5};
	return shape;
}


// The game's start-up, the same every run.
Physics::PhysicsWorld &Populate(Sim::SimWorld &world)
{
	RegisterTypes();
	world.RegisterComponent<Sim::Transform>();
	world.RegisterComponent<Sim::InFrame>();
	world.RegisterComponent<Spin>();
	world.RegisterSystem(
	    {"spin",
	     Ecs::TickPhase::Simulation,
	     Ecs::Access::Of<Spin>().Writing<Sim::Transform>(),
	     {},
	     [](entt::registry &registry, double step)
	     {
		     for (auto [entity, spin, transform] : registry.view<const Spin, Sim::Transform>().each())
			     transform.orientation = glm::normalize(
			         transform.orientation *
			         glm::angleAxis(spin.rate * step, glm::dvec3{0.0, 1.0, 0.0}));
	     }});

	Physics::PhysicsWorld &physics = Physics::PhysicsWorld::Attach(world);
	ShapeDefinition shape;
	physics.DefineShape("bay", Bay());
	shape.kind = ShapeKind::Box;
	shape.halfExtents = {6.0f, 0.5f, 1.0f};
	physics.DefineShape("paddle", shape);
	shape.halfExtents = {1.0f, 0.75f, 0.5f};
	physics.DefineShape("crate", shape);
	shape.kind = ShapeKind::Sphere;
	shape.radius = 1.25f;
	physics.DefineShape("ball", shape);
	shape.kind = ShapeKind::Capsule;
	shape.radius = 0.6f;
	shape.halfHeight = 1.4f;
	physics.DefineShape("capsule", shape);
	shape.kind = ShapeKind::Cylinder;
	shape.radius = 1.0f;
	shape.halfHeight = 0.8f;
	physics.DefineShape("drum", shape);
	shape.kind = ShapeKind::ConvexHull;
	shape.points = {
	    {0.0f, 2.0f, 0.0f},
	    {1.5f, -1.0f, 0.0f},
	    {-1.0f, -1.0f, 1.2f},
	    {-1.0f, -1.0f, -1.2f},
	    {0.3f, 0.2f, 0.9f}};
	physics.DefineShape("shard", shape);

	world.RegisterCommand<Launch>(
	    [](Sim::SimWorld &target, const Launch &command)
	    {
		    entt::registry &registry = target.Registry();
		    const entt::entity entity = registry.create();
		    registry.emplace<Sim::Transform>(entity, Sim::Transform{command.position});
		    registry.emplace<Sim::InFrame>(entity, command.system);
		    Body body;
		    body.kind = command.kind;
		    body.shape = command.shape;
		    body.mass = command.mass;
		    body.restitution = 0.6f;
		    body.friction = 0.4f;
		    registry.emplace<Body>(entity, body);
		    if (command.kind == BodyKind::Dynamic)
			    registry.emplace<Velocity>(entity, command.linear, command.angular);
		    if (command.spin != 0.0)
			    registry.emplace<Spin>(entity, command.spin);
	    });
	world.RegisterCommand<Push>(
	    [](Sim::SimWorld &target, const Push &command)
	    {
		    if (target.Registry().valid(command.body))
			    target.Registry().get<Velocity>(command.body).linear += command.linear;
	    });
	world.RegisterCommand<Scrap>(
	    [](Sim::SimWorld &target, const Scrap &command)
	    {
		    if (target.Registry().valid(command.body))
			    target.Registry().destroy(command.body);
	    });
	world.RegisterCommand<Refit>(
	    [](Sim::SimWorld &target, const Refit &command)
	    {
		    if (target.Registry().valid(command.body))
			    target.Registry().get<Body>(command.body).mass = command.mass;
	    });
	world.RegisterCommand<Transfer>(
	    [](Sim::SimWorld &target, const Transfer &command)
	    {
		    if (!target.Registry().valid(command.body))
			    return;
		    target.Registry().get<Sim::InFrame>(command.body).frame = command.system;
		    target.Registry().get<Sim::Transform>(command.body).position = command.position;
	    });
	return physics;
}


entt::entity Id(std::uint32_t identifier)
{
	return entt::entity{identifier};
}


void Feed(Sim::SimWorld &world, std::uint64_t step)
{
	Sim::CommandQueue &commands = world.Commands();
	switch (step)
	{
		case 0:
		{
			// 0: the bay. 1: the paddle, turning at half a turn a second.
			commands.Push(
			    Launch{"bay", BodyKind::Static, 0.0f, {0.0, 0.0, 0.0}, {}, {}, 0.0, kHalcyon});
			commands.Push(
			    Launch{
			        "paddle", BodyKind::Kinematic, 0.0f, {0.0, -10.0, 0.0}, {}, {}, 3.14159, kHalcyon});

			// 2 to 9: cargo, thrown.
			constexpr std::array kCargo{"crate", "ball",  "capsule", "drum",
			                            "shard", "crate", "ball",    "shard"};
			for (std::size_t index = 0; index < kCargo.size(); ++index)
			{
				const auto offset = static_cast<double>(index) - 3.5;
				const auto speed = static_cast<float>(index);
				commands.Push(
				    Launch{
				        kCargo[index],
				        BodyKind::Dynamic,
				        200.0f + 50.0f * speed,
				        {offset * 6.0, 5.0 + offset, -offset * 2.0},
				        {12.0f - 3.0f * speed, -8.0f + speed, 4.0f * (speed - 4.0f)},
				        {0.5f * speed, 1.0f, -0.25f * speed},
				        0.0,
				        kHalcyon});
			}

			// 10 and 11: two crates meeting in Vesper, at the coordinates the bay has in Halcyon.
			commands.Push(
			    Launch{
			        "crate",
			        BodyKind::Dynamic,
			        500.0f,
			        {-10.0, 0.0, 0.0},
			        {6.0f, 0.0f, 0.0f},
			        {},
			        0.0,
			        kVesper});
			commands.Push(
			    Launch{
			        "crate",
			        BodyKind::Dynamic,
			        500.0f,
			        {10.0, 0.2, 0.0},
			        {-6.0f, 0.0f, 0.0f},
			        {},
			        0.0,
			        kVesper});
			break;
		}
		case 40: commands.Push(Push{Id(3), {0.0f, 25.0f, 0.0f}}); break;
		case 90: commands.Push(Scrap{Id(5)}); break;
		case 120:
			// The first takes the scrapped entity's index, with its next version.
			commands.Push(
			    Launch{
			        "drum",
			        BodyKind::Dynamic,
			        300.0f,
			        {0.0, 20.0, 0.0},
			        {0.0f, -30.0f, 2.0f},
			        {3.0f, 0.0f, 0.0f},
			        0.0,
			        kHalcyon});
			commands.Push(
			    Launch{
			        "ball",
			        BodyKind::Dynamic,
			        120.0f,
			        {20.0, 0.0, 20.0},
			        {-15.0f, 1.0f, -15.0f},
			        {},
			        0.0,
			        kHalcyon});
			commands.Push(
			    Launch{
			        "shard",
			        BodyKind::Dynamic,
			        90.0f,
			        {-20.0, 15.0, 5.0},
			        {9.0f, -9.0f, 0.0f},
			        {0.0f, 4.0f, 0.0f},
			        0.0,
			        kHalcyon});
			break;
		case 150: commands.Push(Refit{Id(4), 2000.0f}); break;
		case 200: commands.Push(Transfer{Id(6), kVesper, {0.0, 8.0, 0.0}}); break;
		case 250: commands.Push(Transfer{Id(7), Sim::kNoFrame, {0.0, 0.0, 0.0}}); break;
		default: break;
	}
}


void Run(Sim::SimWorld &world, std::uint64_t until)
{
	while (world.Clock().Step() < until)
	{
		Feed(world, world.Clock().Step());
		world.Step();
	}
}


// Where physics' part of a save begins: its layout, its count of worlds and the first world's
// frame. It runs to the save's end, physics being the world's one service.
std::size_t PhysicsPart(const std::vector<std::byte> &save)
{
	std::array<std::byte, 2 + 4 + 8> head{};
	const std::uint16_t layout = 6;
	const std::uint32_t worlds = 2;
	const std::uint64_t frame = std::min(kHalcyon, kVesper);
	std::memcpy(&head[0], &layout, sizeof layout);
	std::memcpy(&head[2], &worlds, sizeof worlds);
	std::memcpy(&head[6], &frame, sizeof frame);
	const auto found = std::ranges::search(save, head);
	REQUIRE(!found.empty());
	REQUIRE(std::ranges::search(found.end(), save.end(), head.begin(), head.end()).empty());
	return static_cast<std::size_t>(found.begin() - save.begin());
}


// Whether the world loads the save; one it loads is stepped on, which a record Jolt would assert
// on would fail by asserting.
bool LoadsAndSteps(Sim::SimWorld &world, const std::vector<std::byte> &save)
{
	try
	{
		world.Load(save);
	}
	catch (const Serialise::FormatError &)
	{
		return false;
	}
	Run(world, 190);
	return true;
}
} // namespace


TEST_CASE("Physics replay: bodies collide, and the same commands give the same state in every build")
{
	Sim::SimWorld first{kStep, kSeed};
	Sim::SimWorld second{kStep, kSeed};
	const Physics::PhysicsWorld &physics = Populate(first);
	Populate(second);
	Run(first, kSteps);
	Run(second, kSteps);
	CHECK(first.Save() == second.Save());

	// The bay holds what was thrown in it: every body in Halcyon is inside it, having hit its walls
	// many times over five seconds at up to 30 m/s.
	const entt::registry &registry = first.Registry();
	int inside = 0;
	for (auto [entity, body, transform, system] :
	     registry.view<const Body, const Sim::Transform, const Sim::InFrame>().each())
	{
		if (system.frame != kHalcyon || body.kind != BodyKind::Dynamic)
			continue;
		CAPTURE(entt::to_integral(entity));
		CHECK(glm::all(glm::lessThan(glm::abs(transform.position), glm::dvec3{kBay})));
		++inside;
	}
	CHECK(inside == 8);
	CHECK(physics.BodyCount(kHalcyon) == 10);
	CHECK(physics.BodyCount(kVesper) == 3);

	// Vesper's crates met and parted, at the coordinates where the bay's walls are in Halcyon.
	CHECK(registry.get<Velocity>(Id(10)).linear.x < 0.0f);
	CHECK(registry.get<Velocity>(Id(11)).linear.x > 0.0f);

	// Recorded from a Debug build and checked by the Release suite and under the sanitisers too: a
	// change here is a change to physics' results or to what a save holds, and either is a
	// decision, not drift.
	// Pinned again in the space extraction's slice 7 for the saved names alone: with the old names, the
	// world's version 4 and the dropped storages put back, it hashes as before. Pinned again when saves
	// stopped holding Jolt's state, for the saved bytes alone: with layout 5, Jolt's version and its
	// state written back, it hashes as before.
	CHECK(first.StateHash() == 0xae7edfaeb238f587ull);
}


TEST_CASE("Physics replay: a world saved part-way and loaded saves the same, and two loads step alike")
{
	Sim::SimWorld original{kStep, kSeed};
	Populate(original);
	Run(original, 130);

	// Commands still queued are part of the save.
	Feed(original, 150);
	const std::vector<std::byte> save = original.Save();

	Sim::SimWorld loaded{kStep, 1};
	const Physics::PhysicsWorld &physics = Populate(loaded);
	loaded.Load(save);
	CHECK(loaded.Save() == save);
	CHECK(physics.BodyCount() == 14);

	// A load makes each body again from its record, so it is not the world saved, but every load of
	// one save is the same world, and steps on to the same bytes.
	Sim::SimWorld twin{kStep, 1};
	Populate(twin);
	twin.Load(save);
	Run(loaded, kSteps);
	Run(twin, kSteps);
	CHECK(twin.Save() == loaded.Save());
}


TEST_CASE("Physics replay: the recorded commands replay a session from its start")
{
	Sim::SimWorld session{kStep, kSeed};
	Populate(session);
	session.SetRecording(true);
	Run(session, kSteps);
	const std::vector<Sim::AppliedCommand> &recorded = session.Recorded();
	REQUIRE(recorded.size() == 20);

	Sim::SimWorld replay{kStep, kSeed};
	Populate(replay);
	std::size_t next = 0;
	while (replay.Clock().Step() < kSteps)
	{
		for (; next < recorded.size() && recorded[next].step == replay.Clock().Step(); ++next)
			replay.Commands().Push(recorded[next].command);
		replay.Step();
	}
	CHECK(replay.StateHash() == session.StateHash());
}


TEST_CASE("Physics replay: a save naming a shape this world does not define is refused")
{
	Sim::SimWorld original{kStep, kSeed};
	Populate(original);
	Run(original, 10);
	const std::vector<std::byte> save = original.Save();

	Sim::SimWorld bare{kStep, kSeed};
	RegisterTypes();
	bare.RegisterComponent<Sim::Transform>();
	bare.RegisterComponent<Sim::InFrame>();
	bare.RegisterComponent<Spin>();
	Physics::PhysicsWorld &physics = Physics::PhysicsWorld::Attach(bare);
	const std::uint64_t before = bare.StateHash();
	CHECK_THROWS_WITH_AS(
	    bare.Load(save), doctest::Contains("cannot be a body: it names shape"), Serialise::FormatError);
	CHECK(bare.StateHash() == before);
	CHECK(physics.BodyCount() == 0);

	// Cut short anywhere, it is refused, and the world it was loaded into is as it was.
	Sim::SimWorld loaded{kStep, kSeed};
	Populate(loaded);
	Run(loaded, 5);
	const std::uint64_t ran = loaded.StateHash();
	for (const std::size_t size : {save.size() / 3, save.size() / 2, save.size() - 40, save.size() - 1})
	{
		CAPTURE(size);
		CHECK_THROWS_AS(loaded.Load(std::span{save}.first(size)), Serialise::FormatError);
		CHECK(loaded.StateHash() == ran);
	}
}


TEST_CASE("Physics replay: physics' records cut short or corrupted are refused, or load and step on")
{
	// Saved at step 180, as three pairs touch. A save may come from another player, and its records
	// are all physics makes its bodies from.
	Sim::SimWorld original{kStep, kSeed};
	Populate(original);
	Run(original, 180);
	const std::vector<std::byte> save = original.Save();
	const std::size_t physics = PhysicsPart(save);

	// One world loads every save in turn: a refused load leaves it as it was, and an accepted one is
	// stepped on, which a body Jolt should not have been given would fail by asserting.
	Sim::SimWorld loaded{kStep, 1};
	Populate(loaded);
	const auto load = [&loaded](const std::vector<std::byte> &bytes)
	{ return LoadsAndSteps(loaded, bytes); };
	const auto set = [](std::vector<std::byte> &bytes, std::size_t at, std::uint32_t value)
	{ std::memcpy(&bytes[at], &value, std::min(sizeof value, bytes.size() - at)); };
	REQUIRE(load(save));

	// Cut short anywhere in physics' part, it is refused, at every fourth byte.
	for (std::size_t size = physics; size < save.size(); size += 4)
	{
		CAPTURE(size);
		CHECK_FALSE(load({save.begin(), save.begin() + static_cast<std::ptrdiff_t>(size)}));
	}

	// Each byte with a bit flipped, or made a bool's byte that is neither 0 nor 1, or the start of a
	// count, an index or a value set huge or small, in turn: each is refused, or loads and steps.
	std::vector<std::byte> changed;
	for (std::size_t at = physics; at < save.size(); ++at)
	{
		CAPTURE(at);
		changed.assign(save.begin(), save.end());
		switch (at % 4)
		{
			case 0: changed[at] ^= std::byte{1} << (at / 4 % 8); break;
			case 1: changed[at] = std::byte{2}; break;
			case 2: set(changed, at, 0xffffffffu); break;
			default: set(changed, at, static_cast<std::uint32_t>(at / 4 % 16)); break;
		}
		load(changed);
	}
}


TEST_CASE("Physics replay: a body's record Jolt would assert on as it made the body is refused")
{
	// Placed past Jolt's range, turned by no rotation, or moving faster than a float squares (the
	// save fuzz target's record-bounds.bin and velocity-square.bin). Each value is the last
	// copy of the body's in the save: its component comes first, then its record. The paddle turns
	// where it was launched.
	Sim::SimWorld original{kStep, kSeed};
	Populate(original);
	Run(original, 180);
	const std::vector<std::byte> save = original.Save();
	const std::size_t physics = PhysicsPart(save);
	const auto inRecord = [&](const auto &value)
	{
		const auto *bytes = reinterpret_cast<const std::byte *>(&value);
		const auto found = std::ranges::find_end(save, std::span{bytes, sizeof value});
		REQUIRE(found.begin() - save.begin() >= static_cast<std::ptrdiff_t>(physics));
		return static_cast<std::size_t>(found.begin() - save.begin());
	};
	const std::size_t place = inRecord(glm::dvec3{0.0, -10.0, 0.0});
	const std::size_t turn = inRecord(original.Registry().get<Sim::Transform>(Id(1)).orientation);
	const std::size_t moving = inRecord(original.Registry().get<Velocity>(Id(2)).linear);
	const auto changed = [&](std::size_t at, auto value)
	{
		std::vector<std::byte> bytes = save;
		std::memcpy(&bytes[at], &value, sizeof value);
		return bytes;
	};

	Sim::SimWorld loaded{kStep, 1};
	Populate(loaded);
	REQUIRE(LoadsAndSteps(loaded, save));
	CHECK_THROWS_WITH_AS(
	    loaded.Load(changed(place, 2.0e15)), doctest::Contains("Jolt's broad phase holds"),
	    Serialise::FormatError);
	CHECK_THROWS_WITH_AS(
	    loaded.Load(changed(place + sizeof(double), std::numeric_limits<double>::quiet_NaN())),
	    doctest::Contains("Jolt's broad phase holds"), Serialise::FormatError);
	CHECK_THROWS_WITH_AS(
	    loaded.Load(changed(turn, glm::dquat{0.0, 0.0, 0.0, 0.0})),
	    doctest::Contains("which is not a rotation"), Serialise::FormatError);
	CHECK_THROWS_WITH_AS(
	    loaded.Load(changed(moving, 1.0e20f)), doctest::Contains("whose square a float cannot hold"),
	    Serialise::FormatError);
	CHECK_THROWS_WITH_AS(
	    loaded.Load(changed(moving, std::numeric_limits<float>::infinity())),
	    doctest::Contains("velocity that is not finite"), Serialise::FormatError);

	// A frame's own world away from its frame, or moving, which the step would carry its bodies by.
	// Its origin follows the first world's frame and its local frame, which is none.
	const std::size_t origin = physics + 2 + 4 + 8 + 4;
	CHECK_THROWS_WITH_AS(
	    loaded.Load(changed(origin, 1.0)), doctest::Contains("which it cannot be"),
	    Serialise::FormatError);
	CHECK_THROWS_WITH_AS(
	    loaded.Load(changed(origin + sizeof(glm::dvec3), std::numeric_limits<double>::infinity())),
	    doctest::Contains("which it cannot be"), Serialise::FormatError);

	// Far out but in range, and fast but within what Jolt clamps, it loads and steps.
	CHECK(LoadsAndSteps(loaded, changed(place, 1.0e12)));
	CHECK(LoadsAndSteps(loaded, changed(moving, 1.0e18f)));
}


TEST_CASE("Physics replay: a loaded world is made again from its records, and steps on near the saved")
{
	// Saved at step 180, as three pairs touch: a ball and a shard against the bay's walls, and the
	// drum launched at step 120 against the turning paddle.
	Sim::SimWorld original{kStep, kSeed};
	Physics::PhysicsWorld &saving = Populate(original);
	Run(original, 180);
	REQUIRE(saving.Touching(Id(0)).size() == 2);
	REQUIRE(saving.Touching(Id(1)).size() == 1);
	const std::vector<std::byte> save = original.Save();

	Sim::SimWorld loaded{kStep, 1};
	const Physics::PhysicsWorld &physics = Populate(loaded);
	loaded.Load(save);
	CHECK(loaded.Save() == save);
	CHECK(physics.BodyCount() == 14);
	for (const entt::entity entity : original.Registry().view<const Body>())
	{
		CAPTURE(entt::to_integral(entity));
		CHECK(physics.Touching(entity) == saving.Touching(entity));
	}

	// Without the contacts Jolt warm-starts from it is not the world saved, but near it: 2 nm out
	// after a step, 57 µm by step 300 (measured), the same pairs beginning and ending to touch in
	// each step, though where and how hard they meet is as near and no nearer.
	double farthest = 0.0;
	for (std::uint64_t step = 181; step <= kSteps; ++step)
	{
		Run(original, step);
		Run(loaded, step);
		CAPTURE(step);
		const auto pairs = [](const std::vector<Physics::ContactEvent> &contacts)
		{
			std::vector<std::tuple<Physics::ContactPhase, entt::entity, entt::entity>> pairs;
			pairs.reserve(contacts.size());
			for (const Physics::ContactEvent &contact : contacts)
				pairs.emplace_back(contact.phase, contact.first, contact.second);
			return pairs;
		};
		CHECK(pairs(physics.Contacts()) == pairs(saving.Contacts()));
		for (auto [entity, body, transform] :
		     original.Registry().view<const Body, const Sim::Transform>().each())
			if (body.kind == BodyKind::Dynamic)
				farthest = std::max(
				    farthest,
				    glm::distance(
				        transform.position, loaded.Registry().get<Sim::Transform>(entity).position));
	}
	CHECK(farthest > 0.0);
	CHECK(farthest < 1.0e-4);
}
