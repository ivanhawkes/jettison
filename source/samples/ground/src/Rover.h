#pragma once

#include <entt/entt.hpp>
#include <glm/vec3.hpp>

#include <array>

namespace Jettison::Physics
{
class PhysicsWorld;
}

namespace Jettison::Sample
{
// The rover's wheels (docs/sample-game.md, "The rover's wheels"): four rays down from its hull, each
// with a spring that carries it, and a grip on the ground that drives, brakes and steers it and keeps
// it from sliding sideways. The hull meets the ground only where a wheel does not hold it off.

// A wheel's radius and half its width, and the hull's middle over the ground as the rover rests on
// them.
inline constexpr float kWheelRadius = 0.3f;
inline constexpr float kWheelHalfWidth = 0.13f;
inline constexpr double kRoverStands = 0.55;

// Half the distance between the axles, and between the wheels of one, in metres.
inline constexpr double kHalfWheelbase = 1.1;
inline constexpr double kHalfTrack = 0.95;

// Where each wheel meets its hull, from the hull's middle: the front pair, which steer, then the rear.
inline constexpr std::array<glm::dvec3, 4> kWheelMounts{{
    {-kHalfTrack, 0.0, -kHalfWheelbase},
    {kHalfTrack, 0.0, -kHalfWheelbase},
    {-kHalfTrack, 0.0, kHalfWheelbase},
    {kHalfTrack, 0.0, kHalfWheelbase},
}};

// The tangent of the front wheels' angle, left positive, for a demand from -1 to 1 at a speed in metres
// a second: less as it goes faster, so a full turn asks for no more than the wheels can hold.
double SteerOf(double demand, double speed);

// How far below its mount each wheel's axle is, by its spring, in metres (kWheelMounts), for
// presentation to draw it there. Not state: made again each step from where the rover is, and neither
// saved nor hashed. Shown in snapshots.
struct RoverWheels
{
	std::array<float, 4> drops{};

	bool operator==(const RoverWheels &) const = default;
};

// Writes the rover's RoverWheels from the ground under it, after physics has stepped it.
void HangWheels(entt::registry &world, const Physics::PhysicsWorld &physics);

// Changes the rover's Velocity, and its Transform's rounding, by what its wheels do over the step that
// begins at simSeconds, from its FlightControls: ahead and astern (linear.z) and to either side
// (angular.y). Before physics steps it, which adds gravity. It keeps nothing from step to step, so a
// load carries on as the world saved.
void StepRover(
    entt::registry &world, const Physics::PhysicsWorld &physics, double simSeconds, double fixedStep);
} // namespace Jettison::Sample
