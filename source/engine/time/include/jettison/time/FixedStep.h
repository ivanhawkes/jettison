#pragma once

#include <cmath>
#include <cstdint>
#include <optional>

namespace Jettison::Time
{
inline constexpr std::int64_t kSecondsPerMinute = 60;
inline constexpr std::int64_t kSecondsPerHour = 60 * kSecondsPerMinute;
inline constexpr std::int64_t kSecondsPerDay = 24 * kSecondsPerHour;

// The most steps StepsFor counts: every count up to it a double holds exactly, so the conversion is
// defined, and it is more than any run has.
inline constexpr std::uint64_t kMostSteps = std::uint64_t{1} << 53;

// How StepsFor makes whole steps of a span in seconds. Up lets a millionth of a step go first, since
// a time authored in seconds is rarely a whole number of steps in floating point: 40 s at 60 Hz is
// 2400.0000000000005 steps. Exact takes a span within a part in a billion of a whole number of
// steps, and no other.
enum class StepRounding : std::uint8_t
{
	Exact,
	Up,
	Nearest,
};

// The whole steps of fixedStep seconds a span of seconds makes, rounded so, and at least least. A
// negative span is none. Nothing for a span of more than kMostSteps, one that is not a number, or,
// for Exact, one that is not whole or is negative.
std::optional<std::uint64_t> StepsFor(
    double seconds, double fixedStep, StepRounding rounding, std::uint64_t least = 0);

// Whether seconds can be a fixed step: finite and above zero.
inline bool IsFixedStep(double seconds)
{
	return std::isfinite(seconds) && seconds > 0.0;
}

// The steps a frame hands out at most, unless the accumulator is given another cap: enough to catch
// up a frame several steps long, few enough that a slow frame cannot make the next slower still.
inline constexpr int kMaxStepsPerFrame = 8;

// Turns real frame time into a number of fixed simulation steps: accumulate the scaled delta,
// hand out whole steps, keep the remainder for interpolation. The steps handed out per frame are
// capped, so a slow frame cannot demand so many steps that the next frame is slower still (the
// spiral of death). Whole steps over the cap are dropped, and counted; the fraction of a step is
// kept, so interpolation stays continuous across a dropped frame.
class FixedStepAccumulator
{
  public:
	// fixedStep is positive, in simulation seconds; maxStepsPerFrame is at least 1.
	explicit FixedStepAccumulator(double fixedStep, int maxStepsPerFrame = kMaxStepsPerFrame);

	// Adds a frame's worth of simulation time (SimClock::ScaledDelta) and returns how many fixed
	// steps to run.
	int Accumulate(double scaledDelta);

	// The fraction of a step not yet simulated, in [0, 1), for interpolating presentation.
	double Alpha() const;

	// Simulation seconds the cap has dropped since construction, for the console and the
	// profiler: a number that grows says the simulation cannot keep up with the requested rate.
	double DroppedTime() const
	{
		return m_droppedTime;
	}

	double FixedStep() const
	{
		return m_fixedStep;
	}

	int MaxStepsPerFrame() const
	{
		return m_maxStepsPerFrame;
	}

  private:
	double m_fixedStep;
	int m_maxStepsPerFrame;
	double m_accumulated{0.0};
	double m_droppedTime{0.0};
};
} // namespace Jettison::Time
