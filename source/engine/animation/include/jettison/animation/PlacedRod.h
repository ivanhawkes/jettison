#pragma once

#include <glm/glm.hpp>

#include <array>
#include <cmath>
#include <utility>

#include <jettison/animation/Rig.h>

namespace Jettison::Animation
{
// A rod ready to be asked of many places.
class PlacedRod
{
  public:
	PlacedRod() = default;

	explicit PlacedRod(const Rod &rod) : m_rod{rod}, m_along{rod.to - rod.from}
	{
		m_length = glm::length(m_along);
		m_along = m_length > 0.0f ? m_along / m_length : glm::cross(rod.across, rod.deep);
	}

	bool IsOver() const
	{
		return m_rod.over;
	}

	// How far outside it a place is, less than 0 within it, and the way out from there, one long: from
	// its core, or in the core out of the nearest side.
	std::pair<float, glm::vec3> Outside(const glm::vec3 &place) const
	{
		const glm::vec3 local = Local(place);
		const float along = glm::clamp(local.z, 0.0f, m_length);
		const float share = m_length > 0.0f ? along / m_length : 0.0f;
		const glm::vec2 half = glm::mix(m_rod.section[0], m_rod.section[1], share);
		const float radius = glm::mix(m_rod.radius[0], m_rod.radius[1], share);
		const glm::vec3 past{std::abs(local.x) - half.x, std::abs(local.y) - half.y, local.z - along};
		const float across = local.x < 0.0f ? -1.0f : 1.0f;
		const float deep = local.y < 0.0f ? -1.0f : 1.0f;
		if (past.x <= 0.0f && past.y <= 0.0f && past.z == 0.0f)
			return past.x > past.y ? std::pair{past.x - radius, across * m_rod.across}
			                       : std::pair{past.y - radius, deep * m_rod.deep};
		const glm::vec3 out{across * std::max(past.x, 0.0f), deep * std::max(past.y, 0.0f), past.z};
		const float away = std::sqrt(glm::dot(out, out));
		return {away - radius, (out.x * m_rod.across + out.y * m_rod.deep + out.z * m_along) / away};
	}

	// Where a place that goes with this rod is on it as it was.
	glm::vec3 On(const PlacedRod &was, const glm::vec3 &place) const
	{
		const glm::vec3 local = Local(place);
		return was.m_rod.from + local.x * was.m_rod.across + local.y * was.m_rod.deep +
		       local.z * was.m_along;
	}

  private:
	glm::vec3 Local(const glm::vec3 &place) const
	{
		const glm::vec3 way = place - m_rod.from;
		return {glm::dot(way, m_rod.across), glm::dot(way, m_rod.deep), glm::dot(way, m_along)};
	}

	Rod m_rod;
	glm::vec3 m_along{0.0f, 1.0f, 0.0f};
	float m_length{};
};
} // namespace Jettison::Animation
