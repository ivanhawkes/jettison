#pragma once

#include <glm/glm.hpp>

#include <cmath>
#include <cstddef>

#include <jettison/math/Bounds.h>

namespace Jettison::Math
{
// Overlap tests. Touching counts as overlapping.

// False only when the sphere is wholly outside one of the planes. A sphere outside the frustum near
// one of its edges, but inside every plane, is kept: the test is conservative, never wrong the other
// way, and a NaN keeps the sphere.
template <std::size_t N> bool Intersects(const DFrustum<N> &frustum, const DSphere &sphere)
{
	for (const glm::dvec4 &plane : frustum.planes)
		if (glm::dot(glm::dvec3{plane}, sphere.centre) + plane.w < -sphere.radius)
			return false;
	return true;
}


// The separating axis test over the boxes' faces' normals and the crosses of their edges, fifteen
// axes. Its arithmetic is the dock's, whose berths are simulation state: changing the order of
// the sums moves its pinned hashes.
inline bool Intersects(const DObb &a, const DObb &b)
{
	// Shorter than this, a cross of two edges is of two parallel ones, and separates nothing the
	// faces' normals do not.
	constexpr double kParallel = 1.0e-9;
	const glm::dvec3 between = b.centre - a.centre;
	const auto separates = [&](const glm::dvec3 &axis)
	{
		const double length = glm::length(axis);
		if (length < kParallel)
			return false;
		const glm::dvec3 unit = axis / length;
		double reach = 0.0;
		for (glm::length_t index = 0; index < 3; ++index)
			reach += a.halfExtents[index] * std::abs(glm::dot(a.axes[index], unit)) +
			         b.halfExtents[index] * std::abs(glm::dot(b.axes[index], unit));
		return std::abs(glm::dot(between, unit)) > reach;
	};
	for (glm::length_t index = 0; index < 3; ++index)
		if (separates(a.axes[index]) || separates(b.axes[index]))
			return false;
	for (glm::length_t first = 0; first < 3; ++first)
		for (glm::length_t second = 0; second < 3; ++second)
			if (separates(glm::cross(a.axes[first], b.axes[second])))
				return false;
	return true;
}
} // namespace Jettison::Math
