#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

#include <doctest/doctest.h>
#include <glm/ext/matrix_transform.hpp>
#include <glm/glm.hpp>

#include <jettison/render/FrameStats.h>
#include <jettison/render/Overlay.h>
#include <jettison/render/Screen.h>
#include <jettison/scene/Components.h>
#include <jettison/test/LogCapture.h>

#include "Stage.h"

using namespace Jettison;
using namespace Jettison::Render;

namespace
{
constexpr std::uint32_t kScreenPixels = 128;
constexpr Scene::ScreenHandle kScreen{0, 1};
constexpr const char *kScreenPath = "materials/display.material.yaml";

// How far off the room the other camera is in stands, so that nothing of it is in the window's view.
constexpr double kAway = 300.0;

// The box the stage's camera looks at shows a screen, and another camera looks at a green box far from
// it.
class ViewStage : public Stage
{
  public:
	explicit ViewStage(const RendererOptions &options = StageOptions()) : Stage{options, 0}
	{
		if (!pRenderer)
			return;
		entt::registry &registry = scene.Registry();
		Put(std::string{"base/"} + kScreenPath, "version: 1\nprogram: mesh\nparameters:\n"
		                                        "  - {name: baseColor, value: [0, 0, 0, 1]}\n"
		                                        "  - {name: emissive, value: [1, 1, 1, 1000]}\n"
		                                        "textures:\n  - {slot: emissive, screen: face}\n");
		Put("base/materials/green.material.yaml", "version: 1\nprogram: mesh\nparameters:\n"
		                                          "  - {name: baseColor, value: [0, 0, 0, 1]}\n"
		                                          "  - {name: emissive, value: [0, 1, 0, 1000]}\n");
		registry.get<Scene::MeshComponent>(box).material = kScreenPath;
		registry.emplace<Scene::ScreensComponent>(box).places = {{"face", kScreen}};
		screens = {{kScreen, kScreenPixels, kScreenPixels}};
		green = Box("materials/green.material.yaml", {kAway, 0.0, 0.0});
		other = registry.create();
		registry.emplace<Scene::CameraComponent>(
		    other, Scene::CameraComponent{
		               .position = {kAway, 0.0, 4.0},
		               .rotation = glm::vec3{0.0f},
		               .verticalFovDegrees = 60.0f,
		               .active = false});
		registry.emplace<Scene::ScreenCameraComponent>(
		    other, Scene::ScreenCameraComponent{.screen = kScreen, .rate = 0.0f});
	}


	entt::entity Box(
	    const char *material, const glm::dvec3 &at, const glm::dvec3 &halfSides = glm::dvec3{1.0})
	{
		entt::registry &registry = scene.Registry();
		const entt::entity made = registry.create();
		auto &mesh = registry.emplace<Scene::MeshComponent>(made);
		mesh.shape = Scene::Shape::Box;
		mesh.material = material;
		registry.emplace<Scene::WorldTransformComponent>(made).matrix =
		    glm::scale(glm::translate(glm::dmat4{1.0}, at), halfSides);
		return made;
	}


	// How many views besides the window's so many frames draw.
	std::uint32_t Drawn(int frames)
	{
		std::uint32_t drawn = 0;
		for (int frame = 0; frame < frames; ++frame)
		{
			Frames(1);
			drawn += pRenderer->GetFrameStats().otherViews;
		}
		return drawn;
	}


	// The middle of the frame, which the screen's box covers.
	glm::ivec3 Middle()
	{
		const TextureData shot = Shot();
		return {
		    Channel(shot, shot.width / 2, shot.height / 2, 0),
		    Channel(shot, shot.width / 2, shot.height / 2, 1),
		    Channel(shot, shot.width / 2, shot.height / 2, 2)};
	}

