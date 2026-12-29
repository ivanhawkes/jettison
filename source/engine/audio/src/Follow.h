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

// The entity with a component that is nearest up from one, itself first; null for none.
template <typename Component>
entt::entity NearestWith(const entt::registry &registry, entt::entity entity)
{
	while (registry.valid(entity) && !registry.all_of<Component>(entity))
	{
		const auto *parent = registry.try_get<Scene::ParentComponent>(entity);
		entity = parent != nullptr ? parent->entity : entt::entity{entt::null};
	}
	return registry.valid(entity) ? entity : entt::entity{entt::null};
}


// What a game says that what is heard from an entity matters (MattersComponent); 0 for no entity.
inline float MattersOf(const entt::registry &registry, entt::entity entity)
{
	const entt::entity with = NearestWith<MattersComponent>(registry, entity);
	return with != entt::null ? registry.get<MattersComponent>(with).decibels : 0.0f;
}


// Has a sound fixed, by so much, to the structure that the entity it is heard from is of.
inline void Fix(
    AudioSystem &audio, SourceHandle source, const entt::registry &registry, entt::entity entity,
    float share)
{
	audio.SetFixed(
	    source,
	    share > 0.0f ? NearestWith<Scene::StructureComponent>(registry, entity)
	                 : entt::entity{entt::null},
	    share);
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
