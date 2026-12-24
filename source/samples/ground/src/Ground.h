#pragma once

#include <entt/entt.hpp>
#include <glm/vec3.hpp>

#include <cstdint>

#include <jettison/sim/Controller.h>

namespace Jettison::Physics
{
class PhysicsWorld;
}
namespace Jettison::Sim
{
class SimWorld;
}

namespace Jettison::Sample
{
// The ground sample's world (docs/sample-game.md): one frame under a planet's gravity, a static slab
// of ground in it, a rover on the slab, driven by the flight model with no vertical thrust, so it
// stays on the ground and turns only about its up axis, a walker, a character, behind it, and before
// the walker steps up to a landing and a ramp down from it.

// Half of each of the rover's sides, its shape's and its proxy's: 2 m wide, 0.8 m high and 3 m long.
inline constexpr glm::vec3 kRoverHalfExtents{1.0f, 0.4f, 1.5f};

// The most the flight model drives it at, in metres a second, at which its engine is at full.
inline constexpr float kRoverTopSpeed = 12.0f;

// The walker's capsule, 1.7 m tall as its model is (models/person.glb): its radius, and half its
// cylinder's length; its centre stands 85 cm up.
inline constexpr float kWalkerRadius = 0.2f;
inline constexpr float kWalkerHalfHeight = 0.65f;

// What the walker is set to do at a time on the simulation's clock: its velocity in its own axes
// (forward along -Z), and whether it sits.
struct Stroll
{
	glm::vec3 velocity{0.0f};
	bool seated{false};
};

// The walker's stroll: it stands for a second, walks at the walk's speed, up the steps and on to the
// ramp, to the fourth, runs at the
// run's to the seventh, then stops, and sits from half a second after, for good; the speeds are its
// model's clips' (scripts/make-test-models.py).
Stroll StrollAt(double seconds);

// The frame's identifier (Sim::FrameId("ground")).
std::uint64_t GroundFrame();

// The ground's and the rover's shapes and the frame's gravity, as the world is made: a save names
// them, and the world it is loaded into has them.
void DefineGround(Physics::PhysicsWorld &physics);

// The ground, the rover at rest on it, the player at its helm, and the walker standing behind it,
// facing away, to the steps; returns the rover.
entt::entity MakeGround(Sim::SimWorld &world, Sim::Controller player);

// The rover, the one entity the world has with Physics::Handling, or null for none.
entt::entity FindRover(const entt::registry &world);

// The ground, the static body of the ground's shape, or null for none.
entt::entity FindGround(const entt::registry &world);

// The walker, the one character the world has, or null for none.
entt::entity FindWalker(const entt::registry &world);
} // namespace Jettison::Sample
