#pragma once

#include <glm/gtc/quaternion.hpp>
#include <glm/vec3.hpp>

namespace Jettison::Net
{
// Where a thing is and how it goes on from there, in whatever axes the game sends it in.
struct Motion
{
	glm::dvec3 position{0.0};
	glm::dvec3 velocity{0.0};
	glm::dvec3 acceleration{0.0};
	glm::dquat orientation{1.0, 0.0, 0.0, 0.0};

	// Radians a second about each of the same axes.
	glm::dvec3 spin{0.0};
};

// A thing as a client shows it between the server's words of it (Records.h): carried on by its
// velocity, acceleration and spin, and, when word comes that it is elsewhere, eased there over the time
// since the word before, with no jump in its place or its speed. Times are the server's simulation
// seconds, as the client estimates them. One that has truly been put elsewhere, or is now in other
// axes, is another Course.
class Course
{
  public:
	// The thing as it was at a time.
	Course(const Motion &motion, double at);

	// Newer word of it, heard now.
	void Take(const Motion &motion, double at, double now);

	Motion At(double now) const;

  private:
	Motion m_motion;
	double m_at{0.0};

	// How far what was shown was from the newest word as it came, and how fast it was leaving it, the
	// turn as a rotation vector.
	glm::dvec3 m_offset{0.0};
	glm::dvec3 m_offsetVelocity{0.0};
	glm::dvec3 m_turn{0.0};
	glm::dvec3 m_turnVelocity{0.0};
	double m_heardAt{0.0};
	double m_easeSeconds{0.0};
};
} // namespace Jettison::Net
