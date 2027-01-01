#include <jettison/scene/Components.h>
#include <jettison/scene/Scene.h>
#include <jettison/scene/SceneSystems.h>

#include <doctest/doctest.h>

#include <sys/resource.h>

#include <algorithm>
#include <csignal>
#include <filesystem>
#include <numbers>
#include <string>

#include <jettison/animation/BlendSpace.h>
#include <jettison/animation/ClothFile.h>
#include <jettison/animation/Components.h>
#include <jettison/animation/ControlFile.h>
#include <jettison/animation/ControlRig.h>
#include <jettison/animation/Garments.h>
#include <jettison/animation/Playback.h>
#include <jettison/animation/RigLoader.h>
#include <jettison/core/File.h>
#include <jettison/core/Log.h>
#include <jettison/jobs/IoWorker.h>
#include <jettison/jobs/WorkerPool.h>
#include <jettison/resource/ResourceManager.h>
#include <jettison/serialise/Archive.h>
#include <jettison/test/Checks.h>
#include <jettison/test/LogCapture.h>
#include <jettison/test/Scratch.h>
#include <jettison/vfs/FileSystem.h>

#include "ControlRigFixture.h"

using namespace Jettison::Scene;

namespace
{
struct Scratch : Jettison::Test::Scratch
{
	Scratch() : Jettison::Test::Scratch{"scene-tests"}
	{
	}
};


// The face model and a control rig sidecar beside it, as the control rig tests share them.
void PutFaceModel(const Scratch &scratch)
{
	scratch.Put("models/face.gltf", Jettison::Animation::Fixture::ControlRigModel());
}


void PutRig(const Scratch &scratch, const char *name, float jawOpenDrop = 0.01f)
{
	scratch.Put(
	    std::filesystem::path{"models"} / name,
	    Jettison::Animation::Fixture::WriteControlRig(false, jawOpenDrop));
}


// A scene with no models: everything in it loads and saves without assets, which is what lets the
// round trip run without a resource manager.
constexpr const char *kSceneWithoutModels = R"(version: 3
entities:
  - id: root
    transform:
      translation: [0, 0, 0]
      rotation: [0, 0, 0]
      scale: [1, 1, 1]
  - id: camera
    camera:
      position: [2, 2, 2]
      rotation: [-0.6, 0, 0.8]
      fov: 45
      near: 0.1
      active: true
  - id: light
    transform:
      translation: [-2, 2.5, 1]
      rotation: [0, 0, 0]
      scale: [1, 1, 1]
    light:
      color: [1, 0.9, 0.8]
      lumens: 1800
      range: 12
      active: true
  - id: floodlight
    transform:
      translation: [0, 3, 0]
      rotation: [-1.5707963, 0, 0]
    light:
      type: spot
      color: [1, 1, 0.9]
      lumens: 40000
      range: 30
      innerConeAngle: 0.3
      outerConeAngle: 0.6
      active: true
      castsShadows: true
      size: 0.4
  - id: sky
    sky:
      seed: 9
      stars: 2500
      starLux: 0.025
      band:
        normal: [0, 0.8, 0.6]
        width: 0.3
        color: [0.1, 0.09, 0.08]
      nebula:
        color: [0.02, 0.01, 0.03]
        scale: 3
  - id: ring
    parent: root
    mesh:
      shape: ring
      color: [0.5, 0.5, 0.5]
      innerRadius: 0.6
      material: materials/panels.material.yaml
      emissiveScale: [1, 0.5, 0.25, 2]
  - id: spinner
    parent: root
    transform:
      translation: [1, 0, 0]
      rotation: [0, 0.3, 0]
      scale: [1, 1, 1]
    transformAnimation:
      axis: [0, 1, 0]
      speed: 0.785398163
)";


// One entity's block, refused for the reason named.
void CheckRefused(Scene &scene, const std::string &entity, const char *reason)
{
	CAPTURE(entity);
	CHECK_THROWS_WITH_AS(
	    scene.LoadText("version: 3\nentities:\n" + entity), doctest::Contains(reason),
	    std::runtime_error);
}
} // namespace


TEST_CASE(
    "Scene: each scene's contents, and each time they are replaced, have a generation of their own")
{
	Scene first;
	Scene second;
	CHECK(first.Generation() != second.Generation());
	const std::uint64_t before = first.Generation();
	first.Clear();
	CHECK(first.Generation() != before);
	CHECK(first.Generation() != second.Generation());
}


TEST_CASE("Scene: a saved scene loads back to the same file, with the frame loop's phase unsaved")
{
	Scene scene;
	scene.LoadText(kSceneWithoutModels);
	const std::string first = scene.SaveText();
	CHECK(first.find("rotation: [0, 0.3, 0]") != std::string::npos);
	CHECK(first.find("shape: ring") != std::string::npos);
	CHECK(first.find("innerRadius: 0.6") != std::string::npos);

	// A glow's scale is written where it is set, and nowhere it is left at its default.
	CHECK(first.find("emissiveScale: [1, 0.5, 0.25, 2]") != std::string::npos);
	CHECK(first.find("emissiveScale") == first.rfind("emissiveScale"));
	const entt::entity ring = FindById(scene.Registry(), "ring");
	CHECK(
	    scene.Registry().get<MeshComponent>(ring).emissiveScale == glm::vec4{1.0f, 0.5f, 0.25f, 2.0f});
	const auto skies = scene.Registry().view<const SkyComponent>();
	REQUIRE(skies.size() == 1);
	const auto &sky = skies.get<const SkyComponent>(skies.front());
	CHECK(sky.seed == 9u);
	CHECK(sky.stars == 2500.0f);
	CHECK(sky.bandNormal == glm::vec3{0.0f, 0.8f, 0.6f});
	CHECK(sky.nebulaScale == 3.0f);

	// Ten seconds of animation: the rotation's phase moves, and none of it may reach the file.
	const SceneUpdateSystem update;
	for (int frame = 0; frame < 100; ++frame)
		update.Update(scene.Registry(), 0.1f);
	CHECK(scene.SaveText() == first);

	// What the writer produced, the loader accepts, and writes back unchanged.
	scene.LoadText(first);
	CHECK(scene.SaveText() == first);
}


TEST_CASE("Scene: translations and the camera's position are doubles, in the file and in the world")
{
	Scene scene;
	scene.LoadText(R"(version: 3
entities:
  - id: planet
    transform:
      translation: [149600000000.125, 0, -3.5]
  - id: plate
    parent: planet
    transform:
      translation: [0.001, 0, 0]
  - id: camera
    camera:
      position: [149600000000.0625, 1, 2]
      active: true
)");
	SceneUpdateSystem{}.Update(scene.Registry(), 0.0f);
	const auto &registry = scene.Registry();
	for (const auto [entity, id, world] :
	     registry.view<const SceneEntityId, const WorldTransformComponent>().each())
	{
		if (id.value == "plate")
			CHECK(world.matrix[3].x == 149600000000.125 + 0.001);
	}

	Scene again;
	again.LoadText(scene.SaveText());
	const std::string saved = again.SaveText();
	CHECK(saved.find("149600000000.125") != std::string::npos);
	CHECK(saved.find("149600000000.0625") != std::string::npos);
}


TEST_CASE("Scene: world transforms composed on workers are the ones composed on one thread")
{
	// Children listed before their parents, and grandchildren, so the walk meets every order.
	std::string text = "version: 3\nentities:\n";
	for (int index = 0; index < 3000; ++index)
	{
		text += "  - id: e" + std::to_string(index) + "\n";
		if (index % 3 != 0)
			text += "    parent: e" + std::to_string(index % 3 == 1 ? index + 1 : index - 2) + "\n";
		text += "    transform:\n      translation: [" + std::to_string(index) + ", 1, 2]\n" +
		        "      rotation: [" + std::to_string(index * 0.01) + ", 0.5, 0.25]\n";
	}
	Scene alone;
	alone.LoadText(text);
	Scene shared;
	shared.LoadText(text);
	Jettison::Jobs::WorkerPool workers{4};
	SceneUpdateSystem{}.Update(alone.Registry(), 0.0f);
	SceneUpdateSystem{nullptr, &workers}.Update(shared.Registry(), 0.0f);
	for (int index = 0; index < 3000; ++index)
	{
		const std::string id = "e" + std::to_string(index);
		CAPTURE(id);
		CHECK(
		    alone.Registry().get<WorldTransformComponent>(FindById(alone.Registry(), id)).matrix ==
		    shared.Registry().get<WorldTransformComponent>(FindById(shared.Registry(), id)).matrix);
	}
}


TEST_CASE("Scene: an entity turned again is drawn turned again, as a scene loaded turned so is")
{
	constexpr const char *kTurned = R"(version: 3
entities:
  - id: rock
    transform:
      translation: [10, 20, 30]
      rotation: [0.5, 1, 1.5]
      scale: [2, 2, 2]
)";
	const auto worldOf = [](Scene &scene)
	{
		SceneUpdateSystem{}.Update(scene.Registry(), 0.0f);
		return scene.Registry().get<WorldTransformComponent>(FindById(scene.Registry(), "rock")).matrix;
	};
	Scene scene;
	scene.LoadText(kTurned);
	const glm::dmat4 first = worldOf(scene);
	CHECK(worldOf(scene) == first);

	// The turn is composed again from the new angles, to the bit what a scene loaded so composes.
	auto &transform = scene.Registry().get<TransformComponent>(FindById(scene.Registry(), "rock"));
	transform.rotation = {0.25f, -1.0f, 2.0f};
	const glm::dmat4 turned = worldOf(scene);
	CHECK(turned != first);
	Scene fresh;
	fresh.LoadText(kTurned);
	fresh.Registry().get<TransformComponent>(FindById(fresh.Registry(), "rock")).rotation = {
	    0.25f, -1.0f, 2.0f};
	CHECK(worldOf(fresh) == turned);
	CHECK(turned[3] == glm::dvec4{10.0, 20.0, 30.0, 1.0});
}


TEST_CASE("Scene: a save that cannot be written whole throws, and leaves the file it would replace")
{
	const Scratch scratch;
	const auto path = scratch.Path("scene.yaml");
	const auto read = [&path] { return Jettison::Core::ReadTextFile(path); };
	Scene scene;
	scene.LoadText(kSceneWithoutModels);
	scene.Save(path);
	const std::string before = read();
	REQUIRE(before.size() > 16);

	// A limit on a file's size under the scene's: the write is cut short, as on a full disk.
	rlimit old{};
	REQUIRE(getrlimit(RLIMIT_FSIZE, &old) == 0);
	rlimit limit = old;
	limit.rlim_cur = 16;
	const auto handler = std::signal(SIGXFSZ, SIG_IGN);
	REQUIRE(setrlimit(RLIMIT_FSIZE, &limit) == 0);
	bool threw = false;
	try
	{
		scene.Save(path);
	}
	catch (const std::runtime_error &)
	{
		threw = true;
	}
	setrlimit(RLIMIT_FSIZE, &old);
	std::signal(SIGXFSZ, handler);
	CHECK(threw);
	CHECK(read() == before);
}


TEST_CASE("Scene: a mod's patch beside a scene changes it, and a mod's whole scene replaces it")
{
	const Scratch scratch;
	scratch.Put("base/scene/main.yaml", R"(version: 3
entities:
  - id: light
    light:
      color: [1, 1, 1]
      lumens: 1800
      range: 12
      active: true
  - id: spinner
    transformAnimation:
      axis: [0, 1, 0]
      speed: 0.5
)");
	scratch.Put("base/scene/other.yaml", "version: 3\nentities: []\n");
	scratch.Put("mod/scene/other.yaml", "version: 3\nentities:\n  - id: only-in-the-mod\n");
	scratch.Put("mod/scene/main.patch.yaml", R"(version: 3
entities: !merge=id
  - id: light
    light:
      lumens: 9900
  - id: added
    transform:
      translation: [1, 2, 3]
)");
	scratch.Put("mod/scene/ghost.patch.yaml", "version: 3\nentities: []\n");
	scratch.Put("later/scene/main.patch.yaml", "version: 3\nentities: !remove=id [spinner]\n");

	Jettison::Vfs::FileSystem files;
	files.AddMount({"base", scratch.Path("base")});
	files.AddMount({"mod", scratch.Path("mod")});
	files.AddMount({"later", scratch.Path("later")});

	Scene scene;
	CHECK(scene.Load(files, "scene/main.yaml"));
	const std::string saved = scene.SaveText();
	CHECK(saved.find("lumens: 9900") != std::string::npos);
	CHECK(saved.find("id: added") != std::string::npos);
	CHECK(saved.find("id: spinner") == std::string::npos);

	// A whole file in a mod replaces the base's.
	CHECK(scene.Load(files, "scene/other.yaml"));
	CHECK(scene.SaveText().find("only-in-the-mod") != std::string::npos);

	// No scene is no change; a patch of nothing is refused, naming the scene and the patch.
	CHECK_FALSE(scene.Load(files, "scene/absent.yaml"));
	CHECK_THROWS_WITH_AS(
	    (void)scene.Load(files, "scene/ghost.yaml"),
	    doctest::Contains("scene/ghost.patch.yaml patches a file that no mount has"),
	    std::runtime_error);
}


TEST_CASE("Scene: a check tells each fault with the layer and the line that made it, and loads nothing")
{
	const Scratch scratch;
	scratch.Put("base/scene/main.yaml", "version: 3\nentities:\n  - id: post\n  - id: lamp\n");
	scratch.Put("mod/scene/main.patch.yaml", R"(version: 3
entities: !merge=id
  - id: lamp
    parent: lamp
  - id: post
    mesh: {}
)");
	Jettison::Vfs::FileSystem files;
	files.AddMount({"base", scratch.Path("base")});
	files.AddMount({"mod", scratch.Path("mod")});
	const auto patched = files.ReadPatched("scene/main.yaml");
	REQUIRE(patched);
	std::vector<std::string> told;
	Scene::Check(
	    Jettison::Serialise::LayersOf(*patched), files,
	    [&told](const std::string &fault) { told.push_back(fault); });
	REQUIRE(told.size() == 2);
	for (const auto &[line, fault] : {std::pair{"(line 3)", "'lamp'"}, {"(line 5)", "post"}})
	{
		CAPTURE(fault);
		CHECK(
		    std::ranges::any_of(
		        told,
		        [&](const std::string &text)
		        {
			        return Jettison::Test::Contains(text, "scene/main.patch.yaml") &&
			               Jettison::Test::Contains(text, line) &&
			               Jettison::Test::Contains(text, fault);
		        }));
	}
}


TEST_CASE("Scene: a parent cycle, a patch's or a game's, is refused before it is loaded or saved")
{
	const Scratch scratch;
	scratch.Put(
	    "base/scene/main.yaml", "version: 3\nentities:\n  - id: base\n  - id: arm\n    parent: base\n");
	scratch.Put(
	    "mod/scene/main.patch.yaml",
	    "version: 3\nentities: !merge=id\n  - id: base\n    parent: arm\n");
	Jettison::Vfs::FileSystem files;
	files.AddMount({"base", scratch.Path("base")});
	files.AddMount({"mod", scratch.Path("mod")});
	Scene layered;
	CHECK_THROWS_WITH_AS(
	    (void)layered.Load(files, "scene/main.yaml"), doctest::Contains("base -> arm -> base"),
	    std::runtime_error);

	// A game's parent set at run time is refused by the writer, as the loader would refuse its file.
	Scene scene;
	scene.LoadText("version: 3\nentities:\n  - id: base\n  - id: arm\n    parent: base\n");
	auto &registry = scene.Registry();
	registry.emplace<ParentComponent>(FindById(registry, "base"), FindById(registry, "arm"));
	CHECK_THROWS_WITH_AS((void)scene.SaveText(), doctest::Contains("parent cycle"), std::runtime_error);
}


