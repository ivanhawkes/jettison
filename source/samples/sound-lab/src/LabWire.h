#pragma once

#include <chrono>
#include <cstdint>
#include <deque>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include <jettison/input/Midi.h>

namespace Jettison::SoundLab
{
// A MIDI message as its bytes, the last first: when, after the first of all, which way, by which port,
// how many bytes, and those in hexadecimal.
struct WireRow
{
	std::string time{};
	bool sent{false};
	std::string port{};
	std::string size{};
	std::string bytes{};

	bool operator==(const WireRow &) const = default;
};

// What goes over the instruments' cables, byte by byte, for whoever works out what one says. It passes
// over a clock's ticks and active sensing, which would be all there was to see.
class LabWire
{
  public:
	void Show(bool on);

	bool Shows() const
	{
		return m_on;
	}


	void Hear(const Input::MidiMessage &message, std::string_view port, bool sent);

	std::vector<WireRow> Rows() const
	{
		return {m_rows.begin(), m_rows.end()};
	}


  private:
	bool m_on{false};
	std::optional<std::chrono::steady_clock::time_point> m_first;
	std::deque<WireRow> m_rows;
};

// The bytes of "F0 41 F7", or of "F041F7", in so many words. Throws std::invalid_argument for any
// other.
std::vector<std::uint8_t> BytesIn(std::span<const std::string> words);
} // namespace Jettison::SoundLab
