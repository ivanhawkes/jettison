#include "Fixture.h"

#include <doctest/doctest.h>
#include <glm/gtc/quaternion.hpp>

#include <jettison/math/Random.h>
#include <jettison/physics/Components.h>
#include <jettison/physics/Joint.h>
#include <jettison/physics/PhysicsWorld.h>
#include <jettison/serialise/Archive.h>
#include <jettison/sim/Events.h>
#include <jettison/sim/SimWorld.h>
#include <jettison/sim/Snapshot.h>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <functional>
#include <limits>
#include <memory>
#include <numbers>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

using namespace Jettison;
using namespace Jettison::PhysicsTests;
using Physics::Joint;
using Physics::JointAim;
using Physics::JointBreak;
using Physics::JointBroken;
using Physics::JointDrive;
using Physics::JointKind;

namespace
{
const std::uint64_t kRoom = Sim::FrameId("room");
constexpr float kPi = std::numbers::pi_v<float>;

// Turns a joint's X, which a hinge turns about, along Z.
const glm::quat kAboutZ = glm::angleAxis(-kPi / 2.0f, glm::vec3{0.0f, 1.0f, 0.0f});


class RoomModel final : public Physics::FrameModel
{
  public:
	explicit RoomModel(const glm::dvec3 &gravity) : m_gravity{gravity}
	{
	}


	bool HasBody(std::string_view body) const override
	{
		return body == "platform";
	}


	Sim::Transform BodyAt(std::string_view /*body*/, double simSeconds) const override
	{
		return {glm::dvec3{100.0 + simSeconds, 0.0, 0.0}};
	}


	std::function<glm::dvec3(const glm::dvec3 &)> GravityAt(double /*simSeconds*/) const override
	{
		return [this](const glm::dvec3 &) { return m_gravity; };
	}

  private:
	glm::dvec3 m_gravity;
};


struct Room
{
	explicit Room(
	    const glm::dvec3 &gravity = kGravity, bool joints = true, std::uint32_t threads = 0)
	{
		Prepare(world);
		Physics::PhysicsSettings settings;
		settings.threads = threads;
		physics = &Physics::PhysicsWorld::Attach(world, settings);
		if (joints)
			physics->AttachJoints(world);
		world.RegisterComponent<Sim::ControlledBy>();
		physics->DefineFrame(kRoom, std::make_unique<RoomModel>(gravity));
		physics->DefineShape("box", Box({0.5f, 0.1f, 0.1f}));
		physics->DefineShape("block", Box({0.25f, 0.25f, 0.25f}));

		// Its middle, and so its centre of mass, off its body's origin, as a door's is from its hinge.
		Physics::ShapeDefinition door = Box({0.6f, 1.0f, 0.05f});
		door.offset = {0.6f, 0.0f, 0.03f};
		physics->DefineShape("door", door);
	}


	entt::entity Body(
	    std::string shape, const glm::dvec3 &at, float mass = 10.0f,
	    Physics::BodyKind kind = Physics::BodyKind::Dynamic)
	{
		entt::registry &registry = world.Registry();
		const entt::entity entity = registry.create();
		registry.emplace<Sim::Transform>(entity, Sim::Transform{at});
		registry.emplace<Sim::InFrame>(entity, kRoom);
		registry.emplace<Physics::Body>(entity, Physics::Body{kind, std::move(shape), mass});
		return entity;
	}


	entt::entity Join(const Joint &joint, const std::optional<JointDrive> &drive = std::nullopt)
	{
		const entt::entity entity = world.Registry().create();
		world.Registry().emplace<Joint>(entity, joint);
		if (drive)
			world.Registry().emplace<JointDrive>(entity, *drive);
		return entity;
	}


	const Sim::Transform &At(entt::entity entity) const
	{
		return world.Registry().get<Sim::Transform>(entity);
	}


	// Where a point of a body is.
	glm::dvec3 Point(entt::entity entity, const glm::dvec3 &local) const
	{
		return Sim::ToWorld(At(entity), local);
	}


