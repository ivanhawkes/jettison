#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <memory>
#include <numbers>
#include <vector>

#include <doctest/doctest.h>
#include <glm/glm.hpp>

#include <jettison/core/File.h>
#include <jettison/jobs/IoWorker.h>
#include <jettison/jobs/WorkerPool.h>
#include <jettison/render/DebugDraw.h>
#include <jettison/render/IRenderer.h>
#include <jettison/render/Overlay.h>
#include <jettison/render/Screen.h>
#include <jettison/render/Texture.h>
#include <jettison/resource/ResourceManager.h>
#include <jettison/scene/Components.h>
#include <jettison/scene/Scene.h>
#include <jettison/test/Scratch.h>
#include <jettison/vfs/FileSystem.h>

#include "DeviceFixture.h"

namespace Jettison::Render
{
// The middle of a 1920 x 1080 frame seen at 90 degrees, pixel for pixel: what a case measures in pixels
// is as large as in the whole of that one, which costs a software device nine times as much.
inline RendererOptions StageOptions()
{
	RendererOptions options;
	options.windowWidth = 640;
	options.windowHeight = 360;
	return options;
}


// How far a frame is from what its view settles to: in levels of 255 over the whole picture, and how
// many pixels are more than kWrong off, which an eye sees as something left there.
struct FromSettled
{
	static constexpr double kWrong = 24.0;

	double mean{0.0};
	int wrong{0};
};


// A box a camera looks at squarely, offscreen, on the device the suite's
// others take, with nothing round it.
class Stage : public Test::Scratch
{
  public:
	static constexpr double kCameraDistance = 8.0;
	static constexpr double kFaceDistance = kCameraDistance - 1.0;

	// How many pixels wide a metre is a metre away, whatever the frame's size.
	static constexpr double kFocal = 540.0;

	// Frames enough for a history to be whole, and for the scene's material alone to be in: a case that
	// sets its own scene draws the first once it is set, not before as well.
	static constexpr int kSettled = 48;
	static constexpr int kLoaded = 4;

	explicit Stage(
	    const RendererOptions &options = StageOptions(), int frames = kSettled, bool presented = false)
	    : Test::Scratch{"render-stage-tests"}
	{
		files.AddMount({"assets", JETTISON_ENGINE_ASSET_DIR, false});
		std::filesystem::create_directories(Path("base"));
		files.AddMount({"base", Path("base"), false});
		Put("base/materials/lit.material.yaml", "version: 1\nprogram: mesh\nparameters:\n"
		                                        "  - {name: baseColor, value: [0, 0, 0, 1]}\n"
		                                        "  - {name: emissive, value: [1, 1, 1, 1000]}\n");
		pRenderer = OffscreenRenderer(files, resources, workers, options, true, presented);
		if (!pRenderer)
			return;
		pRenderer->SetBloom(0.0f);
		entt::registry &registry = scene.Registry();

		// The scene update's, not run here: the draws are collected past those hidden.
		registry.storage<Scene::HiddenComponent>();
		camera = registry.create();
		registry.emplace<Scene::CameraComponent>(
		    camera,
		    Scene::CameraComponent{
		        .position = {0.0, 0.0, kCameraDistance},
		        .rotation = glm::vec3{0.0f},
		        .verticalFovDegrees = static_cast<float>(
		            2.0 * std::atan(options.windowHeight * 0.5 / kFocal) * 180.0 / std::numbers::pi)});
		box = registry.create();
		auto &mesh = registry.emplace<Scene::MeshComponent>(box);
		mesh.shape = Scene::Shape::Box;
		mesh.material = "materials/lit.material.yaml";
		registry.emplace<Scene::WorldTransformComponent>(box);
		Frames(frames);
	}


	// The clock moves on a frame before each, unless it is held.
	void Frames(int count, double step = 1.0 / 60.0)
	{
		for (int frame = 0; frame < count; ++frame)
		{
			seconds += step;
			worker.WaitIdle();
			resources.Update();
			pRenderer->BeginUi();
			pRenderer->EndUi();
			pRenderer->Render(scene, {}, frameUi, screens, seconds);
		}
	}


	// The clock held for a frame, from which a history and the frames' turns begin again, as in a stage
	// made anew.
	void Restart()
	{
		Frames(1, 0.0);
	}


	TextureData Shot(double step = 1.0 / 60.0)
	{
		const std::filesystem::path path = Path("shot.png");
		pRenderer->RequestScreenshot(path);
		Frames(1, step);
		pRenderer->Finish();
		return DecodeImageTopLevel(Core::ReadFile(path), false, "shot.png");
	}

	// The first, second, fourth and eighth frame of a shot, once a case has put the camera where it is
	// cut to. It is left settled, for the next cut to be from there.
	static constexpr std::array<int, 4> kAfterCut{1, 2, 4, 8};
	std::array<FromSettled, kAfterCut.size()> AfterCut()
	{
		std::array<TextureData, kAfterCut.size()> shots;
		int drawn = 0;
		for (std::size_t shot = 0; shot < shots.size(); ++shot)
		{
			Frames(kAfterCut[shot] - drawn - 1);
			shots[shot] = Shot();
			drawn = kAfterCut[shot];
		}
		constexpr int kMeant = 4;
		Frames(kSettled - kAfterCut.back() - kMeant);

		// The noise that is always there is no fault of a cut.
		std::vector<double> settled(shots.front().bytes.size());
		for (int frame = 0; frame < kMeant; ++frame)
		{
			const TextureData shot = Shot();
			for (std::size_t at = 0; at < settled.size(); ++at)
				settled[at] += std::to_integer<int>(shot.bytes[at]) / static_cast<double>(kMeant);
		}
		std::array<FromSettled, kAfterCut.size()> off;
		for (std::size_t shot = 0; shot < shots.size(); ++shot)
		{
			for (std::size_t pixel = 0; pixel < settled.size(); pixel += 4)
			{
				double most = 0.0;
				for (std::size_t at = pixel; at < pixel + 3; ++at)
				{
					const double by =
					    std::abs(std::to_integer<int>(shots[shot].bytes[at]) - settled[at]);
					off[shot].mean += by;
					most = std::max(most, by);
				}
				off[shot].wrong += most > FromSettled::kWrong ? 1 : 0;
			}
			off[shot].mean /= static_cast<double>(settled.size() / 4 * 3);
		}
		return off;
	}

	Vfs::FileSystem files;
	Jobs::IoWorker worker;
	Jobs::WorkerPool workers{2};
	Resource::ResourceManager resources{files, worker, {.hotReload = false}};
	Scene::Scene scene{&resources};
	Overlay frameUi;
	std::vector<ScreenSource> screens;
	double seconds{0.0};
	entt::entity camera{entt::null};
	entt::entity box{entt::null};

	// Null where there is no device.
	std::unique_ptr<IRenderer> pRenderer;
};


// The most any channel of any pixel differs by between two frames.
inline int Difference(const TextureData &a, const TextureData &b)
{
	REQUIRE(a.bytes.size() == b.bytes.size());
	int most = 0;
	for (std::size_t at = 0; at < a.bytes.size(); ++at)
		most = std::max(
		    most, std::abs(std::to_integer<int>(a.bytes[at]) - std::to_integer<int>(b.bytes[at])));
	return most;
}


inline int Channel(const TextureData &frame, std::uint32_t x, std::uint32_t y, std::size_t channel)
{
	return std::to_integer<int>(frame.bytes[(std::size_t{y} * frame.width + x) * 4 + channel]);
}
} // namespace Jettison::Render
