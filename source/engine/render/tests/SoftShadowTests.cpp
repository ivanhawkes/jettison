#include <doctest/doctest.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <numbers>
#include <optional>

#include <glm/ext/matrix_transform.hpp>
#include <glm/glm.hpp>
#include <glm/gtc/color_space.hpp>

#include "Stage.h"

// soft_shadows.glsl compiled as C++, the source the passes run: it is written in the subset of GLSL
// that GLM accepts.
namespace Glsl
{
using namespace glm;
#include "soft_shadows.glsl"
} // namespace Glsl

using namespace Jettison;
using namespace Jettison::Render;

namespace
{
constexpr float kSunRadius = 0.004652f;


// The share of the unit disc's area before a line that far from its middle.
float DiscBefore(float line)
{
	return 0.5f +
	       (line * std::sqrt(1.0f - line * line) + std::asin(line)) * std::numbers::inv_pi_v<float>;
}


// Shadows across a tile, in pixels: dark up to an edge, and of the light the disc's part past it from
// there to a breadth on either side; or a dark line a pixel wide.
struct Edge
{
	float at{0.0f};
	float breadth{0.0f};
	bool line{false};

	float Past(int x) const
	{
		const float off = static_cast<float>(x) + 0.5f - at;
		if (line)
			return std::abs(off) < 0.5f ? -1.0f : 1.0f;
		return std::clamp(off / std::max(breadth, 1e-3f), -1.0f, 1.0f);
	}
	bool Lit(int x, const glm::vec2 &place) const
	{
		return place.x < Past(x);
	}
	float Share(int x) const
	{
		return DiscBefore(Past(x));
	}
};


// The mean of a tile's evidence for one frame's rays against the history of the same shadow, or of
// another.
glm::vec3 TileEvidence(const Edge &shadow, const Edge &history, float age, int frame)
{
	glm::vec3 sum{0.0f};
	for (int y = 0; y < Glsl::kShadowTile; ++y)
		for (int x = 0; x < Glsl::kShadowTile; ++x)
			sum += Glsl::ShadowEvidence(
			    shadow.Lit(x, Glsl::DiscPlace(frame, Glsl::PixelShares(x, y))) ? 1.0f : 0.0f,
			    history.Share(x), age);
	return sum / static_cast<float>(Glsl::kShadowTile * Glsl::kShadowTile);
}


// A wall the camera looks at squarely, and the shadows on it, by the debug view of them, of three
// plates' right hand edges, half a metre, one and two before it. The sun is over the camera's left
// shoulder, half way round to the wall's plane, and large.
class SunStage : public Stage
{
  public:
	static constexpr std::array<double, 3> kHeights{0.5, 1.0, 2.0};
	static constexpr std::array<double, 3> kRows{-4.0, 0.0, 4.0};
	static constexpr double kSunTangent = 0.05;

	// Where the edges of the shadows are, in metres right of the middle.
	static constexpr double kEdge = 1.0;

	static PathSettings Paths(bool soft)
	{
		return {
		    .rayShadows = true, .rayOcclusion = false, .rayReflections = false, .softShadows = soft};
	}

	static RendererOptions Options()
	{
		RendererOptions options;
		options.ambientOcclusion = false;
		options.paths = Paths(true);
		return options;
	}

