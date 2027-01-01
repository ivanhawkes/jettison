#include <doctest/doctest.h>

#include <array>
#include <string>
#include <vector>

#include <entt/entt.hpp>
#include <glm/ext/matrix_transform.hpp>
#include <glm/glm.hpp>

#include "Stage.h"

using namespace Jettison;
using namespace Jettison::Render;

namespace
{
// Where a camera is put, and how far it is turned from looking along -Z, in degrees.
struct View
{
	glm::dvec3 place{0.0};
	float turn{0.0f};
};


struct Cut
{
	const char *pName;
	View to;
};


// Two rooms with a wall between: one by a lamp, and one with no roof, by the sun. What keeps something
// from frame to frame has something to keep in each: soft shadows of both, a floor whose reflections
// are rough, bars a pixel wide, and in a haze the shafts.
class RoomsStage : public Stage
{
  public:
	static constexpr double kApart = 12.0;
	static constexpr View kLampRoom{{0.0, 1.6, 2.5}, 0.0f};
	static constexpr View kSunRoom{{kApart, 1.6, 2.5}, 0.0f};

	static RendererOptions Options()
	{
		RendererOptions options;
		options.windowWidth = 480;
		options.windowHeight = 270;
		options.paths = {
		    .rayShadows = true,
		    .rayOcclusion = true,
		    .rayReflections = true,
		    .softShadows = true,
		    .glossyReflections = GlossyReflections::On};
		return options;
	}

	RoomsStage() : Stage{Options(), kLoaded}
	{
		if (!pRenderer)
			return;
		if (!pRenderer->Paths().glossyReflections.enabled || !pRenderer->Paths().softShadows.enabled)
		{
			MESSAGE("Not run: no soft shadows and glossy reflections by rays here");
			pRenderer.reset();
			return;
		}
		entt::registry &registry = scene.Registry();
		registry.destroy(box);
		const std::string floor = Material("floor", "0.6, 0.6, 0.6", 0.35f, 1);
		const std::string grey = Material("grey", "0.5, 0.5, 0.5", 0.9f);
		const std::string red = Material("red", "0.6, 0.1, 0.08", 0.9f);
		const std::string white = Material("white", "0.8, 0.8, 0.8", 0.9f);
		Put("base/materials/glow.material.yaml", "version: 1\nprogram: unlit\nparameters:\n"
		                                         "  - {name: color, value: [0.3, 0.7, 1, 900]}\n");
		for (const double x : {0.0, kApart})
		{
			const std::string &wall = x == 0.0 ? grey : red;
			Box({x, -0.1, 0.0}, {4.0, 0.1, 4.0}, floor);
			for (const double side : {-1.0, 1.0})
			{
				Box({x + 4.1 * side, 1.5, 0.0}, {0.1, 1.5, 4.2}, wall);
				Box({x, 1.5, 4.1 * side}, {4.0, 1.5, 0.1}, wall);
			}
			Box({x - 1.2, 0.5, -1.0}, {0.4, 0.5, 0.4}, white);
			Box({x + 1.3, 0.9, -1.8}, {0.3, 0.9, 0.3}, white);
			Box({x - 0.1, 1.2, -3.9}, {0.8, 0.5, 0.05}, "materials/glow.material.yaml");
			Box({x + 3.9, 1.2, -0.5}, {0.05, 0.6, 1.0}, "materials/glow.material.yaml");
			for (int bar = 0; bar < 12; ++bar)
				Box({x - 0.55 + 0.1 * bar, 1.0, -0.4}, {0.002, 1.0, 0.002}, white);
		}
		Box({0.0, 3.1, 0.0}, {4.2, 0.1, 4.2}, grey);

		const entt::entity lamp = registry.create();
		auto &light = registry.emplace<Scene::LightComponent>(lamp);
		light.lumens = 150'000.0f;
		light.range = 15.0f;
		light.castsShadows = true;
		light.size = 0.3f;
		registry.emplace<Scene::WorldTransformComponent>(lamp).matrix = At({-0.8, 2.3, 1.2});
		const entt::entity sun = registry.create();
		registry.emplace<Scene::SunComponent>(sun).lux = 6'000.0f;
		constexpr double kSunDistance = 1.0e11;
		registry.emplace<Scene::PlacementComponent>(
		    sun, Scene::PlacementComponent{.radius = 0.02 * kSunDistance});
		registry.emplace<Scene::WorldTransformComponent>(sun).matrix =
		    At(glm::normalize(glm::dvec3{-0.4, 1.0, 0.5}) * kSunDistance);
		Look(kLampRoom);
	}

