// What the renderer changes of the display and its ray-traced paths while it runs (IRenderer::SetPaths,
// SetFullscreen, SetTextureBudget): offscreen, so the swapchain's modes are not here but in a run under
// Xvfb (docs/rendering.md, "Presenting").

#include <jettison/render/IRenderer.h>

#include <doctest/doctest.h>

#include <GLFW/glfw3.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <filesystem>
#include <format>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include <glm/ext/matrix_transform.hpp>

#include <jettison/core/File.h>
#include <jettison/jobs/IoWorker.h>
#include <jettison/jobs/WorkerPool.h>
#include <jettison/render/DebugDraw.h>
#include <jettison/render/Overlay.h>
#include <jettison/render/Texture.h>
#include <jettison/resource/ResourceManager.h>
#include <jettison/scene/Components.h>
#include <jettison/scene/Scene.h>
#include <jettison/test/LogCapture.h>
#include <jettison/test/Scratch.h>
#include <jettison/vfs/FileSystem.h>

#include "DeviceFixture.h"
#include "vulkan/Window.h"

using namespace Jettison;
using namespace Jettison::Render;

namespace
{
// A box over a floor in the sun: a shadow, a crease and, the floor's material being smooth, a mirror.
class Bench : public Test::Scratch
{
  public:
	explicit Bench(const RendererOptions &options) : Test::Scratch{"display-state-tests"}
	{
		files.AddMount({"assets", JETTISON_ENGINE_ASSET_DIR, false});
		std::filesystem::create_directories(Path("base"));
		files.AddMount({"base", Path("base"), false});
		Put("base/materials/mirror.material.yaml",
		    "version: 1\nprogram: mesh\nparameters:\n"
		    "  - {name: baseColor, value: [0.8, 0.8, 0.8, 1]}\n"
		    "  - {name: metallicRoughness, value: [1, 0.05, 0, 0]}\n");
		Put("base/materials/skin.material.yaml",
		    "version: 1\nprogram: mesh\nparameters:\n"
		    "  - {name: skin, value: [0.002, 0.0004, 0.0002, 1]}\n");
		// Hair cards of one alpha, by soft coverage's gain of 2: half there, and three parts in a
		// hundred.
		for (const auto &[name, alpha] : {std::pair{"strand", "0.25"}, std::pair{"wisp", "0.015"}})
			Put(std::format("base/materials/{}.material.yaml", name),
			    std::format(
			        "version: 1\nprogram: mesh\nparameters:\n"
			        "  - {{name: baseColor, value: [0.8, 0.7, 0.6, {}]}}\n"
			        "  - {{name: hair, value: [1, 1, 1, 1]}}\n"
			        "  - {{name: alphaTest, value: [0.33, 2, 0, 0]}}\n",
			        alpha));
		pRenderer = OffscreenRenderer(files, resources, workers, options);
		if (!pRenderer)
			return;
		pRenderer->SetBloom(0.0f);
		pRenderer->SetFadeInSeconds(0.0f);
		entt::registry &registry = scene.Registry();
		registry.storage<Scene::HiddenComponent>();
		registry.emplace<Scene::CameraComponent>(
		    registry.create(),
		    Scene::CameraComponent{.position = {0.0, 2.0, 6.0}, .rotation = {-0.3f, 0.0f, 0.0f}});
		const entt::entity sun = registry.create();
		registry.emplace<Scene::SunComponent>(sun, Scene::SunComponent{.intensity = 3.0f});
		registry.emplace<Scene::WorldTransformComponent>(sun).matrix =
		    glm::translate(glm::dmat4{1.0}, {1.0e11, 1.0e11, 1.0e11});
		Box({0.0, -1.0, 0.0}, {10.0, 0.5, 10.0}, "materials/mirror.material.yaml");
		Box({0.0, 0.5, 0.0}, {1.0, 1.0, 1.0}, "");
	}


	void Box(const glm::dvec3 &place, const glm::dvec3 &size, const std::string &material)
	{
		entt::registry &registry = scene.Registry();
		const entt::entity box = registry.create();
		auto &mesh = registry.emplace<Scene::MeshComponent>(box);
		mesh.shape = Scene::Shape::Box;
		mesh.material = material;
		registry.emplace<Scene::WorldTransformComponent>(box).matrix =
		    glm::scale(glm::translate(glm::dmat4{1.0}, place), size);
	}


