#include <doctest/doctest.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <functional>
#include <memory>
#include <numbers>
#include <vector>

#include <glm/ext/matrix_transform.hpp>
#include <glm/glm.hpp>
#include <glm/gtc/packing.hpp>

#include <jettison/render/FarHills.h>
#include <jettison/scene/Terrain.h>

#include "Stage.h"

// far_hills.glsl compiled as C++, the source the lit programs run.
namespace Glsl
{
using namespace glm;
#include "far_hills.glsl"
} // namespace Glsl

using namespace Jettison;
using namespace Jettison::Render;
using doctest::Approx;

namespace
{
constexpr float kSunRadius = 0.00465f;

// A slope of one in twenty, not three degrees.
constexpr double kSunTangent = 0.05;

// Of the fields here: 12 km square about the origin, in squares of 32 m.
constexpr std::uint32_t kSide = 384;
constexpr double kCell = 32.0;


glm::dvec3 TowardsSun(double turn, double tangent = kSunTangent)
{
	return glm::normalize(glm::dvec3{std::cos(turn), tangent, std::sin(turn)});
}


std::shared_ptr<Geometry::TerrainRelief> Field(
    float highest, const std::function<double(double x, double z)> &height)
{
	auto relief = std::make_shared<Geometry::TerrainRelief>();
	relief->start = glm::dvec2{-0.5 * kSide * kCell};
	relief->cell = kCell;
	relief->columns = kSide;
	relief->rows = kSide;
	relief->highest = highest;
	for (std::uint32_t row = 0; row < kSide; ++row)
		for (std::uint32_t column = 0; column < kSide; ++column)
			relief->heights.push_back(
			    static_cast<float>(height(
			        relief->start.x + (column + 0.5) * kCell, relief->start.y + (row + 0.5) * kCell)));
	return relief;
}


// The height a shadow reaches at the square at the origin's lower side, and how far off its hill is, as
// the shaders read them from one map.
glm::dvec2 ShadowAt(const FarHills &hills, double x = 0.0, double z = 0.0)
{
	const std::array<glm::vec4, 2> placed = hills.Placed({}, {}, 0.0);
	const Geometry::TerrainRelief &relief = *hills.Relief();
	const auto column = static_cast<std::size_t>((x - relief.start.x) / relief.cell);
	const auto row = static_cast<std::size_t>((z - relief.start.y) / relief.cell);
	glm::u16vec2 texel{};
	std::memcpy(
	    &texel, hills.Texels().data() + ((row * relief.columns + column) * sizeof(texel)),
	    sizeof(texel));
	return {
	    glm::unpackHalf1x16(texel.x) * placed[1].x + placed[0].y,
	    glm::unpackHalf1x16(texel.y) * placed[1].y};
}


// A hill 450 m high and flat on top, a circle of 300 m, its middle 5 km from the origin some way.
std::shared_ptr<Geometry::TerrainRelief> Hill(double turn)
{
	return Field(
	    450.0f,
	    [turn](double x, double z)
	    {
		    return std::hypot(x - 5000.0 * std::cos(turn), z - 5000.0 * std::sin(turn)) < 300.0 ? 450.0
		                                                                                        : 0.0;
	    });
}


// How far from the camera a floor is looked at, and shades of it: a floor 6 km about, seen along -Z
// from 200 m up, and a tower on it 3 km off; the sun over the right shoulder, low.
class PlainStage : public Stage
{
  public:
	static constexpr double kUp = 200.0;
	static constexpr double kTowerAway = 3000.0;

	static RendererOptions Options(bool rays)
	{
		RendererOptions options = StageOptions();
		options.ambientOcclusion = false;
		options.paths = {
		    .rayShadows = rays, .rayOcclusion = false, .rayReflections = false, .softShadows = false};
		return options;
	}

