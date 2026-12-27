#include "Rover.h"

#include <glm/geometric.hpp>
#include <glm/gtc/quaternion.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <vector>

#include <jettison/physics/Components.h>
#include <jettison/physics/Flight.h>
#include <jettison/physics/PhysicsWorld.h>
#include <jettison/sim/Snapshot.h>

#include "Ground.h"
#include "Wheels.h"

namespace Jettison::Sample
{
namespace
{
// Metres a second squared, of braking as of driving ahead: with what is left of its grip then, it still
// holds a full turn.
constexpr double kDrive = 6.0;
constexpr double kReverse = 3.0;

// The front wheels' furthest, 30 degrees, as a tangent, and what a full turn pulls sideways at speed,
// in metres a second squared.
constexpr double kMostSteer = 0.577;
constexpr double kCornering = 5.0;

// With nothing asked of it and slower than this, in metres and in radians a second, on enough wheels to
// stand on, the rover stops dead. Touching nothing in Jolt, it is put to sleep for an instant every
// half second it stands, which stops it at a time a save does not hold: still already, it loads to the
// same bits (GroundTests.cpp).
constexpr double kStill = 0.01;
constexpr std::size_t kStandingWheels = 3;

const glm::dvec3 kHull{kRoverHalfExtents};


// A demand, held to [-1, 1]; one that is not a number asks for nothing.
double Demand(float value)
{
	return std::isfinite(value) ? std::clamp(double{value}, -1.0, 1.0) : 0.0;
}
} // namespace


double SteerOf(double demand, double speed)
{
	const double pull = kCornering * 2.0 * kHalfWheelbase;
	const double squared = speed * speed;
	return demand * (squared * kMostSteer <= pull ? kMostSteer : pull / squared);
}


// shortcut: what a wheel stands on is taken as still and is not pushed back; give a contact its body's
// velocity, and the body the opposite push, when a game drives over what moves.
void StepRover(
    entt::registry &world, const Physics::PhysicsWorld &physics, double simSeconds, double fixedStep)
{
	const entt::entity rover = FindRover(world);
	if (rover == entt::null)
		return;
	auto &transform = world.get<Sim::Transform>(rover);
	const auto &controls = world.get<Physics::FlightControls>(rover);
	const std::uint64_t frame = world.get<Sim::InFrame>(rover).frame;
	const double mass = double{world.get<Physics::Body>(rover).mass};
	auto &velocity = world.get<Physics::Velocity>(rover);
	const glm::dquat orientation = glm::normalize(transform.orientation);

	// Physics makes a loaded body's rotation of unit length again, which may move its last bit from the
	// unbroken world's. Written here, it is made so in both.
	transform.orientation = orientation;
	const glm::dvec3 forward = orientation * glm::dvec3{0.0, 0.0, -1.0};
	const glm::dvec3 right = orientation * glm::dvec3{1.0, 0.0, 0.0};
	const double speed = glm::dot(glm::dvec3{velocity.linear}, forward);
	const glm::dvec3 steered = forward - right * SteerOf(Demand(controls.angular.y), speed);

	const Motion before{
	    mass, kHull, orientation, glm::dvec3{velocity.linear}, glm::dvec3{velocity.angular}};
	std::array<Wheel, kWheelMounts.size()> wheels{};
	for (std::size_t wheel = 0; wheel < wheels.size(); ++wheel)
		wheels[wheel] = {kWheelMounts[wheel], kWheelMounts[wheel].z < 0.0 ? steered : forward};
	std::vector<Contact> contacts = MeetGround(
	    physics, frame, rover, transform.position, orientation, wheels, mass, before, fixedStep);
	if (contacts.empty())
		return;

	// What gravity is about to add is held against too, or a rover parked on a slope would creep by a
	// step's fall every step.
	const glm::dvec3 fall = physics.Gravity(frame, transform.position, simSeconds) * fixedStep;
	Motion motion{
	    mass, kHull, orientation, glm::dvec3{velocity.linear} + fall, glm::dvec3{velocity.angular}};
	double load = 0.0;
	for (const Contact &contact : contacts)
	{
		motion.Push(contact.arm, contact.normal * contact.load);
		load += contact.load;
	}

	const double demand = -Demand(controls.linear.z);
	const double change = demand * double{kRoverTopSpeed} - glm::dot(motion.Linear(), forward);
	const bool reversing = demand < 0.0 && change < 0.0 && speed <= 0.0;
	const double limit = (reversing ? kReverse : kDrive) * fixedStep;

	// Shared by the load on each wheel: shared alike, braking took all the grip of the rear pair, which
	// it lightens, and spun the rover out of a turn. No load, no push.
	const double drive = load > 0.0 ? std::clamp(change, -limit, limit) * mass / load : 0.0;
	Grip(motion, contacts, drive);
	if (demand == 0.0 && contacts.size() >= kStandingWheels && glm::length(motion.Linear()) < kStill &&
	    glm::length(motion.Angular()) < kStill)
	{
		velocity = {glm::vec3{-fall}, glm::vec3{0.0f}};
		return;
	}
	velocity.linear = glm::vec3{motion.Linear() - fall};
	velocity.angular = glm::vec3{motion.Angular()};
}
} // namespace Jettison::Sample
