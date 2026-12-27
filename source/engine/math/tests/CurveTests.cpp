#include <jettison/math/Easing.h>
#include <jettison/math/Spline.h>

#include <doctest/doctest.h>

#include <array>
#include <cmath>

using namespace Jettison::Math;

namespace
{
void CheckNear(const glm::dvec3 &actual, const glm::dvec3 &expected)
{
	CHECK(actual.x == doctest::Approx(expected.x));
	CHECK(actual.y == doctest::Approx(expected.y));
	CHECK(actual.z == doctest::Approx(expected.z));
}
} // namespace


TEST_CASE("CatmullRomSpan: passes through every point, unevenly spaced ones included")
{
	const std::array<glm::dvec3, 5> points{
	    glm::dvec3{0.0, 0.0, 0.0}, glm::dvec3{10.0, 0.0, 0.0}, glm::dvec3{10.5, 2.0, 0.0},
	    glm::dvec3{30.0, 5.0, -4.0}, glm::dvec3{31.0, 5.0, -4.0}};
	for (std::size_t span = 0; span + 1 < points.size(); ++span)
	{
		CheckNear(CatmullRomSpan(points, span, 0.0), points[span]);
		CheckNear(CatmullRomSpan(points, span, 1.0), points[span + 1]);
	}
}


TEST_CASE("CatmullRomSpan: is centripetal, so a short span between long ones does not overshoot")
{
	// A uniform spline's second span here backs up to x = 9.25 before it turns; the centripetal one
	// keeps between its ends.
	const std::array<glm::dvec3, 5> points{
	    glm::dvec3{0.0, 0.0, 0.0}, glm::dvec3{10.0, 0.0, 0.0}, glm::dvec3{10.5, 2.0, 0.0},
	    glm::dvec3{30.0, 5.0, -4.0}, glm::dvec3{31.0, 5.0, -4.0}};
	for (double u = 0.0; u <= 1.0; u += 1.0 / 64.0)
	{
		const glm::dvec3 point = CatmullRomSpan(points, 1, u);
		CHECK(point.x >= 10.0 - 1e-9);
		CHECK(point.x <= 10.5 + 1e-9);
	}
}


TEST_CASE("CatmullRomSpan: evenly spaced points on a line give a straight, even path")
{
	const std::array<glm::dvec3, 3> points{
	    glm::dvec3{0.0, 0.0, 0.0}, glm::dvec3{1.0, 0.0, 0.0}, glm::dvec3{2.0, 0.0, 0.0}};
	CheckNear(CatmullRomSpan(points, 0, 0.5), glm::dvec3{0.5, 0.0, 0.0});
	CheckNear(CatmullRomSpan(points, 1, 0.25), glm::dvec3{1.25, 0.0, 0.0});

	const std::array<glm::dvec3, 2> two{glm::dvec3{0.0}, glm::dvec3{4.0, 0.0, 0.0}};
	CheckNear(CatmullRomSpan(two, 0, 0.75), glm::dvec3{3.0, 0.0, 0.0});
}


TEST_CASE("CatmullRomSpan: a repeated point is a pause, not a division by zero")
{
	const std::array<glm::dvec3, 4> repeated{
	    glm::dvec3{0.0}, glm::dvec3{1.0, 0.0, 0.0}, glm::dvec3{1.0, 0.0, 0.0},
	    glm::dvec3{2.0, 0.0, 0.0}};
	for (std::size_t span = 0; span < 3; ++span)
		for (double u = 0.0; u <= 1.0; u += 1.0 / 64.0)
		{
			const glm::dvec3 point = CatmullRomSpan(repeated, span, u);
			CHECK(std::isfinite(point.x));
			CHECK(point.x >= -0.01);
			CHECK(point.x <= 2.01);
		}
}


TEST_CASE("Ease: every curve maps 0 to 0 and 1 to 1, and clamps outside")
{
	for (const Easing easing :
	     {Easing::Linear, Easing::InQuad, Easing::OutQuad, Easing::InOutQuad, Easing::InCubic,
	      Easing::OutCubic, Easing::InOutCubic, Easing::OutBack, Easing::OutElastic, Easing::Step})
	{
		CAPTURE(static_cast<int>(easing));
		CHECK(Ease(easing, 0.0f) == doctest::Approx(0.0f));
		CHECK(Ease(easing, 1.0f) == doctest::Approx(1.0f));
		CHECK(Ease(easing, -1.0f) == doctest::Approx(0.0f));
		CHECK(Ease(easing, 2.0f) == doctest::Approx(1.0f));
	}
}


TEST_CASE("Ease: the shapes, at hand-computed points")
{
	CHECK(Ease(Easing::Linear, 0.3f) == doctest::Approx(0.3f));
	CHECK(Ease(Easing::InQuad, 0.5f) == doctest::Approx(0.25f));
	CHECK(Ease(Easing::OutQuad, 0.5f) == doctest::Approx(0.75f));
	CHECK(Ease(Easing::InOutQuad, 0.25f) == doctest::Approx(0.125f));
	CHECK(Ease(Easing::InOutQuad, 0.75f) == doctest::Approx(0.875f));
	CHECK(Ease(Easing::InCubic, 0.5f) == doctest::Approx(0.125f));
	CHECK(Ease(Easing::OutCubic, 0.5f) == doctest::Approx(0.875f));
	CHECK(Ease(Easing::InOutCubic, 0.5f) == doctest::Approx(0.5f));
	CHECK(Ease(Easing::InOutCubic, 0.25f) == doctest::Approx(0.0625f));

	// OutBack's constant, 1.70158, is the one that makes it overshoot by a tenth. The peak is at
	// t = 1 - 2 c / (3 (c + 1)).
	CHECK(Ease(Easing::OutBack, 1.0f - 2.0f * 1.70158f / (3.0f * 2.70158f)) == doctest::Approx(1.1f));

	// OutElastic's first crest, where the sine is 1: (10 t - 0.75) 2 pi / 3 = pi / 2.
	CHECK(Ease(Easing::OutElastic, 0.15f) == doctest::Approx(1.0f + std::pow(2.0f, -1.5f)));
}