	// The last of a few frames, as its screenshot wrote it.
	std::vector<std::byte> Shot()
	{
		const std::filesystem::path path = Path("shot.png");
		for (int frame = 0; frame < 6; ++frame)
		{
			worker.WaitIdle();
			resources.Update();
			if (frame == 5)
				pRenderer->RequestScreenshot(path);
			pRenderer->BeginUi();
			pRenderer->EndUi();
			(void)pRenderer->Render(scene, {}, {}, {}, 0.0);
		}
		pRenderer->Finish();
		return DecodeImageTopLevel(Core::ReadFile(path), false, "shot.png").bytes;
	}

	Vfs::FileSystem files;
	Jobs::IoWorker worker;
	Jobs::WorkerPool workers{2};
	Resource::ResourceManager resources{files, worker, {.hotReload = false}};
	Scene::Scene scene{&resources};
	Test::LogCapture warnings{"render", Core::Severity::Warning};
	std::unique_ptr<IRenderer> pRenderer;
};

constexpr std::uint32_t kWidth = 320;
constexpr std::uint32_t kHeight = 180;


RendererOptions Traced(const PathSettings &paths)
{
	RendererOptions options;
	options.windowWidth = kWidth;
	options.windowHeight = kHeight;
	options.ambientOcclusion = true;
	options.paths = paths;
	return options;
}
} // namespace


TEST_CASE("Display state: ray-traced paths go off and on between frames, as a run started so draws")
{
	const PathSettings all{.rayShadows = true, .rayOcclusion = true, .rayReflections = true};
	std::vector<std::byte> traced;
	std::vector<std::byte> none;
	{
		Bench bench{Traced(all)};
		if (!bench.pRenderer || !bench.pRenderer->Paths().rayTracing.enabled)
			return;
		IRenderer &renderer = *bench.pRenderer;
		traced = bench.Shot();
		CHECK(renderer.GetFrameStats().raySun);
		CHECK(renderer.GetFrameStats().rayOcclusion);
		CHECK(renderer.GetFrameStats().rayReflections);

		PathSettings fewer = all;
		fewer.rayReflections = false;
		renderer.SetPaths(fewer);
		CHECK(bench.Shot() != traced);
		CHECK(renderer.GetFrameStats().raySun);
		CHECK_FALSE(renderer.GetFrameStats().rayReflections);

		fewer = all;
		fewer.rayTracing = false;
		renderer.SetPaths(fewer);
		none = bench.Shot();
		CHECK_FALSE(renderer.GetFrameStats().raySun);
		CHECK_FALSE(renderer.GetFrameStats().rayOcclusion);
		CHECK_FALSE(renderer.Paths().rayReflections.enabled);

		renderer.SetPaths(all);
		CHECK(bench.Shot() == traced);
		CHECK(bench.warnings.Messages().empty());
	}

	// The same frame as a run that never traced, whose paths then cannot be turned on.
	Bench bench{Traced({.rayTracing = false})};
	REQUIRE(bench.pRenderer);
	CHECK(bench.Shot() == none);
	bench.pRenderer->SetPaths(all);
	CHECK_FALSE(bench.pRenderer->Paths().rayTracing.enabled);
	CHECK(bench.pRenderer->PathsFor(all).rayReflections.enabled);
	CHECK(bench.Shot() == none);
	CHECK(bench.warnings.Messages().empty());
}


TEST_CASE("Display state: a frame that traces draws the close map alone, and only for skin it reaches")
{
	Bench bench{Traced({.rayShadows = true})};
	if (!bench.pRenderer || !bench.pRenderer->Paths().rayTracing.enabled)
		return;
	const std::array<std::uint32_t, kShadowMaps> &casters =
	    bench.pRenderer->GetFrameStats().shadowCasters;
	const std::array<std::uint32_t, kShadowMaps> none{};

	// Skin past its end, 1.5 m, and then something near that is not skin.
	bench.Box({2.0, 0.5, 0.0}, {0.2, 0.2, 0.2}, "materials/skin.material.yaml");
	bench.Box({0.4, 1.7, 5.0}, {0.1, 0.1, 0.1}, "materials/mirror.material.yaml");
	(void)bench.Shot();
	CHECK(bench.pRenderer->GetFrameStats().raySun);
	CHECK(casters == none);

	bench.Box({0.0, 1.7, 5.0}, {0.1, 0.1, 0.1}, "materials/skin.material.yaml");
	(void)bench.Shot();
	CHECK(bench.pRenderer->GetFrameStats().raySun);
	CHECK(casters[kCloseShadowMap] > 0);
	CHECK(
	    std::all_of(
	        casters.begin(), casters.begin() + kShadowCascades,
	        [](std::uint32_t count) { return count == 0; }));
	CHECK(bench.warnings.Messages().empty());
}


