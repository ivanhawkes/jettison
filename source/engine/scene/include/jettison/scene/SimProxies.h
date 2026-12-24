#pragma once

#include <entt/entt.hpp>
#include <glm/vec3.hpp>

#include <optional>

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
// drawn, and faded over the frame's real seconds. Its velocity is what the last step moved the entity
// by, over the step's time; one step that changes it by more than 5 m/s is taken for a jump (a
// teleport, a correction) and the velocity before it kept, for that step alone, so a jump has no speed.
void SyncSimProxies(
    entt::registry &presentation, const Sim::Snapshot &previous, const Sim::Snapshot &current,
    double alpha, double realSeconds);

// A correction moved the proxy's simulation entity outside a step, from before to after
// (Sim::Predictor::Correct): the proxy goes on being drawn where it was, and SyncSimProxies pulls it to
// where it now is over about 100 ms. One moved further than a pull is seen as one, 25 m, is drawn there
// at once.
void CorrectSimProxy(
    SimProxyComponent &proxy, const Sim::Transform &before, const Sim::Transform &after);

// What carries a presentation entity through the frame, for what is heard from it or by it.
struct Carried
{
	// The simulation entity it shows, or is part of; null for none.
	entt::entity simEntity{entt::null};

	// In the frame, in metres a second; none where nothing says.
	std::optional<glm::dvec3> velocity;
};

// By the nearest proxy it is or is under, whose velocity it has, a turn's left out. Under none it
// stands still, unless a game places it (PlacementComponent), when nothing says how fast it goes.
Carried CarriedBy(const entt::registry &registry, entt::entity entity);

// A camera by its pose's carrier; where it was authored, with no pose, it stands still. Nothing says
// for a pose of no carrier, nor while a sequence has the camera, whose shots cut.
Carried CameraCarriedBy(const entt::registry &registry, entt::entity camera);
} // namespace Jettison::Scene