	entt::entity green{entt::null};
	entt::entity other{entt::null};
	Test::LogCapture warnings{"render", Core::Severity::Warning};
};


bool Green(const glm::ivec3 &pixel)
{
	return pixel.g > 60 && pixel.g > 2 * std::max(pixel.r, pixel.b);
}


bool Black(const glm::ivec3 &pixel)
{
	return std::max({pixel.r, pixel.g, pixel.b}) < 8;
}
} // namespace


TEST_CASE("Views: a screen shows what another camera sees, until that or the screen goes")
{
	ViewStage stage;
	if (!stage.pRenderer)
		return;
	entt::registry &registry = stage.scene.Registry();
	stage.Frames(ViewStage::kSettled);
	CHECK(Green(stage.Middle()));

	// Cut to where there is nothing, and back.
	auto &camera = registry.get<Scene::CameraComponent>(stage.other);
	camera.position.y = 100.0;
	stage.Frames(2);
	CHECK(Black(stage.Middle()));
	camera.position.y = 0.0;
	stage.Frames(2);
	CHECK(Green(stage.Middle()));

	// Taken away with frames in flight; and another camera onto the screen after it.
	registry.remove<Scene::ScreenCameraComponent>(stage.other);
	stage.Frames(2);
	CHECK(Black(stage.Middle()));
	registry.emplace<Scene::ScreenCameraComponent>(
	    stage.other, Scene::ScreenCameraComponent{.screen = kScreen, .rate = 0.0f});
	stage.Frames(3);
	CHECK(Green(stage.Middle()));
	registry.destroy(stage.other);
	stage.Frames(2);
	CHECK(stage.Drawn(4) == 0);
	CHECK(Black(stage.Middle()));

	// The screen gone from under its camera.
	stage.other = registry.create();
	registry.emplace<Scene::CameraComponent>(
	    stage.other, Scene::CameraComponent{
	                     .position = {kAway, 0.0, 4.0}, .rotation = glm::vec3{0.0f}, .active = false});
	registry.emplace<Scene::ScreenCameraComponent>(
	    stage.other, Scene::ScreenCameraComponent{.screen = kScreen});
	CHECK(stage.Drawn(6) > 0);
	stage.screens.clear();
	CHECK(stage.Drawn(6) == 0);
	CHECK(stage.warnings.Messages().empty());
}


TEST_CASE("Views: haze is about the camera that sees it, and thins where that is")
{
	ViewStage stage;
	if (!stage.pRenderer)
		return;

	// Red and close about the other camera, and thinning towards the window's by e every 10 m.
	entt::registry &registry = stage.scene.Registry();
	const entt::entity haze = registry.create();
	registry.emplace<Scene::HazeComponent>(
	    haze, Scene::HazeComponent{.color = {1000.0f, 0.0f, 0.0f}, .density = 5.0f, .height = 10.0f});
	registry.emplace<Scene::WorldTransformComponent>(haze).matrix = glm::rotate(
	    glm::translate(glm::dmat4{1.0}, {kAway, 0.0, 0.0}), glm::radians(90.0), {0.0, 0.0, 1.0});
	stage.Frames(ViewStage::kSettled);
	const glm::ivec3 seen = stage.Middle();
	CHECK(seen.r > 60);
	CHECK(seen.g < seen.r / 2);
	registry.destroy(haze);
	stage.Frames(ViewStage::kLoaded);
	CHECK(Green(stage.Middle()));
}


