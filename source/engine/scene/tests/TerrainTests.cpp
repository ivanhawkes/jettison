#include <jettison/scene/Terrain.h>

#include <doctest/doctest.h>

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <format>
#include <string>
#include <thread>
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
	explicit Fixture(bool settles = false)
	    : resources{files, worker, {.hotReload = false, .pollInterval = {}, .settleLoads = settles}}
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
	Resource::ResourceManager resources;
	Scene::Scene scene{&resources};
};


// From here the first cluster is loaded and not yet drawn, so what is on it is read beside the frame.
constexpr glm::dvec3 kComing{-1100.0, 25.0, 500.0};
constexpr glm::dvec3 kGone{-3000.0, 25.0, 500.0};


// A group of so many boxes under its root.
std::string Boxes(std::size_t count)
{
	std::string text = "version: 3\nentities:\n  - id: root\n";
	for (std::size_t box = 0; box < count; ++box)
		text += std::format(
		    "  - {{id: box-{}, parent: root, mesh: {{shape: box, color: [1, 1, 1]}}}}\n", box);
	return text;
}


// Frames of a camera there until what is asked is so, however long the reader takes over it.
template <typename Done> bool StreamUntil(Fixture &fixture, const glm::dvec3 &camera, Done done)
{
	const auto until = std::chrono::steady_clock::now() + std::chrono::seconds{60};
	while (!done())
	{
		if (std::chrono::steady_clock::now() > until)
			return false;
		Scene::StreamTerrain(fixture.scene, fixture.resources, camera);
		std::this_thread::sleep_for(std::chrono::microseconds{200});
	}
	return true;
}


bool Whole(Fixture &fixture)
{
	return std::ranges::all_of(
	    fixture.Registry().view<const Scene::TerrainClusterComponent>().each(),
	    [](const auto &entry) { return !std::get<1>(entry).loaded || std::get<1>(entry).whole; });
}


std::size_t Placed(Fixture &fixture)
{
	return fixture.Registry().view<const Scene::TransformComponent>().size();
}


std::size_t Named(Fixture &fixture)
{
	return fixture.Registry().view<const Scene::SceneEntityId>().size();
}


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