	explicit PlainStage(bool rays) : Stage{Options(rays), kLoaded}
	{
		if (!pRenderer)
			return;
		if (rays && !pRenderer->Paths().rayShadows.enabled)
		{
			MESSAGE("Not run: " << pRenderer->Paths().rayShadows.why);
			pRenderer.reset();
			return;
		}
		pRenderer->SetFadeInSeconds(0.0f);
		pRenderer->SetDebugView(DebugView::SunShadow);
		scene.Registry().get<Scene::CameraComponent>(camera).position = {0.0, kUp, 0.0};
		PlaceBox(box, {0.0, -10.0, 0.0}, {6000.0, 10.0, 6000.0});
		PlaceBox(scene.Registry().create(), {0.0, 200.0, -kTowerAway - 50.0}, {50.0, 200.0, 50.0});
		sun = scene.Registry().create();
		scene.Registry().emplace<Scene::SunComponent>(sun);
		scene.Registry().emplace<Scene::PlacementComponent>(
		    sun, Scene::PlacementComponent{.radius = kDistance * kSunRadius});
		PlaceSun(kSunTangent);
	}

	void PlaceSun(double tangent)
	{
		scene.Registry().emplace_or_replace<Scene::WorldTransformComponent>(
		    sun, glm::translate(glm::dmat4{1.0}, TowardsSun(kTurn, tangent) * kDistance));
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

	// A ridge across the sun's way, from so far to the right of the view and 400 m broad.
	void Ridge(double x, float high)
	{
		entt::registry &registry = scene.Registry();
		if (ground == entt::null)
		{
			ground = registry.create();
			registry.emplace<Scene::TransformComponent>(ground);
		}
		registry.emplace_or_replace<Scene::TerrainComponent>(
		    ground, Geometry::TerrainIndex{},
		    Field(
		        high,
		        [&](double at, double) { return at > x && at < x + 400.0 ? double{high} : 0.0; }));
	}

	// The sun there is on the floor so far ahead, and on the tower so high.
	static int OnFloor(const TextureData &frame, double away)
	{
		return Channel(frame, frame.width / 4, Row(frame, 0.0, away), 0);
	}

	static int OnTower(const TextureData &frame, double height)
	{
		return Channel(frame, frame.width / 2, Row(frame, height, kTowerAway), 0);
	}

	static std::uint32_t Row(const TextureData &frame, double height, double away)
	{
		return static_cast<std::uint32_t>(frame.height * 0.5 + (kUp - height) * kFocal / away);
	}

	// Of 0.8 to the right and 0.6 behind.
	static constexpr double kTurn = 0.6435;
	static constexpr double kDistance = 1.0e11;

	entt::entity ground{entt::null};
	entt::entity sun{entt::null};
};
} // namespace


TEST_CASE("Far hills: a hill 5 km off throws its shadow as high as the sun is low, from every side")
{
	for (int step = 0; step < 24; ++step)
	{
		const double turn = step * std::numbers::pi / 12.0 + 0.03;
		CAPTURE(turn);
		FarHills hills;
		REQUIRE(hills.Step(Hill(turn), TowardsSun(turn)));

		// Its near side is 4,700 m away, to a square.
		const glm::dvec2 shadow = ShadowAt(hills);
		CHECK(shadow.x == Approx(450.0 - 4700.0 * kSunTangent).epsilon(0.02));
		CHECK(shadow.y == Approx(4700.0).epsilon(0.02));

		// A tower there is dark at its foot and lit at its top, and between them the hill's edge is
		// soft.
		const auto lit = [&](double height)
		{
			return Glsl::SunOverHill(
			    static_cast<float>(height - shadow.x), static_cast<float>(shadow.y), kSunRadius);
		};
		CHECK(lit(180.0) == 0.0f);
		CHECK(lit(250.0) == 1.0f);
		CHECK(lit(shadow.x + 10.0) > 0.6f);
		CHECK(lit(shadow.x + 10.0) < 0.95f);

		// Beside the shadow, half as far again as the hill is broad, there is none.
		const double beside = 450.0;
		CHECK(ShadowAt(hills, -beside * std::sin(turn), beside * std::cos(turn)).x < 0.0);
	}
}


TEST_CASE("Far hills: made a part at a time, the shadow keeps with the sun and ends as if made at once")
{
	constexpr double kTurn = 0.4;
	const auto relief = Hill(kTurn);
	FarHills hills;
	hills.Step(relief, TowardsSun(kTurn));

	// Two degrees a second at 60 frames, the sun going down.
	double tangent = kSunTangent;
	int layers = 0;
	std::array<glm::dvec2, FarHills::kLayers> kept{};
	kept[0] = kept[1] = ShadowAt(hills);
	double last = kept[0].x;
	for (int frame = 0; frame < 90; ++frame)
	{
		tangent -= 0.0003;
		if (const auto layer = hills.Step(relief, TowardsSun(kTurn, tangent)))
		{
			kept.at(*layer) = ShadowAt(hills);
			++layers;
		}
		const std::array<glm::vec4, 2> placed = hills.Placed({}, {}, 0.0);
		const auto newest = static_cast<std::size_t>(placed[1].z);
		const double height = glm::mix(kept.at(1 - newest).x, kept.at(newest).x, double{placed[1].w});

		// It moves some 1.4 m a frame, never back and never at a bound, and once going is where it
		// should be.
		CHECK(height - last > -0.5);
		CHECK(height - last < 4.0);
		if (frame > 45)
			CHECK(height == Approx(450.0 - 4700.0 * tangent).epsilon(0.03));
		last = height;
	}
	CHECK(layers >= 5);

	// It stops, and so does the work, on just what one made at once has.
	const glm::dvec3 rest = TowardsSun(kTurn, tangent);
	for (int frame = 0; frame < 100; ++frame)
		hills.Step(relief, rest);
	FarHills atOnce;
	atOnce.Step(relief, rest);
	CHECK(std::ranges::equal(hills.Texels(), atOnce.Texels()));
	for (int frame = 0; frame < 100; ++frame)
		CHECK(!hills.Step(relief, rest));
}


TEST_CASE(
    "Far hills: nothing is looked up under a high sun, within the other shadows' reach or with no "
    "terrain")
{
	const auto none = [](const FarHills &hills, const glm::dvec3 &camera, double reach)
	{ return hills.Placed({}, camera, reach)[0].w == 0.0f; };
	FarHills hills;
	CHECK(!hills.Step(nullptr, TowardsSun(0.0)));
	CHECK(none(hills, {}, 0.0));

	// A slope of 45 degrees and the sun at 60.
	const auto slopes =
	    Field(100.0f, [](double x, double) { return std::max(100.0 - std::abs(x), 0.0); });
	hills.Step(slopes, TowardsSun(0.0, 1.8));
	CHECK(none(hills, {}, 0.0));
	hills.Step(slopes, TowardsSun(0.0));
	CHECK(!none(hills, {}, 2000.0));
	CHECK(none(hills, {}, 12000.0));
	CHECK(!none(hills, {9000.0, 0.0, 0.0}, 12000.0));

	// With the sun overhead or under the horizon it holds.
	hills.Step(slopes, {0.0, 1.0, 0.0});
	CHECK(none(hills, {}, 0.0));
	hills.Step(slopes, glm::normalize(glm::dvec3{1.0, -0.1, 0.0}));
	CHECK(ShadowAt(hills, -3000.0).x == Approx(100.0).epsilon(0.2));
}


// By hand, in Release: what a frame's share takes of a field of 8 km, as the sun moves
// (docs/rendering.md, "Shadows of far hills").
TEST_CASE("Far hills benchmark" * doctest::skip())
{
	auto relief = std::make_shared<Geometry::TerrainRelief>();
	relief->cell = 16.0;
	relief->columns = relief->rows = Geometry::kMostReliefSide;
	relief->highest = 200.0f;
	for (std::uint32_t row = 0; row < relief->rows; ++row)
		for (std::uint32_t column = 0; column < relief->columns; ++column)
			relief->heights.push_back(
			    static_cast<float>(100.0 + 100.0 * std::sin(row * 0.11) * std::sin(column * 0.07)));
	FarHills hills;
	using Clock = std::chrono::steady_clock;
	const auto start = Clock::now();
	hills.Step(relief, TowardsSun(0.6));
	const std::chrono::duration<double, std::milli> whole = Clock::now() - start;
	std::vector<double> each;
	for (int frame = 0; frame < 1600; ++frame)
	{
		const glm::dvec3 sun = TowardsSun(0.6 + frame * 0.001);
		const auto before = Clock::now();
		hills.Step(relief, sun);
		each.push_back(std::chrono::duration<double, std::milli>(Clock::now() - before).count());
	}
	std::ranges::sort(each);
	MESSAGE(
	    "all at once " << whole.count() << " ms, a frame's share " << each[each.size() / 2]
	                   << " ms, at most " << each.back());
}


TEST_CASE(
    "Views: a far hill shades the plain and the tower on it, with no line where the other shadows end")
{
	for (const bool rays : {true, false})
	{
		CAPTURE(rays);
		PlainStage stage{rays};
		if (!stage.pRenderer)
			continue;
		stage.Frames(4);
		const TextureData open = stage.Shot();
		for (double away = 900.0; away < 4000.0; away *= 1.1)
			CHECK(PlainStage::OnFloor(open, away) == 255);

		// 4,800 m to the right, so 6 km off along the sun's way: its shadow is 150 m high before the
		// camera.
		stage.Ridge(4800.0, 450.0f);
		const TextureData shaded = stage.Shot();
		for (double away = 900.0; away < 4000.0; away *= 1.1)
		{
			CAPTURE(away);
			CHECK(PlainStage::OnFloor(shaded, away) == 0);
		}
		CHECK(PlainStage::OnTower(shaded, 80.0) == 0);
		CHECK(PlainStage::OnTower(shaded, 300.0) == 255);

		// One near by, which rays meet and the cascades hold as well: dark all along it, both sides of
		// where they give way.
		stage.Ridge(800.0, 450.0f);
		stage.PlaceBox(stage.scene.Registry().create(), {1000.0, 225.0, 0.0}, {200.0, 225.0, 6000.0});
		const TextureData near = stage.Shot();
		for (double away = 900.0; away < 4000.0; away *= 1.03)
		{
			CAPTURE(away);
			CHECK(PlainStage::OnFloor(near, away) == 0);
		}

		// The rays' part of it is all theirs: with the terrain gone what is near is as dark.
		stage.scene.Registry().destroy(stage.ground);
		const TextureData alone = stage.Shot();
		CHECK(PlainStage::OnFloor(alone, 900.0) == (rays ? 0 : 255));
		CHECK(PlainStage::OnFloor(alone, 3500.0) == 255);
	}
}


TEST_CASE("Views: as the sun sinks, a far hill's shadow comes over a place evenly and not at once")
{
	PlainStage stage{true};
	if (!stage.pRenderer)
		return;
	stage.Frames(4);
	stage.Ridge(4800.0, 450.0f);
	stage.PlaceSun(0.08);
	CHECK(PlainStage::OnFloor(stage.Shot(), 3000.0) == 255);

	// Some 200 m over the floor, once it has gone to the next map in 12 frames.
	stage.PlaceSun(kSunTangent);
	int between = 0;
	int last = 255;
	for (int frame = 0; frame < 40; ++frame)
	{
		const int lit = PlainStage::OnFloor(stage.Shot(), 3000.0);
		CHECK(lit <= last);
		between += lit > 0 && lit < 255;
		last = lit;
	}
	CHECK(last == 0);
	CHECK(between >= 10);
}
