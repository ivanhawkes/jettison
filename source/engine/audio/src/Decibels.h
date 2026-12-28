#pragma once

#include <cmath>

namespace Jettison::Audio
{
inline constexpr double kDecibelsADecade = 20.0;


// The linear gain that many decibels are.
inline double Amplitude(double decibels)
{
	return std::pow(10.0, decibels / kDecibelsADecade);
}
} // namespace Jettison::Audio
