#pragma once

#include <chrono>
#include <cstdint>

namespace Jettison::Time
{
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

	// Unclamped seconds since construction.
	Duration Elapsed() const;

	Duration MaxTick() const
	{
		return m_maxTick;
	}

  private:
	Duration m_maxTick;
	Clock::time_point m_start;
	Clock::time_point m_previous;
};

// Simulation time: paused or running, compressed by a factor, advanced in fixed steps by the
// accumulator in FixedStep.h. Everything in the simulation reads time from here, so a replay runs
// the same steps as the session that recorded it.
//
// Compression scales the real time fed to the accumulator, so it runs more fixed steps per frame,
// not longer ones: the simulation's step stays the step its physics and AI were tuned for. The
// accumulator's per-frame cap bounds how far that goes; past it, simulated time falls behind the
// requested rate and the accumulator counts what it dropped.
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

	bool Paused() const
	{
		return m_paused;
	}

	double Compression() const
	{
		return m_compression;
	}

	void SetPaused(bool paused);

	// Where a loaded save left the clock.
	void Restore(std::uint64_t step);

	// 1 is real time. Must be positive and finite; pausing is SetPaused, not a factor of 0. Refused
	// near platforms and other vehicles by the game, not here.
	void SetCompression(double factor);

	// A frame's real seconds as simulation seconds for the accumulator: 0 while paused, scaled by
	// the compression factor otherwise.
	double ScaledDelta(double realSeconds) const;

	// Steps forward. Called by the accumulator's owner once per step it hands out. Not refused while
	// paused, so a debugger can single-step a paused simulation.
	void Advance(std::uint64_t steps = 1);

  private:
	double m_fixedStep;
	std::uint64_t m_step{0};
	bool m_paused{false};
	double m_compression{1.0};
};
} // namespace Jettison::Time
