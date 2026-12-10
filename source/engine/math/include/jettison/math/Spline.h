#pragma once

#include <glm/glm.hpp>

#include <cstddef>
#include <span>

namespace Jettison::Math
{
// A point of a centripetal Catmull-Rom spline through the points, on the span from point `span` to
// the next, a share u in [0, 1] of the way by the spline's parameter: Barry and Goldman's pyramid,
// the knots spaced by the square root of the distance between points. Centripetal rather than
// uniform: with unevenly spaced points a uniform spline overshoots and can loop back on itself
// between them, and a camera on a rail would follow it. The ends' missing neighbours are the second
// point reflected through the first, so the curve leaves each end heading at its neighbour.
// Coincident points are kept a hair apart, so a repeated point is a pause rather than a division
// by zero. There are at least two points, and span + 1 is one of them.
glm::dvec3 CatmullRomSpan(std::span<const glm::dvec3> points, std::size_t span, double u);
} // namespace Jettison::Math
