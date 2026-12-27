#pragma once

#include <entt/entt.hpp>
#include <glm/vec3.hpp>

#include <array>

#include "Wheels.h"

namespace Jettison::Sample
{
// What the sample hangs on joints (docs/physics.md, "Joints"): a gate on its post, which a motor pulls
// shut, and a trailer behind the rover, on a drawbar that turns side to side on the rover's hitch and
// up and down on the trailer's nose.

inline constexpr glm::vec3 kPostHalfExtents{0.1f, 0.6f, 0.1f};
inline constexpr glm::vec3 kGateHalfExtents{1.75f, 0.4f, 0.04f};
inline constexpr glm::vec3 kTrailerHalfExtents{0.7f, 0.2f, 0.9f};
inline constexpr glm::vec3 kDrawbarHalfExtents{0.05f, 0.05f, 0.5f};

// The posts of the gate, the first the one it hangs on, across the way to the kerb and the humps.
inline constexpr std::array<glm::dvec3, 2> kPosts{{{24.1, 0.6, -8.0}, {27.9, 0.6, -8.0}}};

// Where each of the trailer's wheels meets it, from its middle: a little behind it, so its nose rests
// on the drawbar.
inline constexpr std::array<glm::dvec3, 2> kTrailerMounts{{{-0.95, 0.0, 0.15}, {0.95, 0.0, 0.15}}};

// How far the gate opens, in radians.
inline constexpr float kGateOpen = 1.5f;

// The command that puts a trailer behind the rover, hitched to it and moving as it does, in place of
// any it had, or takes it away. Registered with Reflect, its field Saved, by RegisterJointedTypes.
struct TowTrailer
{
	bool on{true};
};

void RegisterJointedTypes();

// The shapes of all of it.
void DefineJointed(Physics::PhysicsWorld &physics);

// The posts and the gate, shut.
void MakeGate(entt::registry &world);

// Does what TowTrailer asks.
void Tow(entt::registry &world, bool on);

// The gate and its hinge, and the trailer and its drawbar, each null for none.
entt::entity FindGate(const entt::registry &world);

entt::entity FindGateHinge(const entt::registry &world);

entt::entity FindTrailer(const entt::registry &world);

entt::entity FindDrawbar(const entt::registry &world);

// Rolls the trailer over the step that begins at simSeconds: its wheels carry it and hold it from
// sliding sideways, as the rover's do, and drag a little. After StepRover, before physics steps them.
void StepTrailer(
    entt::registry &world, const Physics::PhysicsWorld &physics, double simSeconds, double fixedStep);
} // namespace Jettison::Sample
