#include "Wheels.h"

#include <glm/geometric.hpp>
#include <glm/gtc/constants.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <optional>

#include <jettison/physics/PhysicsWorld.h>
#include <jettison/sim/Snapshot.h>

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

// The cosine of how far what a wheel meets may lean from the rover's own up, 60 degrees: past it, a
// wall.
constexpr double kLeastUpright = 0.5;

// Each wheel's hold on the ground disturbs the others', so they are worked out in turn this many times
// over: once lets a rover parked across a slope creep 8 cm in 10 s, and four times do not.
constexpr int kPasses = 8;


// What the wheel at a mount stands on, if it stands on anything.
std::optional<Physics::CastHit> Under(
    const Physics::PhysicsWorld &physics, std::uint64_t frame, entt::entity vehicle,
    const glm::dvec3 &mount, const glm::dvec3 &up)
{
	const std::optional<Physics::CastHit> hit =
	    physics.CastRay(frame, mount, -up, kReach, {.ignore = vehicle});
	if (!hit || glm::dot(glm::dvec3{hit->normal}, up) < kLeastUpright)
		return std::nullopt;
	return hit;
}
} // namespace


void HangWheels(
    entt::registry &world, const Physics::PhysicsWorld &physics, entt::entity vehicle,
    std::span<const glm::dvec3> mounts)
{
	const auto &transform = world.get<Sim::Transform>(vehicle);
	const glm::dvec3 up = transform.orientation * glm::dvec3{0.0, 1.0, 0.0};
	WheelDrops drops;
	for (std::size_t wheel = 0; wheel < mounts.size(); ++wheel)
	{
		const std::optional<Physics::CastHit> hit =
		    Under(physics, world.get<Sim::InFrame>(vehicle).frame, vehicle,
		          transform.position + transform.orientation * mounts[wheel], up);
		drops.drops.at(wheel) = static_cast<float>(hit ? hit->distance : kReach) - kWheelRadius;
	}
	world.emplace_or_replace<WheelDrops>(vehicle, drops);
}


Motion::Motion(
    double mass, const glm::dvec3 &halfExtents, const glm::dquat &orientation,
    const glm::dvec3 &linear, const glm::dvec3 &angular)
    : m_mass{mass}, m_orientation{orientation}, m_linear{linear}, m_angular{angular}
{
	const glm::dvec3 square = halfExtents * halfExtents;
	m_inertia =
	    mass / 3.0 * glm::dvec3{square.y + square.z, square.x + square.z, square.x + square.y};
}


glm::dvec3 Motion::At(const glm::dvec3 &arm) const
{
	return m_linear + glm::cross(m_angular, arm);
}


void Motion::Push(const glm::dvec3 &arm, const glm::dvec3 &impulse)
{
	m_linear += impulse / m_mass;
	m_angular += Turned(glm::cross(arm, impulse));
}


double Motion::Heft(const glm::dvec3 &arm, const glm::dvec3 &direction) const
{
	const glm::dvec3 lever = glm::cross(arm, direction);
	return 1.0 / (1.0 / m_mass + glm::dot(lever, Turned(lever)));
}


glm::dvec3 Motion::Turned(const glm::dvec3 &moment) const
{
	return m_orientation * (glm::conjugate(m_orientation) * moment / m_inertia);
}


std::vector<Contact> MeetGround(
    const Physics::PhysicsWorld &physics, std::uint64_t frame, entt::entity vehicle,
    const glm::dvec3 &position, const glm::dquat &orientation, std::span<const Wheel> wheels,
    double carried, const Motion &motion, double fixedStep)
{
	const glm::dvec3 up = orientation * glm::dvec3{0.0, 1.0, 0.0};
	const auto count = static_cast<double>(wheels.size());
	const double stiffness = carried * kSpringRate * kSpringRate / count;
	const double damping = 2.0 * kSpringDamping * carried * kSpringRate / count;
	std::vector<Contact> contacts;
	for (const Wheel &wheel : wheels)
	{
		const std::optional<Physics::CastHit> hit =
		    Under(physics, frame, vehicle, position + orientation * wheel.mount, up);
		if (!hit)
			continue;
		Contact contact;
		contact.arm = hit->point - position;
		contact.normal = glm::normalize(glm::dvec3{hit->normal});
		const double push = stiffness * (kReach - hit->distance) -
		                    damping * glm::dot(motion.At(contact.arm), contact.normal);
		contact.load = std::max(push, 0.0) * fixedStep;
		contact.side = glm::normalize(glm::cross(wheel.heading, contact.normal));
		contact.ahead = glm::cross(contact.normal, contact.side);
		contacts.push_back(contact);
	}
	return contacts;
}


void Grip(Motion &motion, std::span<Contact> contacts, double drive)
{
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
}
} // namespace Jettison::Sample
