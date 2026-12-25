#include <doctest/doctest.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <numbers>

#include <glm/glm.hpp>

// soft_shadows.glsl compiled as C++, the source the passes run: it is written in the subset of GLSL
// that GLM accepts.
namespace Glsl
{
using namespace glm;
#include "soft_shadows.glsl"
} // namespace Glsl

namespace
{
constexpr float kSunRadius = 0.004652f;


// The mean of a tile's evidence where each pixel's light is a coin of the chance light(x), seen against
// a history of history(x).
template <typename Light, typename History>
glm::vec3 TileEvidence(const Light &light, const History &history, float age, int frame)
{
	glm::vec3 sum{0.0f};
	for (int y = 0; y < Glsl::kShadowTile; ++y)
		for (int x = 0; x < Glsl::kShadowTile; ++x)
		{
			// An even spread of chances over the tile, another way round each frame.
			const float chance =
			    glm::fract(Glsl::PixelTurn(x, y) + static_cast<float>(frame) * 0.618034f);
			sum += Glsl::ShadowEvidence(chance < light(x) ? 1.0f : 0.0f, history(x), age);
		}
	return sum / static_cast<float>(Glsl::kShadowTile * Glsl::kShadowTile);
}
} // namespace


TEST_CASE("Soft shadows: the rays' places are even over the disc, in any eight in a row too")
{
	glm::vec2 sum{0.0f};
	float squares = 0.0f;
	for (int index = 0; index < Glsl::kDiscPlaces; ++index)
	{
		const glm::vec2 place = Glsl::DiscPlace(index, 0.3f);
		CHECK(glm::length(place) < 1.0f);
		CHECK(glm::distance(Glsl::DiscPlace(index + Glsl::kDiscPlaces, 0.3f), place) == 0.0f);
		sum += place;
		squares += glm::dot(place, place);
	}

	// A disc's middle, and its mean squared radius, a half.
	const auto places = static_cast<float>(Glsl::kDiscPlaces);
	CHECK(glm::length(sum) / places < 0.08f);
	CHECK(squares / places == doctest::Approx(0.5f).epsilon(0.08));
	for (int first = 0; first < Glsl::kDiscPlaces; ++first)
	{
		glm::vec2 few{0.0f};
		for (int index = first; index < first + 8; ++index)
			few += Glsl::DiscPlace(index, 0.3f);
		CHECK(glm::length(few) / 8.0f < 0.25f);
	}
}


TEST_CASE("Soft shadows: a ray goes to within the light's disc, whichever way the light is")
{
	for (const glm::vec3 toLight :
	     {glm::vec3{0.0f, 1.0f, 0.0f}, glm::normalize(glm::vec3{-6.0f, 9.0f, 8.0f}),
	      glm::vec3{1.0f, 0.0f, 0.0f}})
	{
		const glm::vec3 edge = Glsl::TowardsDisc(toLight, {0.0f, 1.0f}, 0.1f);
		CHECK(glm::length(edge) == doctest::Approx(1.0f));
		CHECK(std::acos(glm::dot(edge, toLight)) == doctest::Approx(0.1f).epsilon(0.001));
		CHECK(glm::distance(Glsl::TowardsDisc(toLight, {0.0f, 0.0f}, 0.1f), toLight) < 1e-6f);
	}
}


TEST_CASE("Soft shadows: an edge is as wide as the light's size and its caster's distance say")
{
	// A metre from its caster, 0.93 cm wide in all, seen from two metres at a millimetre and a half a
	// pixel.
	const float pixelAngle = 0.00075f;
	CHECK(
	    2.0f * Glsl::PenumbraPixels(1.0f, kSunRadius, 2.0f, pixelAngle) ==
	    doctest::Approx(0.009304f / 0.0015f).epsilon(0.001));
	CHECK(Glsl::PenumbraPixels(0.0f, kSunRadius, 2.0f, pixelAngle) == 0.0f);
	CHECK(Glsl::PenumbraPixels(1e9f, kSunRadius, 2.0f, pixelAngle) == Glsl::kMostShadowBlur);
}


TEST_CASE("Soft shadows: a still edge is no change, and one that moves is")
{
	const float age = 31.0f;
	const auto soft = [](float edge)
	{ return [edge](int x) { return std::clamp((static_cast<float>(x) - edge) / 6.0f, 0.0f, 1.0f); }; };
	const auto hard = [](int edge) { return [edge](int x) { return x >= edge ? 1.0f : 0.0f; }; };
	const auto line = [](int at) { return [at](int x) { return x == at ? 0.0f : 1.0f; }; };
	for (int frame = 0; frame < Glsl::kDiscPlaces; ++frame)
	{
		CHECK(Glsl::ShadowKept(TileEvidence(soft(1.0f), soft(1.0f), age, frame)) == 1.0f);
		CHECK(Glsl::ShadowKept(TileEvidence(hard(3), hard(3), age, frame)) == 1.0f);
		CHECK(Glsl::ShadowKept(TileEvidence(line(3), line(3), age, frame)) == 1.0f);

		// A hard edge a pixel on; a line a pixel on, whose two sides are as much lighter as darker; and
		// a soft edge half its width on.
		CHECK(Glsl::ShadowKept(TileEvidence(hard(4), hard(3), age, frame)) == 0.0f);
		CHECK(Glsl::ShadowKept(TileEvidence(line(4), line(3), age, frame)) == 0.0f);
		CHECK(Glsl::ShadowKept(TileEvidence(soft(4.0f), soft(1.0f), age, frame)) < 1.0f);
	}
}


TEST_CASE("Soft shadows: the blur is as wide as the edge at first, and none once the history is whole")
{
	CHECK(Glsl::ShadowBlurRadius(7.0f, 1.0f) == 7.0f);
	CHECK(Glsl::ShadowBlurRadius(7.0f, 8.0f) < 7.0f);
	CHECK(Glsl::ShadowBlurRadius(7.0f, Glsl::kBlurredShadowFrames) == 0.0f);
	CHECK(Glsl::ShadowBlurRadius(7.0f, Glsl::kStillShadowFrames) == 0.0f);
	for (int tap = 0; tap < Glsl::kShadowBlurTaps; ++tap)
		CHECK(glm::length(Glsl::ShadowBlurTap(tap, 0.4f)) < 1.0f);
	CHECK(Glsl::MostShadowFrames(glm::vec2{0.0f}) == Glsl::kStillShadowFrames);
	CHECK(Glsl::MostShadowFrames(glm::vec2{3.0f, 0.0f}) == Glsl::kMovingShadowFrames);
}
