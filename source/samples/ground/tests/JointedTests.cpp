#include "Course.h"
#include "Ground.h"
#include "Jointed.h"
#include "Rover.h"
#include "Vehicles.h"

#include <doctest/doctest.h>
#include <glm/gtc/quaternion.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <memory>
#include <vector>

#include <jettison/host/Session.h>
#include <jettison/physics/Components.h>
#include <jettison/physics/Flight.h>
#include <jettison/physics/Joint.h>
#include <jettison/physics/PhysicsWorld.h>
#include <jettison/sample/GroundGame.h>
#include <jettison/sim/SimWorld.h>
#include <jettison/sim/Snapshot.h>

using namespace Jettison;

namespace
{
constexpr double kStep = 1.0 / 60.0;
constexpr glm::dvec3 kUp{0.0, 1.0, 0.0};
constexpr glm::dvec3 kAhead{0.0, 0.0, -1.0};

struct Ground
{
	void Step(float ahead = 0.0f, float left = 0.0f)
	{
		Physics::FlightControls controls;
		controls.linear.z = -ahead;
		controls.angular.y = left;
		world.Commands().Push(Physics::SetFlightControls{{}, rover, controls});
		world.Step();
	}


	const Sim::Transform &At(entt::entity entity) const
	{
		return world.Registry().get<Sim::Transform>(entity);
	}


	// How far the gate is open, in degrees.
	double Open() const
	{
		const glm::dvec3 along =
		    At(Sample::FindGate(world.Registry())).orientation * glm::dvec3{1.0, 0.0, 0.0};
		return glm::degrees(std::atan2(-along.z, along.x));
	}


	// How far it leans, in degrees.
	double Lean(entt::entity entity) const
	{
		return glm::degrees(std::acos(std::min(glm::dot(At(entity).orientation * kUp, kUp), 1.0)));
	}


	void PutRover(const glm::dvec3 &at)
	{
		world.Registry().get<Sim::Transform>(rover) = {at};
	}

	std::unique_ptr<Host::Session> session{std::make_unique<Host::Session>(
	    Host::Options{{{"base", JETTISON_GROUND_COOKED}}, kStep, 1},
	    std::make_unique<Sample::GroundWorld>())};
	Sim::SimWorld &world{session->World()};
	entt::entity rover{Sample::FindRover(world.Registry())};
};
} // namespace


TEST_CASE("Jointed: the gate hangs shut, opens to a rover and to a command, and swings shut again")
{
	Ground ground;
	const auto &physics = dynamic_cast<const Physics::PhysicsWorld &>(
	    *ground.world.FindService(Physics::PhysicsWorld::kServiceName));
	for (int step = 0; step < 180; ++step)
		ground.Step();
	CHECK(std::abs(ground.Open()) < 0.1);
	CHECK(physics.Asleep(Sample::FindGate(ground.world.Registry())));

	// Driven through, it is pushed open ahead of the rover, which goes on.
	ground.PutRover({26.0, Sample::kRoverStands, -2.0});
	double widest = 0.0;
	for (int step = 0; step < 600 && ground.At(ground.rover).position.z > -14.0; ++step)
	{
		ground.Step(0.4f);
		widest = std::max(widest, std::abs(ground.Open()));
	}
	MESSAGE("opened to ", widest, " degrees");
	CHECK(ground.At(ground.rover).position.z < -13.9);
	CHECK(widest > 45.0);
	const entt::entity hinge = Sample::FindGateHinge(ground.world.Registry());
	REQUIRE(hinge != entt::null);
	for (int step = 0; step < 900; ++step)
		ground.Step(step < 30 ? 0.4f : 0.0f);
	CHECK(std::abs(ground.Open()) < 1.0);

	ground.world.Commands().Push(
	    Physics::DriveJoint{{}, hinge, {Physics::JointAim::Position, Sample::kGateOpen}});
	for (int step = 0; step < 600; ++step)
		ground.Step();
	CHECK(ground.Open() == doctest::Approx(glm::degrees(double{Sample::kGateOpen})).epsilon(0.02));
}


