#include <doctest/doctest.h>

#include <glm/glm.hpp>
#include <glm/gtc/color_space.hpp>
#include <glm/gtc/matrix_transform.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <numbers>
#include <set>
#include <string>
#include <string_view>
#include <tuple>
#include <vector>

#include <jettison/render/Temporal.h>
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

// Half a metre high, its longest wave 25 m long, going 65 degrees from x towards z.
constexpr glm::vec4 kSwell{0.5f, 25.0f, 65.0f, 0.0f};


// A box of a material there, its half extents given.
entt::entity Place(
    entt::registry &registry, const glm::dvec3 &at, const glm::dvec3 &half, const char *material)
{
	const entt::entity entity = registry.create();
	auto &mesh = registry.emplace<Jettison::Scene::MeshComponent>(entity);
	mesh.shape = Jettison::Scene::Shape::Box;
	mesh.material = material;
	registry.emplace<Jettison::Scene::WorldTransformComponent>(entity).matrix =
	    glm::scale(glm::translate(glm::dmat4{1.0}, at), half);
	return entity;
}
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
	Place(registry, {0.0, -2.0, -2.0}, {20.0, 0.01, 20.0}, "materials/steep.material.yaml");
	Place(registry, {0.0, -4.0, -2.0}, {20.0, 0.1, 20.0}, "materials/black.material.yaml");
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
	    Place(registry, {-40.0, 0.0, -30.0}, {40.0, 30.0, 0.5}, "materials/black.material.yaml");
	const double half = light(true);
	CHECK(half < 0.8 * open);
	CHECK(light(false) == doctest::Approx(half).epsilon(0.02));
	registry.get<Scene::WorldTransformComponent>(wall).matrix[3].x = 0.0;
	CHECK(light(true) < 0.001 * open);
	CHECK(light(false) < 0.001 * open);
}


TEST_CASE("Water: a swell is as high as asked, and rises no higher than is said")
{
	float squares = 0.0f;
	float most = 0.0f;
	for (Glsl::uint four = 0; four < Glsl::kSwellFours; ++four)
	{
		const glm::mat4 waves = Glsl::SwellFour(four);
		squares += 0.5f * glm::dot(waves[3], waves[3]);
		most += glm::dot(waves[3], glm::vec4{1.0f});
		for (glm::length_t wave = 0; wave < 4; ++wave)
			CHECK(
			    glm::length(glm::vec2{waves[0][wave], waves[1][wave]}) ==
			    doctest::Approx(1.0).epsilon(1e-3));
	}
	CHECK(4.0f * std::sqrt(squares) == doctest::Approx(1.0).epsilon(0.01));
	CHECK(most <= Glsl::kSwellMost);
	CHECK(Render::SwellRises(kSwell.x) == kSwell.x * Glsl::kSwellMost);
}


TEST_CASE("Water: a swell's slope is its height's, and goes on without a jump as its turn comes round")
{
	constexpr float kStep = 0.05f;
	const glm::vec2 place{12.0f, -7.0f};
	const auto height = [](const glm::vec2 &at) { return Glsl::SwellAt(at, 0.0f, kSwell, 0.3f).x; };
	const glm::vec3 swell = Glsl::SwellAt(place, 0.0f, kSwell, 0.3f);
	const glm::vec2 x{kStep, 0.0f};
	const glm::vec2 z{0.0f, kStep};
	CHECK(
	    (height(place + x) - height(place - x)) / (2.0f * kStep) ==
	    doctest::Approx(swell.y).epsilon(0.01));
	CHECK(
	    (height(place + z) - height(place - z)) / (2.0f * kStep) ==
	    doctest::Approx(swell.z).epsilon(0.01));

	const glm::vec3 first = Glsl::SwellAt(place, 0.0f, kSwell, 0.0f);
	const glm::vec3 last = Glsl::SwellAt(place, 0.0f, kSwell, 1.0f);
	CHECK(glm::distance(first, last) < 1e-3f);
	CHECK(glm::distance(first, swell) > 0.01f);
}