	std::vector<JointBroken> Broken()
	{
		std::vector<JointBroken> broken;
		for (const Sim::SimEvent &event : world.Events().Take())
			if (const auto *found = event.event.try_cast<const JointBroken>())
				broken.push_back(*found);
		return broken;
	}

	Sim::SimWorld world{kStep, 7};
	Physics::PhysicsWorld *physics{nullptr};
};


// A door hung on the world by its edge, its hinge upright, its angle none as it is made.
Joint DoorHinge(entt::entity door, const glm::vec3 &at)
{
	const glm::quat upright = glm::angleAxis(kPi / 2.0f, glm::vec3{0.0f, 0.0f, 1.0f});
	return {
	    .kind = JointKind::Hinge, .first = {entt::null, at, upright}, .second = {door, {}, upright}};
}


double DoorAngle(const Room &room, entt::entity door)
{
	const glm::dvec3 along = room.At(door).orientation * glm::dvec3{1.0, 0.0, 0.0};
	return std::atan2(-along.z, along.x);
}


// A pendulum: a box that swings about its end, held by a hinge along Z at a point of the world.
Joint PendulumHinge(entt::entity box, const glm::vec3 &at)
{
	return {
	    .kind = JointKind::Hinge,
	    .first = {entt::null, at, kAboutZ},
	    .second = {box, {-0.5f, 0.0f, 0.0f}, kAboutZ}};
}


// A chain of boxes swung from the world, one end of each on the last's, by hinges with limits hard and
// soft, and a door and a slider on motors and a rope beside it. None touches another, or comes to rest:
// the impulses of contacts and how long a body has been still are not in a save (docs/physics.md).
struct Machine
{
	std::vector<entt::entity> bodies;
	std::vector<entt::entity> joints;
};


Machine MakeMachine(Room &room)
{
	Machine machine;
	for (int link = 0; link < 4; ++link)
	{
		machine.bodies.push_back(
		    room.Body("box", {link + 0.5, 5.0, 0.0}, 10.0f + 3.0f * static_cast<float>(link)));

		// So they meet nothing when a joint between them is gone: a contact's impulses are not saved.
		room.world.Registry().get<Physics::Body>(machine.bodies.back()).group = 1;
	}
	machine.bodies.push_back(room.Body("door", {0.0, 1.0, 5.0}, 30.0f));
	machine.bodies.push_back(room.Body("block", {8.0, 3.0, 0.0}, 5.0f));
	machine.bodies.push_back(room.Body("block", {12.0, 3.0, 0.3}, 5.0f));

	machine.joints.push_back(room.Join(PendulumHinge(machine.bodies[0], {0.0f, 5.0f, 0.0f})));
	for (std::size_t link = 1; link < 4; ++link)
		machine.joints.push_back(room.Join(
		    {.kind = JointKind::Hinge,
		     .first = {machine.bodies[link - 1], {0.5f, 0.0f, 0.0f}, kAboutZ},
		     .second = {machine.bodies[link], {-0.5f, 0.0f, 0.0f}, kAboutZ},
		     .limits = Physics::JointLimits{-0.6f, 0.6f, {link == 2 ? 4.0f : 0.0f, 0.3f}}}));
	Joint door = DoorHinge(machine.bodies[4], {0.0f, 1.0f, 5.0f});
	door.motor = Physics::JointMotor{400.0f, {0.8f, 0.01f}};
	machine.joints.push_back(room.Join(door, JointDrive{JointAim::Position, 1.2f}));
	Joint slider{
	    .kind = JointKind::Slider,
	    .first =
	        {entt::null, {8.0f, 3.0f, 0.0f}, glm::angleAxis(kPi / 2.0f, glm::vec3{0.0f, 0.0f, 1.0f})},
	    .second = {machine.bodies[5], {}, glm::angleAxis(kPi / 2.0f, glm::vec3{0.0f, 0.0f, 1.0f})},
	    .limits = Physics::JointLimits{-1.0f, 1.0f, {2.0f, 0.1f}},
	    .motor = Physics::JointMotor{200.0f, {0.7f, 0.0f}}};
	machine.joints.push_back(room.Join(slider, JointDrive{JointAim::Position, 0.3f}));
	machine.joints.push_back(room.Join(
	    {.kind = JointKind::Distance,
	     .first = {entt::null, {12.0f, 5.0f, 0.0f}},
	     .second = {machine.bodies[6], {0.0f, 0.25f, 0.1f}},
	     .limits = Physics::JointLimits{0.5f, 2.0f}}));
	return machine;
}


std::vector<std::byte> StateOf(const Room &room)
{
	return room.world.Save();
}
} // namespace


