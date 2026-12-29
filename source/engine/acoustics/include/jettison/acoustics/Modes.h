#pragma once

#include <array>
#include <cstddef>
#include <span>

namespace Jettison::Acoustics
{
// A pitch that something rings at of itself.
struct Mode
{
	float hertz{100.0f};

	// How long it takes to fall by 60 dB.
	float seconds{0.3f};

	// How loud a held note of that pitch is made, in decibels over the note itself.
	float decibels{0.0f};

	bool operator==(const Mode &) const = default;
};

// The most pitches one thing has.
inline constexpr std::size_t kMostModes = 8;

// What something with a few pitches of its own makes of a sound: a frame of steel that a motor is
// bolted to, or a space so small that its echoes run together into pitches, as a room's do not.
class Modes
{
  public:
	// Set up, silent. The sound itself goes through under so many hertz, falling by 12 dB an octave
	// over that, and by 0 not at all; the modes ring beside that, kMostModes at most.
	void Tune(float below, std::span<const Mode> modes);

	// Over as many samples as both spans hold, of one channel. It allocates and locks nothing. Returns
	// whether anything is left in it to be heard: what is not, is gone, and out is then silent.
	bool Process(std::span<const float> in, std::span<float> out);

  private:
	std::size_t m_count{0};
	double m_pass{0.0};
	std::array<double, 2> m_passed{};

	// By mode: y = in (x - x two before) - turn (y before) - keep (y two before).
	std::array<double, kMostModes> m_in{};
	std::array<double, kMostModes> m_turn{};
	std::array<double, kMostModes> m_keep{};
	std::array<double, kMostModes> m_level{};
	std::array<double, kMostModes> m_before{};
	std::array<double, kMostModes> m_twoBefore{};
	std::array<double, 2> m_heard{};
};
} // namespace Jettison::Acoustics
