#include <jettison/render/IRenderer.h>

#include <doctest/doctest.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <memory>
#include <span>
#include <string>
#include <utility>
#include <vector>

#include <glm/ext/matrix_transform.hpp>
#include <glm/glm.hpp>

#include <jettison/core/File.h>
#include <jettison/jobs/IoWorker.h>
#include <jettison/jobs/WorkerPool.h>
#include <jettison/render/DebugDraw.h>
#include <jettison/render/FrameStats.h>
#include <jettison/render/Overlay.h>
#include <jettison/render/Screen.h>
#include <jettison/render/Texture.h>
#include <jettison/resource/ResourceManager.h>
#include <jettison/scene/Components.h>
#include <jettison/scene/Scene.h>
#include <jettison/test/LogCapture.h>
#include <jettison/test/Scratch.h>
#include <jettison/vfs/FileSystem.h>

#include "DeviceFixture.h"
#include "vulkan/ScreenRenderer.h"

using namespace Jettison;
using namespace Jettison::Render;

namespace
{
constexpr std::uint32_t kScreenPixels = 64;
constexpr float kScreenSide = static_cast<float>(kScreenPixels);
constexpr double kCameraDistance = 8.0;

// A surface that gives no light but its screen's, and one whose screen the whole frame covers.
constexpr const char *kScreenMaterial = "version: 1\nprogram: mesh\nparameters:\n"
                                        "  - {name: baseColor, value: [0, 0, 0, 1]}\n"
                                        "  - {name: emissive, value: [1, 1, 1, 1000]}\n"
                                        "textures:\n  - {slot: emissive, screen: face}\n";
constexpr const char *kMaterialPath = "materials/display.material.yaml";

using Colour = std::array<std::uint8_t, 4>;
constexpr Colour kRed{255, 0, 0, 255};
constexpr Colour kGreen{0, 255, 0, 255};
constexpr Colour kBlue{0, 0, 255, 255};


std::array<OverlayVertex, 4> Quad(Colour colour)
{
	return {
	    {{{0.0f, 0.0f}, colour, {0.0f, 0.0f}},
	     {{kScreenSide, 0.0f}, colour, {1.0f, 0.0f}},
	     {{kScreenSide, kScreenSide}, colour, {1.0f, 1.0f}},
	     {{0.0f, kScreenSide}, colour, {0.0f, 1.0f}}}};
}

constexpr std::array<std::uint32_t, 6> kQuadIndices{0, 1, 2, 0, 2, 3};


void Fill(Overlay &overlay, Colour colour, OverlayTextureId texture = kNoOverlayTexture)
{
	overlay.Clear();
	overlay.Draw(Quad(colour), kQuadIndices, {0.0f, 0.0f}, texture);
}

// A frame's pixels, as the screenshot wrote them.
struct Pixels
{
	TextureData pixels;

	glm::ivec3 At(std::uint32_t x, std::uint32_t y) const
	{
		const std::size_t at = (std::size_t{y} * pixels.width + x) * 4;
		return {
		    std::to_integer<int>(pixels.bytes[at]), std::to_integer<int>(pixels.bytes[at + 1]),
		    std::to_integer<int>(pixels.bytes[at + 2])};
	}

	// Where a box's face toward the camera is centred, the box that far across from the middle.
	glm::ivec3 AtBox(double across) const
	{
		const double pixelsPerMetre = pixels.height * 0.5 / (kCameraDistance - 1.0);
		return At(
		    static_cast<std::uint32_t>(pixels.width * 0.5 + across * pixelsPerMetre),
		    pixels.height / 2);
	}
};

// The whole renderer offscreen, on the device the suite's others take, over boxes whose one material
// names a screen.
class Stage : public Test::Scratch
{
  public:
	explicit Stage(const RendererOptions &options = {}) : Test::Scratch{"screen-renderer-tests"}
	{
		files.AddMount({"assets", JETTISON_ENGINE_ASSET_DIR, false});
		std::filesystem::create_directories(Path("base"));
		files.AddMount({"base", Path("base"), false});
		Put(std::string{"base/"} + kMaterialPath, kScreenMaterial);
		pRenderer = OffscreenRenderer(files, resources, workers, options);
		if (!pRenderer)
			return;
		pRenderer->SetBloom(0.0f);
		entt::registry &registry = scene.Registry();

		// The scene update's, not run here: the draws are collected past those hidden.
		registry.storage<Scene::HiddenComponent>();
		registry.emplace<Scene::CameraComponent>(
		    registry.create(), Scene::CameraComponent{
		                           .position = {0.0, 0.0, kCameraDistance},
		                           .rotation = glm::vec3{0.0f},
		                           .verticalFovDegrees = 90.0f});
	}


	entt::entity Box(double across, std::vector<Scene::ScreenPlace> places)
	{
		entt::registry &registry = scene.Registry();
		const entt::entity box = registry.create();
		auto &mesh = registry.emplace<Scene::MeshComponent>(box);
		mesh.shape = Scene::Shape::Box;
		mesh.material = kMaterialPath;
		registry.emplace<Scene::WorldTransformComponent>(box);
		Move(box, across);
		registry.emplace<Scene::ScreensComponent>(box, Scene::ScreensComponent{std::move(places)});
		return box;
	}


	void Move(entt::entity box, double across)
	{
		scene.Registry().get<Scene::WorldTransformComponent>(box).matrix =
		    glm::translate(glm::dmat4{1.0}, {across, 0.0, 0.0});
	}


	// A frame, and how many screens it drew again.
	std::uint32_t Frame()
	{
		worker.WaitIdle();
		resources.Update();
		pRenderer->BeginUi();
		pRenderer->EndUi();
		pRenderer->Render(scene, {}, frameUi, sources, 0.0);
		return pRenderer->GetFrameStats().screensDrawn;
	}