TEST_CASE("Joints: a hinge swings as a pendulum does, about its axis alone")
{
	Room room;
	const entt::entity box = room.Body("box", {0.5, 5.0, 0.0});
	room.Join(PendulumHinge(box, {0.0f, 5.0f, 0.0f}));
	double lowest = 0.0;
	double farthest = 0.0;
	for (int step = 0; step < 300; ++step)
	{
		room.world.Step();
		const glm::dvec3 held = room.Point(box, {-0.5, 0.0, 0.0});
		CHECK(glm::distance(held, glm::dvec3{0.0, 5.0, 0.0}) < 0.005);
		CHECK(std::abs(room.At(box).position.z) < 1.0e-4);
		lowest = std::min(lowest, room.At(box).position.y - 5.0);
		farthest = std::min(farthest, room.At(box).position.x);
	}
	CHECK(lowest == doctest::Approx(-0.5).epsilon(0.01));
	CHECK(farthest < -0.45);
	CHECK(farthest > -0.51);
}


TEST_CASE("Joints: a fixed joint holds two bodies as one, and one body to the world")
{
	Room room;
	const entt::entity held = room.Body("box", {0.0, 5.0, 0.0});
	const entt::entity hung = room.Body("block", {0.75, 5.0, 0.0});
	room.Join({.first = {entt::null, {0.0f, 5.0f, 0.0f}}, .second = {held}});
	room.Join({.first = {held, {0.5f, 0.0f, 0.0f}}, .second = {hung, {-0.25f, 0.0f, 0.0f}}});
	Run(room.world, 3.0);
	CHECK(glm::distance(room.At(held).position, glm::dvec3{0.0, 5.0, 0.0}) < 0.005);
	CHECK(glm::distance(room.At(hung).position, glm::dvec3{0.75, 5.0, 0.0}) < 0.02);
	CHECK(std::abs(room.At(hung).orientation.w) > 0.9995);
}


TEST_CASE("Joints: a distance joint is a rope, and a rod where its limits are one")
{
	Room room;
	const entt::entity roped = room.Body("block", {0.0, 5.0, 0.0});
	const entt::entity rodded = room.Body("block", {4.0, 5.0, 0.0});
	room.Join(
	    {.kind = JointKind::Distance,
	     .first = {entt::null, {0.0f, 5.0f, 0.0f}},
	     .second = {roped},
	     .limits = Physics::JointLimits{0.0f, 2.0f}});
	room.Join(
	    {.kind = JointKind::Distance,
	     .first = {entt::null, {3.0f, 5.0f, 0.0f}},
	     .second = {rodded},
	     .limits = Physics::JointLimits{1.0f, 1.0f}});
	Run(room.world, 0.3);
	CHECK(room.At(roped).position.y == doctest::Approx(5.0 - 0.5 * 9.81 * 0.09).epsilon(0.02));
	for (int step = 0; step < 240; ++step)
	{
		room.world.Step();
		CHECK(
		    glm::distance(room.At(rodded).position, glm::dvec3{3.0, 5.0, 0.0}) ==
		    doctest::Approx(1.0).epsilon(0.01));
	}
	CHECK(room.At(roped).position.y == doctest::Approx(3.0).epsilon(0.01));
}


