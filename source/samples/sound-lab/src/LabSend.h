#pragma once

#include <chrono>
#include <functional>
#include <optional>
#include <string>
#include <string_view>

#include <jettison/audio/AudioSystem.h>
#include <jettison/input/MidiOutput.h>
#include <jettison/time/MusicClock.h>

#include "LabKeys.h"

namespace Jettison::SoundLab
{
// Plays an instrument by MIDI: a short pattern in time with the lab's music, and that music's clock for
// gear to follow. To no port until one is chosen, and nothing to that until it is asked for.
class LabSend
{
  public:
	using Clock = std::chrono::steady_clock;

	// The port after the one that is chosen, or none after the last.
	std::string NextPort();

	// Sends to the port of that name from now on, or to none for an empty one, with the pattern and the
	// clock off, whatever they were. The delay stays, for the player to turn by the same gear.
	void Open(std::string_view port);

	// The same to no port, only to be seen, and to a test.
	void OpenTo(std::function<void(const Input::MidiMessage &)> gone = {});

	const std::string &Port() const
	{
		return m_port;
	}


	void SetPattern(bool on);

	// Not where the port's own clock is followed, and then Said says so.
	void SetClock(bool on);
	void TurnDelay(std::chrono::milliseconds by);

	bool Pattern() const
	{
		return m_pattern;
	}


	bool Clocks() const
	{
		return m_clock;
	}


	// Whether there is something to send that the music is needed for.
	bool Sends() const
	{
		return m_pattern || m_clock;
	}


	// Once a frame, with the lab's music, or the clock of other gear that is followed instead, null for
	// none.
	void Update(
	    const Audio::AudioSystem *pAudio, Audio::SourceHandle music, const Time::MusicClock *pFollowed,
	    Clock::time_point now = Clock::now());

	// Empty for no port.
	std::string Said() const;

	// What has gone and is held, or null for no port.
	const LabKeys *Keys() const
	{
		return m_output ? &m_keys : nullptr;
	}


  private:
	void Choose(std::string port);

	// Before the output, which tells it of what is let go as that ends.
	LabKeys m_keys;
	std::optional<Input::MidiOutput> m_output;
	std::string m_port;
	bool m_none{false};
	bool m_pattern{false};
	bool m_clock{false};
	bool m_follows{false};
	std::string m_trouble;
	std::chrono::milliseconds m_delay{0};

	// The lab's music, and the sound it is of.
	Time::MusicClock m_music;
	Audio::SourceHandle m_source;
};
} // namespace Jettison::SoundLab
