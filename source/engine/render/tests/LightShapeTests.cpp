// Lights with a shape (light_shapes.glsl, compiled here as C++) against the same light summed over many
// small points of the shape, each a point's light by the BRDF every lit program shades with.

#include <doctest/doctest.h>

#include <glm/glm.hpp>
#include <glm/gtc/color_space.hpp>
#include <glm/gtc/constants.hpp>
#include <glm/gtc/matrix_transform.hpp>

#include <algorithm>
#include <cmath>
#include <numbers>
#include <string>
#include <utility>

#include "LightLobes.h"
#include "Stage.h"
#include <jettison/render/Clusters.h>
#include <jettison/render/Exposure.h>

namespace LightGlsl
{
using namespace glm;
#include "light_shapes.glsl"
} // namespace LightGlsl

using doctest::Approx;
using namespace Jettison;

namespace
{
struct Shape
{
	unsigned kind{LightGlsl::kShapePanel};
	glm::vec3 middle{0.0f};
	glm::vec3 facing{0.0f, 0.0f, -1.0f};
	glm::vec3 along{1.0f, 0.0f, 0.0f};
	float halfLength{0.0f};
	float halfBreadth{0.0f};
};

struct Seen
{
	glm::vec3 view{0.0f, 0.0f, 1.0f};
	float metallic{0.0f};
	float roughness{0.5f};
};


glm::vec4 TableAt(float nDotV, float roughness)
{
	const glm::vec2 at = LightGlsl::LtcCoordinate(nDotV, roughness) * LightGlsl::kLtcSide - 0.5f;
	const auto texel = [](int x, int y)
	{
		return Render::kLightLobes[static_cast<std::size_t>(
		    std::clamp(y, 0, 63) * 64 + std::clamp(x, 0, 63))];
	};
	const auto x = static_cast<int>(std::floor(at.x));
	const auto y = static_cast<int>(std::floor(at.y));
	return glm::mix(
	    glm::mix(texel(x, y), texel(x + 1, y), at.x - static_cast<float>(x)),
	    glm::mix(texel(x, y + 1), texel(x + 1, y + 1), at.x - static_cast<float>(x)),
	    at.y - static_cast<float>(y));
}


LightGlsl::Surface SurfaceOf(const Seen &seen)
{
	LightGlsl::Surface surface{};
	surface.baseColor = glm::vec3{0.8f, 0.6f, 0.4f};
	surface.metallic = seen.metallic;
	surface.roughness = seen.roughness;
	return surface;
}


// By the shape's outline, of a surface facing up +Z at the origin.
glm::vec3 ByOutline(const Shape &shape, const Seen &seen)
{
	const LightGlsl::LightOutline outline = LightGlsl::OutlineOf(
	    shape.kind, shape.middle, shape.facing, shape.along, shape.halfLength, shape.halfBreadth);
	const glm::vec3 normal{0.0f, 0.0f, 1.0f};
	const glm::vec4 sum = LightGlsl::OutlineShare(outline, glm::mat3{1.0f}, normal);
	const float share = glm::length(glm::vec3{sum});
	const LightGlsl::Surface surface = SurfaceOf(seen);
	return LightGlsl::EvaluateShape(
	    surface, LightGlsl::NoLobes(), normal, seen.view, outline,
	    LightGlsl::WayAboveHorizon(normal, glm::vec3{sum} / share, share, sum.w), share,
	    LightGlsl::IntegrateSpecularBrdf(seen.view.z, seen.roughness, 4096u),
	    TableAt(seen.view.z, seen.roughness), glm::vec4{0.0f});
}


// By points over the shape's own surface, each of a brightness of one and as large as its share of it.
glm::vec3 ByPoints(const Shape &shape, const Seen &seen)
{
	constexpr int kAcross = 600;
	constexpr int kDown = 300;
	const LightGlsl::Surface surface = SurfaceOf(seen);
	const glm::vec3 up = glm::cross(shape.facing, shape.along);
	glm::dvec3 sum{0.0};
	for (int column = 0; column < kAcross; ++column)
		for (int row = 0; row < kDown; ++row)
		{
			const float u = (static_cast<float>(column) + 0.5f) / kAcross;
			const float v = (static_cast<float>(row) + 0.5f) / kDown;
			glm::vec3 point = shape.middle;
			glm::vec3 out = shape.facing;
			float area = 4.0f * shape.halfLength * shape.halfBreadth;
			if (shape.kind == LightGlsl::kShapePanel)
				point += shape.along * ((2.0f * u - 1.0f) * shape.halfLength) +
				         up * ((2.0f * v - 1.0f) * shape.halfBreadth);
			else if (shape.kind == LightGlsl::kShapeTube)
			{
				const float turn = glm::two_pi<float>() * v;
				out = shape.facing * std::cos(turn) + up * std::sin(turn);
				point += shape.along * ((2.0f * u - 1.0f) * shape.halfLength) + out * shape.halfBreadth;
				area = glm::two_pi<float>() * shape.halfBreadth * 2.0f * shape.halfLength;
			}
			else
			{
				const float turn = glm::two_pi<float>() * u;
				const float height = 2.0f * v - 1.0f;
				const float level = std::sqrt(1.0f - height * height);
				out = {level * std::cos(turn), level * std::sin(turn), height};
				point += out * shape.halfBreadth;
				area = 4.0f * glm::pi<float>() * shape.halfBreadth * shape.halfBreadth;
			}
			const float away = glm::length(point);
			const glm::vec3 way = point / away;
			const float leaves = -glm::dot(way, out);
			if (leaves > 0.0f)
				sum += glm::dvec3{
				    LightGlsl::EvaluateBrdf(surface, {0.0f, 0.0f, 1.0f}, seen.view, way) *
				    (leaves * area / (away * away))};
		}
	return glm::vec3{sum / double{kAcross * kDown}};
}
} // namespace


