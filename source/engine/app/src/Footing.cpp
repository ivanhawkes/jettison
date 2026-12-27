#include <jettison/app/Footing.h>

#include <glm/glm.hpp>

#include <optional>

#include <jettison/animation/Clip.h>
#include <jettison/animation/Components.h>
#include <jettison/cues/CueQueue.h>
#include <jettison/cues/Tags.h>
#include <jettison/physics/SnapshotPicker.h>
#include <jettison/scene/Components.h>
#include <jettison/scene/SceneSystems.h>
#include <jettison/scene/SimProxies.h>
#include <jettison/sim/Snapshot.h>

namespace Jettison::App
{
namespace
{
// How far over the feet the ray starts and how far under them it ends, in metres: past a step's height,
// so a foot on the next step up or down is still over what holds the walker.
constexpr double kFootReach = 0.5;
} // namespace


std::string_view Footing::Under(const glm::dvec3 &feet, const glm::dvec3 &up, entt::entity walker) const
{
	const std::optional<Physics::CastHit> hit = picker.CastRay(
	    previous, current, alpha, frame, feet + up * kFootReach, -up, 2.0 * kFootReach,
	    {.ignore = walker});
	const auto *pBody = hit ? current.Get<Physics::Body>(hit->entity) : nullptr;
	return pBody != nullptr ? picker.SurfaceOf(*pBody, hit->part, hit->surface) : std::string_view{};
}


void SendClipEvent(
    Cues::CueQueue &cues, const entt::registry &scene, const Scene::ClipEventFired &event,
    const Footing *pFooting)
{
	const std::string_view name = event.name;
	if (name.starts_with(Animation::kHoldTagEvent) || name.starts_with(Animation::kReleaseTagEvent))
		return;
	Cues::Cue cue{.name = name, .entity = event.player};
	if (Cues::IsUnder(name, kFootCue) && scene.valid(event.player))
	{
		if (const auto *pWalk = scene.try_get<Animation::LocomotionComponent>(event.player))
			cue.Add(kSpeedValue, double{glm::length(pWalk->velocity)});
		const auto *pWorld = scene.try_get<Scene::WorldTransformComponent>(event.player);
		if (pFooting != nullptr && pWorld != nullptr)
		{
			const std::string_view surface = pFooting->Under(
			    glm::dvec3{pWorld->matrix[3]}, glm::normalize(glm::dvec3{pWorld->matrix[1]}),
			    Scene::CarriedBy(scene, event.player).simEntity);
			if (!surface.empty())
				cue.Add(kSurfaceValue, surface);
		}
	}
	cues.Send(cue);
}
} // namespace Jettison::App
