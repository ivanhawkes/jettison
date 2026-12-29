#pragma once

#include <chrono>
#include <cstdint>
#include <optional>
#include <type_traits>
#include <utility>

namespace Jettison::Time
{
// What another clock says, and when by the steady clock it said so. The two are read one after the
// other, and a thread that is kept waiting between them has them apart by as long: it reads them again
// until they are as good as at once, or has the nearest of some.
template <typename Read> auto ReadWithTime(Read read)
{
	using Clock = std::chrono::steady_clock;
	constexpr int kMostReadings = 8;
	constexpr std::chrono::microseconds kAtOnce{20};
	std::optional<std::pair<std::invoke_result_t<Read &>, Clock::time_point>> nearest;
	Clock::duration least = Clock::duration::max();
	for (int reading = 0; reading < kMostReadings && least > kAtOnce; ++reading)
	{
		const Clock::time_point before = Clock::now();
		auto said = read();
		const Clock::duration took = Clock::now() - before;
		if (took < least)
		{
			least = took;
			nearest.emplace(std::move(said), before + took / 2);
		}
	}
	return *nearest;
}


// Wall-clock time for presentation: frame deltas, UI animation, profiling. Never read by
// simulation code. Monotonic (steady_clock, which is CLOCK_MONOTONIC on Linux), so a change to the
// system time does not become a frame of minus an hour.
class RealClock
{
  public:
	using Clock = std::chrono::steady_clock;
	using Duration = std::chrono::duration<double>;

	// A quarter of a second: long enough that a slow frame is still reported as slow, short enough
	// that a breakpoint held for a minute does not become a minute of animation.
	static constexpr Duration kDefaultMaxTick{0.25};

	explicit RealClock(Duration maxTick = kDefaultMaxTick);

	// Seconds since the previous tick (or since construction), clamped to the maximum tick.
	Duration Tick();

	// The same, at a time the caller has already read: the frame loop reads the clock once per
	// frame and hands the same instant to everything that frame times.
	Duration Tick(Clock::time_point now);

  private:
	Duration m_maxTick;
	Clock::time_point m_previous;
};

// Simulation time, advanced in fixed steps by the accumulator in FixedStep.h. Everything in the
// simulation reads time from here, so a replay runs the same steps as the session that recorded it.
//
// The time is the count of steps times the step, rounded once whatever the world's age: a running sum
// of them drifts, half a second in a year of 1/60 s steps.
class SimClock
{
  public:
	// The step must be positive and finite.
	explicit SimClock(double fixedStep);

	double FixedStep() const
	{
		return m_fixedStep;
	}

	// The simulation seconds at which the step begins, since the start of the game. The step being run
	// ends at TimeAt(Step() + 1), to the bit the next one's Now() reads, which Now() + FixedStep() is
	// not.
	double TimeAt(std::uint64_t step) const
	{
		return static_cast<double>(step) * m_fixedStep;
	}

	double Now() const
	{
		return TimeAt(m_step);
	}

	std::uint64_t Step() const
	{
		return m_step;
	}

	// Where a loaded save left the clock.
	void Restore(std::uint64_t step);

	// Steps forward. Called by the accumulator's owner once per step it hands out.
	void Advance(std::uint64_t steps = 1);

  private:
	double m_fixedStep;
	std::uint64_t m_step{0};
};
} // namespace Jettison::Time
