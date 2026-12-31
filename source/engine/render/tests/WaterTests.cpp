#include <doctest/doctest.h>

#include <glm/glm.hpp>
#include <glm/gtc/color_space.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <set>
#include <vector>

#include <jettison/render/WaterWaves.h>
#include <jettison/scene/Components.h>

#include "Stage.h"

// The shaders' own source, as C++, in a namespace of its own: PlantsTests.cpp has wind.glsl too.
namespace Jettison::Render::Tests::WaterGlsl
{
using namespace glm;
#include "wind.glsl"

#include "water.glsl"
} // namespace Jettison::Render::Tests::WaterGlsl

namespace
{
namespace Render = Jettison::Render;
namespace Glsl = Jettison::Render::Tests::WaterGlsl;

constexpr float kLongest = 3.0f;
} // namespace


TEST_CASE("Water: each tile's waves join up at its edges, none is there twice and none is too fine")
{
	const std::vector<Render::WaterWave> waves = Render::WaterWaves();
	REQUIRE(waves.size() == std::size_t{Glsl::kWaterTiles} * Glsl::kWaterTileWaves);
	std::set<std::array<int, 3>> seen;
	for (std::size_t index = 0; index < waves.size(); ++index)
	{
		CAPTURE(index);
		const Render::WaterWave &wave = waves[index];
		CHECK(wave.across == glm::round(wave.across));
		CHECK(seen.insert({static_cast<int>(index / Glsl::kWaterTileWaves),
		                   static_cast<int>(wave.across.x), static_cast<int>(wave.across.y)})
		          .second);

		// Four texels to the shortest, and the longest no longer than asked but for the rounding.
		CHECK(glm::length(wave.across) < static_cast<float>(Glsl::kWaterTileTexels) / 4.0f + 1.0f);
		CHECK(wave.length < 1.1f);
	}
}


TEST_CASE("Water: its waves are as steep as asked, and about as much across the wind as at sea")
{
	const std::vector<Render::WaterWave> waves = Render::WaterWaves();
	glm::vec2 squares{0.0f};
	for (std::size_t index = 0; index < waves.size(); ++index)
	{
		const auto tile = static_cast<Glsl::uint>(index / Glsl::kWaterTileWaves);
		const glm::vec4 wave = Render::GpuWaterWave(waves[index], kLongest, 12.3);
		const glm::vec2 slope =
		    Glsl::WaterOutOfTile(Glsl::WaterTileWay(tile, 0.0f), glm::vec2{wave.x, wave.y} * wave.w);
		squares += 0.5f * slope * slope;
	}
	CHECK(squares.x + squares.y == doctest::Approx(1.0));
	const auto [shortest, longest] = std::ranges::minmax(waves, {}, &Render::WaterWave::length);
	CHECK(shortest.steep > 1.5f * longest.steep);

	// By the sea's glitter, as Cox and Munk measured it.
	CHECK(squares.y / squares.x > 0.54f);
	CHECK(squares.y / squares.x < 1.0f);
}


TEST_CASE("Water: a place and a slope are the same through a turned tile and back")
{
	const glm::vec2 along{3.0f, -1.5f};
	for (Glsl::uint tile = 0; tile < Glsl::kWaterTiles; ++tile)
	{
		const glm::vec2 way = Glsl::WaterTileWay(tile, 0.4f);
		CHECK(glm::distance(Glsl::WaterOutOfTile(way, Glsl::WaterIntoTile(way, along)), along) < 1e-5f);
	}
}


TEST_CASE("Water: each small square of pixels shares out the slopes that blur what it mirrors")
{
	constexpr float kRough = 0.004f;
	constexpr int kSquares = 24;
	for (const int side : {2, 4})
	{
		CAPTURE(side);
		glm::dvec2 middle{0.0};
		double square = 0.0;
		double unevenness = 0.0;
		for (int tile = 0; tile < kSquares * kSquares; ++tile)
		{
			glm::dvec2 mean{0.0};
			for (int place = 0; place < side * side; ++place)
			{
				const glm::dvec2 slope{Glsl::WaterScatter(
				    (tile % kSquares) * side + place % side, (tile / kSquares) * side + place / side,
				    side, 3, kRough)};
				mean += slope / static_cast<double>(side * side);
				square += glm::dot(slope, slope);
			}
			middle += mean;
			unevenness += glm::dot(mean, mean);
		}
		constexpr double kTiles = kSquares * kSquares;
		CHECK(glm::length(middle / kTiles) < 0.03 * std::sqrt(kRough));
		CHECK(square / (kTiles * side * side) == doctest::Approx(kRough).epsilon(0.02));

		// Taken at random the means of the squares would be as uneven as this.
		CHECK(unevenness / kTiles < 0.5 * kRough / (side * side));
	}
}


