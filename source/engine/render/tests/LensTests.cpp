#include <doctest/doctest.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <numbers>
#include <string>
#include <vector>

#include <glm/ext/matrix_transform.hpp>
#include <glm/glm.hpp>

#include <jettison/render/IRenderer.h>
#include <jettison/render/Texture.h>
#include <jettison/scene/Components.h>
#include <jettison/scene/Scene.h>

#include "Stage.h"

using namespace Jettison;
using namespace Jettison::Render;

namespace
{
// What a pixel is at the distance of the stage's box, whose near face the bar's is as far off as.
constexpr double kMetresAPixel = Stage::kFaceDistance / Stage::kFocal;


// A stage with a post that stands still before the camera, and a bar behind it that goes across.
class MovingStage : public Stage
{
  public:
	static constexpr double kPixelsAFrame = 12.0;

	MovingStage() : Stage{StageOptions(), kLoaded}
	{
		if (!pRenderer)
			return;
		entt::registry &registry = scene.Registry();
		registry.get<Scene::WorldTransformComponent>(box).matrix =
		    glm::scale(glm::translate(glm::dmat4{1.0}, {0.0, 0.0, 3.0}), {0.1, 1.0, 0.1});
		Put("base/materials/dim.material.yaml", "version: 1\nprogram: mesh\nparameters:\n"
		                                        "  - {name: baseColor, value: [0, 0, 0, 1]}\n"
		                                        "  - {name: emissive, value: [0.1, 0.5, 1, 1000]}\n");
		bar = registry.create();
		auto &mesh = registry.emplace<Scene::MeshComponent>(bar);
		mesh.shape = Scene::Shape::Box;
		mesh.material = "materials/dim.material.yaml";
		registry.emplace<Scene::WorldTransformComponent>(bar);
		Place(0.0);
		Frames(kLoaded);
	}


	void Place(double pixels)
	{
		scene.Registry().get<Scene::WorldTransformComponent>(bar).matrix = glm::scale(
		    glm::translate(glm::dmat4{1.0}, {pixels * kMetresAPixel, 0.0, 0.9}), {0.4, 0.4, 0.1});
	}


	// The last of a few frames the bar moves in, from a clock held, so that each run is the same.
	TextureData Moved(double pixelsAFrame = kPixelsAFrame)
	{
		constexpr int kFrames = 6;
		Place(-kFrames * pixelsAFrame);
		Restart();
		for (int frame = 1; frame < kFrames; ++frame)
		{
			Place((frame - kFrames) * pixelsAFrame);
			Frames(1);
		}
		Place(0.0);
		return Shot();
	}

	entt::entity bar{entt::null};
};


// How many pixels of the frame's middle row, right of the middle, are neither the bar's nor the dark's:
// the bar's blue is over 200 where it is whole.
int EdgePixels(const TextureData &frame)
{
	int count = 0;
	for (std::uint32_t x = frame.width / 2; x < frame.width; ++x)
	{
		const int blue = Channel(frame, x, frame.height / 2, 2);
		count += blue > 12 && blue < 190 ? 1 : 0;
	}
	return count;
}


// How much the frame differs from another in a rectangle about its middle.
int DifferenceAbout(const TextureData &a, const TextureData &b, int halfWidth, int halfHeight)
{
	int most = 0;
	for (int y = -halfHeight; y < halfHeight; ++y)
		for (int x = -halfWidth; x < halfWidth; ++x)
			for (std::size_t channel = 0; channel < 3; ++channel)
			{
				const auto at = [&](const TextureData &frame)
				{
					return Channel(
					    frame, static_cast<std::uint32_t>(static_cast<int>(frame.width) / 2 + x),
					    static_cast<std::uint32_t>(static_cast<int>(frame.height) / 2 + y), channel);
				};
				most = std::max(most, std::abs(at(a) - at(b)));
			}
	return most;
}


// The post is 0.2 m wide with its face 4.9 m off: 11 pixels each side of the middle, and 10 clear of
// its edge.
constexpr int kPostHalfWidth = 10;
constexpr int kPostHalfHeight = 100;
} // namespace


