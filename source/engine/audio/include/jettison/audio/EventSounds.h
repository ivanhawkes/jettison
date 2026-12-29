#pragma once

#include <entt/entt.hpp>
#include <glm/vec3.hpp>

#include <cstddef>
#include <cstdint>
#include <functional>
#include <limits>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <jettison/audio/AudioSystem.h>
#include <jettison/cues/CueQueue.h>
#include <jettison/cues/Tags.h>
#include <jettison/math/Random.h>

namespace Jettison::Sim
{
class DefinitionRegistry;
}

namespace Jettison::Audio
{
// Where event sound definitions are, and the version of their files: the current one alone until player
// testing (docs/decisions.md, "Formats change in place until player testing").
inline constexpr std::string_view kEventSoundDirectory = "defs/sounds";
inline constexpr std::uint32_t kEventSoundVersion = 1;

// How a sound's volume, or a shake's strength (app/Rumble.h), follows one of its cue's values, a
// number: a share of it, from least at a value of 0 to all of it at full and past it. A cue without the
// value has it in full.
struct Swell
{
	std::string by;
	float least{0.0f};
	float full{1.0f};
};

// The share a swell gives for a cue, all of it for no swell.
float ShareOf(const std::optional<Swell> &swell, const Cues::Cue &cue);

// What is wrong with a swell, as a definition's refusal says it, or nothing.
std::string_view ProblemOf(const std::optional<Swell> &swell);

// What a cue sounds like, or a tag while it is held (docs/audio.md, "Event sounds"). A definition,
// loaded by the registry. Registered with Reflect, every field Saved, by RegisterTypes.
struct EventSound
{
	// The cue it answers, and every cue beneath it: a clip's or a sequence's event by its name
	// (clamp.closed), a simulation's by event. and its type (event.AudioTests.Docked), a tag's by
	// tag.held. or tag.released. and the tag, or any a game sends.
	std::string cue;

	// In place of a cue: played round for as long as its tags hold.
	bool loop{false};

	// The tags that must be held, by the cue's entity or by the world: every one of all, one of any and
	// none of none.
	std::vector<std::string> all;
	std::vector<std::string> any;
	std::vector<std::string> none;

	// The names the cue's values must be (surface: gravel). Of the sounds for one cue, one that asks
	// and is met is in place of those that ask nothing.
	std::map<std::string, std::string> match;

	// The files, one taken each time and never the last again.
	std::vector<std::string> sounds;
	Bus bus{Bus::Effects};

	// The cue's value holding the simulation's entity the sound is placed at. Empty: at the cue's own
	// place, or its entity's, or flat for a cue of neither.
	std::string at;

	float volume{1.0f};
	std::optional<Swell> swell;
	float minDistance{Falloff{}.minDistance};
	float maxDistance{Falloff{}.maxDistance};

	// How muffled while something but the entity's own body stands before it
	// (AudioSystem::SetOcclusion).
	float occlusion{0.0f};

	// How much of it rings in the room (AudioSystem::SetRoomShare).
	float room{1.0f};

	// How much of it goes into the structure the cue's entity is of (AudioSystem::SetFixed), and
	// whether it is the listener's own, as their breath is (SetInHelmet).
	float structure{0.0f};
	bool inHelmet{false};

	// How much it matters to play, in decibels (AudioSystem::SetMatters), under what the
	// MattersComponent of the cue's entity adds.
	float matters{0.0f};

	// Its words for whoever cannot hear it, and who says a line of it (Words), each a key of the string
	// tables. A line's own text goes by its file's name, so one on the voice bus needs no caption.
	std::string caption;
	std::string speaker;
};

// Registers the module's types with Reflect. Idempotent.
void RegisterTypes();

// Where presentation shows an entity of the simulation's, or nothing for one it does not.
using PositionOf = std::function<std::optional<glm::dvec3>(entt::entity)>;

// What a cue is heard in: the mixer, the presentation world its entities and tags are in, and where the
// simulation's entities its values name are shown.
struct Hearing
{
	AudioSystem &audio;
	const entt::registry &scene;
	PositionOf positionOf;
};

// Every event sound, by the cue it answers. Presentation's alone: which file of several is played is
// drawn from a generator of its own, seeded the same every run.
class EventSounds
{
  public:
	// Throws std::runtime_error naming the definition for one that names no cue and does not loop, or
	// both, one of no files, tags or a cue that are no names, a simulation's event Reflect does not
	// know (a parent of one that it does is a cue as any), a field at that is not one of the event's
	// holding an entity, and a loop of no tag to hold, or that asks what only a cue has.
	explicit EventSounds(const Sim::DefinitionRegistry &definitions);

	// The cues answered, each once: what the shell listens for (Cues::CueQueue::Listen).
	std::vector<std::string> CueNames() const;

	// The definitions, loops included.
	std::size_t Sounds() const;

	// Plays what the cue sounds like, by the definitions that name the one listened for, in the order
	// of their names; returns how many started.
	std::size_t Answer(std::string_view listened, const Cues::Cue &cue, const Hearing &hearing);

	// Once a frame, before AudioSystem::Update: each loop played from every entity that holds one of
	// the tags it asks for, with a world transform, while its condition holds, following it; and flat
	// while the world's tags alone hold it. Faded out as it ends.
	void UpdateLoops(const entt::registry &scene, AudioSystem &audio);

  private:
	static constexpr std::size_t kNoFile = std::numeric_limits<std::size_t>::max();

	struct Answering
	{
		EventSound sound;
		Cues::TagCondition when;
		std::size_t last{kNoFile};
	};

	const std::string &Take(Answering &answering);

	std::map<std::string, std::vector<Answering>, std::less<>> m_byCue;
	std::vector<Answering> m_loops;

	// By the loop's index and the entity, null for the world: ordered, so they start in the same order.
	std::map<std::pair<std::size_t, entt::entity>, SourceHandle> m_looping;
	Math::Random m_random;
};
} // namespace Jettison::Audio
