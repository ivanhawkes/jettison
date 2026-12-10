#include <jettison/math/Wave.h>

#include <cmath>
#include <numbers>

namespace Jettison::Math
{
float EvaluateWave(Wave wave, double cycles)
{
	const double at = cycles - std::floor(cycles);
	switch (wave)
	{
		case Wave::Sine: return static_cast<float>(0.5 - 0.5 * std::cos(2.0 * std::numbers::pi * at));
		case Wave::Triangle: return static_cast<float>(1.0 - std::abs(1.0 - 2.0 * at));
		case Wave::Saw: return static_cast<float>(at);
		case Wave::Square: return at < 0.5 ? 0.0f : 1.0f;
	}
	return 0.0f;
}
} // namespace Jettison::Math