TEST_CASE("Views: one is drawn at its rate, one a frame of several, and only while its screen is seen")
{
	ViewStage stage;
	if (!stage.pRenderer)
		return;
	entt::registry &registry = stage.scene.Registry();
	stage.Frames(ViewStage::kLoaded);
	CHECK(stage.Drawn(12) == 12);
	registry.get<Scene::ScreenCameraComponent>(stage.other).rate = 20.0f;
	stage.Frames(3);
	CHECK(stage.Drawn(12) == 4);

	// Another at the same rate, in the frames between.
	constexpr Scene::ScreenHandle kSecond{1, 1};
	stage.screens.push_back({kSecond, kScreenPixels, kScreenPixels});
	const entt::entity beside = stage.Box(kScreenPath, {0.0, 1.2, 1.2}, glm::dvec3{0.2});
	registry.emplace<Scene::ScreensComponent>(beside).places = {{"face", kSecond}};
	const entt::entity third = registry.create();
	registry.emplace<Scene::CameraComponent>(third, Scene::CameraComponent{.active = false});
	registry.emplace<Scene::ScreenCameraComponent>(
	    third, Scene::ScreenCameraComponent{.screen = kSecond});
	stage.Frames(6);
	for (int frame = 0; frame < 6; ++frame)
	{
		stage.Frames(1);
		CHECK(stage.pRenderer->GetFrameStats().otherViews <= 1);
	}
	CHECK(stage.Drawn(12) == 8);

	// Out of the window's view.
	for (const entt::entity shows : {stage.box, beside})
		registry.get<Scene::WorldTransformComponent>(shows).matrix[3].x = 500.0;
	stage.Frames(1);
	CHECK(stage.Drawn(12) == 0);
	CHECK(stage.warnings.Messages().empty());
}


TEST_CASE("Views: one that shows the screen it is drawn onto shows its last picture there")
{
	ViewStage stage;
	if (!stage.pRenderer)
		return;
	auto &camera = stage.scene.Registry().get<Scene::CameraComponent>(stage.other);
	stage.Box("materials/green.material.yaml", {2.2, 0.0, 0.0});
	camera.position = {0.0, 0.0, 5.0};

	// Dimmer than it is seen, or what is black would come round brighter each time.
	stage.scene.Registry().get<Scene::ScreensComponent>(stage.box).places[0].brightness = 0.4f;
	stage.Frames(ViewStage::kSettled);
	CHECK(stage.Drawn(4) == 4);
	const TextureData shot = stage.Shot();

	// The box beside the screen, on the screen, right of its middle; and again within that, at the size
	// the screen has on itself.
	const double metre = ViewStage::kFocal / ViewStage::kFaceDistance;
	const auto at = [&](double across)
	{
		return Channel(
		    shot, static_cast<std::uint32_t>(shot.width / 2 + across * metre), shot.height / 2, 1);
	};
	const double scale = 1.0 / (4.0 * std::tan(glm::radians(30.0)));
	CHECK(at(2.2 * scale) > 60);
	CHECK(at(2.2 * scale * scale) > 60);
	CHECK(at(0.0) < 40);
	CHECK(stage.warnings.Messages().empty());
}


TEST_CASE("Views: what stands in another view's light shadows it there, by rays and by maps")
{
	for (const bool rays : {false, true})
	{
		CAPTURE(rays);
		RendererOptions options = StageOptions();
		options.paths.rayShadows = rays;
		ViewStage stage{options};
		if (!stage.pRenderer)
			return;
		entt::registry &registry = stage.scene.Registry();
		registry.get<Scene::ScreensComponent>(stage.box).places[0].brightness = 1.0f;
		registry.destroy(stage.green);
		registry.get<Scene::CameraComponent>(stage.other).position = {kAway, 0.0, 6.0};
		const entt::entity sun = registry.create();
		registry.emplace<Scene::SunComponent>(sun);
		registry.emplace<Scene::WorldTransformComponent>(sun).matrix[3] = {1e11, 0.0, 1e11, 1.0};
		stage.Put(
		    "base/materials/grey.material.yaml", "version: 1\nprogram: mesh\nparameters:\n"
		                                         "  - {name: baseColor, value: [0.5, 0.5, 0.5, 1]}\n");

		// A wall, and before it to the right what throws a shadow on it to the left of the middle.
		constexpr double kWallFace = -0.8;
		constexpr glm::dvec2 kBlock{1.5, 2.0};
		stage.Box("materials/grey.material.yaml", {kAway, 0.0, kWallFace - 0.2}, {6.0, 6.0, 0.2});
		stage.Box("materials/grey.material.yaml", {kAway + kBlock.x, 0.0, kBlock.y}, glm::dvec3{0.5});
		stage.Frames(ViewStage::kSettled);
		CHECK(stage.pRenderer->GetFrameStats().otherViews == 1);
		const TextureData shot = stage.Shot();

		// Where a place on the wall is seen, in the frame, on the screen.
		const double half = (6.0 - kWallFace) * std::tan(glm::radians(30.0));
		const double side = ViewStage::kFocal / ViewStage::kFaceDistance;
		const auto at = [&](double x, double y)
		{
			return Channel(
			    shot, static_cast<std::uint32_t>(shot.width / 2 + x / half * side),
			    static_cast<std::uint32_t>(shot.height / 2 - y / half * side), 1);
		};
		const double shaded = kBlock.x - (kBlock.y - kWallFace);
		CHECK(at(shaded, 2.0) > 40);
		CHECK(at(shaded, 0.0) < at(shaded, 2.0) / 3);
		CHECK(stage.warnings.Messages().empty());
	}
}


