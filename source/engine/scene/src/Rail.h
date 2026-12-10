#pragma once

#include <glm/vec3.hpp>

#include <jettison/scene/Sequence.h>

namespace Jettison::Scene
{
// The point a share of the way along a shot's rail by its length, from 0 to 1: a centripetal
// Catmull-Rom spline through its points, which neither overshoots nor loops where they bunch, flown
// at an even speed. In the shot's frame.
glm::dvec3 RailPoint(const SequenceShot &shot, double share);
} // namespace Jettison::Scene
