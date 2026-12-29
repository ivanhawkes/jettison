#pragma once

#include <entt/entt.hpp>

#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include <jettison/audio/AudioSystem.h>

namespace Jettison::Sim
{
class DefinitionRegistry;
}

namespace Jettison::Audio
{
// One loop of a driven sound: its volume and its pitch at a drive of 0 and at a drive of 1, and between
// them in proportion. One silent at rest and one silent at full cross from the first to the second.
struct DrivenLayer
{
	std::string sound;
	float restVolume{0.0f};
	float fullVolume{1.0f};

	// Its volume at a drive on the way, midDrive, which it goes to and from in proportion; none for no
	// turn: what is loudest while a thing labours, and settles once it runs.
	std::optional<float> midVolume;
	float midDrive{0.5f};
	float restPitch{1.0f};
	float fullPitch{1.0f};
};

// A looping sound that follows a drive, a value from 0 to 1 a game sets each frame: an engine's, a
// thruster's, a door motor's. A definition (Sim::DefinitionRegistry) under "defs/driven-sounds", so a
// mod changes one as it does any.
//
//   version: 1
//   minDistance: 5
//   maxDistance: 400
//   easeSeconds: 0.3
//   layers:
//     - {sound: audio/effects/idle.wav, restVolume: 0.4, fullVolume: 0.1}
//     - {sound: audio/effects/drive.wav, fullVolume: 0.8, restPitch: 0.6, fullPitch: 1.4}
struct DrivenSound
{
	std::vector<DrivenLayer> layers;
	Bus bus{Bus::Effects};
	float minDistance{Falloff{}.minDistance};
	float maxDistance{Falloff{}.maxDistance};

	// How long what is heard takes to follow the drive from 0 to 1, or back: an engine's own slowness,
	// which keeps the pitch of a drive that steps, as a key's does, from stepping too.
	float easeSeconds{0.25f};

	// AudioSystem::SetDoppler's factor, SetOcclusion's strength and SetRoomShare's share.
	float doppler{1.0f};
	float occlusion{1.0f};
	float room{1.0f};

	// SetFixed's share, of the structure its entity is of, and SetInHelmet.
	float structure{0.0f};
	bool inHelmet{false};

	// How much it matters to play, in decibels (AudioSystem::SetMatters), under what its entity's
	// MattersComponent adds.
	float matters{0.0f};
};

inline constexpr std::string_view kDrivenSoundDirectory = "defs/driven-sounds";
inline constexpr std::uint32_t kDrivenSoundVersion = 1;

// A driven sound on a presentation entity, heard from where the entity is. A plain component a game
// sets: the drive each frame, and the volume and the muffle, for a sound it wants unheard or dulled.
struct DrivenSoundComponent
{
	// A definition's name.
	std::string sound;
	float drive{0.0f};
	float volume{1.0f};
	float muffle{0.0f};
};

// Plays the presentation world's DrivenSoundComponents, each from its entity's world transform and as
// fast as what carries it (Scene::CarriedBy). Its loops start as the component comes, fading in at the
// drive it comes with, and fade out as it goes. A layer at no volume is stopped until it has one, and
// plays on from there at once (AudioSystem::SetVolume). Presentation is rebuilt from the simulation at
// will, so nothing here is saved.
class DrivenSounds
{
  public:
	// Every DrivenSound loaded in the registry. Throws std::runtime_error naming the definition for one
	// of no layers, a layer naming no sound, and a volume, a pitch or an ease no sound can have.
	explicit DrivenSounds(const Sim::DefinitionRegistry &definitions);

	// Once a frame, after the world transforms and before AudioSystem::Update. A component naming no
	// definition is logged once and is silent.
	void Update(const entt::registry &registry, AudioSystem &audio, double deltaSeconds);

	// Stops every sound, as a scene is torn down.
	void Clear(AudioSystem &audio);

  private:
	struct Playing
	{
		std::string sound;
		const DrivenSound *pDefinition{nullptr};

		// The drive heard, on its way to the component's.
		float drive{0.0f};

		// By layer.
		std::vector<SourceHandle> sources;
	};

	std::map<std::string, DrivenSound, std::less<>> m_sounds;

	// Ordered, so the sounds start in the same order every run.
	std::map<entt::entity, Playing> m_playing;
};
} // namespace Jettison::Audio
