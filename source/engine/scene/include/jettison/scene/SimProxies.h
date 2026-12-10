#pragma once

#include <entt/entt.hpp>

#include <jettison/sim/Snapshot.h>

namespace Jettison::Scene
{
struct SimProxyComponent;

// Presentation's proxies of the simulation's entities (SimProxyComponent), from its snapshots.

// The sync phase's half for the simulation: writes each proxy's simulation transform, alpha of the
// way from previous to current, into the proxy's runtime fields (SimProxyComponent::shown), which take
// the place of its TransformComponent's translation and rotation and keep its scale. The position stays
// in double precision, in its frame (Sim::InFrame); it becomes a float only when the renderer takes the
// camera's position off it (docs/coordinates.md). A proxy whose simulation entity has no transform is
// left where it was: the events that say why are presentation's to act on. Each proxy's correction is
// drawn, and faded over the frame's real seconds.
void SyncSimProxies(
    entt::registry &presentation, const Sim::Snapshot &previous, const Sim::Snapshot &current,
    double alpha, double realSeconds);

// A correction moved the proxy's simulation entity outside a step, from before to after
// (Sim::Predictor::Correct): the proxy goes on being drawn where it was, and SyncSimProxies pulls it to
// where it now is over about 100 ms. One moved further than a pull is seen as one, 25 m, is drawn there
// at once.
void CorrectSimProxy(
    SimProxyComponent &proxy, const Sim::Transform &before, const Sim::Transform &after);
} // namespace Jettison::Scene
