#include <jettison/transit/Path.h>

#include <glm/geometric.hpp>

#include <algorithm>

namespace Jettison::Transit
{
namespace
{
// How near the y axis a direction is for Facing to take x as its up, as the square of its part off
// the axis: well above the 0.00001 under which glm::quatLookAtRH stops normalising its right side.
constexpr double kOffUp = 0.0001;
} // namespace


double Eased(double share)
{
	if (share < 0.5)
		return 4.0 * share * share * share;
	const double rest = 2.0 - (2.0 * share);
	return 1.0 - (rest * rest * rest / 2.0);
}


glm::dquat Facing(const glm::dvec3 &ahead)
{
	const glm::dvec3 up = (ahead.x * ahead.x) + (ahead.z * ahead.z) < kOffUp
	                          ? glm::dvec3{1.0, 0.0, 0.0}
	                          : glm::dvec3{0.0, 1.0, 0.0};
	return glm::quatLookAtRH(ahead, up);
}


double Length(std::span<const glm::dvec3> path)
{
	double length = 0.0;
	for (std::size_t point = 1; point < path.size(); ++point)
		length += glm::length(path[point] - path[point - 1]);
	return length;
}


std::pair<glm::dvec3, glm::dvec3> Along(std::span<const glm::dvec3> path, double share)
{
	double left = Length(path) * share;
	for (std::size_t point = 1; point < path.size(); ++point)
	{
		const glm::dvec3 leg = path[point] - path[point - 1];
		const double legLength = glm::length(leg);
		if (legLength <= 0.0)
			continue;
		if (left <= legLength || point + 1 == path.size())
			return {path[point - 1] + leg * (std::min(left, legLength) / legLength), leg / legLength};
		left -= legLength;
	}
	return {path.back(), glm::dvec3{0.0, 0.0, -1.0}};
}


Split SplitAlong(const glm::dvec3 &velocity, const glm::dvec3 &leg)
{
	const double along = std::max(0.0, glm::dot(velocity, leg));
	return {along, velocity - (along * leg)};
}


glm::dvec3 Drift(const glm::dvec3 &start, const glm::dvec3 &end, double seconds, double at)
{
	if (!(seconds > 0.0))
		return glm::dvec3{0.0};

	// Hermite's velocity bases, t (1 − t)² and −t² (1 − t), in the share of the time.
	const double share = std::clamp(at / seconds, 0.0, 1.0);
	const double rest = 1.0 - share;
	return seconds * share * ((rest * rest * start) - (share * rest * end));
}


Sim::Transform Underway(
    std::span<const glm::dvec3> path, std::uint64_t departureStep, std::uint64_t arrivalStep,
    const std::optional<MotionProfile> &profile, const glm::dvec3 &origin, std::uint64_t ending)
{
	const double share =
	    static_cast<double>(ending - departureStep) / static_cast<double>(arrivalStep - departureStep);
	double along = Eased(share);
	if (profile)
	{
		const double length = Length(path);
		const double seconds = Seconds(*profile, length);
		along = Covered(*profile, length, share * seconds) / length;
	}
	const auto [at, leg] = Along(path, along);
	return {origin + at, Facing(leg)};
}
} // namespace Jettison::Transit
