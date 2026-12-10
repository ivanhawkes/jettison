#pragma once

#include <glm/glm.hpp>

#include <array>
#include <cstddef>

namespace Jettison::Math
{
// Bounding volumes, in the frame of whoever holds them, in double: positions are metres from a
// frame's origin, and a float is already a quarter of a metre coarse at four thousand kilometres.
// Plain data; the tests are in Intersect.h.
template <typename T> struct BasicAabb
{
	glm::vec<3, T> min{T(0)};
	glm::vec<3, T> max{T(0)};
};

template <typename T> struct BasicSphere
{
	glm::vec<3, T> centre{T(0)};
	T radius{T(0)};
};

// The direction need not be unit length: a distance along the ray is measured in multiples of it.
template <typename T> struct BasicRay
{
	glm::vec<3, T> origin{T(0)};
	glm::vec<3, T> direction{T(0), T(0), T(-1)};
};

// Centre, half extents along the box's own axes, and the rotation taking those axes to the frame:
// its columns are the box's axes.
template <typename T> struct BasicObb
{
	glm::vec<3, T> centre{T(0)};
	glm::vec<3, T> halfExtents{T(0)};
	glm::mat<3, 3, T> axes{T(1)};
};

// Planes facing inwards, each a unit normal (xyz) and a distance (w): a point p is inside one when
// dot(normal, p) + w >= 0. How many and which is the maker's: render's view has no far plane.
template <typename T, std::size_t N> struct BasicFrustum
{
	std::array<glm::vec<4, T>, N> planes{};
};

using DAabb = BasicAabb<double>;
using DSphere = BasicSphere<double>;
using DRay = BasicRay<double>;
using DObb = BasicObb<double>;


// The box's eight corners, corner i at +X along its axes for bit 0 of i, +Y for bit 1 and +Z for
// bit 2, so corners that differ in one bit share an edge.
template <typename T> std::array<glm::vec<3, T>, 8> Corners(const BasicObb<T> &box)
{
	std::array<glm::vec<3, T>, 8> corners;
	for (std::size_t corner = 0; corner < corners.size(); ++corner)
	{
		const glm::vec<3, T> sign{
		    (corner & 1u) ? T(1) : T(-1), (corner & 2u) ? T(1) : T(-1), (corner & 4u) ? T(1) : T(-1)};
		corners[corner] = box.centre + (box.axes * (sign * box.halfExtents));
	}
	return corners;
}
} // namespace Jettison::Math