TEST_CASE("Light shapes: a shape's light on a surface is what many points over it send")
{
	const auto view = [](float angle) { return glm::vec3{std::sin(angle), 0.0f, std::cos(angle)}; };
	const Shape panel{LightGlsl::kShapePanel,
	                  {-1.2f, 0.3f, 2.0f},
	                  {0.0f, 0.0f, -1.0f},
	                  {1.0f, 0.0f, 0.0f},
	                  0.6f,
	                  0.3f};
	const Shape tube{LightGlsl::kShapeTube,
	                 {-1.5f, 0.2f, 1.5f},
	                 {0.0f, 0.0f, -1.0f},
	                 {0.0f, 1.0f, 0.0f},
	                 0.6f,
	                 0.02f};
	Shape along = tube;
	along.along = {1.0f, 0.0f, 0.0f};
	Shape distant = tube;
	distant.middle = {-20.0f, 1.0f, 15.0f};
	const Shape ball{LightGlsl::kShapeBall,
	                 {-1.2f, 0.1f, 1.4f},
	                 {0.0f, 0.0f, -1.0f},
	                 {1.0f, 0.0f, 0.0f},
	                 0.0f,
	                 0.15f};
	for (const Shape &shape : {panel, tube, along, distant, ball})
		for (const float angle : {0.1f, 0.8f, 1.3f})
			for (const float roughness : {0.25f, 0.5f, 1.0f})
				for (const float metallic : {0.0f, 1.0f})
				{
					CAPTURE(shape.kind);
					CAPTURE(shape.middle.x);
					CAPTURE(angle);
					CAPTURE(roughness);
					CAPTURE(metallic);
					const Seen seen{view(angle), metallic, roughness};
					const float outlined = ByOutline(shape, seen).x;
					const float summed = ByPoints(shape, seen).x;

					// The table is a fit, which strays where a surface is seen from along it, and in a
					// metal's highlight away from its middle, where there is next to none of it.
					const bool grazing = angle > 1.0f;
					const float mostOff = grazing ? 0.4f : 0.07f;
					CHECK(outlined == Approx(summed).epsilon(mostOff).scale(0));
				}
}


