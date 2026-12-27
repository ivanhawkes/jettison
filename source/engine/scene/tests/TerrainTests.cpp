#include <jettison/scene/Terrain.h>

#include <doctest/doctest.h>

#include <string>
#include <vector>

#include <jettison/animation/RigLoader.h>
#include <jettison/geometry/Terrain.h>
#include <jettison/jobs/IoWorker.h>
#include <jettison/resource/ResourceManager.h>
#include <jettison/scene/Components.h>
#include <jettison/scene/Scene.h>
#include <jettison/vfs/FileSystem.h>

using namespace Jettison;


TEST_CASE("A terrain is drawn as an entity a tile, each at its corner, and none of them is saved")
{
	Vfs::FileSystem files;
	Jobs::IoWorker worker;
	Resource::ResourceManager resources{files, worker, {.hotReload = false, .pollInterval = {}}};
	Animation::RegisterRigLoader(resources);

	Geometry::TerrainIndex index;
	index.spacing = 0.5f;
	index.squares = 256;
	index.tiles = 2;
	index.clusters = {
	    {-1, 0, "a.collision", {{-2, 0, "models/a.glb"}, {-1, 1, "models/b.glb"}}},
	    {0, 0, "b.collision", {{0, 0, "models/c.glb"}}}};

	Scene::Scene scene{&resources};
	const std::string before = scene.SaveText();
	const std::vector<entt::entity> tiles =
	    Scene::AddTerrain(scene.Registry(), index, resources, {1000.0, 20.0, 0.0});
	REQUIRE(tiles.size() == 3);
	const auto &second = scene.Registry().get<Scene::MeshComponent>(tiles[1]);
	CHECK(second.model == "models/b.glb");
	CHECK(
	    scene.Registry().get<Scene::TransformComponent>(tiles[1]).translation ==
	    glm::dvec3{1128.0, 20.0, -128.0});
	CHECK(
	    scene.Registry().get<Scene::TransformComponent>(tiles[2]).translation ==
	    glm::dvec3{1000.0, 20.0, 0.0});
	CHECK(scene.SaveText() == before);
}