TEST_CASE("Scene: a file of another version, or with a field the scene does not save, is refused")
{
	Scene scene;
	CHECK_THROWS_WITH_AS(
	    scene.LoadText("version: 1\nentities: []\n"), doctest::Contains("version 1"),
	    Jettison::Serialise::FormatVersionError);

	// A far plane and an ambient colour were retired before version 2; now they are fields like any
	// the scene does not know, named with the line they are on.
	CHECK_THROWS_WITH_AS(
	    scene.LoadText("version: 3\nentities:\n  - id: camera\n    camera:\n      far: 10\n"),
	    doctest::Contains(
	        "Scene.entities[0].camera.far: 'Scene.Camera' has no saved field 'far' (line 5)"),
	    Jettison::Serialise::FormatError);
	CHECK_THROWS_WITH_AS(
	    scene.LoadText(
	        "version: 3\nentities:\n  - id: m\n    animation:\n      clip: Walk\n      time: 3\n"),
	    doctest::Contains("no saved field 'time'"), Jettison::Serialise::FormatError);

	// A file on disk is named in its error.
	const Scratch scratch;
	const auto path = scratch.Put("scene.yaml", "version: 3\nentities: 3\n");
	CHECK_THROWS_WITH_AS(scene.Load(path), doctest::Contains(path.string()), std::runtime_error);

	// One that is gone leaves the scene empty, as one that does not parse does.
	scene.LoadText("version: 3\nentities:\n  - id: pad\n");
	CHECK_FALSE(scene.Registry().view<entt::entity>().empty());
	const auto gone = scratch.Path("gone.yaml");
	CHECK_THROWS_WITH_AS(scene.Load(gone), doctest::Contains(gone.string()), std::runtime_error);
	CHECK(scene.Registry().view<entt::entity>().empty());
	std::filesystem::remove(path);
}


TEST_CASE("Scene: bodies, a sun and an orbit camera load and save as authored")
{
	Scene scene;
	scene.LoadText(R"(version: 3
entities:
  - id: star
    body:
      body: Sun
    sun:
      color: [1, 0.9, 0.8]
      lux: 1500
  - id: station
    body:
      body: Dock
  - id: camera
    camera:
      fov: 50
      near: 0.5
      active: true
      flares: 0.25
      orbit:
        target: station
        distance: 150
        yaw: 0.5
        pitch: 0.25
        minDistance: 20
)");
	const auto &registry = scene.Registry();
	CHECK(registry.view<const BodyComponent>().size() == 2);
	CHECK(registry.view<const SunComponent>().size() == 1);
	for (const auto [entity, orbit] : registry.view<const OrbitCameraComponent>().each())
	{
		CHECK(orbit.distance == 150.0);
		CHECK(registry.get<SceneEntityId>(orbit.target).value == "station");
	}

	// A placement and a camera pose are runtime state: neither reaches the file.
	for (const entt::entity entity : registry.view<const BodyComponent>())
		scene.Registry().emplace<PlacementComponent>(entity, glm::dvec3{1.0e11, 2.0, 3.0});
	UpdateOrbitCameras(scene.Registry(), 0.1);
	const std::string first = scene.SaveText();
	scene.LoadText(first);
	CHECK(scene.SaveText() == first);
	CHECK(registry.get<CameraComponent>(ActiveCamera(registry)).flares == 0.25f);
	CHECK(first.find("body: Dock") != std::string::npos);
	CHECK(first.find("1e+11") == std::string::npos);
	CHECK(first.find("100000000000") == std::string::npos);
}


TEST_CASE("Scene: references, paths, cameras and meshes are checked as the file loads")
{
	Scene scene;
	CheckRefused(
	    scene, "  - id: c\n    camera:\n      orbit:\n        target: nobody\n",
	    "orbit target 'nobody'");
	CheckRefused(scene, "  - id: a\n    parent: a\n", "Invalid parent 'a'");
	CheckRefused(scene, "  - id: a\n  - id: a\n", "unique");
	CheckRefused(scene, "  - id: c\n    camera:\n      fov: 180\n", "above 0 to below 180");
	CheckRefused(scene, "  - id: c\n    camera:\n      flares: 2\n", "from 0 to 1");
	CheckRefused(
	    scene, "  - id: a\n    camera: {}\n  - id: b\n    camera: {}\n", "only one active camera");
	CheckRefused(scene, "  - id: m\n    mesh: {}\n", "a model or a shape, not both");
	CheckRefused(scene, "  - id: m\n    mesh:\n      model: ../models/arm.glb\n", "not a virtual path");
	CheckRefused(
	    scene, "  - id: m\n    mesh:\n      shape: box\n      innerRadius: 0.5\n", "for a ring");
	CheckRefused(
	    scene, "  - id: m\n    mesh:\n      shape: box\n      emissiveScale: [1, 1, 1, -1]\n",
	    "emissiveScale: -1 is out of its limits: 0 or more");
	CheckRefused(
	    scene, "  - id: m\n    mesh:\n      model: models/arm.glb\n      color: [1, 0, 0]\n",
	    "color is for a shape");
	CheckRefused(
	    scene, "  - id: m\n    mesh:\n      shape: box\n    animation:\n      clip: Walk\n",
	    "needs a model");
	CheckRefused(
	    scene, "  - id: m\n    transformAnimation:\n      axis: [0, 0, 0]\n", "cannot be zero");
	CheckRefused(
	    scene, "  - id: m\n    mesh:\n      shape: box\n    control: animations/a.control.yaml\n",
	    "control needs a model");
	CheckRefused(
	    scene, "  - id: m\n    mesh:\n      shape: box\n    control: ../a.control.yaml\n",
	    "a control file '../a.control.yaml', which is not a virtual path");

	// A model's rig loads through the resource manager, which this scene was not given.
	CheckRefused(scene, "  - id: m\n    mesh:\n      model: models/arm.glb\n", "resource manager");
	CHECK_THROWS_WITH_AS(
	    scene.LoadText("version: 3\nentities:\n  - id: m\n    mesh:\n      shape: pyramid\n"),
	    doctest::Contains("'pyramid' is not a 'Scene.Shape'"), Jettison::Serialise::FormatError);
}


TEST_CASE(
    "Scene: every shape a file can name reads back as itself, by the name the renderer keys it on")
{
	Scene scene;
	for (const Shape shape :
	     {Shape::Sphere, Shape::Box, Shape::IcoSphere, Shape::CubeSphere, Shape::Ring, Shape::Cylinder})
	{
		CAPTURE(ShapeName(shape));
		scene.LoadText(
		    "version: 3\nentities:\n  - id: m\n    mesh:\n      shape: " +
		    std::string{ShapeName(shape)} + "\n");
		const auto meshes = scene.Registry().view<const MeshComponent>();
		REQUIRE(meshes.size() == 1);
		CHECK(meshes.get<const MeshComponent>(meshes.front()).shape == shape);
	}
}


TEST_CASE("Scene: lights are points or spots with a range, and as many as the scene has")
{
	Scene scene;
	scene.LoadText(kSceneWithoutModels);
	int points = 0;
	int spots = 0;
	for (const auto [entity, light] : scene.Registry().view<const LightComponent>().each())
	{
		if (light.type == LightType::Spot)
		{
			++spots;
			CHECK(light.range == 30.0f);
			CHECK(light.innerConeAngle == 0.3f);
			CHECK(light.outerConeAngle == 0.6f);
			CHECK(light.castsShadows);
			CHECK(light.size == 0.4f);
		}
		else
		{
			++points;
			CHECK(light.range == 12.0f);
			CHECK_FALSE(light.castsShadows);
			CHECK(light.size == 0.0f);
		}
	}
	CHECK(points == 1);
	CHECK(spots == 1);
	CHECK(scene.SaveText().find("castsShadows: true") != std::string::npos);

	const auto refuses = [&](const std::string &light, const char *reason)
	{ CheckRefused(scene, "  - id: l\n    light:\n" + light, reason); };
	refuses("      lumens: 4000\n", "needs a range");
	refuses("      range: 0\n", "light.range: 0 is out of its limits: above 0 (line 5)");
	refuses("      range: 5\n      size: -0.1\n", "0 or more");
	refuses("      range: 5\n      outerConeAngle: 0.5\n", "only a spot");
	refuses(
	    "      type: spot\n      range: 5\n      innerConeAngle: 0.5\n      outerConeAngle: 0.5\n",
	    "innerConeAngle < outerConeAngle");
	refuses("      type: spot\n      range: 5\n      outerConeAngle: 2\n", "from 0 to 1.57");
	CHECK_THROWS_WITH_AS(
	    scene.LoadText("version: 3\nentities:\n  - id: l\n    light:\n      type: area\n"),
	    doctest::Contains("'area' is not a 'Scene.LightType'"), Jettison::Serialise::FormatError);
}


TEST_CASE(
    "Scene: a light's shape, profile and pattern are saved as they were read, with a fitting's own "
    "sides")
{
	Scene scene;
	scene.LoadText(
	    "version: 3\nentities:\n"
	    "  - id: tube\n    light: {shape: tube, range: 5}\n"
	    "  - id: panel\n    light: {shape: panel, length: 0.6, width: 0.6, range: 5}\n"
	    "  - id: ball\n    light: {shape: ball, size: 0.3, range: 5, profile: textures/a.ktx2}\n"
	    "  - id: spot\n    light: {type: spot, range: 5, pattern: textures/b-mask.ktx2}\n");
	const std::string saved = scene.SaveText();
	scene.LoadText(saved);
	CHECK(scene.SaveText() == saved);
	const auto light = [&](const char *id) -> const LightComponent &
	{ return scene.Registry().get<LightComponent>(FindById(scene.Registry(), id)); };
	CHECK(light("tube").shape == LightShape::Tube);
	CHECK(light("tube").size == kTubeSize);
	CHECK(light("tube").length == kFittingLength);
	CHECK(light("panel").shape == LightShape::Panel);
	CHECK(light("panel").width == 0.6f);
	CHECK(light("ball").size == 0.3f);
	CHECK(light("ball").profile == "textures/a.ktx2");
	CHECK_FALSE(light("spot").shape);
	CHECK(light("spot").pattern == "textures/b-mask.ktx2");

	const auto refuses = [&](const std::string &light, const char *reason)
	{ CheckRefused(scene, "  - id: l\n    light: {range: 5, " + light + "}\n", reason); };
	refuses("length: 1", "a side its shape has not");
	refuses("shape: tube, width: 1", "a side its shape has not");
	refuses("shape: panel, size: 1", "a side its shape has not");
	refuses("shape: panel, width: 0", "above 0");
	refuses("shape: tube, type: spot", "no tube or panel");
	refuses("shape: tube, profile: textures/a.ktx2", "has a profile");
	refuses("pattern: textures/b.ktx2", "only a spot throws");
	refuses("type: spot, pattern: textures/b.ktx2, outerConeAngle: 1.5", "at most");
	refuses("profile: /a.ktx2", "not a virtual path");
}


TEST_CASE(
    "Scene: a room is a box and the name of its sound, a door a box, and each is saved as it was read")
{
	Scene scene;
	scene.LoadText(
	    "version: 3\nentities:\n  - id: hangar\n    transform:\n      scale: [20, 5, 10]\n"
	    "    room: {sound: station.hangar, edge: 2.5, mouths: [+z, -x]}\n"
	    "  - id: hatch\n    door: {open: 0.25}\n  - id: gap\n    door: {}\n");
	const std::string saved = scene.SaveText();
	scene.LoadText(saved);
	const auto &room = scene.Registry().get<RoomComponent>(FindById(scene.Registry(), "hangar"));
	CHECK(room.sound == "station.hangar");
	CHECK(room.edge == 2.5f);
	CHECK(room.mouths == std::vector<std::string>{"+z", "-x"});
	const auto open = [&](const char *id)
	{ return scene.Registry().get<DoorComponent>(FindById(scene.Registry(), id)).open; };
	CHECK(open("hatch") == 0.25f);
	CHECK(open("gap") == 1.0f);
	CHECK(scene.SaveText() == saved);

	const auto refuses = [&](const std::string &entity, const char *reason)
	{ CheckRefused(scene, "  - id: r\n" + entity, reason); };
	refuses("    room: {edge: 1}\n", "names no sound");
	refuses("    room: {sound: hangar.}\n", "names no sound");
	refuses("    room: {sound: hangar, edge: -1}\n", "0 or more");
	refuses("    room: {sound: hangar, edge: .nan}\n", "0 or more");
	refuses("    transform: {scale: [1, 0, 1]}\n    room: {sound: hangar}\n", "has no size");
	refuses("    room: {sound: hangar, mouths: [z]}\n", "no side of its box");
	refuses("    room: {sound: hangar, mouths: [+w]}\n", "no side of its box");
	refuses("    door: {open: 1.5}\n", "from 0 to 1");
	refuses("    door: {open: .nan}\n", "from 0 to 1");
	refuses("    transform: {scale: [1, 0, 1]}\n    door: {}\n", "has no size");
	refuses("    transform: {scale: [1, .inf, 1]}\n    room: {sound: hangar}\n", "has no size");
}


TEST_CASE(
    "Scene: a volume of probes is a box and the spacing between them, and is saved as it was read")
{
	Scene scene;
	scene.LoadText(
	    "version: 3\nentities:\n  - id: hall\n    transform:\n      scale: [20, 5, 10]\n"
	    "    probes: {spacing: 0.75, margin: 0}\n  - id: cabin\n    probes: {}\n");
	const std::string saved = scene.SaveText();
	scene.LoadText(saved);
	const auto probes = [&](const char *id)
	{ return scene.Registry().get<ProbeVolumeComponent>(FindById(scene.Registry(), id)); };
	CHECK(probes("hall").spacing == 0.75f);
	CHECK(probes("hall").margin == 0.0f);
	CHECK(probes("cabin").spacing == ProbeVolumeComponent{}.spacing);
	CHECK(scene.SaveText() == saved);

	const auto refuses = [&](const std::string &entity, const char *reason)
	{ CheckRefused(scene, "  - id: r\n" + entity, reason); };
	refuses("    probes: {spacing: 0}\n", "above 0");
	refuses("    probes: {spacing: .nan}\n", "above 0");
	refuses("    probes: {margin: -0.1}\n", "0 or more");
	refuses("    transform: {scale: [1, 0, 1]}\n    probes: {}\n", "have no size");
}


TEST_CASE("Scene: it has one air at most, saved as it was read, and none is a vacuum's")
{
	Scene scene;
	scene.LoadText("version: 3\nentities:\n  - id: sun\n    air: {celsius: -5, humidity: 0.25}\n");
	const std::string saved = scene.SaveText();
	scene.LoadText(saved);
	const auto airs = scene.Registry().view<const AirComponent>();
	REQUIRE(airs.size() == 1);
	const auto &air = airs.get<const AirComponent>(airs.front());
	CHECK(air.celsius == -5.0f);
	CHECK(air.humidity == 0.25f);
	CHECK(air.kilopascals == 101.325f);
	CHECK(scene.SaveText() == saved);

	const auto refuses = [&](const std::string &entity, const char *reason)
	{ CheckRefused(scene, "  - id: a\n" + entity, reason); };
	refuses("    air: {celsius: .nan}\n", "from -100 to 100");
	refuses("    air: {humidity: 50}\n", "from 0 to 1");
	refuses("    air: {kilopascals: 0}\n", "above 0 to 1000");
	refuses("    air: {}\n  - id: b\n    air: {}\n", "only one air");
}


TEST_CASE("Scene: an entity is a structure by the name of its sound, saved as it was read")
{
	Scene scene;
	scene.LoadText("version: 3\nentities:\n  - id: lift\n    structure: steel-frame\n");
	const std::string saved = scene.SaveText();
	scene.LoadText(saved);
	const auto structures = scene.Registry().view<const StructureComponent>();
	REQUIRE(structures.size() == 1);
	CHECK(structures.get<const StructureComponent>(structures.front()).sound == "steel-frame");
	CHECK(scene.SaveText() == saved);

	CheckRefused(scene, "  - id: a\n    structure: ''\n", "of no sound");
}


TEST_CASE("Scene: it names one set of sound ranks at most, saved as it was read")
{
	Scene scene;
	scene.LoadText("version: 3\nentities:\n  - id: level\n    soundRanks: battle\n");
	const std::string saved = scene.SaveText();
	scene.LoadText(saved);
	const auto ranks = scene.Registry().view<const SoundRanksComponent>();
	REQUIRE(ranks.size() == 1);
	CHECK(ranks.get<const SoundRanksComponent>(ranks.front()).set == "battle");
	CHECK(scene.SaveText() == saved);

	CheckRefused(scene, "  - id: a\n    soundRanks: ''\n", "names no set");
	CheckRefused(
	    scene, "  - id: a\n    soundRanks: tight\n  - id: b\n    soundRanks: battle\n", "only one set");
}


