#pragma once

#include <glm/glm.hpp>

#include <jettison/audio/AudioSystem.h>
#include <jettison/audio/SoundSources.h>
#include <jettison/scene/Components.h>
#include <jettison/scene/SimProxies.h>

namespace Jettison::Audio
{
// A loop's start and stop, wherever in its wave it is: long enough not to click.
inline constexpr float kFadeSeconds = 0.05f;

// What a game says that what is heard from an entity matters (MattersComponent); 0 for no entity.
inline float MattersOf(const entt::registry &registry, entt::entity entity)
{
	while (registry.valid(entity))
	{
		if (const auto *matters = registry.try_get<MattersComponent>(entity))
			return matters->decibels;
		const auto *parent = registry.try_get<Scene::ParentComponent>(entity);
		entity = parent != nullptr ? parent->entity : entt::entity{entt::null};
	}
	return 0.0f;
}


// A sound put where the entity it is heard from is this frame, going as fast as what carries it, whose
// own body does not stand before it, with its occlusion, its share of the room (SetRoomShare) and how
// much it matters.
inline void Follow(
    AudioSystem &audio, SourceHandle source, const glm::dmat4 &world, const Scene::Carried &carried,
    float occlusion, float room, float matters)
{
	audio.SetPosition(source, glm::dvec3{world[3]});
	audio.SetVelocity(source, carried.velocity);
	audio.SetOcclusion(source, occlusion, carried.simEntity);
	audio.SetRoomShare(source, room);
	audio.SetMatters(source, matters);
}
} // namespace Jettison::Audio
