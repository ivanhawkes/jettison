#pragma once

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <jettison/audio/AudioSystem.h>
#include <jettison/input/Midi.h>
#include <jettison/input/MidiFollower.h>

#include "LabKeys.h"

namespace Jettison::SoundLab
{
// A note or a pedal as the display has it, the last come first: when, after the first of all; what;
// after the note struck before, in milliseconds; where in the music; how long after it came it was
// shown, in milliseconds; and from what port.
struct MidiRow
{
	std::string time{};
	std::string what{};
	std::string since{};
	std::string music{};
	std::string shown{};
	std::string from{};

	bool operator==(const MidiRow &) const = default;
};

// A MIDI clock that comes, as it is followed: its tempo, whether that is locked, and the beat; and
// whether the beat has only just been, for a lamp.
struct ClockRow
{
	std::string said{};
	bool onBeat{false};

	bool operator==(const ClockRow &) const = default;
};

enum class Listening : std::uint8_t
{
	Off,
	On,

	// With music to play to, whose place each note then has.
	Along
};

// What is played on the instruments plugged in, for whoever sits at one to see that it comes, and when.
class LabMidi
{
  public:
	// Null where there is no sound, and then there is no music.
	void Listen(Listening listening, Audio::AudioSystem *pAudio);

	Listening IsListening() const
	{
		return m_listening;
	}

	// Once a frame, the port that is sent the lab's clock, or empty for none: what clock comes from it
	// is that one sent back, and is not followed.
	void SetLed(std::string_view port);

	// Has the music play while something is sent in time with it, whether it is listened along to or
	// not.
	void SetSending(bool sending, Audio::AudioSystem *pAudio);

	// The music, while it plays.
	Audio::SourceHandle Music() const
	{
		return m_music;
	}


	// The first clock that comes and runs, null for none.
	const Time::MusicClock *Followed() const;

	// Once a frame.
	void Update(const Audio::AudioSystem *pAudio);

	// Empty for one that is off and has been given nothing.
	std::string Said(const Audio::AudioSystem *pAudio) const;

	std::vector<MidiRow> Rows() const;

	std::vector<ClockRow> Clocks() const;

	// What is held and turned on all the ports together.
	const LabKeys &Keys() const
	{
		return m_keys;
	}


	// For a performance that is fed.
	Input::MidiInput &Port()
	{
		return *m_midi;
	}

  private:
	using Clock = std::chrono::steady_clock;

	void Close();
	void OpenAll();
	void PlayMusic(Audio::AudioSystem *pAudio);
	void Follow(const Input::MidiMessage &message);
	std::string PortName(std::uint32_t port) const;

	Listening m_listening{Listening::Off};
	bool m_sending{false};
	std::string m_led;
	Clock::time_point m_ledUntil;
	std::optional<Input::MidiInput> m_midi{std::in_place};

	// By the number each has.
	std::vector<std::string> m_ports;
	std::map<std::uint32_t, Input::MidiFollower> m_clocks;
	std::optional<Clock::time_point> m_looked;
	Audio::SourceHandle m_music;
	std::optional<Clock::time_point> m_first;
	std::optional<Clock::time_point> m_struck;
	std::deque<MidiRow> m_rows;
	LabKeys m_keys;

	// How many of the ports were there.
	std::ptrdiff_t m_connected{0};
};
} // namespace Jettison::SoundLab
