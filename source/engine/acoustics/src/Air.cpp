#include <jettison/acoustics/Air.h>

#include <jettison/core/Assert.h>

#include <algorithm>
#include <cmath>
#include <numbers>
#include <utility>

#include "Four.h"

namespace Jettison::Acoustics
{
namespace
{
// ISO 9613-1's reference air, and water's triple point, in kelvin and kilopascals.
constexpr double kZeroCelsius = 273.15;
constexpr double kReferenceKelvin = 293.15;
constexpr double kTripleKelvin = 273.16;
constexpr double kReferenceKilopascals = 101.325;

// Metres a second at 0 degrees.
constexpr double kSpeedAtZero = 331.3;

// How many pitches up to half the rate the air's loss is read at for the filter.
constexpr std::size_t kPitches = 128;

// The farthest the filter goes on changing: past it only what is under 1 kHz is left to lose.
constexpr float kFarthestAir = 1000.0f;

// The air's loss over so few metres is not heard: less than a decibel at 8 kHz.
constexpr float kNearestAir = 8.0f;

// A distance is another once it is this much of itself off: a quarter of a decibel at 8 kHz at 100 m.
constexpr float kAirStep = 0.02f;

// Taps at the end that come to less than this together are left out: a fifth of a decibel of what is
// not taken, half of one where 30 are. They would double what a sound costs.
constexpr double kLeastTaps = 0.02;

// Frames filtered at a time, and so eased over.
constexpr std::size_t kAirBlock = 128;

// Fours summed side by side, so that none waits for the sum before it.
constexpr std::size_t kFours = 4;


// The last frame of history lies just before pIn. Writes whole fours of fours, past the end if need be.
void Convolve(const float *pIn, std::size_t samples, const AirLosses::Taps &taps, float *pOut)
{
	for (std::size_t at = 0; at < samples; at += kFours * kLanes)
	{
		std::array<Four, kFours> sums{};
		for (std::size_t tap = 0; tap < taps.count; ++tap)
			for (std::size_t four = 0; four < kFours; ++four)
				sums[four] += taps.taps[tap] * Load(pIn + at + four * kLanes - tap * kChannels);
		for (std::size_t four = 0; four < kFours; ++four)
			Store(sums[four], pOut + at + four * kLanes);
	}
}
} // namespace


double AirLoss(const AirState &air, double hertz)
{
	const double kelvin = double{air.celsius} + kZeroCelsius;
	const double warmth = kelvin / kReferenceKelvin;
	const double pressure = double{air.kilopascals} / kReferenceKilopascals;

	// The share of the air that is water, in hundredths, and the pitches at which its oxygen and its
	// nitrogen take the most.
	const double saturated = std::pow(10.0, 4.6151 - 6.8346 * std::pow(kTripleKelvin / kelvin, 1.261));
	const double water = 100.0 * double{air.humidity} * saturated / pressure;
	const double oxygen = pressure * (24.0 + 4.04e4 * water * (0.02 + water) / (0.391 + water));
	const double nitrogen = pressure / std::sqrt(warmth) *
	                        (9.0 + 280.0 * water * std::exp(-4.170 * (std::cbrt(1.0 / warmth) - 1.0)));
	const double square = hertz * hertz;
	return 8.686 * square *
	       (1.84e-11 / pressure * std::sqrt(warmth) +
	        std::pow(warmth, -2.5) *
	            (0.01275 * std::exp(-2239.1 / kelvin) / (oxygen + square / oxygen) +
	             0.1068 * std::exp(-3352.0 / kelvin) / (nitrogen + square / nitrogen)));
}


double SpeedOfSound(const AirState &air)
{
	return kSpeedAtZero * std::sqrt(1.0 + double{air.celsius} / kZeroCelsius);
}


AirLosses::AirLosses(const AirState &air)
{
	// The cosine transform of the loss, folded onto the time after 0, which is what makes the delay the
	// shortest (a minimum phase).
	const double neper = 20.0 / std::numbers::ln10;
	for (std::size_t pitch = 0; pitch <= kPitches; ++pitch)
	{
		const double part = static_cast<double>(pitch) / kPitches;
		const double loss = AirLoss(air, part * kRate / 2.0) / neper;
		const double share = (pitch == 0 || pitch == kPitches ? 0.5 : 1.0) / kPitches;
		for (std::size_t tap = 0; tap < kTaps; ++tap)
			m_metre[tap] -= (tap == 0 ? 1.0 : 2.0) * share * loss *
			                std::cos(std::numbers::pi * part * static_cast<double>(tap));
	}
}


AirLosses::Taps AirLosses::At(float metres) const
{
	// The exponential of a series, term by term.
	const double far = double{std::clamp(metres, 0.0f, kFarthestAir)};
	std::array<double, kTaps> taps{std::exp(far * m_metre[0])};
	for (std::size_t tap = 1; tap < kTaps; ++tap)
	{
		for (std::size_t term = 1; term <= tap; ++term)
			taps[tap] += static_cast<double>(term) * m_metre[term] * taps[tap - term];
		taps[tap] *= far / static_cast<double>(tap);
	}
	Taps rounded{.count = kTaps};
	std::ranges::transform(
	    taps, rounded.taps.begin(), [](double tap) { return static_cast<float>(tap); });
	double left = 0.0;
	while (rounded.count > 1 && (left += std::abs(taps[rounded.count - 1])) < kLeastTaps)
		--rounded.count;
	return rounded;
}


void AirFilter::Process(
    std::span<const float> in, std::span<float> out, const AirLosses *pLosses, float metres)
{
	JETTISON_ASSERT(in.size() == out.size());
	const float wanted = pLosses == nullptr || !(metres > kNearestAir) ? 0.0f : metres;
	const bool eases = std::exchange(m_begun, true);
	const bool changes =
	    std::abs(wanted - m_metres) > kAirStep * m_metres || (wanted > 0.0f && pLosses != m_pLosses);
	if (!changes && m_metres == 0.0f)
	{
		std::ranges::copy(in, out.begin());
		const std::size_t kept = std::min(in.size(), kHistory);
		std::shift_left(m_past.begin(), m_past.end(), static_cast<std::ptrdiff_t>(kept));
		std::ranges::copy(in.last(kept), m_past.end() - static_cast<std::ptrdiff_t>(kept));
		return;
	}

	const AirLosses::Taps next = !changes        ? m_taps
	                             : wanted > 0.0f ? pLosses->At(wanted)
	                                             : AirLosses::Taps{};
	constexpr std::size_t kSamples = kAirBlock * kChannels;
	constexpr std::size_t kSpare = kFours * kLanes;
	std::array<float, kHistory + kSamples + kSpare> heard{};
	std::array<float, kSamples + kSpare> before;
	std::array<float, kSamples + kSpare> now;
	for (std::size_t from = 0; from < in.size(); from += kSamples)
	{
		const std::size_t samples = std::min(kSamples, in.size() - from);
		std::ranges::copy(m_past, heard.begin());
		std::ranges::copy(in.subspan(from, samples), heard.begin() + kHistory);
		const float *pNow = heard.data() + kHistory;
		Convolve(pNow, samples, next, now.data());
		if (changes && eases && from == 0)
		{
			Convolve(pNow, samples, m_taps, before.data());
			const float step = static_cast<float>(kChannels) / static_cast<float>(samples);
			for (std::size_t at = 0; at < samples; ++at)
				now[at] = std::lerp(before[at], now[at], step * static_cast<float>(at / kChannels + 1));
		}
		std::copy_n(now.begin(), samples, out.begin() + static_cast<std::ptrdiff_t>(from));
		std::copy_n(heard.begin() + static_cast<std::ptrdiff_t>(samples), kHistory, m_past.begin());
	}
	m_taps = next;
	if (changes)
	{
		m_metres = wanted;
		m_pLosses = pLosses;
	}
}
} // namespace Jettison::Acoustics
