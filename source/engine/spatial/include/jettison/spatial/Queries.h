#pragma once

#include <entt/entt.hpp>
#include <glm/glm.hpp>

#include <cstdint>
#include <limits>
#include <vector>

#include <jettison/math/Bounds.h>

namespace Jettison::Spatial
{
// What a spatial index asks and how it answers, shared by the structure kept and any measured
// against it.
//
// Entities are points in a frame, in metres (docs/coordinates.md). A query for things with extent, an
// obstacle and its radius, widens its own radius by the largest extent it cares about and tests the
// extent itself.
//
// Every structure decides membership with the functions below, and nothing else, so a structure and
// the brute-force walk its tests compare it with agree to the last bit, and its own bounds can be
// shown to prune nothing those functions would keep (each is a sum of correctly rounded, monotonic
// steps, done in the same order).

// The squared distance between two points: (dx² + dy²) + dz², in that order.
inline double DistanceSquared(const glm::dvec3 &a, const glm::dvec3 &b)
{
	const glm::dvec3 d = a - b;
	return d.x * d.x + d.y * d.y + d.z * d.z;
}

// The squared distance from a point to the nearest point of a box, zero inside it. For a point in
// the box it is no more than DistanceSquared to that point, axis by axis, rounding included.
inline double DistanceSquared(const glm::dvec3 &point, const Math::DAabb &box)
{
	glm::dvec3 gap{0.0};
	for (int axis = 0; axis < 3; ++axis)
	{
		if (point[axis] < box.min[axis])
			gap[axis] = box.min[axis] - point[axis];
		else if (point[axis] > box.max[axis])
			gap[axis] = point[axis] - box.max[axis];
	}
	return gap.x * gap.x + gap.y * gap.y + gap.z * gap.z;
}

// A sphere query keeps what is at the radius; a box query keeps what is on its faces.
inline bool InSphere(const glm::dvec3 &point, const glm::dvec3 &centre, double radius)
{
	return DistanceSquared(point, centre) <= radius * radius;
}

inline bool InBox(const glm::dvec3 &point, const Math::DAabb &box)
{
	return point.x >= box.min.x && point.x <= box.max.x && point.y >= box.min.y &&
	       point.y <= box.max.y && point.z >= box.min.z && point.z <= box.max.z;
}

inline bool Overlaps(const Math::DAabb &a, const Math::DAabb &b)
{
	return a.min.x <= b.max.x && a.max.x >= b.min.x && a.min.y <= b.max.y && a.max.y >= b.min.y &&
	       a.min.z <= b.max.z && a.max.z >= b.min.z;
}

// Range results are in identifier order, as Sim::Snapshot keeps its transforms, so what a query
// returns never depends on the structure's internals (docs/coding-standards.md, "Simulation code").
inline bool IdentifierLess(entt::entity a, entt::entity b)
{
	return entt::to_integral(a) < entt::to_integral(b);
}

namespace Detail
{
// Puts a range query's results in IdentifierLess order. Above a few hundred it is a radix sort,
// which a sensor sweep about a busy platform needs: measured in 6c, std::sort of the 7,500 entities
// such a query finds was most of the query. It sorts through room it makes at the vector's end, so a
// vector used again allocates nothing once it has held twice as many.
void SortByIdentifier(std::vector<entt::entity> &entities);

// Where each entity's record is, by the entity's index: EnTT keeps indices dense, so this is a
// vector, not a hash map, and a lookup is one load. The record keeps the whole identifier, which is
// how a stale one (an index reused at a later version) is told from the entity indexed. The vector
// is as long as the world's highest index, so FrameIndices' octrees share one.
class EntitySlots
{
  public:
	static constexpr std::uint32_t kNone = std::numeric_limits<std::uint32_t>::max();

	std::uint32_t Find(entt::entity entity) const
	{
		const auto index = static_cast<std::size_t>(entt::to_entity(entity));
		return index < m_slots.size() ? m_slots[index] : kNone;
	}

	// Find for an entity known to have a record.
	std::uint32_t At(entt::entity entity) const
	{
		return m_slots[static_cast<std::size_t>(entt::to_entity(entity))];
	}

	void Set(entt::entity entity, std::uint32_t slot)
	{
		const auto index = static_cast<std::size_t>(entt::to_entity(entity));
		if (index >= m_slots.size())
			m_slots.resize(index + 1, kNone);
		m_slots[index] = slot;
	}

	void Clear(entt::entity entity)
	{
		m_slots[static_cast<std::size_t>(entt::to_entity(entity))] = kNone;
	}

  private:
	std::vector<std::uint32_t> m_slots;
};

} // namespace Detail
} // namespace Jettison::Spatial
