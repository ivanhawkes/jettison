#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include <jettison/audio/EventSounds.h>
#include <jettison/input/Actions.h>

namespace Jettison::Cues
{
struct Cue;
}
namespace Jettison::Sim
{
class DefinitionRegistry;
}

namespace Jettison::App
{
// Where shake definitions are, and the version of their files: the current one alone until player
// testing (docs/decisions.md, "Formats change in place until player testing").
inline constexpr std::string_view kShakeDirectory = "defs/shakes";
inline constexpr std::uint32_t kShakeVersion = 1;

// How hard a gamepad's two motors turn, each from 0 to 1: the heavy one, which is felt as a thump, and
// the light one, felt as a buzz.
struct MotorLevels
{
	float low{0.0f};
	float high{0.0f};

	bool operator==(const MotorLevels &) const = default;
};

// By the gamepad's number (Input::Pad).
using PadLevels = std::array<MotorLevels, Input::kPadCount>;

// What a cue feels like in the hands (docs/ui.md, "Rumble"). A definition, loaded by the registry.
// Registered with Reflect as "App.Shake", every field Saved, by RegisterShakeTypes.
struct Shake
{
	// The cue it answers, and every cue beneath it.
	std::string cue;
	float low{0.0f};
	float high{0.0f};

	// How long it holds, and then how long it takes to fade away.
	float seconds{0.0f};
	float fadeSeconds{0.0f};

	// How its strength follows one of the cue's values, as a sound's volume does.
	std::optional<Audio::Swell> swell;
};

// Idempotent.
void RegisterShakeTypes();

// What is wrong with the definitions loaded, each named with its directory: a shake that names no cue,
// turns neither motor, lasts no time, or swells by what it cannot.
std::vector<std::string> ShakeProblems(const Sim::DefinitionRegistry &definitions);

// The number of the gamepad to shake for what happened to the player of a device (Game::Feels), or none
// for one on the keyboard. For a game's only player, who has all the devices, it is the first gamepad
// while that is what they last used.
std::optional<std::uint8_t> PadOf(
    std::optional<Input::PlayerDevice> device, const Input::InputSystem &input);

// Every shake, by the cue it answers, and those under way. Presentation's alone.
class Rumble
{
  public:
	// Throws std::runtime_error saying the first of the ShakeProblems.
	explicit Rumble(const Sim::DefinitionRegistry &definitions);

	// The cues answered, each once: what the shell listens for (Cues::CueQueue::Listen).
	std::vector<std::string> CueNames() const;

	// Begins on the gamepad each shake that names the cue listened for.
	void Answer(std::string_view listened, const Cues::Cue &cue, std::uint8_t pad);

	// Ends every shake.
	void Stop();

	// Once a frame, of so many seconds: what each gamepad's motors are to do, its shakes added up to
	// 1 at the most and then the player's strength of it, from 0 to 1.
	PadLevels Update(double seconds, float strength);

  private:
	struct Shaking
	{
		std::size_t shake{0};
		float share{1.0f};
		std::uint8_t pad{0};
		double age{0.0};
	};

	std::vector<Shake> m_shakes;
	std::vector<Shaking> m_shaking;
};
} // namespace Jettison::App
