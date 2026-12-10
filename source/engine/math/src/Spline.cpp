#include <jettison/math/Spline.h>

#include <algorithm>
#include <cmath>

#include <jettison/core/Assert.h>

namespace Jettison::Math
{
namespace
{
// The least knot interval: the square root of 1e-8 m, so only points closer than that are held
// apart by it.
constexpr double kLeastKnot = 1e-4;


double KnotInterval(const glm::dvec3 &from, const glm::dvec3 &to)
{
	return std::max(std::sqrt(glm::length(to - from)), kLeastKnot);
}
} // namespace


glm::dvec3 CatmullRomSpan(std::span<const glm::dvec3> points, std::size_t span, double u)
{
	JETTISON_ASSERT(span + 1 < points.size());
	const glm::dvec3 &p1 = points[span];
	const glm::dvec3 &p2 = points[span + 1];
	const glm::dvec3 p0 = span > 0 ? points[span - 1] : 2.0 * p1 - p2;
	const glm::dvec3 p3 = span + 2 < points.size() ? points[span + 2] : 2.0 * p2 - p1;
	const double t0 = 0.0;
	const double t1 = t0 + KnotInterval(p0, p1);
	const double t2 = t1 + KnotInterval(p1, p2);
	const double t3 = t2 + KnotInterval(p2, p3);
	const double t = t1 + (t2 - t1) * u;
	const auto lerp = [t](const glm::dvec3 &a, const glm::dvec3 &b, double ta, double tb)
	{ return a * ((tb - t) / (tb - ta)) + b * ((t - ta) / (tb - ta)); };
	const glm::dvec3 a1 = lerp(p0, p1, t0, t1);
	const glm::dvec3 a2 = lerp(p1, p2, t1, t2);
	const glm::dvec3 a3 = lerp(p2, p3, t2, t3);
	return lerp(lerp(a1, a2, t0, t2), lerp(a2, a3, t1, t3), t1, t2);
}
} // namespace Jettison::Math
