#include <jettison/time/FixedStep.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>
#include <optional>

#include <jettison/core/Assert.h>

namespace Jettison::Time
{
namespace
{
// std::nextafter is constexpr only from C++23.
constexpr double kLargestBelowOne = 1.0 - std::numeric_limits<double>::epsilon() / 2.0;

// Of a step, what StepRounding::Up lets go before rounding up.
constexpr double kUpTolerance = 1.0e-6;

// Of a whole number of steps, at least one, how far StepRounding::Exact lets a span be from it: the
// steps of a 1/60 s world are not exact in binary; a part in a billion is.
constexpr double kExactTolerance = 1.0e-9;
} // namespace


std::optional<std::uint64_t> StepsFor(
    double seconds, double fixedStep, StepRounding rounding, std::uint64_t least)
{
	const double steps = seconds / fixedStep;
	double whole = 0.0;
	switch (rounding)
	{
		case StepRounding::Up: whole = std::ceil(steps - kUpTolerance); break;
		case StepRounding::Nearest: whole = std::round(steps); break;
		case StepRounding::Exact:
			whole = std::round(steps);
			if (whole < 0.0 || std::abs(steps - whole) > kExactTolerance * std::max(1.0, whole))
				return std::nullopt;
			break;
	}

	// Written so a NaN fails it.
	if (!(whole <= static_cast<double>(kMostSteps)))
		return std::nullopt;
	return std::max(least, static_cast<std::uint64_t>(std::max(whole, 0.0)));
}


FixedStepAccumulator::FixedStepAccumulator(double fixedStep, int maxStepsPerFrame)
    : m_fixedStep{fixedStep}, m_maxStepsPerFrame{maxStepsPerFrame}
{
	JETTISON_VERIFY(std::isfinite(fixedStep) && fixedStep > 0.0);
	JETTISON_VERIFY(maxStepsPerFrame >= 1);
}


int FixedStepAccumulator::Accumulate(double scaledDelta)
{
	JETTISON_ASSERT(scaledDelta >= 0.0);
	m_accumulated += scaledDelta;

	// The quotient can round to the next whole number when the remainder is a hair short of a
	// step, which leaves the remainder a hair below zero; it is clamped rather than carried as
	// debt into the next frame.
	const double whole = std::floor(m_accumulated / m_fixedStep);
	m_accumulated = std::max(0.0, m_accumulated - whole * m_fixedStep);

	// Compared as doubles before the conversion: a debugger pause can make whole too large for an
	// int.
	if (whole <= static_cast<double>(m_maxStepsPerFrame))
		return static_cast<int>(whole);
	m_droppedTime += (whole - static_cast<double>(m_maxStepsPerFrame)) * m_fixedStep;
	return m_maxStepsPerFrame;
}


double FixedStepAccumulator::Alpha() const
{
	// The opposite rounding can leave the remainder a hair at or above one step; it is a step the
	// next frame hands out, and until then the interpolation stays below 1.
	return std::min(m_accumulated / m_fixedStep, kLargestBelowOne);
}
} // namespace Jettison::Time
