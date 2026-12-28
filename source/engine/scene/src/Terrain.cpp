#include <jettison/scene/Terrain.h>

#include <algorithm>
#include <cstddef>
#include <exception>
#include <memory>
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

// A cluster whose groups are on their way.
struct ComingCluster
{
	entt::entity entity{entt::null};
	std::vector<std::shared_ptr<Scene::ComingGroup>> groups;

	// How many of them are whole.
	std::size_t whole{0};
};

// Those there are, in the order they were asked for, in the context of the scene's registry.
struct ComingClusters
{
	std::vector<ComingCluster> clusters;
};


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


const Geometry::TerrainCluster &ClusterOf(const entt::registry &registry, entt::entity entity)
{
	const auto &terrain =
	    registry.get<const TerrainComponent>(registry.get<const ParentComponent>(entity).entity);
	return terrain.index.clusters[registry.get<const TerrainClusterComponent>(entity).cluster];
}


// An id has no slash (docs/scene.md, "Groups").
std::string GroupId(std::string group)
{
	std::ranges::replace(group, '/', '-');
	return group;
}


void Drop(Scene &scene, ComingCluster &cluster)
{
	for (std::shared_ptr<Scene::ComingGroup> &group : cluster.groups)
		scene.DropGroup(std::move(group));
}


// All that is under it, or on its way there, and not the far model itself.
void LetGo(Scene &scene, entt::entity entity)
{
	auto &coming = scene.Registry().ctx().emplace<ComingClusters>().clusters;
	if (const auto found = std::ranges::find(coming, entity, &ComingCluster::entity);
	    found != coming.end())
	{
		Drop(scene, *found);
		coming.erase(found);
	}
	scene.Registry().get<TerrainClusterComponent>(entity).whole = false;
	std::vector<entt::entity> under;
	for (const auto [child, parent] : scene.Registry().view<const ParentComponent>().each())
		if (parent.entity == entity)
			under.push_back(child);
	for (const entt::entity child : under)
		scene.DestroyTree(child);
}


// For a group that could not be placed: none of its cluster is.
void LeaveAsFar(
    Scene &scene, entt::entity entity, const std::string &group, const std::exception &error)
{
	Core::Log(
	    Core::Severity::Error, kTerrain, "{}: its cluster is left as its far model: {}", group,
	    error.what());
	LetGo(scene, entity);
}


// The last of a cluster, once its groups are under it.
void MakeTiles(Scene &scene, Resource::ResourceManager &resources, entt::entity entity)
{
	entt::registry &registry = scene.Registry();
	const auto &index =
	    registry.get<const TerrainComponent>(registry.get<const ParentComponent>(entity).entity).index;
	const Geometry::TerrainCluster &cluster = ClusterOf(registry, entity);
	const glm::dvec3 corner = Geometry::PlaceOf(index, cluster);
	for (const Geometry::TerrainTile &tile : cluster.tiles)
		Draw(
		    registry, Build(registry, entity, Geometry::PlaceOf(index, tile) - corner), tile.model,
		    resources);
	registry.get<TerrainClusterComponent>(entity).whole = true;
}


// Its groups and its tiles, under it at once: none of them where one could not be placed.
void Load(Scene &scene, Resource::ResourceManager &resources, entt::entity entity)
{
	for (const std::string &group : ClusterOf(scene.Registry(), entity).groups)
		try
		{
			scene.AddGroup(GroupId(group), group, {}, entity, true);
		}
		catch (const std::exception &error)
		{
			LeaveAsFar(scene, entity, group, error);
			return;
		}
	MakeTiles(scene, resources, entity);
}


// A frame's share of the clusters on their way, each whole before the next is begun.
void Continue(Scene &scene, Resource::ResourceManager &resources)
{
	entt::registry &registry = scene.Registry();
	auto &coming = registry.ctx().emplace<ComingClusters>().clusters;

	// Those gone with their terrain, or with all the scene had.
	std::erase_if(
	    coming,
	    [&](ComingCluster &cluster)
	    {
		    const bool gone = !registry.valid(cluster.entity);
		    if (gone)
			    Drop(scene, cluster);
		    return gone;
	    });
	std::size_t steps = kGroupStepsAFrame;
	while (!coming.empty())
	{
		ComingCluster &next = coming.front();
		const entt::entity entity = next.entity;
		if (next.whole == next.groups.size())
		{
			coming.erase(coming.begin());
			MakeTiles(scene, resources, entity);
			continue;
		}
		try
		{
			if (!scene.ContinueGroup(*next.groups[next.whole], steps))
				return;
			++next.whole;
		}
		catch (const std::exception &error)
		{
			LeaveAsFar(scene, entity, ClusterOf(registry, entity).groups[next.whole], error);
		}
	}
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
		standIn.near =
		    cluster.whole && distance <= kClusterDrawDistance + (standIn.near ? kClusterSlack : 0.0);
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
	auto &coming = registry.ctx().emplace<ComingClusters>().clusters;
	for (const auto &[distance, entity] : wanted)
	{
		const bool near = distance <= kClusterDrawDistance;
		if (near || resources.SettlesLoads())
		{
			Load(scene, resources, entity);
			registry.get<StandInComponent>(entity).near =
			    near && registry.get<const TerrainClusterComponent>(entity).whole;
			continue;
		}
		ComingCluster &cluster = coming.emplace_back(entity);
		for (const std::string &group : ClusterOf(registry, entity).groups)
			cluster.groups.push_back(scene.BeginGroup(GroupId(group), group, entity));
	}
	Continue(scene, resources);
}
} // namespace Jettison::Scene