TEST_CASE("Views: the window's view is the same to the byte whether or not another is drawn")
{
	// With what the views share: shadows, by rays and by maps, lamps, particles and what is lit by
	// them.
	for (const bool rays : {false, true})
	{
		CAPTURE(rays);
		std::array<TextureData, 2> shots;
		for (const bool viewed : {false, true})
		{
			RendererOptions options = StageOptions();
			options.paths.rayShadows = rays;
			options.paths.rayOcclusion = rays;
			options.paths.rayReflections = rays;
			ViewStage stage{options};
			if (!stage.pRenderer)
				return;
			entt::registry &registry = stage.scene.Registry();

			// So dim that what it shows is black, whatever it is.
			registry.get<Scene::ScreensComponent>(stage.box).places[0].brightness = 1e-6f;
			if (!viewed)
				registry.remove<Scene::ScreenCameraComponent>(stage.other);
			registry.emplace<Scene::SunComponent>(registry.create());
			const entt::entity lamp = registry.create();
			registry.emplace<Scene::LightComponent>(lamp).castsShadows = true;
			registry.emplace<Scene::WorldTransformComponent>(lamp).matrix[3] = {2.0, 2.0, 3.0, 1.0};
			stage.Put(
			    "base/materials/grey.material.yaml",
			    "version: 1\nprogram: mesh\nparameters:\n"
			    "  - {name: baseColor, value: [0.5, 0.5, 0.5, 1]}\n");
			stage.Box("materials/grey.material.yaml", {0.0, -2.0, 0.0}, {6.0, 0.2, 6.0});
			const entt::entity smoke = registry.create();
			registry.emplace<Scene::ParticleEmitterComponent>(smoke);
			registry.emplace<Scene::WorldTransformComponent>(smoke).matrix[3] = {-2.0, 0.0, 1.0, 1.0};
			stage.Frames(ViewStage::kSettled);
			CHECK((stage.Drawn(4) != 0) == viewed);
			shots.at(viewed ? 1 : 0) = stage.Shot();
		}

		// But on the screen itself, whose pixels keep less of their history while its picture changes.
		const auto half = static_cast<int>(ViewStage::kFocal / ViewStage::kFaceDistance) + 2;
		int differ = 0;
		for (std::uint32_t y = 0; y < shots[0].height; ++y)
			for (std::uint32_t x = 0; x < shots[0].width; ++x)
			{
				const glm::ivec2 off{
				    static_cast<int>(x) - static_cast<int>(shots[0].width / 2),
				    static_cast<int>(y) - static_cast<int>(shots[0].height / 2)};
				if (std::max(std::abs(off.x), std::abs(off.y)) <= half)
					continue;
				for (std::size_t channel = 0; channel < 3; ++channel)
					differ += Channel(shots[0], x, y, channel) != Channel(shots[1], x, y, channel);
			}
		CHECK(differ == 0);
	}
}


