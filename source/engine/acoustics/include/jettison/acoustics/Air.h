#pragma once

#include <array>
#include <cstddef>
#include <span>

#include <jettison/acoustics/Reverb.h>

namespace Jettison::Acoustics
{
// The air of a place.
struct AirState
{
	float celsius{20.0f};

	// Relative, from 0 to 1.
	float humidity{0.5f};
	float kilopascals{101.325f};

	friend bool operator==(const AirState &, const AirState &) = default;
};

// How many decibels of a pitch a metre of an air takes, by ISO 9613-1.
double AirLoss(const AirState &air, double hertz);

// In metres a second.
double SpeedOfSound(const AirState &air);

// What any distance through an air takes of a sound, as a filter's taps: of the shortest delay there is
// for the loss, so that a filter may be taken up or changed with no echo of the sound beside it.
class AirLosses
{
  public:
	static constexpr std::size_t kTaps = 32;

	// And how many of the taps count: the nearer, the fewer.
	struct Taps
	{
		std::array<float, kTaps> taps{1.0f};
		std::size_t count{1};
	};

	explicit AirLosses(const AirState &air);

	// Within 1 dB of the air's loss from 1 to 8 kHz as far as 300 m, while it is under 40.
	Taps At(float metres) const;

  private:
	// The logarithm of a metre's filter, over time: twice as far is twice as much of it.
	std::array<double, kTaps> m_metre{};
};

// One sound's way through the air, over interleaved stereo. It allocates and locks nothing.
class AirFilter
{
  public:
	// The spans hold as many frames. With no losses, and so near that none is heard, the sound is let
	// through to the bit. The first distance is taken at once, and another eased to over some frames.
	void Process(
	    std::span<const float> in, std::span<float> out, const AirLosses *pLosses, float metres);

	// Whether it lets the sound through as it is, as far as it has gone.
	bool Idle() const
	{
		return m_metres == 0.0f;
	}

  private:
	static constexpr std::size_t kHistory = AirLosses::kTaps * kChannels;

	// The last frames that came in, and the taps in use, for that distance, 0 for none.
	std::array<float, kHistory> m_past{};
	AirLosses::Taps m_taps;
	float m_metres{0.0f};
	const AirLosses *m_pLosses{nullptr};
	bool m_begun{false};
};
} // namespace Jettison::Acoustics