TEST_CASE("Joints: a slider travels its axis alone, to its limits, and gives past them on a spring")
{
	Room room;
	const glm::quat up = glm::angleAxis(kPi / 2.0f, glm::vec3{0.0f, 0.0f, 1.0f});
	const auto slider = [&](double x, const Physics::JointSpring &spring)
	{
		const entt::entity block = room.Body("block", {x, 5.0, 0.0});
		room.Join(
		    {.kind = JointKind::Slider,
		     .first = {entt::null, {static_cast<float>(x), 5.0f, 0.0f}, up},
		     .second = {block, {}, up},
		     .limits = Physics::JointLimits{-1.0f, 0.5f, spring}});
		return block;
	};
	const entt::entity hard = slider(0.0, {});
	const entt::entity soft = slider(3.0, {1.0f, 0.5f});
	Run(room.world, 6.0);
	CHECK(room.At(hard).position.y == doctest::Approx(4.0).epsilon(0.002));

	// By g / (2πf)² under its weight.
	CHECK(room.At(soft).position.y == doctest::Approx(4.0 - 9.81 / (4.0 * kPi * kPi)).epsilon(0.005));
	CHECK(std::abs(room.At(soft).position.x - 3.0) < 1.0e-3);
}


TEST_CASE("Joints: a motor turns at a velocity and to a position, held to its limits and its load")
{
	Room room{glm::dvec3{0.0}};
	const entt::entity door = room.Body("door", {0.0, 1.0, 0.0});
	Joint hinge = DoorHinge(door, {0.0f, 1.0f, 0.0f});
	hinge.limits = Physics::JointLimits{-1.5f, 1.5f};
	hinge.motor = Physics::JointMotor{500.0f, {2.0f, 1.0f}};
	const entt::entity joint = room.Join(hinge);
	const auto drive = [&](const JointDrive &asked)
	{ room.world.Commands().Push(Physics::DriveJoint{{}, joint, asked}); };
	Run(room.world, 1.0);
	CHECK(DoorAngle(room, door) == 0.0);
	CHECK(room.physics->Asleep(door));

	// A command wakes what it drives.
	drive({JointAim::Velocity, 0.5f});
	Run(room.world, 1.0);
	CHECK(DoorAngle(room, door) == doctest::Approx(0.5).epsilon(0.05));
	drive({JointAim::Position, -1.0f});
	Run(room.world, 3.0);
	CHECK(DoorAngle(room, door) == doctest::Approx(-1.0).epsilon(0.01));
	drive({JointAim::Position, 3.0f});
	Run(room.world, 3.0);
	CHECK(DoorAngle(room, door) == doctest::Approx(1.5).epsilon(0.01));

	// Off, it swings on, and a weak motor does not hold what a strong one does.
	drive({JointAim::Off, 0.0f});
	room.world.Step();
	room.world.Registry().get<Physics::Velocity>(door).angular.y = -1.0f;
	room.world.Registry().get<Physics::Velocity>(door).linear.x = 0.6f;
	Run(room.world, 1.0);
	CHECK(DoorAngle(room, door) < 1.0);
}


TEST_CASE("Joints: a motor is driven by who commands the joint, to what is a target")
{
	Room room;
	const entt::entity box = room.Body("box", {0.5, 5.0, 0.0});
	Joint hinge = PendulumHinge(box, {0.0f, 5.0f, 0.0f});
	const entt::entity plain = room.Join(hinge);
	hinge.motor = Physics::JointMotor{10.0f};
	const entt::entity driven = room.Join(hinge);
	const Sim::Controller owner{Sim::ControllerKind::Player, 1};
	const Sim::Controller other{Sim::ControllerKind::Player, 2};
	room.world.Registry().emplace<Sim::ControlledBy>(driven, owner);
	const JointDrive asked{JointAim::Velocity, 1.0f};
	room.world.Commands().Push(Physics::DriveJoint{other, driven, asked});
	room.world.Commands().Push(Physics::DriveJoint{owner, plain, asked});
	room.world.Commands().Push(
	    Physics::DriveJoint{
	        owner, driven, {JointAim::Position, std::numeric_limits<float>::quiet_NaN()}});
	room.world.Commands().Push(Physics::DriveJoint{owner, box, asked});
	room.world.Commands().Push(Physics::DriveJoint{owner, driven, asked});
	room.world.Step();
	std::vector<std::string> refusals;
	for (const Sim::SimEvent &event : room.world.Events().Take())
		if (const auto *refused = event.event.try_cast<const Physics::DriveJointRefused>())
			refusals.push_back(refused->reason.key);
	CHECK(
	    refusals == std::vector<std::string>{
	                    "reason.physics.not_controller", "reason.physics.no_motor",
	                    "reason.physics.not_an_aim"});
	CHECK(room.world.Registry().get<JointDrive>(driven) == asked);
	CHECK_FALSE(room.world.Registry().all_of<JointDrive>(plain));
}


