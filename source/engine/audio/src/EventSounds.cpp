#include <jettison/audio/EventSounds.h>

#include <jettison/audio/DrivenSounds.h>

#include <algorithm>
#include <cmath>
#include <format>
#include <stdexcept>

#include <jettison/reflect/Reflect.h>
#include <jettison/scene/Components.h>
#include <jettison/scene/EventCue.h>
#include <jettison/scene/SimProxies.h>
#include <jettison/sim/DefinitionRegistry.h>

#include "Follow.h"

namespace Jettison::Audio
{
namespace
{
// Whether a registered type is beneath the name: Physics.Picked is beneath Physics.
bool IsTypeParent(std::string_view name)
{
	return std::ranges::any_of(
	    entt::resolve(), [&](const auto &item) { return Cues::IsUnder(item.second.name(), name); });
}


// What is wrong with a simulation's event's sound, or nothing.
std::string ProblemOfEvent(const EventSound &sound)
{
	const std::string_view event = std::string_view{sound.cue}.substr(Scene::kEventCue.size());
	const entt::meta_type type = Reflect::Resolve(event);
	if (!type && (!sound.at.empty() || !IsTypeParent(event)))
		return std::format("no event type {} is registered with Reflect", event);
	if (sound.at.empty())
		return {};
	const entt::meta_data at = Reflect::FindField(type, sound.at);
	if (!at || at.type() != entt::resolve<entt::entity>())
		return std::format("{} has no entity field {} to place the sound at", event, sound.at);
	return {};
}


std::string ProblemOf(const EventSound &sound)
{
	if (sound.cue.empty() != sound.loop)
		return "a sound answers a cue or loops while its tags hold, and is one of them";
	if (sound.sounds.empty() || std::ranges::any_of(sound.sounds, &std::string::empty))
		return "names no sound file, or an empty one";
	for (const std::vector<std::string> *pTags : {&sound.all, &sound.any, &sound.none})
		for (const std::string &tag : *pTags)
			if (!Cues::IsName(tag))
				return std::format("'{}' is not a tag", tag);
	if (const std::string_view problem = Audio::ProblemOf(sound.swell); !problem.empty())
		return std::string{problem};
	if (sound.loop)
	{
		if (sound.all.empty() && sound.any.empty())
			return "loops with no tag to hold";
		if (!sound.match.empty() || !sound.at.empty() || sound.swell)
			return "loops, and asks what only a cue has: match, at or swell";
		return {};
	}
	if (!Cues::IsName(sound.cue))
		return std::format("'{}' is not a cue's name", sound.cue);
	return sound.cue.starts_with(Scene::kEventCue) ? ProblemOfEvent(sound) : std::string{};
}


std::vector<Core::StringId> Ids(const std::vector<std::string> &tags)
{
	std::vector<Core::StringId> ids;
	ids.reserve(tags.size());
	for (const std::string &tag : tags)
		ids.emplace_back(tag);
	return ids;
}


bool Matches(const EventSound &sound, const Cues::Cue &cue)
{
	return std::ranges::all_of(
	    sound.match,
	    [&](const auto &asked)
	    {
		    const auto *pName = cue.Get<std::string_view>(asked.first);
		    return pName != nullptr && *pName == asked.second;
	    });
}


Falloff FalloffOf(const EventSound &sound)
{
	return {sound.minDistance, sound.maxDistance, Falloff{}.rolloff};
}


const Scene::WorldTransformComponent *PlaceOf(const entt::registry &scene, entt::entity entity)
{
	return scene.valid(entity) ? scene.try_get<Scene::WorldTransformComponent>(entity) : nullptr;
}


// Whether an entity, or the world for a null one, plays a loop: its condition holds, by a tag the
// entity has itself, or by the world's alone.
bool Loops(const Cues::TagCondition &when, const entt::registry &scene, entt::entity entity)
{
	const Cues::TagsComponent *pWorld = Cues::WorldTags(scene);
	if (entity == entt::null)
		return Cues::Holds(when, nullptr, pWorld);
	const auto *pTags = scene.valid(entity) ? scene.try_get<Cues::TagsComponent>(entity) : nullptr;
	const auto has = [&](Core::StringId tag) { return Cues::HasTag(*pTags, tag); };
	return pTags != nullptr && scene.all_of<Scene::WorldTransformComponent>(entity) &&
	       (std::ranges::any_of(when.all, has) || std::ranges::any_of(when.any, has)) &&
	       Cues::Holds(when, pTags, pWorld);
}
} // namespace


float ShareOf(const std::optional<Swell> &swell, const Cues::Cue &cue)
{
	const double *pBy = swell ? cue.Get<double>(swell->by) : nullptr;
	if (pBy == nullptr)
		return 1.0f;
	const auto share = static_cast<float>(std::clamp(*pBy / double{swell->full}, 0.0, 1.0));
	return std::lerp(swell->least, 1.0f, share);
}


std::string_view ProblemOf(const std::optional<Swell> &swell)
{
	if (swell && swell->by.empty())
		return "swells by no value";
	return {};
}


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
		RegisterType<Swell>("Audio.Swell")
		    .Field<&Swell::by>("by", Attribute::Saved)
		    .Field<&Swell::least>("least", Attribute::Saved, kShare)
		    .Field<&Swell::full>("full", Attribute::Saved, kPositive);
		RegisterType<EventSound>("Audio.EventSound")
		    .Field<&EventSound::cue>("cue", Attribute::Saved)
		    .Field<&EventSound::loop>("loop", Attribute::Saved)
		    .Field<&EventSound::all>("all", Attribute::Saved)
		    .Field<&EventSound::any>("any", Attribute::Saved)
		    .Field<&EventSound::none>("none", Attribute::Saved)
		    .Field<&EventSound::match>("match", Attribute::Saved)
		    .Field<&EventSound::sounds>("sounds", Attribute::Saved)
		    .Field<&EventSound::bus>("bus", Attribute::Saved)
		    .Field<&EventSound::at>("at", Attribute::Saved)
		    .Field<&EventSound::volume>("volume", Attribute::Saved)
		    .Field<&EventSound::swell>("swell", Attribute::Saved)
		    .Field<&EventSound::minDistance>("minDistance", Attribute::Saved)
		    .Field<&EventSound::maxDistance>("maxDistance", Attribute::Saved)
		    .Field<&EventSound::occlusion>("occlusion", Attribute::Saved)
		    .Field<&EventSound::room>("room", Attribute::Saved)
		    .Field<&EventSound::structure>("structure", Attribute::Saved)
		    .Field<&EventSound::inHelmet>("inHelmet", Attribute::Saved)
		    .Field<&EventSound::matters>("matters", Attribute::Saved, kFinite)
		    .Field<&EventSound::caption>("caption", Attribute::Saved)
		    .Field<&EventSound::speaker>("speaker", Attribute::Saved);
		RegisterType<DrivenLayer>("Audio.DrivenLayer")
		    .Field<&DrivenLayer::sound>("sound", Attribute::Saved)
		    .Field<&DrivenLayer::restVolume>("restVolume", Attribute::Saved, kNotNegative)
		    .Field<&DrivenLayer::fullVolume>("fullVolume", Attribute::Saved, kNotNegative)
		    .Field<&DrivenLayer::midVolume>("midVolume", Attribute::Saved, kNotNegative)
		    .Field<&DrivenLayer::midDrive>(
		        "midDrive", Attribute::Saved,
		        Limits{.least = 0.0, .most = 1.0, .leastIsOut = true, .mostIsOut = true})
		    .Field<&DrivenLayer::restPitch>("restPitch", Attribute::Saved, kPositive)
		    .Field<&DrivenLayer::fullPitch>("fullPitch", Attribute::Saved, kPositive);
		RegisterType<DrivenSound>("Audio.DrivenSound")
		    .Field<&DrivenSound::layers>("layers", Attribute::Saved)
		    .Field<&DrivenSound::bus>("bus", Attribute::Saved)
		    .Field<&DrivenSound::minDistance>("minDistance", Attribute::Saved)
		    .Field<&DrivenSound::maxDistance>("maxDistance", Attribute::Saved)
		    .Field<&DrivenSound::easeSeconds>("easeSeconds", Attribute::Saved, kNotNegative)
		    .Field<&DrivenSound::doppler>("doppler", Attribute::Saved)
		    .Field<&DrivenSound::occlusion>("occlusion", Attribute::Saved)
		    .Field<&DrivenSound::room>("room", Attribute::Saved)
		    .Field<&DrivenSound::structure>("structure", Attribute::Saved)
		    .Field<&DrivenSound::inHelmet>("inHelmet", Attribute::Saved)
		    .Field<&DrivenSound::matters>("matters", Attribute::Saved, kFinite);
		return true;
	}();
	(void)registered;
}


