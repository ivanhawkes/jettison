#include "Course.h"
#include "Ground.h"
#include "Rover.h"
#include "Vehicles.h"

#include <doctest/doctest.h>
#include <glm/gtc/quaternion.hpp>

#include <algorithm>
#include <cmath>
#include <memory>
#include <vector>

#include <jettison/host/Session.h>
#include <jettison/physics/Components.h>
#include <jettison/physics/Flight.h>
#include <jettison/physics/PhysicsWorld.h>
#include <jettison/physics/Wheels.h>
#include <jettison/sample/GroundGame.h>
#include <jettison/scene/Components.h>
#include <jettison/scene/SceneSystems.h>
#include <jettison/sim/SimWorld.h>
#include <jettison/sim/Snapshot.h>

using namespace Jettison;

namespace
{
constexpr double kStep = 1.0 / 60.0;
constexpr glm::dvec3 kUp{0.0, 1.0, 0.0};

// The sample's world, with its rover put where a test drives it from.
struct Drive
{
	Drive(const glm::dvec3 &from, const glm::dquat &facing)
	{
		world.Registry().get<Sim::Transform>(rover) = {from, facing};
	}


	void Step(float ahead)
	{
		Physics::FlightControls controls;
		controls.linear.z = -ahead;
		world.Commands().Push(
		    Physics::SetFlightControls{{Sim::ControllerKind::Player, 0}, rover, controls});
		world.Step();
	}


	const Sim::Transform &At() const
	{
		return world.Registry().get<Sim::Transform>(rover);
	}


	// How far the rover leans from a way up, in degrees.
	double Lean(const glm::dvec3 &up = kUp) const
	{
		return glm::degrees(std::acos(std::min(glm::dot(At().orientation * kUp, up), 1.0)));
	}


	const std::vector<Physics::WheelShown> &Wheels() const
	{
		return world.Registry().get<Physics::WheelsShown>(rover).wheels;
	}

	std::unique_ptr<Host::Session> session{std::make_unique<Host::Session>(
	    Host::Options{{{"base", JETTISON_GROUND_COOKED}}, kStep, 1},
	    std::make_unique<Sample::GroundWorld>())};
	Sim::SimWorld &world{session->World()};
	entt::entity rover{Sample::FindRover(world.Registry())};
};
} // namespace


TEST_CASE("Course: the rover goes over the kerb, the humps and the ramp on its wheels")
{
	Drive drive{{Sample::kHumps.x, Sample::kRoverStands, -14.0}, {1.0, 0.0, 0.0, 0.0}};
	double overKerb = 0.0;
	double overHumps = 0.0;
	double lean = 0.0;
	double highest = 0.0;
	int steps = 0;
	for (; steps < 1800 && drive.At().position.z > -110.0; ++steps)
	{
		drive.Step(0.5f);
		const double along = drive.At().position.z;
		const std::vector<Physics::WheelShown> &wheels = drive.Wheels();
		if (along < -22.0 && along > -30.0)
			overKerb = std::max(overKerb, drive.Lean());
		if (along < -48.0 && along > -67.0)
			overHumps = std::max(overHumps, double{std::abs(wheels[0].drop - wheels[2].drop)});
		lean = std::max(lean, drive.Lean());
		highest = std::max(highest, drive.At().position.y);
	}
	MESSAGE(
	    "kerb ", overKerb, " degrees, humps ", overHumps, " m, lean ", lean, " degrees, highest ",
	    highest, " m, ", steps, " steps");
	CHECK(drive.At().position.z <= -110.0);
	CHECK(overKerb > 2.0);
	CHECK(overHumps > 0.03);
	CHECK(highest > Sample::kRoverStands + 0.5);
	CHECK(lean < 25.0);
	for (int step = 0; step < 180; ++step)
		drive.Step(0.0f);
	CHECK(drive.Lean() < 1.0);
	CHECK(drive.At().position.y == doctest::Approx(Sample::kRoverStands).epsilon(0.02));
}


TEST_CASE("Course: the rover climbs onto the bank and drives across it on its wheels")
{
	const glm::dquat slope = glm::angleAxis(double{Sample::kBankSlope}, glm::dvec3{0.0, 0.0, 1.0});
	const glm::dvec3 face = slope * kUp;

	// Up it from the ground beside it.
	Drive climbing{
	    {Sample::kBank.x - 8.0, Sample::kRoverStands, Sample::kBank.z},
	    glm::angleAxis(glm::radians(-90.0), kUp)};
	while (climbing.At().position.x < Sample::kBank.x && climbing.world.Clock().Step() < 600)
		climbing.Step(0.4f);
	CHECK(climbing.At().position.y > 1.5);
	CHECK(climbing.Lean(face) < 5.0);

	// Across it, from one end nearly to the other: it holds its line and leans no more than its
	// springs.
	Drive across{
	    glm::dvec3{Sample::kBank.x, 0.0, Sample::kBank.z + 10.0} +
	        kUp * (std::tan(double{Sample::kBankSlope}) * 3.85) + face * Sample::kRoverStands,
	    slope};
	double lean = 0.0;
	const double x = across.At().position.x;
	while (across.At().position.z > Sample::kBank.z - 10.0 && across.world.Clock().Step() < 600)
	{
		across.Step(0.5f);
		lean = std::max(lean, across.Lean(face));
	}
	MESSAGE("lean from the face ", lean, " degrees, drifted ", across.At().position.x - x, " m");
	CHECK(across.At().position.z <= Sample::kBank.z - 10.0);
	CHECK(lean < 6.0);
	CHECK(std::abs(across.At().position.x - x) < 1.0);
}


TEST_CASE("Course: every piece is drawn where it is met, and the start is clear of them")
{
	const Drive drive{{0.0, Sample::kRoverStands, 0.0}, {1.0, 0.0, 0.0, 0.0}};
	const auto &physics = dynamic_cast<const Physics::PhysicsWorld &>(
	    *drive.world.FindService(Physics::PhysicsWorld::kServiceName));
	drive.world.Step();
	entt::registry scene;
	const std::vector<entt::entity> cones = Sample::DrawCourse(scene);
	Sample::BindCones(scene, cones, drive.world.Registry());
	const Scene::SceneUpdateSystem update{nullptr};
	update.Update(scene, 0.0f);

	// A ray straight down onto each piece drawn meets it no lower than its drawn middle.
	std::size_t pieces = 0;
	for (const auto [entity, transform, mesh] :
	     scene.view<const Scene::TransformComponent, const Scene::MeshComponent>().each())
	{
		if (mesh.shape == Scene::Shape::Ring)
			continue;
		++pieces;
		const glm::dvec3 above = transform.translation + kUp * 50.0;
		const auto hit = physics.CastRay(Sample::GroundFrame(), above, -kUp, 100.0);
		REQUIRE(hit);
		CHECK(above.y - hit->distance > std::max(transform.translation.y, 0.05));
		CHECK((transform.translation.z < -5.0 || std::abs(transform.translation.x) > 100.0));
	}
	CHECK(pieces == Sample::CoursePieces().size());
	REQUIRE(cones.size() == 7);
	for (std::size_t cone = 0; cone < cones.size(); ++cone)
	{
		const entt::entity body = scene.get<Scene::SimProxyComponent>(cones[cone]).simEntity;
		REQUIRE(drive.world.Registry().valid(body));
		CHECK(
		    drive.world.Registry().get<Sim::Transform>(body).position.z ==
		    doctest::Approx(scene.get<Scene::TransformComponent>(cones[cone]).translation.z));
	}
}