TEST_CASE("Joints: a joint breaks at its load, not under it, and says so once")
{
	// A block of 10 kg hangs by 98.1 N.
	for (const bool strong : {true, false})
	{
		CAPTURE(strong);
		Room room;
		const entt::entity block = room.Body("block", {0.0, 5.0, 0.0});
		const entt::entity joint = room.Join(
		    {.first = {entt::null, {0.0f, 5.0f, 0.0f}},
		     .second = {block},
		     .breakForce = strong ? 99.0f : 97.0f});
		Run(room.world, 0.5);
		const std::vector<JointBroken> broken = room.Broken();
		CHECK(room.world.Registry().all_of<Joint>(joint) == strong);
		if (strong)
		{
			CHECK(broken.empty());
			CHECK(room.At(block).position.y == doctest::Approx(5.0).epsilon(0.001));
			continue;
		}
		REQUIRE(broken.size() == 1);
		CHECK(broken[0].joint == joint);
		CHECK(broken[0].first == entt::entity{entt::null});
		CHECK(broken[0].second == block);
		CHECK(broken[0].reason == JointBreak::Load);
		CHECK(broken[0].force == doctest::Approx(98.1).epsilon(0.01));
		CHECK(broken[0].torque < 0.01f);
		CHECK(room.At(block).position.y < 4.0);
	}

	// By a torque: the same block held half a metre from the joint.
	Room room;
	const entt::entity block = room.Body("block", {0.5, 5.0, 0.0});
	room.Join(
	    {.first = {entt::null, {0.0f, 5.0f, 0.0f}},
	     .second = {block, {-0.5f, 0.0f, 0.0f}},
	     .breakTorque = 40.0f});
	Run(room.world, 0.5);
	const std::vector<JointBroken> broken = room.Broken();
	REQUIRE(broken.size() == 1);
	CHECK(broken[0].torque > 40.0f);
	CHECK(broken[0].torque < 60.0f);
}


TEST_CASE("Joints: a joint breaks as an end goes, or leaves for another frame, with why")
{
	Room room{glm::dvec3{0.0}};
	std::vector<entt::entity> blocks;
	for (int block = 0; block < 4; ++block)
		blocks.push_back(room.Body("block", {2.0 * block, 0.0, 0.0}));
	std::vector<entt::entity> joints;
	for (std::size_t block = 0; block < 3; ++block)
		joints.push_back(room.Join(
		    {.kind = JointKind::Distance,
		     .first = {blocks[block]},
		     .second = {blocks[block + 1]},
		     .limits = Physics::JointLimits{1.0f, 3.0f}}));
	room.world.Step();
	CHECK(room.Broken().empty());

	entt::registry &registry = room.world.Registry();
	registry.destroy(blocks[0]);
	registry.emplace<Physics::LocalFrame>(blocks[3], "platform");
	room.world.Step();
	const std::vector<JointBroken> broken = room.Broken();
	REQUIRE(broken.size() == 2);
	CHECK(broken[0].joint == joints[0]);
	CHECK(broken[0].reason == JointBreak::EndGone);
	CHECK(broken[0].first == blocks[0]);
	CHECK(broken[0].force == 0.0f);
	CHECK(broken[1].joint == joints[2]);
	CHECK(broken[1].reason == JointBreak::Parted);
	CHECK(registry.all_of<Joint>(joints[1]));
	CHECK_FALSE(registry.all_of<Joint>(joints[0]));

	// Both carried over at once, a joint between them holds.
	for (const entt::entity block : {blocks[1], blocks[2]})
		registry.emplace<Physics::LocalFrame>(block, "platform");
	room.world.Step();
	CHECK(room.Broken().empty());
	CHECK(registry.all_of<Joint>(joints[1]));

	// One taken off by the game says nothing.
	registry.remove<Joint>(joints[1]);
	Run(room.world, 0.1);
	CHECK(room.Broken().empty());
}