TEST_CASE("Scene: a light's lumens can move with time, and is saved with its wave")
{
	const std::string text = "version: 3\nentities:\n"
	                         "  - id: beacon\n    light:\n      lumens: 4000\n      range: 6\n"
	                         "      animation:\n        wave: Square\n        period: 1.2\n"
	                         "        phase: 0.25\n        from: 0.1\n        to: 1\n";
	Scene scene;
	scene.LoadText(text);
	const auto lights = scene.Registry().view<const LightComponent>();
	REQUIRE(lights.size() == 1);
	const LightComponent &light = lights.get<const LightComponent>(lights.front());
	REQUIRE(light.animation);
	CHECK(light.animation->wave == Jettison::Math::Wave::Square);
	CHECK(light.animation->period == 1.2);

	// A quarter of a cycle in, the square is low until halfway, then high; a whole cycle on, the same.
	CHECK(LightLumensAt(light, 0.0) == doctest::Approx(400.0f));
	CHECK(LightLumensAt(light, 0.4) == doctest::Approx(4000.0f));
	CHECK(LightLumensAt(light, 0.4 + 1.2 * 3.0) == doctest::Approx(4000.0f));

	// A light without one shines as it is at any time.
	CHECK(LightLumensAt(LightComponent{}, 12.5) == LightComponent{}.lumens);

	Scene again;
	again.LoadText(scene.SaveText());
	CHECK(again.SaveText() == scene.SaveText());

	const auto refuses = [&](const std::string &animation, const char *reason)
	{
		CheckRefused(
		    scene, "  - id: l\n    light:\n      range: 5\n      animation:\n" + animation, reason);
	};
	refuses("        period: 0\n", "above 0");
	refuses("        from: -1\n", "0 or more");
}


TEST_CASE("Scene: a lamp that names a flame takes its mean colour, and is saved with the name")
{
	const Scratch scratch;
	scratch.Put(
	    "content/materials/green.material.yaml",
	    "version: 1\nprogram: particle\nheat:\n  - {at: 0, color: [0, 1, 0.5], nits: 100}\n");
	scratch.Put("content/materials/cold.material.yaml", "version: 1\nprogram: particle\n");
	Jettison::Vfs::FileSystem assets;
	assets.AddMount({"base", scratch.Path("content")});
	Jettison::Jobs::IoWorker worker;
	Jettison::Resource::ResourceManager resources{
	    assets, worker, {.hotReload = false, .pollInterval = {}}};
	Scene scene{&resources};
	const auto lamp = [](const std::string &light)
	{ return "version: 3\nentities:\n  - id: lamp\n    light:\n      range: 4\n" + light; };

	scene.LoadText(lamp("      flame: materials/green.material.yaml\n"));
	const auto lights = scene.Registry().view<const LightComponent>();
	const glm::vec3 color = lights.get<const LightComponent>(lights.front()).color;
	CHECK(color.r == 0.0f);
	CHECK(color.g == 1.0f);
	CHECK(color.b == doctest::Approx(0.5f));
	const std::string saved = scene.SaveText();
	CHECK(saved.find("flame: materials/green.material.yaml") != std::string::npos);
	CHECK(saved.find("color:") == std::string::npos);
	scene.LoadText(saved);
	CHECK(scene.SaveText() == saved);

	const auto refuses = [&](const std::string &light, const char *reason)
	{ CHECK_THROWS_WITH(scene.LoadText(lamp(light)), doctest::Contains(reason)); };
	refuses(
	    "      flame: materials/green.material.yaml\n      color: [1, 0, 0]\n", "a color and a flame");
	refuses("      flame: materials/cold.material.yaml\n", "has no heat");
	refuses("      flame: materials/none.material.yaml\n", "is in no mount");
	Scene bare;
	CHECK_THROWS_WITH(
	    bare.LoadText(lamp("      flame: materials/green.material.yaml\n")),
	    doctest::Contains("resource manager"));
}


TEST_CASE(
    "Scene: a light flickers and has a sound, a mesh glows with it, and each is saved and checked")
{
	Scene scene;
	scene.LoadText(R"(version: 3
entities:
  - id: lamp
    light:
      lumens: 1000
      range: 6
      sound: tube
      animation: {flicker: {kind: fault, seed: 7, start: 2}}
  - id: glass
    mesh: {shape: box, glowsWith: lamp}
  - id: flames
    particles: {rate: 2, glowsWith: lamp}
)");
	auto &registry = scene.Registry();
	const entt::entity lamp = registry.view<const LightComponent>().front();
	const LightComponent &light = registry.get<LightComponent>(lamp);
	CHECK(light.sound == "tube");
	REQUIRE(light.animation);
	REQUIRE(light.animation->flicker);
	CHECK(light.animation->flicker->kind == Jettison::Math::FlickerKind::Fault);
	CHECK(light.animation->flicker->seed == 7);
	for (const double time : {0.0, 3.3, 9.1})
		CHECK(
		    LightLumensAt(light, time) ==
		    1000.0f * Jettison::Math::EvaluateFlicker(*light.animation->flicker, time));
	CHECK(registry.get<MeshComponent>(registry.view<const MeshComponent>().front()).glowsWith == lamp);
	const entt::entity flames = registry.view<const ParticleEmitterComponent>().front();
	CHECK(registry.get<ParticleEmitterComponent>(flames).glowsWith == lamp);
	const std::string saved = scene.SaveText();
	const std::size_t glows = saved.find("glowsWith: lamp");
	REQUIRE(glows != std::string::npos);
	CHECK(saved.find("glowsWith: lamp", glows + 1) != std::string::npos);
	Scene again;
	again.LoadText(saved);
	CHECK(again.SaveText() == saved);

	// A sequence's level is over the scene's: lit though it is off, by its share, in its colour.
	const LightLevelComponent level{0.5f, glm::vec3{1.0f, 0.0f, 0.0f}, {}};
	LightComponent dark;
	dark.active = false;
	CHECK(LightOutputAt(dark, nullptr, {}).share == 0.0f);
	CHECK(LightOutputAt(dark, &level, {}).share == 0.5f);
	CHECK(LightOutputAt(dark, &level, {}).color == glm::vec3{1.0f, 0.0f, 0.0f});

	CheckRefused(
	    scene, "  - id: a\n    mesh: {shape: box, glowsWith: b}\n", "Entity 'a' glows with 'b'");
	CheckRefused(
	    scene, "  - id: a\n    particles: {rate: 2, glowsWith: b}\n", "Entity 'a' glows with 'b'");
	CheckRefused(
	    scene, "  - id: a\n    light: {range: 5, sound: a..b}\n", "has a sound that is no name");
	CheckRefused(
	    scene, "  - id: a\n    light: {range: 5, animation: {flicker: {kind: tube, strikes: -1}}}\n",
	    "strikes");
}


TEST_CASE("Scene: outlines and masks load as given, are saved, and are checked")
{
	const std::string text =
	    "version: 3\nentities:\n"
	    "  - id: crate\n    outline:\n      style: selected\n      color: [1, 0.5, 0, 2]\n"
	    "  - id: pod\n    outline:\n      style: targeted\n      width: 14\n"
	    "  - id: display\n    mask:\n      unprocessed: true\n      game: 21\n"
	    "  - id: seat\n    mask:\n      cockpit: true\n";
	Scene scene;
	scene.LoadText(text);
	auto &registry = scene.Registry();
	int selected = 0;
	int targeted = 0;
	for (const auto [entity, outline] : registry.view<const OutlineComponent>().each())
	{
		if (outline.style == OutlineStyle::Selected)
		{
			++selected;
			CHECK(outline.color == glm::vec4{1.0f, 0.5f, 0.0f, 2.0f});
		}
		else
		{
			++targeted;
			CHECK(outline.width == 14.0f);
		}
	}
	CHECK(selected == 1);
	CHECK(targeted == 1);
	int unprocessed = 0;
	int cockpits = 0;
	for (const auto [entity, mask] : registry.view<const MaskComponent>().each())
	{
		if (mask.unprocessed)
		{
			++unprocessed;
			CHECK(mask.game == 21);
		}
		cockpits += mask.cockpit ? 1 : 0;
	}
	CHECK(unprocessed == 1);
	CHECK(cockpits == 1);

	Scene again;
	again.LoadText(scene.SaveText());
	CHECK(again.SaveText() == scene.SaveText());

	CheckRefused(scene, "  - id: o\n    outline:\n      width: 40\n", "from 1 to 24");
	CheckRefused(scene, "  - id: o\n    outline:\n      color: [1, -1, 0, 1]\n", "0 or more");
	CheckRefused(scene, "  - id: m\n    mask:\n      game: 32\n", "from 0 to 31");
}


TEST_CASE("Scene: a scene has one sky, with a band and a nebula it can draw")
{
	Scene scene;
	CheckRefused(scene, "  - id: a\n    sky: {}\n  - id: b\n    sky: {}\n", "only one sky");
	CheckRefused(scene, "  - id: a\n    sky:\n      band:\n        width: 0\n", "above 0");
	CheckRefused(
	    scene, "  - id: a\n    sky:\n      band:\n        normal: [0, 0, 0]\n", "cannot be zero");
	CheckRefused(scene, "  - id: a\n    sky:\n      stars: -1\n", "0 or more");
}


TEST_CASE("Scene: a haze is saved and loaded, one a scene, of a density and a height it can have")
{
	Scene scene;
	scene.LoadText(
	    "version: 3\nentities:\n  - id: mist\n    haze:\n      color: [90, 100, 120]\n"
	    "      density: 0.02\n      height: 6\n      albedo: [0.9, 0.8, 0.7]\n      boxed: true\n");
	const std::string saved = scene.SaveText();
	scene.LoadText(saved);
	CHECK(scene.SaveText() == saved);
	const auto hazes = scene.Registry().view<const HazeComponent>();
	REQUIRE(hazes.size() == 1);
	CHECK(
	    hazes.get<const HazeComponent>(hazes.front()) == HazeComponent{
	                                                         .color = {90.0f, 100.0f, 120.0f},
	                                                         .density = 0.02f,
	                                                         .height = 6.0f,
	                                                         .albedo = {0.9f, 0.8f, 0.7f},
	                                                         .boxed = true});

	CheckRefused(scene, "  - id: a\n    haze: {}\n  - id: b\n    haze: {}\n", "only one haze");
	CheckRefused(scene, "  - id: a\n    haze: {density: -1}\n", "0 or more");
	CheckRefused(scene, "  - id: a\n    haze: {height: .inf}\n", "0 or more");
	CheckRefused(scene, "  - id: a\n    haze: {color: [1, -1, 1]}\n", "0 or more");
	CheckRefused(scene, "  - id: a\n    haze: {albedo: [1, 1.5, 1]}\n", "from 0 to 1");
	CheckRefused(scene, "  - id: a\n    light: {range: 5, haze: 16.5}\n", "from 0 to 16");
	CheckRefused(scene, "  - id: a\n    sun: {haze: -1}\n", "from 0 to 16");
}


TEST_CASE(
    "Scene: fog is saved and loaded, many a scene, and its density goes by its animation and level")
{
	Scene scene;
	scene.LoadText(
	    "version: 3\nentities:\n  - id: leak\n    fog: {shape: ball, density: 2, drift: [0, 0.3, 0]}\n"
	    "  - id: mist\n    transform: {scale: [3, 0.3, 4]}\n    fog:\n      color: [9, 10, 12]\n"
	    "      density: 0.4\n      albedo: [0.9, 0.8, 0.7]\n      edge: [0, 0.9, 0]\n"
	    "      edgeOpposite: [0, 0, 0]\n      noise: 0.6\n      noiseSize: 1.5\n"
	    "      animation: {wave: Square, period: 4, from: 0.25, to: 1}\n");
	const std::string saved = scene.SaveText();
	scene.LoadText(saved);
	CHECK(scene.SaveText() == saved);
	CHECK(scene.Registry().view<const FogComponent>().size() == 2);
	for (const auto [entity, fog] : scene.Registry().view<const FogComponent>().each())
	{
		if (fog.shape == FogShape::Ball)
		{
			CHECK(!fog.edge);
			CHECK(fog.drift == glm::vec3{0.0f, 0.3f, 0.0f});
			const FogLevelComponent half{0.5f};
			CHECK(FogDensityAt(fog, &half, {}) == 1.0f);
			continue;
		}
		CHECK(fog.edge == glm::vec3{0.0f, 0.9f, 0.0f});
		CHECK(fog.edgeOpposite == glm::vec3{0.0f});
		CHECK(FogDensityAt(fog, nullptr, {1.0}) != FogDensityAt(fog, nullptr, {3.0}));
	}

	CheckRefused(scene, "  - id: a\n    fog: {density: -1}\n", "0 or more");
	CheckRefused(scene, "  - id: a\n    fog: {color: [1, .nan, 1]}\n", "0 or more");
	CheckRefused(scene, "  - id: a\n    fog: {noise: 1.5}\n", "from 0 to 1");
	CheckRefused(scene, "  - id: a\n    fog: {edge: [0, 2, 0]}\n", "from 0 to 1");
	CheckRefused(scene, "  - id: a\n    fog: {shape: ball, edge: [0, 0, 0]}\n", "no edge to give");
	CheckRefused(scene, "  - id: a\n    fog: {noiseSize: 0}\n", "above 0");
	CheckRefused(scene, "  - id: a\n    fog: {drift: [.inf, 0, 0]}\n", "finite");
	CheckRefused(scene, "  - id: a\n    fog: {animation: {period: 0}}\n", "above 0");
	CheckRefused(scene, "  - id: a\n    transform: {scale: [1, 0, 1]}\n    fog: {}\n", "has no size");
}


TEST_CASE("Scene: an exposure is saved and loaded, one a scene, and adapts between values it starts in")
{
	Scene scene;
	const std::string text = "version: 3\nentities:\n  - id: light\n    exposure:\n";
	scene.LoadText(text + "      value: 11.5\n      least: 8\n      most: 15\n");
	const std::string saved = scene.SaveText();
	scene.LoadText(saved);
	CHECK(scene.SaveText() == saved);
	const auto exposures = scene.Registry().view<const ExposureComponent>();
	REQUIRE(exposures.size() == 1);
	CHECK(
	    exposures.get<const ExposureComponent>(exposures.front()) ==
	    ExposureComponent{.value = 11.5f, .least = 8.0f, .most = 15.0f});

	const auto refuses = [&](const std::string &fields, const char *reason)
	{ CheckRefused(scene, "  - id: a\n    exposure:\n" + fields, reason); };
	refuses("      value: 40\n", "from -10 to 24");
	refuses("      value: 5\n      least: 9\n      most: 8\n", "from a least value to a most");
	refuses("      value: 5\n      least: 8\n      most: 9\n", "starts between");
	refuses("      value: 5\n  - id: b\n    exposure:\n      value: 5\n", "only one exposure");
}


TEST_CASE("Scene: a spot's light is spread over its cone, as far as its falloff leaves it")
{
	const float turn = 2.0f * std::numbers::pi_v<float>;
	CHECK(LightSolidAngle(LightComponent{}) == doctest::Approx(2.0f * turn));
	LightComponent spot;
	spot.type = LightType::Spot;
	spot.outerConeAngle = turn / 4.0f;
	spot.innerConeAngle = turn / 4.0f;
	CHECK(LightSolidAngle(spot) == doctest::Approx(turn));
	spot.innerConeAngle = 0.0f;
	CHECK(LightSolidAngle(spot) == doctest::Approx(turn / 3.0f));
}