EventSounds::EventSounds(const Sim::DefinitionRegistry &definitions)
{
	for (const std::string &name : definitions.Names<EventSound>())
	{
		const EventSound &sound = *definitions.Find<EventSound>(name);
		if (const std::string problem = ProblemOf(sound); !problem.empty())
			throw std::runtime_error(std::format("{}/{}: {}", kEventSoundDirectory, name, problem));
		(sound.loop ? m_loops : m_byCue[sound.cue])
		    .push_back({sound, {Ids(sound.all), Ids(sound.any), Ids(sound.none)}});
	}
}


std::vector<std::string> EventSounds::CueNames() const
{
	std::vector<std::string> names;
	names.reserve(m_byCue.size());
	for (const auto &[cue, sounds] : m_byCue)
		names.push_back(cue);
	return names;
}


std::size_t EventSounds::Sounds() const
{
	std::size_t count = m_loops.size();
	for (const auto &[cue, sounds] : m_byCue)
		count += sounds.size();
	return count;
}


const std::string &EventSounds::Take(Answering &answering)
{
	const std::vector<std::string> &files = answering.sound.sounds;
	if (files.size() == 1)
		return files.front();

	// Any but the last: drawn from one fewer, and past the last moved up by one.
	const bool first = answering.last == kNoFile;
	auto taken = static_cast<std::size_t>(
	    m_random.Range(std::int32_t{0}, static_cast<std::int32_t>(files.size()) - (first ? 1 : 2)));
	if (!first && taken >= answering.last)
		++taken;
	answering.last = taken;
	return files[taken];
}