	void Look(const View &view)
	{
		auto &seen = scene.Registry().get<Scene::CameraComponent>(camera);
		seen.position = view.place;
		seen.rotation = {0.0f, 0.0f, glm::radians(view.turn)};
		seen.verticalFovDegrees = 60.0f;
	}

	static glm::dmat4 At(const glm::dvec3 &place)
	{
		return glm::translate(glm::dmat4{1.0}, place);
	}

  private:
	std::string Material(
	    const std::string &name, const std::string &color, float roughness, int metallic = 0)
	{
		std::string path = "materials/" + name + ".material.yaml";
		Put("base/" + path, "version: 1\nprogram: mesh\nparameters:\n  - {name: baseColor, value: [" +
		                        color + ", 1]}\n  - {name: metallicRoughness, value: [" +
		                        std::to_string(metallic) + ", " + std::to_string(roughness) +
		                        ", 0, 0]}\n");
		return path;
	}

	void Box(const glm::dvec3 &centre, const glm::dvec3 &half, const std::string &material)
	{
		entt::registry &registry = scene.Registry();
		const entt::entity entity = registry.create();
		auto &mesh = registry.emplace<Scene::MeshComponent>(entity);
		mesh.shape = Scene::Shape::Box;
		mesh.material = material;
		registry.emplace<Scene::WorldTransformComponent>(entity).matrix = glm::scale(At(centre), half);
	}
};
} // namespace


TEST_CASE("Cuts: a shot's first frames are near what it settles to")
{
	RoomsStage stage;
	if (!stage.pRenderer)
		return;
	constexpr glm::dvec3 kAside{1.5, 1.6, 2.5};
	std::vector<Cut> cuts{
	    {"to the other room", RoomsStage::kSunRoom},
	    {"back to where it was a second ago", RoomsStage::kLampRoom},
	    {"a step and a half aside", {kAside}},
	};
	SUBCASE("in clear air")
	{
		cuts.push_back({"a turn on the spot", {kAside, 65.0f}});
		cuts.push_back({"a turn too small for a cut", {kAside, 30.0f}});
	}
	entt::registry &registry = stage.scene.Registry();
	SUBCASE("with an exposure that adapts")
	{
		registry.emplace<Scene::ExposureComponent>(
		    registry.create(),
		    Scene::ExposureComponent{
		        .value = Scene::kDefaultExposureValue, .least = 0.0f, .most = 16.0f});
	}
	SUBCASE("in a haze with shafts of light")
	{
		const entt::entity haze = registry.create();
		registry.emplace<Scene::HazeComponent>(
		    haze, Scene::HazeComponent{
		              .color = {20.0f, 22.0f, 25.0f}, .density = 0.06f, .albedo = glm::vec3{0.8f}});
		registry.emplace<Scene::WorldTransformComponent>(haze);
		stage.pRenderer->SetLightShafts(LightShafts::On);
	}
	stage.Frames(Stage::kSettled);

	// What one frame's samples leave to settle, and a quarter more.
	constexpr std::array<FromSettled, Stage::kAfterCut.size()> kMost{
	    {{2.1, 4100}, {1.75, 2800}, {0.95, 520}, {0.58, 190}}};
	for (const Cut &cut : cuts)
	{
		CAPTURE(std::string{cut.pName});
		stage.Look(cut.to);
		const std::array<FromSettled, Stage::kAfterCut.size()> after = stage.AfterCut();
		for (std::size_t shot = 0; shot < after.size(); ++shot)
		{
			CAPTURE(Stage::kAfterCut[shot]);
			CHECK(after[shot].mean <= kMost[shot].mean);
			CHECK(after[shot].wrong <= kMost[shot].wrong);
		}
	}
}


