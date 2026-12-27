#pragma once

#include <entt/entt.hpp>
#include <glm/vec3.hpp>

#include <array>
#include <string_view>

namespace Jettison::Physics
{
class PhysicsWorld;
}

namespace Jettison::Sample
{
// What the sample hangs on joints (docs/physics.md, "Joints"): a gate on its post, which a motor pulls
// shut, and a trailer behind the rover, on a drawbar that turns side to side on the rover's hitch and
// up and down on the trailer's nose. Its wheels and its hull are data (defs/wheels/trailer.yaml).

inline constexpr glm::vec3 kPostHalfExtents{0.1f, 0.6f, 0.1f};
inline constexpr glm::vec3 kGateHalfExtents{1.75f, 0.4f, 0.04f};
inline constexpr glm::vec3 kDrawbarHalfExtents{0.05f, 0.05f, 0.5f};

// The posts of the gate, the first the one it hangs on, across the way to the kerb and the humps.
inline constexpr std::array<glm::dvec3, 2> kPosts{{{24.1, 0.6, -8.0}, {27.9, 0.6, -8.0}}};

// The trailer's kind (Physics::WheelsDefinition), which its shape is named after.
inline constexpr std::string_view kTrailer = "trailer";

// How far the gate opens, in radians.
inline constexpr float kGateOpen = 1.5f;

// The command that puts a trailer behind the rover, hitched to it and moving as it does, in place of
// any it had, or takes it away. Registered with Reflect, its field Saved, by RegisterJointedTypes.
struct TowTrailer
{
	bool on{true};
};

void RegisterJointedTypes();

// The shapes of all of it but the trailer, which is on wheels (DefineVehicles).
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
} // namespace Jettison::Sample
