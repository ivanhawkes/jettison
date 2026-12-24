#include <jettison/audio/EventSounds.h>

#include <jettison/audio/DrivenSounds.h>

#include <format>
#include <stdexcept>

#include <jettison/reflect/Reflect.h>
#include <jettison/sim/DefinitionRegistry.h>
#include <jettison/sim/Events.h>

namespace Jettison::Audio
{
void RegisterTypes()
{
	static const bool registered = []
	{
		using namespace Reflect;
		// The buses' one table of names: what a sound file, the settings and the console all say.
		RegisterEnum<Bus>("Audio.Bus")
		    .Value<Bus::Master>("master")
		    .Value<Bus::Music>("music")
		    .Value<Bus::Effects>("effects")
		    .Value<Bus::Ui>("ui")
		    .Value<Bus::Voice>("voice");
		RegisterType<EventSound>("Audio.EventSound")
		    .Field<&EventSound::event>("event", Attribute::Saved)
		    .Field<&EventSound::clip>("clip", Attribute::Saved)
		    .Field<&EventSound::sequence>("sequence", Attribute::Saved)
		    .Field<&EventSound::sound>("sound", Attribute::Saved)
		    .Field<&EventSound::bus>("bus", Attribute::Saved)
		    .Field<&EventSound::at>("at", Attribute::Saved)
		    .Field<&EventSound::volume>("volume", Attribute::Saved)
		    .Field<&EventSound::minDistance>("minDistance", Attribute::Saved)
		    .Field<&EventSound::maxDistance>("maxDistance", Attribute::Saved)
		    .Field<&EventSound::occlusion>("occlusion", Attribute::Saved);
		RegisterType<DrivenLayer>("Audio.DrivenLayer")
		    .Field<&DrivenLayer::sound>("sound", Attribute::Saved)
		    .Field<&DrivenLayer::restVolume>("restVolume", Attribute::Saved)
		    .Field<&DrivenLayer::fullVolume>("fullVolume", Attribute::Saved)
		    .Field<&DrivenLayer::restPitch>("restPitch", Attribute::Saved)
		    .Field<&DrivenLayer::fullPitch>("fullPitch", Attribute::Saved);
		RegisterType<DrivenSound>("Audio.DrivenSound")
		    .Field<&DrivenSound::layers>("layers", Attribute::Saved)
		    .Field<&DrivenSound::bus>("bus", Attribute::Saved)
		    .Field<&DrivenSound::minDistance>("minDistance", Attribute::Saved)
		    .Field<&DrivenSound::maxDistance>("maxDistance", Attribute::Saved)
		    .Field<&DrivenSound::easeSeconds>("easeSeconds", Attribute::Saved)
		    .Field<&DrivenSound::doppler>("doppler", Attribute::Saved)
		    .Field<&DrivenSound::occlusion>("occlusion", Attribute::Saved);
		return true;
	}();
	(void)registered;
}


EventSounds::EventSounds(const Sim::DefinitionRegistry &definitions)
{
	for (const std::string &name : definitions.Names<EventSound>())
	{
		const EventSound &sound = *definitions.Find<EventSound>(name);
		const int named = (sound.event.empty() ? 0 : 1) + (sound.clip.empty() ? 0 : 1) +
		                  (sound.sequence.empty() ? 0 : 1);
		if (named != 1)
			throw std::runtime_error(
			    std::format(
			        "{}/{}: a sound is for a simulation event, a clip's or a sequence's, and names one "
			        "of them",
			        kEventSoundDirectory, name));
		if (sound.event.empty())
		{
			if (!sound.at.empty())
				throw std::runtime_error(
				    std::format(
				        "{}/{}: a clip's event is heard from its player and a sequence's flat, and is "
				        "placed at no field",
				        kEventSoundDirectory, name));
			if (sound.clip.empty())
				m_sequenceSounds[sound.sequence].push_back(sound);
			else
				m_clipSounds[sound.clip].push_back(sound);
			continue;
		}
		const entt::meta_type type = Reflect::Resolve(sound.event);
		if (!type)
			throw std::runtime_error(
			    std::format(
			        "{}/{}: no event type {} is registered with Reflect", kEventSoundDirectory, name,
			        sound.event));
		entt::meta_data at;
		if (!sound.at.empty())
		{
			at = Reflect::FindField(type, sound.at);
			if (!at || at.type() != entt::resolve<entt::entity>())
				throw std::runtime_error(
				    std::format(
				        "{}/{}: {} has no entity field {} to place the sound at", kEventSoundDirectory,
				        name, sound.event, sound.at));
		}
		m_sounds[type.info().hash()].push_back({sound, at});
	}
}


std::size_t EventSounds::Play(
    const Sim::SimEvent &event, AudioSystem &audio, const PositionOf &positionOf) const
{
	const auto found = m_sounds.find(event.event.type().info().hash());
	if (found == m_sounds.end())
		return 0;
	std::size_t started = 0;
	for (const Mapped &mapped : found->second)
	{
		const EventSound &sound = mapped.sound;
		std::optional<glm::dvec3> position;
		entt::entity emitter = entt::null;
		if (mapped.at)
		{
			const entt::meta_any value = mapped.at.get(event.event);
			const auto *pEntity = value.try_cast<entt::entity>();
			if (pEntity != nullptr && *pEntity != entt::null && positionOf)
			{
				emitter = *pEntity;
				position = positionOf(emitter);
			}
		}
		started += Start(sound, position, audio, emitter) ? 1 : 0;
	}
	return started;
}


std::size_t EventSounds::PlayClipEvent(
    std::string_view name, const std::optional<glm::dvec3> &position, AudioSystem &audio) const
{
	return PlayNamed(m_clipSounds, name, position, audio);
}


std::size_t EventSounds::PlaySequenceEvent(std::string_view name, AudioSystem &audio) const
{
	return PlayNamed(m_sequenceSounds, name, std::nullopt, audio);
}


std::size_t EventSounds::PlayNamed(
    const ByName &sounds, std::string_view name, const std::optional<glm::dvec3> &position,
    AudioSystem &audio)
{
	const auto found = sounds.find(name);
	if (found == sounds.end())
		return 0;
	std::size_t started = 0;
	for (const EventSound &sound : found->second)
		started += Start(sound, position, audio) ? 1 : 0;
	return started;
}


std::size_t EventSounds::Events() const
{
	return m_sounds.size() + m_clipSounds.size() + m_sequenceSounds.size();
}


std::size_t EventSounds::Sounds() const
{
	std::size_t count = 0;
	for (const auto &[type, sounds] : m_sounds)
		count += sounds.size();
	for (const auto &[clip, sounds] : m_clipSounds)
		count += sounds.size();
	for (const auto &[sequence, sounds] : m_sequenceSounds)
		count += sounds.size();
	return count;
}


bool EventSounds::Start(
    const EventSound &sound, const std::optional<glm::dvec3> &position, AudioSystem &audio,
    entt::entity emitter)
{
	const SourceHandle source =
	    position ? audio.Play(
	                   sound.sound, sound.bus, *position, false,
	                   Falloff{sound.minDistance, sound.maxDistance, Falloff{}.rolloff}, sound.volume)
	             : audio.PlayFlat(sound.sound, sound.bus, false, sound.volume);
	audio.SetOcclusion(source, sound.occlusion, emitter);
	return source != SourceHandle{};
}
} // namespace Jettison::Audio