TEST_CASE("Motion blur: what moves is blurred along its way, and what stands before it is as it was")
{
	MovingStage stage;
	if (!stage.pRenderer)
		return;
	const TextureData sharp = stage.Moved();
	const int sharpEdge = EdgePixels(sharp);
	CHECK(sharpEdge <= 3);

	stage.pRenderer->SetMotionBlur(true);
	const TextureData blurred = stage.Moved();

	// Half of the way it goes in a frame, a shutter's share, and the half-size blur's own softness.
	const int edge = EdgePixels(blurred);
	CHECK(edge >= 4);
	CHECK(edge <= 11);
	CHECK(DifferenceAbout(sharp, blurred, kPostHalfWidth, kPostHalfHeight) == 0);

	// What stands still is as sharp, and the frame with it off again the same to the byte.
	CHECK(Difference(stage.Moved(0.0), (stage.pRenderer->SetMotionBlur(false), stage.Moved(0.0))) == 0);
	CHECK(Difference(sharp, stage.Moved()) == 0);
}


TEST_CASE("Motion blur: what passes before a still thing is over it for as long as it is there")
{
	MovingStage stage;
	if (!stage.pRenderer)
		return;
	entt::registry &registry = stage.scene.Registry();
	registry.get<Scene::WorldTransformComponent>(stage.box).matrix =
	    glm::scale(glm::translate(glm::dmat4{1.0}, {0.0, 0.0, -2.0}), {8.0, 8.0, 0.1});
	stage.pRenderer->SetMotionBlur(true);
	const TextureData frame = stage.Moved();

	// Across the bar's right edge the wall's red shows more and more, half of it at the edge: 31 pixels
	// off, where the bar's face is.
	const auto red = [&](int x)
	{
		return Channel(
		    frame, static_cast<std::uint32_t>(static_cast<int>(frame.width) / 2 + x), frame.height / 2,
		    0);
	};
	const int edge = static_cast<int>(std::lround(0.4 * Stage::kFocal / Stage::kFaceDistance));
	const int bar = red(edge - 8);
	const int wall = red(edge + 8);
	CHECK(wall > bar + 60);
	CHECK(red(edge - 1) > bar + 10);
	CHECK(red(edge + 1) < wall - 5);
	for (int x = edge - 8; x < edge + 8; ++x)
		CHECK(red(x + 1) >= red(x) - 6);
}


TEST_CASE(
    "Motion blur: none of a cut, of what post-processing leaves alone, or of a recording's many "
    "samples")
{
	MovingStage stage;
	if (!stage.pRenderer)
		return;
	entt::registry &registry = stage.scene.Registry();
	const TextureData sharp = stage.Moved();
	const auto shoot = [&](const auto &change)
	{
		stage.Moved();
		change();
		return stage.Shot();
	};
	auto &player = registry.emplace<Scene::SequencePlayerComponent>(stage.camera);
	player.started = true;
	player.weight = 1.0f;
	player.verticalFovDegrees = registry.get<Scene::CameraComponent>(stage.camera).verticalFovDegrees;
	player.pose.position = {0.0, 0.0, Stage::kCameraDistance};
	const auto step = [&](bool cut)
	{
		return [&, cut]
		{
			player.pose.position.x += 0.2;
			player.cut = cut;
		};
	};
	const TextureData cut = shoot(step(true));
	player.cut = false;
	player.pose.position.x = 0.0;

	// Its shutter alone, with no word of the player's.
	player.shutter = 0.5f;
	const TextureData cutWithShutter = shoot(step(true));
	CHECK(Difference(cut, cutWithShutter) == 0);
	player.cut = false;
	player.pose.position.x = 0.0;
	CHECK(EdgePixels(stage.Moved()) > EdgePixels(sharp));

	registry.emplace<Scene::MaskComponent>(stage.bar).unprocessed = true;
	const TextureData masked = stage.Moved();
	player.shutter = 0.0f;
	CHECK(DifferenceAbout(masked, stage.Moved(), 28, 20) == 0);
	registry.remove<Scene::MaskComponent>(stage.bar);

	// So many that each is drawn by itself, whatever was drawn before it.
	const auto samples = [&](float shutter)
	{
		constexpr std::uint32_t kSamples = 8;
		player.shutter = shutter;
		TextureData last;
		for (std::uint32_t index = 0; index < kSamples; ++index)
		{
			stage.pRenderer->SetSample({.written = false, .index = index, .count = kSamples});
			stage.Place((static_cast<double>(index) - 7.0) * MovingStage::kPixelsAFrame);
			last = stage.Shot();
		}
		return last;
	};
	CHECK(Difference(samples(0.0f), samples(1.0f)) == 0);
}