	// Frames with no screens yet, until the scene's material is in.
	void Settle()
	{
		const std::vector<ScreenSource> kept = std::exchange(sources, {});
		for (int frame = 0; frame < 4; ++frame)
			CHECK(Frame() == 0);
		sources = kept;
	}


	Pixels Shot()
	{
		const std::filesystem::path path = Path("shot.png");
		pRenderer->RequestScreenshot(path);
		Frame();
		pRenderer->Finish();
		return {DecodeImageTopLevel(Core::ReadFile(path), false, "shot.png")};
	}

	Vfs::FileSystem files;
	Jobs::IoWorker worker;
	Jobs::WorkerPool workers{2};
	Resource::ResourceManager resources{files, worker, {.hotReload = false}};
	Scene::Scene scene{&resources};
	Overlay frameUi;
	std::vector<ScreenSource> sources;

	Test::LogCapture warnings{"render", Core::Severity::Warning};

	// Null where there is no device.
	std::unique_ptr<IRenderer> pRenderer;
};


bool Mostly(const glm::ivec3 &pixel, int channel)
{
	const int other = std::max(pixel[(channel + 1) % 3], pixel[(channel + 2) % 3]);
	return pixel[channel] > 60 && pixel[channel] > 2 * other;
}


bool Black(const glm::ivec3 &pixel)
{
	return pixel.r < 8 && pixel.g < 8 && pixel.b < 8;
}
} // namespace


TEST_CASE("Screens: two boxes of one material show a screen each, one dims, and one with none is off")
{
	Stage stage;
	if (!stage.pRenderer)
		return;
	Overlay left;
	Overlay right;
	Fill(left, kRed);
	Fill(right, kGreen);
	stage.sources = {
	    {{0, 1}, kScreenPixels, kScreenPixels, &left, 1},
	    {{1, 1}, kScreenPixels, kScreenPixels, &right, 1}};
	const entt::entity red = stage.Box(-3.0, {{"face", {0, 1}}});
	stage.Box(0.0, {});
	stage.Box(3.0, {{"another", {0, 1}}, {"face", {1, 1}}});
	stage.Settle();
	CHECK(stage.Frame() == 2);
	const Pixels bright = stage.Shot();
	CHECK(Mostly(bright.AtBox(-3.0), 0));
	CHECK(Black(bright.AtBox(0.0)));
	CHECK(Mostly(bright.AtBox(3.0), 1));

	// A brightness is the draw's, so nothing is drawn again; at 0 it is off, and so is another place.
	auto &places = stage.scene.Registry().get<Scene::ScreensComponent>(red).places;
	places[0].brightness = 0.2f;
	CHECK(stage.Frame() == 0);
	const Pixels dim = stage.Shot();
	CHECK(dim.AtBox(-3.0).r < bright.AtBox(-3.0).r - 40);
	CHECK(dim.AtBox(-3.0).r > 20);
	places[0].brightness = 0.0f;
	CHECK(Black(stage.Shot().AtBox(-3.0)));
	places[0] = {"elsewhere", {0, 1}};
	CHECK(Black(stage.Shot().AtBox(-3.0)));
	CHECK(stage.warnings.Messages().empty());
}


TEST_CASE("Screens: one is drawn again only when it changed, and only while the view has it")
{
	Stage stage;
	if (!stage.pRenderer)
		return;
	Overlay overlay;
	Fill(overlay, kRed);
	stage.sources = {{{0, 1}, kScreenPixels, kScreenPixels, &overlay, 1}};
	const entt::entity box = stage.Box(0.0, {{"face", {0, 1}}});
	stage.Settle();
	CHECK(stage.Frame() == 1);
	for (int frame = 0; frame < 4; ++frame)
		CHECK(stage.Frame() == 0);

	Fill(overlay, kGreen);
	stage.sources[0].revision = 2;
	CHECK(stage.Frame() == 1);
	CHECK(stage.Frame() == 0);
	CHECK(Mostly(stage.Shot().AtBox(0.0), 1));

	constexpr double kOutOfView = 500.0;
	stage.Move(box, kOutOfView);
	Fill(overlay, kBlue);
	stage.sources[0].revision = 3;
	CHECK(stage.Frame() == 0);
	CHECK(stage.Frame() == 0);
	stage.Move(box, 0.0);
	CHECK(stage.Frame() == 1);
	CHECK(Mostly(stage.Shot().AtBox(0.0), 2));

	// A layer saved as a texture is saved out of the view too, since the lists after it draw the
	// texture and do not save it again.
	stage.Move(box, kOutOfView);
	overlay.Clear();
	overlay.SetScissor(
	    OverlayRect{0, 0, static_cast<int>(kScreenPixels), static_cast<int>(kScreenPixels)});
	overlay.PushLayer();
	overlay.Draw(Quad(kGreen), kQuadIndices, {0.0f, 0.0f}, kNoOverlayTexture);
	const OverlayTextureId saved = overlay.SaveLayerAsTexture();
	overlay.PopLayer();
	stage.sources[0].revision = 4;
	CHECK(stage.Frame() == 1);
	Fill(overlay, {255, 255, 255, 255}, saved);
	stage.sources[0].revision = 5;
	CHECK(stage.Frame() == 0);
	stage.Move(box, 0.0);
	CHECK(stage.Frame() == 1);
	CHECK(Mostly(stage.Shot().AtBox(0.0), 1));
	CHECK(stage.warnings.Messages().empty());
}