TEST_CASE("Water: a swell's pixels light by just what its vertices, far apart, leave out")
{
	const glm::vec2 place{12.0f, -7.0f};
	const float longest = Glsl::SwellLongest(kSwell);
	const glm::vec3 whole = Glsl::SwellAt(place, 0.0f, kSwell, 0.3f);
	for (const float cell : {0.5f, 2.0f, 8.0f, 32.0f})
	{
		CAPTURE(cell);
		const glm::vec2 along = Glsl::WaterIntoTile(Glsl::SwellWay(kSwell), place) / longest;
		glm::vec3 left{0.0f};
		for (Glsl::uint four = 0; four < Glsl::kSwellFours; ++four)
			left += Glsl::SwellLeft(
			    four, Glsl::SwellRound(four, kSwell, 0.3f), along, glm::vec2{0.0f}, glm::vec2{0.0f},
			    cell / longest);
		const glm::vec2 falls = Glsl::WaterOutOfTile(Glsl::SwellWay(kSwell), {left.x, left.y});
		const glm::vec3 drawn = Glsl::SwellAt(place, cell, kSwell, 0.3f);
		const glm::vec2 slope = glm::vec2{drawn.y, drawn.z} - kSwell.x / longest * falls;
		CHECK(glm::distance(slope, {whole.y, whole.z}) < 1e-4f);

		// Nothing is lost where the pixel is as fine as this.
		CHECK(std::abs(left.z) < 1e-4f);
	}
	CHECK(Glsl::SwellAt(place, 1000.0f, kSwell, 0.3f) == glm::vec3{0.0f});
}


TEST_CASE("Water: a camera is in it from just under its surface, the swell's too, to its bottom")
{
	const Render::WaterLook flat{
	    .volume = {0.3f, 0.72f, 0.68f, 3.0f}, .deep = {0.1f, 0.3f, 0.2f, 0.0f}};
	const auto inIt = [](const Render::WaterLook &look, const glm::vec3 &eye, float thick, float moment)
	{
		// Turned about, with its top at a height of 2 and its corner off the origin.
		const glm::mat4 world = glm::rotate(
		    glm::translate(glm::mat4{1.0f}, glm::vec3{5.0f, 2.0f - thick, 0.0f} - eye), 0.4f,
		    {0.0f, 1.0f, 0.0f});
		return Render::PackUnderwater(
		    look, glm::scale(world, {40.0f, thick, 30.0f}), glm::vec3{-1.0f}, glm::vec3{1.0f}, moment);
	};
	const Jettison::Render::GpuUnderwater water = inIt(flat, {5.0f, 0.5f, 0.0f}, 1.0f, 0.0f);
	CHECK(water.stops.a == 1.0f);
	CHECK(water.depth.w == doctest::Approx(1.5));
	CHECK(glm::distance(glm::vec3{water.depth}, {0.0f, 1.0f, 0.0f}) < 1e-6f);
	CHECK(std::exp(-3.0f * water.stops.r) == doctest::Approx(0.3));
	CHECK(inIt(flat, {5.0f, 2.001f, 0.0f}, 1.0f, 0.0f).stops.a == 0.0f);
	CHECK(inIt(flat, {5.0f, 1.999f, 0.0f}, 1.0f, 0.0f).stops.a == 1.0f);
	CHECK(inIt(flat, {57.0f, 0.5f, 0.0f}, 1.0f, 0.0f).stops.a == 0.0f);

	// Its surface lies under so much over the camera, and goes so far to each side of it, here ten
	// metres from its middle towards one.
	CHECK(water.deep.a == doctest::Approx(1.5));
	const glm::vec3 across{std::cos(0.4f), 0.0f, -std::sin(0.4f)};
	const glm::vec3 along{std::sin(0.4f), 0.0f, std::cos(0.4f)};
	const Jettison::Render::GpuUnderwater aside =
	    inIt(flat, glm::vec3{5.0f, 0.5f, 0.0f} + 10.0f * across, 1.0f, 0.0f);
	const auto over = [](const glm::vec4 &side, const glm::vec3 &at)
	{ return double{glm::dot(glm::vec3{side}, at) + side.w}; };
	CHECK(over(aside.across, 30.0f * across + 7.0f * along) == doctest::Approx(1.0));
	CHECK(over(aside.across, -50.0f * across) == doctest::Approx(-1.0));
	CHECK(over(aside.along, 30.0f * along + 7.0f * across) == doctest::Approx(1.0));

	// Down to its bottom and no further: under a lake is a tunnel, say.
	CHECK(inIt(flat, {5.0f, 0.1f, 0.0f}, 1.0f, 0.0f).stops.a == 1.0f);
	CHECK(inIt(flat, {5.0f, -0.1f, 0.0f}, 1.0f, 0.0f).stops.a == 0.0f);

	// Under a crest it is in the water though over its level, and in a trough out of it though under.
	Render::WaterLook swelling = flat;
	swelling.swell = kSwell;
	CHECK(
	    inIt(swelling, {5.0f, 0.5f, 0.0f}, 1.0f, 0.0f).deep.a ==
	    doctest::Approx(1.5f + Render::SwellRises(kSwell.x)));
	int crests = 0;
	int troughs = 0;
	for (const float moment : {0.0f, 0.13f, 0.31f, 0.47f, 0.62f, 0.8f, 0.93f})
	{
		CAPTURE(moment);
		const float height = Glsl::SwellAt({0.0f, 0.0f}, 0.0f, kSwell, moment).x;
		(height > 0.0f ? crests : troughs) += 1;
		CHECK(inIt(swelling, {5.0f, 2.0f + height - 0.002f, 0.0f}, 1.0f, moment).stops.a == 1.0f);
		CHECK(inIt(swelling, {5.0f, 2.0f + height + 0.002f, 0.0f}, 1.0f, moment).stops.a == 0.0f);
		CHECK(inIt(swelling, {5.0f, 0.5f, 0.0f}, 1.0f, moment).depth.w == doctest::Approx(1.5));
	}
	CHECK(crests > 0);
	CHECK(troughs > 0);
}


