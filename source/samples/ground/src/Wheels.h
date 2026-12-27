#pragma once

#include <entt/entt.hpp>
#include <glm/gtc/quaternion.hpp>
#include <glm/vec3.hpp>

#include <array>
#include <cstdint>
#include <span>
#include <vector>

namespace Jettison::Physics
{
class PhysicsWorld;
}

namespace Jettison::Sample
{
// What the rover and its trailer go on (docs/sample-game.md, "The rover's wheels"): a ray down from the
// hull at each wheel, with a spring that carries the hull and a grip on the ground.

// A wheel's radius and half its width, and a hull's middle over the ground as it rests on them.
inline constexpr float kWheelRadius = 0.3f;
inline constexpr float kWheelHalfWidth = 0.13f;
inline constexpr double kRoverStands = 0.55;

inline constexpr std::size_t kMostWheels = 4;

// How far below its mount each wheel's axle is, by its spring, in metres, for presentation to draw it
// there. Not state: made again each step from where the vehicle is, and neither saved nor hashed. Shown
// in snapshots.
struct WheelDrops
{
	std::array<float, kMostWheels> drops{};

	bool operator==(const WheelDrops &) const = default;
};

// Writes the vehicle's WheelDrops from the ground under its mounts, after physics has stepped it.
void HangWheels(
    entt::registry &world, const Physics::PhysicsWorld &physics, entt::entity vehicle,
    std::span<const glm::dvec3> mounts);

// A hull's motion as its wheels push it: its inertia is a box's, as physics has it.
class Motion
{
  public:
	Motion(
	    double mass, const glm::dvec3 &halfExtents, const glm::dquat &orientation,
	    const glm::dvec3 &linear, const glm::dvec3 &angular);

	glm::dvec3 At(const glm::dvec3 &arm) const;

	void Push(const glm::dvec3 &arm, const glm::dvec3 &impulse);

	// The impulse there, along the direction, that changes the speed there by a metre a second.
	double Heft(const glm::dvec3 &arm, const glm::dvec3 &direction) const;

	const glm::dvec3 &Linear() const
	{
		return m_linear;
	}


	const glm::dvec3 &Angular() const
	{
		return m_angular;
	}

  private:
	glm::dvec3 Turned(const glm::dvec3 &moment) const;

	double m_mass;
	glm::dquat m_orientation;
	glm::dvec3 m_linear;
	glm::dvec3 m_angular;
	glm::dvec3 m_inertia{0.0};
};

// A wheel on the ground.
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

struct Wheel
{
	glm::dvec3 mount;

	// The way it rolls, in the frame's axes.
	glm::dvec3 heading;
};

// The wheels that meet the ground, each loaded by a spring that carries its share of the mass, in
// kilograms.
std::vector<Contact> MeetGround(
    const Physics::PhysicsWorld &physics, std::uint64_t frame, entt::entity vehicle,
    const glm::dvec3 &position, const glm::dquat &orientation, std::span<const Wheel> wheels,
    double carried, const Motion &motion, double fixedStep);

// Has each wheel push along its way by what is asked of it for each newton second it bears, and hold
// the hull from sliding sideways with what its grip has left.
void Grip(Motion &motion, std::span<Contact> contacts, double drive);
} // namespace Jettison::Sample
