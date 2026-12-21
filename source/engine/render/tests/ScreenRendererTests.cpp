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
                                        "  - {name: emissive, value: [1, 1, 1, 1]}\n"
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


TEST_CASE("Screenshots: every file asked for is of the next frame, and one with no frame has failed")
{
	Stage stage;
	if (!stage.pRenderer)
		return;
	const std::filesystem::path first = stage.Path("first.png");
	const std::filesystem::path second = stage.Path("second.png");
	stage.pRenderer->RequestScreenshot(first);
	stage.pRenderer->RequestScreenshot(second);
	stage.Frame();
	CHECK_FALSE(stage.pRenderer->ScreenshotRequested());
	stage.pRenderer->Finish();
	REQUIRE(std::filesystem::exists(first));
	REQUIRE(std::filesystem::exists(second));
	CHECK(Core::ReadFile(first) == Core::ReadFile(second));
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
	const auto light = [&](int count, float intensity)
	{
		registry.destroy(lights.begin(), lights.end());
		lights.resize(static_cast<std::size_t>(count));
		for (entt::entity &entity : lights)
		{
			entity = registry.create();
			auto &lamp = registry.emplace<Scene::LightComponent>(entity);
			lamp.intensity = intensity;
			lamp.range = 10'000.0f;
			registry.emplace<Scene::WorldTransformComponent>(entity).matrix =
			    glm::translate(glm::dmat4{1.0}, {0.0, 0.0, -40.0});
		}
	};

	// 64 that reach every cluster ask for twice the 32 a cluster the list holds.
	constexpr int kLights = 64;
	constexpr float kEach = 20.0f;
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