TEST_CASE("Scene: a colour grade's blend is saved and loaded, from no time, and never a negative one")
{
	Scene scene;
	scene.LoadText(R"(version: 3
entities:
  - id: cam
    grade:
      lut: grades/cold-light.cube
      strength: 0.5
      blend: 2.5
)");
	const auto grades = scene.Registry().view<const ColourGradeComponent>();
	REQUIRE(grades.size() == 1);
	const auto &grade = grades.get<const ColourGradeComponent>(grades.front());
	CHECK(grade.lut == "grades/cold-light.cube");
	CHECK(grade.strength == 0.5f);
	CHECK(grade.blend == 2.5f);
	const std::string saved = scene.SaveText();
	CHECK(saved.find("blend: 2.5") != std::string::npos);
	scene.LoadText(saved);
	CHECK(scene.SaveText() == saved);

	// Left out, the grade changes at once.
	scene.LoadText("version: 3\nentities:\n  - id: cam\n    grade: {lut: grades/a.cube}\n");
	const auto again = scene.Registry().view<const ColourGradeComponent>();
	CHECK(again.get<const ColourGradeComponent>(again.front()).blend == 0.0f);
	CheckRefused(
	    scene, "  - id: a\n    grade: {lut: grades/a.cube, blend: -1}\n",
	    "blend: -1 is out of its limits");
}


TEST_CASE("Scene: an atmosphere and rings are over a shape, and saved as they were given")
{
	Scene scene;
	scene.LoadText(R"(version: 3
entities:
  - id: planet
    mesh:
      shape: sphere
    atmosphere:
      height: 60000
      mieAnisotropy: 0.7
    rings:
      innerRadius: 8.0e7
      outerRadius: 1.3e8
      opacity: 0.6
      seed: 4
)");
	auto &registry = scene.Registry();
	const auto planet = registry.view<const RingsComponent>().front();
	CHECK(registry.get<AtmosphereComponent>(planet).height == 60000.0);
	CHECK(
	    registry.get<AtmosphereComponent>(planet).rayleighHeight ==
	    AtmosphereComponent{}.rayleighHeight);
	CHECK(registry.get<RingsComponent>(planet).outerRadius == 1.3e8);
	CHECK(registry.get<RingsComponent>(planet).seed == 4u);
	const std::string saved = scene.SaveText();
	Scene again;
	again.LoadText(saved);
	CHECK(again.SaveText() == saved);

	CheckRefused(scene, "  - id: a\n    atmosphere: {}\n", "needs a mesh of one");
	CheckRefused(
	    scene, "  - id: a\n    mesh:\n      shape: sphere\n    atmosphere:\n      mieHeight: 0\n",
	    "above 0");
	CheckRefused(
	    scene, "  - id: a\n    mesh:\n      shape: sphere\n    atmosphere:\n      mieAnisotropy: 1\n",
	    "above -1 to below 1");
	CheckRefused(
	    scene, "  - id: a\n    rings:\n      innerRadius: 1\n      outerRadius: 2\n",
	    "need a mesh of one");
	CheckRefused(
	    scene,
	    "  - id: a\n    mesh:\n      shape: sphere\n    rings:\n      innerRadius: 2\n      "
	    "outerRadius: 1\n",
	    "less than outerRadius");
	CheckRefused(
	    scene,
	    "  - id: a\n    mesh:\n      shape: sphere\n    rings:\n      innerRadius: 1\n      "
	    "outerRadius: 2\n      opacity: 1.5\n",
	    "from 0 to 1");
}


TEST_CASE("Scene: a force field and what an emitter's particles leave load, and are saved as given")
{
	Scene scene;
	scene.LoadText(R"(version: 3
entities:
  - id: vent
    forceField: {kind: whirl, reach: 3, strength: -2, size: 0.25, active: false}
  - id: wheel
    particles: {landing: slide, leavesIn: wisps, leavesAt: death}
  - id: wisps
    particles: {rate: 0, landing: stick}
)");
	const auto &registry = scene.Registry();
	const auto fields = registry.view<const ForceFieldComponent>();
	REQUIRE(fields.size() == 1);
	CHECK(
	    registry.get<ForceFieldComponent>(fields.front()) ==
	    ForceFieldComponent{ForceFieldKind::Whirl, 3.0f, -2.0f, 0.25f, false});
	const std::string saved = scene.SaveText();
	int leaving = 0;
	for (const auto [entity, emitter] : registry.view<const ParticleEmitterComponent>().each())
	{
		if (emitter.leavesIn == entt::null)
		{
			CHECK(emitter.landing == ParticleLanding::Stick);
			continue;
		}
		++leaving;
		CHECK(emitter.landing == ParticleLanding::Slide);
		CHECK(emitter.leavesAt == ParticleLeaving::Death);
		CHECK(registry.get<SceneEntityId>(emitter.leavesIn).value == "wisps");
	}
	CHECK(leaving == 1);
	Scene again;
	again.LoadText(saved);
	CHECK(again.SaveText() == saved);

	CheckRefused(scene, "  - id: a\n    forceField: {reach: 0}\n", "above 0");
	CheckRefused(
	    scene, "  - id: a\n    forceField: {strength: .inf}\n",
	    "strength: .inf is out of its limits: finite");
	CheckRefused(scene, "  - id: a\n    particles: {leavesIn: b}\n  - id: b\n", "which is no emitter");
	CheckRefused(
	    scene, "  - id: a\n    particles: {leavesIn: b}\n  - id: b\n    particles: {}\n",
	    "must have a rate of 0");
	CheckRefused(
	    scene,
	    "  - id: a\n    particles: {leavesIn: c}\n  - id: b\n    particles: {leavesIn: c}\n"
	    "  - id: c\n    particles: {rate: 0}\n",
	    "Only one emitter");
}


TEST_CASE("Scene: a ribbon loads, is saved as given, and is refused with what would leave holes in it")
{
	Scene scene;
	scene.LoadText(R"(version: 3
entities:
  - id: trail
    particles: {rate: 30, lifetime: 2, capacity: 60, ribbon: {repeat: 0.5}}
  - id: plain
    particles: {ribbon: {}}
)");
	for (const auto [entity, emitter] : scene.Registry().view<const ParticleEmitterComponent>().each())
	{
		REQUIRE(emitter.ribbon);
		CHECK(emitter.ribbon->repeat == (emitter.rate == 30.0f ? 0.5f : 1.0f));
	}
	const std::string saved = scene.SaveText();
	Scene again;
	again.LoadText(saved);
	CHECK(again.SaveText() == saved);

	for (const auto &[fields, reason] :
	     {std::pair{"ribbon: {repeat: 0}", "above 0"},
	      {"ribbon: {}, rate: 0", "sent at a rate"},
	      {"ribbon: {}, burst: 4", "has no burst"},
	      {"ribbon: {}, burstOn: tube.strike", "has no burst"},
	      {"ribbon: {}, lifetimeJitter: 0.1", "neither a lifetimeJitter"},
	      {"ribbon: {}, stretch: 0.1", "nor a stretch"},
	      {"ribbon: {}, rate: 100, lifetime: 3", "end would be cut off"}})
		CheckRefused(scene, "  - id: a\n    particles: {" + std::string{fields} + "}\n", reason);
	CheckRefused(scene, "  - id: a\n    particles: {ribbon: {width: 1}}\n", "width");
}


TEST_CASE("Scene: debris loads, is saved as given, and is refused with what a model is not drawn by")
{
	Scene scene;
	scene.LoadText(R"(version: 3
entities:
  - id: broken
    particles: {burst: 20, debris: {model: models/shards.glb, tumble: 5, sizeJitter: 0.4}}
)");
	const auto emitters = scene.Registry().view<const ParticleEmitterComponent>();
	REQUIRE(!emitters.empty());
	const ParticleEmitterComponent &emitter =
	    emitters.get<const ParticleEmitterComponent>(emitters.front());
	REQUIRE(emitter.debris);
	CHECK(*emitter.debris == ParticleDebris{"models/shards.glb", 5.0f, 0.4f});
	const std::string saved = scene.SaveText();
	Scene again;
	again.LoadText(saved);
	CHECK(again.SaveText() == saved);

	const std::string model = "debris: {model: models/shards.glb}";
	for (const auto &[fields, reason] :
	     {std::pair{std::string{"debris: {}"}, "not a virtual path"},
	      {"debris: {model: /shards.glb}", "not a virtual path"},
	      {"debris: {model: models/shards.glb, tumble: -1}", "0 or more"},
	      {"debris: {model: models/shards.glb, sizeJitter: 1.5}", "from 0 to 1"},
	      {model + ", material: materials/a.material.yaml", "drawn as its model is"},
	      {model + ", ribbon: {}, rate: 1", "drawn as its model is"},
	      {model + ", stretch: 0.1", "drawn as its model is"},
	      {model + ", soft: 0.1", "drawn as its model is"},
	      {model + ", albedo: [1, 1, 1]", "drawn as its model is"}})
		CheckRefused(scene, "  - id: a\n    particles: {" + fields + "}\n", reason);
}


TEST_CASE("Scene: an emitter loads with its frame found, and is saved as it was given")
{
	Scene scene;
	scene.LoadText(R"(version: 3
entities:
  - id: station
  - id: nozzle
    parent: station
    particles:
      rate: 120
      lifetime: 2.5
      spread: 0.2
      size: [0.4, 3]
      color: [0.5, 0.7, 1, 6]
      opacity: 0.2
      soft: 0.5
      capacity: 512
      warm: true
      frame: station
      burstOn: tube.strike
      pull: [0, -9.81, 0]
      wind: 0.5
      windLean: 0.2
      landing: bounce
      material: materials/effects/smoke.material.yaml
      overLife:
        - {at: 0, size: 0.5, color: [1, 0.5, 0.2, 900], opacity: 0}
        - {at: 0.5, size: 1.5, opacity: 0.75}
        - {at: 1, size: 3}
)");
	auto &registry = scene.Registry();
	const auto nozzle = registry.view<const ParticleEmitterComponent>().front();
	const auto &emitter = registry.get<ParticleEmitterComponent>(nozzle);
	CHECK(emitter.rate == 120.0f);
	CHECK(emitter.size == glm::vec2{0.4f, 3.0f});
	CHECK(emitter.colorEnd == ParticleEmitterComponent{}.colorEnd);
	CHECK(emitter.capacity == 512u);
	CHECK(emitter.soft == 0.5f);
	CHECK(emitter.warm);
	CHECK(emitter.burstOn == "tube.strike");
	CHECK(emitter.pull == glm::vec3{0.0f, -9.81f, 0.0f});
	CHECK(emitter.wind == 0.5f);
	CHECK(emitter.windLean == 0.2f);
	CHECK(emitter.landing == ParticleLanding::Bounce);
	CHECK(emitter.material == "materials/effects/smoke.material.yaml");
	REQUIRE(emitter.overLife.size() == 3);
	CHECK(emitter.overLife[0].color == glm::vec4{1.0f, 0.5f, 0.2f, 900.0f});
	CHECK(emitter.overLife[1].at == 0.5f);
	CHECK(emitter.overLife[1].opacity == 0.75f);
	CHECK(emitter.overLife[2].size == 3.0f);
	REQUIRE(registry.valid(emitter.frame));
	CHECK(registry.get<SceneEntityId>(emitter.frame).value == "station");
	const std::string saved = scene.SaveText();
	CHECK(saved.find("frame: station") != std::string::npos);
	CHECK(saved.find("warm: true") != std::string::npos);
	Scene again;
	again.LoadText(saved);
	CHECK(again.SaveText() == saved);

	// The emitter's own frame when it names none.
	scene.LoadText("version: 3\nentities:\n  - id: a\n    particles: {}\n");
	CHECK(
	    scene.Registry()
	        .get<ParticleEmitterComponent>(
	            scene.Registry().view<const ParticleEmitterComponent>().front())
	        .frame == entt::null);

	CheckRefused(scene, "  - id: a\n    particles:\n      lifetime: 0\n", "above 0");
	CheckRefused(scene, "  - id: a\n    particles:\n      opacity: 2\n", "from 0 to 1");
	CheckRefused(scene, "  - id: a\n    particles:\n      spread: 4\n", "from 0 to 3.14");
	CheckRefused(scene, "  - id: a\n    particles:\n      wind: 1.5\n", "from 0 to 1");
	CheckRefused(scene, "  - id: a\n    particles:\n      windLean: .nan\n", "0 or more");
	CheckRefused(scene, "  - id: a\n    particles:\n      soft: -1\n", "0 or more");
	CheckRefused(scene, "  - id: a\n    particles:\n      capacity: 0\n", "from 1 to 65536");
	CheckRefused(scene, "  - id: a\n    particles:\n      color: [1, 1, -1, 1]\n", "0 or more");
	const auto points = [](const char *list)
	{ return std::string{"  - id: a\n    particles:\n      overLife: "} + list + "\n"; };
	CheckRefused(scene, points("[{at: 0}]"), "2 to 6 points");
	CheckRefused(
	    scene, points("[{at: 0}, {at: 0.1}, {at: 0.2}, {at: 0.3}, {at: 0.4}, {at: 0.5}, {at: 0.6}]"),
	    "2 to 6 points");
	CheckRefused(scene, points("[{at: 0.5}, {at: 0.5}]"), "each after the last");
	CheckRefused(scene, points("[{at: 0}, {at: 1.5}]"), "from 0 to 1");
	CheckRefused(scene, points("[{at: .nan}, {at: 1}]"), "from 0 to 1");
	CheckRefused(scene, points("[{at: 0, size: -1}, {at: 1}]"), "0 or more");
	CheckRefused(scene, points("[{at: 0, size: .inf}, {at: 1}]"), "0 or more");
	CheckRefused(scene, points("[{at: 0, opacity: 2}, {at: 1}]"), "from 0 to 1");
	CheckRefused(scene, "  - id: a\n    particles:\n      material: ../fire.yaml\n", "virtual path");
	CheckRefused(scene, "  - id: a\n    particles:\n      frame: b\n", "Invalid particles frame");
	CheckRefused(scene, "  - id: a\n    particles:\n      frame: a\n", "Invalid particles frame");
}


TEST_CASE("Scene: the shipped scenes load, and each model is posed once its rig is in")
{
	namespace Animation = Jettison::Animation;

	// Posed on the caller, or on the workers: a skeleton still to be added is added on the caller
	// either way, and each frame after poses on the workers.
	Jettison::Jobs::WorkerPool pool{4};
	Jettison::Jobs::WorkerPool *pWorkers = nullptr;
	SUBCASE("on the caller")
	{
	}
	SUBCASE("on the workers")
	{
		pWorkers = &pool;
	}
	Jettison::Vfs::FileSystem assets;
	assets.AddMount({"base", JETTISON_TEST_CONTENT_DIR});
	Jettison::Jobs::IoWorker worker;
	Jettison::Resource::ResourceManager resources{
	    assets, worker, {.hotReload = false, .pollInterval = {}}};
	Animation::RegisterRigLoader(resources);

	Scene scene{&resources};
	scene.Load(std::filesystem::path{JETTISON_TEST_CONTENT_DIR} / "scene" / "main.yaml");
	const std::string authored = scene.SaveText();
	const SceneUpdateSystem update{&resources, pWorkers};
	auto &registry = scene.Registry();

	// Until the rigs are in, nothing is posed, so nothing is drawn.
	update.Update(registry, 0.0f);
	CHECK(registry.view<const Animation::SkeletonComponent>().empty());

	worker.WaitIdle();
	resources.Update();
	update.Update(registry, 0.5f);
	std::size_t skinned = 0;
	for (const auto [entity, mesh] : registry.view<const MeshComponent>().each())
	{
		if (mesh.model.empty())
			continue;
		CAPTURE(mesh.model);
		const auto *skeleton = registry.try_get<Animation::SkeletonComponent>(entity);
		REQUIRE(skeleton != nullptr);
		REQUIRE(skeleton->meshes.size() == 1);
		if (!skeleton->meshes[0].jointMatrices.empty())
		{
			++skinned;

			// The arm swings: its clip has moved on from the start, and on again the next frame.
			const auto &player = registry.get<Animation::AnimationPlayerComponent>(entity);
			const float time = player.time;
			CHECK(time > 0.0f);
			const std::vector<glm::mat4> joints = skeleton->meshes[0].jointMatrices;
			update.Update(registry, 0.25f);
			CHECK(player.time != time);
			CHECK(skeleton->meshes[0].jointMatrices != joints);
		}
	}
	CHECK(skinned == 1);

	// None of it reaches the file.
	CHECK(scene.SaveText() == authored);

	// The scene releases its rigs as it goes, and a stale handle is how a cache would learn so.
	const auto rig = registry.get<RigComponent>(registry.view<const RigComponent>().front()).rig;
	scene.Clear();
	CHECK(resources.StatusOf(rig) == Jettison::Resource::Status::Invalid);
}