	SunStage() : Stage{Options()}
	{
		if (!pRenderer)
			return;
		if (!pRenderer->Paths().softShadows.enabled)
		{
			MESSAGE("Not run: " << pRenderer->Paths().softShadows.why);
			pRenderer.reset();
			return;
		}
		pRenderer->SetDebugView(DebugView::SunShadow);
		pRenderer->SetFadeInSeconds(0.0f);
		entt::registry &registry = scene.Registry();
		const auto place = [&](entt::entity entity, const glm::dvec3 &at, const glm::dvec3 &half)
		{
			auto &mesh = registry.get_or_emplace<Scene::MeshComponent>(entity);
			mesh.shape = Scene::Shape::Box;
			mesh.material.clear();
			registry.get_or_emplace<Scene::WorldTransformComponent>(entity).matrix =
			    glm::scale(glm::translate(glm::dmat4{1.0}, at), half);
		};
		place(box, {0.0, 0.0, -0.1}, {15.0, 9.0, 0.1});
		for (std::size_t plate = 0; plate < plates.size(); ++plate)
		{
			plates[plate] = registry.create();
			place(plates[plate], PlatePlace(plate), {1.0, 0.8, 0.005});
		}
		const entt::entity sun = registry.create();
		const double distance = 1.0e11;
		registry.emplace<Scene::SunComponent>(sun);
		registry.emplace<Scene::PlacementComponent>(
		    sun, Scene::PlacementComponent{.radius = distance * std::sin(std::atan(kSunTangent))});
		registry.emplace<Scene::WorldTransformComponent>(sun).matrix = glm::translate(
		    glm::dmat4{1.0}, glm::dvec3{-std::sqrt(0.5), 0.0, std::sqrt(0.5)} * distance);
		Frames(kSettled);
	}

	// Its shadow is as far to the right of it as it is before the wall.
	static glm::dvec3 PlatePlace(std::size_t plate)
	{
		return {kEdge - 1.0 - kHeights[plate], kRows[plate], kHeights[plate]};
	}

	static float LightAt(const TextureData &frame, std::uint32_t x, std::uint32_t y)
	{
		const float encoded = static_cast<float>(Channel(frame, x, y, 0)) / 255.0f;
		return glm::convertSRGBToLinear(glm::vec3{encoded}).x;
	}

	// The share of the sun at a place on the wall, in metres from its middle.
	static float Light(const TextureData &frame, double x, double y)
	{
		const double pixels = frame.height * 0.5 / kCameraDistance;
		return LightAt(
		    frame, static_cast<std::uint32_t>(frame.width * 0.5 + x * pixels),
		    static_cast<std::uint32_t>(frame.height * 0.5 - y * pixels));
	}

	std::array<entt::entity, 3> plates{};
};
} // namespace


TEST_CASE("Soft shadows: the rays' places are even over the disc, in any eight in a row too")
{
	glm::vec2 sum{0.0f};
	float squares = 0.0f;
	for (int index = 0; index < Glsl::kDiscPlaces; ++index)
	{
		const glm::vec2 place = Glsl::DiscPlace(index, {0.2f, 0.3f});
		CHECK(glm::length(place) < 1.0f);
		CHECK(glm::distance(Glsl::DiscPlace(index + Glsl::kDiscPlaces, {0.2f, 0.3f}), place) == 0.0f);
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
			few += Glsl::DiscPlace(index, {0.2f, 0.3f});
		CHECK(glm::length(few) / 8.0f < 0.25f);
	}
}