TEST_CASE("Joints: joined bodies meet each other only where the joint says so")
{
	for (const bool collide : {false, true})
	{
		CAPTURE(collide);
		Room room{glm::dvec3{0.0}};
		const entt::entity first = room.Body("block", {0.0, 0.0, 0.0});
		const entt::entity second = room.Body("block", {0.8, 0.0, 0.0});
		const entt::entity joint = room.Join(
		    {.kind = JointKind::Distance,
		     .first = {first},
		     .second = {second},
		     .limits = Physics::JointLimits{0.0f, 5.0f},
		     .collide = collide});
		room.world.Step();
		room.world.Registry().get<Physics::Velocity>(second).linear.x = -1.0f;
		Run(room.world, 0.5);
		CHECK((room.At(second).position.x - room.At(first).position.x > 0.45) == collide);

		// Unjoined, they part again if they are in one another.
		room.world.Registry().destroy(joint);
		Run(room.world, 2.0);
		CHECK(std::abs(room.At(second).position.x - room.At(first).position.x) > 0.45);
	}
}


TEST_CASE("Joints: a hanging body rests, and wakes as what it hangs from goes")
{
	Room room;
	const entt::entity beam =
	    room.Body("block", {0.0, 5.0, 0.0}, 0.0f, Physics::BodyKind::Static);
	const entt::entity box = room.Body("block", {0.0, 4.0, 0.0});
	room.Join(
	    {.kind = JointKind::Distance,
	     .first = {beam},
	     .second = {box, {0.0f, 0.25f, 0.0f}},
	     .limits = Physics::JointLimits{0.0f, 0.75f}});
	Run(room.world, 10.0);
	REQUIRE(room.physics->Asleep(box));
	const double rested = room.At(box).position.y;
	room.world.Registry().get<Sim::Transform>(beam).position.y = 6.0;
	Run(room.world, 1.0);
	CHECK(room.At(box).position.y > rested + 0.5);
	Run(room.world, 10.0);
	REQUIRE(room.physics->Asleep(box));
	room.world.Registry().destroy(beam);
	Run(room.world, 1.0);
	CHECK(room.At(box).position.y < 1.0);
}


TEST_CASE("Joints: what swings slowly is not put to sleep at the end of a swing")
{
	// A door on a weak spring, which turns back slowly from where it stops.
	Room room;
	const entt::entity door = room.Body("door", {0.0, 1.0, 0.0}, 200.0f);
	Joint hinge = DoorHinge(door, {0.0f, 1.0f, 0.0f});
	hinge.motor = Physics::JointMotor{500.0f, {0.1f, 0.2f}};
	room.Join(hinge, JointDrive{JointAim::Position, 0.3f});
	double farthest = 0.0;
	int slept = 0;
	for (int step = 0; step < 9000 && slept == 0; ++step)
	{
		room.world.Step();
		slept = room.physics->Asleep(door) ? step : 0;
		farthest = std::max(farthest, DoorAngle(room, door));
	}
	MESSAGE("swung to ", farthest, ", asleep at ", DoorAngle(room, door), " after ", slept, " steps");
	CHECK(farthest > 0.4);
	CHECK(slept > 0);
	CHECK(std::abs(DoorAngle(room, door) - 0.3) < 0.02);
}


TEST_CASE("Joints: a world saved mid-swing goes on as the one that was not, to the bit")
{
	for (const std::uint32_t threads : {0u, 3u})
	{
		CAPTURE(threads);
		Room unbroken{kGravity, true, threads};
		const Machine machine = MakeMachine(unbroken);
		Room loaded{kGravity, true, threads};
		for (int step = 0; step < 240; ++step)
		{
			CAPTURE(step);
			if (step % 7 == 3)
			{
				loaded.world.Load(StateOf(unbroken));
				REQUIRE(StateOf(loaded) == StateOf(unbroken));
			}
			unbroken.world.Step();
			if (step >= 3)
			{
				loaded.world.Step();
				REQUIRE(loaded.world.StateHash() == unbroken.world.StateHash());
			}
		}
		CHECK(unbroken.At(machine.bodies[3]).position.y < 4.0);
	}
}