namespace
{
// Two clamps of the pad clamp's clip (animations/pad-clamp.clip.yaml), bound to one player on the
// pad: each node bound to both clamps' parts, which move alike. Authored stowed but at full size, so
// the clip's put-away clamp node can be seen to take over.
constexpr const char *kClampScene = R"(version: 3
entities:
  - id: pad
    clip:
      file: animations/pad-clamp.clip.yaml
      name: close
      nodes:
        - {node: clamp, entity: clamp-a}
        - {node: clamp, entity: clamp-b}
        - {node: post, entity: post-a}
        - {node: arm, entity: arm-a}
        - {node: jaw, entity: jaw-a}
        - {node: post, entity: post-b}
        - {node: arm, entity: arm-b}
        - {node: jaw, entity: jaw-b}
  - id: clamp-a
    parent: pad
    transform:
      translation: [5, 0, 0]
  - id: post-a
    parent: clamp-a
    transform:
      scale: [1, 0.001, 1]
  - id: arm-a
    parent: clamp-a
    transform:
      translation: [0, -0.8, 0]
  - id: jaw-a
    parent: arm-a
    transform:
      translation: [0, 0.7, 0]
  - id: clamp-b
    parent: pad
    transform:
      translation: [-5, 0, 0]
      rotation: [0, 3.1415927, 0]
  - id: post-b
    parent: clamp-b
    transform:
      scale: [1, 0.001, 1]
  - id: arm-b
    parent: clamp-b
    transform:
      translation: [0, -0.8, 0]
  - id: jaw-b
    parent: arm-b
    transform:
      translation: [0, 0.7, 0]
)";


entt::entity Find(const entt::registry &registry, std::string_view id)
{
	for (const auto [entity, found] : registry.view<const SceneEntityId>().each())
		if (found.value == id)
			return entity;
	return entt::null;
}


glm::dvec3 WorldPosition(const entt::registry &registry, std::string_view id)
{
	return glm::dvec3{registry.get<WorldTransformComponent>(Find(registry, id)).matrix[3]};
}
} // namespace


TEST_CASE("Scene: a steady turn about a tilted axis keeps its axis still, from an authored orientation")
{
	Scene scene;
	scene.LoadText(R"(version: 3
entities:
  - id: shaft
    transform:
      rotation: [0.2, 0.3, 0.1]
    transformAnimation:
      axis: [0.6, 0.8, 0]
      speed: 1
  - id: on
    parent: shaft
    transform:
      translation: [0.6, 0.8, 0]
  - id: off
    parent: shaft
    transform:
      translation: [0, 0, 1]
)");
	auto &registry = scene.Registry();
	const SceneUpdateSystem update;
	update.Update(registry, 0.0f);
	const glm::dmat4 authored = registry.get<WorldTransformComponent>(Find(registry, "shaft")).matrix;
	const glm::dvec3 on = WorldPosition(registry, "on");
	for (int frame = 0; frame < 5; ++frame)
		update.Update(registry, 0.1f);

	// Half a radian on: the point on the axis where it was, and the marker off it turned about it.
	const double angle =
	    registry.get<Jettison::Animation::RotationAnimationComponent>(Find(registry, "shaft")).angle;
	CHECK(angle == doctest::Approx(0.5));
	CHECK(glm::length(WorldPosition(registry, "on") - on) < 1e-6);
	const glm::dvec3 off{
	    glm::rotate(authored, angle, glm::dvec3{0.6, 0.8, 0.0}) * glm::dvec4{0.0, 0.0, 1.0, 1.0}};
	CHECK(glm::length(WorldPosition(registry, "off") - off) < 1e-6);
}


TEST_CASE("Scene: a clip file's clip moves the entities bound to it, and its events are heard once")
{
	namespace Animation = Jettison::Animation;
	Jettison::Vfs::FileSystem assets;
	assets.AddMount({"base", JETTISON_TEST_CONTENT_DIR});
	Jettison::Jobs::IoWorker worker;
	Jettison::Resource::ResourceManager resources{
	    assets, worker, {.hotReload = false, .pollInterval = {}}};
	Animation::RegisterClipFileLoader(resources);

	Scene scene{&resources};
	scene.LoadText(kClampScene);
	const std::string authored = scene.SaveText();
	auto &registry = scene.Registry();
	std::vector<ClipEventFired> events;
	{
		const SceneUpdateSystem update{&resources};

		// Until the file is in, the rig is as authored: stowed.
		update.Update(registry, 0.1f, &events);
		CHECK(registry.view<const NodePoseComponent>().empty());
		CHECK(WorldPosition(registry, "arm-a").y == doctest::Approx(-0.8));
		worker.WaitIdle();
		resources.Update();

		// Halfway up, at 0.4 s: the posts half out of the deck and the arms rising with them, each
		// clamp in its own frame.
		for (int frame = 0; frame < 4; ++frame)
			update.Update(registry, 0.1f, &events);
		const auto &player = registry.get<ClipPlayerComponent>(Find(registry, "pad"));
		CHECK(player.time == doctest::Approx(0.4f));
		CHECK(WorldPosition(registry, "arm-a").y == doctest::Approx(0.1).epsilon(1e-4));
		CHECK(WorldPosition(registry, "arm-b").y == doctest::Approx(0.1).epsilon(1e-4));
		const auto postScale = [&](std::string_view id)
		{
			return glm::length(
			    glm::dvec3{registry.get<WorldTransformComponent>(Find(registry, id)).matrix[1]});
		};
		CHECK(postScale("post-a") == doctest::Approx(0.5).epsilon(0.01));
		CHECK(events.empty());

		// Closed at 2 s: the arms swung over towards the middle, the jaws out along them, and the
		// close heard once, from the pad, however long it is held there.
		for (int frame = 0; frame < 30; ++frame)
			update.Update(registry, 0.1f, &events);
		CHECK(player.time == 2.0f);
		REQUIRE(events.size() == 1);
		CHECK(events[0].player == Find(registry, "pad"));
		CHECK(events[0].name == "clamp.closed");
		const glm::dvec3 jawA = WorldPosition(registry, "jaw-a");
		const glm::dvec3 jawB = WorldPosition(registry, "jaw-b");
		CHECK(jawA.x == doctest::Approx(5.0 + 0.837).epsilon(0.01));
		CHECK(jawA.y == doctest::Approx(0.852).epsilon(0.01));
		CHECK(jawB.x == doctest::Approx(-jawA.x));
		CHECK(jawB.y == doctest::Approx(jawA.y));

		// The pose and the phase are the runtime's, and the file is what was authored.
		CHECK(scene.SaveText() == authored);
		CHECK(registry.get<TransformComponent>(Find(registry, "arm-a")).translation.y == -0.8);

		// Set to open, it lets go at once and is heard so.
		auto &opening = registry.get<ClipPlayerComponent>(Find(registry, "pad"));
		opening.clip = "open";
		opening.time = 0.0f;
		events.clear();
		update.Update(registry, 0.1f, &events);
		REQUIRE(events.size() == 1);
		CHECK(events[0].name == "clamp.released");

		// Stowed at the open's end, the clamp is put away at no size, which is not drawn.
		for (int frame = 0; frame < 20; ++frame)
			update.Update(registry, 0.1f, &events);
		CHECK(
		    registry.get<WorldTransformComponent>(Find(registry, "jaw-a")).matrix[0] ==
		    glm::dvec4{0.0});

		// A clip the file does not have leaves the rig as authored, and a binding to a node the file
		// does not name keeps its clip from playing at all.
		opening.clip = "wave";
		update.Update(registry, 0.1f, &events);
		CHECK(registry.view<const NodePoseComponent>().empty());
		CHECK(WorldPosition(registry, "arm-a").y == doctest::Approx(-0.8));
		opening.clip = "close";
		opening.nodes.push_back({"elbow", Find(registry, "arm-a")});
		update.Update(registry, 0.1f, &events);
		CHECK_FALSE(opening.problem.empty());
		CHECK(registry.view<const NodePoseComponent>().empty());
	}

	// The system held the file while it lived, and let it go with it.
	CHECK(resources.Loading() == 0);
}


TEST_CASE("Scene: a clip player is checked again for another file, and as its bindings change")
{
	namespace Animation = Jettison::Animation;
	const Scratch scratch;
	const std::string track =
	    "    tracks:\n      - node: arm\n        path: translation\n        times: [0, 1]\n"
	    "        values: [[0, 0, 0], [0, 1, 0]]\n";
	scratch.Put("animations/still.clip.yaml", "version: 1\nclips:\n  - name: rest\n" + track);
	scratch.Put("animations/move.clip.yaml", "version: 1\nclips:\n  - name: move\n" + track);
	{
		Jettison::Vfs::FileSystem files;
		files.AddMount({"base", scratch.Directory()});
		Jettison::Jobs::IoWorker worker;
		Jettison::Resource::ResourceManager resources{
		    files, worker, {.hotReload = false, .pollInterval = {}}};
		Animation::RegisterClipFileLoader(resources);
		Scene scene{&resources};
		scene.LoadText(
		    "version: 3\nentities:\n  - id: arm\n  - id: pad\n    clip:\n      file: "
		    "animations/still.clip.yaml\n      name: move\n      nodes:\n        - {node: arm, entity: "
		    "arm}\n");
		auto &registry = scene.Registry();
		auto &player = registry.get<ClipPlayerComponent>(Find(registry, "pad"));
		const SceneUpdateSystem update{&resources};
		const auto step = [&]
		{
			update.Update(registry, 0.1f);
			worker.WaitIdle();
			resources.Update();
			const float before = player.time;
			update.Update(registry, 0.1f);
			return player.time > before;
		};

		// The first file lacks the clip; the second, as new to the manager and at the same revision,
		// has it.
		CHECK_FALSE(step());
		player.file = "animations/move.clip.yaml";
		CHECK(step());

		// A binding that loses its entity's transform stops it, and one mended, the clip the same,
		// plays again.
		const entt::entity arm = Find(registry, "arm");
		const TransformComponent transform = registry.get<TransformComponent>(arm);
		registry.remove<TransformComponent>(arm);
		CHECK_FALSE(step());
		registry.emplace<TransformComponent>(arm, transform);
		CHECK(step());
		player.nodes.front().entity = entt::null;
		CHECK_FALSE(step());
		player.nodes.front().entity = arm;
		CHECK(step());
	}
}


TEST_CASE("Scene: a clip's file, name, speed and bindings are checked as the scene loads")
{
	Scene scene;
	CheckRefused(
	    scene, "  - id: a\n    clip:\n      file: ../clamp.clip.yaml\n      name: close\n",
	    "not a virtual path");
	CheckRefused(
	    scene, "  - id: a\n    clip:\n      file: animations/pad-clamp.clip.yaml\n", "clip of no name");
	CheckRefused(
	    scene,
	    "  - id: a\n    clip:\n      file: animations/pad-clamp.clip.yaml\n      name: close\n      "
	    "nodes:\n        - {node: arm, entity: b}\n",
	    "not an entity of the scene");
	CheckRefused(
	    scene,
	    "  - id: a\n    clip:\n      file: animations/pad-clamp.clip.yaml\n      name: close\n      "
	    "nodes:\n        - {entity: a}\n",
	    "not an entity of the scene");

	// A node bound to the player's own entity is a rig of one, and the binding is saved as written.
	scene.LoadText(
	    "version: 3\nentities:\n  - id: a\n    clip:\n      file: animations/pad-clamp.clip.yaml\n"
	    "      name: close\n      nodes:\n        - {node: arm, entity: a}\n");
	const std::string saved = scene.SaveText();
	CHECK(saved.find("node: arm") != std::string::npos);
	CHECK(saved.find("time") == std::string::npos);
}


TEST_CASE(
    "Scene: a tag chooses a model's clip through its control file, on the workers as on the caller")
{
	namespace Animation = Jettison::Animation;
	const Scratch scratch;
	scratch.Put("animations/arm.control.yaml", R"(version: 1
layers:
  - name: body
rules:
  - all: [arm.swinging]
    layer: body
    clip: Swing
    fade: 0.5
)");
	constexpr const char *kArm = R"(version: 3
entities:
  - id: arm
    mesh:
      model: models/arm.glb
    control: animations/arm.control.yaml
)";
	std::vector<std::vector<glm::mat4>> posed;
	{
		Jettison::Vfs::FileSystem assets;
		assets.AddMount({"base", JETTISON_TEST_CONTENT_DIR});
		assets.AddMount({"test", scratch.Directory()});
		Jettison::Jobs::IoWorker worker;
		Jettison::Resource::ResourceManager resources{
		    assets, worker, {.hotReload = false, .pollInterval = {}}};
		Animation::RegisterRigLoader(resources);
		Animation::RegisterControlFileLoader(resources);
		Jettison::Jobs::WorkerPool pool{4};
		for (Jettison::Jobs::WorkerPool *pWorkers :
		     {static_cast<Jettison::Jobs::WorkerPool *>(nullptr), &pool})
		{
			Scene scene{&resources};
			scene.LoadText(kArm);
			const std::string authored = scene.SaveText();
			CHECK(authored.find("control: animations/arm.control.yaml") != std::string::npos);
			const SceneUpdateSystem update{&resources, pWorkers};
			auto &registry = scene.Registry();
			const entt::entity arm = Find(registry, "arm");
			update.Update(registry, 0.0f);
			worker.WaitIdle();
			resources.Update();

			// Untagged, the arm is at rest; tagged, it swings, fading in, and on.
			update.Update(registry, 0.1f);
			const std::vector<glm::mat4> rest =
			    registry.get<Animation::SkeletonComponent>(arm).meshes[0].jointMatrices;
			Jettison::Cues::HoldTag(registry, arm, "arm.swinging");
			for (int frame = 0; frame < 4; ++frame)
				update.Update(registry, 0.1f);
			const auto &skeleton = registry.get<Animation::SkeletonComponent>(arm);
			CHECK(skeleton.meshes[0].jointMatrices != rest);
			CHECK(
			    registry.get<Animation::AnimationControlComponent>(arm)
			        .layers[0]
			        .layer.player.clipName == "Swing");
			posed.push_back(skeleton.meshes[0].jointMatrices);

			// None of it reaches the file.
			CHECK(scene.SaveText() == authored);
		}
	}
	REQUIRE(posed.size() == 2);
	CHECK(posed[0] == posed[1]);
}


TEST_CASE("Scene: a model's clip events are heard, and hold and release a tag its control file reads")
{
	namespace Animation = Jettison::Animation;
	const Scratch scratch;
	scratch.Put("animations/walker.control.yaml", R"(version: 1
layers:
  - name: stride
rules:
  - all: [body.stride]
    layer: stride
)");
	{
		Jettison::Vfs::FileSystem assets;
		assets.AddMount({"base", JETTISON_TEST_CONTENT_DIR});
		assets.AddMount({"test", scratch.Directory()});
		Jettison::Jobs::IoWorker worker;
		Jettison::Resource::ResourceManager resources{
		    assets, worker, {.hotReload = false, .pollInterval = {}}};
		Animation::RegisterRigLoader(resources);
		Animation::RegisterControlFileLoader(resources);
		Jettison::Jobs::WorkerPool pool{4};
		Scene scene{&resources};

		// The walker's Walk holds body.stride from 0.25 s to 0.75 s of each one-second lap.
		scene.LoadText(R"(version: 3
entities:
  - id: walker
    mesh:
      model: models/walker.glb
    animation:
      clip: Walk
    control: animations/walker.control.yaml
)");
		const SceneUpdateSystem update{&resources, &pool};
		auto &registry = scene.Registry();
		const entt::entity walker = Find(registry, "walker");
		update.Update(registry, 0.0f);
		worker.WaitIdle();
		resources.Update();

		std::vector<ClipEventFired> events;
		const auto play = [&](int frames)
		{
			for (int frame = 0; frame < frames; ++frame)
				update.Update(registry, 0.05f, &events);
		};
		const auto held = [&]
		{
			const auto *pTags = registry.try_get<Jettison::Cues::TagsComponent>(walker);
			return pTags != nullptr &&
			       Jettison::Cues::HasTag(*pTags, Jettison::Core::StringId{"body.stride"});
		};
		const auto rule = [&]
		{ return registry.get<Animation::AnimationControlComponent>(walker).layers[0].rule; };

		// Half a second in: the lap's start heard, the tag held and its rule won.
		play(10);
		REQUIRE(events.size() == 2);
		CHECK(events[0].player == walker);
		CHECK(events[0].name == "cycle");
		CHECK(events[1].name == "hold:body.stride");
		CHECK(held());
		CHECK(rule() == 0);

		// A second in, the tag let go and the rule with it; then the next lap holds it again, once.
		play(8);
		CHECK(events.back().name == "release:body.stride");
		CHECK(!held());
		CHECK(rule() == Animation::kNoRule);
		play(10);
		CHECK(held());
		CHECK(registry.get<Jettison::Cues::TagsComponent>(walker).tags.at("body.stride") == 1);
		CHECK(rule() == 0);
	}
}