TEST_CASE("Water: a swell's rings join with no gap, and are drawn from the furthest in")
{
	const Render::SwellSheet sheet = Render::SwellRings();
	constexpr float kHalf = 0.5f * static_cast<float>(Glsl::kSwellSide);
	const float longest = Glsl::SwellLongest(kSwell);
	for (const glm::vec2 eye :
	     {glm::vec2{0.0f}, glm::vec2{1.7f, -0.3f}, glm::vec2{-803.1f, 77.9f},
	      glm::vec2{31.99f, 5000.5f}})
	{
		CAPTURE(eye.x);
		CAPTURE(eye.y);

		// Every corner of a ring's outer edge is one of the next's inner edge, to the bit.
		std::vector<std::set<std::tuple<float, float, float>>> inner(Glsl::kSwellRings);
		std::vector<std::set<std::tuple<float, float, float>>> outer(Glsl::kSwellRings);
		for (const glm::vec3 &corner : sheet.corners)
		{
			const auto ring = static_cast<Glsl::uint>(corner.y);
			const float off = std::max(std::abs(corner.x), std::abs(corner.z));
			const glm::vec3 at = Glsl::SwellPlace({corner.x, corner.z}, ring, eye, longest);
			if (off == kHalf)
				outer[ring].emplace(at.x, at.y, at.z);
			else if (off == 0.5f * kHalf)
				inner[ring].emplace(at.x, at.y, at.z);
		}
		for (std::size_t ring = 0; ring + 1 < Glsl::kSwellRings; ++ring)
			CHECK((outer[ring] == inner[ring + 1]));

		// And none of their triangles is turned over.
		std::size_t over = 0;
		for (std::size_t first = 0; first < sheet.indices.size(); first += 3)
		{
			std::array<glm::dvec2, 3> at{};
			for (std::size_t index = 0; index < at.size(); ++index)
			{
				const glm::vec3 corner = sheet.corners.at(sheet.indices[first + index]);
				at.at(index) = glm::vec2{Glsl::SwellPlace(
				    {corner.x, corner.z}, static_cast<Glsl::uint>(corner.y), eye, longest)};
			}
			const glm::dvec2 along = at[1] - at[0];
			const glm::dvec2 across = at[2] - at[0];
			over += along.x * across.y - along.y * across.x > 0.01 ? 1 : 0;
		}
		CHECK(over == 0);
	}

	// No triangle is further out than the one before it, by ring and by square.
	std::tuple<float, float> last{Glsl::kSwellRings, 0.0f};
	bool inwards = true;
	for (std::size_t first = 0; first < sheet.indices.size(); first += 3)
	{
		std::tuple<float, float> square{0.0f, 0.0f};
		for (std::size_t at = first; at < first + 3; ++at)
		{
			const glm::vec3 corner = sheet.corners.at(sheet.indices[at]);
			square = std::max(square, {corner.y, std::max(std::abs(corner.x), std::abs(corner.z))});
		}
		inwards = inwards && square <= last;
		last = square;
	}
	CHECK(inwards);
	CHECK(last == std::tuple{0.0f, 1.0f});
}


