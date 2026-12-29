#include <jettison/time/MusicClock.h>

#include <doctest/doctest.h>

#include <chrono>
#include <cmath>
#include <limits>
#include <stdexcept>

using namespace Jettison::Time;
using namespace std::chrono_literals;

namespace
{
constexpr MusicClock::Clock::time_point kStart{1000s};
} // namespace


TEST_CASE("Music clock: a place for each time and a time for each place, ahead as well as gone by")
{
	MusicClock clock;
	CHECK_FALSE(clock.PlaceAt(kStart));
	CHECK_FALSE(clock.TimeOf(0.0));
	clock.Set(kStart, 0.0, 120.0);
	CHECK_FALSE(clock.PlaceAt(kStart - 1ms));
	CHECK(clock.PlaceAt(kStart) == 0.0);
	CHECK(*clock.PlaceAt(kStart + 750ms) == doctest::Approx(1.5));
	CHECK(clock.TimeOf(8.0) == kStart + 4s);
	CHECK_FALSE(clock.TimeOf(-1.0));
	CHECK(clock.TempoAt(kStart + 1h) == 120.0);
	CHECK(clock.TempoAt(kStart - 1s) == 0.0);
}


TEST_CASE("Music clock: the tempo changes with no jump, and what was before stays as it was")
{
	MusicClock clock;
	clock.Set(kStart, 0.0, 120.0);
	clock.SetTempo(kStart + 2s, 60.0);
	CHECK(*clock.PlaceAt(kStart + 1s) == doctest::Approx(2.0));
	CHECK(*clock.PlaceAt(kStart + 2s) == doctest::Approx(4.0));
	CHECK(*clock.PlaceAt(kStart + 3s) == doctest::Approx(5.0));
	CHECK(clock.TimeOf(3.0) == kStart + 1500ms);
	CHECK(clock.TimeOf(6.0) == kStart + 4s);

	// Said ahead, and taken back by what is said of an earlier time.
	clock.SetTempo(kStart + 10s, 240.0);
	clock.SetTempo(kStart + 5s, 120.0);
	CHECK(*clock.PlaceAt(kStart + 11s) == doctest::Approx(7.0 + 12.0));
}


TEST_CASE("Music clock: the music stands, goes on, and jumps")
{
	MusicClock clock;
	clock.Set(kStart, 0.0, 60.0);
	clock.SetTempo(kStart + 4s, 0.0);
	CHECK(*clock.PlaceAt(kStart + 9s) == doctest::Approx(4.0));
	CHECK_FALSE(clock.TimeOf(5.0));
	CHECK(clock.ChangeAfter(kStart - 1ms) == kStart);
	CHECK(clock.ChangeAfter(kStart) == kStart + 4s);
	CHECK_FALSE(clock.ChangeAfter(kStart + 4s));
	clock.SetTempo(kStart + 10s, 60.0);
	CHECK(clock.TimeOf(5.0) == kStart + 11s);

	// Back to its beginning: a place it has been at is come to again, and one it never got to is not.
	clock.Set(kStart + 12s, 0.0, 60.0);
	CHECK(clock.TimeOf(3.0) == kStart + 15s);
	clock.Set(kStart + 13s, 20.0, 60.0);
	CHECK(clock.TimeOf(3.0) == kStart + 3s);
	CHECK_FALSE(clock.TimeOf(10.0));
	CHECK(clock.TimeOf(21.0) == kStart + 14s);
}


TEST_CASE("Music clock: a place that is come to just as the tempo changes has its time")
{
	MusicClock clock;
	clock.Set(kStart, 0.0, 120.0);
	for (int change = 1; change < 200; ++change)
		clock.SetTempo(kStart + change * 112ms, 60.0 + change * 37 % 120);
	for (int change = 0; change < 200; ++change)
		for (const auto near : {-1ns, 0ns, 1ns})
		{
			const MusicClock::Clock::time_point at = kStart + 1ns + change * 112ms + near;
			const double place = clock.PlaceAt(at).value();
			for (const double by : {std::nextafter(place, -1.0), place, std::nextafter(place, 1e9)})
			{
				if (by < 0.0)
					continue;
				REQUIRE(clock.TimeOf(by));
				CHECK(std::chrono::abs(*clock.TimeOf(by) - at) <= 2ns);
			}
		}
}


TEST_CASE("Music clock: it keeps so many changes, and refuses what is no tempo")
{
	MusicClock clock;
	CHECK_THROWS_AS(clock.SetTempo(kStart, 120.0), std::logic_error);
	CHECK_THROWS_AS(clock.Set(kStart, 0.0, -1.0), std::invalid_argument);
	CHECK_THROWS_AS(
	    clock.Set(kStart, std::numeric_limits<double>::quiet_NaN(), 1.0), std::invalid_argument);
	clock.Set(kStart, 0.0, 60.0);
	for (std::size_t change = 1; change <= MusicClock::kKept; ++change)
		clock.SetTempo(kStart + change * 1s, 60.0);
	CHECK_FALSE(clock.PlaceAt(kStart));
	CHECK(*clock.PlaceAt(kStart + 300s) == doctest::Approx(300.0));
}