TEST_CASE("Joints: joints made and broken in any order go on alike in a world loaded and rewound")
{
	Room unbroken;
	Machine machine = MakeMachine(unbroken);
	Math::Random random{11};
	Room loaded;
	std::vector<std::pair<Joint, entt::entity>> off;
	std::vector<std::byte> rewindTo;
	std::vector<std::uint64_t> hashes;
	int changed = 0;
	const auto change = [&](Room &room, int step)
	{
		// The same change in each: a joint taken off, or one put back, on an entity of its own as it
		// was, so what is first in Jolt's own list is by now anyone's.
		entt::registry &registry = room.world.Registry();
		const entt::entity joint = machine.joints[static_cast<std::size_t>(step / 10) % 3 + 1];
		if (registry.all_of<Joint>(joint))
			registry.remove<Joint>(joint);
		else
		{
			const std::size_t link =
			    static_cast<std::size_t>(
			        std::ranges::find(machine.joints, joint) - machine.joints.begin());
			registry.emplace<Joint>(
			    joint, Joint{
			               .kind = JointKind::Distance,
			               .first = {machine.bodies[link - 1], {0.5f, 0.0f, 0.0f}},
			               .second = {machine.bodies[link], {-0.5f, 0.0f, 0.0f}},
			               .limits = Physics::JointLimits{0.0f, 1.5f}});
		}
	};
	for (int step = 0; step < 200; ++step)
	{
		CAPTURE(step);
		if (step % 23 == 5)
			loaded.world.Load(StateOf(unbroken));
		if (step == 60)
			rewindTo = StateOf(unbroken);
		if (step % 10 == 0)
		{
			change(unbroken, step);
			if (step >= 5)
				change(loaded, step);
			++changed;
		}
		unbroken.world.Step();
		hashes.push_back(unbroken.world.StateHash());
		if (step >= 5)
		{
			loaded.world.Step();
			REQUIRE(loaded.world.StateHash() == hashes.back());
		}
	}
	CHECK(changed == 20);

	// Rewound in place, with every joint and body of the time since still there as it loads.
	unbroken.world.Load(rewindTo);
	for (int step = 60; step < 200; ++step)
	{
		CAPTURE(step);
		if (step % 10 == 0)
			change(unbroken, step);
		unbroken.world.Step();
		REQUIRE(unbroken.world.StateHash() == hashes[static_cast<std::size_t>(step)]);
	}
}


TEST_CASE("Joints: two builds and any number of threads agree to the bit")
{
	std::optional<std::uint64_t> first;
	for (const std::uint32_t threads : {0u, 1u, 4u})
	{
		CAPTURE(threads);
		Room room{kGravity, true, threads};
		MakeMachine(room);
		Run(room.world, 5.0);
		const std::uint64_t hash = room.world.StateHash();
		CHECK(hash == first.value_or(hash));
		first = hash;
	}

	// The same in every build of the engine: a change of it is a change of what joints do, of what a
	// world saves, or of Jolt.
	CHECK(*first == 0xf0b0adab91456df7ull);
}


TEST_CASE("Joints: a world with none attached saves as it did, and a second attach is refused")
{
	Room without{kGravity, false};
	Room with;
	const std::size_t bare = StateOf(without).size();
	CHECK(StateOf(with).size() > bare);
	CHECK_THROWS_AS(with.physics->AttachJoints(with.world), std::logic_error);
	without.Body("block", {});
	without.world.Step();
	CHECK_THROWS_AS(without.physics->AttachJoints(without.world), std::logic_error);
}


