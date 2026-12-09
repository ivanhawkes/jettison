#pragma once

#include <jettison/physics/Shape.h>
#include <jettison/sim/SimWorld.h>
#include <jettison/sim/Snapshot.h>

#include <glm/vec3.hpp>

#include <cmath>

// What the physics suites share: the step, Earth's gravity for a room, a box's shape, the world's
// components registered as a game's start-up does, and a run of steps.
namespace Jettison::PhysicsTests
{
inline constexpr double kStep = 1.0 / 60.0;
inline const glm::dvec3 kGravity{0.0, -9.81, 0.0};


inline Physics::ShapeDefinition Box(glm::vec3 halfExtents)
{
	Physics::ShapeDefinition shape;
	shape.kind = Physics::ShapeKind::Box;
	shape.halfExtents = halfExtents;
	return shape;
}


// The components physics reads, registered before it is attached.
inline void Prepare(Sim::SimWorld &world)
{
	Sim::RegisterTypes();
	world.RegisterComponent<Sim::Transform>();
	world.RegisterComponent<Sim::InFrame>();
}


// The world stepped for the seconds given, at kStep.
inline void Run(Sim::SimWorld &world, double seconds)
{
	for (long step = 0; step < std::lround(seconds / kStep); ++step)
		world.Step();
}
} // namespace Jettison::PhysicsTests
