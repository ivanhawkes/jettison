#pragma once

#include <entt/entt.hpp>

#include <cstddef>
#include <map>
#include <string>

#include <jettison/audio/AudioSystem.h>

namespace Jettison::Audio
{
// A sound on a presentation entity, heard from where the entity is: looping, a platform's machinery or
// a vehicle's engines; or once, on the voice bus, a line of dialogue the entity says, whose lip sync is
// its model's clip named as the sound's file is, less its extension (docs/characters.md, "Lip sync").
// A plain component; SoundSources plays it, and takes one that does not loop away as it ends.
struct SoundComponent
{
	std::string sound;
	Bus bus{Bus::Effects};
	float volume{1.0f};
	Falloff falloff;
	bool loop{true};

	// AudioSystem::SetDoppler, SetOcclusion, SetMuffle and SetRoomShare. A line of dialogue has no
	// Doppler shift: its face follows the seconds mixed, which a shift would part from the line's own.
	float doppler{1.0f};
	float occlusion{1.0f};
	float muffle{0.0f};
	float room{1.0f};

	// How much of it goes into the structure its entity is of (AudioSystem::SetFixed), and whether it
	// is the listener's own voice or breath (SetInHelmet).
	float structure{0.0f};
	bool inHelmet{false};

	// Who says a line, for its subtitle (Words). Empty for the scene's entity itself, by its id: guide
	// is the string tables' speakers.guide.
	std::string speaker{};
};

// What a game says of an entity now: how much what is heard from it, and from all under it, matters to
// play, in decibels over how loud it is (AudioSystem::SetMatters), on top of what each sound's own
// definition says. One who threatens the player, say. A plain component; the nearest one up counts.
struct MattersComponent
{
	float decibels{0.0f};
};

// Plays the presentation world's SoundComponents, each from its entity's world transform
// (Scene::WorldTransformComponent): a source starts when an entity gains the component, follows it
// each frame, its volume, its muffle and its velocity (Scene::CarriedBy) too, and stops when the entity
// loses it or is destroyed. A component whose sound, bus, falloff or loop changed starts again with the
// new one. Presentation is rebuilt from the simulation at will, so nothing here is saved.
class SoundSources
{
  public:
	// Once a frame, after the world transforms and before AudioSystem::Update.
	void Update(entt::registry &registry, AudioSystem &audio);

	// Once a frame, before the scene's update poses the faces: each entity with a sound playing on the
	// voice bus has an Animation::SpeechComponent of its line's name and play position, and no other.
	void UpdateSpeech(entt::registry &registry, const AudioSystem &audio) const;

	// Stops every source, as a scene is torn down.
	void Clear(AudioSystem &audio);

  private:
	struct Playing
	{
		SourceHandle source;
		std::string sound;
		Bus bus{};
		Falloff falloff;
		bool loop{true};
	};

	// Ordered, so the sources start in the same order every run.
	std::map<entt::entity, Playing> m_playing;
};
} // namespace Jettison::Audio
