#pragma once

#include <chrono>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include <jettison/input/MidiOutput.h>
#include <jettison/time/MusicClock.h>

#include "LabKeys.h"
#include "LabWire.h"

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


	// Sends one message, of any length, as it was typed. Throws std::invalid_argument for bytes that
	// are none, and while no port is chosen.
	void SendMessage(std::vector<std::uint8_t> bytes);

	// Has all that goes shown there as well, which outlives it.
	void Watch(LabWire &wire)
	{
		m_pWire = &wire;
	}


	// Once a frame, with what the lab's music goes by, null for none, and whether that is the clock of
	// other gear.
	void Update(const Time::MusicClock *pClock, bool follows, Clock::time_point now = Clock::now());

	// Empty for no port.
	std::string Said() const;

	// What has gone and is held, or null for no port.
	const LabKeys *Keys() const
	{
		return m_output ? &m_keys : nullptr;
	}


  private:
	void Choose(std::string port);
	void Gone(const Input::MidiMessage &message);

	// Before the output, which tells them of what is let go as that ends.
	LabKeys m_keys;
	LabWire *m_pWire{nullptr};
	std::optional<Input::MidiOutput> m_output;
	std::string m_port;
	bool m_none{false};
	bool m_pattern{false};
	bool m_clock{false};
	bool m_follows{false};
	std::string m_trouble;
	std::chrono::milliseconds m_delay{0};
};
} // namespace Jettison::SoundLab