TEST_CASE(
    "Screens: one gone with frames in flight is off, and the next in its slot is not shown for it")
{
	Stage stage;
	if (!stage.pRenderer)
		return;
	Overlay overlay;
	Fill(overlay, kRed);
	stage.sources = {{{0, 1}, kScreenPixels, kScreenPixels, &overlay, 1}};
	const entt::entity box = stage.Box(0.0, {{"face", {0, 1}}});
	stage.Settle();
	stage.Frame();
	const std::uint64_t held = stage.pRenderer->GetFrameStats().textureBytes;
	stage.Frame();
	stage.sources.clear();
	stage.Frame();
	CHECK(Black(stage.Shot().AtBox(0.0)));

	Fill(overlay, kGreen);
	stage.sources = {{{0, 2}, kScreenPixels, kScreenPixels, &overlay, 2}};
	CHECK(stage.Frame() == 0);
	CHECK(Black(stage.Shot().AtBox(0.0)));
	stage.scene.Registry().get<Scene::ScreensComponent>(box).places[0].screen = {0, 2};
	CHECK(stage.Frame() == 1);
	CHECK(Mostly(stage.Shot().AtBox(0.0), 1));

	// Made and gone each frame, with the frames before still in flight, each frees what it held.
	for (std::uint32_t generation = 3; generation < 12; ++generation)
	{
		stage.sources[0].screen = {0, generation};
		stage.scene.Registry().get<Scene::ScreensComponent>(box).places[0].screen = {0, generation};
		CHECK(stage.Frame() == 1);
	}
	for (int frame = 0; frame < 4; ++frame)
		stage.Frame();
	CHECK(stage.pRenderer->GetFrameStats().textureBytes == held);
	CHECK(stage.warnings.Messages().empty());
}


TEST_CASE(
    "Screens: a translucent layer drawn from its saved texture is the colour it was drawn directly")
{
	Stage stage;
	if (!stage.pRenderer)
		return;
	constexpr Colour kHalfRed{128, 0, 0, 128};
	Overlay overlay;
	Fill(overlay, kHalfRed);
	stage.sources = {{{0, 1}, kScreenPixels, kScreenPixels, &overlay, 1}};
	stage.Box(0.0, {{"face", {0, 1}}});
	stage.Settle();
	const glm::ivec3 direct = stage.Shot().AtBox(0.0);
	REQUIRE(direct.r > 60);

	overlay.Clear();
	overlay.SetScissor(
	    OverlayRect{0, 0, static_cast<int>(kScreenPixels), static_cast<int>(kScreenPixels)});
	overlay.PushLayer();
	overlay.Draw(Quad(kHalfRed), kQuadIndices, {0.0f, 0.0f}, kNoOverlayTexture);
	const OverlayTextureId saved = overlay.SaveLayerAsTexture();
	overlay.PopLayer();
	stage.sources[0].revision = 2;
	CHECK(stage.Frame() == 1);
	Fill(overlay, {255, 255, 255, 255}, saved);
	stage.sources[0].revision = 3;
	const glm::ivec3 again = stage.Shot().AtBox(0.0);
	CAPTURE(direct.r);
	CAPTURE(again.r);
	CHECK(std::abs(again.r - direct.r) <= 2);
	CHECK(std::max(again.g, again.b) < 8);
}


TEST_CASE("Screens: one is drawn again once a program it is drawn with is built again")
{
	Stage stage;
	if (!stage.pRenderer)
		return;
	Overlay overlay;
	Fill(overlay, kRed);
	stage.sources = {{{0, 1}, kScreenPixels, kScreenPixels, &overlay, 1}};
	stage.Box(0.0, {{"face", {0, 1}}});
	stage.Settle();
	CHECK(stage.Frame() == 1);
	CHECK(stage.Frame() == 0);

	// The same SPIR-V in a mount over the engine's: a file that changed.
	std::filesystem::create_directories(stage.Path("base/shaders"));
	std::filesystem::copy_file(
	    std::filesystem::path{JETTISON_ENGINE_ASSET_DIR} / "shaders/overlay.frag.spv",
	    stage.Path("base/shaders/overlay.frag.spv"));
	std::size_t rebuilt = 0;
	for (int poll = 0; poll < 3 && rebuilt == 0; ++poll)
		rebuilt = stage.pRenderer->ReloadChangedPrograms();
	REQUIRE(rebuilt > 0);
	CHECK(stage.Frame() == 1);
	CHECK(stage.Frame() == 0);
}


TEST_CASE("Frames: the last frames' checks are counted as the renderer finishes, and once")
{
	RendererOptions options;
	options.clusterCheck = true;
	Stage stage{options};
	if (!stage.pRenderer)
		return;
	stage.Frame();
	stage.Frame();
	CHECK(stage.pRenderer->GetClusterChecks().frames == 0);
	stage.pRenderer->Finish();
	CHECK(stage.pRenderer->GetClusterChecks().frames == 2);
	CHECK(stage.pRenderer->GetMeasuredFrames() == 2);
	stage.pRenderer->Finish();
	CHECK(stage.pRenderer->GetClusterChecks().frames == 2);
}


TEST_CASE("Frames: the first is of the size the window was asked to open at")
{
	RendererOptions options;
	options.windowWidth = 320;
	options.windowHeight = 200;
	Stage stage{options};
	if (!stage.pRenderer)
		return;
	CHECK(stage.pRenderer->FrameWidth() == options.windowWidth);
	CHECK(stage.pRenderer->FrameHeight() == options.windowHeight);
	const Pixels first = stage.Shot();
	CHECK(first.pixels.width == options.windowWidth);
	CHECK(first.pixels.height == options.windowHeight);
}


