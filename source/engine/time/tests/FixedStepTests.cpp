#include <jettison/time/FixedStep.h>

#include <doctest/doctest.h>

#include <cmath>
#include <limits>
#include <optional>

using namespace Jettison::Time;

namespace
{
constexpr double kStep = 1.0 / 60.0;
} // namespace


TEST_CASE("FixedStep: a frame one step long runs exactly one step, every frame")
{
	FixedStepAccumulator accumulator{kStep};
	for (int frame = 0; frame < 600; ++frame)
	{
		CHECK(accumulator.Accumulate(kStep) == 1);
		CHECK(accumulator.Alpha() == 0.0);
	}
	CHECK(accumulator.DroppedTime() == 0.0);
}


TEST_CASE("FixedStep: frames shorter than a step carry their remainder for interpolation")
{
	FixedStepAccumulator accumulator{kStep};
	CHECK(accumulator.Accumulate(kStep / 2.0) == 0);
	CHECK(accumulator.Alpha() == doctest::Approx(0.5));
	CHECK(accumulator.Accumulate(kStep / 2.0) == 1);
	CHECK(accumulator.Alpha() == doctest::Approx(0.0));
	CHECK(accumulator.Accumulate(0.0) == 0);
}


TEST_CASE(
    "FixedStep: a slow frame is capped, the whole steps over the cap are dropped, and the "
    "fraction is kept")
{
	for (const int cap : {kMaxStepsPerFrame, 3})
	{
		CAPTURE(cap);
		FixedStepAccumulator accumulator{kStep, cap};
		CHECK(accumulator.Accumulate((cap + 2.25) * kStep) == cap);
		CHECK(accumulator.DroppedTime() == doctest::Approx(2.0 * kStep));
		CHECK(accumulator.Alpha() == doctest::Approx(0.25));

		// The next frame starts from the kept fraction, not from the dropped steps.
		CHECK(accumulator.Accumulate(0.75 * kStep) == 1);
	}
}


TEST_CASE("FixedStep: a delta too large for an int is still capped")
{
	FixedStepAccumulator accumulator{kStep, 8};
	CHECK(accumulator.Accumulate(1.0e12) == 8);
	CHECK(accumulator.Alpha() >= 0.0);
	CHECK(accumulator.Alpha() < 1.0);
}


TEST_CASE("FixedStep: a fixed step is a finite number of seconds above zero")
{
	CHECK(IsFixedStep(kStep));
	CHECK_FALSE(IsFixedStep(0.0));
	CHECK_FALSE(IsFixedStep(-kStep));
	CHECK_FALSE(IsFixedStep(std::nan("")));
	CHECK_FALSE(IsFixedStep(std::numeric_limits<double>::infinity()));
}


TEST_CASE("FixedStep: StepsFor rounds a span up, to the nearest step, or only when it is whole")
{
	// 23/60 s at 60 Hz is 23.000000000000004 steps in floating point, which is 23 every way.
	constexpr double kSpan = 23.0 / 60.0;
	REQUIRE(kSpan / kStep > 23.0);
	CHECK(StepsFor(kSpan, kStep, StepRounding::Up) == 23);
	CHECK(StepsFor(kSpan, kStep, StepRounding::Nearest) == 23);
	CHECK(StepsFor(kSpan, kStep, StepRounding::Exact) == 23);

	// Either side of what Up lets go, a millionth of a step, and of what Exact does, a part in a
	// billion.
	CHECK(StepsFor(10.0 + 0.5e-6, 1.0, StepRounding::Up) == 10);
	CHECK(StepsFor(10.0 + 1.5e-6, 1.0, StepRounding::Up) == 11);
	CHECK(StepsFor(10.0 + 5.0e-9, 1.0, StepRounding::Exact) == 10);
	CHECK(StepsFor(10.0 + 15.0e-9, 1.0, StepRounding::Exact) == std::nullopt);

	// A part of a step.
	CHECK(StepsFor(kStep * 2.5, kStep, StepRounding::Up) == 3);
	CHECK(StepsFor(kStep * 2.4, kStep, StepRounding::Nearest) == 2);
	CHECK(StepsFor(kStep * 2.5, kStep, StepRounding::Exact) == std::nullopt);

	// The least, none for a negative span, and nothing past kMostSteps or for a NaN.
	CHECK(StepsFor(0.0, kStep, StepRounding::Up) == 0);
	CHECK(StepsFor(0.0, kStep, StepRounding::Up, 1) == 1);
	CHECK(StepsFor(-1.0, kStep, StepRounding::Up) == 0);
	CHECK(StepsFor(-1.0, kStep, StepRounding::Exact) == std::nullopt);
	CHECK(StepsFor(1.0e300, kStep, StepRounding::Up) == std::nullopt);
	CHECK(StepsFor(std::nan(""), kStep, StepRounding::Nearest) == std::nullopt);
	CHECK(StepsFor(static_cast<double>(kMostSteps), 1.0, StepRounding::Exact) == kMostSteps);
}