TEST_CASE("Ground is there about a second camera as about the first")
{
	Fixture fixture;
	Scene::AddTerrain(fixture.scene, Wide(1), fixture.resources);
	constexpr glm::dvec3 kThere{1.0, 25.0, 1.0};
	Scene::StreamTerrain(fixture.scene, fixture.resources, kGone, kThere);
	CHECK(fixture.Drawn() != 0);
	Scene::StreamTerrain(fixture.scene, fixture.resources, kGone);
	CHECK(fixture.Drawn() == 0);
	CHECK(fixture.Loaded().empty());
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


TEST_CASE("A cluster's groups are made a bounded share a frame, and it is drawn once they are whole")
{
	Fixture fixture;
	constexpr std::size_t kBoxes = 1500;
	fixture.scratch.Put("groups/boxes.yaml", Boxes(kBoxes));
	Geometry::TerrainIndex index = Wide(1);
	index.clusters[0].groups = {"groups/boxes.yaml"};
	Scene::AddTerrain(fixture.scene, index, fixture.resources);
	const std::size_t far = Placed(fixture);

	// Asked for on the way, and not whole when it is near enough to be drawn.
	Scene::StreamTerrain(fixture.scene, fixture.resources, kComing);
	CHECK(Placed(fixture) == far);
	constexpr glm::dvec3 kNear{-900.0, 25.0, 500.0};
	std::size_t frames = 0;
	std::size_t before = Placed(fixture) + Named(fixture);
	REQUIRE(StreamUntil(
	    fixture, kNear,
	    [&]
	    {
		    // A part's entity is one step and the rest of it another; the tiles come after.
		    const std::size_t made = Placed(fixture) + Named(fixture) - before;
		    before += made;
		    frames += made != 0 ? 1 : 0;
		    REQUIRE(made <= Scene::kGroupStepsAFrame + index.clusters[0].tiles.size());
		    if (Whole(fixture))
			    return true;
		    REQUIRE(fixture.Drawn() == 0);
		    return false;
	    }));
	CHECK(frames >= 2 * kBoxes / Scene::kGroupStepsAFrame);
	CHECK(Named(fixture) == kBoxes + 2);
	Scene::StreamTerrain(fixture.scene, fixture.resources, kNear);
	CHECK(fixture.Drawn() == 1);
}


TEST_CASE(
    "What is on the clusters comes as the same entities in the same order, at once or read beside")
{
	const auto entities = [](bool settles, std::chrono::milliseconds pause, bool ahead = false)
	{
		// Enough that what is placed at once is read on every core (kSharedGroupBytes).
		Fixture fixture{settles};
		fixture.scratch.Put("groups/many.yaml", Boxes(1500));
		fixture.scratch.Put(
		    "groups/few.yaml",
		    Boxes(3) + "  - {id: crate, parent: root, mesh: {model: models/crate.glb}}\n");
		Geometry::TerrainIndex index = Wide(2);
		index.clusters[0].groups = {"groups/many.yaml"};
		index.clusters[2].groups = {"groups/few.yaml"};
		Scene::AddTerrain(fixture.scene, index, fixture.resources);
		constexpr glm::dvec3 kTwoComing{-1100.0, 25.0, 1000.0};
		if (ahead)
		{
			// Where loads are settled one asked for ahead is read, and nothing of it is placed.
			const std::size_t far = Placed(fixture);
			CHECK(Scene::ReadyTerrain(fixture.scene, fixture.resources, kTwoComing));
			Scene::StreamTerrain(fixture.scene, fixture.resources, kGone);
			std::this_thread::sleep_for(pause);
			Scene::ReadyTerrain(fixture.scene, fixture.resources, kTwoComing);
			Scene::StreamTerrain(fixture.scene, fixture.resources, kGone);
			CHECK(Placed(fixture) == far);
		}
		Scene::StreamTerrain(fixture.scene, fixture.resources, kTwoComing);
		CHECK(Whole(fixture) == settles);
		std::this_thread::sleep_for(pause);
		REQUIRE(StreamUntil(fixture, kTwoComing, [&] { return Whole(fixture); }));
		std::vector<std::pair<entt::entity, std::string>> found;
		for (const auto [entity, id] : fixture.Registry().view<const Scene::SceneEntityId>().each())
			found.emplace_back(entity, id.value);
		for (const auto [entity, mesh] : fixture.Registry().view<const Scene::MeshComponent>().each())
			found.emplace_back(entity, mesh.model);
		for (const auto [entity, parts] :
		     fixture.Registry().view<const Scene::StillPartsComponent>().each())
			found.emplace_back(entity, parts.models.front().ids);
		CHECK(found.back().second == "groups-few.yaml/crate");
		return found;
	};
	const auto atOnce = entities(true, {});
	CHECK(atOnce.size() > 1500);
	CHECK(entities(false, {}) == atOnce);
	CHECK(entities(false, std::chrono::milliseconds{100}) == atOnce);
	CHECK(entities(true, {}, true) == atOnce);
	CHECK(entities(true, std::chrono::milliseconds{300}, true) == atOnce);
}


TEST_CASE("Ground asked for ahead of a cut comes a share a frame, and is whole as the camera is there")
{
	Fixture fixture;
	constexpr std::size_t kBoxes = 1500;
	fixture.scratch.Put("groups/boxes.yaml", Boxes(kBoxes));
	Geometry::TerrainIndex index = Wide(1);
	index.clusters[0].groups = {"groups/boxes.yaml"};
	Scene::AddTerrain(fixture.scene, index, fixture.resources);
	const std::size_t far = Placed(fixture);
	constexpr glm::dvec3 kThere{500.0, 25.0, 500.0};
	const auto asked = [&]
	{
		const bool ready = Scene::ReadyTerrain(fixture.scene, fixture.resources, kThere);
		const std::size_t before = Placed(fixture) + Named(fixture);
		Scene::StreamTerrain(fixture.scene, fixture.resources, kGone);
		CHECK(
		    Placed(fixture) + Named(fixture) - before <=
		    Scene::kGroupStepsAFrame + index.clusters[0].tiles.size());
		std::this_thread::sleep_for(std::chrono::microseconds{200});
		return ready;
	};
	const auto until = [&](auto done)
	{
		const auto end = std::chrono::steady_clock::now() + std::chrono::seconds{60};
		while (!done() && std::chrono::steady_clock::now() < end)
			;
		return done();
	};

	// Ready, all of it is there and none of it is drawn; the cut adds nothing.
	CHECK_FALSE(asked());
	REQUIRE(until(asked));
	CHECK(Named(fixture) == kBoxes + 2);
	CHECK(fixture.Drawn() == 0);
	const std::size_t ready = Placed(fixture);
	Scene::StreamTerrain(fixture.scene, fixture.resources, kThere);
	CHECK(Placed(fixture) == ready);
	CHECK(fixture.Drawn() == 1);

	// Asked for no more, it goes.
	Scene::StreamTerrain(fixture.scene, fixture.resources, kGone);
	CHECK(Placed(fixture) == far);

	// A cut that comes first, as it is read and as it is made, has it whole too.
	CHECK_FALSE(asked());
	Scene::StreamTerrain(fixture.scene, fixture.resources, kThere);
	CHECK(Named(fixture) == kBoxes + 2);
	CHECK(fixture.Drawn() == 1);
	Scene::StreamTerrain(fixture.scene, fixture.resources, kGone);
	REQUIRE(until(
	    [&]
	    {
		    asked();
		    return Named(fixture) != 0;
	    }));
	CHECK(Named(fixture) < kBoxes);
	Scene::StreamTerrain(fixture.scene, fixture.resources, kThere);
	CHECK(Named(fixture) == kBoxes + 2);
	CHECK(fixture.Drawn() == 1);

	// One that is broken is not waited for.
	Scene::StreamTerrain(fixture.scene, fixture.resources, kGone);
	fixture.scratch.Put("groups/boxes.yaml", "version: 3\nentities: [");
	fixture.scene.ReloadChangedGroups();
	const Test::LogCapture log{"terrain", Core::Severity::Error};
	REQUIRE(until(asked));
	CHECK(Placed(fixture) == far);
}


TEST_CASE(
    "A cluster let go while its group is read or made leaves nothing, and is right asked for again")
{
	Fixture fixture;
	constexpr std::size_t kBoxes = 1500;
	fixture.scratch.Put("groups/boxes.yaml", Boxes(kBoxes));
	Geometry::TerrainIndex index = Wide(1);
	index.clusters[0].groups = {"groups/boxes.yaml"};
	const entt::entity terrain = Scene::AddTerrain(fixture.scene, index, fixture.resources);
	const std::size_t far = Placed(fixture);
	const Test::LogCapture log{"terrain", Core::Severity::Error};
	const auto gone = [&]
	{
		Scene::StreamTerrain(fixture.scene, fixture.resources, kGone);
		return Placed(fixture) == far && Named(fixture) == 0;
	};
	const auto begun = [&] { return Placed(fixture) > far; };
	const auto named = [&] { return Named(fixture) > 0; };

	// As it is read, twice in turn, and as its entities and then what is on them are made.
	for (int visit = 0; visit < 2; ++visit)
	{
		Scene::StreamTerrain(fixture.scene, fixture.resources, kComing);
		CHECK(gone());
	}
	REQUIRE(StreamUntil(fixture, kComing, begun));
	CHECK(gone());
	REQUIRE(StreamUntil(fixture, kComing, named));
	CHECK_FALSE(Whole(fixture));
	CHECK(gone());
	REQUIRE(StreamUntil(fixture, kComing, [&] { return named() && Whole(fixture); }));
	CHECK(Named(fixture) == kBoxes + 2);
	CHECK(gone());

	// Its terrain gone while it comes, and all of the scene.
	REQUIRE(StreamUntil(fixture, kComing, begun));
	fixture.scene.DestroyTree(terrain);
	Scene::StreamTerrain(fixture.scene, fixture.resources, kComing);
	CHECK(Placed(fixture) == 0);
	Scene::AddTerrain(fixture.scene, index, fixture.resources);
	REQUIRE(StreamUntil(fixture, kComing, begun));
	fixture.scene.Clear();
	Scene::StreamTerrain(fixture.scene, fixture.resources, kComing);
	CHECK(Placed(fixture) == 0);
	CHECK(log.Records().empty());

	// And the scene itself, as the fixture goes.
	Scene::AddTerrain(fixture.scene, index, fixture.resources);
	Scene::StreamTerrain(fixture.scene, fixture.resources, kComing);
}


TEST_CASE("A cluster whose group is broken as it is read beside the frame keeps its far model")
{
	Fixture fixture;
	fixture.scratch.Put("groups/boxes.yaml", Boxes(3));
	fixture.scratch.Put("groups/broken.yaml", "version: 3\nentities: [");
	Geometry::TerrainIndex index = Wide(1);
	index.clusters[0].groups = {"groups/boxes.yaml", "groups/broken.yaml"};
	Scene::AddTerrain(fixture.scene, index, fixture.resources);
	const std::size_t far = Placed(fixture);
	const Test::LogCapture log{"terrain", Core::Severity::Error};
	REQUIRE(StreamUntil(fixture, kComing, [&] { return !log.Records().empty(); }));
	CHECK(log.Contains("groups/broken.yaml: its cluster is left as its far model"));
	CHECK(Placed(fixture) == far);
	Scene::StreamTerrain(fixture.scene, fixture.resources, {0.0, 0.0, 0.0});
	CHECK(fixture.Drawn() == 0);
	CHECK(log.Records().size() == 1);

	// Mended, it comes the next time the camera does.
	fixture.scratch.Put("groups/broken.yaml", Boxes(2));
	Scene::StreamTerrain(fixture.scene, fixture.resources, kGone);
	REQUIRE(StreamUntil(fixture, kComing, [&] { return Named(fixture) != 0 && Whole(fixture); }));
	CHECK(Named(fixture) == 9);
}
