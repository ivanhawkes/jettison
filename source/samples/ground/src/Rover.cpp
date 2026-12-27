#include "Rover.h"

#include <glm/geometric.hpp>
#include <glm/gtc/constants.hpp>
#include <glm/gtc/quaternion.hpp>

#include <algorithm>
#include <cmath>
#include <optional>
#include <vector>

#include <jettison/physics/Components.h>
#include <jettison/physics/Flight.h>
#include <jettison/physics/PhysicsWorld.h>
#include <jettison/sim/Snapshot.h>

#include "Ground.h"

namespace Jettison::Sample
{
namespace
{
// The springs bounce the rover twice a second, damped to half of what would stop it bouncing at all.
constexpr double kSpringRate = 2.0 * glm::two_pi<double>();
constexpr double kSpringDamping = 0.5;

// How far a wheel reaches below its mount, its spring at full length: gravity, 9.81 m/s², then sinks
// the rover to where it stands.
constexpr double kReach = kRoverStands + 9.81 / (kSpringRate * kSpringRate);

// The most a wheel pulls along the ground, as a share of the load on it.
constexpr double kGrip = 0.9;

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

// The cosine of how far what a wheel meets may lean from the rover's own up, 60 degrees: past it, a
// wall.
constexpr double kLeastUpright = 0.5;

// Each wheel's hold on the ground disturbs the others', so they are worked out in turn this many times
// over: once lets a rover parked across a slope creep 8 cm in 10 s, and four times do not.
constexpr int kPasses = 8;

struct Contact
{
	// From the hull's middle.
	glm::dvec3 arm;
	glm::dvec3 normal;
	glm::dvec3 ahead;
	glm::dvec3 side;

	// What the wheel presses the ground with over the step, in newton seconds.
	double load{0.0};

	// How much its grip has left for holding sideways, and how much of that it uses.
	double sideways{0.0};
	double held{0.0};
};


// A demand, held to [-1, 1]; one that is not a number asks for nothing.
double Demand(float value)
{
	return std::isfinite(value) ? std::clamp(double{value}, -1.0, 1.0) : 0.0;
}


// The rover's motion as its wheels push it: its mass and inertia are its hull's, a box, as physics has
// them.
class Motion
{
  public:
	Motion(
	    double mass, const glm::dquat &orientation, const glm::dvec3 &linear, const glm::dvec3 &angular)
	    : m_mass{mass}, m_orientation{orientation}, m_linear{linear}, m_angular{angular}
	{
		const glm::dvec3 square = glm::dvec3{kRoverHalfExtents} * glm::dvec3{kRoverHalfExtents};
		m_inertia =
		    mass / 3.0 * glm::dvec3{square.y + square.z, square.x + square.z, square.x + square.y};
	}


	glm::dvec3 At(const glm::dvec3 &arm) const
	{
		return m_linear + glm::cross(m_angular, arm);
	}


	void Push(const glm::dvec3 &arm, const glm::dvec3 &impulse)
	{
		m_linear += impulse / m_mass;
		m_angular += Turned(glm::cross(arm, impulse));
	}


	// The impulse there, along the direction, that changes the speed there by a metre a second.
	double Heft(const glm::dvec3 &arm, const glm::dvec3 &direction) const
	{
		const glm::dvec3 lever = glm::cross(arm, direction);
		return 1.0 / (1.0 / m_mass + glm::dot(lever, Turned(lever)));
	}


	const glm::dvec3 &Linear() const
	{
		return m_linear;
	}


	const glm::dvec3 &Angular() const
	{
		return m_angular;
	}

  private:
	glm::dvec3 Turned(const glm::dvec3 &moment) const
	{
		return m_orientation * (glm::conjugate(m_orientation) * moment / m_inertia);
	}

