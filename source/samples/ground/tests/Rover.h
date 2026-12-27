#pragma once

#include <glm/vec3.hpp>

#include <array>

// The rover as its data has it (assets/defs/wheels/rover.yaml), for what the suites expect of it: a
// change of the data that moves one of these is one they are to see.
namespace Jettison::Sample
{
inline constexpr glm::vec3 kRoverHalfExtents{0.8f, 0.25f, 1.5f};
inline constexpr double kRoverStands = 0.55;
inline constexpr double kRoverTopSpeed = 12.0;

// From centre to full lock, and back.
inline constexpr double kFullLockSeconds = 0.4;
inline constexpr double kCentringSeconds = 0.25;
inline constexpr double kWheelRadius = 0.3;
inline constexpr double kHalfWheelbase = 1.1;
inline constexpr std::array<glm::dvec3, 4> kWheelMounts{
    {{-0.95, 0.0, -1.1}, {0.95, 0.0, -1.1}, {-0.95, 0.0, 1.1}, {0.95, 0.0, 1.1}}};
} // namespace Jettison::Sample