TEST_CASE("Water: a swell is drawn where it stands, before what it hides, and moves as it does")
{
	Render::Stage stage{Render::StageOptions(), Render::Stage::kLoaded};
	if (!stage.pRenderer)
		return;
	stage.pRenderer->SetFadeInSeconds(0.0f);
	stage.pRenderer->SetDebugView(Render::DebugView::Motion);
	stage.Put(
	    "base/materials/swell.material.yaml",
	    "version: 1\nprogram: water\nparameters:\n  - {name: swell, value: [1.5, 25, 65, 0]}\n");
	entt::registry &registry = stage.scene.Registry();
	registry.destroy(stage.box);
	constexpr double kTop = -1.2;
	constexpr double kHalfDeep = 0.01;
	Place(
	    registry, {0.0, kTop - kHalfDeep, 0.0}, {500.0, kHalfDeep, 500.0},
	    "materials/swell.material.yaml");
	const glm::vec3 eye{0.0f, 0.0f, static_cast<float>(Render::Stage::kCameraDistance)};
	const auto stands = [](const glm::vec2 &place, double seconds)
	{
		const auto moment = static_cast<float>(std::fmod(seconds / double{Glsl::kSwellTurn}, 1.0));
		return static_cast<float>(kTop) +
		       Glsl::SwellAt(place, 0.0f, {1.5f, 25.0f, 65.0f, 0.0f}, moment).x;
	};
	constexpr double kStep = 1.0 / 60.0;
	stage.Frames(Render::Stage::kLoaded);
	const Render::TextureData frame = stage.Shot(kStep);
	REQUIRE(stands({eye.x, eye.z}, stage.seconds) < -0.3f);

	// How far down the frame the first of the water a pixel's ray comes to went, by the waves' own sum.
	constexpr auto kFocal = static_cast<float>(Render::Stage::kFocal);
	const auto went = [&](const glm::vec2 &pixel)
	{
		const glm::vec3 way{
		    (pixel.x - 0.5f * static_cast<float>(frame.width)) / kFocal,
		    (0.5f * static_cast<float>(frame.height) - pixel.y) / kFocal, -1.0f};
		constexpr float kFurthest = 200.0f;
		for (float along = 0.3f; along < kFurthest; along += std::max(0.05f, 0.01f * along))
		{
			const glm::vec3 at = eye + way * along;
			const float now = stands({at.x, at.z}, stage.seconds);
			if (at.y < now)
				return (stands({at.x, at.z}, stage.seconds - kStep) - now) * kFocal / along;
		}
		return 0.0f;
	};

	// The view shows an eighth of a channel to the pixel. At a crest's edge a pixel may be of either
	// side.
	int right = 0;
	int seen = 0;
	float most = 0.0f;
	for (std::uint32_t y = frame.height / 3; y < frame.height; y += 17)
		for (std::uint32_t x = 20; x < frame.width; x += 40)
		{
			const float expected = went({static_cast<float>(x) + 0.5f, static_cast<float>(y) + 0.5f});
			if (std::abs(expected) > 3.5f)
				continue;
			const float encoded = static_cast<float>(Render::Channel(frame, x, y, 1)) / 255.0f;
			const float shown = (glm::convertSRGBToLinear(glm::vec3{encoded}).x - 0.5f) * 8.0f;
			++seen;
			right += std::abs(shown - expected) < 0.25f ? 1 : 0;
			most = std::max(most, std::abs(expected));
		}
	CAPTURE(right);
	CHECK(seen > 150);
	CHECK(most > 1.0f);
	CHECK(right > 0.95 * seen);
}


