#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <memory>

#include <doctest/doctest.h>
#include <glm/glm.hpp>

#include <jettison/core/File.h>
#include <jettison/jobs/IoWorker.h>
#include <jettison/jobs/WorkerPool.h>
#include <jettison/render/DebugDraw.h>
#include <jettison/render/IRenderer.h>
#include <jettison/render/Overlay.h>
#include <jettison/render/Texture.h>
#include <jettison/resource/ResourceManager.h>
#include <jettison/scene/Components.h>
#include <jettison/scene/Scene.h>
#include <jettison/test/Scratch.h>
#include <jettison/vfs/FileSystem.h>

#include "DeviceFixture.h"

namespace Jettison::Render
{
// A box a camera looks at squarely, offscreen under temporal anti-aliasing, on the device the suite's
// others take, with nothing round it.
class Stage : public Test::Scratch
{
  public:
	static constexpr double kCameraDistance = 8.0;
	static constexpr double kFaceDistance = kCameraDistance - 1.0;

	// Whatever the options have of anti-aliasing, it is temporal.
	explicit Stage(RendererOptions options = {}) : Test::Scratch{"render-stage-tests"}
	{
		files.AddMount({"assets", JETTISON_ENGINE_ASSET_DIR, false});
		std::filesystem::create_directories(Path("base"));
		files.AddMount({"base", Path("base"), false});
		Put("base/materials/lit.material.yaml", "version: 1\nprogram: mesh\nparameters:\n"
		                                        "  - {name: baseColor, value: [0, 0, 0, 1]}\n"
		                                        "  - {name: emissive, value: [1, 1, 1, 1]}\n");
		options.antialiasing = Antialiasing::Temporal;
		pRenderer = OffscreenRenderer(files, resources, workers, options);
		if (!pRenderer)
			return;
		pRenderer->SetBloom(0.0f);
		entt::registry &registry = scene.Registry();

		// The scene update's, not run here: the draws are collected past those hidden.
		registry.storage<Scene::HiddenComponent>();
		camera = registry.create();
		registry.emplace<Scene::CameraComponent>(
		    camera, Scene::CameraComponent{
		                .position = {0.0, 0.0, kCameraDistance},
		                .rotation = glm::vec3{0.0f},
		                .verticalFovDegrees = 90.0f});
		box = registry.create();
		auto &mesh = registry.emplace<Scene::MeshComponent>(box);
		mesh.shape = Scene::Shape::Box;
		mesh.material = "materials/lit.material.yaml";
		registry.emplace<Scene::WorldTransformComponent>(box);
		Frames(kSettled);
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
			pRenderer->Render(scene, {}, frameUi, {}, seconds);
		}
	}


	TextureData Shot(double step = 1.0 / 60.0)
	{
		const std::filesystem::path path = Path("shot.png");
		pRenderer->RequestScreenshot(path);
		Frames(1, step);
		pRenderer->Finish();
		return DecodeImageTopLevel(Core::ReadFile(path), false, "shot.png");
	}

	// Frames enough for the scene's material to be in and a history whole.
	static constexpr int kSettled = 48;

	Vfs::FileSystem files;
	Jobs::IoWorker worker;
	Jobs::WorkerPool workers{2};
	Resource::ResourceManager resources{files, worker, {.hotReload = false}};
	Scene::Scene scene{&resources};
	Overlay frameUi;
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
