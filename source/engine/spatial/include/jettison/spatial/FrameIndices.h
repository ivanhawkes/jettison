#pragma once

#include <entt/entt.hpp>

#include <cstdint>
#include <map>
#include <memory>
#include <string_view>
#include <vector>

#include <jettison/spatial/Octree.h>

namespace Jettison::Sim
{
class SimWorld;
}

namespace Jettison::Spatial
{
// The spatial index kept from the simulation: one Octree for each frame, of every
// entity with a Sim::Transform and a Sim::InFrame naming that frame, at its Transform's position.
// An entity in transit, in no frame, is in none. Kept by the system "spatial" (kSystemName),
// which a system reading it runs after: it then sees every entity where the step found it, before
// anything in the step has moved it. Steering (ai/Steering.h) is its first reader.
//
// It is not state. It is made from the components every step, so a save does not hold it, and a
// world loaded from one has it from its next step; and what a query returns is decided by the
// positions alone (Queries.h), never by the order things were indexed in.
//
// The world holds it from Attach on, through the system it registers.
class FrameIndices
{
  public:
	static constexpr std::string_view kSystemName = "spatial";

	// Registers the system "spatial", with no order of its own. Throws std::logic_error as
	// SimWorld's registrations do, for one already made.
	static FrameIndices &Attach(Sim::SimWorld &world, const Octree::Settings &settings = {});

	// A frame's index, or nothing for a frame no entity is in.
	const Octree *Find(std::uint64_t frame) const;

	// Brings every index up to the registry: what the system does each step. An entity indexed
	// that has gone, lost its Transform or its InFrame, or is in no frame is removed; one that
	// changed frame moves to the other's index.
	void Update(const entt::registry &registry);

  private:
	explicit FrameIndices(const Octree::Settings &settings) : m_settings{settings}
	{
	}

	// What is indexed for an entity, by its index: EnTT keeps indices dense. The whole identifier
	// tells a stale one from an index reused at a later version.
	struct Entry
	{
		entt::entity entity{entt::null};
		std::uint64_t frame{0};

		// The frame's index, found once as the entity enters it: an index stays where it is in the map
		// until its last entity leaves it.
		Octree *index{nullptr};

		// The update that last found it.
		std::uint64_t pass{0};
	};

	Octree::Settings m_settings;

	// The indices' one table, as an entity is in one frame at a time.
	std::shared_ptr<Detail::EntitySlots> m_pSlots{std::make_shared<Detail::EntitySlots>()};
	std::map<std::uint64_t, Octree> m_indices;
	std::vector<Entry> m_entries;
	std::uint64_t m_pass{0};
};
} // namespace Jettison::Spatial