TEST_CASE(
    "Water: the frames after a cut are what they are where nothing was before, with a swell or none")
{
	namespace Scene = Jettison::Scene;
	Render::RendererOptions options = Render::StageOptions();
	options.paths = {.rayShadows = true, .rayOcclusion = false, .rayReflections = true};
	Render::Stage stage{options, 1};
	if (!stage.pRenderer)
		return;
	stage.pRenderer->SetFadeInSeconds(0.0f);
	const char *swell = "";
	SUBCASE("flat")
	{
	}
	SUBCASE("with a swell")
	{
		swell = "  - {name: swell, value: [0.5, 25, 65, 0]}\n";
	}
	stage.Put(
	    "base/materials/lake.material.yaml",
	    std::string{
	        "version: 1\nprogram: water\nparameters:\n  - {name: waves, value: [3, 0.1, 25, 0]}\n"} +
	        swell);
	stage.Put(
	    "base/materials/bed.material.yaml",
	    "version: 1\nprogram: mesh\nparameters:\n  - {name: baseColor, value: [0.8, 0.5, 0.2, 1]}\n");
	entt::registry &registry = stage.scene.Registry();
	registry.destroy(stage.box);
	constexpr double kFar = 2.0 * Render::kCutDistance;

	// Down to a metre under the water.
	constexpr double kUnder = 3.0;
	Place(registry, {0.0, -3.0, 0.0}, {2.0 * kFar, 1.01, 2.0 * kFar}, "materials/lake.material.yaml");
	Place(registry, {0.0, -4.0, 0.0}, {2.0 * kFar, 0.1, 2.0 * kFar}, "materials/bed.material.yaml");

	// Posts to be seen in it, and through it, from each place.
	for (const glm::dvec3 &post :
	     {glm::dvec3{-1.0, -1.0, 0.0}, glm::dvec3{3.0, -1.0, -4.0}, glm::dvec3{kFar + 1.0, -1.0, 0.0},
	      glm::dvec3{8.0, -1.0, 9.0}})
		Place(registry, post, {0.2, 3.0, 0.2}, "materials/bed.material.yaml");
	const entt::entity sun = registry.create();
	registry.emplace<Scene::SunComponent>(sun, Scene::SunComponent{.lux = 20.0f});
	registry.emplace<Scene::WorldTransformComponent>(sun).matrix =
	    glm::translate(glm::dmat4{1.0}, glm::dvec3{0.0, 4.0e10, -1.0e11});
	auto &camera = registry.get<Scene::CameraComponent>(stage.camera);
	const Scene::CameraComponent before = camera;
	constexpr double kStep = 1.0 / 60.0;
	for (const char *cut : {"near", "far", "a turn in place", "into the water", "out of it"})
	{
		CAPTURE(cut);
		camera = before;
		const bool rises = cut == std::string_view{"out of it"};
		if (rises)
			camera.position.y -= kUnder;
		stage.Frames(16);
		const double last = stage.seconds;
		if (cut == std::string_view{"near"})
			camera.position.x += 3.0;
		else if (cut == std::string_view{"far"})
			camera.position.x += kFar;
		else if (rises)
			camera.position.y += kUnder;
		else if (cut == std::string_view{"into the water"})
			camera.position.y -= kUnder;
		else
			camera.rotation.y -= std::numbers::pi_v<float> / 2.0f;
		constexpr std::size_t kFrames = 4;
		std::vector<Render::TextureData> after;
		for (std::size_t frame = 0; frame < kFrames; ++frame)
			after.push_back(stage.Shot(kStep));
		stage.seconds = last;
		stage.Restart();
		for (std::size_t frame = 0; frame < kFrames; ++frame)
		{
			CAPTURE(frame);
			CHECK(Render::Difference(after[frame], stage.Shot(kStep)) == 0);
		}

		// Which a frame with more behind it is not.
		stage.seconds = last + kStep - 16.0 * kStep;
		stage.Restart();
		stage.Frames(15);
		CHECK(Render::Difference(after[0], stage.Shot(kStep)) > 0);
	}
}


