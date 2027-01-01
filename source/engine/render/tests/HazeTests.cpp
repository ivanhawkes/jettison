// haze.glsl compiled as C++ (render/Haze.h) against sums over many small steps in double precision, and
// against what the renderer draws of a haze over each kind of thing that is seen through it.

#include <doctest/doctest.h>

#include <glm/gtc/color_space.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtx/component_wise.hpp>

#include <cmath>
#include <cstring>
#include <numbers>
#include <string>
#include <vector>

#include <jettison/render/Atmosphere.h>
#include <jettison/render/Haze.h>
#include <jettison/render/WaterWaves.h>

#include "Stage.h"

using namespace Jettison;
using namespace Jettison::Render;

// The shaders' own source, as C++.
namespace HazeTestGlsl
{
using namespace glm;
#include "fog.glsl"
#include "haze.glsl"
#include "shafts.glsl"
} // namespace HazeTestGlsl

namespace
{
namespace Glsl = HazeTestGlsl;

constexpr double kEarthRadius = 6.371e6;

// Frames enough for what is shadowed of a haze's light to be steady (shafts_steady.comp).
constexpr int kSteadied = 24;


// The share let through a haze by many steps, from a place given over its base and up its own way.
double ThroughBySteps(const Scene::HazeComponent &haze, double height, double rise, double distance)
{
	constexpr int kSteps = 200'000;
	double thickness = 0.0;
	for (int step = 0; step < kSteps; ++step)
	{
		const double at = height + rise * distance * (step + 0.5) / kSteps;
		thickness += haze.height > 0.0f ? std::exp(-at / haze.height) : 1.0;
	}
	return std::exp(-haze.density * thickness * distance / kSteps);
}


glm::dmat4 At(const glm::dvec3 &place)
{
	return glm::translate(glm::dmat4{1.0}, place);
}


// The stage in linear light, with nothing on it but what a case puts there.
class HazeStage : public Stage
{
  public:
	explicit HazeStage(const PathSettings &paths = {.rayShadows = false}) : Stage{Options(paths), 1}
	{
		if (!pRenderer)
			return;
		pRenderer->SetFadeInSeconds(0.0f);
		pRenderer->SetDebugView(DebugView::Linear);
		scene.Registry().destroy(box);
	}

	static RendererOptions Options(const PathSettings &paths)
	{
		RendererOptions options = StageOptions();
		options.ambientOcclusion = false;
		options.paths = paths;
		return options;
	}

	std::string Material(const std::string &name, const std::string &text)
	{
		std::string path = "materials/" + name + ".material.yaml";
		Put("base/" + path, "version: 1\nprogram: " + text);
		return path;
	}

	std::string Glow(const std::string &name, int nits)
	{
		return Material(
		    name,
		    "unlit\nparameters:\n  - {name: color, value: [1, 1, 1, " + std::to_string(nits) + "]}\n");
	}

	entt::entity Box(const glm::dvec3 &centre, const glm::dvec3 &half, std::string material)
	{
		entt::registry &registry = scene.Registry();
		const entt::entity entity = registry.create();
		auto &mesh = registry.emplace<Scene::MeshComponent>(entity);
		mesh.shape = Scene::Shape::Box;
		mesh.material = std::move(material);
		registry.emplace<Scene::WorldTransformComponent>(entity).matrix = glm::scale(At(centre), half);
		return entity;
	}

	entt::entity Haze(const Scene::HazeComponent &haze, const glm::dmat4 &world)
	{
		const entt::entity entity = scene.Registry().create();
		scene.Registry().emplace<Scene::HazeComponent>(entity, haze);
		scene.Registry().emplace<Scene::WorldTransformComponent>(entity).matrix = world;
		return entity;
	}

	entt::entity Fog(const Scene::FogComponent &fog, const glm::dmat4 &world)
	{
		const entt::entity entity = scene.Registry().create();
		scene.Registry().emplace<Scene::FogComponent>(entity, fog);
		scene.Registry().emplace<Scene::WorldTransformComponent>(entity).matrix = world;
		return entity;
	}

	entt::entity Sun(const glm::dvec3 &toSun, float lux)
	{
		const entt::entity entity = scene.Registry().create();
		scene.Registry().emplace<Scene::SunComponent>(entity).lux = lux;
		scene.Registry().emplace<Scene::WorldTransformComponent>(entity).matrix =
		    At(glm::normalize(toSun) * 1.5e11);
		return entity;
	}

	entt::entity Lamp(const glm::dvec3 &place, float lumens)
	{
		const entt::entity entity = scene.Registry().create();
		auto &light = scene.Registry().emplace<Scene::LightComponent>(entity);
		light.lumens = lumens;
		light.range = 30.0f;
		light.castsShadows = true;
		scene.Registry().emplace<Scene::WorldTransformComponent>(entity).matrix = At(place);
		return entity;
	}

	// As the frame has it, in steps of its 8 bits.
	static glm::vec3 LightAt(const TextureData &frame, std::uint32_t x, std::uint32_t y)
	{
		return {Channel(frame, x, y, 0), Channel(frame, x, y, 1), Channel(frame, x, y, 2)};
	}

	static std::uint32_t Column(double across, double away)
	{
		return static_cast<std::uint32_t>(320.0 + across * kFocal / away);
	}

	// The way through a pixel's middle, as long as it takes to go a metre ahead.
	static glm::dvec3 WayOf(std::uint32_t x, std::uint32_t y)
	{
		return {(x + 0.5 - 320.0) / kFocal, (180.0 - y - 0.5) / kFocal, -1.0};
	}
};


// Within two steps of a light given in the display's whites, thousands of nits.
void CheckNear(const glm::vec3 &shown, const glm::vec3 &expected)
{
	for (int channel = 0; channel < 3; ++channel)
	{
		CAPTURE(channel);
		CHECK(std::abs(shown[channel] - 255.0f * glm::convertLinearToSRGB(expected)[channel]) <= 2.0f);
	}
}
} // namespace


TEST_CASE("Haze: what a way lets through is what many small steps of it do")
{
	const glm::dvec3 camera{3.0e6, 40.0, -2.0e6};
	for (const float height : {0.0f, 2.0f, 60.0f, 9000.0f})
		for (const double over : {-20.0, 0.0, 3.0, 400.0})
			for (const double degrees : {-90.0, -4.0, -0.01, 0.0, 0.002, 1.0, 35.0, 90.0})
				for (const double distance : {0.5, 30.0, 2500.0})
				{
					CAPTURE(height);
					CAPTURE(over);
					CAPTURE(degrees);
					CAPTURE(distance);
					const Scene::HazeComponent haze{
					    .color = {100.0f, 200.0f, 300.0f}, .density = 0.004f, .height = height};
					const GpuHaze packed =
					    PackHaze(haze, At(camera - glm::dvec3{0.0, over, 0.0}), camera);
					const double angle = glm::radians(degrees);
					const glm::vec3 way{std::cos(angle), std::sin(angle), 0.0f};
					const HazeSample seen = HazeAlong(packed, glm::vec3{0.0f}, way, float(distance));
					const double through = ThroughBySteps(haze, over, std::sin(angle), distance);
					CHECK(std::abs(seen.through.g - through) < 1e-4);
					CHECK(
					    seen.light.b ==
					    doctest::Approx(300.0 * (1.0 - through)).epsilon(0.001).scale(1.0));

					// From elsewhere, and in two parts, it is the same.
					const glm::vec3 half = way * float(distance * 0.5);
					const HazeSample near = HazeAlong(packed, {}, way, float(distance * 0.5));
					const HazeSample far = HazeAlong(packed, half, way, float(distance * 0.5));
					CHECK(std::abs(near.through.g * far.through.g - through) < 1e-4);
				}
}