TEST_CASE(
    "Light shapes: a panel partly under the horizon lights by the part over it, and a hidden one not "
    "at all")
{
	const Shape wall{LightGlsl::kShapePanel,
	                 {-2.0f, 0.0f, 0.1f},
	                 {1.0f, 0.0f, 0.0f},
	                 {0.0f, 1.0f, 0.0f},
	                 0.6f,
	                 0.3f};
	const Seen matt{{0.0f, 0.0f, 1.0f}, 0.0f, 1.0f};
	CHECK(ByOutline(wall, matt).x == Approx(ByPoints(wall, matt).x).epsilon(0.03).scale(0));
	Shape sunk = wall;
	sunk.middle.z = -0.4f;
	CHECK(ByOutline(sunk, matt) == glm::vec3{0.0f});
}


TEST_CASE("Light shapes: an everyday ball's light on a surface is what many points over it send")
{
	const auto view = [](float angle) { return glm::vec3{std::sin(angle), 0.0f, std::cos(angle)}; };
	Shape ball{
	    LightGlsl::kShapeEverydayBall,
	    {-1.2f, 0.1f, 1.4f},
	    {0.0f, 0.0f, -1.0f},
	    {1.0f, 0.0f, 0.0f},
	    0.0f,
	    0.15f};
	for (const float radius : {0.02f, 0.15f, 0.4f})
		for (const float angle : {0.1f, 0.7f, 1.3f})
			for (const float roughness : {0.1f, 0.25f, 0.5f, 1.0f})
				for (const float metallic : {0.0f, 1.0f})
				{
					// Among them the skirts of a polished surface's highlight, far under its middle.
					ball.halfBreadth = radius;
					CAPTURE(radius);
					CAPTURE(angle);
					CAPTURE(roughness);
					CAPTURE(metallic);
					const Seen seen{view(angle), metallic, roughness};
					const double mostOff = angle > 1.0f ? 0.3 : 0.12;
					CHECK(
					    ByOutline(ball, seen).x ==
					    Approx(ByPoints(ball, seen).x).epsilon(mostOff).scale(0));
				}

	// All round the surface from the one seen, a ball beside the viewer and over against it, near the
	// horizon and not: what rays that meet a leaf see. Summed, as at a glance no one way is as near.
	for (const float height : {0.05f, 0.2f, 0.6f})
		for (const float roughness : {0.3f, 0.6f, 1.0f})
		{
			CAPTURE(height);
			CAPTURE(roughness);
			double lit = 0.0;
			double summed = 0.0;
			double most = 0.0;
			constexpr int kTurns = 12;
			for (int turn = 0; turn < kTurns; ++turn)
			{
				const float angle = glm::pi<float>() * static_cast<float>(turn) / (kTurns - 1);
				const float level = std::sqrt(1.0f - height * height);
				ball.halfBreadth = 0.2f;
				ball.middle =
				    1.8f * glm::vec3{level * std::cos(angle), level * std::sin(angle), height - 0.02f};
				const Seen seen{{level, 0.0f, height}, 1.0f, roughness};
				const double one = ByOutline(ball, seen).x;
				lit += one;
				summed += ByPoints(ball, seen).x;
				most = std::max(most, one);

				// Beside the viewer it is behind the mirrored view, and as good as unseen.
				if (turn == 0)
					CHECK(one < 0.05);
			}

			// At three degrees the ball is half set, and its highlight is not cut there.
			CHECK(lit == Approx(summed).epsilon(height < 0.1f ? 0.45 : 0.25).scale(0));
			CHECK(most <= 1.0);
		}

	// Half under a matt surface's horizon, and wholly.
	const Seen matt{{0.0f, 0.0f, 1.0f}, 0.0f, 1.0f};
	ball.halfBreadth = 0.15f;
	ball.middle = {-1.2f, 0.1f, 0.0f};
	CHECK(ByOutline(ball, matt).x == Approx(ByPoints(ball, matt).x).epsilon(0.25).scale(0));
	ball.middle.z = -0.2f;
	CHECK(ByOutline(ball, matt) == glm::vec3{0.0f});
}