TEST_CASE("Water: what a wave shows leaves no line where its edge was")
{
	// From in it, where it shows rods under a bright ceiling, which the waves bend into lines thinner
	// than a pixel.
	Render::Stage stage{Render::StageOptions(), 1};
	if (!stage.pRenderer)
		return;
	stage.pRenderer->SetFadeInSeconds(0.0f);
	stage.Put(
	    "base/materials/waves.material.yaml",
	    "version: 1\nprogram: water\nparameters:\n  - {name: waves, value: [3, 0.15, 25, 0]}\n"
	    "  - {name: volume, value: [1, 1, 1, 100]}\n  - {name: deep, value: [0, 0, 0, 0]}\n");
	stage.Put(
	    "base/materials/ceiling.material.yaml",
	    "version: 1\nprogram: unlit\nparameters:\n  - {name: color, value: [1, 1, 1, 300]}\n");
	entt::registry &registry = stage.scene.Registry();
	registry.destroy(stage.box);
	Place(registry, {0.0, 0.5, 0.0}, {200.0, 1.0, 200.0}, "materials/waves.material.yaml");
	Place(registry, {0.0, 4.0, 0.0}, {4000.0, 0.1, 4000.0}, "materials/ceiling.material.yaml");
	stage.Put(
	    "base/materials/rod.material.yaml",
	    "version: 1\nprogram: unlit\nparameters:\n  - {name: color, value: [0, 0, 0, 1]}\n");
	for (double across = -6.0; across <= 6.0; across += 1.0)
		Place(registry, {across, 3.0, 0.0}, {0.02, 0.02, 40.0}, "materials/rod.material.yaml");
	registry.get<Jettison::Scene::CameraComponent>(stage.camera).rotation.x =
	    std::numbers::pi_v<float> / 4.0f;
	stage.Frames(Render::Stage::kLoaded);

	// The same moment with a whole turn of the jitter behind it, and with nothing.
	constexpr double kStep = 1.0 / 60.0;
	constexpr int kTurn = 8;
	constexpr double kMoment = 5.0;
	stage.seconds = kMoment - kTurn * kStep;
	stage.Restart();
	stage.Frames(kTurn - 1, kStep);
	const Render::TextureData after = stage.Shot(kStep);
	stage.seconds = kMoment;
	stage.Restart();
	const Render::TextureData alone = stage.Shot(0.0);

	// Where nothing is to be seen about a pixel in the second, there is nothing in the first.
	constexpr int kReach = 2;
	constexpr int kAlike = 12;
	constexpr int kSeen = 25;
	int lines = 0;
	int edges = 0;
	for (int y = kReach; y < static_cast<int>(alone.height) - kReach; ++y)
		for (int x = kReach; x < static_cast<int>(alone.width) - kReach; ++x)
		{
			const auto shown = [&](const Render::TextureData &frame, int across, int down)
			{
				return Render::Channel(
				    frame, static_cast<std::uint32_t>(across), static_cast<std::uint32_t>(down), 1);
			};
			int least = 255;
			int most = 0;
			for (int down = y - kReach; down <= y + kReach; ++down)
				for (int across = x - kReach; across <= x + kReach; ++across)
				{
					least = std::min(least, shown(alone, across, down));
					most = std::max(most, shown(alone, across, down));
				}
			edges += most - least > 100 ? 1 : 0;
			const int now = shown(after, x, y);
			lines += most - least < kAlike && (now < least - kSeen || now > most + kSeen) ? 1 : 0;
		}
	CAPTURE(edges);
	CAPTURE(lines);
	CHECK(edges > 2000);
	CHECK(lines < 5);
}