TEST_CASE("Display state: hair goes to its best and back between frames, as a run started so draws it")
{
	const PathSettings traced{.rayShadows = true, .rayOcclusion = true};
	for (const Antialiasing antialiasing : {Antialiasing::Msaa, Antialiasing::Temporal})
	{
		RendererOptions options = Traced(traced);
		options.antialiasing = antialiasing;
		const auto dress = [](Bench &bench)
		{
			// Near enough for a fringe (alpha_test.glsl's kFringeFades).
			bench.Box({-0.06, 1.9, 5.7}, {0.04, 0.04, 0.04}, "materials/strand.material.yaml");
			bench.Box({0.06, 1.9, 5.7}, {0.04, 0.04, 0.04}, "materials/wisp.material.yaml");
		};
		std::vector<std::byte> best;
		{
			Bench bench{options};
			if (!bench.pRenderer)
				return;
			dress(bench);
			const std::vector<std::byte> everyday = bench.Shot();
			CHECK_FALSE(bench.pRenderer->GetCinematicHair());
			bench.pRenderer->SetCinematicHair(true);
			best = bench.Shot();
			CHECK(best != everyday);
			bench.pRenderer->SetCinematicHair(false);
			if (antialiasing == Antialiasing::Msaa)
				CHECK(bench.Shot() == everyday);
			CHECK(bench.warnings.Messages().empty());
		}
		options.cinematicHair = true;
		Bench bench{options};
		dress(bench);
		if (antialiasing == Antialiasing::Msaa)
			CHECK(bench.Shot() == best);
	}
}


TEST_CASE("Display state: a budget is held to the device's memory, and offscreen offers no display")
{
	RendererOptions options = Traced({});
	options.geometryBudget = ~std::uint64_t{0};
	Bench bench{options};
	if (!bench.pRenderer)
		return;
	const DisplayState state = bench.pRenderer->GetDisplayState();
	CHECK(state.deviceMemory > 0);
	CHECK(state.geometryBudget == state.deviceMemory);
	CHECK(state.textureBudget == kDefaultTextureBudget);
	CHECK(state.vsyncOffered.empty());
	CHECK_FALSE(state.canFullscreen);
	CHECK(bench.warnings.Messages().empty());
	constexpr std::uint64_t kBudget = std::uint64_t{256} << 20;
	bench.pRenderer->SetTextureBudget(kBudget);
	bench.Shot();
	CHECK(bench.pRenderer->GetDisplayState().textureBudget == kBudget);
	CHECK(bench.pRenderer->GetFrameStats().textureBudget == kBudget);
}


TEST_CASE("Window: fullscreen is the monitor's size from the start, and a window again as it was")
{
	// GLFW's null platform has one monitor, of 1920 by 1080.
	{
		Window window;
		window.Init(true, 640, 480);
		glfwSetWindowPos(window.GetGLFWWindow(), 30, 40);
		CHECK_FALSE(window.IsFullscreen());
		window.SetFullscreen(true);
		CHECK(window.IsFullscreen());
		CHECK(window.GetWindowExtents().width == 1920);
		CHECK(window.GetWindowExtents().height == 1080);
		window.SetFullscreen(false);
		CHECK_FALSE(window.IsFullscreen());
		CHECK(window.GetWindowExtents().width == 640);
		CHECK(window.GetWindowExtents().height == 480);
		int x = 0;
		int y = 0;
		glfwGetWindowPos(window.GetGLFWWindow(), &x, &y);
		CHECK(x == 30);
		CHECK(y == 40);
	}
	Window window;
	window.Init(true, 640, 480, true);
	CHECK(window.IsFullscreen());
	CHECK_FALSE(window.HasBeenResized());
	CHECK(window.GetWindowExtents().width == 1920);
	window.SetFullscreen(false);
	CHECK(window.GetWindowExtents().width == 640);
}