TEST_CASE("Jointed: a trailer follows the rover through turns, over the course, and is let go")
{
	Ground ground;
	entt::registry &registry = ground.world.Registry();
	ground.PutRover({Sample::kHumps.x, Sample::kRoverStands, -14.0});
	ground.world.Commands().Push(Sample::TowTrailer{true});
	ground.Step();
	const entt::entity trailer = Sample::FindTrailer(registry);
	const entt::entity drawbar = Sample::FindDrawbar(registry);
	REQUIRE(trailer != entt::null);
	REQUIRE(drawbar != entt::null);

	// Its hitch is held where the rover has it, and it stands on its wheels.
	const auto apart = [&]
	{
		return glm::distance(
		    Sim::ToWorld(ground.At(ground.rover), {0.0, 0.0, 1.6}),
		    Sim::ToWorld(ground.At(drawbar), {0.0, 0.0, -double{Sample::kDrawbarHalfExtents.z}}));
	};
	for (int step = 0; step < 120; ++step)
		ground.Step();
	CHECK(ground.At(trailer).position.y == doctest::Approx(Sample::kRoverStands).epsilon(0.05));
	CHECK(ground.Lean(trailer) < 3.0);

	double farthest = 0.0;
	double most = 0.0;
	for (int step = 0; step < 1800 && ground.At(ground.rover).position.z > -110.0; ++step)
	{
		ground.Step(0.5f);
		farthest = std::max(farthest, apart());
		most = std::max({most, ground.Lean(trailer), ground.Lean(ground.rover)});
	}
	MESSAGE("over the course: hitch ", farthest, " m apart at most, lean ", most, " degrees");
	CHECK(ground.At(ground.rover).position.z <= -110.0);
	CHECK(farthest < 0.05);
	CHECK(most < 40.0);
	CHECK(registry.view<Physics::Joint>().size() == 3);
}


TEST_CASE("Jointed: a trailer comes round behind the rover in a full turn at speed, and is let go")
{
	Ground ground;
	entt::registry &registry = ground.world.Registry();

	// Level all the way round, and clear of the course.
	ground.PutRover({90.0, Sample::kRoverStands, 36.0});
	ground.world.Commands().Push(Sample::TowTrailer{true});
	ground.Step();
	const entt::entity trailer = Sample::FindTrailer(registry);
	REQUIRE(trailer != entt::null);
	double widest = 0.0;
	double most = 0.0;
	for (int step = 0; step < 600; ++step)
	{
		ground.Step(1.0f, step > 120 ? 1.0f : 0.0f);
		const glm::dvec3 way = ground.At(ground.rover).orientation * kAhead;
		const glm::dvec3 its = ground.At(trailer).orientation * kAhead;
		widest = std::max(widest, glm::degrees(std::acos(std::min(glm::dot(way, its), 1.0))));
		most = std::max(ground.Lean(trailer), ground.Lean(ground.rover));
	}
	MESSAGE("in a turn: ", widest, " degrees between them, lean ", most);
	CHECK(widest > 3.0);
	CHECK(widest < 30.0);
	CHECK(most < 5.0);

	ground.world.Commands().Push(Sample::TowTrailer{false});
	ground.Step();
	CHECK(Sample::FindTrailer(registry) == entt::entity{entt::null});
	CHECK(registry.view<Physics::Joint>().size() == 1);
}


TEST_CASE("Jointed: saved anywhere as a trailer is towed and the gate swings, it goes on the same")
{
	Ground unbroken;
	unbroken.PutRover({90.0, Sample::kRoverStands, 36.0});
	unbroken.world.Commands().Push(Sample::TowTrailer{true});
	unbroken.Step();
	const entt::entity hinge = Sample::FindGateHinge(unbroken.world.Registry());
	unbroken.world.Commands().Push(
	    Physics::DriveJoint{{}, hinge, {Physics::JointAim::Position, Sample::kGateOpen}});

	// Clear of the course, since a contact's impulses are not saved, and not at a standstill, where
	// what is about to sleep starts its half second again.
	Ground loaded;
	int saves = 0;
	for (int step = 0; step < 420; ++step)
	{
		CAPTURE(step);
		const float ahead = step < 300 ? 0.7f : 0.2f;
		const float left = step > 200 ? 0.6f : 0.0f;
		if (step % 13 == 0)
		{
			loaded.world.Load(unbroken.world.Save());
			++saves;
		}
		unbroken.Step(ahead, left);
		loaded.Step(ahead, left);
		for (const auto find :
		     {&Sample::FindRover, &Sample::FindTrailer, &Sample::FindDrawbar, &Sample::FindGate})
		{
			const entt::entity entity = find(unbroken.world.Registry());
			REQUIRE(loaded.world.Registry().valid(entity));
			REQUIRE(loaded.At(entity).position == unbroken.At(entity).position);
			REQUIRE(loaded.At(entity).orientation == unbroken.At(entity).orientation);
			REQUIRE(
			    loaded.world.Registry().get<Physics::Velocity>(entity) ==
			    unbroken.world.Registry().get<Physics::Velocity>(entity));
		}
	}
	CHECK(saves == 33);
	CHECK(unbroken.Open() > 20.0);
}
