#pragma once

#include <entt/entt.hpp>

namespace Jettison::Physics
{
struct Parts;
}
namespace Jettison::Resource
{
class ResourceManager;
}
namespace Jettison::Sim
{
struct Snapshot;
}

namespace Jettison::App
{
// Shows a vehicle's moving parts (Physics::Parts) on its model, a scene entity with a rig: a layer of
// the model's (Animation::AnimationLayersComponent) for each, held at the part's place in the rig's
// clip of its name, between the two newest snapshots at alpha. Call it each frame before
// "scene.update". A part the rig has no clip for is logged once and stays as the model is at rest;
// until the rig is loaded, and for a vehicle with no parts, it does nothing.
void PoseParts(
    entt::registry &scene, entt::entity model, const Resource::ResourceManager &resources,
    const Sim::Snapshot &previous, const Sim::Snapshot &current, double alpha, entt::entity vehicle);

// The same with the parts where they are given, for a vehicle the snapshots do not have, such as one a
// server streams.
void PoseParts(
    entt::registry &scene, entt::entity model, const Resource::ResourceManager &resources,
    const Physics::Parts &parts);
} // namespace Jettison::App
