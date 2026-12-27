#include <jettison/scene/Terrain.h>

#include <doctest/doctest.h>

#include <algorithm>
#include <cstddef>
#include <format>
#include <string>
#include <utility>
#include <vector>

#include <jettison/animation/RigLoader.h>
#include <jettison/core/Log.h>
#include <jettison/geometry/Terrain.h>
#include <jettison/jobs/IoWorker.h>
#include <jettison/resource/ResourceManager.h>
#include <jettison/scene/Components.h>
#include <jettison/scene/Scene.h>
#include <jettison/test/LogCapture.h>
#include <jettison/test/Scratch.h>
#include <jettison/vfs/FileSystem.h>

using namespace Jettison;

namespace
{
// A scene over files of which there are none but those a case puts there.
struct Fixture
{
	Fixture()
	{
		files.AddMount({"base", scratch.Directory()});
		Animation::RegisterRigLoader(resources);
	}


	entt::registry &Registry()
	{
		return scene.Registry();
	}


	// The clusters whose tiles are under them, by their places in the index.
	std::vector<std::size_t> Loaded()
	{
		std::vector<std::size_t> loaded;
		for (const auto [entity, cluster] :
		     Registry().view<const Scene::TerrainClusterComponent>().each())
			if (std::ranges::any_of(
			        Registry().view<const Scene::ParentComponent>().each(),
			        [&](const auto &child) { return std::get<1>(child).entity == entity; }))
				loaded.push_back(cluster.cluster);
		std::ranges::sort(loaded);
		return loaded;
	}


	std::size_t Drawn()
	{
		std::size_t drawn = 0;
		for (const auto [entity, standIn] : Registry().view<const Scene::StandInComponent>().each())
			drawn += standIn.near ? 1 : 0;
		return drawn;
	}

	Test::Scratch scratch{"scene-terrain"};
	Vfs::FileSystem files;
	Jobs::IoWorker worker;
	Resource::ResourceManager resources{files, worker, {.hotReload = false, .pollInterval = {}}};
	Scene::Scene scene{&resources};
};


Geometry::TerrainCluster Cluster(
    std::int32_t row, std::int32_t column, std::string far,
    std::vector<Geometry::TerrainTile> tiles = {})
{
	Geometry::TerrainCluster cluster;
	cluster.row = row;
	cluster.column = column;
	cluster.highest = 50.0f;
	cluster.far = std::move(far);
	cluster.tiles = std::move(tiles);
	return cluster;
}


// So many clusters a side of 4 by 4 tiles of 256 m, from the origin on.
Geometry::TerrainIndex Wide(std::int32_t side)
{
	Geometry::TerrainIndex index;
	index.squares = 256;
	index.tiles = 4;
	for (std::int32_t row = 0; row < side; ++row)
		for (std::int32_t column = 0; column < side; ++column)
		{
			Geometry::TerrainCluster cluster =
			    Cluster(row, column, std::format("models/far-{}-{}.glb", row, column));
			for (std::int32_t tile = 0; tile < 16; ++tile)
				cluster.tiles.push_back(
				    {(row * 4) + (tile / 4), (column * 4) + (tile % 4),
				     std::format("models/{}-{}-{}.glb", row, column, tile)});
			index.clusters.push_back(std::move(cluster));
		}
	return index;
}
} // namespace


TEST_CASE(
    "A terrain is drawn as an entity a cluster, its tiles near under it, and none of them is saved")
{
	Fixture fixture;
	Geometry::TerrainIndex index;
	index.spacing = 0.5f;
	index.squares = 256;
	index.tiles = 2;
	index.clusters = {
	    Cluster(-1, 0, "models/far-a.glb", {{-2, 0, "models/a.glb"}, {-1, 1, "models/b.glb"}}),
	    Cluster(0, 0, "models/far-b.glb", {{0, 0, "models/c.glb"}})};
	const std::string before = fixture.scene.SaveText();
	const entt::entity terrain =
	    Scene::AddTerrain(fixture.scene, index, fixture.resources, {1000.0, 20.0, 0.0});
	Scene::StreamTerrain(fixture.scene, fixture.resources, {1000.0, 20.0, 0.0});

	// Each model's place, by its parents'.
	std::vector<std::pair<std::string, glm::dvec3>> places;
	for (const auto [entity, mesh] : fixture.Registry().view<const Scene::MeshComponent>().each())
	{
		glm::dvec3 place{0.0};
		for (entt::entity at = entity; at != entt::null;)
		{
			place += fixture.Registry().get<Scene::TransformComponent>(at).translation;
			const auto *pParent = fixture.Registry().try_get<Scene::ParentComponent>(at);
			at = pParent != nullptr ? pParent->entity : entt::entity{entt::null};
		}
		places.emplace_back(mesh.model, place);
	}
	std::ranges::sort(places, {}, &std::pair<std::string, glm::dvec3>::first);
	REQUIRE(places.size() == 5);
	CHECK(places[0].second == glm::dvec3{1000.0, 20.0, -256.0});
	CHECK(places[1] == std::pair{std::string{"models/b.glb"}, glm::dvec3{1128.0, 20.0, -128.0}});
	CHECK(places[2].second == glm::dvec3{1000.0, 20.0, 0.0});
	CHECK(places[3] == std::pair{std::string{"models/far-a.glb"}, glm::dvec3{1000.0, 20.0, -256.0}});
	CHECK(fixture.scene.SaveText() == before);

	fixture.scene.DestroyTree(terrain);
	CHECK(fixture.Registry().view<const Scene::TransformComponent>().empty());
}


