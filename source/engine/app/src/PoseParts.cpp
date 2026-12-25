#include <jettison/app/PoseParts.h>

#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

#include <jettison/animation/Clip.h>
#include <jettison/animation/Components.h>
#include <jettison/animation/Rig.h>
#include <jettison/core/Log.h>
#include <jettison/physics/Parts.h>
#include <jettison/resource/ResourceManager.h>
#include <jettison/scene/Components.h>
#include <jettison/sim/Snapshot.h>

namespace Jettison::App
{
namespace
{
constexpr Core::Category kParts{"parts"};
}


void PoseParts(
    entt::registry &scene, entt::entity model, const Resource::ResourceManager &resources,
    const Sim::Snapshot &previous, const Sim::Snapshot &current, double alpha, entt::entity vehicle)
{
	const auto *parts = current.Get<Physics::Parts>(vehicle);
	if (parts == nullptr)
		return;
	Physics::Parts shown = *parts;
	if (const auto *before = previous.Get<Physics::Parts>(vehicle))
		for (Physics::Part &part : shown.parts)
			if (const Physics::Part *was = Physics::FindPart(*before, part.name))
				part.position = std::lerp(was->position, part.position, alpha);
	PoseParts(scene, model, resources, shown);
}


void PoseParts(
    entt::registry &scene, entt::entity model, const Resource::ResourceManager &resources,
    const Physics::Parts &parts)
{
	const auto *rigged = scene.try_get<Scene::RigComponent>(model);
	const Animation::Rig *rig = rigged != nullptr ? resources.TryGet(rigged->rig) : nullptr;
	if (rig == nullptr)
		return;
	std::vector<Animation::AnimationLayer> &layers =
	    scene.get_or_emplace<Animation::AnimationLayersComponent>(model).layers;
	for (const Physics::Part &part : parts.parts)
	{
		const Animation::Clip *clip = Animation::FindClip(rig->clips, part.name);
		auto layer = std::ranges::find_if(
		    layers,
		    [&](const Animation::AnimationLayer &other) { return other.player.clipName == part.name; });
		if (layer == layers.end())
		{
			if (clip == nullptr)
				Core::Log(
				    Core::Severity::Error, kParts,
				    "The vehicle's part '{}' has no clip of that name in its model: shown at rest",
				    part.name);
			layer = layers.emplace(layers.end());
			layer->player.clipName = part.name;
			layer->player.playing = false;
		}
		layer->player.time =
		    clip != nullptr ? static_cast<float>(part.position) * clip->duration : 0.0f;
	}
}
} // namespace Jettison::App