TEST_CASE(
    "Soft shadows: a tile's rays in one frame are over the whole disc, as many shadowed as light has "
    "it")
{
	for (int frame = 0; frame < Glsl::kDiscPlaces; ++frame)
		for (const float edge : {-0.8f, -0.3f, 0.0f, 0.6f})
		{
			// The disc's part past a line that far from its middle.
			const float share = 1.0f - DiscBefore(edge);
			int past = 0;
			for (int y = 0; y < Glsl::kShadowTile; ++y)
				for (int x = 0; x < Glsl::kShadowTile; ++x)
					past += Glsl::DiscPlace(frame, Glsl::PixelShares(40 + x, 72 + y)).x > edge ? 1 : 0;
			const auto rays = static_cast<float>(Glsl::kShadowTile * Glsl::kShadowTile);
			CHECK(
			    std::abs(static_cast<float>(past) / rays - share) <
			    Glsl::kChangedDeviations * std::sqrt(share * (1.0f - share) / rays));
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


TEST_CASE("Soft shadows: a still edge is hardly ever a change, and one that moves is")
{
	const float age = 31.0f;
	const auto frames = static_cast<float>(Glsl::kDiscPlaces);
	const auto kept = [&](const Edge &shadow, const Edge &history)
	{
		float sum = 0.0f;
		for (int frame = 0; frame < Glsl::kDiscPlaces; ++frame)
			sum += Glsl::ShadowKept(TileEvidence(shadow, history, age, frame));
		return sum / frames;
	};
	const Edge line{3.5f, 0.0f, true};
	CHECK(kept(line, line) == 1.0f);
	CHECK(kept({4.5f, 0.0f, true}, line) == 0.0f);
	CHECK(kept({3.0f, 0.0f}, {3.0f, 0.0f}) == 1.0f);
	CHECK(kept({4.0f, 0.0f}, {3.0f, 0.0f}) == 0.0f);
	for (const float breadth : {1.5f, 4.0f, 10.0f})
	{
		CAPTURE(breadth);
		CHECK(kept({4.0f, breadth}, {4.0f, breadth}) > 0.95f);
		CHECK(kept({6.0f, breadth}, {4.0f, breadth}) < 0.5f);
	}
}


TEST_CASE("Soft shadows: a history one frame old, all light or none, is no change to a soft edge")
{
	for (int frame = 0; frame + 1 < Glsl::kDiscPlaces; ++frame)
		for (const float light : {0.1f, 0.5f, 0.9f})
		{
			glm::vec3 sum{0.0f};
			for (int y = 0; y < Glsl::kShadowTile; ++y)
				for (int x = 0; x < Glsl::kShadowTile; ++x)
				{
					const auto ray = [&](int index)
					{
						return Glsl::DiscPlace(index, Glsl::PixelShares(x, y)).x > 1.0f - 2.0f * light
						           ? 1.0f
						           : 0.0f;
					};
					sum += Glsl::ShadowEvidence(ray(frame + 1), ray(frame), 1.0f);
				}
			CHECK(
			    Glsl::ShadowKept(sum / static_cast<float>(Glsl::kShadowTile * Glsl::kShadowTile)) ==
			    1.0f);
		}
}


TEST_CASE("Soft shadows: the blur is as wide as the edge at first, and none once the history is whole")
{
	CHECK(Glsl::ShadowBlurRadius(7.0f, 0.5f, 1.0f) == 7.0f);
	CHECK(Glsl::ShadowBlurRadius(7.0f, 0.5f, 8.0f) < 7.0f);
	CHECK(Glsl::ShadowBlurRadius(7.0f, 0.5f, Glsl::kStillShadowFrames) == 0.0f);

	// With no edge near, what is lit or dark for good is not blurred, and what is now one and now the
	// other is.
	CHECK(Glsl::ShadowBlurRadius(0.0f, 1.0f, Glsl::kMovingShadowFrames) < 0.6f);
	CHECK(Glsl::ShadowBlurRadius(0.0f, 0.5f, Glsl::kMovingShadowFrames) > 1.5f);
	CHECK(Glsl::ShadowBlurWeight(0) == 1.0f);
	CHECK(Glsl::ShadowBlurWeight(Glsl::kShadowBlurTaps) > 0.0f);
	CHECK(Glsl::ShadowBlurWeight(-2) == Glsl::ShadowBlurWeight(2));
	CHECK(Glsl::MostShadowFrames(glm::vec2{0.0f}) == Glsl::kStillShadowFrames);
	CHECK(Glsl::MostShadowFrames(glm::vec2{3.0f, 0.0f}) == Glsl::kMovingShadowFrames);
}


TEST_CASE("Soft shadows: a history keeps its frames and its surface's depth, and is no other surface's")
{
	for (const float age : {1.0f, 12.0f, Glsl::kStillShadowFrames})
		for (const float depth : {0.02f, 0.7f, 5.0f, 90.0f, 1900.0f})
		{
			const std::uint32_t packed = Glsl::PackShadowAge(age, depth);
			CHECK(Glsl::ShadowAge(packed) == age);
			CHECK(Glsl::ShadowAgeDepth(packed) == doctest::Approx(depth).epsilon(0.006));
			CHECK(Glsl::SameSurface(depth, Glsl::ShadowAgeDepth(packed), 0.0f));
			CHECK_FALSE(Glsl::SameSurface(depth * 1.15f, Glsl::ShadowAgeDepth(packed), 1.0f));
		}
	CHECK_FALSE(Glsl::SameSurface(5.2f, 5.0f, 0.0f));
	CHECK(Glsl::SameSurface(5.2f, 5.0f, 0.015f));
}


TEST_CASE("Soft shadows: on a wall, a shadow's edge is as wide as its caster's distance has it")
{
	SunStage stage;
	if (!stage.pRenderer)
		return;
	const TextureData soft = stage.Shot();
	stage.pRenderer->SetPaths(SunStage::Paths(false));
	const TextureData hard = stage.Shot(0.0);
	const double pixel = 2.0 * SunStage::kCameraDistance / soft.height;
	for (std::size_t plate = 0; plate < stage.plates.size(); ++plate)
	{
		CAPTURE(plate);
		const auto crossing = [&](const TextureData &frame, float share)
		{
			double x = SunStage::kEdge - 0.3;
			while (x < SunStage::kEdge + 0.3 &&
			       SunStage::Light(frame, x, SunStage::kRows[plate]) < share)
				x += pixel / 4.0;
			return x / pixel;
		};

		// From a tenth of the light to nine: that much of a disc's area is over 0.687 of its breadth.
		const double disc = 4.0 * SunStage::kHeights[plate] * SunStage::kSunTangent / pixel;
		CHECK(std::abs(crossing(soft, 0.9f) - crossing(soft, 0.1f) - 0.687 * disc) < 2.0);
		CHECK(std::abs(crossing(soft, 0.5f) - crossing(hard, 0.5f)) < 1.5);
	}
}


TEST_CASE("Soft shadows: a still scene's are still")
{
	SunStage stage;
	if (!stage.pRenderer)
		return;
	const TextureData settled = stage.Shot();
	const TextureData next = stage.Shot();

	// Right of the plates, whose own edges are the anti-aliasing's to steady.
	const auto first = static_cast<std::uint32_t>(
	    settled.width * 0.5 + 0.6 * settled.height * 0.5 / Stage::kCameraDistance);
	float most = 0.0f;
	for (std::uint32_t y = 0; y < settled.height; ++y)
		for (std::uint32_t x = first; x < settled.width; ++x)
			most = std::max(
			    most, std::abs(SunStage::LightAt(settled, x, y) - SunStage::LightAt(next, x, y)));
	CHECK(most < 0.02f);
}


TEST_CASE(
    "Soft shadows: a caster that has moved on leaves no shadow where it was, and has one where it is")
{
	SunStage stage;
	if (!stage.pRenderer)
		return;
	for (const entt::entity plate : stage.plates)
		stage.scene.Registry().get<Scene::WorldTransformComponent>(plate).matrix[3] +=
		    glm::dvec4{0.0, 2.0, 0.0, 0.0};
	stage.Frames(8);
	const TextureData frame = stage.Shot();
	for (const double row : SunStage::kRows)
	{
		CAPTURE(row);
		CHECK(SunStage::Light(frame, SunStage::kEdge - 0.3, row - 0.5) > 0.95f);
		CHECK(SunStage::Light(frame, SunStage::kEdge - 0.3, row + 2.0) < 0.05f);
	}
}


TEST_CASE(
    "Soft shadows: a frame with no history has the hard ones, and so has every frame without them")
{
	SunStage stage;
	if (!stage.pRenderer)
		return;

	// The clock held, a frame has no history.
	const TextureData soft = stage.Shot();
	const TextureData first = stage.Shot(0.0);
	stage.pRenderer->SetPaths(SunStage::Paths(false));
	CHECK_FALSE(stage.pRenderer->Paths().softShadows.enabled);
	const TextureData hard = stage.Shot(0.0);
	CHECK(Difference(first, hard) == 0);
	CHECK(Difference(soft, hard) > 0);
}
