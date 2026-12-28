#pragma once

#include <glm/glm.hpp>

#include <jettison/audio/AudioSystem.h>
#include <jettison/scene/SimProxies.h>

namespace Jettison::Audio
{
// A loop's start and stop, wherever in its wave it is: long enough not to click.
inline constexpr float kFadeSeconds = 0.05f;

// A sound put where the entity it is heard from is this frame, going as fast as what carries it, whose
// own body does not stand before it, with its occlusion and its share of the room (SetRoomShare).
inline void Follow(
    AudioSystem &audio, SourceHandle source, const glm::dmat4 &world, const Scene::Carried &carried,
    float occlusion, float room)
{
	audio.SetPosition(source, glm::dvec3{world[3]});
	audio.SetVelocity(source, carried.velocity);
	audio.SetOcclusion(source, occlusion, carried.simEntity);
	audio.SetRoomShare(source, room);
}
} // namespace Jettison::Audio
