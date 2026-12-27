#pragma once

#include <entt/entity/fwd.hpp>

#include <string_view>

namespace Jettison::Cues
{
class CueQueue;
}
namespace Jettison::Scene
{
struct LightMoment;
}

namespace Jettison::Audio
{
// What follows the name of a light's sound (Scene::LightComponent::sound), or kLightCue for one of
// none, in the cue it sends as it arcs: tube.strike, light.crackle.
inline constexpr std::string_view kLightCue = "light";
inline constexpr std::string_view kStrikeCue = ".strike";
inline constexpr std::string_view kCrackleCue = ".crackle";

// Once a frame, after the sequences and before the cues are delivered: each light with a sound drives
// it (DrivenSoundComponent) by how bright it shines at the moment given, off where its layer is hidden;
// and each that arced after the time before, the last call's moment, up to that one, by its animation
// or its sequence, sends a cue from its entity, with how long ago as Scene::kCueAge. One function of a
// seed and the time so has the light, its sounds and whatever else answers the cue in step. The arcs
// are as they are where flashing is held down, and the drive follows the eased light.
void UpdateLightSounds(
    entt::registry &scene, Cues::CueQueue &cues, const Scene::LightMoment &moment, double before);
} // namespace Jettison::Audio