TEST_CASE("Water: its waves go on without a jump as the slow turn comes round, and the long go faster")
{
	const auto round = [](const Render::WaterWave &wave, double seconds)
	{ return Render::GpuWaterWave(wave, kLongest, seconds).z; };
	for (const Render::WaterWave &wave : Render::WaterWaves())
	{
		CAPTURE(wave.length);
		const float jump = round(wave, 0.0) - round(wave, double{Glsl::kTreeTurn});
		CHECK(std::abs(jump - std::round(jump)) < 1e-3f);
	}

	// A wave of three metres takes 1.39 seconds in deep water, and one of a quarter its length half
	// that.
	const Render::WaterWave longWave{{16.0f, 0.0f}, 0.5f, 1.0f};
	const Render::WaterWave shortWave{{64.0f, 0.0f}, 0.5f, 0.25f};
	CHECK(round(longWave, 0.1) == doctest::Approx(0.5 - 0.1 / 1.39).epsilon(0.02));
	CHECK(round(shortWave, 0.1) == doctest::Approx(0.5 - 0.2 / 1.39).epsilon(0.02));
}


TEST_CASE("Water: its sun is what a ray for each pixel says, all there is of it and none in a shadow")
{
	// Steep waves before a low sun, so many of them turn from it, over a black bed.
	namespace Scene = Jettison::Scene;
	Render::RendererOptions options = Render::StageOptions();
	options.ambientOcclusion = false;
	options.paths = {.rayShadows = true, .rayOcclusion = false, .rayReflections = true};
	Render::Stage stage{options, 1};
	if (!stage.pRenderer)
		return;
	if (!stage.pRenderer->Paths().rayShadows.enabled)
	{
		MESSAGE("Not run: " << stage.pRenderer->Paths().rayShadows.why);
		return;
	}
	stage.pRenderer->SetFadeInSeconds(0.0f);
	stage.pRenderer->SetDebugView(Render::DebugView::Linear);
	stage.Put(
	    "base/materials/steep.material.yaml",
	    "version: 1\nprogram: water\nparameters:\n  - {name: waves, value: [4, 0.3, 25, 0]}\n"
	    "  - {name: deep, value: [0, 0, 0, 0]}\n");
	stage.Put(
	    "base/materials/black.material.yaml",
	    "version: 1\nprogram: mesh\nparameters:\n  - {name: baseColor, value: [0, 0, 0, 1]}\n");
	entt::registry &registry = stage.scene.Registry();
	registry.destroy(stage.box);
	const auto place = [&registry](const glm::dvec3 &at, const glm::dvec3 &half, const char *material)
	{
		const entt::entity entity = registry.create();
		auto &mesh = registry.emplace<Scene::MeshComponent>(entity);
		mesh.shape = Scene::Shape::Box;
		mesh.material = material;
		registry.emplace<Scene::WorldTransformComponent>(entity).matrix =
		    glm::scale(glm::translate(glm::dmat4{1.0}, at), half);
		return entity;
	};
	place({0.0, -2.0, -2.0}, {20.0, 0.01, 20.0}, "materials/steep.material.yaml");
	place({0.0, -4.0, -2.0}, {20.0, 0.1, 20.0}, "materials/black.material.yaml");
	const entt::entity sun = registry.create();
	registry.emplace<Scene::SunComponent>(sun, Scene::SunComponent{.lux = 20.0f});
	registry.emplace<Scene::WorldTransformComponent>(sun).matrix =
	    glm::translate(glm::dmat4{1.0}, glm::dvec3{0.0, 1.4e10, -1.0e11});

	// The light of the water's half of the frame, over the same few moments, by either level.
	const auto light = [&stage](bool fine)
	{
		stage.pRenderer->SetFineWater(fine);
		stage.seconds = 10.0;
		stage.Restart();
		stage.Frames(8);
		double sum = 0.0;
		for (int shot = 0; shot < 6; ++shot)
		{
			const Render::TextureData frame = stage.Shot();
			for (std::uint32_t y = frame.height / 2 + 10; y < frame.height; ++y)
				for (std::uint32_t x = 0; x < frame.width; ++x)
					sum += double{
					    glm::convertSRGBToLinear(
					        glm::vec3{static_cast<float>(Render::Channel(frame, x, y, 1)) / 255.0f})
					        .x};
		}
		return sum / 6.0;
	};
	const double open = light(true);
	CHECK(open > 100.0);
	CHECK(light(false) == doctest::Approx(open).epsilon(0.02));

	// Half of it shadowed, by a wall whose edge is in the middle, and then all.
	const entt::entity wall =
	    place({-40.0, 0.0, -30.0}, {40.0, 30.0, 0.5}, "materials/black.material.yaml");
	const double half = light(true);
	CHECK(half < 0.8 * open);
	CHECK(light(false) == doctest::Approx(half).epsilon(0.02));
	registry.get<Scene::WorldTransformComponent>(wall).matrix[3].x = 0.0;
	CHECK(light(true) < 0.001 * open);
	CHECK(light(false) < 0.001 * open);
}