TEST_CASE("Lens flares: a light flares by how much of it is seen, and not from the frame's edge")
{
	Stage stage{StageOptions(), Stage::kLoaded};
	if (!stage.pRenderer)
		return;
	entt::registry &registry = stage.scene.Registry();
	stage.Put(
	    "base/materials/lamp.material.yaml", "version: 1\nprogram: unlit\nparameters:\n"
	                                         "  - {name: color, value: [1, 1, 1, 200000]}\n");
	registry.get<Scene::MeshComponent>(stage.box).material = "materials/lamp.material.yaml";
	const auto lamp = [&](double x, double y)
	{
		registry.get<Scene::WorldTransformComponent>(stage.box).matrix =
		    glm::scale(glm::translate(glm::dmat4{1.0}, {x, y, 0.0}), glm::dvec3{0.12});
	};
	const entt::entity wall = registry.create();
	auto &mesh = registry.emplace<Scene::MeshComponent>(wall);
	mesh.shape = Scene::Shape::Box;
	mesh.color = {0.0f, 0.0f, 0.0f};
	registry.emplace<Scene::WorldTransformComponent>(wall);
	const auto cover = [&](double x)
	{
		registry.get<Scene::WorldTransformComponent>(wall).matrix =
		    glm::scale(glm::translate(glm::dmat4{1.0}, {x - 1.0, 0.0, 1.0}), {1.0, 3.0, 0.1});
	};
	cover(-50.0);
	stage.pRenderer->SetBloom(0.04f);
	lamp(-1.2, 0.8);
	stage.Frames(Stage::kSettled);
	const TextureData plain = stage.Shot();
	auto &camera = registry.get<Scene::CameraComponent>(stage.camera);
	camera.flares = 1.0f;

	// The light added over the half of the frame the lamp is not in, where its ghosts are and its
	// streak is not.
	const auto ghosts = [&]
	{
		const TextureData frame = stage.Shot();
		double sum = 0.0;
		for (std::uint32_t y = frame.height * 9 / 16; y < frame.height; ++y)
			for (std::uint32_t x = frame.width / 2; x < frame.width; ++x)
				for (std::size_t channel = 0; channel < 3; ++channel)
					sum += Channel(frame, x, y, channel) - Channel(plain, x, y, channel);
		return sum;
	};
	const double whole = ghosts();
	CHECK(whole > 10'000.0);

	// Behind a wall bit by bit, and out of the frame bit by bit: never brighter for it, never out at
	// once.
	const auto fades = [&](const auto &place, int steps)
	{
		double last = whole;
		for (int index = 0; index <= steps; ++index)
		{
			place(static_cast<double>(index) / steps);
			stage.Frames(8);
			const double now = ghosts();
			CAPTURE(index);
			CHECK(now <= last + 0.12 * whole);
			CHECK(now >= last - 0.45 * whole);
			last = now;
		}
		CHECK(last <= 0.01 * whole);
	};
	SUBCASE("behind a wall")
	{
		// The wall's face is 6.9 m from the camera, and the lamp's middle 8.
		fades([&](double share) { cover(-1.2 * 6.9 / 8.0 - 0.16 + 0.32 * share); }, 12);
	}
	SUBCASE("out of the frame")
	{
		fades([&](double share) { lamp(-1.2 - 3.4 * share, 0.8); }, 24);
	}
	SUBCASE("no flares over what post-processing leaves alone")
	{
		const entt::entity screen = registry.create();
		auto &shown = registry.emplace<Scene::MeshComponent>(screen);
		shown.shape = Scene::Shape::Box;
		shown.color = {0.0f, 0.0f, 0.0f};
		registry.emplace<Scene::MaskComponent>(screen).unprocessed = true;
		registry.emplace<Scene::WorldTransformComponent>(screen).matrix =
		    glm::scale(glm::translate(glm::dmat4{1.0}, {2.0, -1.0, 0.0}), {2.0, 0.9, 0.1});
		stage.Frames(Stage::kSettled);
		const TextureData frame = stage.Shot();
		CHECK(Channel(frame, 480, 260, 0) == 0);
		CHECK(Channel(frame, 480, 260, 1) == 0);
	}
}
