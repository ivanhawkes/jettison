#pragma once

#include <entt/entt.hpp>
#include <glm/vec3.hpp>

#include <cstdint>
#include <string_view>

namespace Jettison::Cues
{
class CueQueue;
}
namespace Jettison::Physics
{
class SnapshotPicker;
}
namespace Jettison::Scene
{
struct ClipEventFired;
}
namespace Jettison::Sim
{
struct Snapshot;
}

namespace Jettison::App
{
// What is underfoot, from the bodies as the frame draws them (Physics::SnapshotPicker), as Obstruction
// asks what is in the way: a ray of a metre, about the feet, down through what stands there.
struct Footing
{
	const Physics::SnapshotPicker &picker;
	const Sim::Snapshot &previous;
	const Sim::Snapshot &current;
	double alpha;

	// The frame the bodies and the feet are in (Sim::InFrame).
	std::uint64_t frame;

	// The surface (Physics::ShapeDefinition::surface) of the part of the body under the feet, passed
	// through the walker's own, or nothing for none there or one that does not say.
	std::string_view Under(const glm::dvec3 &feet, const glm::dvec3 &up, entt::entity walker) const;
};

// The name every step's cue is beneath, as the cook marks a clip's contacts (foot.left), and the values
// it carries: the surface's name, where it has one, and how fast the walker goes over the ground, in
// metres a second (Animation::LocomotionComponent), where the model has it.
inline constexpr std::string_view kFootCue = "foot";
inline constexpr std::string_view kSurfaceValue = "surface";
inline constexpr std::string_view kSpeedValue = "speed";

// Sends a clip's event as a cue of its name, from the entity whose clip it is (docs/cues.md), a step
// with what it lands on by the footing, null for none. A model's origin is taken to be at its feet. An
// event that holds a tag or lets one go is sent as the tag's own cue, by the scene's update, not here.
void SendClipEvent(
    Cues::CueQueue &cues, const entt::registry &scene, const Scene::ClipEventFired &event,
    const Footing *pFooting);
} // namespace Jettison::App