TEST_CASE("Joints: one that cannot be is refused before the step changes anything")
{
	const auto refused = [](const auto &change, const char *why)
	{
		CAPTURE(why);
		Room room;
		const entt::entity box = room.Body("box", {0.5, 5.0, 0.0});
		const entt::entity joint = room.Join(PendulumHinge(box, {0.0f, 5.0f, 0.0f}));
		room.world.Step();
		change(room.world.Registry(), joint, box);
		const glm::dvec3 before = room.At(box).position;
		CHECK_THROWS_WITH_AS(room.world.Step(), doctest::Contains(why), std::invalid_argument);
		CHECK(room.At(box).position == before);

		// A save of it is refused as it loads.
		Room other;
		CHECK_THROWS(other.world.Load(StateOf(room)));
	};
	const auto with = [&](const auto &edit, const char *why)
	{
		refused(
		    [&](entt::registry &registry, entt::entity joint, entt::entity box)
		    { edit(registry.get<Joint>(joint), box); },
		    why);
	};
	const float nan = std::numeric_limits<float>::quiet_NaN();
	with([](Joint &joint, entt::entity) { joint.second.body = entt::null; }, "no second body");
	with([](Joint &joint, entt::entity box) { joint.first.body = box; }, "to itself");
	with([&](Joint &joint, entt::entity) { joint.first.at.x = nan; }, "past");
	with([](Joint &joint, entt::entity) { joint.second.at.y = 2.0e4f; }, "past");
	with([](Joint &joint, entt::entity) { joint.second.turn = {0.0f, 0.0f, 0.0f, 0.0f}; }, "rotation");
	with([](Joint &joint, entt::entity) { joint.limits = Physics::JointLimits{0.1f, 0.5f}; }, "limits");
	with([](Joint &joint, entt::entity) { joint.limits = Physics::JointLimits{0.0f, 0.0f}; }, "limits");
	with(
	    [](Joint &joint, entt::entity) { joint.limits = Physics::JointLimits{-4.0f, 0.0f}; }, "limits");
	with([](Joint &joint, entt::entity) { joint.kind = JointKind::Distance; }, "no limits");
	with(
	    [](Joint &joint, entt::entity)
	    {
		    joint.kind = JointKind::Fixed;
		    joint.motor = Physics::JointMotor{1.0f};
	    },
	    "motor");
	with(
	    [](Joint &joint, entt::entity) { joint.motor = Physics::JointMotor{1.0f, {0.0f, 1.0f}}; },
	    "motor");
	with([](Joint &joint, entt::entity) { joint.breakForce = -1.0f; }, "breaks");
	refused(
	    [&](entt::registry &registry, entt::entity joint, entt::entity)
	    { registry.emplace<JointDrive>(joint, JointDrive{JointAim::Velocity, nan}); }, "target");
}


TEST_CASE("Joints: physics' records of joints, corrupted, are refused, or load and step on")
{
	Room original;
	MakeMachine(original);
	Run(original.world, 0.5);
	const std::vector<std::byte> save = StateOf(original);

	// The joints are the save's end, after everything else physics writes. One world loads every save
	// in turn, and an accepted one is stepped on, which what Jolt should not be given would fail by
	// asserting.
	constexpr std::size_t kJoints = 1400;
	REQUIRE(save.size() > kJoints);
	Room loaded;
	int refused = 0;
	int stepped = 0;
	const auto load = [&](const std::vector<std::byte> &bytes)
	{
		try
		{
			loaded.world.Load(bytes);
		}
		catch (const Serialise::FormatError &)
		{
			++refused;
			return;
		}
		++stepped;
		try
		{
			Run(loaded.world, 0.1);
		}
		catch (const std::invalid_argument &)
		{
			// A component that cannot be is the step's to refuse, as one the game wrote is.
		}
	};
	const auto set = [](std::vector<std::byte> &bytes, std::size_t at, std::uint32_t value)
	{ std::memcpy(&bytes[at], &value, std::min(sizeof value, bytes.size() - at)); };
	for (std::size_t at = save.size() - kJoints; at < save.size(); ++at)
	{
		CAPTURE(at);
		for (const std::uint32_t value : {0xffffffffu, 0x7f7fffffu, 0x7fc00000u, 0u})
		{
			std::vector<std::byte> changed = save;
			set(changed, at, value);
			load(changed);
		}
		std::vector<std::byte> flipped = save;
		flipped[at] ^= std::byte{1} << (at % 8);
		load(flipped);
	}
	MESSAGE(refused, " refused, ", stepped, " stepped on");
	CHECK(refused > 0);
	CHECK(stepped > 0);
}
