#include <jettison/scene/Terrain.h>

#include <algorithm>
#include <exception>
#include <string>
#include <utility>
#include <vector>

#include <glm/geometric.hpp>

#include <jettison/animation/Rig.h>
#include <jettison/core/Log.h>
#include <jettison/resource/ResourceManager.h>
#include <jettison/scene/Components.h>
#include <jettison/scene/Scene.h>

namespace Jettison::Scene
{
namespace
{
constexpr Core::Category kTerrain{"terrain"};


entt::entity Build(entt::registry &registry, entt::entity parent, const glm::dvec3 &place)
{
	const entt::entity entity = registry.create();
	registry.emplace<BuiltComponent>(entity);
	registry.emplace<TransformComponent>(entity).translation = place;
	if (parent != entt::null)
		registry.emplace<ParentComponent>(entity, parent);
	return entity;
}


void Draw(
    entt::registry &registry, entt::entity entity, const std::string &model,
    Resource::ResourceManager &resources)
{
	registry.emplace<MeshComponent>(entity).model = model;
	registry.emplace<RigComponent>(entity, resources.Load<Animation::Rig>(model));
}


// All that is under it and not the far model itself.
void LetGo(Scene &scene, entt::entity entity)
{
	std::vector<entt::entity> under;
	for (const auto [child, parent] : scene.Registry().view<const ParentComponent>().each())
		if (parent.entity == entity)
			under.push_back(child);
	for (const entt::entity child : under)
		scene.DestroyTree(child);
}


// Its tiles and its groups, under it: none of them where one could not be placed.
void Load(
    Scene &scene, Resource::ResourceManager &resources, entt::entity entity,
    const Geometry::TerrainIndex &index, const Geometry::TerrainCluster &cluster)
{
	entt::registry &registry = scene.Registry();
	for (const std::string &group : cluster.groups)
		try
		{
			// An id has no slash (docs/scene.md, "Groups").
			std::string id = group;
			std::ranges::replace(id, '/', '-');
			scene.AddGroup(id, group, {}, entity);
		}
		catch (const std::exception &error)
		{
			Core::Log(
			    Core::Severity::Error, kTerrain, "{}: its cluster is left as its far model: {}", group,
			    error.what());
			LetGo(scene, entity);
			return;
		}
	const glm::dvec3 corner = Geometry::PlaceOf(index, cluster);
	for (const Geometry::TerrainTile &tile : cluster.tiles)
		Draw(
		    registry, Build(registry, entity, Geometry::PlaceOf(index, tile) - corner), tile.model,
		    resources);
}
} // namespace


entt::entity AddTerrain(
    Scene &scene, const Geometry::TerrainIndex &index, Resource::ResourceManager &resources,
    const glm::dvec3 &origin)
{
	entt::registry &registry = scene.Registry();
	const entt::entity terrain = Build(registry, entt::null, origin);
	registry.emplace<TerrainComponent>(terrain, index);
	for (std::size_t cluster = 0; cluster < index.clusters.size(); ++cluster)
	{
		const entt::entity entity =
		    Build(registry, terrain, Geometry::PlaceOf(index, index.clusters[cluster]));
		registry.emplace<TerrainClusterComponent>(entity, cluster);
		registry.emplace<StandInComponent>(entity);
		Draw(registry, entity, index.clusters[cluster].far, resources);
	}
	return terrain;
}


void StreamTerrain(Scene &scene, Resource::ResourceManager &resources, const glm::dvec3 &camera)
{
	entt::registry &registry = scene.Registry();
	std::vector<std::pair<double, entt::entity>> wanted;
	std::vector<entt::entity> left;
	for (const auto [entity, cluster, standIn, parent] :
	     registry.view<TerrainClusterComponent, StandInComponent, const ParentComponent>().each())
	{
		const auto &index = registry.get<const TerrainComponent>(parent.entity).index;
		const Geometry::TerrainCluster &of = index.clusters[cluster.cluster];
		const double side = double{index.spacing} * index.squares * index.tiles;
		const glm::dvec3 least = registry.get<const TransformComponent>(parent.entity).translation +
		                         PlaceOf(index, of) + glm::dvec3{0.0, of.lowest, 0.0};
		const glm::dvec3 most = least + glm::dvec3{side, of.highest - of.lowest, side};
		const double distance = glm::distance(camera, glm::clamp(camera, least, most));
		standIn.near = distance <= kClusterDrawDistance + (standIn.near ? kClusterSlack : 0.0);
		if (distance > kClusterLoadDistance + (cluster.loaded ? kClusterSlack : 0.0))
		{
			if (std::exchange(cluster.loaded, false))
				left.push_back(entity);
		}
		else if (!std::exchange(cluster.loaded, true))
			wanted.emplace_back(distance, entity);
	}
	for (const entt::entity entity : left)
		LetGo(scene, entity);
	std::ranges::sort(wanted);
	for (const auto &[distance, entity] : wanted)
	{
		const auto &index =
		    registry.get<const TerrainComponent>(registry.get<ParentComponent>(entity).entity).index;
		Load(
		    scene, resources, entity, index,
		    index.clusters[registry.get<TerrainClusterComponent>(entity).cluster]);
	}
}
} // namespace Jettison::Scene
