#pragma once

#include <glm/glm.hpp>

#include <array>
#include <cstddef>

namespace Jettison::Math
{
// Bounding volumes, in the frame of whoever holds them, in double: positions are metres from a
// frame's origin, and a float is already a quarter of a metre coarse at four thousand kilometres.
// Plain data; the tests are in Intersect.h.
struct DAabb
{
	glm::dvec3 min{0.0};
	glm::dvec3 max{0.0};
};

struct DSphere
{
	glm::dvec3 centre{0.0};
	double radius{0.0};
};

// The direction need not be unit length: a distance along the ray is measured in multiples of it.
struct DRay
{
	glm::dvec3 origin{0.0};
	glm::dvec3 direction{0.0, 0.0, -1.0};
};

// Centre, half extents along the box's own axes, and the rotation taking those axes to the frame:
// its columns are the box's axes.
struct DObb
{
	glm::dvec3 centre{0.0};
	glm::dvec3 halfExtents{0.0};
	glm::dmat3 axes{1.0};
};

// Planes facing inwards, each a unit normal (xyz) and a distance (w): a point p is inside one when
// dot(normal, p) + w >= 0. How many and which is the maker's: render's view has no far plane.
template <std::size_t N> struct DFrustum
{
	std::array<glm::dvec4, N> planes{};
};


// The box's eight corners, corner i at +X along its axes for bit 0 of i, +Y for bit 1 and +Z for
// bit 2, so corners that differ in one bit share an edge.
inline std::array<glm::dvec3, 8> Corners(const DObb &box)
{
	std::array<glm::dvec3, 8> corners;
	for (std::size_t corner = 0; corner < corners.size(); ++corner)
	{
		const glm::dvec3 sign{
		    (corner & 1u) ? 1.0 : -1.0, (corner & 2u) ? 1.0 : -1.0, (corner & 4u) ? 1.0 : -1.0};
		corners[corner] = box.centre + (box.axes * (sign * box.halfExtents));
	}
	return corners;
}
} // namespace Jettison::Math