TEST_CASE("Views: the window in halves shows a camera in each, as each alone, and is whole again after")
{
	// As a window of half the width shows what the first camera sees, and what the second does.
	RendererOptions narrow = StageOptions();
	narrow.windowWidth /= 2;
	std::array<TextureData, 2> alone;
	for (const bool second : {false, true})
	{
		ViewStage stage{narrow};
		if (!stage.pRenderer)
			return;
		entt::registry &registry = stage.scene.Registry();
		registry.remove<Scene::ScreenCameraComponent>(stage.other);
		registry.get<Scene::CameraComponent>(second ? stage.camera : stage.other).active = false;
		registry.get<Scene::CameraComponent>(second ? stage.other : stage.camera).active = true;
		stage.Frames(ViewStage::kSettled);
		alone.at(second ? 1 : 0) = stage.Shot();
	}

	ViewStage stage;
	entt::registry &registry = stage.scene.Registry();
	registry.remove<Scene::ScreenCameraComponent>(stage.other);
	stage.Frames(ViewStage::kSettled);
	const TextureData whole = stage.Shot();
	registry.emplace<Scene::HalfCameraComponent>(stage.other);
	stage.Frames(ViewStage::kSettled);
	CHECK(stage.pRenderer->GetFrameStats().otherViews == 1);
	const TextureData halves = stage.Shot();
	const std::uint32_t width = halves.width / 2;
	std::array<int, 2> differ{};
	for (std::uint32_t y = 0; y < halves.height; ++y)
		for (std::uint32_t x = 0; x < halves.width; ++x)
			for (std::size_t channel = 0; channel < 3; ++channel)
				differ.at(x / width) +=
				    std::abs(
				        static_cast<int>(Channel(halves, x, y, channel)) -
				        static_cast<int>(Channel(alone.at(x / width), x % width, y, channel))) > 1;
	CHECK(differ == std::array{0, 0});

	// The UI is one, over the whole window: a panel across the seam covers its own place and no more.
	const std::uint32_t seam = halves.width / 2;
	const auto left = static_cast<float>(seam - 60);
	const std::array<OverlayVertex, 4> panel{{
	    {.position = {left, 20.0f}},
	    {.position = {left + 90.0f, 20.0f}},
	    {.position = {left + 90.0f, 60.0f}},
	    {.position = {left, 60.0f}},
	}};
	stage.frameUi.Draw(
	    panel, std::array<std::uint32_t, 6>{0, 1, 2, 0, 2, 3}, {0.0f, 0.0f}, kNoOverlayTexture);
	stage.Frames(2);
	const TextureData under = stage.Shot();
	const auto white = [](const TextureData &shot, std::uint32_t x, std::uint32_t y)
	{
		return std::min({Channel(shot, x, y, 0), Channel(shot, x, y, 1), Channel(shot, x, y, 2)}) ==
		       255;
	};
	int misplaced = 0;
	for (std::uint32_t y = 0; y < under.height; ++y)
		for (std::uint32_t x = 0; x < under.width; ++x)
		{
			const bool within = x >= seam - 60 && x < seam + 30 && y >= 20 && y < 60;
			misplaced += white(under, x, y) != (within || white(halves, x, y));
		}
	CHECK(misplaced == 0);
	stage.frameUi.Clear();

	registry.destroy(stage.other);
	stage.Frames(ViewStage::kSettled);
	CHECK(stage.pRenderer->GetFrameStats().otherViews == 0);
	CHECK(Difference(stage.Shot(), whole) <= 1);
	CHECK(stage.warnings.Messages().empty());
}


