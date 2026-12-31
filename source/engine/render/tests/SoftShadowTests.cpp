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
#include "ray_start.glsl"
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
	return Glsl::TileChange(sum);
}


// A wall the camera looks at squarely, and plates before it, whose shadows' right hand edges are in one
// column.
class WallStage : public Stage
{
  public:
	static constexpr std::array<double, 3> kRows{-1.8, -0.2, 1.4};

	// Where the edges of the shadows are, in metres right of the middle.
	static constexpr double kEdge = 1.0;

	static constexpr glm::dvec3 kPlate{1.0, 0.35, 0.005};

	// How far up the plates are moved: clear of where each was, and short of where the next was.
	static constexpr double kMoved = 0.8;

	static PathSettings Paths(bool soft)
	{
		return {
		    .rayShadows = true, .rayOcclusion = false, .rayReflections = false, .softShadows = soft};
	}

	static RendererOptions Options()
	{
		RendererOptions options = StageOptions();
		options.ambientOcclusion = false;
		options.paths = Paths(true);
		return options;
	}

	WallStage() : Stage{Options(), kLoaded}
	{
		if (!pRenderer)
			return;
		if (!pRenderer->Paths().softShadows.enabled)
		{
			MESSAGE("Not run: " << pRenderer->Paths().softShadows.why);
			pRenderer.reset();
			return;
		}
		pRenderer->SetFadeInSeconds(0.0f);
		PlaceBox(box, {0.0, 0.0, -0.1}, {15.0, 9.0, 0.1});
	}

	void PlaceBox(entt::entity entity, const glm::dvec3 &at, const glm::dvec3 &half)
	{
		entt::registry &registry = scene.Registry();
		auto &mesh = registry.get_or_emplace<Scene::MeshComponent>(entity);
		mesh.shape = Scene::Shape::Box;
		mesh.material.clear();
		registry.get_or_emplace<Scene::WorldTransformComponent>(entity).matrix =
		    glm::scale(glm::translate(glm::dmat4{1.0}, at), half);
	}

	static float LightAt(const TextureData &frame, std::uint32_t x, std::uint32_t y)
	{
		const float encoded = static_cast<float>(Channel(frame, x, y, 0)) / 255.0f;
		return glm::convertSRGBToLinear(glm::vec3{encoded}).x;
	}

	// The light at a place on the wall, in metres from its middle.
	static float Light(const TextureData &frame, double x, double y)
	{
		const double pixels = kFocal / kCameraDistance;
		return LightAt(
		    frame, static_cast<std::uint32_t>(frame.width * 0.5 + x * pixels),
		    static_cast<std::uint32_t>(frame.height * 0.5 - y * pixels));
	}
};


// The shadows, by the debug view of them, of three plates half a metre, one and two before the wall.
// The sun is over the camera's left shoulder, half way round to the wall's plane, and large.
class SunStage : public WallStage
{
  public:
	static constexpr std::array<double, 3> kHeights{0.5, 1.0, 2.0};
	static constexpr double kSunTangent = 0.05;

