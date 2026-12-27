#pragma once

#include <entt/entt.hpp>
#include <glm/vec3.hpp>

#include <vector>

#include <jettison/geometry/Terrain.h>

namespace Jettison::Resource
{
class ResourceManager;
}

namespace Jettison::Scene
{
// Draws a terrain, its origin placed there: an entity a tile, built rather than authored, so the scene
// writer leaves them out, and returned in the index's order, for a game to let go.
std::vector<entt::entity> AddTerrain(
    entt::registry &scene, const Geometry::TerrainIndex &index, Resource::ResourceManager &resources,
    const glm::dvec3 &origin = glm::dvec3{0.0});
} // namespace Jettison::Scene
