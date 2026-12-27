#include <jettison/scene/Terrain.h>

#include <jettison/animation/Rig.h>
#include <jettison/resource/ResourceManager.h>
#include <jettison/scene/Components.h>

namespace Jettison::Scene
{
std::vector<entt::entity> AddTerrain(
    entt::registry &scene, const Geometry::TerrainIndex &index, Resource::ResourceManager &resources,
    const glm::dvec3 &origin)
{
	std::vector<entt::entity> tiles;
	for (const Geometry::TerrainCluster &cluster : index.clusters)
		for (const Geometry::TerrainTile &tile : cluster.tiles)
		{
			const entt::entity entity = tiles.emplace_back(scene.create());
			scene.emplace<BuiltComponent>(entity);
			scene.emplace<TransformComponent>(entity).translation = origin + PlaceOf(index, tile);
			scene.emplace<MeshComponent>(entity).model = tile.model;
			scene.emplace<RigComponent>(entity, resources.Load<Animation::Rig>(tile.model));
		}
	return tiles;
}
} // namespace Jettison::Scene