TEST_CASE("Crossing 8 km of ground at 50 m/s holds every cluster near and never more than 16")
{
	Fixture fixture;
	const Geometry::TerrainIndex index = Wide(8);
	Scene::AddTerrain(fixture.scene, index, fixture.resources);
	const std::size_t far = fixture.Registry().view<const Scene::TransformComponent>().size();
	CHECK(far == 65);

	// Along a join, where four clusters meet, and slantwise; 5 m a frame, as at 10 frames a second.
	struct Way
	{
		glm::dvec3 from;
		glm::dvec3 step;
	};
	std::size_t mostLoaded = 0;
	std::size_t mostDrawn = 0;
	std::size_t mostEntities = 0;
	for (const auto &[from, step] :
	     {Way{{0.0, 30.0, 4096.0}, {5.0, 0.0, 0.0}}, Way{{8192.0, 30.0, 8192.0}, {-3.0, 0.0, -4.0}}})
		for (glm::dvec3 camera = from; camera.x >= 0.0 && camera.x <= 8192.0 && camera.z >= 0.0;
		     camera += step)
		{
			Scene::StreamTerrain(fixture.scene, fixture.resources, camera);
			const std::vector<std::size_t> loaded = fixture.Loaded();
			mostLoaded = std::max(mostLoaded, loaded.size());
			mostDrawn = std::max(mostDrawn, fixture.Drawn());
			mostEntities = std::max(
			    mostEntities, fixture.Registry().view<const Scene::TransformComponent>().size());
			for (std::size_t cluster = 0; cluster < index.clusters.size(); ++cluster)
			{
				const glm::dvec3 least = Geometry::PlaceOf(index, index.clusters[cluster]);
				const double distance = glm::distance(
				    camera, glm::clamp(camera, least, least + glm::dvec3{1024.0, 50.0, 1024.0}));
				const bool held = std::ranges::binary_search(loaded, cluster);
				if (distance <= Scene::kClusterLoadDistance)
					REQUIRE(held);
				if (distance > Scene::kClusterLoadDistance + Scene::kClusterSlack)
					REQUIRE_FALSE(held);
			}
		}
	MESSAGE("loaded at most ", mostLoaded, ", drawn near ", mostDrawn);
	CHECK(mostLoaded <= 16);
	CHECK(mostDrawn <= 9);
	CHECK(mostEntities <= far + (16 * 16));

	// All is given back.
	Scene::StreamTerrain(fixture.scene, fixture.resources, {4096.0, 30.0, -5000.0});
	CHECK(fixture.Registry().view<const Scene::TransformComponent>().size() == far);
	CHECK(fixture.Drawn() == 0);

	// High over it as well.
	Scene::StreamTerrain(fixture.scene, fixture.resources, {4096.0, 1400.0, 4096.0});
	CHECK(fixture.Loaded().empty());
}


TEST_CASE("A cluster at the very distance does not come and go")
{
	Fixture fixture;
	Scene::AddTerrain(fixture.scene, Wide(1), fixture.resources);
	const auto at = [&](double beyond)
	{
		Scene::StreamTerrain(fixture.scene, fixture.resources, {1024.0 + beyond, 25.0, 500.0});
		return std::pair{!fixture.Loaded().empty(), fixture.Drawn() != 0};
	};
	CHECK(at(1251.0) == std::pair{false, false});
	CHECK(at(1249.0) == std::pair{true, false});
	CHECK(at(1251.0) == std::pair{true, false});
	CHECK(at(999.0) == std::pair{true, true});
	CHECK(at(1001.0) == std::pair{true, true});
	CHECK(at(1021.0) == std::pair{true, false});
	CHECK(at(1271.0) == std::pair{false, false});
}


TEST_CASE("A cluster's group comes and goes with it, and one that is broken leaves the far model")
{
	Fixture fixture;
	fixture.scratch.Put(
	    "groups/terrain/hills/r0-c0.yaml", "version: 3\nentities:\n  - id: rock\n    transform: "
	                                       "{translation: [3, 4, 5]}\n    mesh: {shape: box, "
	                                       "color: [1, 1, 1]}\n");
	Geometry::TerrainIndex index = Wide(1);
	fixture.scratch.Put(
	    "groups/terrain/hills/roads-r0-c0.yaml",
	    "version: 3\nentities:\n  - {id: roads}\n  - {id: post-0, parent: roads, mesh: {shape: box, "
	    "color: [1, 1, 1]}}\n");
	index.clusters[0].groups = {
	    "groups/terrain/hills/r0-c0.yaml", "groups/terrain/hills/roads-r0-c0.yaml"};
	const entt::entity terrain = Scene::AddTerrain(fixture.scene, index, fixture.resources);
	const auto shapes = [&]
	{
		return std::ranges::count_if(
		    fixture.Registry().view<const Scene::MeshComponent>().each(),
		    [](const auto &entry) { return std::get<1>(entry).shape.has_value(); });
	};
	for (int visit = 0; visit < 2; ++visit)
	{
		Scene::StreamTerrain(fixture.scene, fixture.resources, {0.0, 0.0, 0.0});
		CHECK(shapes() == 2);
		Scene::StreamTerrain(fixture.scene, fixture.resources, {-3000.0, 0.0, 0.0});
		CHECK(shapes() == 0);
	}
	fixture.scene.DestroyTree(terrain);

	const Test::LogCapture log{"terrain", Core::Severity::Error};
	index.clusters[0].groups = {"groups/terrain/hills/r0-c0.yaml", "groups/none.yaml"};
	Scene::AddTerrain(fixture.scene, index, fixture.resources);
	for (int frame = 0; frame < 3; ++frame)
		Scene::StreamTerrain(fixture.scene, fixture.resources, {0.0, 0.0, 0.0});
	CHECK(log.Contains("groups/none.yaml: its cluster is left as its far model"));
	CHECK(fixture.Loaded().empty());

	// Nor is the group that could be placed left there by itself.
	CHECK(shapes() == 0);
}
