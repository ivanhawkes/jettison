#include <jettison/time/Clock.h>

#include <doctest/doctest.h>

#include <chrono>
#include <thread>

using namespace Jettison::Time;
using namespace std::chrono_literals;


TEST_CASE("RealClock: a tick is the time since the previous one")
{
	RealClock clock;
	const auto start = RealClock::Clock::now();
	clock.Tick(start);
	CHECK(clock.Tick(start + 10ms).count() == doctest::Approx(0.010));
	CHECK(clock.Tick(start + 30ms).count() == doctest::Approx(0.020));
}


TEST_CASE("RealClock: a long frame is clamped, and an instant before the last is no time at all")
{
	RealClock clock{RealClock::Duration{0.1}};
	const auto start = RealClock::Clock::now();
	clock.Tick(start);

	// A breakpoint held for a minute.
	CHECK(clock.Tick(start + 60s).count() == doctest::Approx(0.1));
	CHECK(clock.Tick(start + 30s).count() == 0.0);
}


TEST_CASE("Another clock is read again where its reader was kept waiting between the two")
{
	int reading = 0;
	const auto start = RealClock::Clock::now();
	const auto [said, at] = ReadWithTime(
	    [&]
	    {
		    if (++reading == 1)
			    std::this_thread::sleep_for(20ms);
		    return reading;
	    });
	CHECK(said > 1);
	CHECK(at >= start + 20ms);
}


TEST_CASE("SimClock: a new clock is at zero")
{
	const SimClock clock{1.0 / 60.0};
	CHECK(clock.Now() == 0.0);
	CHECK(clock.Step() == 0);
}


TEST_CASE("SimClock: each step advances time by the step and counts it")
{
	SimClock clock{1.0 / 60.0};
	for (int i = 0; i < 60; ++i)
		clock.Advance();
	CHECK(clock.Step() == 60);
	CHECK(clock.Now() == doctest::Approx(1.0));
}


TEST_CASE("SimClock: the time is the steps times the step, however they were counted")
{
	constexpr std::uint64_t kYear = 60ULL * 86'400 * 365;
	SimClock stepped{0.1};
	for (int step = 0; step < 8; ++step)
		stepped.Advance();

	// Eight additions of 0.1 are not 0.8.
	CHECK(stepped.Now() == 0.8);
	SimClock passed{0.1};
	passed.Advance(7);
	CHECK(passed.TimeAt(passed.Step() + 1) == stepped.Now());
	SimClock restored{1.0 / 60.0};
	restored.Restore(kYear);
	CHECK(restored.Step() == kYear);
	CHECK(restored.Now() == 86'400.0 * 365);
}
