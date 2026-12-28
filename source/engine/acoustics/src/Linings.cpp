#include <jettison/acoustics/Linings.h>

#include <algorithm>
#include <cmath>
#include <numbers>

#include <jettison/acoustics/Air.h>

namespace Jettison::Acoustics
{
namespace
{
constexpr double kLowHertz = 125.0;
constexpr double kMiddleHertz = 1000.0;
constexpr double kHighHertz = 5000.0;

// A room that took all of a sound at its first wall would have no decay to speak of.
constexpr double kMostTaken = 0.99;

// Of the energy: 60 decibels as a natural logarithm, and a decibel.
constexpr double kDecay = 6.0 * std::numbers::ln10;
constexpr double kDecibel = std::numbers::ln10 / 10.0;
} // namespace


RoomSound SoundOf(double volume, std::span<const Lining> linings)
{
	double area = 0.0;
	for (const Lining &lining : linings)
		area += lining.area;

	// A sound meets a wall every so many metres on the whole, whatever the room's shape.
	const double across = 4.0 * volume / area;
	const AirState air;
	const auto seconds = [&](float Absorption::*pBand, double hertz)
	{
		double taken = 0.0;
		for (const Lining &lining : linings)
			taken += lining.area / area * double{lining.absorbs.*pBand};
		const double lossAMetre =
		    -std::log1p(-std::min(taken, kMostTaken)) / across + AirLoss(air, hertz) * kDecibel;
		return kDecay / (SpeedOfSound(air) * lossAMetre);
	};
	const double middle = seconds(&Absorption::middle, kMiddleHertz);
	return {
	    .seconds = static_cast<float>(middle),
	    .bright = static_cast<float>(seconds(&Absorption::high, kHighHertz) / middle),
	    .low = static_cast<float>(seconds(&Absorption::low, kLowHertz) / middle),
	    .across = static_cast<float>(across)};
}
} // namespace Jettison::Acoustics