std::size_t EventSounds::Answer(std::string_view listened, const Cues::Cue &cue, const Hearing &hearing)
{
	const auto found = m_byCue.find(listened);
	if (found == m_byCue.end())
		return 0;
	const auto *pTags = hearing.scene.valid(cue.entity)
	                        ? hearing.scene.try_get<Cues::TagsComponent>(cue.entity)
	                        : nullptr;
	const Cues::TagsComponent *pWorld = Cues::WorldTags(hearing.scene);
	const auto answers = [&](const Answering &answering)
	{ return Cues::Holds(answering.when, pTags, pWorld) && Matches(answering.sound, cue); };
	const bool met = std::ranges::any_of(
	    found->second, [&](const Answering &answering)
	    { return !answering.sound.match.empty() && answers(answering); });

	std::size_t started = 0;
	for (Answering &answering : found->second)
	{
		const EventSound &sound = answering.sound;
		if (sound.match.empty() == met || !answers(answering))
			continue;
		std::optional<glm::dvec3> position;
		entt::entity emitter = entt::null;
		if (!sound.at.empty())
		{
			const auto *pEntity = cue.Get<entt::entity>(sound.at);
			if (pEntity != nullptr && *pEntity != entt::null && hearing.positionOf)
			{
				emitter = *pEntity;
				position = hearing.positionOf(emitter);
			}
		}
		else
		{
			const Scene::WorldTransformComponent *pPlace = PlaceOf(hearing.scene, cue.entity);
			if (pPlace != nullptr)
				emitter = Scene::CarriedBy(hearing.scene, cue.entity).simEntity;
			if (cue.place || pPlace != nullptr)
				position = cue.place ? *cue.place : glm::dvec3{pPlace->matrix[3]};
		}
		const std::string &file = Take(answering);
		const float volume = sound.volume * ShareOf(sound.swell, cue);
		const SourceHandle source =
		    position ? hearing.audio.Play(file, sound.bus, *position, false, FalloffOf(sound), volume)
		             : hearing.audio.PlayFlat(file, sound.bus, false, volume);
		hearing.audio.SetOcclusion(source, sound.occlusion, emitter);
		hearing.audio.SetRoomShare(source, sound.room);
		hearing.audio.SetMatters(source, sound.matters + MattersOf(hearing.scene, cue.entity));
		Fix(hearing.audio, source, hearing.scene, cue.entity, sound.structure);
		hearing.audio.SetInHelmet(source, sound.inHelmet);
		hearing.audio.SetWords(source, {sound.caption, sound.speaker});
		started += source != SourceHandle{} ? 1 : 0;
	}
	return started;
}


void EventSounds::UpdateLoops(const entt::registry &scene, AudioSystem &audio)
{
	if (m_loops.empty())
		return;
	std::erase_if(
	    m_looping,
	    [&](const auto &item)
	    {
		    const auto &[key, source] = item;
		    if (Loops(m_loops[key.first].when, scene, key.second))
			    return false;
		    audio.Stop(source, kFadeSeconds);
		    return true;
	    });
	for (std::size_t index = 0; index < m_loops.size(); ++index)
	{
		Answering &loop = m_loops[index];
		const EventSound &sound = loop.sound;
		if (Loops(loop.when, scene, entt::null) && !m_looping.contains({index, entt::null}))
		{
			const SourceHandle source = audio.PlayFlat(Take(loop), sound.bus, true, sound.volume);
			audio.SetWords(source, {sound.caption, sound.speaker});
			audio.SetMatters(source, sound.matters);
			audio.SetInHelmet(source, sound.inHelmet);
			m_looping[{index, entt::null}] = source;
		}
		for (const entt::entity entity : scene.view<const Cues::TagsComponent>())
		{
			if (!Loops(loop.when, scene, entity))
				continue;
			const glm::dmat4 &world = scene.get<Scene::WorldTransformComponent>(entity).matrix;
			const auto [playing, fresh] = m_looping.try_emplace({index, entity});
			if (fresh)
			{
				playing->second = audio.Play(
				    Take(loop), sound.bus, glm::dvec3{world[3]}, true, FalloffOf(sound), sound.volume,
				    kFadeSeconds);
				audio.SetWords(playing->second, {sound.caption, sound.speaker});
			}
			Follow(
			    audio, playing->second, world, Scene::CarriedBy(scene, entity), sound.occlusion,
			    sound.room, sound.matters + MattersOf(scene, entity));
			Fix(audio, playing->second, scene, entity, sound.structure);
			audio.SetInHelmet(playing->second, sound.inHelmet);
		}
	}
}
} // namespace Jettison::Audio
