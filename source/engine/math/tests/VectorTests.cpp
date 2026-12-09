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