TEST_CASE("Light shapes: the light a tube, a panel and a ball send out is their lumens")
{
	Scene::LightComponent light;
	light.lumens = 1000.0f;
	light.length = 1.5f;
	light.width = 0.4f;
	for (const auto &[shape, fine] :
	     {std::pair{Scene::LightShape::Ball, true}, std::pair{Scene::LightShape::Ball, false},
	      std::pair{Scene::LightShape::Tube, true}, std::pair{Scene::LightShape::Panel, true}})
	{
		CAPTURE(static_cast<int>(shape));
		CAPTURE(fine);
		light.shape = shape;
		light.size = shape == Scene::LightShape::Panel ? 0.0f : 0.05f;

		// By the lux on the inside of a great sphere about it, away from which it is a point.
		constexpr float kRadius = 200.0f;
		constexpr int kSteps = 400;
		light.range = 1.0e6f;
		double lumens = 0.0;
		for (int down = 0; down < kSteps; ++down)
			for (int around = 0; around < kSteps; ++around)
			{
				const double polar = std::numbers::pi * (down + 0.5) / kSteps;
				const double turn = 2.0 * std::numbers::pi * (around + 0.5) / kSteps;
				const glm::vec3 way{
				    std::sin(polar) * std::cos(turn), std::sin(polar) * std::sin(turn),
				    std::cos(polar)};
				const Render::GpuLight packed = Render::PackLight(
				    light, -way * kRadius, {0.0f, 0.0f, -1.0f}, {1.0f, 0.0f, 0.0f}, fine);
				if (shape == Scene::LightShape::Panel && way.z > 0.0f)
					continue;
				const LightGlsl::LightOutline outline = LightGlsl::OutlineOf(
				    static_cast<unsigned>(packed.directionType.w / 4.0f), packed.positionRange,
				    packed.directionType, packed.along, packed.along.w, packed.lamp.z);
				const double lux =
				    glm::length(glm::vec3{LightGlsl::OutlineShare(outline, glm::mat3{1.0f}, -way)}) *
				    std::numbers::pi * packed.colorCandelas.a / outline.area;
				lumens += lux * kRadius * kRadius * std::sin(polar) * 2.0 * std::numbers::pi *
				          std::numbers::pi / (double{kSteps} * kSteps);
			}
		CHECK(lumens == Approx(1000.0).epsilon(0.01));
	}
}


namespace
{
// A stage whose box is a matt half-white card, square to a lamp three metres before its face.
struct CardStage : Render::Stage
{
	CardStage() : Render::Stage{Render::StageOptions(), Render::Stage::kLoaded}
	{
		if (!pRenderer)
			return;
		pRenderer->SetDebugView(Render::DebugView::Linear);
		Put("base/materials/card.material.yaml", "version: 1\nprogram: mesh\nparameters:\n"
		                                         "  - {name: baseColor, value: [0.5, 0.5, 0.5, 1]}\n"
		                                         "  - {name: metallicRoughness, value: [0, 1, 0, 0]}\n"
		                                         "  - {name: ior, value: [1, 0, 0, 0]}\n");
		entt::registry &registry = scene.Registry();
		registry.get<Scene::MeshComponent>(box).material = "materials/card.material.yaml";
		lamp = registry.create();
		registry.emplace<Scene::LightComponent>(lamp);
		registry.emplace<Scene::WorldTransformComponent>(lamp).matrix =
		    glm::translate(glm::dmat4{1.0}, {0.0, 0.0, 4.0});
	}

	// The lux on the card so many metres right of its middle and over it.
	float Lux(float right = 0.0f, float up = 0.0f)
	{
		Frames(kSettled);
		const Render::TextureData frame = Shot();
		const auto pixels = [](float metres)
		{ return static_cast<int>(std::lround(double{metres} * kFocal / kFaceDistance)); };
		const float encoded =
		    static_cast<float>(Render::Channel(
		        frame, static_cast<std::uint32_t>(static_cast<int>(frame.width / 2) + pixels(right)),
		        static_cast<std::uint32_t>(static_cast<int>(frame.height / 2) - pixels(up)), 0)) /
		    255.0f;
		const float shown = glm::convertSRGBToLinear(glm::vec3{encoded}).x;
		return shown / Render::ExposureOf(Scene::kDefaultExposureValue) * std::numbers::pi_v<float> /
		       0.5f;
	}