TEST_CASE("Cuts: a mirror by a planet shows it where it is, however lately the sky's light was baked")
{
	Stage stage{StageOptions(), Stage::kLoaded};
	if (!stage.pRenderer)
		return;
	entt::registry &registry = stage.scene.Registry();
	registry.destroy(stage.box);
	stage.Put(
	    "base/materials/mirror.material.yaml",
	    "version: 1\nprogram: mesh\nparameters:\n  - {name: baseColor, value: [0.9, 0.9, 0.9, 1]}\n"
	    "  - {name: metallicRoughness, value: [1, 0.2, 0, 0]}\n");
	registry.emplace<Scene::SkyComponent>(registry.create());
	const entt::entity sun = registry.create();
	registry.emplace<Scene::SunComponent>(sun).lux = 130'000.0f;
	registry.emplace<Scene::WorldTransformComponent>(sun).matrix = RoomsStage::At({0.0, 0.0, 1.5e11});

	// The planet between two places over it: under the one, and over the other.
	constexpr double kRadius = 6.371e6;
	const entt::entity planet = registry.create();
	auto &globe = registry.emplace<Scene::MeshComponent>(planet);
	globe.shape = Scene::Shape::Sphere;
	globe.color = {0.2f, 0.3f, 0.5f};
	registry.emplace<Scene::BodyComponent>(planet).name = "planet";
	registry.emplace<Scene::WorldTransformComponent>(planet).matrix =
	    glm::scale(glm::dmat4{1.0}, glm::dvec3{kRadius});
	constexpr double kFrom = kRadius + 4.0e5;
	const auto look = [&](const glm::dvec3 &place)
	{ registry.get<Scene::CameraComponent>(stage.camera).position = place; };
	constexpr double kTurned = 0.05;
	const glm::dvec3 above{0.0, kFrom, 0.0};
	const glm::dvec3 along{kFrom * std::sin(kTurned), kFrom * std::cos(kTurned), 0.0};
	const glm::dvec3 below{0.0, -kFrom, 0.0};
	for (const glm::dvec3 &place : {above, along, below})
	{
		const entt::entity ball = registry.create();
		auto &mesh = registry.emplace<Scene::MeshComponent>(ball);
		mesh.shape = Scene::Shape::Sphere;
		mesh.material = "materials/mirror.material.yaml";
		registry.emplace<Scene::WorldTransformComponent>(ball).matrix =
		    RoomsStage::At(place - glm::dvec3{0.0, 0.0, 4.0});
	}
	look(along);
	stage.Frames(Stage::kSettled);

	// A shot of two frames, whose own first baked the sky's light.
	look(above);
	stage.Frames(2);
	look(below);
	constexpr std::array<FromSettled, Stage::kAfterCut.size()> kMost{
	    {{0.3, 800}, {0.2, 400}, {0.15, 120}, {0.08, 30}}};
	const std::array<FromSettled, Stage::kAfterCut.size()> after = stage.AfterCut();
	for (std::size_t shot = 0; shot < after.size(); ++shot)
	{
		CAPTURE(Stage::kAfterCut[shot]);
		CHECK(after[shot].mean <= kMost[shot].mean);
		CHECK(after[shot].wrong <= kMost[shot].wrong);
	}

	// Cut in every frame, as a camera flown at thousands of metres a second is, it waits its turn.
	look(above);
	stage.Frames(1);
	look(below);
	CHECK(stage.AfterCut().front().wrong > 10'000);
}


TEST_CASE("Cuts: what fades in over a shot is whole in the next, and no sooner without a cut")
{
	Stage stage{StageOptions(), Stage::kLoaded};
	if (!stage.pRenderer)
		return;
	entt::registry &registry = stage.scene.Registry();
	const auto bright = [&]
	{
		const TextureData frame = stage.Shot();
		int count = 0;
		for (std::uint32_t y = 0; y < frame.height; ++y)
			for (std::uint32_t x = 0; x < frame.width; ++x)
				count += Channel(frame, x, y, 0) > 128 ? 1 : 0;
		return count;
	};
	const int one = bright();

	// So slow that what it has come to is no part of what a case measures.
	stage.pRenderer->SetFadeInSeconds(100.0f);
	const entt::entity other = registry.create();
	registry.emplace<Scene::MeshComponent>(other) = registry.get<Scene::MeshComponent>(stage.box);
	registry.emplace<Scene::WorldTransformComponent>(other).matrix =
	    glm::translate(glm::dmat4{1.0}, {2.5, 0.0, 0.0});
	stage.Frames(Stage::kLoaded);
	auto &position = registry.get<Scene::CameraComponent>(stage.camera).position;
	constexpr double kStep = 0.001;
	position.y += kStep;
	CHECK(bright() < one * 1.1);
	constexpr double kLeapt = 1.5;
	position.y += kLeapt;
	const int first = bright();
	CHECK(first > one * 1.8);
	stage.Frames(Stage::kSettled);
	CHECK(first == doctest::Approx(bright()).epsilon(0.01));
}
