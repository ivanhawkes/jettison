#include <jettison/audio/SoundSources.h>

#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

#include <jettison/animation/Components.h>
#include <jettison/scene/Components.h>

#include "Follow.h"

namespace Jettison::Audio
{
namespace
{
// The string tables' names for who speaks, by the scene's own for them.
constexpr std::string_view kSpeakerKeys = "speakers.";
} // namespace


void SoundSources::Update(entt::registry &registry, AudioSystem &audio)
{
	using Scene::WorldTransformComponent;

	// Gone: the entity was destroyed, or lost its component or its transform.
	std::vector<entt::entity> gone;
	for (const auto &[entity, playing] : m_playing)
		if (!registry.valid(entity) ||
		    !registry.all_of<SoundComponent, WorldTransformComponent>(entity))
			gone.push_back(entity);
	for (const entt::entity entity : gone)
	{
		audio.Stop(m_playing.at(entity).source);
		m_playing.erase(entity);
	}

	const auto follow = [&](entt::entity entity, SourceHandle source, const SoundComponent &component,
	                        const WorldTransformComponent &world)
	{
		Follow(
		    audio, source, world.matrix, Scene::CarriedBy(registry, entity), component.occlusion,
		    component.room, MattersOf(registry, entity));
		audio.SetDoppler(source, component.bus == Bus::Voice ? 0.0f : component.doppler);
		audio.SetMuffle(source, component.muffle);
		Fix(audio, source, registry, entity, component.structure);
		audio.SetInHelmet(source, component.inHelmet);
	};
	std::vector<entt::entity> ended;
	for (const auto [entity, component, world] :
	     registry.view<const SoundComponent, const WorldTransformComponent>().each())
	{
		const auto found = m_playing.find(entity);
		if (found != m_playing.end() && found->second.sound == component.sound &&
		    found->second.bus == component.bus && found->second.falloff == component.falloff &&
		    found->second.loop == component.loop)
		{
			if (!component.loop && !audio.IsPlaying(found->second.source))
				ended.push_back(entity);
			follow(entity, found->second.source, component, world);
			audio.SetVolume(found->second.source, component.volume);
			continue;
		}
		if (found != m_playing.end())
			audio.Stop(found->second.source);
		const SourceHandle source = audio.Play(
		    component.sound, component.bus, glm::dvec3{world.matrix[3]}, component.loop,
		    component.falloff, component.volume);
		follow(entity, source, component, world);
		const auto *pId = registry.try_get<Scene::SceneEntityId>(entity);
		audio.SetWords(
		    source,
		    {{},
		     component.speaker.empty() && pId != nullptr ? std::string{kSpeakerKeys}.append(pId->value)
		                                                 : component.speaker});

		// Kept when it would not play too (an empty handle), so a missing file is reported once and
		// not tried again every frame.
		m_playing[entity] = {source, component.sound, component.bus, component.falloff, component.loop};
	}
	for (const entt::entity entity : ended)
	{
		registry.remove<SoundComponent>(entity);
		m_playing.erase(entity);
	}
}


void SoundSources::UpdateSpeech(entt::registry &registry, const AudioSystem &audio) const
{
	registry.clear<Animation::SpeechComponent>();
	for (const auto &[entity, playing] : m_playing)
		if (playing.bus == Bus::Voice && registry.valid(entity) && audio.IsPlaying(playing.source))
			registry.emplace<Animation::SpeechComponent>(
			    entity, std::filesystem::path{playing.sound}.stem().string(),
			    static_cast<float>(audio.PlayPosition(playing.source)));
}


void SoundSources::Clear(AudioSystem &audio)
{
	for (const auto &[entity, playing] : m_playing)
		audio.Stop(playing.source);
	m_playing.clear();
}
} // namespace Jettison::Audio