	SunStage()
	{
		if (!pRenderer)
			return;
		pRenderer->SetDebugView(DebugView::SunShadow);
		entt::registry &registry = scene.Registry();
		for (std::size_t plate = 0; plate < plates.size(); ++plate)
		{
			plates[plate] = registry.create();
			PlaceBox(plates[plate], PlatePlace(plate), kPlate);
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

	std::array<entt::entity, 3> plates{};
};


// The same by a lamp over the camera's left shoulder, the first plate all but against the wall, in the
// picture itself, which nothing else lights: what a pixel has of what it has with the plates hidden is
// its share.
class LampStage : public WallStage
{
  public:
	static constexpr std::array<double, 3> kHeights{0.03, 1.0, 2.0};
	static constexpr glm::dvec3 kLamp{-5.0, 0.0, 9.0};

	explicit LampStage(float size, int frames = kSettled)
	{
		if (!pRenderer)
			return;
		pRenderer->SetDebugView(DebugView::Linear);
		for (std::size_t plate = 0; plate < plates.size(); ++plate)
		{
			plates[plate] = scene.Registry().create();
			PlaceBox(plates[plate], PlatePlace(plate), kPlate);
		}
		lamp = AddLamp(kLamp, size);
		Frames(frames);
	}

	entt::entity AddLamp(const glm::dvec3 &at, float size)
	{
		const entt::entity entity = scene.Registry().create();
		auto &light = scene.Registry().emplace<Scene::LightComponent>(entity);
		light.lumens = PointLumens(200'000.0f);
		light.range = 60.0f;
		light.castsShadows = true;
		light.size = size;
		scene.Registry().emplace<Scene::WorldTransformComponent>(entity).matrix =
		    glm::translate(glm::dmat4{1.0}, at);
		return entity;
	}

	// Where on the wall a place so far before it throws its shadow, by a point of the lamp.
	static glm::dvec3 Thrown(const glm::dvec3 &place, const glm::dvec3 &from)
	{
		return place + (place - from) * (place.z / (from.z - place.z));
	}

	static glm::dvec3 PlatePlace(std::size_t plate)
	{
		const double near = kHeights[plate] / kLamp.z;
		return glm::dvec3{kEdge, kRows[plate], 0.0} * (1.0 - near) + kLamp * near -
		       glm::dvec3{kPlate.x, 0.0, 0.0};
	}

	// The picture with nothing before the wall.
	TextureData Open()
	{
		for (const entt::entity plate : plates)
			scene.Registry().emplace_or_replace<Scene::HiddenComponent>(plate);
		Frames(kSettled);
		return Shot();
	}

	std::array<entt::entity, 3> plates{};
	entt::entity lamp{entt::null};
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


TEST_CASE(
    "Soft shadows: between two tiles that each have a side of a thin shadow, one that moved is changed")
{
	// As one side darkens the other lightens, by as much.
	constexpr float kBreadth = 6.0f;
	const float age = Glsl::kStillShadowFrames;
	const glm::vec3 behind = TileEvidence({3.0f, kBreadth}, {5.0f, kBreadth}, age, 0);
	const glm::vec3 before = TileEvidence({5.0f, kBreadth}, {3.0f, kBreadth}, age, 0);
	CHECK(Glsl::ShadowKept((behind + before) * 0.5f) < 0.5f);
	const glm::vec3 still = TileEvidence({4.0f, kBreadth}, {4.0f, kBreadth}, age, 0);
	CHECK(Glsl::ShadowKept(still) > 0.95f);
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
			CHECK(Glsl::ShadowKept(Glsl::TileChange(sum)) == 1.0f);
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


TEST_CASE("Soft shadows: a lamp's edge is wider the nearer the caster is to it, and the wider it is")
{
	const auto width = [](float reach, float radius)
	{
		const float distance = 4.0f;
		return Glsl::PenumbraPixels(
		    Glsl::LampReach(reach, distance, 0.25f), std::atan(radius / distance), 10.0f, 0.001f);
	};
	CHECK(width(0.0f, 0.1f) == 0.0f);

	// Half way, as wide as the lamp.
	CHECK(width(2.0f, 0.1f) == doctest::Approx(10.0f).epsilon(0.001));
	CHECK(width(1.0f, 0.1f) == doctest::Approx(10.0f / 3.0f).epsilon(0.001));
	CHECK(width(1.0f, 0.2f) == doctest::Approx(20.0f / 3.0f).epsilon(0.001));
	CHECK(width(4.0f, 0.1f) == Glsl::kMostShadowBlur);
}


TEST_CASE("Soft shadows: a lamp alone is all soft, and none is where another is as strong")
{
	CHECK(Glsl::LampSoftness(3.0f, 0.0f) == 1.0f);
	CHECK(Glsl::LampSoftness(3.0f, 3.0f * Glsl::kRivalLamp) == doctest::Approx(1.0f));
	CHECK(Glsl::LampSoftness(3.0f, 3.0f) == 0.0f);
	CHECK(Glsl::LampSoftness(3.0f, 2.9f) < 0.02f);
	for (const std::uint32_t number : {0u, 1u, 255u, 256u, 4711u, Glsl::kMostLamps})
	{
		// As eight bits a channel keep them.
		const glm::vec4 kept = glm::round(Glsl::PackLamp(number, 0.6f) * 255.0f) / 255.0f;
		CHECK(Glsl::LampNumber(kept) == number);
		CHECK(kept.z == doctest::Approx(0.6f).epsilon(0.01));
	}
}


TEST_CASE(
    "Soft shadows: what a ray to a lamp starts by is kept in one float, none of it lost at nothing")
{
	for (const float stray : {0.0f, 0.0004f, 0.07f, 12.0f})
		for (const float bulge : {-1.0f, 0.0f, 0.0004f, 0.3f})
		{
			const glm::vec2 kept = Glsl::UnpackLeave(Glsl::PackLeave(stray, bulge));
			CHECK(kept.x == doctest::Approx(stray).epsilon(0.002));
			CHECK(kept.y == doctest::Approx(std::max(bulge, Glsl::kLeastPackedBulge)).epsilon(0.002));
			CHECK(std::fpclassify(Glsl::PackLeave(stray, bulge)) == FP_NORMAL);
		}
}


TEST_CASE("Soft shadows: on a wall, a shadow's edge is as wide as its caster's distance has it")
{
	SunStage stage;
	if (!stage.pRenderer)
		return;
	const TextureData soft = stage.Shot();
	stage.pRenderer->SetPaths(SunStage::Paths(false));
	const TextureData hard = stage.Shot(0.0);
	const double pixel = Stage::kCameraDistance / Stage::kFocal;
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
	const auto first =
	    static_cast<std::uint32_t>(settled.width * 0.5 + 0.6 * Stage::kFocal / Stage::kCameraDistance);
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
		    glm::dvec4{0.0, WallStage::kMoved, 0.0, 0.0};
	stage.Frames(8);
	const TextureData frame = stage.Shot();
	for (const double row : SunStage::kRows)
	{
		CAPTURE(row);
		CHECK(SunStage::Light(frame, SunStage::kEdge - 0.3, row - 0.2) > 0.95f);
		CHECK(SunStage::Light(frame, SunStage::kEdge - 0.3, row + SunStage::kMoved) < 0.05f);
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


TEST_CASE(
    "Soft shadows by a lamp: an edge widens with the lamp and its caster's distance, and is sharp at "
    "contact")
{
	LampStage stage{0.0f, Stage::kLoaded};
	if (!stage.pRenderer)
		return;
	for (const float size : {1.0f, 2.0f})
	{
		CAPTURE(size);
		stage.scene.Registry().clear<Scene::HiddenComponent>();
		stage.scene.Registry().get<Scene::LightComponent>(stage.lamp).size = size;
		stage.Restart();
		stage.Frames(Stage::kSettled);
		const TextureData soft = stage.Shot();
		CHECK(stage.pRenderer->GetFrameStats().softLights);
		stage.pRenderer->SetPaths(WallStage::Paths(false));
		const TextureData hard = stage.Shot(0.0);
		stage.pRenderer->SetPaths(WallStage::Paths(true));
		const TextureData open = stage.Open();
		const double pixel = Stage::kCameraDistance / Stage::kFocal;
		for (std::size_t plate = 0; plate < stage.plates.size(); ++plate)
		{
			CAPTURE(plate);
			const auto crossing = [&](const TextureData &frame, float share)
			{
				const double row = WallStage::kRows[plate];
				double x = WallStage::kEdge - 0.5;
				while (x < WallStage::kEdge + 0.5 &&
				       WallStage::Light(frame, x, row) < share * WallStage::Light(open, x, row))
					x += pixel / 4.0;
				return x / pixel;
			};

			// The edge by the two sides of the disc, as in the sun's test.
			const glm::dvec3 edge =
			    LampStage::PlatePlace(plate) + glm::dvec3{WallStage::kPlate.x, 0.0, 0.0};
			const glm::dvec3 aside =
			    glm::normalize(glm::cross(glm::dvec3{0.0, 1.0, 0.0}, LampStage::kLamp - edge)) *
			    (size * 0.5);
			const double disc = std::abs(
			                        LampStage::Thrown(edge, LampStage::kLamp + aside).x -
			                        LampStage::Thrown(edge, LampStage::kLamp - aside).x) /
			                    pixel;
			CHECK(std::abs(crossing(soft, 0.9f) - crossing(soft, 0.1f) - 0.687 * disc) < 2.0);
			CHECK(std::abs(crossing(soft, 0.5f) - crossing(hard, 0.5f)) < 1.5);
		}
	}
}


TEST_CASE(
    "Soft shadows by a lamp: a still scene's are still, and a caster that has moved on leaves none")
{
	LampStage stage{2.0f};
	if (!stage.pRenderer)
		return;
	const TextureData settled = stage.Shot();
	const TextureData next = stage.Shot();
	const auto first =
	    static_cast<std::uint32_t>(settled.width * 0.5 + 0.6 * Stage::kFocal / Stage::kCameraDistance);
	float most = 0.0f;
	for (std::uint32_t y = 0; y < settled.height; ++y)
		for (std::uint32_t x = first; x < settled.width; ++x)
			most = std::max(
			    most, std::abs(WallStage::LightAt(settled, x, y) - WallStage::LightAt(next, x, y)));
	CHECK(most < 0.02f);

	for (const entt::entity plate : stage.plates)
		stage.scene.Registry().get<Scene::WorldTransformComponent>(plate).matrix[3] +=
		    glm::dvec4{0.0, WallStage::kMoved, 0.0, 0.0};
	stage.Frames(8);
	const TextureData moved = stage.Shot();
	const TextureData open = stage.Open();
	for (std::size_t plate = 0; plate < stage.plates.size(); ++plate)
	{
		CAPTURE(plate);
		const double x = WallStage::kEdge - 0.4;
		const auto share = [&](double y)
		{ return WallStage::Light(moved, x, y) / WallStage::Light(open, x, y); };
		CHECK(share(WallStage::kRows[plate] - 0.1) > 0.95f);

		// The first plate is itself where its shadow is.
		const glm::dvec3 middle =
		    LampStage::PlatePlace(plate) + glm::dvec3{0.0, WallStage::kMoved, 0.0};
		if (plate > 0)
			CHECK(share(LampStage::Thrown(middle, LampStage::kLamp).y) < 0.05f);
	}
}


TEST_CASE(
    "Soft shadows by a lamp: one that snaps on is whole in its first frame, and off leaves nothing")
{
	LampStage stage{2.0f};
	if (!stage.pRenderer)
		return;
	const TextureData settled = stage.Shot();
	auto &level = stage.scene.Registry().emplace<Scene::LightLevelComponent>(stage.lamp);
	level.brightness = 0.0f;
	const TextureData off = stage.Shot();
	const auto pixels = [](const TextureData &frame, auto call)
	{
		for (std::uint32_t y = 0; y < frame.height; ++y)
			for (std::uint32_t x = 0; x < frame.width; ++x)
				call(x, y);
	};
	float left = 0.0f;
	pixels(off, [&](auto x, auto y) { left = std::max(left, WallStage::LightAt(off, x, y)); });
	CHECK(left < 0.002f);

	// Its shadows begin again with it: none of the wall is dimmer than it stays but at their edges,
	// and all of it together has the light it will.
	stage.Frames(Stage::kSettled);
	level.brightness = 1.0f;
	const TextureData on = stage.Shot();
	double first = 0.0;
	double stays = 0.0;
	pixels(
	    on,
	    [&](auto x, auto y)
	    {
		    first += WallStage::LightAt(on, x, y);
		    stays += WallStage::LightAt(settled, x, y);
	    });
	CHECK(first / stays == doctest::Approx(1.0).epsilon(0.01));
	CHECK(WallStage::Light(on, 4.0, 0.0) == doctest::Approx(WallStage::Light(settled, 4.0, 0.0)));
}


TEST_CASE("Soft shadows by a lamp: none for a lamp with no size, nor in a frame with no history")
{
	LampStage stage{0.0f};
	if (!stage.pRenderer)
		return;
	CHECK_FALSE(stage.pRenderer->GetFrameStats().softLights);
	const TextureData point = stage.Shot(0.0);
	stage.scene.Registry().get<Scene::LightComponent>(stage.lamp).size = 2.0f;
	stage.Frames(Stage::kSettled);
	const TextureData soft = stage.Shot();
	const TextureData first = stage.Shot(0.0);
	CHECK_FALSE(stage.pRenderer->GetFrameStats().softLights);
	stage.pRenderer->SetPaths(WallStage::Paths(false));
	const TextureData hard = stage.Shot(0.0);
	CHECK(Difference(first, hard) == 0);
	CHECK(Difference(soft, hard) > 0);
	CHECK(Difference(hard, point) == 0);
}


TEST_CASE(
    "Soft shadows by a lamp: where one lamp gives way to another as the strongest there is no line")
{
	LampStage stage{1.0f, Stage::kLoaded};
	if (!stage.pRenderer)
		return;

	// A bar across the wall, a lamp to either side, one over it and one under, so along an edge of its
	// shadow by one the other comes to be the stronger.
	entt::registry &registry = stage.scene.Registry();
	for (std::size_t plate = 1; plate < stage.plates.size(); ++plate)
		registry.destroy(stage.plates[plate]);
	stage.PlaceBox(stage.plates[0], {0.0, 0.0, 1.5}, {9.0, 0.4, 0.005});
	stage.plates = {stage.plates[0], stage.plates[0], stage.plates[0]};
	const glm::dvec3 above{-5.0, 2.0, 9.0};
	registry.get<Scene::WorldTransformComponent>(stage.lamp).matrix[3] = glm::dvec4{above, 1.0};
	stage.AddLamp({5.0, -2.0, 9.0}, 1.0f);
	stage.Frames(Stage::kSettled);
	const TextureData soft = stage.Shot();
	const TextureData open = stage.Open();
	const double edge = LampStage::Thrown({0.0, -0.4, 1.5}, above).y;
	const double pixel = Stage::kCameraDistance / Stage::kFocal;
	float most = 0.0f;
	float least = 1.0f;
	for (double y = edge - 0.1; y < edge + 0.1; y += pixel)
		for (double x = -4.6; x < 4.6; x += pixel)
		{
			const auto share = [&](double across)
			{ return WallStage::Light(soft, across, y) / WallStage::Light(open, across, y); };
			most = std::max(most, std::abs(share(x + pixel) - share(x)));
			least = std::min(least, share(x));
		}
	CHECK(least < 0.6f);
	CHECK(most < 0.04f);
}
