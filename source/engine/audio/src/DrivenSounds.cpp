#include <jettison/audio/DrivenSounds.h>

#include <algorithm>
#include <cmath>
#include <format>
#include <functional>
#include <stdexcept>

#include <jettison/core/Log.h>
#include <jettison/scene/Components.h>
#include <jettison/sim/DefinitionRegistry.h>

#include "Follow.h"

namespace Jettison::Audio
{
namespace
{
constexpr Core::Category kAudio{"audio"};

bool FromZero(float value)
{
	return value >= 0.0f && std::isfinite(value);
}


std::string_view ProblemOf(const DrivenSound &sound)
{
	if (sound.layers.empty())
		return "has no layers";
	for (const DrivenLayer &layer : sound.layers)
	{
		if (layer.sound.empty())
			return "has a layer that names no sound";
		if (!FromZero(layer.restVolume) || !FromZero(layer.fullVolume) ||
		    !FromZero(layer.midVolume.value_or(0.0f)))
			return "has a layer whose volume is not a number from 0";
		if (!(layer.midDrive > 0.0f) || !(layer.midDrive < 1.0f))
			return "has a layer whose midDrive is not between 0 and 1";
		if (!(layer.restPitch > 0.0f) || !(layer.fullPitch > 0.0f) || !std::isfinite(layer.restPitch) ||
		    !std::isfinite(layer.fullPitch))
			return "has a layer whose pitch is not a number above 0";
	}
	if (!FromZero(sound.easeSeconds))
		return "has an ease that is not a number of seconds from 0";
	if (!std::isfinite(sound.matters))
		return "matters by what is not a number of decibels";
	return {};
}


float VolumeAt(const DrivenLayer &layer, float drive)
{
	if (!layer.midVolume)
		return std::lerp(layer.restVolume, layer.fullVolume, drive);
	return drive < layer.midDrive
	           ? std::lerp(layer.restVolume, *layer.midVolume, drive / layer.midDrive)
	           : std::lerp(
	                 *layer.midVolume, layer.fullVolume,
	                 (drive - layer.midDrive) / (1.0f - layer.midDrive));
}


// From 0 to 1, a NaN 0.
float DriveOf(const DrivenSoundComponent &component)
{
	return component.drive > 0.0f ? std::min(component.drive, 1.0f) : 0.0f;
}
} // namespace


DrivenSounds::DrivenSounds(const Sim::DefinitionRegistry &definitions)
{
	for (const std::string &name : definitions.Names<DrivenSound>())
	{
		const DrivenSound &sound = *definitions.Find<DrivenSound>(name);
		if (const std::string_view problem = ProblemOf(sound); !problem.empty())
			throw std::runtime_error(std::format("{}/{}: {}", kDrivenSoundDirectory, name, problem));
		m_sounds.emplace(name, sound);
	}
}


void DrivenSounds::Update(const entt::registry &registry, AudioSystem &audio, double deltaSeconds)
{
	using Scene::WorldTransformComponent;
	std::erase_if(
	    m_playing,
	    [&](const auto &item)
	    {
		    const auto &[entity, playing] = item;
		    const auto *component =
		        registry.valid(entity) ? registry.try_get<DrivenSoundComponent>(entity) : nullptr;
		    if (component != nullptr && component->sound == playing.sound &&
		        registry.all_of<WorldTransformComponent>(entity))
			    return false;
		    for (const SourceHandle source : playing.sources)
			    audio.Stop(source, kFadeSeconds);
		    return true;
	    });

	for (const auto [entity, component, world] :
	     registry.view<const DrivenSoundComponent, const WorldTransformComponent>().each())
	{
		const auto [found, fresh] = m_playing.try_emplace(entity);
		Playing &playing = found->second;
		const float drive = DriveOf(component);
		if (fresh)
		{
			playing.sound = component.sound;
			playing.drive = drive;
			const auto defined = m_sounds.find(component.sound);
			if (defined == m_sounds.end())
				Core::Log(
				    Core::Severity::Warning, kAudio, "No driven sound is called '{}'", component.sound);
			else
				playing.pDefinition = &defined->second;
		}
		if (playing.pDefinition == nullptr)
			continue;
		const DrivenSound &sound = *playing.pDefinition;
		const auto most = static_cast<float>(deltaSeconds) / sound.easeSeconds;
		playing.drive = sound.easeSeconds > 0.0f
		                    ? std::clamp(drive, playing.drive - most, playing.drive + most)
		                    : drive;

		const Scene::Carried carried = Scene::CarriedBy(registry, entity);
		const float matters = sound.matters + MattersOf(registry, entity);
		for (std::size_t index = 0; index < sound.layers.size(); ++index)
		{
			const DrivenLayer &layer = sound.layers[index];
			const float volume = VolumeAt(layer, playing.drive) * component.volume;
			if (fresh)
				playing.sources.push_back(audio.Play(
				    layer.sound, sound.bus, glm::dvec3{world.matrix[3]}, true,
				    {sound.minDistance, sound.maxDistance, Falloff{}.rolloff}, volume, kFadeSeconds));
			const SourceHandle source = playing.sources[index];
			Follow(audio, source, world.matrix, carried, sound.occlusion, sound.room, matters);
			Fix(audio, source, registry, entity, sound.structure);
			audio.SetInHelmet(source, sound.inHelmet);
			audio.SetDoppler(source, sound.doppler);
			audio.SetMuffle(source, component.muffle);
			audio.SetPitch(source, std::lerp(layer.restPitch, layer.fullPitch, playing.drive));
			audio.SetVolume(source, volume);
		}
	}
}


void DrivenSounds::Clear(AudioSystem &audio)
{
	for (const auto &[entity, playing] : m_playing)
		for (const SourceHandle source : playing.sources)
			audio.Stop(source);
	m_playing.clear();
}
} // namespace Jettison::Audio