TEST_CASE("Views: every one has the scene's colour grade from the frame the window has it")
{
	ViewStage stage;
	if (!stage.pRenderer)
		return;
	entt::registry &registry = stage.scene.Registry();
	registry.remove<Scene::ScreenCameraComponent>(stage.other);
	registry.emplace<Scene::HalfCameraComponent>(stage.other);
	stage.Frames(ViewStage::kSettled);

	// One table after another, each of one colour alone: both turns of a view have been drawn with the
	// table before.
	const entt::entity grade = registry.create();
	for (const auto &[name, colour, channel] :
	     {std::tuple{"red", "1 0 0", std::size_t{0}}, std::tuple{"blue", "0 0 1", std::size_t{2}}})
	{
		CAPTURE(name);
		std::string table = "LUT_3D_SIZE 2\n";
		for (int entry = 0; entry < 8; ++entry)
			table += std::string{colour} + "\n";
		const std::string path = std::string{"grades/"} + name + ".cube";
		stage.Put("base/" + path, table);
		registry.emplace_or_replace<Scene::ColourGradeComponent>(
		    grade, Scene::ColourGradeComponent{path});
		stage.Frames(1);
		for (int frame = 0; frame < 4; ++frame)
		{
			CAPTURE(frame);
			const TextureData shot = stage.Shot();
			for (const std::uint32_t x : {shot.width / 4, shot.width * 3 / 4})
			{
				CAPTURE(x);
				for (std::size_t each = 0; each < 3; ++each)
					CHECK(Channel(shot, x, shot.height / 2, each) == (each == channel ? 255 : 0));
			}
		}
	}
}


TEST_CASE("Views: one in a panel of the UI is drawn while the panel is, as the window would show it")
{
	ViewStage stage;
	if (!stage.pRenderer)
		return;
	entt::registry &registry = stage.scene.Registry();

	// What the window shows of the same, and then nothing in the world that shows the screen.
	registry.get<Scene::CameraComponent>(stage.camera).active = false;
	registry.get<Scene::CameraComponent>(stage.other).active = true;
	stage.Frames(ViewStage::kSettled);
	const glm::ivec3 whole = stage.Middle();
	registry.get<Scene::CameraComponent>(stage.camera).active = true;
	registry.get<Scene::CameraComponent>(stage.other).active = false;
	registry.remove<Scene::ScreensComponent>(stage.box);
	stage.Frames(4);
	CHECK(stage.Drawn(4) == 0);
	CHECK(Black(stage.Middle()));

	const OverlayTextureId texture = stage.frameUi.AddTexture({.screen = kScreen});
	const float left = 320.0f - 40.0f;
	const float top = 180.0f - 40.0f;
	const std::array<OverlayVertex, 4> corners{{
	    {.position = {left, top}, .uv = {0.0f, 0.0f}},
	    {.position = {left + 80.0f, top}, .uv = {1.0f, 0.0f}},
	    {.position = {left + 80.0f, top + 80.0f}, .uv = {1.0f, 1.0f}},
	    {.position = {left, top + 80.0f}, .uv = {0.0f, 1.0f}},
	}};
	stage.frameUi.Draw(corners, std::array<std::uint32_t, 6>{0, 1, 2, 0, 2, 3}, {0.0f, 0.0f}, texture);
	stage.Frames(ViewStage::kSettled);
	CHECK(stage.Drawn(4) == 4);
	const glm::ivec3 panel = stage.Middle();
	CHECK(Green(panel));
	for (int channel = 0; channel < 3; ++channel)
		CHECK(std::abs(panel[channel] - whole[channel]) <= 1);

	// Its screen gone, and back.
	const std::vector<ScreenSource> screens = std::exchange(stage.screens, {});
	stage.Frames(3);
	CHECK(Black(stage.Middle()));
	stage.screens = screens;
	stage.Frames(3);
	CHECK(Green(stage.Middle()));
	CHECK(stage.warnings.Messages().empty());
}