TEST_CASE(
    "Haze: its height is its entity's, and the sky is seen over a low one and not through one level")
{
	const Scene::HazeComponent mist{.density = 0.05f, .height = 4.0f};
	const glm::dmat4 tilted = glm::rotate(At({0.0, -2.0, 0.0}), glm::radians(90.0), {0.0, 0.0, 1.0});
	constexpr float kSky = 1.0e9f;

	// Its Y is the world's -X.
	const GpuHaze packed = PackHaze(mist, tilted, {0.0, 0.0, 0.0});
	CHECK(
	    HazeAlong(packed, {}, {-1.0f, 0.0f, 0.0f}, kSky).through.r == doctest::Approx(std::exp(-0.2f)));
	CHECK(HazeAlong(packed, {}, {1.0f, 0.0f, 0.0f}, kSky).through.r == 0.0f);
	CHECK(HazeAlong(packed, {}, {0.0f, 1.0f, 0.0f}, kSky).through.r == 0.0f);

	// From 10 km over it the ground is veiled, and from far below it nothing is seen.
	const GpuHaze above = PackHaze(mist, At({0.0, 0.0, 0.0}), {0.0, 10'000.0, 0.0});
	CHECK(
	    HazeAlong(above, {}, {0.0f, -1.0f, 0.0f}, 10'000.0f).through.r ==
	    doctest::Approx(std::exp(-0.2f)));
	CHECK(HazeAlong(above, {}, {0.0f, 1.0f, 0.0f}, kSky).through.r == 1.0f);
	const GpuHaze below = PackHaze(mist, At({0.0, 0.0, 0.0}), {0.0, -10'000.0, 0.0});
	CHECK(HazeAlong(below, {}, {0.0f, 1.0f, 0.0f}, 10.0f).through.r == 0.0f);
}


TEST_CASE("Haze: a thing is seen through a body's air where the way to it comes under the air's top")
{
	const Scene::AtmosphereComponent air;
	const auto seen = [&](double height, const Math::DSphere &thing)
	{
		return SeenThroughAir(
		    PackAtmosphere(air, {0.0f, float(-kEarthRadius - height), 0.0f}, float(kEarthRadius)),
		    thing);
	};
	CHECK(seen(2.0, {{0.0, 0.0, -50.0}, 1.0}));

	// From orbit: what flies beside is not, what stands on the ground is, and so is what has sunk past
	// the limb.
	CHECK_FALSE(seen(400'000.0, {{0.0, 0.0, -5000.0}, 100.0}));
	CHECK_FALSE(seen(400'000.0, {{0.0, 1.0e8, 0.0}, 100.0}));
	CHECK(seen(400'000.0, {{0.0, -400'000.0, 0.0}, 100.0}));
	CHECK(seen(400'000.0, {{0.0, -1.0e6, -3.0e6}, 100.0}));
	CHECK(seen(400'000.0, {{0.0, -3.2e7, -1.0e8}, 100.0}));
}


TEST_CASE("Haze: all that is drawn is seen through it by the closed form, whatever way it is drawn")
{
	HazeStage stage;
	if (!stage.pRenderer)
		return;
	const glm::dvec3 eye{0.0, 0.0, Stage::kCameraDistance};
	const std::string wall = stage.Glow("wall", 300);
	const std::string pane = stage.Material(
	    "pane", "mesh\nparameters:\n  - {name: baseColor, value: [0, 0, 0, 0.5]}\n"
	            "  - {name: alphaBlend, value: [1, 0, 0, 0]}\n"
	            "  - {name: emissive, value: [1, 1, 1, 400]}\n");
	const std::string clear = stage.Material(
	    "clear", "mesh\nparameters:\n  - {name: baseColor, value: [1, 1, 1, 1]}\n"
	             "  - {name: metallicRoughness, value: [0, 0, 0, 0]}\n"
	             "  - {name: ior, value: [1, 0, 0, 0]}\n"
	             "  - {name: transmission, value: [1, 0, 0, 0]}\n");
	const glm::dvec3 half{0.4, 0.4, 0.01};
	stage.Box({0.0, 0.0, -12.0}, {14.0, 3.0, 0.01}, wall);
	stage.Box({-3.0, 0.0, -2.0}, half, stage.Glow("board", 700));
	stage.Box({-1.0, 0.0, -2.0}, half, pane);
	const entt::entity seenThrough = stage.Box({1.0, 0.0, -2.0}, half, clear);
	entt::registry &registry = stage.scene.Registry();
	const entt::entity puff = registry.create();
	registry.emplace<Scene::WorldTransformComponent>(puff).matrix = At({3.0, 0.0, -2.0});
	auto &emitter = registry.emplace<Scene::ParticleEmitterComponent>(puff);
	emitter.rate = 0.0f;
	emitter.burst = 1;
	emitter.lifetime = 1.0e5f;
	emitter.speed = 0.0f;
	emitter.size = glm::vec2{0.8f};
	emitter.color = {1.0f, 1.0f, 1.0f, 200.0f};
	emitter.colorEnd = emitter.color;
	emitter.opacity = 0.6f;
	emitter.capacity = 1;

	// Thinning up a way of its own, so that no two pixels here have the same of it.
	const glm::dmat4 leaning = glm::rotate(At({1.0, -2.0, 0.0}), 0.5, {0.3, 0.0, 1.0});
	const Scene::HazeComponent mist{
	    .color = {500.0f, 250.0f, 100.0f}, .density = 0.06f, .height = 9.0f};
	const GpuHaze packed = PackHaze(mist, leaning, eye);

	stage.Frames(Stage::kLoaded);
	stage.Restart();
	const TextureData clearDay = stage.Shot();
	const entt::entity haze = stage.Haze(mist, leaning);
	stage.Frames(Stage::kLoaded);
	stage.Restart();
	const TextureData hazy = stage.Shot();

	// What is seen of a light on a plane so far ahead of the camera, by the closed form.
	const auto veiled = [&](std::uint32_t x, std::uint32_t y, double ahead)
	{
		const glm::dvec3 way = HazeStage::WayOf(x, y);
		return HazeAlong(packed, {}, glm::vec3{glm::normalize(way)}, float(glm::length(way) * ahead));
	};
	constexpr std::uint32_t kRow = 180;
	const auto over = [&](std::uint32_t x, double ahead, double light, double share)
	{
		const HazeSample wallSeen = veiled(x, kRow, 19.99);
		const glm::vec3 behind = wallSeen.light + wallSeen.through * 300.0f;
		const HazeSample near = veiled(x, kRow, ahead);
		return (near.through * float(light) + near.light * float(1.0 - share) + behind * float(share)) /
		       1000.0f;
	};
	const auto column = [](double across) { return HazeStage::Column(across, 10.0); };
	{
		CAPTURE("the wall");
		CheckNear(HazeStage::LightAt(hazy, column(0.0), kRow), over(column(0.0), 19.99, 300.0, 0.0));
	}
	{
		CAPTURE("the board");
		CheckNear(HazeStage::LightAt(hazy, column(-3.0), kRow), over(column(-3.0), 9.99, 700.0, 0.0));
	}
	{
		CAPTURE("the pane");
		CheckNear(HazeStage::LightAt(hazy, column(-1.0), kRow), over(column(-1.0), 9.99, 200.0, 0.5));
	}
	{
		CAPTURE("what refracts, and lets all through");
		CheckNear(HazeStage::LightAt(hazy, column(1.0), kRow), over(column(1.0), 9.99, 0.0, 1.0));
	}
	{
		CAPTURE("the particle");
		CheckNear(HazeStage::LightAt(hazy, column(3.0), kRow), over(column(3.0), 10.0, 200.0, 0.4));
	}
	for (const std::uint32_t row : {10u, 80u, 350u})
	{
		CAPTURE(row);
		CheckNear(HazeStage::LightAt(hazy, 320, row), veiled(320, row, 1.0e8).light / 1000.0f);
	}

	// With its code in and nothing of it, the frame is the one there was.
	registry.get<Scene::HazeComponent>(haze).density = 0.0f;
	stage.Frames(Stage::kLoaded);
	stage.Restart();
	CHECK(Difference(stage.Shot(), clearDay) == 0);
	registry.get<Scene::HazeComponent>(haze).density = 0.06f;
	registry.emplace<Scene::HiddenComponent>(haze);
	registry.emplace<Scene::HiddenComponent>(seenThrough);
	stage.Frames(Stage::kLoaded);
	CheckNear(HazeStage::LightAt(stage.Shot(), column(0.0), kRow), glm::vec3{0.3f});
}


TEST_CASE("Haze: a mirror shows a thing through all the haze there is on the way by it")
{
	HazeStage stage{{.rayShadows = true, .rayOcclusion = false, .rayReflections = true}};
	if (!stage.pRenderer)
		return;
	if (!stage.pRenderer->Paths().rayReflections.enabled)
	{
		MESSAGE("Not run: " << stage.pRenderer->Paths().rayReflections.why);
		return;
	}

	// A mirror whose face is at z = 0, and a board behind the camera whose face is at z = 20.
	stage.Box(
	    {0.0, 0.0, -1.0}, {9.0, 9.0, 1.0},
	    stage.Material(
	        "mirror", "mesh\nparameters:\n  - {name: baseColor, value: [1, 1, 1, 1]}\n"
	                  "  - {name: metallicRoughness, value: [1, 0, 0, 0]}\n"));
	const entt::entity board = stage.Box({0.0, 0.0, 21.0}, {4.0, 4.0, 1.0}, stage.Glow("board", 800));
	stage.Haze({.color = {600.0f, 300.0f, 150.0f}, .density = 0.04f}, glm::dmat4{1.0});
	stage.Frames(Stage::kLoaded);
	const double through = std::exp(-0.04 * (Stage::kCameraDistance + 20.0));
	const glm::vec3 hazed = glm::vec3{0.6f, 0.3f, 0.15f} * float(1.0 - through);
	CheckNear(HazeStage::LightAt(stage.Shot(), 320, 180), hazed + float(0.8 * through));

	// And with nothing there, the haze has no end.
	stage.scene.Registry().destroy(board);
	stage.Frames(Stage::kSettled);
	CheckNear(HazeStage::LightAt(stage.Shot(), 320, 180), {0.6f, 0.3f, 0.15f});
}


TEST_CASE("Haze: what stands in a body's air is seen through as much of it as the ground there is")
{
	HazeStage stage;
	if (!stage.pRenderer)
		return;
	entt::registry &registry = stage.scene.Registry();
	const entt::entity body = registry.create();
	auto &globe = registry.emplace<Scene::MeshComponent>(body);
	globe.shape = Scene::Shape::Sphere;
	globe.material = stage.Glow("ground", 0);
	registry.emplace<Scene::BodyComponent>(body).name = "body";
	Scene::AtmosphereComponent air;
	air.mie = 2.0e-5f;
	air.mieExtinction = 2.2e-5f;
	registry.emplace<Scene::AtmosphereComponent>(body, air);
	registry.emplace<Scene::WorldTransformComponent>(body).matrix =
	    glm::scale(At({0.0, -kEarthRadius - 100.0, Stage::kCameraDistance}), glm::dvec3{kEarthRadius});
	const glm::dvec3 toSun = glm::normalize(glm::dvec3{3.0, 4.0, -2.0});
	const entt::entity sun = registry.create();
	registry.emplace<Scene::SunComponent>(
	    sun, Scene::SunComponent{.color = {1.0f, 0.9f, 0.8f}, .lux = 60'000.0f});
	registry.emplace<Scene::WorldTransformComponent>(sun).matrix = At(toSun * 1.5e11);

	// Boards that give no light, each further than the last and beside it: what is seen of them is the
	// air.
	const std::string black = globe.material;
	const std::vector<double> distances{300.0, 2000.0, 9000.0};
	for (std::size_t board = 0; board < distances.size(); ++board)
	{
		const double away = distances[board];
		stage.Box(
		    {(double(board) - 1.0) * 0.3 * away, 0.0, Stage::kCameraDistance - away - 1.0},
		    {0.1 * away, 0.05 * away, 1.0}, black);
	}
	stage.Frames(2 * Stage::kLoaded);
	const TextureData frame = stage.Shot();
	const GpuAtmosphere packed =
	    PackAtmosphere(air, {0.0f, float(-kEarthRadius - 100.0), 0.0f}, float(kEarthRadius));
	for (std::size_t board = 0; board < distances.size(); ++board)
	{
		CAPTURE(board);
		const std::uint32_t x = HazeStage::Column((double(board) - 1.0) * 0.3, 1.0);
		const glm::dvec3 way = HazeStage::WayOf(x, 180);
		const AtmosphereSample ground = TraceAtmosphere(
		    packed, glm::vec3{glm::normalize(way)}, float(glm::length(way) * distances[board]),
		    glm::vec3{toSun});
		const glm::vec3 expected = ground.inscattered * glm::vec3{1.0f, 0.9f, 0.8f} * 60.0f;
		if (board > 0)
			CHECK(expected.b > 0.04f);
		CheckNear(HazeStage::LightAt(frame, x, 180), expected);
	}

	// The ground's own, by the plain program that has none of a body's air: where the way meets the
	// sphere.
	const std::uint32_t row = 250;
	const glm::vec3 way{glm::normalize(HazeStage::WayOf(320, row))};
	const AtmosphereSample below = TraceAtmosphere(packed, way, 1.0e6f, glm::vec3{toSun});
	const glm::vec3 expected = below.inscattered * glm::vec3{1.0f, 0.9f, 0.8f} * 60.0f;
	CHECK(expected.b > 0.01f);
	CheckNear(HazeStage::LightAt(frame, 320, row), expected);
}


TEST_CASE("Light shafts: a haze in a box is as thick as many small steps through the box find it")
{
	const glm::dvec3 camera{3.0e6, 40.0, -2.0e6};
	const glm::dmat4 turned =
	    glm::rotate(At(camera + glm::dvec3{1.0, 0.5, -4.0}), 0.4, {0.2, 1.0, 0.1});
	const glm::dvec3 half{3.0, 1.5, 2.0};
	Scene::HazeComponent haze{.density = 0.3f};
	haze.boxed = true;
	const GpuHaze packed = PackHaze(haze, glm::scale(turned, half), camera);
	for (const glm::dvec3 &from : {glm::dvec3{0.0}, glm::dvec3{1.0, 0.4, -3.5}})
		for (const glm::dvec3 &towards :
		     {glm::dvec3{0.2, 0.1, -1.0}, glm::dvec3{1.0, 0.0, 0.0}, glm::dvec3{-0.3, -0.2, 0.9}})
		{
			constexpr int kSteps = 100'000;
			constexpr double kDistance = 12.0;
			const glm::dvec3 way = glm::normalize(towards);
			int within = 0;
			for (int step = 0; step < kSteps; ++step)
			{
				const glm::dvec3 at = from + way * (kDistance * (step + 0.5) / kSteps);
				const glm::dvec4 own = glm::inverse(turned) * glm::dvec4{camera + at, 1.0};
				within += glm::all(glm::lessThanEqual(glm::abs(glm::dvec3{own}), half)) ? 1 : 0;
			}
			const double through = std::exp(-0.3 * kDistance * within / kSteps);
			CHECK(
			    HazeAlong(packed, glm::vec3{from}, glm::vec3{way}, float(kDistance)).through.g ==
			    doctest::Approx(through).epsilon(1.0e-3));
		}

	// A box of no size holds none.
	CHECK(PackHaze(haze, glm::scale(turned, {1.0, 0.0, 1.0}), camera).light.a == 0.0f);
}


TEST_CASE(
    "Light shafts: a haze sends on what it does all ways, and a grid's depths go back to their cells")
{
	double all = 0.0;
	constexpr int kSteps = 20'000;
	for (int step = 0; step < kSteps; ++step)
		all += Glsl::HazePhase(float(-1.0 + 2.0 * (step + 0.5) / kSteps)) * 4.0 * std::numbers::pi /
		       kSteps;
	CHECK(all == doctest::Approx(1.0).epsilon(1.0e-4));
	for (const float share : {0.0f, 0.1f, 0.5f, 0.9f, 1.0f})
		CHECK(Glsl::ShaftsShare(Glsl::ShaftsDepth(share)) == doctest::Approx(share).epsilon(1.0e-4));
	CHECK(Glsl::ShaftsDepth(1.0f) == doctest::Approx(Glsl::kShaftsReach));
}


TEST_CASE("Light shafts: off, a haze that light goes through is the one it was to the bit")
{
	HazeStage stage;
	if (!stage.pRenderer)
		return;
	stage.Box({0.0, 0.0, -12.0}, {14.0, 3.0, 0.01}, stage.Glow("wall", 300));
	stage.Sun({1.0, 1.0, -0.5}, 20'000.0f);
	const entt::entity haze =
	    stage.Haze({.color = {200.0f, 100.0f, 50.0f}, .density = 0.05f}, glm::dmat4{1.0});
	stage.Frames(Stage::kLoaded);
	stage.Restart();
	const TextureData before = stage.Shot();
	stage.scene.Registry().get<Scene::HazeComponent>(haze).albedo = glm::vec3{0.8f};
	stage.Frames(Stage::kLoaded);
	stage.Restart();
	CHECK(Difference(stage.Shot(), before) == 0);

	// And on, it is another.
	stage.pRenderer->SetLightShafts(LightShafts::On);
	stage.Frames(Stage::kLoaded);
	CHECK(Difference(stage.Shot(), before) > 20);
}


TEST_CASE(
    "Light shafts: all that is seen through a haze has the sun's light on the way to it, with no seam")
{
	HazeStage stage;
	if (!stage.pRenderer)
		return;

	// From before the wall, which else would shadow the haze it is seen through.
	constexpr float kLux = 10'000.0f;
	const glm::dvec3 toSun = glm::normalize(glm::dvec3{0.5, 1.0, 0.6});
	const entt::entity sun = stage.Sun(toSun, kLux);
	const std::string clear = stage.Material(
	    "clear", "mesh\nparameters:\n  - {name: baseColor, value: [1, 1, 1, 1]}\n"
	             "  - {name: metallicRoughness, value: [0, 0, 0, 0]}\n"
	             "  - {name: ior, value: [1, 0, 0, 0]}\n"
	             "  - {name: transmission, value: [1, 0, 0, 0]}\n");
	stage.Box({0.0, 0.0, -12.0}, {14.0, 3.0, 0.01}, stage.Glow("wall", 300));
	stage.Box({-3.0, 0.0, -2.0}, {0.4, 0.4, 0.01}, stage.Glow("board", 700));
	stage.Box({1.0, 0.0, -2.0}, {0.4, 0.4, 0.01}, clear);
	entt::registry &registry = stage.scene.Registry();
	const entt::entity puff = registry.create();
	registry.emplace<Scene::WorldTransformComponent>(puff).matrix = At({3.0, 0.0, -2.0});
	auto &emitter = registry.emplace<Scene::ParticleEmitterComponent>(puff);
	emitter.rate = 0.0f;
	emitter.burst = 1;
	emitter.lifetime = 1.0e5f;
	emitter.speed = 0.0f;
	emitter.size = glm::vec2{0.8f};
	emitter.color = {1.0f, 1.0f, 1.0f, 200.0f};
	emitter.colorEnd = emitter.color;
	emitter.opacity = 0.6f;
	emitter.capacity = 1;
	const Scene::HazeComponent mist{
	    .color = {50.0f, 25.0f, 0.0f}, .density = 0.05f, .albedo = {0.9f, 0.6f, 0.3f}};
	stage.Haze(mist, glm::dmat4{1.0});
	stage.pRenderer->SetLightShafts(LightShafts::On);
	stage.Frames(kSteadied);
	const TextureData frame = stage.Shot();

	constexpr std::uint32_t kRow = 180;
	const auto over = [&](std::uint32_t x, std::uint32_t y, double ahead, double light, double share,
	                      double wallAhead)
	{
		const glm::dvec3 way = HazeStage::WayOf(x, y);
		const glm::vec3 sent =
		    mist.color +
		    mist.albedo * (kLux * Glsl::HazePhase(float(glm::dot(glm::normalize(way), toSun))));
		const auto near = float(std::exp(-0.05 * glm::length(way) * ahead));
		const auto far = float(std::exp(-0.05 * glm::length(way) * wallAhead));
		const glm::vec3 behind = sent * (1.0f - far) + 300.0f * far;
		return (near * float(light) + sent * ((1.0f - near) * float(1.0 - share)) +
		        behind * float(share)) /
		       1000.0f;
	};
	const auto column = [](double across) { return HazeStage::Column(across, 10.0); };
	{
		CAPTURE("the wall");
		CheckNear(
		    HazeStage::LightAt(frame, column(0.0), kRow),
		    over(column(0.0), kRow, 19.99, 300.0, 0.0, 19.99));
	}
	{
		CAPTURE("the board");
		CheckNear(
		    HazeStage::LightAt(frame, column(-3.0), kRow),
		    over(column(-3.0), kRow, 9.99, 700.0, 0.0, 19.99));
	}
	{
		CAPTURE("what refracts, and lets all through");
		CheckNear(
		    HazeStage::LightAt(frame, column(1.0), kRow),
		    over(column(1.0), kRow, 9.99, 0.0, 1.0, 19.99));
	}
	{
		CAPTURE("the particle");
		CheckNear(
		    HazeStage::LightAt(frame, column(3.0), kRow),
		    over(column(3.0), kRow, 10.0, 200.0, 0.4, 19.99));
	}

	// The sky, past the end of the grid.
	CheckNear(HazeStage::LightAt(frame, 320, 10), over(320, 10, 1.0e6, 0.0, 0.0, 1.0e6));

	// By none of the sun's light, what is left is the haze's own.
	registry.get<Scene::SunComponent>(sun).haze = 0.0f;
	const glm::vec3 unlit = HazeStage::LightAt(stage.Shot(), 320, 10);
	CheckNear(unlit, mist.color / 1000.0f);
}


TEST_CASE(
    "Light shafts: a lamp lights the haze about it, by its own share, and a thing before it shadows it")
{
	HazeStage stage{{.rayShadows = true, .rayOcclusion = false, .rayReflections = false}};
	if (!stage.pRenderer)
		return;
	const entt::entity lamp = stage.Lamp({0.0, 0.0, 0.0}, 600'000.0f);
	stage.Haze(
	    {.color = glm::vec3{0.0f}, .density = 0.04f, .albedo = glm::vec3{0.9f}}, glm::dmat4{1.0});
	stage.pRenderer->SetLightShafts(LightShafts::On);
	stage.Frames(kSteadied);
	const TextureData whole = stage.Shot();

	// Two metres and more to the side of the lamp, where a cell is small to how fast its light changes.
	for (const double across : {2.0, 3.5})
	{
		CAPTURE(across);
		const std::uint32_t x = HazeStage::Column(across, Stage::kCameraDistance);
		const glm::dvec3 way = glm::normalize(HazeStage::WayOf(x, 180));
		constexpr int kSteps = 20'000;
		constexpr double kFarthest = 60.0;
		double sent = 0.0;
		for (int step = 0; step < kSteps; ++step)
		{
			const double along = kFarthest * (step + 0.5) / kSteps;
			const glm::dvec3 toLamp = glm::dvec3{0.0, 0.0, -Stage::kCameraDistance} - way * along;
			const double away = glm::length(toLamp);
			const double window = std::max(1.0 - std::pow(away / 30.0, 4.0), 0.0);
			sent += 600'000.0 / (4.0 * std::numbers::pi) / (away * away) * window * window *
			        Glsl::HazePhase(float(glm::dot(toLamp, way) / away)) * 0.9 * 0.04 *
			        std::exp(-0.04 * along) * kFarthest / kSteps;
		}
		CAPTURE(sent);
		CHECK(sent > 20.0);
		CheckNear(HazeStage::LightAt(whole, x, 180), glm::vec3{float(sent / 1000.0)});
	}

	const std::uint32_t side = HazeStage::Column(2.0, Stage::kCameraDistance);
	const auto linear = [&](const TextureData &frame, std::uint32_t x)
	{ return glm::convertSRGBToLinear(HazeStage::LightAt(frame, x, 180) / 255.0f).g; };
	const float full = linear(whole, side);
	entt::registry &registry = stage.scene.Registry();
	registry.get<Scene::LightComponent>(lamp).haze = 0.5f;
	stage.Frames(1);
	CHECK(linear(stage.Shot(), side) == doctest::Approx(0.5f * full).epsilon(0.05));
	registry.get<Scene::LightComponent>(lamp).haze = 3.0f;
	stage.Frames(1);
	CHECK(linear(stage.Shot(), side) == doctest::Approx(3.0f * full).epsilon(0.05));
	registry.get<Scene::LightComponent>(lamp).haze = 1.0f;

	// A board stood to the right of the lamp has the haze past it dark, and that to the left as it was.
	stage.Box({0.5, 0.0, 0.0}, {0.05, 3.0, 3.0}, stage.Glow("dark", 0));
	stage.Frames(kSteadied);
	const TextureData broken = stage.Shot();
	if (stage.pRenderer->Paths().rayShadows.enabled)
		CHECK(linear(broken, side) < 0.3f * full);
	const std::uint32_t left = HazeStage::Column(-3.5, Stage::kCameraDistance);
	CHECK(linear(broken, left) == doctest::Approx(linear(whole, left)).epsilon(0.1));

	// Put out, the lamp leaves nothing in the very next frame, nor where it was when it has gone.
	registry.get<Scene::LightComponent>(lamp).lumens = 0.0f;
	CHECK(linear(stage.Shot(), left) == 0.0f);
}


TEST_CASE("Light shafts: a lamp that swings leaves no trail, and a room that flies keeps its shafts")
{
	HazeStage stage{{.rayShadows = true, .rayOcclusion = false, .rayReflections = false}};
	if (!stage.pRenderer)
		return;
	entt::registry &registry = stage.scene.Registry();
	const entt::entity lamp = stage.Lamp({-2.0, 0.0, 0.0}, 400'000.0f);
	const entt::entity post = stage.Box({0.0, 0.0, 0.0}, {0.2, 3.0, 0.2}, stage.Glow("dark", 0));
	const entt::entity haze = stage.Haze(
	    {.color = glm::vec3{0.0f}, .density = 0.04f, .albedo = glm::vec3{0.9f}}, glm::dmat4{1.0});
	stage.pRenderer->SetLightShafts(LightShafts::On);
	stage.Frames(kSteadied);
	const TextureData still = stage.Shot();

	// The room, its things and its camera, flown on by a hundred metres each frame.
	for (int frame = 0; frame < 8; ++frame)
	{
		const glm::dvec3 step{60.0, 0.0, -80.0};
		for (const entt::entity entity : {lamp, post, haze})
		{
			glm::dmat4 &matrix = registry.get<Scene::WorldTransformComponent>(entity).matrix;
			matrix = At(step) * matrix;
		}
		registry.get<Scene::CameraComponent>(stage.camera).position += step;
		stage.Frames(1);
	}
	CHECK(Difference(stage.Shot(), still) < 4);

	// Swung across in twelve frames, and there against a lamp that has stood there since long.
	const glm::dmat4 start = registry.get<Scene::WorldTransformComponent>(lamp).matrix;
	for (int frame = 1; frame <= 12; ++frame)
	{
		registry.get<Scene::WorldTransformComponent>(lamp).matrix =
		    At({4.0 * frame / 12.0, 0.0, 0.0}) * start;
		stage.Frames(1);
	}
	const TextureData swung = stage.Shot();
	stage.Frames(kSteadied);
	const TextureData stood = stage.Shot();
	CHECK(Difference(swung, still) > 60);
	CHECK(Difference(swung, stood) < 8);
}


namespace
{
// How dense a volume is at a place in it, in half sides from its middle, of its densest.
double FogAt(const Scene::FogComponent &fog, const glm::dvec3 &place)
{
	if (fog.shape == Scene::FogShape::Ball)
	{
		const double inside = std::max(1.0 - glm::dot(place, place), 0.0);
		return inside * inside;
	}
	const glm::vec3 edge = fog.edge.value_or(glm::vec3{0.5f});
	const glm::vec3 opposite = fog.edgeOpposite.value_or(edge);
	double share = 1.0;
	for (int axis = 0; axis < 3; ++axis)
		for (const auto &[off, over] :
		     {std::pair{1.0 - place[axis], double{edge[axis]}},
		      std::pair{1.0 + place[axis], double{opposite[axis]}}})
		{
			const double in = over > 0.0 ? std::clamp(off / over, 0.0, 1.0) : (off >= 0.0 ? 1.0 : 0.0);
			share *= in * in * (3.0 - 2.0 * in);
		}
	return share;
}


Glsl::Fog AsProgram(const GpuFog &packed)
{
	Glsl::Fog fog;
	std::memcpy(&fog, &packed, sizeof(fog));
	return fog;
}
} // namespace


TEST_CASE("Fog: how thick a volume is along a way is what many small steps through it find")
{
	const glm::dvec3 camera{3.0e6, 40.0, -2.0e6};
	const glm::dvec3 half{3.0, 0.8, 2.0};
	const glm::dmat4 turned =
	    glm::rotate(At(camera + glm::dvec3{1.0, 0.5, -4.0}), 0.4, {0.2, 1.0, 0.1});
	const glm::dmat4 world = glm::scale(turned, half);
	const glm::dmat4 toFog = glm::inverse(world);
	using Scene::FogComponent;
	using Scene::FogShape;
	const std::vector<FogComponent> fogs{
	    {.shape = FogShape::Ball, .noise = 0.0f},
	    {.edge = glm::vec3{0.0f}, .noise = 0.0f},
	    {.edge = glm::vec3{0.3f}, .noise = 0.0f},
	    {.edge = glm::vec3{1.0f}, .noise = 0.0f},
	    {.edge = glm::vec3{0.0f, 0.8f, 0.0f}, .edgeOpposite = glm::vec3{0.0f}, .noise = 0.0f}};
	for (std::size_t index = 0; index < fogs.size(); ++index)
	{
		CAPTURE(index);
		const GpuFog packed = PackFog(fogs[index], world, camera, 1.0f, 0.0);
		double worst = 0.0;
		for (int turn = 0; turn < 400; ++turn)
		{
			// Ways of all kinds by the golden angle, from in it and out of it, some cut short by a
			// wall.
			const double up = 1.0 - 2.0 * (turn + 0.5) / 400.0;
			const double round = turn * 2.399963229728653;
			const double level = std::sqrt(1.0 - up * up);
			const glm::dvec3 way{level * std::cos(round), up, level * std::sin(round)};
			const glm::dvec3 through =
			    glm::dvec3{
			        turned *
			        glm::dvec4{
			            half *
			                glm::dvec3{
			                    std::sin(turn * 1.1), std::sin(turn * 2.3), std::sin(turn * 3.7)} *
			                0.9,
			            1.0}} -
			    camera;
			const glm::dvec3 from = through - way * (turn % 3 == 0 ? 0.0 : 7.0);
			const double distance = turn % 2 == 0 ? 7.4 : 20.0;
			constexpr int kSteps = 4000;
			double thickness = 0.0;
			for (int step = 0; step < kSteps; ++step)
			{
				const glm::dvec3 at = from + way * (distance * (step + 0.5) / kSteps);
				const glm::dvec3 place{toFog * glm::dvec4{camera + at, 1.0}};
				if (glm::all(glm::lessThanEqual(glm::abs(place), glm::dvec3{1.0})))
					thickness += FogAt(fogs[index], place) * distance / kSteps;
			}
			const double found =
			    double{FogThickness(packed, glm::vec3{from}, glm::vec3{way}, float(distance))};
			if (found > 0.0)
				CHECK(
				    Glsl::MeetsFog(
				        AsProgram(packed), glm::vec3{from}, glm::vec3{way}, float(distance)));
			worst = std::max(worst, std::abs(std::exp(-found) - std::exp(-thickness)));
		}
		CAPTURE(worst);

		// Of what is let through; a ball's and a sharp box's are exact, but for the sum's own steps.
		CHECK(worst < (index < 2 ? 0.003 : 0.02));
	}

	// Past its face, not a sixteenth of a millimetre of it, nor in one of no size.
	const GpuFog box = PackFog(fogs[2], glm::scale(At({0.0, 0.0, -4.0}), half), {}, 1.0f, 0.0);
	CHECK(FogThickness(box, {}, {0.0f, 0.0f, -1.0f}, 2.0f) == 0.0f);
	CHECK(FogThickness(box, {0.0f, 0.801f, 0.0f}, {0.0f, 0.0f, -1.0f}, 20.0f) == 0.0f);
	CHECK(FogThickness(box, {0.0f, 0.0f, -6.001f}, {0.0f, 0.0f, -1.0f}, 20.0f) == 0.0f);
	CHECK(FogThickness(box, {}, {0.0f, 0.0f, -1.0f}, 20.0f) > 1.0f);
	const GpuFog none = PackFog(fogs[2], glm::scale(At({}), {1.0, 0.0, 1.0}), {}, 1.0f, 0.0);
	CHECK(FogThickness(none, {}, {0.0f, 0.0f, -1.0f}, 20.0f) == 0.0f);
}


TEST_CASE("Fog: its billows are as thick along a way as at each place of it, and drift with no jump")
{
	const Scene::FogComponent fog{
	    .edge = glm::vec3{0.0f}, .noise = 0.25f, .noiseSize = 1.5f, .drift = {0.4f, 0.1f, 0.0f}};
	const glm::dmat4 world = glm::scale(At({0.0, 0.0, -4.0}), {3.0, 1.0, 2.0});
	const Glsl::Fog billows = AsProgram(PackFog(fog, world, {}, 1.0f, 12.0));
	double least = 1.0e9;
	double most = 0.0;
	for (const glm::vec3 &towards :
	     {glm::vec3{0.0f, 0.0f, -1.0f}, glm::vec3{0.3f, 0.1f, -1.0f}, glm::vec3{-0.5f, -0.1f, -1.0f}})
	{
		const glm::vec3 way = glm::normalize(towards);
		const Glsl::FogSpan span = Glsl::FogAlong(billows, glm::vec3{0.0f}, way, 30.0f);
		const glm::vec3 at = Glsl::FogPlace(billows, glm::vec3{0.0f});
		const glm::vec3 goes = Glsl::FogWay(billows, way);
		constexpr int kSteps = 4000;
		double thickness = 0.0;
		for (int step = 0; step < kSteps; ++step)
		{
			const float along =
			    span.enters + (span.leaves - span.enters) * (float(step) + 0.5f) / kSteps;
			const auto here = double{Glsl::FogBillows(billows, at, goes, along, along)};
			least = std::min(least, here);
			most = std::max(most, here);
			thickness += here * double{span.leaves - span.enters} / kSteps;
		}
		CHECK(double{span.thickness} == doctest::Approx(thickness).epsilon(1.0e-3));
	}
	CHECK(least < 0.8);
	CHECK(most > 1.2);

	// From inside a mist's soft top, a way a little under level has what one a little over it has.
	const Scene::FogComponent mist{
	    .edge = glm::vec3{0.0f, 1.0f, 0.0f},
	    .edgeOpposite = glm::vec3{0.0f},
	    .noise = 0.8f,
	    .noiseSize = 1.4f};
	const GpuFog low = PackFog(mist, glm::scale(At({0.3, -0.1, -4.0}), {1.5, 0.2, 6.0}), {}, 0.6f, 5.0);
	const auto tilted = [&](int step)
	{
		return FogThickness(
		    low, {}, glm::normalize(glm::vec3{0.1f, float(step) * 1.0e-4f, -1.0f}), 30.0f);
	};
	float sharpest = 0.0f;
	for (int step = -200; step < 200; ++step)
		sharpest =
		    std::max(sharpest, std::abs(tilted(step + 1) - 2.0f * tilted(step) + tilted(step - 1)));
	CHECK(sharpest < 0.02f);

	// A day on, a sixtieth of a second moves them as little as at first.
	const glm::vec3 across = glm::normalize(glm::vec3{0.2f, 0.05f, -1.0f});
	const auto thick = [&](double time)
	{ return FogThickness(PackFog(fog, world, {}, 1.0f, time), {}, across, 30.0f); };
	for (const double time : {0.0, 86'400.0})
		for (int frame = 0; frame < 600; ++frame)
			CHECK(std::abs(thick(time + (frame + 1) / 60.0) - thick(time + frame / 60.0)) < 0.02f);
	CHECK(std::abs(thick(3.0) - thick(0.0)) > 0.02f);
}


TEST_CASE(
    "Fog: all that is seen through a volume is veiled to its own depth, with no cells at its edge, "
    "shafts off and on")
{
	HazeStage stage;
	if (!stage.pRenderer)
		return;
	constexpr float kLux = 10'000.0f;
	const glm::dvec3 toSun = glm::normalize(glm::dvec3{0.5, 1.0, 0.6});
	stage.Sun(toSun, kLux);
	const std::string clear = stage.Material(
	    "clear", "mesh\nparameters:\n  - {name: baseColor, value: [1, 1, 1, 1]}\n"
	             "  - {name: metallicRoughness, value: [0, 0, 0, 0]}\n"
	             "  - {name: ior, value: [1, 0, 0, 0]}\n"
	             "  - {name: transmission, value: [1, 0, 0, 0]}\n");
	stage.Box({0.0, 0.0, -12.0}, {14.0, 3.0, 0.01}, stage.Glow("wall", 300));
	stage.Box({-1.5, 0.0, -2.0}, {0.4, 0.4, 0.01}, stage.Glow("board", 700));
	stage.Box({1.5, 0.0, -2.0}, {0.4, 0.4, 0.01}, clear);
	entt::registry &registry = stage.scene.Registry();
	stage.Frames(Stage::kLoaded);
	stage.Restart();
	const TextureData clearDay = stage.Shot();

	// From two metres before the boards to two past them, and narrower than the view.
	const Scene::FogComponent bank{
	    .color = {50.0f, 25.0f, 0.0f},
	    .albedo = {0.9f, 0.6f, 0.3f},
	    .edge = glm::vec3{0.4f},
	    .noise = 0.3f};
	const glm::dmat4 world = glm::scale(At({0.0, 0.0, -2.0}), {3.0, 1.2, 2.0});
	const entt::entity fog = stage.Fog(bank, world);
	const GpuFog packed = PackFog(bank, world, {0.0, 0.0, Stage::kCameraDistance}, bank.density, 0.0);
	constexpr std::uint32_t kRow = 180;
	for (const bool shafts : {false, true})
	{
		CAPTURE(shafts);
		stage.pRenderer->SetLightShafts(shafts ? LightShafts::On : LightShafts::Off);
		stage.Frames(shafts ? kSteadied : Stage::kLoaded);
		stage.Restart();
		stage.Frames(shafts ? kSteadied : 0);
		const TextureData frame = stage.Shot();
		const auto seen =
		    [&](std::uint32_t x, std::uint32_t y, double ahead, double light, double share)
		{
			const glm::dvec3 way = HazeStage::WayOf(x, y);
			const glm::vec3 along{glm::normalize(way)};
			const glm::vec3 sent =
			    bank.color +
			    (shafts ? bank.albedo *
			                  (kLux * Glsl::HazePhase(float(glm::dot(glm::normalize(way), toSun))))
			            : glm::vec3{0.0f});
			const auto through = [&](double to)
			{ return std::exp(-FogThickness(packed, {}, along, float(glm::length(way) * to))); };
			const float near = through(ahead);
			const float far = through(19.99);
			const glm::vec3 behind = sent * (1.0f - far) + 300.0f * far;
			return (near * float(light) + sent * ((1.0f - near) * float(1.0 - share)) +
			        behind * float(share)) /
			       1000.0f;
		};

		// The wall right across the fog's edge at the left, pixel by pixel: every one its own way's.
		int off = 0;
		for (std::uint32_t x = 60; x < 220; ++x)
		{
			const glm::vec3 expected =
			    255.0f * glm::convertLinearToSRGB(seen(x, 130, 19.99, 300.0, 0.0));
			const glm::vec3 apart = glm::abs(HazeStage::LightAt(frame, x, 130) - expected);
			off = std::max(off, int(std::ceil(std::max({apart.r, apart.g, apart.b}) - 0.5f)));
		}
		CHECK(off <= 2);
		const std::uint32_t board = HazeStage::Column(-1.5, 10.0);
		CheckNear(HazeStage::LightAt(frame, board, kRow), seen(board, kRow, 9.99, 700.0, 0.0));
		const std::uint32_t glass = HazeStage::Column(1.5, 10.0);
		CheckNear(HazeStage::LightAt(frame, glass, kRow), seen(glass, kRow, 9.99, 0.0, 1.0));
	}

	// A level of none is a clear day, to the bit.
	stage.pRenderer->SetLightShafts(LightShafts::Off);
	registry.emplace<Scene::FogLevelComponent>(fog, 0.0f);
	stage.Frames(Stage::kLoaded);
	stage.Restart();
	CHECK(Difference(stage.Shot(), clearDay) == 0);
}


TEST_CASE("Fog: none of it comes through a wall, and of two the nearer hides the farther")
{
	HazeStage stage;
	if (!stage.pRenderer)
		return;
	stage.Sun({0.5, 1.0, 0.6}, 10'000.0f);
	stage.Box({0.0, 0.0, 0.0}, {14.0, 3.0, 0.01}, stage.Glow("wall", 300));
	stage.pRenderer->SetLightShafts(LightShafts::On);
	stage.Frames(Stage::kLoaded);
	stage.Restart();
	const TextureData bare = stage.Shot();
	const Scene::FogComponent thick{
	    .color = {900.0f, 0.0f, 0.0f},
	    .density = 5.0f,
	    .albedo = glm::vec3{0.0f},
	    .edge = glm::vec3{0.0f},
	    .noise = 0.0f};

	// A bank that fills the room behind a wall two centimetres thick, to its far face.
	const entt::entity behind = stage.Fog(thick, glm::scale(At({0.0, 0.0, -2.01}), {14.0, 3.0, 2.0}));
	Scene::FogComponent lit = thick;
	lit.albedo = glm::vec3{0.9f};
	stage.scene.Registry().replace<Scene::FogComponent>(behind, lit);
	stage.Frames(kSteadied);
	for (std::uint32_t x = 20; x < 620; x += 5)
		CHECK(HazeStage::LightAt(stage.Shot(), x, 180) == HazeStage::LightAt(bare, x, 180));

	// Red before blue, and the other way about, whichever was placed first.
	stage.pRenderer->SetLightShafts(LightShafts::Off);
	Scene::FogComponent blue = thick;
	blue.color = {0.0f, 0.0f, 900.0f};
	const entt::entity other = stage.Fog(blue, glm::scale(At({0.0, 0.0, 6.0}), glm::dvec3{1.0}));
	stage.scene.Registry().replace<Scene::FogComponent>(behind, thick);
	stage.scene.Registry().get<Scene::WorldTransformComponent>(behind).matrix = At({0.0, 0.0, 3.0});
	stage.Frames(Stage::kLoaded);
	const glm::vec3 blueFirst = HazeStage::LightAt(stage.Shot(), 320, 180);
	CHECK(blueFirst.b > 200.0f);
	CHECK(blueFirst.r < 20.0f);
	std::swap(
	    stage.scene.Registry().get<Scene::WorldTransformComponent>(behind).matrix,
	    stage.scene.Registry().get<Scene::WorldTransformComponent>(other).matrix);
	stage.Frames(Stage::kLoaded);
	const glm::vec3 redFirst = HazeStage::LightAt(stage.Shot(), 320, 180);
	CHECK(redFirst.r > 200.0f);
	CHECK(redFirst.b < 20.0f);
}


TEST_CASE("Fog: three that lie in each other do not jump where another of them comes to be the nearest")
{
	HazeStage stage;
	if (!stage.pRenderer)
		return;
	stage.Box({0.0, 0.0, 0.0}, {14.0, 3.0, 0.01}, stage.Glow("wall", 0));
	const auto glows = [&stage](const glm::vec3 &color, const glm::dvec3 &place, double radius)
	{
		return stage.Fog(
		    {.shape = Scene::FogShape::Ball, .color = color, .density = 2.0f, .noise = 0.0f},
		    glm::scale(At(place), glm::dvec3{radius}));
	};

	// The first two taken are the same either way about, so it is the second and the third that change.
	glows({0.0f, 0.0f, 900.0f}, {0.0, 0.0, 3.0}, 2.0);
	const entt::entity red = glows({900.0f, 0.0f, 0.0f}, {-0.3, 0.0, 3.0}, 1.0);
	glows({0.0f, 900.0f, 0.0f}, {0.3, 0.0, 3.0}, 1.0);
	glm::dmat4 &world = stage.scene.Registry().get<Scene::WorldTransformComponent>(red).matrix;
	world[3].z = 3.0 - 1.0e-4;
	stage.Frames(Stage::kLoaded);
	const TextureData farther = stage.Shot();
	world[3].z = 3.0 + 1.0e-4;
	stage.Frames(1);
	const TextureData nearer = stage.Shot();
	CHECK(glm::compMin(HazeStage::LightAt(nearer, 320, 180)) > 10.0f);
	float most = 0.0f;
	for (std::uint32_t x = 200; x < 440; x += 4)
		most = std::max(
		    most,
		    glm::compMax(
		        glm::abs(HazeStage::LightAt(nearer, x, 180) - HazeStage::LightAt(farther, x, 180))));
	CHECK(most <= 1.0f);
}


TEST_CASE("Haze: water adds and lets through what many small steps of it do")
{
	const glm::vec3 stops{0.4f, 0.11f, 0.13f};
	const glm::vec3 deep{0.1f, 0.3f, 0.2f};
	const glm::vec3 light{1000.0f, 800.0f, 600.0f};
	for (const float eye : {0.0f, 0.4f, 6.0f})
		for (const double degrees : {-90.0, -20.0, 0.0, 3.0, 60.0, 89.9, 90.0})
			for (const double distance : {0.3, 9.0, 300.0})
			{
				CAPTURE(eye);
				CAPTURE(degrees);
				CAPTURE(distance);
				const double rises = std::sin(glm::radians(degrees));
				const glm::vec3 way{std::cos(glm::radians(degrees)), rises, 0.0f};
				const GpuUnderwater water{
				    glm::vec4{stops, 1.0f}, {0.0f, 1.0f, 0.0f, eye}, glm::vec4{deep, 0.0f}};
				const WaterSample seen = WaterAlong(water, {}, way, float(distance), light);
				const double wet = rises > 0.0 ? std::min(distance, eye / rises) : distance;
				CHECK(seen.inWater == doctest::Approx(wet).epsilon(1e-4));

				// Each step of it sends on what comes down to it, twice what a matt surface of its
				// colour does.
				constexpr int kSteps = 100'000;
				glm::dvec3 added{0.0};
				for (int step = 0; step < kSteps; ++step)
				{
					const double at = wet * (step + 0.5) / kSteps;
					added += glm::exp(-glm::dvec3{stops} * (at + eye - rises * at)) * (wet / kSteps);
				}
				added *= 2.0 * glm::dvec3{stops * deep * light};
				const glm::dvec3 through = glm::exp(-glm::dvec3{stops} * (wet + eye - rises * wet));
				CHECK(glm::distance(glm::dvec3{seen.veil.through}, through) < 1e-4);
				CHECK(glm::distance(glm::dvec3{seen.veil.light}, added) < 0.05);

				// And from a place on the way.
				const float half = float(0.5 * wet);
				const WaterSample far =
				    WaterAlong(water, way * half, way, float(distance) - half, light);
				CHECK(far.inWater == doctest::Approx(wet - half).epsilon(1e-3).scale(1.0));
			}

	// What is over it has none of it, and looking straight down it is as bright as from over it.
	const GpuUnderwater water{glm::vec4{stops, 1.0f}, {0.0f, 1.0f, 0.0f, 1.0f}, glm::vec4{deep, 0.0f}};
	CHECK(WaterAlong(water, {0.0f, 1.5f, 0.0f}, {1.0f, 0.0f, 0.0f}, 50.0f, light).inWater == 0.0f);
	const WaterSample down = WaterAlong(water, {0.0f, 1.0f, 0.0f}, {0.0f, -1.0f, 0.0f}, 1.0e9f, light);
	CHECK(glm::distance(down.veil.light, deep * light) < 0.01f);
}


TEST_CASE("Haze: a camera in water sees all that is drawn through it")
{
	HazeStage stage;
	if (!stage.pRenderer)
		return;
	const glm::dvec3 eye{0.0, 0.0, Stage::kCameraDistance};
	stage.Box({0.0, 0.0, -12.0}, {14.0, 3.0, 0.01}, stage.Glow("wall", 300));
	const glm::dvec3 half{0.4, 0.4, 0.01};
	stage.Box({-3.0, 0.0, -2.0}, half, stage.Glow("board", 700));
	stage.Box(
	    {-1.0, 0.0, -2.0}, half,
	    stage.Material(
	        "pane", "mesh\nparameters:\n  - {name: baseColor, value: [0, 0, 0, 0.5]}\n"
	                "  - {name: alphaBlend, value: [1, 0, 0, 0]}\n"
	                "  - {name: emissive, value: [1, 1, 1, 400]}\n"));

	// Straight overhead, so that it lights none of them.
	constexpr float kLux = 3000.0f;
	stage.Sun({0.0, 1.0, 0.0}, kLux);
	const WaterLook look{.volume = {0.3f, 0.72f, 0.68f, 3.0f}, .deep = {0.1f, 0.3f, 0.2f, 0.0f}};
	const glm::dvec3 middle{0.0, -8.79, 0.0};
	const glm::dvec3 sides{60.0, 10.0, 60.0};
	const entt::entity lake = stage.Box(
	    middle, sides,
	    stage.Material(
	        "lake", "water\nparameters:\n  - {name: volume, value: [0.3, 0.72, 0.68, 3]}\n"
	                "  - {name: deep, value: [0.1, 0.3, 0.2, 0]}\n"));
	const Scene::HazeComponent mist{.color = {500.0f, 250.0f, 100.0f}, .density = 0.03f};
	stage.Haze(mist, glm::dmat4{1.0});
	stage.Frames(Stage::kLoaded);
	stage.Restart();
	const TextureData wet = stage.Shot();

	const GpuUnderwater water = PackUnderwater(
	    look, glm::scale(At(middle - eye), sides), glm::vec3{-1.0f}, glm::vec3{1.0f}, 0.0f);
	REQUIRE(water.stops.a == 1.0f);
	CHECK(water.depth.w == doctest::Approx(1.21));
	const GpuHaze haze = PackHaze(mist, glm::dmat4{1.0}, eye);
	const auto veiled = [&](std::uint32_t x, std::uint32_t y, double ahead)
	{
		const glm::dvec3 along = HazeStage::WayOf(x, y);
		const glm::vec3 way{glm::normalize(along)};
		const float distance = float(glm::length(along) * ahead);
		const WaterSample near =
		    WaterAlong(water, {}, way, distance, glm::vec3{kLux / std::numbers::pi_v<float>});
		const HazeSample far = HazeAlong(haze, way * near.inWater, way, distance - near.inWater);
		return HazeSample{
		    near.veil.light + near.veil.through * far.light, near.veil.through * far.through};
	};
	constexpr std::uint32_t kRow = 180;
	const auto column = [](double across) { return HazeStage::Column(across, 10.0); };
	const HazeSample wall = veiled(column(0.0), kRow, 19.99);
	CheckNear(
	    HazeStage::LightAt(wet, column(0.0), kRow), (wall.light + wall.through * 300.0f) / 1000.0f);
	const HazeSample board = veiled(column(-3.0), kRow, 9.99);
	CheckNear(
	    HazeStage::LightAt(wet, column(-3.0), kRow), (board.light + board.through * 700.0f) / 1000.0f);
	const HazeSample pane = veiled(column(-1.0), kRow, 9.99);
	const HazeSample behind = veiled(column(-1.0), kRow, 19.99);
	CheckNear(
	    HazeStage::LightAt(wet, column(-1.0), kRow),
	    (pane.through * 200.0f + (pane.light + behind.light + behind.through * 300.0f) * 0.5f) /
	        1000.0f);

	// And the water with no end, below them.
	CheckNear(HazeStage::LightAt(wet, 320, 350), veiled(320, 350, 1.0e8).light / 1000.0f);

	// Over the water there is the haze alone, as there is with no water.
	entt::registry &registry = stage.scene.Registry();
	registry.get<Scene::WorldTransformComponent>(lake).matrix[3].y = -40.0;
	stage.Frames(Stage::kLoaded);
	stage.Restart();
	const TextureData over = stage.Shot();
	const HazeSample dry = HazeAlong(haze, {}, {0.0f, 0.0f, -1.0f}, 19.99f);
	CheckNear(
	    HazeStage::LightAt(over, column(0.0), kRow), (dry.light + dry.through * 300.0f) / 1000.0f);
}


TEST_CASE(
    "Haze: in water it lies past the surface's edge and behind a glass, and nowhere the surface hides")
{
	HazeStage stage;
	if (!stage.pRenderer)
		return;
	const glm::dvec3 eye{0.0, 0.0, Stage::kCameraDistance};
	constexpr float kLux = 3000.0f;
	stage.Sun({0.0, 1.0, 0.0}, kLux);

	// A lake that ends five metres ahead of an eye half a metre under it, and a wall past that.
	const glm::dvec3 middle{0.0, -4.5, 13.0};
	const glm::dvec3 sides{10.0, 5.0, 10.0};
	stage.Box(
	    middle, sides,
	    stage.Material(
	        "lake", "water\nparameters:\n  - {name: volume, value: [0.3, 0.72, 0.68, 3]}\n"
	                "  - {name: waves, value: [3, 0, 25, 0]}\n"
	                "  - {name: deep, value: [0.1, 0.3, 0.2, 0]}\n"));
	stage.Box({0.0, 0.0, -2.0}, {14.0, 9.0, 0.01}, stage.Glow("wall", 300));
	stage.Frames(Stage::kLoaded);
	stage.Restart();
	const TextureData open = stage.Shot();
	const WaterLook look{.volume = {0.3f, 0.72f, 0.68f, 3.0f}, .deep = {0.1f, 0.3f, 0.2f, 0.0f}};
	const GpuUnderwater water = PackUnderwater(
	    look, glm::scale(At(middle - eye), sides), glm::vec3{-1.0f}, glm::vec3{1.0f}, 0.0f);
	const auto wall = [&](std::uint32_t row)
	{
		const glm::dvec3 along = HazeStage::WayOf(320, row);
		const WaterSample veil = WaterAlong(
		    water, {}, glm::normalize(along), float(glm::length(along) * 9.99),
		    glm::vec3{kLux / std::numbers::pi_v<float>});
		return (veil.veil.light + veil.veil.through * 300.0f) / 1000.0f;
	};

	// The surface is from a slope of a tenth up, and the level is before the wall from one of a
	// twentieth.
	constexpr std::uint32_t kUnderEdge = 140;
	constexpr std::uint32_t kInSurface = 60;
	REQUIRE(HazeStage::WayOf(320, kUnderEdge).y * 9.99 > 0.5);
	REQUIRE(HazeStage::WayOf(320, kUnderEdge).y * 5.0 < 0.5);
	CheckNear(HazeStage::LightAt(open, 320, kUnderEdge), wall(kUnderEdge));

	// A clear glass before the surface shows what is past it as it was.
	stage.Box(
	    {0.0, 0.2, 7.0}, {0.05, 0.3, 0.001},
	    stage.Material(
	        "glass", "mesh\nparameters:\n  - {name: baseColor, value: [1, 1, 1, 1]}\n"
	                 "  - {name: transmission, value: [1, 0, 0, 0]}\n"));
	stage.Frames(Stage::kLoaded);
	stage.Restart();
	const TextureData glazed = stage.Shot();
	const glm::vec3 shown = HazeStage::LightAt(glazed, 320, kInSurface);
	const glm::vec3 behind = 255.0f * glm::convertLinearToSRGB(wall(kInSurface));
	const glm::vec3 bare = 255.0f * glm::convertLinearToSRGB(glm::vec3{0.3f});
	CAPTURE(shown.r);
	CAPTURE(behind.r);
	CHECK(std::abs(shown.r - behind.r) < 0.3f * std::abs(bare.r - behind.r));
}


TEST_CASE(
    "Haze: from in still water the world is in a window overhead, and past its edge what is below is "
    "mirrored")
{
	PathSettings paths{.rayShadows = true, .rayOcclusion = false, .rayReflections = true};
	bool rays = true;
	bool fine = false;
	SUBCASE("everyday")
	{
	}
	SUBCASE("at its best")
	{
		fine = true;
	}
	SUBCASE("with no rays")
	{
		rays = false;
		paths = {.rayShadows = false, .rayOcclusion = false, .rayReflections = false};
	}
	HazeStage stage{paths};
	if (!stage.pRenderer)
		return;
	if (rays && !stage.pRenderer->Paths().rayReflections.enabled)
	{
		MESSAGE("Not run: " << stage.pRenderer->Paths().rayReflections.why);
		return;
	}
	stage.pRenderer->SetFineWater(fine);

	// Water that stops no light and sends none back, between a bright ceiling far over it and a dimmer
	// floor.
	constexpr float kCeiling = 300.0f;
	constexpr float kFloor = 150.0f;
	stage.Box(
	    {0.0, 0.0, Stage::kCameraDistance}, {200.0, 1.0, 200.0},
	    stage.Material(
	        "still", "water\nparameters:\n  - {name: waves, value: [3, 0, 25, 0]}\n"
	                 "  - {name: volume, value: [1, 1, 1, 100]}\n"
	                 "  - {name: deep, value: [0, 0, 0, 0]}\n"));
	stage.Box({0.0, 3.0, 0.0}, {4000.0, 0.1, 4000.0}, stage.Glow("ceiling", int(kCeiling)));
	stage.Box({0.0, -2.0, 0.0}, {4000.0, 0.1, 4000.0}, stage.Glow("floor", int(kFloor)));
	constexpr float kPitch = std::numbers::pi_v<float> / 4.0f;
	stage.scene.Registry().get<Scene::CameraComponent>(stage.camera).rotation.x = kPitch;
	stage.Frames(Stage::kLoaded);
	stage.Restart();
	const TextureData frame = stage.Shot();

	// By Snell's law, and Schlick's for how much is mirrored, about the way out. One ray is traced, the
	// way that shows the most, and the other shows the water's own colour and the sky, which are black.
	constexpr double kIor = 1.333;
	constexpr double kFacing = 0.02;
	int window = 0;
	int mirror = 0;
	for (const std::uint32_t column : {80u, 320u, 600u})
		for (std::uint32_t row = 4; row < frame.height; row += 8)
		{
			const glm::dvec3 way = glm::normalize(
			    glm::dmat3{glm::rotate(glm::dmat4{1.0}, double{kPitch}, glm::dvec3{1.0, 0.0, 0.0})} *
			    HazeStage::WayOf(column, row));
			const double squared = 1.0 - kIor * kIor * (1.0 - way.y * way.y);

			// But for the window's edge itself, where a pixel has both; and with no rays all of the
			// window whose way out goes by under the frame.
			const bool sees = squared > 0.0;
			if (std::abs(squared) < 0.04 || (!rays && sees && squared < 0.45))
				continue;
			const double mirrors =
			    sees ? kFacing + (1.0 - kFacing) * std::pow(1.0 - std::sqrt(squared), 5.0) : 1.0;
			const double light =
			    sees ? kCeiling * kIor * kIor * (1.0 - mirrors) : (rays ? double{kFloor} : 0.0);
			CAPTURE(column);
			CAPTURE(row);
			CheckNear(
			    HazeStage::LightAt(frame, column, row), glm::vec3{static_cast<float>(light / 1000.0)});
			++(sees ? window : mirror);
		}
	CHECK(window > (rays ? 25 : 6));
	CHECK(mirror > 30);
}
