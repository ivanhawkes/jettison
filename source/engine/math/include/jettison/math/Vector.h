#pragma once

#include <glm/geometric.hpp>
#include <glm/gtc/quaternion.hpp>
#include <glm/vector_relational.hpp>

#include <cmath>

namespace Jettison::Math
{
// Whether every component is finite: neither infinite nor NaN. Each is tested on its own, so
// components whose sum would overflow are still finite.
template <glm::length_t L, typename T, glm::qualifier Q> bool IsFinite(const glm::vec<L, T, Q> &value)
{
	for (glm::length_t component = 0; component < L; ++component)
		if (!std::isfinite(value[component]))
			return false;
	return true;
}


template <typename T, glm::qualifier Q> bool IsFinite(const glm::qua<T, Q> &value)
{
	return std::isfinite(value.x) && std::isfinite(value.y) && std::isfinite(value.z) &&
	       std::isfinite(value.w);
}


// Finite and at least 0, finite and above 0, and finite in [low, high]: the checks a loader makes
// of a length, a duration or a share. NaN passes none of them.
inline bool FiniteNonNegative(double value)
{
	return std::isfinite(value) && value >= 0.0;
}


inline bool FinitePositive(double value)
{
	return std::isfinite(value) && value > 0.0;
}


inline bool FiniteWithin(double value, double low, double high)
{
	return std::isfinite(value) && value >= low && value <= high;
}


// A unit vector square to the axis, which is of unit length: the axis crossed with +Y, or with +X
// where the axis lies near Y.
template <typename T> glm::vec<3, T> AnyPerpendicular(const glm::vec<3, T> &axis)
{
	// Past this share of the axis along Y, +Y is too near it to cross with.
	constexpr T kNearY = T(0.9);
	const glm::vec<3, T> helper =
	    std::abs(axis.y) < kNearY ? glm::vec<3, T>{0, 1, 0} : glm::vec<3, T>{1, 0, 0};
	return glm::normalize(glm::cross(axis, helper));
}


// The vector, shortened to the length where it is longer.
template <glm::length_t L, typename T, glm::qualifier Q>
glm::vec<L, T, Q> ClampLength(const glm::vec<L, T, Q> &vector, T length)
{
	const T current = glm::length(vector);
	return current > length && current > T(0) ? vector * (length / current) : vector;
}
} // namespace Jettison::Math
