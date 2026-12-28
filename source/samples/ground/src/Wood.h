#pragma once

#include <entt/entity/fwd.hpp>
#include <glm/vec3.hpp>

#include <vector>

namespace Jettison::Geometry
{
struct TerrainIndex;
}
namespace Jettison::Physics
{
class PhysicsWorld;
}
namespace Jettison::Vfs
{
class FileSystem;
}

namespace Jettison::Sample
{
// The command that has the wood stand, or takes it away: a world has none until it is asked for, and
// what draws it costs the more for it. Registered with Reflect, its field Saved, by RegisterWoodTypes.
struct GrowWood
{
	bool on{true};
};

void RegisterWoodTypes();

// A tree of the ground sample's wood (docs/sample-game.md, "The wood"): its foot, its turn about the
// upright, in radians, and its size, of its model's own.
struct WoodTree
{
	glm::dvec3 foot;
	float turn;
	float scale;
};

// The wood's some thousand trees, on the level ground and the first slopes north-west of the start: the
// same in every build, by whole numbers from a seed.
std::vector<WoodTree> Wood(const Vfs::FileSystem &files, const Geometry::TerrainIndex &hills);

// What is solid of it, one shape: a capsule a trunk, from the ground to where it forks.
void DefineWood(
    Physics::PhysicsWorld &physics, const Vfs::FileSystem &files, const Geometry::TerrainIndex &hills);

// Does what GrowWood asks: one static body.
void Grow(entt::registry &world, bool on);

// The wood, null for none.
entt::entity FindWood(const entt::registry &world);
} // namespace Jettison::Sample
