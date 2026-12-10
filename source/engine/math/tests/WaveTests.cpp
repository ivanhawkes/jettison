#include <jettison/math/Wave.h>

#include <doctest/doctest.h>

using namespace Jettison::Math;


TEST_CASE("Wave: each runs from 0 to 1 over a cycle, and whole cycles fall away")
{
	CHECK(EvaluateWave(Wave::Sine, 0.0) == doctest::Approx(0.0));
	CHECK(EvaluateWave(Wave::Sine, 0.5) == doctest::Approx(1.0));
	CHECK(EvaluateWave(Wave::Sine, 0.25) == doctest::Approx(0.5));
	CHECK(EvaluateWave(Wave::Triangle, 0.25) == doctest::Approx(0.5));
	CHECK(EvaluateWave(Wave::Triangle, 0.5) == doctest::Approx(1.0));
	CHECK(EvaluateWave(Wave::Saw, 0.75) == doctest::Approx(0.75));
	CHECK(EvaluateWave(Wave::Square, 0.49) == 0.0f);
	CHECK(EvaluateWave(Wave::Square, 0.51) == 1.0f);

	// Negative cycles too.
	CHECK(EvaluateWave(Wave::Saw, 3.25) == doctest::Approx(0.25));
	CHECK(EvaluateWave(Wave::Saw, -0.75) == doctest::Approx(0.25));
}