TEST_CASE("Water: its surface is whole from under a crest, for an eye over the water's own level")
{
	namespace Scene = Jettison::Scene;
	Render::Stage stage{Render::StageOptions(), 1};
	if (!stage.pRenderer)
		return;
	stage.pRenderer->SetFadeInSeconds(0.0f);
	stage.pRenderer->SetDebugView(Render::DebugView::Linear);

	// Murky water, which mirrors nothing but its own light.
	stage.Put(
	    "base/materials/murky.material.yaml",
	    "version: 1\nprogram: water\nparameters:\n  - {name: waves, value: [3, 0, 25, 0]}\n"
	    "  - {name: volume, value: [0.05, 0.05, 0.05, 1]}\n  - {name: deep, value: [0.5, 0.5, 0.5, "
	    "0]}\n"
	    "  - {name: swell, value: [1.5, 25, 65, 0]}\n");
	entt::registry &registry = stage.scene.Registry();
	registry.destroy(stage.box);
	const entt::entity sun = registry.create();
	registry.emplace<Scene::SunComponent>(sun).lux = 3000.0f;
	registry.emplace<Scene::WorldTransformComponent>(sun).matrix =
	    glm::translate(glm::dmat4{1.0}, glm::dvec3{0.0, 1.5e11, 0.0});

	// As a crest comes over the eye, which is a tenth of a metre over the water at rest.
	constexpr double kOver = 0.1;
	constexpr double kHalfDeep = 5.0;
	const entt::entity lake = Place(
	    registry, {0.0, -kOver - kHalfDeep, 0.0}, {200.0, kHalfDeep, 200.0},
	    "materials/murky.material.yaml");

	// A hair off level, or a software device's sums come out at the level to the bit.
	auto &world = registry.get<Scene::WorldTransformComponent>(lake).matrix;
	world = glm::rotate(glm::dmat4{1.0}, 1.0e-4, {1.0, 0.0, 1.0}) * world;
	const glm::vec2 eye{0.0f, static_cast<float>(Render::Stage::kCameraDistance)};
	const auto stands = [&](double seconds)
	{
		const auto moment = static_cast<float>(std::fmod(seconds / double{Glsl::kSwellTurn}, 1.0));
		return Glsl::SwellAt(eye, 0.0f, {1.5f, 25.0f, 65.0f, 0.0f}, moment).x;
	};
	while (stands(stage.seconds) < 0.5f)
		stage.seconds += 0.1;
	stage.Frames(Render::Stage::kLoaded, 0.0);
	stage.Restart();
	const Render::TextureData frame = stage.Shot(0.0);

	// No pixel of the surface is dark beside one that is not.
	int specks = 0;
	int lit = 0;
	for (std::uint32_t y = 1; y < frame.height / 2 - 20; ++y)
		for (std::uint32_t x = 1; x + 1 < frame.width; ++x)
		{
			const int beside =
			    std::min(Render::Channel(frame, x - 1, y, 1), Render::Channel(frame, x + 1, y, 1));
			const int most =
			    std::max(Render::Channel(frame, x - 1, y, 1), Render::Channel(frame, x + 1, y, 1));
			const int here = Render::Channel(frame, x, y, 1);
			lit += here > 50 ? 1 : 0;
			specks += here < beside - 20 || here > most + 20 ? 1 : 0;
		}
	CAPTURE(lit);
	CHECK(lit > 50000);
	CHECK(specks == 0);
}
