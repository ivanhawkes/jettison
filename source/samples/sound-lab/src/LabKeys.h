#pragma once

#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include <jettison/input/Midi.h>

namespace Jettison::SoundLab
{
// A key of the piano that is shown: how far along it begins, in white keys, and its colour as the
// documents take one: its channel's while it is held, brighter for one struck harder.
struct KeyRow
{
	float left{0.0f};
	bool black{false};
	std::string colour{};

	bool operator==(const KeyRow &) const = default;
};

struct LampRow
{
	std::string name{};
	std::string colour{};

	bool operator==(const LampRow &) const = default;
};

// All that is held and turned by MIDI, one way: the white keys and then the black, a lamp for each
// channel and each pedal, bend and modulation from 0 to 1, and in words the last of what has no lamp.
struct PlayedRow
{
	std::string title{};
	bool sent{false};
	std::string last{};
	std::vector<LampRow> channels;
	std::vector<LampRow> pedals;
	float bend{0.5f};
	float modulation{0.0f};
	std::vector<KeyRow> keys;

	bool operator==(const PlayedRow &) const = default;
};

// Follows what goes by, for that to be seen at a glance.
class LabKeys
{
  public:
	using Clock = std::chrono::steady_clock;

	void Hear(const Input::MidiMessage &message, Clock::time_point now);

	PlayedRow Shown(std::string title, bool sent, Clock::time_point now) const;

  private:
	static constexpr std::size_t kChannels = 16;
	static constexpr std::size_t kKeys = 128;

	// How hard each key is held by each channel, 0 for not.
	std::array<std::array<std::uint8_t, kChannels>, kKeys> m_held{};
	std::array<std::uint8_t, 3> m_pedals{};
	std::array<Clock::time_point, kChannels> m_heard{};
	float m_bend{0.5f};
	float m_modulation{0.0f};
	std::string m_last;
};
} // namespace Jettison::SoundLab
