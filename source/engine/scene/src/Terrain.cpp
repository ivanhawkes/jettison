#include <jettison/scene/Terrain.h>

#include <algorithm>
#include <compare>
#include <cstddef>
#include <exception>
#include <limits>
#include <memory>
#include <span>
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

	// Asked for ahead of the camera (ReadyTerrain), which has not come near since.
	bool ahead{false};
};

// Those there are, in the order they were asked for, and the places asked for since the last
// StreamTerrain, in the context of the scene's registry.
struct ComingClusters
{
	std::vector<ComingCluster> clusters;
	std::vector<glm::dvec3> places;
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


// All that is under them, or on its way there, and not the far models themselves.
void LetGo(Scene &scene, std::span<const entt::entity> clusters)
{
	auto &coming = scene.Registry().ctx().emplace<ComingClusters>().clusters;
	for (const entt::entity entity : clusters)
	{
		if (const auto found = std::ranges::find(coming, entity, &ComingCluster::entity);
		    found != coming.end())
		{
			Drop(scene, *found);
			coming.erase(found);
		}
		scene.Registry().get<TerrainClusterComponent>(entity).whole = false;
	}
	scene.DestroyUnder(clusters);
}


// For a group that could not be placed: none of its cluster is.
void LeaveAsFar(
    Scene &scene, entt::entity entity, const std::string &group, const std::exception &error)
{
	Core::Log(
	    Core::Severity::Error, kTerrain, "{}: its cluster is left as its far model: {}", group,
	    error.what());
	LetGo(scene, {&entity, 1});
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


// What is left to make of a cluster asked for ahead, at once: from what was read of it, or anew where
// that is not all in yet.
void Finish(Scene &scene, Resource::ResourceManager &resources, entt::entity entity)
{
	auto &coming = scene.Registry().ctx().get<ComingClusters>().clusters;
	const auto found = std::ranges::find(coming, entity, &ComingCluster::entity);
	std::size_t steps = std::numeric_limits<std::size_t>::max();
	try
	{
		for (; found->whole < found->groups.size(); ++found->whole)
			if (!scene.ContinueGroup(*found->groups[found->whole], steps))
			{
				LetGo(scene, {&entity, 1});
				Load(scene, resources, entity);
				return;
			}
	}
	catch (const std::exception &error)
	{
		LeaveAsFar(scene, entity, ClusterOf(scene.Registry(), entity).groups[found->whole], error);
		return;
	}
	coming.erase(found);
	MakeTiles(scene, resources, entity);
}


// How far a place is from the nearest point of a cluster's box.
double DistanceTo(const entt::registry &registry, entt::entity entity, const glm::dvec3 &place)
{
	const entt::entity terrain = registry.get<const ParentComponent>(entity).entity;
	const auto &index = registry.get<const TerrainComponent>(terrain).index;
	const Geometry::TerrainCluster &cluster = ClusterOf(registry, entity);
	const double side = double{index.spacing} * index.squares * index.tiles;
	const glm::dvec3 least = registry.get<const TransformComponent>(terrain).translation +
	                         PlaceOf(index, cluster) + glm::dvec3{0.0, cluster.lowest, 0.0};
	const glm::dvec3 most = least + glm::dvec3{side, cluster.highest - cluster.lowest, side};
	return glm::distance(place, glm::clamp(place, least, most));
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
	if (resources.SettlesLoads())
		return;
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
	registry.emplace<TerrainComponent>(terrain, index, Geometry::ReliefOf(index));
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


bool ReadyTerrain(Scene &scene, const Resource::ResourceManager &resources, const glm::dvec3 &place)
{
	entt::registry &registry = scene.Registry();
	auto &asked = registry.ctx().emplace<ComingClusters>();
	asked.places.push_back(place);
	if (resources.SettlesLoads())
		return true;
	return std::ranges::all_of(
	    registry.view<const TerrainClusterComponent>().each(),
	    [&](const auto &each)
	    {
		    const auto &[entity, cluster] = each;
		    return DistanceTo(registry, entity, place) > kClusterDrawDistance ||
		           (cluster.loaded &&
		            std::ranges::find(asked.clusters, entity, &ComingCluster::entity) ==
		                asked.clusters.end());
	    });
}


void StreamTerrain(
    Scene &scene, Resource::ResourceManager &resources, const glm::dvec3 &camera,
    const std::optional<glm::dvec3> &second)
{
	entt::registry &registry = scene.Registry();
	auto &asked = registry.ctx().emplace<ComingClusters>();
	auto &coming = asked.clusters;
	const std::vector<glm::dvec3> places = std::exchange(asked.places, {});

	// Those the camera is at come before those asked for ahead.
	struct Wanted
	{
		bool ahead{false};
		double distance{0.0};
		entt::entity entity{entt::null};

		auto operator<=>(const Wanted &) const = default;
	};
	std::vector<Wanted> wanted;
	std::vector<entt::entity> left;
	for (const auto [entity, cluster, standIn] :
	     registry.view<TerrainClusterComponent, StandInComponent>().each())
	{
		double distance = DistanceTo(registry, entity, camera);
		if (second)
			distance = std::min(distance, DistanceTo(registry, entity, *second));
		standIn.near =
		    cluster.whole && distance <= kClusterDrawDistance + (standIn.near ? kClusterSlack : 0.0);
		double nearest = distance;
		for (const glm::dvec3 &place : places)
			nearest = std::min(nearest, DistanceTo(registry, entity, place));
		if (nearest > kClusterLoadDistance + (cluster.loaded ? kClusterSlack : 0.0))
		{
			if (std::exchange(cluster.loaded, false))
				left.push_back(entity);
			continue;
		}
		const bool ahead = distance > kClusterLoadDistance;
		const auto found =
		    cluster.whole ? coming.end() : std::ranges::find(coming, entity, &ComingCluster::entity);
		if (!std::exchange(cluster.loaded, true) || (found != coming.end() && found->ahead && !ahead))
			wanted.emplace_back(ahead, ahead ? nearest : distance, entity);
	}
	if (!left.empty())
		LetGo(scene, left);
	std::ranges::sort(wanted);
	for (const auto &[ahead, distance, entity] : wanted)
	{
		const auto found = std::ranges::find(coming, entity, &ComingCluster::entity);
		const bool near = distance <= kClusterDrawDistance;
		if (!ahead && (near || resources.SettlesLoads()))
		{
			if (found != coming.end())
				Finish(scene, resources, entity);
			else
				Load(scene, resources, entity);
			registry.get<StandInComponent>(entity).near =
			    near && registry.get<const TerrainClusterComponent>(entity).whole;
			continue;
		}
		if (found != coming.end())
		{
			// The camera travels to it, so it goes on by shares.
			found->ahead = false;
			continue;
		}
		ComingCluster &cluster = coming.emplace_back(entity);
		cluster.ahead = ahead;
		for (const std::string &group : ClusterOf(registry, entity).groups)
			cluster.groups.push_back(scene.BeginGroup(GroupId(group), group, entity));
	}
	Continue(scene, resources);
}
} // namespace Jettison::Scene
