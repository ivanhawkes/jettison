#include <doctest/doctest.h>

#include <glm/glm.hpp>

#include <cmath>

// The shaders' own source, as C++, in a namespace of its own: PlantsTests.cpp has wind.glsl too.
namespace Jettison::Render::Tests::WaterGlsl
{
using namespace glm;
#include "wind.glsl"

#include "water.glsl"
} // namespace Jettison::Render::Tests::WaterGlsl

namespace
{
namespace Glsl = Jettison::Render::Tests::WaterGlsl;

constexpr float kLongest = 3.0f;
constexpr float kSteepness = 0.1f;
constexpr float kWay = 0.4f;


// The surface at a place, seen by pixels so many metres across.
Glsl::WaterSurface At(const glm::vec2 &place, float pixel, float turn)
{
	return Glsl::WaterAt(place, {pixel, 0.0f}, {0.0f, pixel}, kLongest, kSteepness, kWay, turn);
}


// Over a square of water: the mean square slope that is drawn and what is left out of it as too fine,
// then that by which it mirrors the scene and what blurs that.
glm::vec4 MeanSquares(float pixel)
{
	constexpr int kSide = 120;
	constexpr float kStep = 0.37f;
	glm::dvec4 sum{0.0};
	for (int z = 0; z < kSide; ++z)
		for (int x = 0; x < kSide; ++x)
		{
			const Glsl::WaterSurface surface =
			    At({static_cast<float>(x) * kStep, static_cast<float>(z) * kStep}, pixel, 0.3f);
			sum += glm::dvec4{
			    glm::dot(surface.slope, surface.slope), surface.fine,
			    glm::dot(surface.broad, surface.broad), surface.rough};
		}
	return glm::vec4{sum / static_cast<double>(kSide * kSide)};
}
} // namespace


TEST_CASE("Water: its waves are as steep as asked, and what a pixel cannot show of them is not lost")
{
	const float whole = kSteepness * kSteepness;

	// Close by all is drawn, far off none is, and between the two and everywhere it adds up.
	for (const float pixel : {0.0001f, 0.02f, 0.1f, 0.5f, 20.0f})
	{
		CAPTURE(pixel);
		const glm::vec2 squares = MeanSquares(pixel);
		CHECK(squares.x + squares.y == doctest::Approx(whole).epsilon(0.1));
	}
	CHECK(MeanSquares(0.0001f).y < 0.01f * whole);
	CHECK(MeanSquares(20.0f).x < 0.01f * whole);
}


TEST_CASE(
    "Water: the waves it mirrors the scene by and those that blur what it mirrors are all of them")
{
	const float whole = kSteepness * kSteepness;
	for (const float pixel : {0.0001f, 0.02f, 0.1f, 0.5f, 20.0f})
	{
		CAPTURE(pixel);
		const glm::vec4 squares = MeanSquares(pixel);
		CHECK(squares.z + squares.w == doctest::Approx(whole).epsilon(0.1));

		// A wave is no longer mirrored by before it is no longer drawn.
		CHECK(squares.w >= squares.y);
	}
	CHECK(MeanSquares(0.0001f).w < 0.01f * whole);
	CHECK(MeanSquares(20.0f).z < 0.01f * whole);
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
		CHECK(square / (kTiles * side * side) == doctest::Approx(kRough).epsilon(0.05));

		// Taken at random the means of the squares would be as uneven as this.
		CHECK(unevenness / kTiles < 0.5 * kRough / (side * side));
	}
}


TEST_CASE("Water: its waves go on without a jump as the slow turn comes round, and do move")
{
	const glm::vec2 place{41.7f, -230.2f};
	const glm::vec2 before = At(place, 0.001f, 1.0f).slope;
	const glm::vec2 after = At(place, 0.001f, 0.0f).slope;
	CHECK(glm::length(before - after) < 1e-3f);
	CHECK(glm::length(At(place, 0.001f, 0.02f).slope - after) > 1e-2f);
}