TEST_CASE("Scene: figures reach and look at targets of their own, alike on the workers and off")
{
	namespace Animation = Jettison::Animation;
	Jettison::Vfs::FileSystem assets;
	assets.AddMount({"base", JETTISON_TEST_CONTENT_DIR});
	Jettison::Jobs::IoWorker worker;
	Jettison::Resource::ResourceManager resources{
	    assets, worker, {.hotReload = false, .pollInterval = {}}};
	Animation::RegisterRigLoader(resources);
	Animation::RegisterControlFileLoader(resources);
	const auto handle = resources.Load<Animation::Rig>("models/person.glb");
	constexpr int kFigures = 16;
	const auto handAt = [](int figure)
	{ return glm::vec3{0.25f, 1.0f + 0.02f * static_cast<float>(figure), 0.3f}; };

	// Each figure's nodes after a second at its own targets.
	const auto run = [&](Jettison::Jobs::WorkerPool *pWorkers)
	{
		std::string text = "version: 3\nentities:\n";
		for (int figure = 0; figure < kFigures; ++figure)
			text += "  - id: f" + std::to_string(figure) +
			        "\n    mesh:\n      model: models/person.glb\n"
			        "    control: animations/person.control.yaml\n";
		Scene scene{&resources};
		scene.LoadText(text);
		entt::registry &registry = scene.Registry();
		const SceneUpdateSystem update{&resources, pWorkers};
		for (int load = 0; load < 2; ++load)
		{
			update.Update(registry, 0.0f);
			worker.WaitIdle();
			resources.Update();
		}
		for (int figure = 0; figure < kFigures; ++figure)
		{
			auto &targets = registry.emplace<Animation::PoseTargetsComponent>(
			    Find(registry, "f" + std::to_string(figure)));
			targets.limbs["hand.left"].position = handAt(figure);
			targets.look = Animation::LookTarget{{0.1f * static_cast<float>(figure), 1.5f, 2.0f}};
		}
		for (int frame = 0; frame < 60; ++frame)
			update.Update(registry, 1.0f / 60.0f);
		std::vector<std::vector<Animation::RigNode>> posed;
		for (int figure = 0; figure < kFigures; ++figure)
			posed.push_back(
			    registry.get<Animation::SkeletonComponent>(Find(registry, "f" + std::to_string(figure)))
			        .pose.nodes);
		return posed;
	};
	const std::vector<std::vector<Animation::RigNode>> alone = run(nullptr);
	Jettison::Jobs::WorkerPool pool{4};
	const std::vector<std::vector<Animation::RigNode>> shared = run(&pool);

	const Animation::Rig &rig = *resources.TryGet(handle);
	const auto hand =
	    static_cast<std::size_t>(std::ranges::find(rig.nodeNames, "hand.L") - rig.nodeNames.begin());
	for (int figure = 0; figure < kFigures; ++figure)
	{
		CAPTURE(figure);
		const std::vector<Animation::RigNode> &nodes = alone[static_cast<std::size_t>(figure)];
		REQUIRE(nodes.size() == rig.nodes.size());
		glm::vec3 place{0.0f};
		for (int node = static_cast<int>(hand); node >= 0;
		     node = nodes[static_cast<std::size_t>(node)].parent)
		{
			const Animation::RigNode &own = nodes[static_cast<std::size_t>(node)];
			place = own.translation + (own.rotation * place);
		}
		CHECK(glm::distance(place, handAt(figure)) < 1.0e-3f);
		for (std::size_t node = 0; node < nodes.size(); ++node)
			CHECK(nodes[node].rotation == shared[static_cast<std::size_t>(figure)][node].rotation);
	}
}


TEST_CASE("Scene: coats swing by how their wearers are moved, alike on the workers and off")
{
	namespace Animation = Jettison::Animation;
	Jettison::Vfs::FileSystem assets;
	assets.AddMount({"base", JETTISON_ASSET_SOURCE_DIR});
	assets.AddMount({"test", JETTISON_TEST_CONTENT_DIR});
	Jettison::Jobs::IoWorker worker;
	Jettison::Resource::ResourceManager resources{
	    assets, worker, {.hotReload = false, .pollInterval = {}}};
	Animation::RegisterRigLoader(resources);
	Animation::RegisterClothLoader(resources);
	const auto handle = resources.Load<Animation::Rig>("models/person-in-coat.glb");
	constexpr int kWearers = 8;

	// Each wearer's coat after a second, each going half a metre a second faster than the one before.
	const auto run = [&](Jettison::Jobs::WorkerPool *pWorkers, const std::string &fields = {})
	{
		std::string text =
		    "version: 3\nentities:\n  - id: bare\n    mesh: {model: models/person.glb}\n";
		for (int wearer = 0; wearer < kWearers; ++wearer)
			text += "  - id: w" + std::to_string(wearer) +
			        "\n    mesh: {model: models/person-in-coat.glb}\n";
		text += fields;
		Scene scene{&resources};
		scene.LoadText(text);
		entt::registry &registry = scene.Registry();
		const SceneUpdateSystem update{&resources, pWorkers};
		for (int load = 0; load < 3; ++load)
		{
			update.Update(registry, 0.0f);
			update.UpdateGarments(registry, 0.0f);
			worker.WaitIdle();
			resources.Update();
		}
		for (int frame = 0; frame < 60; ++frame)
		{
			for (int wearer = 0; wearer < kWearers; ++wearer)
				registry.get<TransformComponent>(Find(registry, "w" + std::to_string(wearer)))
				    .translation.z += wearer / 120.0;
			for (const auto [entity, room, transform] :
			     registry.view<RoomComponent, TransformComponent>().each())
				transform.translation.z += (kWearers - 1) / 120.0;
			update.Update(registry, 1.0f / 60.0f);
			update.UpdateGarments(registry, 1.0f / 60.0f);
		}

		// Nobody else has any.
		CHECK_FALSE(registry.all_of<Animation::GarmentsComponent>(Find(registry, "bare")));
		std::vector<std::vector<glm::vec3>> coats;
		for (int wearer = 0; wearer < kWearers; ++wearer)
			coats.push_back(
			    registry.get<Animation::GarmentsComponent>(Find(registry, "w" + std::to_string(wearer)))
			        .garments.at(0)
			        .positions);
		return coats;
	};
	const std::vector<std::vector<glm::vec3>> alone = run(nullptr);
	Jettison::Jobs::WorkerPool pool{4};
	CHECK(run(&pool) == alone);
	REQUIRE(alone[0].size() == resources.TryGet(handle)->garments.at(0).shape.freeVertices);

	// It trails behind each who goes at a walk or faster.
	const auto behind = [](const std::vector<glm::vec3> &coat)
	{ return std::ranges::min_element(coat, {}, &glm::vec3::z)->z; };
	for (std::size_t wearer = 2; wearer < alone.size(); ++wearer)
	{
		CAPTURE(wearer);
		CHECK(behind(alone[wearer]) < behind(alone[0]) - 0.005f);
	}

	// In a cabin that goes as fast, whoever stands in it hangs as one who stands still does.
	const std::vector<std::vector<glm::vec3>> aboard =
	    run(nullptr, "  - id: cabin\n    transform: {translation: [0, 1, 0], scale: [2, 1, 2]}\n    "
	                 "room: {sound: any}\n");
	for (std::size_t vertex = 0; vertex < alone[0].size(); ++vertex)
		CHECK(glm::distance(aboard.back()[vertex], alone[0][vertex]) < 1e-3f);

	// A wind that goes the same way has it trail behind one who stands, alike on the workers, and what
	// is no air, or is off or out of reach, leaves it as it was to the bit.
	const auto field = [](const std::string &what, double away)
	{
		return "  - id: field\n    transform: {translation: [0, 0.8, " + std::to_string(away) +
		       "]}\n    forceField: {" + what + "}\n";
	};
	const std::string wind = field("kind: wind, reach: 9, strength: 6", 2.0);
	const std::vector<std::vector<glm::vec3>> blown = run(nullptr, wind);
	CHECK(run(&pool, wind) == blown);
	CHECK(behind(blown[0]) < behind(alone[0]) - 0.02f);
	CHECK(run(nullptr, field("kind: pull, reach: 9, strength: 6", 2.0)) == alone);
	CHECK(run(nullptr, field("kind: wind, reach: 9, strength: 6, active: false", 2.0)) == alone);
	CHECK(run(nullptr, field("kind: wind, reach: 9, strength: 6", 20.0)) == alone);
}


TEST_CASE("Scene: coats small in the view are as the skin has them, and hung when it comes to them")
{
	namespace Animation = Jettison::Animation;
	Jettison::Vfs::FileSystem assets;
	assets.AddMount({"base", JETTISON_ASSET_SOURCE_DIR});
	assets.AddMount({"test", JETTISON_TEST_CONTENT_DIR});
	Jettison::Jobs::IoWorker worker;
	Jettison::Resource::ResourceManager resources{
	    assets, worker, {.hotReload = false, .pollInterval = {}}};
	Animation::RegisterRigLoader(resources);
	Animation::RegisterClothLoader(resources);
	const auto handle = resources.Load<Animation::Rig>("models/rounded-in-coat.glb");
	Scene scene{&resources};
	scene.LoadText(R"(
version: 3
entities:
  - id: near
    transform: {translation: [0, 0, -5]}
    mesh: {model: models/rounded-in-coat.glb}
  - id: far
    transform: {translation: [0, 0, -100]}
    mesh: {model: models/rounded-in-coat.glb}
  - id: farther
    transform: {translation: [0, 0, -120]}
    mesh: {model: models/rounded-in-coat.glb}
  - id: cabin
    transform: {translation: [0, 1, -120], scale: [2, 1, 2]}
    room: {sound: any}
)");
	entt::registry &registry = scene.Registry();
	const SceneUpdateSystem update{&resources};
	GarmentView view{.tangent = 0.4};
	const auto frame = [&](float seconds)
	{
		update.Update(registry, seconds);
		update.UpdateGarments(registry, seconds, 0.0, &view);
	};
	for (int load = 0; load < 3; ++load)
	{
		frame(0.0f);
		worker.WaitIdle();
		resources.Update();
	}
	const Animation::RigGarment &garment = resources.TryGet(handle)->garments.at(0);

	// Where a wearer's coat is drawn, in their own space.
	const auto drawn = [&](const char *pWho)
	{
		const auto &joints = registry.get<Animation::SkeletonComponent>(Find(registry, pWho))
		                         .meshes[garment.mesh]
		                         .jointMatrices;
		REQUIRE(joints.size() == garment.shape.skinJoints + garment.shape.vertices.size());
		std::vector<glm::vec3> places;
		for (std::size_t vertex = 0; vertex < garment.shape.freeVertices; ++vertex)
			places.emplace_back(
			    joints[garment.shape.skinJoints + vertex] *
			    glm::vec4{garment.shape.vertices[vertex].position, 1.0f});
		return places;
	};
	const auto apart = [](const std::vector<glm::vec3> &one, const std::vector<glm::vec3> &other)
	{
		float most = 0.0f;
		for (std::size_t vertex = 0; vertex < one.size(); ++vertex)
			most = std::max(most, glm::distance(one[vertex], other[vertex]));
		return most;
	};
	const auto share = [&](const char *pWho)
	{ return registry.get<Animation::GarmentsComponent>(Find(registry, pWho)).share; };
	constexpr float kFrame = 1.0f / 60.0f;
	for (int step = 0; step < 600; ++step)
		frame(kFrame);
	CHECK(share("near") == 1.0f);
	CHECK(share("far") == 0.0f);

	// All stand alike, so the two far off are the same, and not as the one close by.
	const std::vector<glm::vec3> hung = drawn("near");
	const std::vector<glm::vec3> skinned = drawn("far");
	CHECK(apart(skinned, drawn("farther")) == 0.0f);
	CHECK(apart(skinned, hung) > 0.02f);

	// A cut to one of them finds the coat hung, though it was stepped but every other frame.
	view.from.z = -95.0;
	view.cut = true;
	frame(kFrame);
	view.cut = false;
	CHECK(share("far") == 1.0f);
	CHECK(share("near") == 0.0f);
	CHECK(apart(drawn("far"), hung) < 0.01f);
	CHECK(apart(drawn("near"), skinned) < 0.001f);

	// Gone to without a cut, one comes from the one way to the other with no step to see, and so when
	// the player has them stand still.
	const auto comes = [&](const char *pWho, float to)
	{
		std::vector<glm::vec3> before = drawn(pWho);
		float most = 0.0f;
		int frames = 0;
		for (; share(pWho) != to && frames < 100; ++frames)
		{
			frame(kFrame);
			most = std::max(most, apart(before, drawn(pWho)));
			before = drawn(pWho);
		}
		CHECK(frames > 25);
		CHECK(frames < 35);
		CHECK(most < 0.2f * apart(skinned, hung));
	};
	view.from.z = 0.0;
	comes("near", 1.0f);
	view.moving = false;
	comes("near", 0.0f);
	CHECK(apart(drawn("near"), skinned) < 0.001f);

	// A cut to one in a cabin that goes at 20 m/s, faster than a wearer does of themselves, finds the
	// coat hung too.
	view.moving = true;
	view.from.z = -2000.0;
	for (int step = 0; step < 60; ++step)
	{
		for (const char *pWho : {"farther", "cabin"})
			registry.get<TransformComponent>(Find(registry, pWho)).translation.x += 20.0 * kFrame;
		frame(kFrame);
	}
	CHECK(share("farther") == 0.0f);
	view.from = {20.0, 0.0, -115.0};
	view.cut = true;
	frame(kFrame);
	CHECK(share("farther") == 1.0f);
	CHECK(apart(drawn("farther"), hung) < 0.01f);
}


TEST_CASE("Scene: pose drivers weigh each elbow's shapes by its own bend, alike on the workers and off")
{
	namespace Animation = Jettison::Animation;
	Jettison::Vfs::FileSystem assets;
	assets.AddMount({"base", JETTISON_TEST_CONTENT_DIR});
	Jettison::Jobs::IoWorker worker;
	Jettison::Resource::ResourceManager resources{
	    assets, worker, {.hotReload = false, .pollInterval = {}}};
	Animation::RegisterRigLoader(resources);
	Animation::RegisterControlFileLoader(resources);
	constexpr int kElbows = 16;

	// Each elbow's shape weights, its hand sent to a place of its own.
	const auto run = [&](Jettison::Jobs::WorkerPool *pWorkers)
	{
		std::string text = "version: 3\nentities:\n";
		for (int elbow = 0; elbow < kElbows; ++elbow)
			text += "  - id: e" + std::to_string(elbow) +
			        "\n    mesh:\n      model: models/elbow.glb\n"
			        "    control: animations/elbow.control.yaml\n";
		Scene scene{&resources};
		scene.LoadText(text);
		entt::registry &registry = scene.Registry();
		const SceneUpdateSystem update{&resources, pWorkers};
		for (int load = 0; load < 2; ++load)
		{
			update.Update(registry, 0.0f);
			worker.WaitIdle();
			resources.Update();
		}
		for (int elbow = 0; elbow < kElbows; ++elbow)
			registry
			    .emplace<Animation::PoseTargetsComponent>(Find(registry, "e" + std::to_string(elbow)))
			    .limbs["hand"]
			    .position = {0.2f, 0.2f + 0.025f * static_cast<float>(elbow), 0.0f};
		for (int frame = 0; frame < 60; ++frame)
			update.Update(registry, 1.0f / 60.0f);
		std::vector<std::vector<float>> weights;
		for (int elbow = 0; elbow < kElbows; ++elbow)
			weights.push_back(
			    registry.get<Animation::SkeletonComponent>(Find(registry, "e" + std::to_string(elbow)))
			        .meshes.at(0)
			        .weights);
		return weights;
	};
	const std::vector<std::vector<float>> alone = run(nullptr);
	Jettison::Jobs::WorkerPool pool{4};
	CHECK(run(&pool) == alone);

	// The nearer its hand is to its shoulder, the more each is weighed.
	CHECK(alone.front().at(1) > 0.0f);
	for (std::size_t elbow = 1; elbow < alone.size(); ++elbow)
		CHECK(alone[elbow].at(1) > alone[elbow - 1].at(1));
}