TEST_CASE("Screenshots: every file asked for is of the next frame, and one with no frame has failed")
{
	Stage stage;
	if (!stage.pRenderer)
		return;
	const std::filesystem::path first = stage.Path("first.png");
	const std::filesystem::path second = stage.Path("second.png");
	stage.pRenderer->RequestScreenshot(first);
	stage.pRenderer->RequestScreenshot(second);
	stage.pRenderer->RequestScreenshot(stage.Path("small.png"), 16);
	stage.Frame();
	CHECK_FALSE(stage.pRenderer->ScreenshotRequested());
	stage.pRenderer->Finish();
	REQUIRE(std::filesystem::exists(first));
	REQUIRE(std::filesystem::exists(second));
	CHECK(Core::ReadFile(first) == Core::ReadFile(second));
	CHECK(Core::ReadFile(stage.Path("small.png")).size() < Core::ReadFile(first).size());
	CHECK(stage.pRenderer->ScreenshotsFailed() == 0);

	stage.pRenderer->RequestScreenshot(stage.Path("never.png"));
	stage.pRenderer->Finish();
	CHECK(stage.pRenderer->ScreenshotsFailed() == 1);
	stage.pRenderer->Finish();
	CHECK(stage.pRenderer->ScreenshotsFailed() == 1);
}


TEST_CASE("Lights: more than the index list has room for light a surface as their sum does")
{
	Stage stage;
	if (!stage.pRenderer)
		return;
	entt::registry &registry = stage.scene.Registry();

	// Far enough off to be in one of the grid's last clusters, whose lights are listed last.
	const entt::entity box = registry.create();
	registry.emplace<Scene::MeshComponent>(box).shape = Scene::Shape::Box;
	registry.emplace<Scene::WorldTransformComponent>(box).matrix =
	    glm::scale(glm::translate(glm::dmat4{1.0}, {0.0, 0.0, -100.0}), glm::dvec3{20.0});
	std::vector<entt::entity> lights;
	const auto light = [&](int count, float candelas)
	{
		registry.destroy(lights.begin(), lights.end());
		lights.resize(static_cast<std::size_t>(count));
		for (entt::entity &entity : lights)
		{
			entity = registry.create();
			auto &lamp = registry.emplace<Scene::LightComponent>(entity);
			lamp.lumens = PointLumens(candelas);
			lamp.range = 10'000.0f;
			registry.emplace<Scene::WorldTransformComponent>(entity).matrix =
			    glm::translate(glm::dmat4{1.0}, {0.0, 0.0, -40.0});
		}
	};

	// 64 that reach every cluster ask for twice the 32 a cluster the list holds.
	constexpr int kLights = 64;
	constexpr float kEach = 20'000.0f;
	light(1, kLights * kEach);
	stage.Settle();
	const glm::ivec3 one = stage.Shot().AtBox(0.0);
	REQUIRE(one.r > 60);
	REQUIRE(one.r < 250);
	light(kLights, kEach);
	const glm::ivec3 all = stage.Shot().AtBox(0.0);
	CAPTURE(one.r);
	CAPTURE(all.r);
	CHECK(std::abs(all.r - one.r) <= 2);
}


