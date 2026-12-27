#include <jettison/audio/LightSounds.h>

#include <entt/entt.hpp>

#include <string>

#include <jettison/audio/DrivenSounds.h>
#include <jettison/cues/CueQueue.h>
#include <jettison/scene/Components.h>
#include <jettison/scene/EventCue.h>

namespace Jettison::Audio
{
void UpdateLightSounds(
    entt::registry &scene, Cues::CueQueue &cues, const Scene::LightMoment &moment, double before)
{
	for (const auto [entity, light] : scene.view<const Scene::LightComponent>().each())
	{
		const auto *pLevel = scene.try_get<Scene::LightLevelComponent>(entity);
		const bool flickers = light.animation && light.animation->flicker;
		if (light.sound.empty() && !flickers && (pLevel == nullptr || pLevel->arcs.empty()))
			continue;
		const bool hidden = scene.all_of<Scene::HiddenComponent>(entity);
		const float share = hidden ? 0.0f : Scene::LightOutputAt(light, pLevel, moment).share;
		if (!light.sound.empty())
		{
			auto &driven = scene.get_or_emplace<DrivenSoundComponent>(entity);
			driven.sound = light.sound;
			driven.drive = share;
		}

		// One that is off, by the scene or by its sequence's brightness, does not arc.
		if (hidden || (!light.active && pLevel == nullptr))
			continue;
		const auto send = [&](double age, bool strike)
		{
			std::string name{light.sound.empty() ? kLightCue : std::string_view{light.sound}};
			name += strike ? kStrikeCue : kCrackleCue;
			Cues::Cue cue{.name = name, .entity = entity};
			cue.Add(Scene::kCueAge, age);
			cues.Send(cue);
		};
		if (pLevel != nullptr)
			for (const Scene::LightArc &arc : pLevel->arcs)
				send(arc.age, arc.strike);
		if (flickers && (pLevel == nullptr || pLevel->brightness > 0.0f))
			for (const Math::FlickerArc &arc :
			     Math::ArcsBetween(*light.animation->flicker, before, moment.time))
				send(moment.time - arc.time, arc.strike);
	}
}
} // namespace Jettison::Audio
