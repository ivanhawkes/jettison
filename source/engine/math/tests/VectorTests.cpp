#include <doctest/doctest.h>

#include <glm/gtc/quaternion.hpp>

#include <limits>

#include <jettison/math/Vector.h>

using namespace Jettison::Math;

namespace
{
constexpr double kInfinity = std::numeric_limits<double>::infinity();
constexpr double kNaN = std::numeric_limits<double>::quiet_NaN();
} // namespace


TEST_CASE("Vector: IsFinite tests each component, so a sum that overflows is still finite")
{
	CHECK(IsFinite(glm::dvec3{1.0, -2.0, 3.0}));
	CHECK(IsFinite(glm::dvec3{1e308, 1e308, 1e308}));
	CHECK(IsFinite(glm::vec3{3e38f, 3e38f, 3e38f}));
	CHECK_FALSE(IsFinite(glm::dvec3{0.0, kNaN, 0.0}));
	CHECK_FALSE(IsFinite(glm::dvec2{kInfinity, 0.0}));
	CHECK_FALSE(IsFinite(glm::vec4{0.0f, 0.0f, 0.0f, std::numeric_limits<float>::infinity()}));
	CHECK(IsFinite(glm::dquat{1.0, 0.0, 0.0, 0.0}));
	CHECK_FALSE(IsFinite(glm::dquat{kNaN, 0.0, 0.0, 0.0}));
}


TEST_CASE("Vector: FiniteNonNegative, FinitePositive and FiniteWithin refuse NaN and infinity")
{
	CHECK(FiniteNonNegative(0.0));
	CHECK_FALSE(FiniteNonNegative(-0.5));
	CHECK_FALSE(FiniteNonNegative(kInfinity));
	CHECK_FALSE(FiniteNonNegative(kNaN));
	CHECK(FinitePositive(1e-300));
	CHECK_FALSE(FinitePositive(0.0));
	CHECK_FALSE(FinitePositive(kNaN));
	CHECK(FiniteWithin(1.0, 0.0, 1.0));
	CHECK_FALSE(FiniteWithin(1.5, 0.0, 1.0));
	CHECK_FALSE(FiniteWithin(kNaN, 0.0, 1.0));
}


TEST_CASE("Vector: AnyPerpendicular is a unit vector square to the axis, along Y too")
{
	for (const glm::dvec3 &axis :
	     {glm::dvec3{0.0, 1.0, 0.0}, glm::dvec3{1.0, 0.0, 0.0},
	      glm::normalize(glm::dvec3{0.3, -0.95, 0.1})})
	{
		const glm::dvec3 square = AnyPerpendicular(axis);
		CHECK(glm::length(square) == doctest::Approx(1.0));
		CHECK(glm::dot(square, axis) == doctest::Approx(0.0));
	}
	const glm::vec3 square = AnyPerpendicular(glm::vec3{0.0f, 0.0f, 1.0f});
	CHECK(square.x == doctest::Approx(-1.0f));
}


TEST_CASE("Vector: ClampLength shortens only what is longer")
{
	CHECK(ClampLength(glm::dvec3{3.0, 4.0, 0.0}, 10.0) == glm::dvec3{3.0, 4.0, 0.0});
	CHECK(ClampLength(glm::dvec3{3.0, 4.0, 0.0}, 2.5) == glm::dvec3{1.5, 2.0, 0.0});
	CHECK(ClampLength(glm::dvec3{0.0}, 0.0) == glm::dvec3{0.0});
}
