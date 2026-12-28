#include <jettison/net/Course.h>

#include <algorithm>
#include <cmath>
#include <numbers>
#include <utility>

#include <glm/geometric.hpp>

namespace Jettison::Net
{
namespace
{
// An error is eased out by the time the next word is due, but no faster than a pull is seen as one
// rather than a jump, and no slower than a player would wait to see a thing where it is.
constexpr double kLeastEaseSeconds = 0.1;
constexpr double kMostEaseSeconds = 3.0;

// The spring's rate over the ease's length: 4% of an error is left at its end.
constexpr double kEaseRate = 5.0;


glm::dquat FromRotation(const glm::dvec3 &rotation)
{
	const double angle = glm::length(rotation);
	return angle > 0.0 ? glm::angleAxis(angle, rotation / angle) : glm::dquat{1.0, 0.0, 0.0, 0.0};
}


// The shorter way round.
glm::dvec3 ToRotation(const glm::dquat &turn)
{
	const glm::dquat shorter = turn.w < 0.0 ? -turn : turn;
	return glm::angle(shorter) * glm::axis(shorter);
}


Motion Carried(const Motion &motion, double seconds)
{
	Motion carried = motion;
	carried.position += (motion.velocity + 0.5 * seconds * motion.acceleration) * seconds;
	carried.velocity += motion.acceleration * seconds;
	carried.orientation = glm::normalize(FromRotation(motion.spin * seconds) * motion.orientation);
	return carried;
}


// A critically damped spring's way back to nothing, and its speed: unlike a plain fade it begins at the
// speed the error had, so a thing shown is never seen to jerk.
std::pair<glm::dvec3, glm::dvec3> Eased(
    const glm::dvec3 &offset, const glm::dvec3 &velocity, double seconds, double easeSeconds)
{
	const double rate = kEaseRate / easeSeconds;
	const double left = std::exp(-rate * seconds);
	const glm::dvec3 push = velocity + rate * offset;
	return {(offset + push * seconds) * left, (velocity - rate * seconds * push) * left};
}
} // namespace


Course::Course(const Motion &motion, double at)
    : m_motion{motion}, m_at{at}, m_heardAt{at}, m_easeSeconds{kLeastEaseSeconds}
{
}


void Course::Take(const Motion &motion, double at, double now)
{
	const Motion shown = At(now);
	const Motion carried = Carried(motion, now - at);
	m_offset = shown.position - carried.position;
	m_offsetVelocity = shown.velocity - carried.velocity;
	m_turn = ToRotation(shown.orientation * glm::conjugate(carried.orientation));
	m_turnVelocity = shown.spin - carried.spin;
	m_easeSeconds = std::clamp(at - m_at, kLeastEaseSeconds, kMostEaseSeconds);
	m_motion = motion;
	m_at = at;
	m_heardAt = now;
}


Motion Course::At(double now) const
{
	Motion shown = Carried(m_motion, now - m_at);
	const double heard = now - m_heardAt;
	const auto [offset, offsetVelocity] = Eased(m_offset, m_offsetVelocity, heard, m_easeSeconds);
	const auto [turn, turnVelocity] = Eased(m_turn, m_turnVelocity, heard, m_easeSeconds);
	shown.position += offset;
	shown.velocity += offsetVelocity;
	shown.orientation = glm::normalize(FromRotation(turn) * shown.orientation);
	shown.spin += turnVelocity;
	return shown;
}
} // namespace Jettison::Net