TEST_CASE(
    "Scene: a control file's rule plays a blend space at the entity's locomotion, and a tag sits it")
{
	namespace Animation = Jettison::Animation;
	const Scratch scratch;
	scratch.Put("animations/walker.control.yaml", R"(version: 1
layers:
  - name: body
rules:
  - all: [body.seated]
    layer: body
    clip: Sit
    fade: 0
  - layer: body
    blend: animations/walker.blendspace.yaml
    fade: 0
)");
	scratch.Put("animations/walker.blendspace.yaml", R"(version: 1
axes: [speed]
samples:
  - {clip: Idle, at: [0]}
  - {clip: Walk, at: [1.2]}
  - {clip: Run, at: [3.5]}
)");
	{
		Jettison::Vfs::FileSystem assets;
		assets.AddMount({"base", JETTISON_TEST_CONTENT_DIR});
		assets.AddMount({"test", scratch.Directory()});
		Jettison::Jobs::IoWorker worker;
		Jettison::Resource::ResourceManager resources{
		    assets, worker, {.hotReload = false, .pollInterval = {}}};
		Animation::RegisterRigLoader(resources);
		Animation::RegisterControlFileLoader(resources);
		Animation::RegisterBlendSpaceLoader(resources);
		Jettison::Jobs::WorkerPool pool{4};
		Scene scene{&resources};
		scene.LoadText(R"(version: 3
entities:
  - id: walker
    mesh:
      model: models/walker.glb
    control: animations/walker.control.yaml
)");
		const SceneUpdateSystem update{&resources, &pool};
		auto &registry = scene.Registry();
		const entt::entity walker = Find(registry, "walker");
		const auto settle = [&]
		{
			for (int frame = 0; frame < 2; ++frame)
			{
				update.Update(registry, 0.0f);
				worker.WaitIdle();
				resources.Update();
			}
		};
		settle();
		const auto &player =
		    registry.get<Animation::AnimationControlComponent>(walker).layers[0].layer.player;
		CHECK(player.blendSpace == "animations/walker.blendspace.yaml");
		const auto hips = [&]
		{
			const auto &nodeNames = resources.TryGet(registry.get<RigComponent>(walker).rig)->nodeNames;
			const auto node =
			    static_cast<std::size_t>(std::ranges::find(nodeNames, "hips") - nodeNames.begin());
			return registry.get<Animation::SkeletonComponent>(walker).pose.nodes[node].translation;
		};

		// Still, it stands; walking, the blend's phase moves on; tagged seated, it sits, lower.
		update.Update(registry, 0.1f);
		CHECK(player.phase > 0.0f);
		const glm::vec3 standing = hips();
		registry.emplace<Animation::LocomotionComponent>(walker).velocity = {0.0f, 0.0f, 1.2f};
		const float phase = player.phase;
		update.Update(registry, 0.1f);
		CHECK(player.phase != phase);
		Jettison::Cues::HoldTag(registry, walker, "body.seated");
		update.Update(registry, 0.1f);
		CHECK(player.clipName == "Sit");
		CHECK(player.blendSpace.empty());
		CHECK(glm::length(hips() - standing) > 0.3f);
	}
}


TEST_CASE(
    "Scene: machines run on the workers as on the caller, and what a file asks for in vain is said "
    "once")
{
	namespace Animation = Jettison::Animation;
	const Scratch scratch;
	scratch.Put("animations/person.control.yaml", R"(version: 1
layers: [{name: body}]
rules: [{layer: body, machine: moves}]
machines:
  - name: moves
    states:
      - name: ground
        clip: Idle
        ways:
          - {to: jump, above: {rise: 1}, fade: 0.1}
          - {to: wave, all: [body.waving], above: {cheer: 1}}
      - name: jump
        clip: Jump
        loop: false
        ways:
          - {to: land, at: end}
          - {to: land, at: push}
      - name: land
        clip: Land
        loop: false
        ways: [{to: ground, at: end}]
      - {name: wave, clip: Wave}
)");
	const Jettison::Test::LogCapture log{"scene", Jettison::Core::Severity::Warning};
	Jettison::Vfs::FileSystem assets;
	assets.AddMount({"base", JETTISON_TEST_CONTENT_DIR});
	assets.AddMount({"test", scratch.Directory()});
	Jettison::Jobs::IoWorker worker;
	Jettison::Resource::ResourceManager resources{
	    assets, worker, {.hotReload = false, .pollInterval = {}}};
	Animation::RegisterRigLoader(resources);
	Animation::RegisterControlFileLoader(resources);
	Animation::RegisterBlendSpaceLoader(resources);
	Jettison::Jobs::WorkerPool pool{4};
	std::string text = "version: 3\nentities:\n";
	constexpr int kPeople = 12;
	for (int person = 0; person < kPeople; ++person)
		text += std::format(
		    "  - id: person-{}\n    mesh: {{model: models/person.glb}}\n"
		    "    control: animations/person.control.yaml\n",
		    person);
	const auto run = [&](Jettison::Jobs::WorkerPool *pPool)
	{
		Scene scene{&resources};
		scene.LoadText(text);
		const SceneUpdateSystem update{&resources, pPool};
		auto &registry = scene.Registry();
		for (int load = 0; load < 2; ++load)
		{
			update.Update(registry, 0.0f);
			worker.WaitIdle();
			resources.Update();
		}
		std::vector<glm::vec3> hips;
		for (int frame = 0; frame < 80; ++frame)
		{
			for (int person = 0; person < kPeople; ++person)
				registry
				    .get_or_emplace<Animation::ValuesComponent>(
				        Find(registry, std::format("person-{}", person)))
				    .values["rise"] = frame % 20 == person ? 2.0f : 0.0f;
			update.Update(registry, 1.0f / 64.0f);
			for (int person = 0; person < kPeople; ++person)
				for (const auto &node : registry
				                            .get<Animation::SkeletonComponent>(
				                                Find(registry, std::format("person-{}", person)))
				                            .pose.nodes)
					hips.push_back(node.translation);
		}
		const std::vector<std::string> lines = DescribeControl(registry, Find(registry, "person-0"));
		REQUIRE(lines.size() > 4);
		CHECK(lines[0].starts_with("body: moves "));
		CHECK(Jettison::Test::Contains(lines, "  ground to jump after "));
		CHECK(Jettison::Test::Contains(lines, ": rise above 1"));
		CHECK(Jettison::Test::Contains(lines, ": Jump ended"));
		CHECK(lines.back() == "NOT SET by the game: cheer");
		CHECK(DescribeControl(registry, registry.create()).empty());
		return hips;
	};
	const std::vector<glm::vec3> alone = run(nullptr);

	// Twelve people of one file, and each fault said once: a clip its model has not, an event its clip
	// has not, and a value the game never set.
	CHECK(log.Messages().size() == 3);
	CHECK(log.Contains(
	    "Control file 'animations/person.control.yaml', machine 'moves', state 'wave' plays clip "
	    "'Wave', "
	    "which models/person.glb does not have"));
	CHECK(log.Contains("state 'jump' waits for event 'push', which its clip 'Jump' in"));
	CHECK(log.Contains("asks for value 'cheer', which the game has not set on models/person.glb"));
	CHECK(run(&pool) == alone);
}


TEST_CASE("Scene: a model a game builds without its rig, which is not drawn, is warned of once")
{
	namespace Core = Jettison::Core;
	const Jettison::Test::LogCapture warnings{{}, Core::Severity::Warning};
	Jettison::Vfs::FileSystem assets;
	assets.AddMount({"base", JETTISON_TEST_CONTENT_DIR});
	Jettison::Jobs::IoWorker worker;
	Jettison::Resource::ResourceManager resources{
	    assets, worker, {.hotReload = false, .pollInterval = {}}};
	Jettison::Animation::RegisterRigLoader(resources);
	const SceneUpdateSystem update{&resources};
	entt::registry registry;
	const auto add = [&](std::string model)
	{
		const entt::entity entity = registry.create();
		registry.emplace<TransformComponent>(entity);
		registry.emplace<MeshComponent>(entity).model = std::move(model);
		return entity;
	};

	// A model with its rig and a mesh of no model are nothing to warn of.
	registry.emplace<RigComponent>(
	    add("models/rigged.glb"), resources.Load<Jettison::Animation::Rig>("models/rigged.glb"));
	add("");
	update.Update(registry, 0.0f);
	const auto unrigged = [&]
	{
		return std::ranges::count_if(
		    warnings.Messages(), [](const std::string &message)
		    { return message.find("has no RigComponent") != std::string::npos; });
	};
	CHECK(unrigged() == 0);

	// Two entities of one model, over two frames, are one warning; another model is its own.
	add("models/ship.glb");
	add("models/ship.glb");
	update.Update(registry, 0.0f);
	update.Update(registry, 0.0f);
	CHECK(unrigged() == 1);
	add("models/station.glb");
	update.Update(registry, 0.0f);
	CHECK(unrigged() == 2);
	worker.WaitIdle();
}


TEST_CASE("Scene: a still model is posed once for all its things, and its rig let go with their holder")
{
	Jettison::Vfs::FileSystem assets;
	assets.AddMount({"base", JETTISON_TEST_CONTENT_DIR});
	Jettison::Jobs::IoWorker worker;
	Jettison::Resource::ResourceManager resources{
	    assets, worker, {.hotReload = false, .pollInterval = {}}};
	Jettison::Animation::RegisterRigLoader(resources);
	const SceneUpdateSystem update{&resources};
	Scene scene{&resources};
	entt::registry &registry = scene.Registry();
	const auto rig = resources.Load<Jettison::Animation::Rig>("models/arm.glb");
	const auto hold = [&]
	{
		const entt::entity holder = registry.create();
		registry.emplace<TransformComponent>(holder).translation = {100.0, 0.0, -20.0};
		StillModel still;
		still.model = "models/arm.glb";
		still.rig = resources.Load<Jettison::Animation::Rig>(still.model);
		still.places = std::make_shared<const std::vector<StillPlace>>(3);
		registry.emplace<StillThingsComponent>(holder).models.push_back(std::move(still));
		return holder;
	};
	const entt::entity holder = hold();
	const auto pose = [&]() -> const Jettison::Animation::SkeletonComponent &
	{ return registry.get<StillThingsComponent>(holder).models.front().pose; };
	update.Update(registry, 0.0f);
	CHECK(pose().restRevision == 0);
	worker.WaitIdle();
	resources.Update();
	update.Update(registry, 0.0f);
	REQUIRE(pose().restRevision == resources.RevisionOf(rig));

	// At rest as an entity of the model is, and not posed again while the rig stays as it is.
	const entt::entity entity = registry.create();
	registry.emplace<TransformComponent>(entity);
	registry.emplace<MeshComponent>(entity).model = "models/arm.glb";
	registry.emplace<RigComponent>(entity, resources.Load<Jettison::Animation::Rig>("models/arm.glb"));
	const auto *pMeshes = pose().meshes.data();
	update.Update(registry, 0.0f);
	const auto &alone = registry.get<Jettison::Animation::SkeletonComponent>(entity).meshes;
	REQUIRE(!alone.empty());
	REQUIRE(pose().meshes.size() == alone.size());
	CHECK(pose().meshes.data() == pMeshes);
	for (std::size_t mesh = 0; mesh < alone.size(); ++mesh)
	{
		CHECK(pose().meshes[mesh].mesh == alone[mesh].mesh);
		CHECK(pose().meshes[mesh].transform == alone[mesh].transform);
	}

	// The rig goes with the last to have it, whether its holder is destroyed or the scene cleared.
	resources.Release(rig);
	scene.Destroy(entity);
	CHECK(resources.TryGet(rig) != nullptr);
	SUBCASE("destroyed")
	{
		scene.Destroy(holder);
	}
	SUBCASE("cleared")
	{
		scene.Clear();
	}
	CHECK(resources.TryGet(rig) == nullptr);
}


TEST_CASE("Scene: a rig plays the base player it has now, its blend space or its clip")
{
	namespace Animation = Jettison::Animation;
	namespace Core = Jettison::Core;
	const Scratch scratch;
	scratch.Put("animations/walker.blendspace.yaml", R"(version: 1
axes: [speed]
samples:
  - {clip: Walk, at: [1.2]}
  - {clip: Run, at: [3.5]}
)");
	const Jettison::Test::LogCapture errors{{}, Core::Severity::Error};
	{
		Jettison::Vfs::FileSystem assets;
		assets.AddMount({"base", JETTISON_TEST_CONTENT_DIR});
		assets.AddMount({"test", scratch.Directory()});
		Jettison::Jobs::IoWorker worker;
		Jettison::Resource::ResourceManager resources{
		    assets, worker, {.hotReload = false, .pollInterval = {}}};
		Animation::RegisterRigLoader(resources);
		Animation::RegisterBlendSpaceLoader(resources);
		Jettison::Jobs::WorkerPool pool{4};
		Scene scene{&resources};
		scene.LoadText(R"(version: 3
entities:
  - id: blended
    mesh:
      model: models/walker.glb
  - id: late
    mesh:
      model: models/walker.glb
)");
		const SceneUpdateSystem update{&resources, &pool};
		auto &registry = scene.Registry();
		const entt::entity blended = Find(registry, "blended");
		const entt::entity late = Find(registry, "late");
		registry.emplace<Animation::AnimationPlayerComponent>(blended).blendSpace =
		    "animations/walker.blendspace.yaml";
		registry.emplace<Animation::LocomotionComponent>(blended).velocity = {0.0f, 0.0f, 1.2f};
		for (int frame = 0; frame < 2; ++frame)
		{
			update.Update(registry, 0.0f);
			worker.WaitIdle();
			resources.Update();
		}

		// A blend space and no clip, which is nothing to report.
		update.Update(registry, 0.1f);
		CHECK(registry.get<Animation::AnimationPlayerComponent>(blended).phase > 0.0f);
		CHECK(errors.Messages().empty());

		// A player added to a rig already posed at rest.
		auto &player = registry.emplace<Animation::AnimationPlayerComponent>(late);
		player.clipName = "Walk";
		update.Update(registry, 0.1f);
		CHECK(player.time == doctest::Approx(0.1f));
		CHECK(errors.Messages().empty());

		// A clip the rig lacks is reported as it is set, once, and the next one plays.
		player.clipName = "Fly";
		update.Update(registry, 0.1f);
		update.Update(registry, 0.1f);
		REQUIRE(errors.Messages().size() == 1);
		CHECK(errors.Messages()[0].find("plays clip 'Fly'") != std::string::npos);
		player.clipName = "Run";
		player.time = 0.0f;
		update.Update(registry, 0.1f);
		CHECK(player.time == doctest::Approx(0.1f));
		CHECK(errors.Messages().size() == 1);
	}
}