	double m_mass;
	glm::dquat m_orientation;
	glm::dvec3 m_linear;
	glm::dvec3 m_angular;
	glm::dvec3 m_inertia{0.0};
};
} // namespace


double SteerOf(double demand, double speed)
{
	const double pull = kCornering * 2.0 * kHalfWheelbase;
	const double squared = speed * speed;
	return demand * (squared * kMostSteer <= pull ? kMostSteer : pull / squared);
}


namespace
{
// What the wheel at a mount stands on, if it stands on anything.
std::optional<Physics::CastHit> Under(
    const Physics::PhysicsWorld &physics, std::uint64_t frame, entt::entity rover,
    const glm::dvec3 &mount, const glm::dvec3 &up)
{
	const std::optional<Physics::CastHit> hit =
	    physics.CastRay(frame, mount, -up, kReach, {.ignore = rover});
	if (!hit || glm::dot(glm::dvec3{hit->normal}, up) < kLeastUpright)
		return std::nullopt;
	return hit;
}
} // namespace


void HangWheels(entt::registry &world, const Physics::PhysicsWorld &physics)
{
	const entt::entity rover = FindRover(world);
	if (rover == entt::null)
		return;
	const auto &transform = world.get<Sim::Transform>(rover);
	const glm::dvec3 up = transform.orientation * glm::dvec3{0.0, 1.0, 0.0};
	RoverWheels wheels;
	for (std::size_t wheel = 0; wheel < kWheelMounts.size(); ++wheel)
	{
		const std::optional<Physics::CastHit> hit =
		    Under(physics, world.get<Sim::InFrame>(rover).frame, rover,
		          transform.position + transform.orientation * kWheelMounts[wheel], up);
		wheels.drops[wheel] = static_cast<float>(hit ? hit->distance : kReach) - kWheelRadius;
	}
	world.emplace_or_replace<RoverWheels>(rover, wheels);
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
	const glm::dvec3 up = orientation * glm::dvec3{0.0, 1.0, 0.0};
	const glm::dvec3 forward = orientation * glm::dvec3{0.0, 0.0, -1.0};
	const glm::dvec3 right = orientation * glm::dvec3{1.0, 0.0, 0.0};
	const double speed = glm::dot(glm::dvec3{velocity.linear}, forward);
	const glm::dvec3 steered = forward - right * SteerOf(Demand(controls.angular.y), speed);

	Motion before{mass, orientation, glm::dvec3{velocity.linear}, glm::dvec3{velocity.angular}};
	const double stiffness = mass * kSpringRate * kSpringRate / double{kWheelMounts.size()};
	const double damping = 2.0 * kSpringDamping * mass * kSpringRate / double{kWheelMounts.size()};
	std::vector<Contact> contacts;
	for (const glm::dvec3 &mount : kWheelMounts)
	{
		const std::optional<Physics::CastHit> hit =
		    Under(physics, frame, rover, transform.position + orientation * mount, up);
		if (!hit)
			continue;
		Contact contact;
		contact.arm = hit->point - transform.position;
		contact.normal = glm::normalize(glm::dvec3{hit->normal});
		const double push = stiffness * (kReach - hit->distance) -
		                    damping * glm::dot(before.At(contact.arm), contact.normal);
		contact.load = std::max(push, 0.0) * fixedStep;
		contact.side = glm::normalize(glm::cross(mount.z < 0.0 ? steered : forward, contact.normal));
		contact.ahead = glm::cross(contact.normal, contact.side);
		contacts.push_back(contact);
	}
	if (contacts.empty())
		return;

	// What gravity is about to add is held against too, or a rover parked on a slope would creep by a
	// step's fall every step.
	const glm::dvec3 fall = physics.Gravity(frame, transform.position, simSeconds) * fixedStep;
	Motion motion{mass, orientation, glm::dvec3{velocity.linear} + fall, glm::dvec3{velocity.angular}};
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
	for (Contact &contact : contacts)
	{
		const double grip = kGrip * contact.load;
		const double along = std::clamp(drive * contact.load, -grip, grip);
		contact.sideways = std::sqrt(grip * grip - along * along);
		motion.Push(contact.arm, contact.ahead * along);
	}
	for (int pass = 0; pass < kPasses; ++pass)
		for (Contact &contact : contacts)
		{
			const double slip = glm::dot(motion.At(contact.arm), contact.side);
			const double held = std::clamp(
			    contact.held - slip * motion.Heft(contact.arm, contact.side), -contact.sideways,
			    contact.sideways);
			motion.Push(contact.arm, contact.side * (held - contact.held));
			contact.held = held;
		}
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