TEST_CASE(
    "Lights: one that casts is shadowed by what is before it, not by its own lamp, and by rays alone")
{
	RendererOptions options;
	options.paths.rayShadows = true;
	const Test::LogCapture said{"render", Core::Severity::Info};
	Stage stage{options};
	if (!stage.pRenderer)
		return;
	entt::registry &registry = stage.scene.Registry();
	const auto box = [&](const glm::dvec3 &centre, double half)
	{
		const entt::entity entity = registry.create();
		registry.emplace<Scene::MeshComponent>(entity).shape = Scene::Shape::Box;
		registry.emplace<Scene::WorldTransformComponent>(entity).matrix =
		    glm::scale(glm::translate(glm::dmat4{1.0}, centre), glm::dvec3{half});
		return entity;
	};

	// A lamp at the middle of its housing before two boxes, a smaller one in its way to the left one.
	constexpr glm::dvec3 kLamp{0.0, 0.0, 6.0};
	box({-3.0, 0.0, 0.0}, 1.0);
	box({3.0, 0.0, 0.0}, 1.0);
	const entt::entity before = box({-1.5, 0.0, 3.5}, 0.2);
	const entt::entity housing = box(kLamp, 0.1);
	std::vector<entt::entity> lights;
	const auto light = [&](std::size_t count, bool casts)
	{
		registry.destroy(lights.begin(), lights.end());
		lights.resize(count);
		for (entt::entity &entity : lights)
		{
			entity = registry.create();
			auto &lamp = registry.emplace<Scene::LightComponent>(entity);
			lamp.lumens = PointLumens(60'000.0f) / static_cast<float>(count);
			lamp.range = 100.0f;
			lamp.castsShadows = casts;
			registry.emplace<Scene::WorldTransformComponent>(entity).matrix =
			    glm::translate(glm::dmat4{1.0}, kLamp);
		}
	};
	light(1, false);
	stage.Settle();
	const Pixels plain = stage.Shot();
	const int lit = plain.AtBox(3.0).r;
	REQUIRE(lit > 60);
	REQUIRE(lit < 250);
	CHECK(plain.AtBox(-3.0).r == lit);

	// With neither a sun nor a light that casts, nothing is traced and nothing is built.
	CHECK(stage.pRenderer->GetFrameStats().rayInstances == 0);
	CHECK_FALSE(said.Contains("the local lights' shadows"));

	light(1, true);
	stage.Settle();
	const Pixels cast = stage.Shot();
	const FrameStats stats = stage.pRenderer->GetFrameStats();
	CHECK(stats.castingLights == 1);
	if (!stats.rayLights)
	{
		MESSAGE("a device that traces no rays: only that its lights are unshadowed was checked");
		CHECK(cast.AtBox(-3.0).r == lit);
		CHECK(said.Contains("the local lights' shadows: none, though lights ask for them: "));
		return;
	}
	CHECK(said.Contains("the local lights' shadows: by rays"));
	CHECK(stats.rayInstances == 4);
	CHECK_FALSE(stats.raySun);
	CHECK(Black(cast.AtBox(-3.0)));
	CHECK(std::abs(cast.AtBox(3.0).r - lit) <= 1);

	// A body, which is no part of the structures, is before the box as the sphere it is, and past the
	// lamp is not.
	registry.get<Scene::MeshComponent>(before).shape = Scene::Shape::Sphere;
	registry.emplace<Scene::BodyComponent>(before);
	CHECK(Black(stage.Shot().AtBox(-3.0)));
	CHECK(stage.pRenderer->GetFrameStats().rayInstances == 3);
	registry.get<Scene::WorldTransformComponent>(before).matrix =
	    glm::translate(glm::dmat4{1.0}, {1.5, 0.0, 8.5});
	CHECK(std::abs(stage.Shot().AtBox(-3.0).r - lit) <= 1);
	registry.destroy(before);
	box({-1.5, 0.0, 3.5}, 0.2);

	// More than a pixel traces, all at one place: the ones past the bound shine through.
	constexpr std::size_t kLights = 6;
	light(kLights, true);
	const Pixels many = stage.Shot();
	CHECK(stage.pRenderer->GetFrameStats().castingLights == kLights);
	CHECK(std::abs(many.AtBox(3.0).r - lit) <= 2);
	CHECK(many.AtBox(-3.0).r > 8);
	CHECK(many.AtBox(-3.0).r < lit - 20);

	// A housing wider than a lamp shadows what is outside it.
	light(1, true);
	registry.get<Scene::WorldTransformComponent>(housing).matrix =
	    glm::scale(glm::translate(glm::dmat4{1.0}, kLamp), glm::dvec3{0.5});
	CHECK(Black(stage.Shot().AtBox(3.0)));
	CHECK(stage.warnings.Messages().empty());
}


TEST_CASE(
    "Lights: without the ray-tracing path one that asks to cast shines through, and it is said once")
{
	RendererOptions options;
	options.paths.rayTracing = false;
	const Test::LogCapture said{"render", Core::Severity::Info};
	Stage stage{options};
	if (!stage.pRenderer)
		return;
	entt::registry &registry = stage.scene.Registry();
	registry.emplace<Scene::LightComponent>(registry.create()).castsShadows = true;
	for (int frame = 0; frame < 4; ++frame)
		stage.Frame();
	CHECK_FALSE(stage.pRenderer->GetFrameStats().rayLights);
	CHECK(
	    std::ranges::count_if(
	        said.Messages(), [](const std::string &message)
	        { return message.find("the local lights' shadows: none") != std::string::npos; }) == 1);
}


TEST_CASE(
    "Ambient occlusion: by rays a wall is darker beside what stands on it, and nothing else traces")
{
	RendererOptions options;
	options.ambientOcclusion = true;
	options.paths.rayOcclusion = true;
	const Test::LogCapture said{"render", Core::Severity::Info};
	Stage stage{options};
	if (!stage.pRenderer)
		return;
	entt::registry &registry = stage.scene.Registry();
	const auto box = [&](const glm::dvec3 &centre, double half)
	{
		const entt::entity entity = registry.create();
		registry.emplace<Scene::MeshComponent>(entity).shape = Scene::Shape::Box;
		registry.emplace<Scene::WorldTransformComponent>(entity).matrix =
		    glm::scale(glm::translate(glm::dmat4{1.0}, centre), glm::dvec3{half});
	};

	// A wall facing the camera, its face at z = 0, and a block on it from x = 1 to 2.
	box({0.0, 0.0, -6.0}, 6.0);
	box({1.5, 0.0, 0.5}, 0.5);
	stage.pRenderer->SetDebugView(DebugView::AmbientAccess);
	const auto wall = [](const Pixels &shot, double across)
	{
		const double pixelsPerMetre = shot.pixels.height * 0.5 / kCameraDistance;
		return shot
		    .At(static_cast<std::uint32_t>(shot.pixels.width * 0.5 + across * pixelsPerMetre),
		        shot.pixels.height / 2)
		    .r;
	};
	stage.Settle();
	const Pixels traced = stage.Shot();
	const FrameStats stats = stage.pRenderer->GetFrameStats();
	const int open = wall(traced, -3.0);
	CHECK(open > 200);
	CHECK(wall(traced, 0.6) < open - 8);
	CHECK(wall(traced, 0.8) < wall(traced, 0.6));
	if (!stats.rayOcclusion)
	{
		MESSAGE("a device that traces no rays: only the screen's occlusion was checked");
		return;
	}
	CHECK(said.Contains("the ambient occlusion: by rays"));
	CHECK(stats.rayInstances == 2);
	CHECK_FALSE(stats.raySun);
	CHECK_FALSE(stats.rayLights);

	// A still camera's frame is the same whichever frame it is.
	stage.Frame();
	const Pixels later = stage.Shot();
	CHECK(later.pixels.bytes == traced.pixels.bytes);

	// Off, and with nothing else to trace, nothing is built.
	stage.pRenderer->SetAmbientOcclusion(false);
	const Pixels without = stage.Shot();
	CHECK(wall(without, 0.8) == open);
	CHECK_FALSE(stage.pRenderer->GetFrameStats().rayOcclusion);
	CHECK(stage.pRenderer->GetFrameStats().rayInstances == 0);
	CHECK(stage.warnings.Messages().empty());
}


TEST_CASE(
    "Ambient occlusion: found for one pixel in four it is as for every one, and keeps to its surface")
{
	RendererOptions options;
	options.ambientOcclusion = true;
	SUBCASE("by rays")
	{
		options.paths.rayOcclusion = true;
	}
	SUBCASE("by the screen's depth")
	{
		options.paths.rayOcclusion = false;
	}
	Stage stage{options};
	if (!stage.pRenderer)
		return;
	entt::registry &registry = stage.scene.Registry();
	const auto box = [&](const glm::dvec3 &centre, double half)
	{
		const entt::entity entity = registry.create();
		registry.emplace<Scene::MeshComponent>(entity).shape = Scene::Shape::Box;
		registry.emplace<Scene::WorldTransformComponent>(entity).matrix =
		    glm::scale(glm::translate(glm::dmat4{1.0}, centre), glm::dvec3{half});
	};

	// A wall facing the camera, its face at z = 0, and two blocks on it 0.4 m apart: dark between them,
	// and their own faces in the open right beside that.
	box({0.0, 0.0, -6.0}, 6.0);
	box({-0.7, 0.0, 0.5}, 0.5);
	box({0.7, 0.0, 0.5}, 0.5);
	stage.pRenderer->SetDebugView(DebugView::AmbientAccess);
	stage.Settle();
	const Pixels everyday = stage.Shot();
	stage.pRenderer->SetFineOcclusion(true);
	const Pixels fine = stage.Shot();
	CHECK(everyday.pixels.bytes != fine.pixels.bytes);

	const std::uint32_t row = fine.pixels.height / 2;
	const auto furthest = [&](double from, double to, double distance)
	{
		const double pixelsPerMetre = fine.pixels.height * 0.5 / distance;
		int apart = 0;
		for (double at = from * pixelsPerMetre; at <= to * pixelsPerMetre; ++at)
		{
			const auto across = static_cast<std::uint32_t>(fine.pixels.width * 0.5 + at);
			apart = std::max(apart, std::abs(everyday.At(across, row).r - fine.At(across, row).r));
		}
		return apart;
	};
	CHECK(fine.At(fine.pixels.width / 2, row).r < 220);
	CHECK(furthest(-0.15, 0.15, kCameraDistance) <= 24);

	// A block's face up to its edge, which takes nothing from the dark beside it.
	CHECK(furthest(0.22, 1.18, kCameraDistance - 1.0) <= 4);
	CHECK(stage.warnings.Messages().empty());
}


TEST_CASE("Materials: what lets light through is cut out where its alpha is under the cutoff")
{
	Stage stage;
	if (!stage.pRenderer)
		return;
	entt::registry &registry = stage.scene.Registry();
	const auto box =
	    [&](const std::string &name, const glm::dvec3 &centre, double half, const std::string &text)
	{
		const std::string path = "materials/" + name + ".material.yaml";
		stage.Put("base/" + path, "version: 1\nprogram: " + text);
		const entt::entity entity = registry.create();
		auto &mesh = registry.emplace<Scene::MeshComponent>(entity);
		mesh.shape = Scene::Shape::Box;
		mesh.material = path;
		registry.emplace<Scene::WorldTransformComponent>(entity).matrix =
		    glm::scale(glm::translate(glm::dmat4{1.0}, centre), glm::dvec3{half});
	};
	const auto pane = [](const std::string &alpha)
	{
		return "mesh\nparameters:\n  - {name: baseColor, value: [0, 0, 0, " + alpha +
		       "]}\n  - {name: emissive, value: [1, 0, 0, 1000]}\n"
		       "  - {name: transmission, value: [1, 0, 0, 0]}\n"
		       "  - {name: alphaTest, value: [0.5, 0, 0, 0]}\n";
	};

	// Before a green wall, two red panes of glass: one under the cutoff all over, which is all hole,
	// and one over it.
	box("wall", {0.0, 0.0, -7.0}, 6.0,
	    "unlit\nparameters:\n  - {name: color, value: [0, 1, 0, 1000]}\n");
	box("hole", {-2.0, 0.0, 0.0}, 1.0, pane("0.25"));
	box("glass", {2.0, 0.0, 0.0}, 1.0, pane("1"));
	stage.Settle();
	const Pixels shot = stage.Shot();
	CHECK(Mostly(shot.AtBox(0.0), 1));
	CHECK(shot.AtBox(-2.0) == shot.AtBox(0.0));
	CHECK(Mostly(shot.AtBox(2.0), 0));
	CHECK(stage.warnings.Messages().empty());
}


TEST_CASE("Reflections: by rays a mirror shows what stands before it, up to its material's roughness")
{
	RendererOptions options;
	options.paths.rayShadows = true;
	options.paths.rayReflections = true;
	const Test::LogCapture said{"render", Core::Severity::Info};
	Stage stage{options};
	if (!stage.pRenderer)
		return;
	const auto material = [&](const std::string &name, const std::string &text)
	{
		std::string path = "materials/" + name + ".material.yaml";
		stage.Put("base/" + path, "version: 1\nprogram: " + text);
		return path;
	};
	const auto metal =
	    [&](const std::string &name, const std::string &roughness, const std::string &rest)
	{
		return material(
		    name, "mesh\nparameters:\n  - {name: metallicRoughness, value: [1, " + roughness +
		              ", 0, 0]}\n" + rest);
	};
	const std::string mirror = metal("mirror", "0", "");
	const std::string between = metal("between", "0.225", "");
	const std::string rough = metal("rough", "0.3", "");
	const std::string refusing =
	    metal("refusing", "0", "  - {name: reflectionRoughness, value: [0, 0, 0, 0]}\n");
	const std::string glow =
	    material("glow", "unlit\nparameters:\n  - {name: color, value: [0, 1, 0, 500]}\n");

	entt::registry &registry = stage.scene.Registry();
	const auto shape = [&](Scene::Shape kind, const glm::dvec3 &centre, double half, std::string path)
	{
		const entt::entity entity = registry.create();
		auto &mesh = registry.emplace<Scene::MeshComponent>(entity);
		mesh.shape = kind;
		mesh.material = std::move(path);
		registry.emplace<Scene::WorldTransformComponent>(entity).matrix =
		    glm::scale(glm::translate(glm::dmat4{1.0}, centre), glm::dvec3{half});
		return entity;
	};

	// A wall whose face is at z = 0, and a lamp before it, which it shows two thirds of the way across
	// to where the lamp is: there is no sun, no sky and no light, so nothing else lights either.
	const entt::entity wall = shape(Scene::Shape::Box, {0.0, 0.0, -6.0}, 6.0, mirror);
	const entt::entity lamp = shape(Scene::Shape::Box, {4.0, 0.0, 4.0}, 0.5, glow);
	const auto shown = [&](const std::string &path)
	{
		registry.get<Scene::MeshComponent>(wall).material = path;
		stage.Settle();
		const Pixels shot = stage.Shot();
		const double pixelsPerMetre = shot.pixels.height * 0.5 / kCameraDistance;
		return shot.At(
		    static_cast<std::uint32_t>(shot.pixels.width * 0.5 + (8.0 / 3.0 * pixelsPerMetre)),
		    shot.pixels.height / 2);
	};
	const glm::ivec3 mirrored = shown(mirror);
	const FrameStats stats = stage.pRenderer->GetFrameStats();
	if (!stats.rayReflections)
	{
		MESSAGE("a device that traces no rays: only that a mirror shows no scene was checked");
		CHECK(Black(mirrored));
		return;
	}
	CHECK(said.Contains("the reflections: by rays"));
	CHECK(stats.rayInstances == 2);
	CHECK_FALSE(stats.raySun);
	CHECK(mirrored.g > 100);
	CHECK(mirrored.r < mirrored.g / 2);

	// Eased from the ray to the environment, which is black, and wholly the environment's where the
	// material's roughness reaches what it is traced to.
	const glm::ivec3 eased = shown(between);
	CHECK(eased.g > 20);
	CHECK(eased.g < mirrored.g - 20);
	CHECK(Black(shown(rough)));
	CHECK(Black(shown(refusing)));

	// A lamp turned down is as dim in the mirror, and a body in the way hides it.
	registry.get<Scene::MeshComponent>(lamp).emissiveScale = glm::vec4{1.0f, 1.0f, 1.0f, 0.0f};
	CHECK(Black(shown(mirror)));
	registry.get<Scene::MeshComponent>(lamp).emissiveScale = glm::vec4{1.0f};
	CHECK(shown(mirror) == mirrored);
	registry.emplace<Scene::BodyComponent>(
	    shape(Scene::Shape::Sphere, {10.0 / 3.0, 0.0, 2.0}, 0.3, refusing));
	CHECK(Black(shown(mirror)));
	CHECK(stage.warnings.Messages().empty());
}


TEST_CASE("Reflections: what a mirror shows is lit by the lamps that light it, in view or not")
{
	RendererOptions options;
	options.paths.rayShadows = true;
	options.paths.rayReflections = true;
	Stage stage{options};
	if (!stage.pRenderer)
		return;
	const std::string mirror = "materials/mirror.material.yaml";
	stage.Put(
	    "base/" + mirror,
	    "version: 1\nprogram: mesh\nparameters:\n  - {name: metallicRoughness, value: [1, 0, 0, 0]}\n");
	entt::registry &registry = stage.scene.Registry();
	const auto box = [&](const glm::dvec3 &centre, double half, const std::string &path)
	{
		const entt::entity entity = registry.create();
		auto &mesh = registry.emplace<Scene::MeshComponent>(entity);
		mesh.shape = Scene::Shape::Box;
		mesh.material = path;
		registry.emplace<Scene::WorldTransformComponent>(entity).matrix =
		    glm::scale(glm::translate(glm::dmat4{1.0}, centre), glm::dvec3{half});
		return entity;
	};
	const auto lamp = [&](const glm::dvec3 &at)
	{
		const entt::entity entity = registry.create();
		auto &light = registry.emplace<Scene::LightComponent>(entity);
		light.lumens = PointLumens(6000.0f);
		light.range = 3.0f;
		registry.emplace<Scene::WorldTransformComponent>(entity).matrix =
		    glm::translate(glm::dmat4{1.0}, at);
		return entity;
	};

	// A mirror whose face is at z = 0, and two boxes with a lamp before each at the same place from the
	// face it lights: one seen directly, and one behind the camera, whose face at z = 13.5 the mirror
	// shows.
	box({0.0, 0.0, -6.0}, 6.0, mirror);
	box({-2.0, 0.0, 1.5}, 0.5, "");
	box({4.0, 0.0, 14.0}, 0.5, "");
	lamp({-1.0, 0.0, 3.2});
	const entt::entity behind = lamp({5.0, 0.0, 12.3});
	const auto at = [](const Pixels &shot, double across, double away)
	{
		return shot.At(
		    static_cast<std::uint32_t>(
		        shot.pixels.width * 0.5 + across * shot.pixels.height * 0.5 / away),
		    shot.pixels.height / 2);
	};
	const auto shown = [&] { return at(stage.Shot(), 4.0, kCameraDistance + 13.5); };
	stage.Settle();
	const Pixels first = stage.Shot();
	const FrameStats stats = stage.pRenderer->GetFrameStats();
	CHECK(stats.lights == 2);
	CHECK(stats.listedLights == 1);
	const int direct = at(first, -2.0, kCameraDistance - 2.0).r;
	const int mirrored = shown().r;
	REQUIRE(direct > 60);
	REQUIRE(direct < 250);
	if (!stats.rayReflections)
	{
		MESSAGE("a device that traces no rays: only that a mirror shows no scene was checked");
		CHECK(mirrored < 8);
		return;
	}
	CHECK(std::abs(mirrored - direct) <= 6);

	// A spot turned from the box lights none of it, and one turned to it lights it as a lamp does.
	auto &light = registry.get<Scene::LightComponent>(behind);
	light.type = Scene::LightType::Spot;
	light.innerConeAngle = 0.4f;
	light.lumens = 6000.0f * Scene::LightSolidAngle(light);
	CHECK(Black(shown()));
	auto &matrix = registry.get<Scene::WorldTransformComponent>(behind).matrix;
	matrix = glm::rotate(matrix, glm::radians(180.0 - 39.8), glm::dvec3{0.0, 1.0, 0.0});
	CHECK(std::abs(shown().r - mirrored) <= 1);

	// What stands in its way shadows the box only where the lamp casts.
	box({4.5, 0.0, 12.9}, 0.2, "");
	stage.Settle();
	CHECK(std::abs(shown().r - mirrored) <= 1);
	light.castsShadows = true;
	CHECK(Black(shown()));

	light.active = false;
	CHECK(Black(shown()));
	CHECK(stage.warnings.Messages().empty());
}


TEST_CASE("Screens: a picture's colours are its matrix's, studio range stretched to full")
{
	// Each of a picture's 8-bit planes is sampled as its value / 255.
	const auto rgb = [](ColourMatrix matrix, bool fullRange, float y, float cb, float cr)
	{
		const glm::vec4 sampled{y / 255.0f, cb / 255.0f, cr / 255.0f, 1.0f};
		return glm::vec3{PictureToRgb(matrix, fullRange) * sampled};
	};
	const auto near = [](const glm::vec3 &a, const glm::vec3 &b)
	{ return glm::all(glm::lessThan(glm::abs(a - b), glm::vec3{0.01f})); };
	for (const ColourMatrix matrix : {ColourMatrix::Bt709, ColourMatrix::Bt601})
	{
		CHECK(near(rgb(matrix, false, 16, 128, 128), glm::vec3{0.0f}));
		CHECK(near(rgb(matrix, false, 235, 128, 128), glm::vec3{1.0f}));
		CHECK(near(rgb(matrix, true, 0, 128, 128), glm::vec3{0.0f}));
		CHECK(near(rgb(matrix, true, 255, 128, 128), glm::vec3{1.0f}));
	}

	// Red, green and blue as each standard's encoders give them.
	CHECK(near(rgb(ColourMatrix::Bt709, false, 63, 102, 240), {1.0f, 0.0f, 0.0f}));
	CHECK(near(rgb(ColourMatrix::Bt709, false, 173, 42, 26), {0.0f, 1.0f, 0.0f}));
	CHECK(near(rgb(ColourMatrix::Bt709, false, 32, 240, 118), {0.0f, 0.0f, 1.0f}));
	CHECK(near(rgb(ColourMatrix::Bt601, false, 81, 90, 240), {1.0f, 0.0f, 0.0f}));
	CHECK(near(rgb(ColourMatrix::Bt601, false, 145, 54, 34), {0.0f, 1.0f, 0.0f}));
}


TEST_CASE("Screens: a picture fills a screen of its shape, and is fitted with bars on one of another")
{
	CHECK(FitPicture({320, 240}, 640, 480) == glm::vec4{0.0f, 0.0f, 320.0f, 240.0f});
	CHECK(FitPicture({320, 240}, 1920, 1080) == glm::vec4{0.0f, 30.0f, 320.0f, 180.0f});
	CHECK(FitPicture({320, 240}, 240, 240) == glm::vec4{40.0f, 0.0f, 240.0f, 240.0f});
}


TEST_CASE("Screens: one shows its picture in its colours, fitted, and is drawn again for a new one")
{
	Stage stage;
	if (!stage.pRenderer)
		return;

	// 4:3 on a square screen: bars above and below.
	constexpr std::uint32_t kWidth = 64;
	constexpr std::uint32_t kHeight = 48;
	std::vector<std::uint8_t> luma(std::size_t{kWidth} * kHeight, 63);
	std::vector<std::uint8_t> blue(std::size_t{kWidth / 2} * (kHeight / 2), 102);
	std::vector<std::uint8_t> red(blue.size(), 240);
	const Render::Picture picture{
	    .width = kWidth,
	    .height = kHeight,
	    .planes = {luma.data(), blue.data(), red.data()},
	    .strides = {kWidth, kWidth / 2, kWidth / 2},
	    .matrix = ColourMatrix::Bt709,
	    .fullRange = false};
	stage.sources = {{{0, 1}, kScreenPixels, kScreenPixels, nullptr, 1, &picture}};
	stage.Box(0.0, {{"face", {0, 1}}});
	stage.Settle();
	CHECK(stage.Frame() == 1);
	const Pixels shown = stage.Shot();
	CHECK(Mostly(shown.AtBox(0.0), 0));
	const std::vector<Scene::ScreenHandle> seen = stage.pRenderer->SeenScreens();
	CHECK(seen == std::vector<Scene::ScreenHandle>{{0, 1}});

	// The bars: the box's face is 2 m across, so its top eighth is above the picture.
	const double pixelsPerMetre = shown.pixels.height * 0.5 / (kCameraDistance - 1.0);
	const auto barY = static_cast<std::uint32_t>(shown.pixels.height * 0.5 - 0.9 * pixelsPerMetre);
	CHECK(Black(shown.At(shown.pixels.width / 2, barY)));

	// The same revision is not drawn again; a new one is, in the new colour, green.
	CHECK(stage.Frame() == 0);
	std::ranges::fill(luma, std::uint8_t{173});
	std::ranges::fill(blue, std::uint8_t{42});
	std::ranges::fill(red, std::uint8_t{26});
	stage.sources[0].revision = 2;
	CHECK(stage.Frame() == 1);
	CHECK(Mostly(stage.Shot().AtBox(0.0), 1));
	CHECK(stage.warnings.Messages().empty());
}
