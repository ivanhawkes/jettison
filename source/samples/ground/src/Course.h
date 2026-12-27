#pragma once

#include <entt/entt.hpp>
#include <glm/vec3.hpp>

#include <span>
#include <string_view>
#include <vector>

namespace Jettison::Physics
{
class PhysicsWorld;
}

namespace Jettison::Sample
{
// The rover's proving ground (docs/sample-game.md, "The proving ground"), ahead of where it starts and
// to its right: posts to judge speed by, cones to weave through, circles to hold, and a kerb, humps, a
// ramp and a bank for its springs. One table is both what it meets and what is drawn.

// A piece: its shape by name, its middle, its turn about X, then Y, then Z in radians, as a scene has
// one, its colour, and whether it wears the ground's grid. One with a mass, in kilograms, can be
// knocked over; the rest stay put.
struct CoursePiece
{
	std::string_view shape;
	glm::dvec3 centre;
	glm::vec3 turn{0.0f};
	glm::vec3 colour{1.0f};
	bool grid{false};
	float mass{0.0f};
};

// The kerb's height, and the bank's slope in radians, 18 degrees.
inline constexpr float kKerbHeight = 0.12f;
inline constexpr float kBankSlope = 0.314159f;

// The middles of the humps' run and of the bank's face, on the ground.
inline constexpr glm::dvec3 kHumps{26.0, 0.0, -57.5};
inline constexpr glm::dvec3 kBank{42.0, 0.0, -40.0};

const std::vector<CoursePiece> &CoursePieces();

// The pieces' shapes.
void DefineCourse(Physics::PhysicsWorld &physics);

// The pieces' bodies, in the table's order.
void MakeCourse(entt::registry &world);

// The pieces and the circles drawn; returns the cones' proxies, for BindCones.
std::vector<entt::entity> DrawCourse(entt::registry &scene);

// Points the cones' proxies at the world's cones, as it is made and after each load.
void BindCones(entt::registry &scene, std::span<const entt::entity> cones, const entt::registry &world);
} // namespace Jettison::Sample
