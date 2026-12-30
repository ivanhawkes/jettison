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


// The mean square slope over a square of water, and of what is left out of it as too fine.
glm::vec2 MeanSquares(float pixel)
{
	constexpr int kSide = 120;
	constexpr float kStep = 0.37f;
	glm::dvec2 sum{0.0};
	for (int z = 0; z < kSide; ++z)
		for (int x = 0; x < kSide; ++x)
		{
			const Glsl::WaterSurface surface =
			    At({static_cast<float>(x) * kStep, static_cast<float>(z) * kStep}, pixel, 0.3f);
			sum += glm::dvec2{glm::dot(surface.slope, surface.slope), surface.fine};
		}
	return glm::vec2{sum / static_cast<double>(kSide * kSide)};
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


TEST_CASE("Water: its waves go on without a jump as the slow turn comes round, and do move")
{
	const glm::vec2 place{41.7f, -230.2f};
	const glm::vec2 before = At(place, 0.001f, 1.0f).slope;
	const glm::vec2 after = At(place, 0.001f, 0.0f).slope;
	CHECK(glm::length(before - after) < 1e-3f);
	CHECK(glm::length(At(place, 0.001f, 0.02f).slope - after) > 1e-2f);
}