	Scene::LightComponent &Light()
	{
		return scene.Registry().get<Scene::LightComponent>(lamp);
	}

	entt::entity lamp{entt::null};
};
} // namespace


TEST_CASE("Lights: a panel lights a card before it to the lux it should, and none behind it")
{
	CardStage stage;
	if (!stage.pRenderer)
		return;
	Scene::LightComponent &light = stage.Light();
	light.lumens = 30'000.0f;
	light.range = 1000.0f;

	// Drawn first by programs that know of no shape.
	CHECK(stage.Lux() == Approx(30'000.0 / (4.0 * std::numbers::pi) / 9.0).epsilon(0.02));

	light.shape = Scene::LightShape::Panel;
	light.length = 2.0f;
	light.width = 1.0f;
	light.range = 1000.0f;

	// Over the panel's points, each a cosine's candelas, and the card's cosine and distance besides.
	double lux = 0.0;
	constexpr int kPoints = 200;
	for (int x = 0; x < kPoints; ++x)
		for (int y = 0; y < kPoints; ++y)
		{
			const glm::dvec3 way{2.0 * (x + 0.5) / kPoints - 1.0, (y + 0.5) / kPoints - 0.5, 3.0};
			const double squared = glm::dot(way, way);
			lux +=
			    30'000.0 / std::numbers::pi / (kPoints * kPoints) * way.z * way.z / (squared * squared);
		}
	CHECK(stage.Lux() == Approx(lux).epsilon(0.02));

	stage.scene.Registry().get<Scene::WorldTransformComponent>(stage.lamp).matrix = glm::rotate(
	    glm::translate(glm::dmat4{1.0}, {0.0, 0.0, 4.0}), std::numbers::pi, {0.0, 1.0, 0.0});
	CHECK(stage.Lux() == 0.0f);
}


TEST_CASE("Lights: a spot's pattern is thrown the right way up, and a profile about the light's axis")
{
	CardStage stage;
	if (!stage.pRenderer)
		return;
	Scene::LightComponent &light = stage.Light();
	light.lumens = 100'000.0f;
	light.range = 1000.0f;

	// Light through its upper left quarter alone.
	std::string quarter{"P5 4 4 255\n"};
	for (int row = 0; row < 4; ++row)
		for (int column = 0; column < 4; ++column)
			quarter += row < 2 && column < 2 ? '\xff' : '\0';
	stage.Put("base/textures/quarter-mask.pgm", quarter);
	light.type = Scene::LightType::Spot;
	light.outerConeAngle = 0.5f;
	light.innerConeAngle = 0.49f;
	light.pattern = "textures/quarter-mask.pgm";
	CHECK(stage.Lux(-0.6f, 0.6f) > 1000.0f);
	CHECK(stage.Lux(0.6f, 0.6f) == 0.0f);
	CHECK(stage.Lux(-0.6f, -0.6f) == 0.0f);

	// A fitting that shines within a right angle of its axis and nowhere else.
	std::string half{"P5 128 128 255\n"};
	half.append(128 * 64, '\xff');
	half.append(128 * 64, '\0');
	stage.Put("base/textures/half-mask.pgm", half);
	light = {};
	light.lumens = 100'000.0f;
	light.range = 1000.0f;
	light.profile = "textures/half-mask.pgm";
	CHECK(stage.Lux() == Approx(100'000.0 / (4.0 * std::numbers::pi * 9.0)).epsilon(0.02));
	stage.scene.Registry().get<Scene::WorldTransformComponent>(stage.lamp).matrix = glm::rotate(
	    glm::translate(glm::dmat4{1.0}, {0.0, 0.0, 4.0}), std::numbers::pi, {0.0, 1.0, 0.0});
	CHECK(stage.Lux() == 0.0f);
}