TEST_CASE("Scene: a control rig added beside a model, or removed, is found when the model reloads")
{
	namespace Animation = Jettison::Animation;
	const Scratch scratch;
	PutFaceModel(scratch);
	Jettison::Vfs::FileSystem assets;
	assets.AddMount({"test", scratch.Directory()});
	Jettison::Jobs::IoWorker worker;
	Jettison::Resource::ResourceManager resources{
	    assets, worker, {.hotReload = false, .pollInterval = {}}};
	Animation::RegisterRigLoader(resources);
	Animation::RegisterControlRigLoader(resources);
	Scene scene{&resources};
	scene.LoadText(R"(version: 3
entities:
  - id: a
    mesh:
      model: models/face.gltf
    animation:
      clip: talk
)");
	const SceneUpdateSystem update{&resources};
	auto &registry = scene.Registry();
	const auto settle = [&](bool reload)
	{
		if (reload)
			resources.ReloadAll();
		for (int frame = 0; frame < 4; ++frame)
		{
			update.Update(registry, 0.1f);
			worker.WaitIdle();
			resources.Update();
		}
	};
	settle(false);
	CHECK(registry.view<Animation::ControlRigComponent>().empty());

	// The sidecar a recook writes after the updater first saw the model is bound; it is let go when
	// the recook leaves it out.
	PutRig(scratch, "face.head.rig");
	settle(true);
	CHECK(registry.view<Animation::ControlRigComponent>().size() == 1);
	scratch.Remove("models/face.head.rig");
	settle(true);
	CHECK(registry.view<Animation::ControlRigComponent>().empty());
}


TEST_CASE("Scene: a control rig added or removed on its own is found at the next resource poll")
{
	namespace Animation = Jettison::Animation;
	const Scratch scratch;
	PutFaceModel(scratch);
	Jettison::Vfs::FileSystem assets;
	assets.AddMount({"test", scratch.Directory()});
	Jettison::Jobs::IoWorker worker;
	Jettison::Resource::ResourceManager resources{
	    assets, worker, {.hotReload = false, .pollInterval = {}}};
	Animation::RegisterRigLoader(resources);
	Animation::RegisterControlRigLoader(resources);
	Scene scene{&resources};
	scene.LoadText(R"(version: 3
entities:
  - id: a
    mesh:
      model: models/face.gltf
    animation:
      clip: talk
)");
	const SceneUpdateSystem update{&resources};
	auto &registry = scene.Registry();

	// The frames of a run with hot reload on, a poll each: no handle holds the sidecar's file and the
	// model's rig is not reloaded, which is all that finds it.
	const auto settle = [&]
	{
		for (int frame = 0; frame < 4; ++frame)
		{
			update.Update(registry, 0.1f);
			worker.WaitIdle();
			resources.Update();
			resources.CheckForChanges();
		}
	};
	settle();
	CHECK(registry.view<Animation::ControlRigComponent>().empty());
	PutRig(scratch, "face.head.rig");
	settle();
	CHECK(registry.view<Animation::ControlRigComponent>().size() == 1);
	scratch.Remove("models/face.head.rig");
	settle();
	CHECK(registry.view<Animation::ControlRigComponent>().empty());
}


TEST_CASE("Scene: a control rig swapped for another in one poll drives the pose, at the level set")
{
	namespace Animation = Jettison::Animation;
	const Scratch scratch;
	PutFaceModel(scratch);
	// The two sidecars' jaws drop by different amounts, so a pose says which of them made it.
	constexpr float kHeadDrop = 0.01f;
	constexpr float kBodyDrop = 0.03f;
	PutRig(scratch, "face.head.rig", kHeadDrop);
	Jettison::Vfs::FileSystem assets;
	assets.AddMount({"test", scratch.Directory()});
	Jettison::Jobs::IoWorker worker;
	Jettison::Resource::ResourceManager resources{
	    assets, worker, {.hotReload = false, .pollInterval = {}}};
	Animation::RegisterRigLoader(resources);
	Animation::RegisterControlRigLoader(resources);
	Scene scene{&resources};
	scene.LoadText(R"(version: 3
entities:
  - id: a
    mesh:
      model: models/face.gltf
    animation:
      clip: talk
)");
	const SceneUpdateSystem update{&resources};
	auto &registry = scene.Registry();
	const auto settle = [&]
	{
		for (int frame = 0; frame < 4; ++frame)
		{
			update.Update(registry, 0.1f);
			worker.WaitIdle();
			resources.Update();
			resources.CheckForChanges();
		}
	};
	settle();
	const entt::entity actor = Find(registry, "a");
	REQUIRE(registry.all_of<Animation::ControlRigComponent>(actor));
	// The fixture's two levels, 0 the finest: level 1 drops the jaw without turning it, level 0 turns
	// it too, so the pose tells the level it was evaluated at.
	constexpr std::uint16_t kLevel = 1;
	registry.get<Animation::ControlRigComponent>(actor).level = kLevel;
	constexpr std::size_t kJawNode = 2;
	constexpr float kJawRest = 0.1f;
	constexpr std::size_t kJawOpenShape = 2;
	const auto &pose = [&]() -> const Animation::Pose &
	{ return registry.get<Animation::SkeletonComponent>(actor).pose; };
	const auto jawDrop = [&] { return kJawRest - pose().nodes[kJawNode].translation.y; };
	const auto jawOpen = [&] { return pose().weights[0][kJawOpenShape]; };
	update.Update(registry, 0.1f);
	REQUIRE(jawOpen() > 0.0f);
	CHECK(jawDrop() == doctest::Approx(kHeadDrop * jawOpen()));

	// The head sidecar gone and a body one in its place, both at the first revision of their files
	// and one sidecar still: the count and the revisions are the same, the rig is not.
	scratch.Remove("models/face.head.rig");
	PutRig(scratch, "face.body.rig", kBodyDrop);
	settle();
	const auto bodyHandle = resources.Load<Animation::ControlRigFile>("models/face.body.rig");
	const Animation::ControlRigFile *pBody = resources.TryGet(bodyHandle);
	REQUIRE(pBody != nullptr);
	REQUIRE(registry.all_of<Animation::ControlRigComponent>(actor));
	const auto &binding = registry.get<Animation::ControlRigComponent>(actor);
	REQUIRE(binding.rigs.size() == 1);
	CHECK(&binding.rigs[0].state.Rig() == pBody->pRig.get());
	CHECK(binding.level == kLevel);
	// The body rig's jaw, at the level set: dropped by its amount, not turned.
	REQUIRE(jawOpen() > 0.0f);
	CHECK(jawDrop() == doctest::Approx(kBodyDrop * jawOpen()));
	CHECK(pose().nodes[kJawNode].rotation.x == doctest::Approx(0.0f));
}


TEST_CASE("Scene: a control rig whose sidecar is removed stops posing while its replacement fails")
{
	namespace Animation = Jettison::Animation;
	const Scratch scratch;
	PutFaceModel(scratch);
	constexpr float kHeadDrop = 0.01f;
	constexpr float kBodyDrop = 0.03f;
	PutRig(scratch, "face.head.rig", kHeadDrop);
	Jettison::Vfs::FileSystem assets;
	assets.AddMount({"test", scratch.Directory()});
	Jettison::Jobs::IoWorker worker;
	Jettison::Resource::ResourceManager resources{
	    assets, worker, {.hotReload = false, .pollInterval = {}}};
	Animation::RegisterRigLoader(resources);
	Animation::RegisterControlRigLoader(resources);
	Scene scene{&resources};
	scene.LoadText(R"(version: 3
entities:
  - id: a
    mesh:
      model: models/face.gltf
    animation:
      clip: talk
)");
	const SceneUpdateSystem update{&resources};
	auto &registry = scene.Registry();
	const auto settle = [&]
	{
		for (int frame = 0; frame < 4; ++frame)
		{
			update.Update(registry, 0.1f);
			worker.WaitIdle();
			resources.Update();
			resources.CheckForChanges();
		}
	};
	settle();
	const entt::entity actor = Find(registry, "a");
	REQUIRE(registry.all_of<Animation::ControlRigComponent>(actor));
	constexpr std::uint16_t kLevel = 1;
	registry.get<Animation::ControlRigComponent>(actor).level = kLevel;
	constexpr std::size_t kJawNode = 2;
	const auto &pose = [&]() -> const Animation::Pose &
	{ return registry.get<Animation::SkeletonComponent>(actor).pose; };
	update.Update(registry, 0.1f);
	REQUIRE(pose().nodeCover[kJawNode] > 0.0f);

	// The head sidecar gone and a body one in its place that does not load: nothing the removed rig
	// drove is posed, the level kept.
	scratch.Remove("models/face.head.rig");
	scratch.Put("models/face.body.rig", "unfinished sidecar");
	settle();
	const auto failed = resources.Load<Animation::ControlRigFile>("models/face.body.rig");
	REQUIRE(resources.StatusOf(failed) == Jettison::Resource::Status::Failed);
	CHECK(pose().nodeCover[kJawNode] == 0.0f);
	CHECK(registry.get<Animation::ControlRigComponent>(actor).level == kLevel);

	// Written whole, it is bound in place of the removed one, at the level kept.
	PutRig(scratch, "face.body.rig", kBodyDrop);
	settle();
	const auto &binding = registry.get<Animation::ControlRigComponent>(actor);
	REQUIRE(resources.StatusOf(failed) == Jettison::Resource::Status::Ready);
	REQUIRE(binding.rigs.size() == 1);
	CHECK(&binding.rigs[0].state.Rig() == resources.TryGet(failed)->pRig.get());
	CHECK(binding.level == kLevel);
	CHECK(pose().nodeCover[kJawNode] > 0.0f);
}


TEST_CASE("Scene: a model reloaded with a control rig still loading is not posed by the old binding")
{
	namespace Animation = Jettison::Animation;
	const Scratch scratch;
	PutFaceModel(scratch);
	PutRig(scratch, "face.head.rig");
	Jettison::Vfs::FileSystem assets;
	assets.AddMount({"test", scratch.Directory()});
	Jettison::Jobs::IoWorker worker;
	Jettison::Resource::ResourceManager resources{
	    assets, worker, {.hotReload = false, .pollInterval = {}}};
	Animation::RegisterRigLoader(resources);
	Animation::RegisterControlRigLoader(resources);
	Scene scene{&resources};
	scene.LoadText(R"(version: 3
entities:
  - id: a
    mesh:
      model: models/face.gltf
    animation:
      clip: talk
)");
	const SceneUpdateSystem update{&resources};
	auto &registry = scene.Registry();
	const entt::entity actor = Find(registry, "a");
	for (int frame = 0; frame < 4; ++frame)
	{
		update.Update(registry, 0.1f);
		worker.WaitIdle();
		resources.Update();
	}
	REQUIRE(registry.all_of<Animation::ControlRigComponent>(actor));
	const auto jawY = [&](std::size_t node)
	{ return registry.get<Animation::SkeletonComponent>(actor).pose.nodes[node].translation.y; };
	CHECK(jawY(2) < 0.1f);

	// The model recooked with a node ahead of the others, so every node after it moves up one, and a
	// body rig beside it. The frame its rig is in and the new sidecar is not loaded yet, the old
	// binding's node 2 is the new model's root, which the jaw's pose must not reach.
	std::string shifted = Animation::Fixture::ControlRigModel();
	const auto replace = [&](std::string_view from, std::string_view to)
	{
		const std::size_t at = shifted.find(from);
		REQUIRE(at != std::string::npos);
		shifted.replace(at, from.size(), to);
	};
	replace(
	    R"("nodes":[{"mesh":0,"name":"face"},{"name":"root","children":[2,3]},)",
	    R"("nodes":[{"name":"pad"},{"mesh":0,"name":"face"},{"name":"root","children":[3,4]},)");
	replace(R"("scenes":[{"nodes":[0,1]}])", R"("scenes":[{"nodes":[0,1,2]}])");
	replace(R"("target":{"node":0,)", R"("target":{"node":1,)");
	scratch.Put("models/face.gltf", shifted);
	PutRig(scratch, "face.body.rig");
	resources.ReloadAll();
	worker.WaitIdle();
	resources.Update();
	update.Update(registry, 0.1f);
	const auto &binding = registry.get<Animation::ControlRigComponent>(actor);
	REQUIRE(binding.rigs.size() == 1);
	REQUIRE(binding.revision < resources.RevisionOf(registry.get<RigComponent>(actor).rig));
	REQUIRE(registry.get<Animation::SkeletonComponent>(actor).pose.nodes.size() == 5);
	CHECK(jawY(2) == 0.0f);

	// Bound again once the sidecar is in, to the new node order: the jaw, now node 3, is posed.
	for (int frame = 0; frame < 4; ++frame)
	{
		update.Update(registry, 0.1f);
		worker.WaitIdle();
		resources.Update();
	}
	CHECK(registry.get<Animation::ControlRigComponent>(actor).rigs.size() == 2);
	CHECK(jawY(2) == 0.0f);
	CHECK(jawY(3) < 0.1f);
}


TEST_CASE("Scene: a model's control rig beside it is driven by its clip, alike on the workers and off")
{
	namespace Animation = Jettison::Animation;
	const Scratch scratch;
	PutFaceModel(scratch);
	PutRig(scratch, "face.head.rig");
	const auto run = [&](Jettison::Jobs::WorkerPool *pWorkers)
	{
		Jettison::Vfs::FileSystem assets;
		assets.AddMount({"test", scratch.Directory()});
		Jettison::Jobs::IoWorker worker;
		Jettison::Resource::ResourceManager resources{
		    assets, worker, {.hotReload = false, .pollInterval = {}}};
		Animation::RegisterRigLoader(resources);
		Animation::RegisterControlRigLoader(resources);
		Scene scene{&resources};
		scene.LoadText(R"(version: 3
entities:
  - id: a
    mesh:
      model: models/face.gltf
    animation:
      clip: talk
  - id: b
    mesh:
      model: models/face.gltf
    animation:
      clip: talk
      speed: 0.5
)");
		const SceneUpdateSystem update{&resources, pWorkers};
		auto &registry = scene.Registry();
		update.Update(registry, 0.0f);
		worker.WaitIdle();
		resources.Update();
		update.Update(registry, 0.0f);
		worker.WaitIdle();
		resources.Update();

		// b's mouthSmileL set by name, as the console's shape command sets it.
		const entt::entity b = Find(registry, "b");
		registry.emplace<Animation::ShapeWeightsComponent>(b)
		    .weights["ctrl.CTRL_expressions.mouthSmileL"] = 0.8f;
		for (int frame = 0; frame < 5; ++frame)
			update.Update(registry, 0.1f);
		std::vector<Animation::SkeletonComponent> skeletons;
		for (const entt::entity entity : {Find(registry, "a"), b})
		{
			REQUIRE(registry.all_of<Animation::ControlRigComponent>(entity));
			skeletons.push_back(registry.get<Animation::SkeletonComponent>(entity));
		}
		return skeletons;
	};
	Jettison::Jobs::WorkerPool pool{4};
	const auto alone = run(nullptr);
	const auto shared = run(&pool);

	// Half a second in, a's jawOpen at 0.5: its jaw 5 mm down; b's at 0.25 with the corrective, 0.2.
	REQUIRE(alone.size() == 2);
	CHECK(alone[0].pose.nodes[2].translation.y == doctest::Approx(0.095f));
	CHECK(alone[0].meshes[0].weights[0] == doctest::Approx(0.5f));
	CHECK(alone[0].meshes[0].weights[1] == 0.0f);
	CHECK(alone[1].pose.nodes[2].translation.y == doctest::Approx(0.0975f));
	CHECK(alone[1].meshes[0].weights[1] == doctest::Approx(0.2f));
	for (std::size_t index = 0; index < alone.size(); ++index)
	{
		const auto &one = alone[index].pose;
		const auto &other = shared[index].pose;
		REQUIRE(one.nodes.size() == other.nodes.size());
		for (std::size_t node = 0; node < one.nodes.size(); ++node)
		{
			CHECK(one.nodes[node].parent == other.nodes[node].parent);
			CHECK(one.nodes[node].translation == other.nodes[node].translation);
			CHECK(one.nodes[node].rotation == other.nodes[node].rotation);
			CHECK(one.nodes[node].scale == other.nodes[node].scale);
		}
		CHECK(alone[index].meshes[0].weights == shared[index].meshes[0].weights);
		CHECK(alone[index].meshes[0].regions == shared[index].meshes[0].regions);
	}
}


TEST_CASE("Scene: the active camera is the first camera marked active")
{
	entt::registry registry;
	CHECK(Jettison::Scene::ActiveCamera(registry) == entt::null);
	const entt::entity off = registry.create();
	registry.emplace<Jettison::Scene::CameraComponent>(off).active = false;
	CHECK(Jettison::Scene::ActiveCamera(registry) == entt::null);
	const entt::entity on = registry.create();
	registry.emplace<Jettison::Scene::CameraComponent>(on);
	CHECK(Jettison::Scene::ActiveCamera(registry) == on);
}
