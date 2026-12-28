#pragma once

#include <entt/entity/fwd.hpp>

#include <vector>

#include <jettison/ai/Navigation.h>

namespace Jettison::Physics
{
class PhysicsWorld;
}
namespace Jettison::Sim
{
class SimWorld;
}
namespace Jettison::Spatial
{
class FrameIndices;
}

namespace Jettison::Sample
{
// Twenty people who walk round the hills by their mesh (docs/sample-game.md, "Walkers"): from the start
// over the bridge, through the tunnel and back, again and again.

// The command that has them set out, or takes them away: a world has none until it is asked for.
// Registered with Reflect, its field Saved, by RegisterRamblerTypes.
struct SendRamblers
{
	bool on{true};
};

void RegisterRamblerTypes();

// Has the world's characters walk (Ai::Walking) by the meshes given, and registers the command and the
// ramblers' own rule: one that has arrived goes on to the next place of the round.
void AttachRamblers(
    Sim::SimWorld &world, Physics::PhysicsWorld &physics, const Spatial::FrameIndices &indices,
    Ai::NavigationMeshes meshes, Ai::PiecedMeshes pieced);

// Them, in entity order, none for none.
std::vector<entt::entity> FindRamblers(const entt::registry &world);
} // namespace Jettison::Sample
