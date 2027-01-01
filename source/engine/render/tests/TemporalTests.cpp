#include <jettison/render/Temporal.h>

#include <doctest/doctest.h>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <numbers>
#include <set>
#include <utility>
#include <vector>

#include <glm/ext/matrix_transform.hpp>
#include <glm/glm.hpp>
#include <glm/gtc/color_space.hpp>
#include <glm/gtc/packing.hpp>

#include <jettison/animation/RigLoader.h>
#include <jettison/render/IRenderer.h>
#include <jettison/render/Texture.h>
#include <jettison/scene/Components.h>
#include <jettison/scene/Scene.h>
#include <jettison/scene/SceneSystems.h>

#include "Stage.h"

// temporal.glsl compiled as C++, the source the passes run: it is written in the subset of GLSL that
// GLM accepts.
namespace Glsl
{
using namespace glm;
#include "temporal.glsl"
} // namespace Glsl

using namespace Jettison;
using namespace Jettison::Render;

namespace
{
constexpr glm::dvec2 kViewport{1920.0, 1080.0};


// Where a point of the frame lands on the screen, in pixels, in double precision throughout.
glm::dvec2 PixelOf(const CameraView &camera, const glm::dvec3 &point)
{
	const glm::dvec3 view = glm::conjugate(camera.orientation) * (point - camera.position);
	const double focal = 1.0 / TanHalfFov(camera);
	return (glm::dvec2{focal * kViewport.y / kViewport.x * view.x, -focal * view.y} / -view.z * 0.5 +
	        0.5) *
	       kViewport;
}


// The motion the prepass writes for a surface that was at one point last frame and is at another now,
// as the renderer gives the shader its arguments.
glm::vec4 Motion(
    const CameraView &last, const CameraView &now, const glm::dvec3 &lastPoint, const glm::dvec3 &point)
{
	const auto aspect = static_cast<float>(kViewport.x / kViewport.y);
	const glm::mat4 projection = ReversedInfinitePerspective(now.verticalFov, aspect, now.nearPlane);
	const double depth = -(glm::conjugate(now.orientation) * (point - now.position)).z;
	return Glsl::MotionOf(
	    PixelOf(now, point), static_cast<float>(now.nearPlane / depth), kViewport,
	    {projection[0][0], projection[1][1]}, now.nearPlane,
	    glm::mat3{glm::transpose(RenderViewMatrix(now))},
	    ToRenderSpace(lastPoint, last.position) - ToRenderSpace(point, now.position),
	    ReversedInfinitePerspective(last.verticalFov, aspect, last.nearPlane) * RenderViewMatrix(last),
	    kWholeHistory);
}


// The movement the motion debug view shows at a pixel, in pixels, by its scale: a half is still, and an
// eighth is a pixel; the screenshot is encoded sRGB.
glm::dvec2 MotionShown(const TextureData &frame, std::uint32_t x, std::uint32_t y)
{
	const auto pixels = [&](std::size_t channel)
	{
		const float encoded = static_cast<float>(Channel(frame, x, y, channel)) / 255.0f;
		return (glm::convertSRGBToLinear(glm::vec3{encoded}).x - 0.5) * 8.0;
	};
	return {pixels(0), pixels(1)};
}


// The brightest pixel of those a test takes.
int Brightest(const TextureData &frame, const std::function<bool(std::uint32_t, std::uint32_t)> &taken)
{
	int most = 0;
	for (std::uint32_t y = 0; y < frame.height; ++y)
		for (std::uint32_t x = 0; x < frame.width; ++x)
			if (taken(x, y))
				most = std::max(most, Channel(frame, x, y, 0));
	return most;
}


// How many pixels are at least that bright.
int CountBright(const TextureData &frame, int least)
{
	int count = 0;
	for (std::uint32_t y = 0; y < frame.height; ++y)
		for (std::uint32_t x = 0; x < frame.width; ++x)
			count += Channel(frame, x, y, 0) >= least ? 1 : 0;
	return count;
}


// One spark, four pixels across, that goes ten a frame to the right.
entt::entity AddSpark(entt::registry &registry)
{
	const entt::entity spark = registry.create();
	registry.emplace<Scene::WorldTransformComponent>(spark).matrix = glm::rotate(
	    glm::translate(glm::dmat4{1.0}, {-4.0, 0.0, 0.0}), -std::numbers::pi / 2.0, {0.0, 1.0, 0.0});
	auto &emitter = registry.emplace<Scene::ParticleEmitterComponent>(spark);
	emitter.rate = 0.0f;
	emitter.burst = 1;
	emitter.lifetime = 10.0f;
	emitter.speed = 8.9f;
	emitter.size = glm::vec2{0.06f};
	emitter.color = {1.0f, 1.0f, 1.0f, 20'000.0f};
	emitter.colorEnd = emitter.color;
	emitter.capacity = 1;
	return spark;
}
} // namespace


TEST_CASE("Temporal: the jitter is spread over the pixel, about its middle, and repeats")
{
	const auto phases = static_cast<std::uint32_t>(Glsl::kTemporalPhases);
	glm::vec2 sum{0.0f};
	std::set<std::pair<int, int>> quarters;
	for (std::uint32_t index = 0; index < phases; ++index)
	{
		const glm::vec2 jitter = TemporalJitter(index);
		CHECK(std::max(std::abs(jitter.x), std::abs(jitter.y)) <= 0.5f);
		CHECK(TemporalJitter(index + phases) == jitter);
		quarters.insert({jitter.x < 0.0f, jitter.y < 0.0f});
		sum += jitter;
	}
	CHECK(glm::length(sum / static_cast<float>(phases)) < 0.1f);
	CHECK(quarters.size() == 4);

	// A point drawn under the jittered projection lands that many pixels off.
	const glm::mat4 projection = ReversedInfinitePerspective(1.0f, 16.0f / 9.0f, 0.1f);
	const glm::vec2 jitter{0.25f, -0.375f};
	const glm::mat4 moved = Jittered(projection, jitter, kViewport);
	for (const glm::vec4 point :
	     {glm::vec4{1.0f, 2.0f, -5.0f, 1.0f}, glm::vec4{-300.0f, 90.0f, -4e5f, 1.0f}})
	{
		const glm::vec4 a = projection * point;
		const glm::vec4 b = moved * point;
		const glm::vec2 offset =
		    (glm::vec2{b} / b.w - glm::vec2{a} / a.w) * 0.5f * glm::vec2{kViewport};
		CHECK(offset.x == doctest::Approx(jitter.x).epsilon(1e-2));
		CHECK(offset.y == doctest::Approx(jitter.y).epsilon(1e-2));
		CHECK(b.z / b.w == a.z / a.w);
	}
}


TEST_CASE("Temporal: a surface's motion is right to a hundredth of a pixel, near and far")
{
	// A camera that turns, in a system a hundred and fifty million kilometres across, where a float is
	// kilometres wide.
	const glm::dvec3 origin{1.1e11, -4.0e9, 9.0e10};
	const CameraView last{
	    .position = origin, .orientation = OrientationFromAngles(0.1, 0.0, 0.7), .nearPlane = 0.1f};
	CameraView now = last;
	now.position += glm::dvec3{0.4, -0.1, 0.2};
	now.orientation = OrientationFromAngles(0.103, 0.001, 0.692);
	for (const double distance : {0.6, 12.0, 3000.0, 8.0e5, 4.0e8})
	{
		for (const glm::dvec2 across :
		     {glm::dvec2{0.0, 0.0}, glm::dvec2{0.6, -0.3}, glm::dvec2{-0.7, 0.35}})
		{
			CAPTURE(distance);
			const glm::dvec3 point =
			    now.position + now.orientation * (distance * glm::dvec3{across, -1.0});
			const glm::dvec3 lastPoint = point - glm::dvec3{0.02, 0.01, -0.03} * distance;
			const glm::vec4 motion = Motion(last, now, lastPoint, point);
			const glm::dvec2 expected = PixelOf(now, point) - PixelOf(last, lastPoint);
			CHECK(glm::length(glm::dvec2{motion} - expected) < 0.01);
			CHECK(motion.w == kWholeHistory);

			// What stands still while the camera does has none at all, so its history is read as it is.
			CHECK(glm::vec2{Motion(now, now, point, point)} == glm::vec2{0.0f});
		}
	}

	// What was behind the camera has no history.
	const glm::dvec3 ahead = now.position + now.orientation * glm::dvec3{0.0, 0.0, -2.0};
	const glm::dvec3 behind = last.position + last.orientation * glm::dvec3{0.0, 0.0, 2.0};
	CHECK(Motion(last, now, behind, ahead) == glm::vec4{0.0f});
}


TEST_CASE(
    "Temporal: what a mirror shows moves as its image does, and a glint on a glass is told from a star")
{
	// A flat floor: the image of a thing over it is as far under it, and stands still with it.
	const CameraView last{
	    .position = {0.3, 1.7, 0.0},
	    .orientation = OrientationFromAngles(-0.5, 0.0, 0.1),
	    .nearPlane = 0.1f};
	CameraView now = last;
	now.position += glm::dvec3{0.05, 0.01, -0.03};
	now.orientation = OrientationFromAngles(-0.497, 0.0, 0.104);
	const auto aspect = static_cast<float>(kViewport.x / kViewport.y);
	const glm::mat4 projection = ReversedInfinitePerspective(now.verticalFov, aspect, now.nearPlane);
	for (const glm::dvec3 image :
	     {glm::dvec3{0.2, -1.1, -4.0}, glm::dvec3{-1.0, -0.2, -3.0}, glm::dvec3{8.0, -40.0, -90.0}})
	{
		const glm::dvec3 way = image - now.position;
		const glm::dvec3 floor = now.position - way * (now.position.y / way.y);
		const double depth = -(glm::conjugate(now.orientation) * (floor - now.position)).z;
		const glm::vec4 motion = Glsl::MirroredMotionOf(
		    PixelOf(now, image), static_cast<float>(now.nearPlane / depth),
		    Motion(last, now, floor, floor), static_cast<float>(glm::length(image - floor)), kViewport,
		    {projection[0][0], projection[1][1]}, now.nearPlane,
		    glm::mat3{glm::transpose(RenderViewMatrix(now))},
		    ReversedInfinitePerspective(last.verticalFov, aspect, last.nearPlane) *
		        RenderViewMatrix(last));
		CHECK(glm::length(glm::dvec2{motion} - (PixelOf(now, image) - PixelOf(last, image))) < 0.02);
	}

	// The mirror equation of a ball of a radius: 1 / image = 1 / thing + 2 / radius.
	const float pixelAngle = 0.001f;
	const float away = 5.0f;
	const float radius = 0.7f;
	CHECK(
	    Glsl::MirroredBehind(3.0f, away, pixelAngle, away * pixelAngle / radius) ==
	    doctest::Approx(1.0f / (1.0f / 3.0f + 2.0f / radius)));
	CHECK(Glsl::MirroredBehind(3.0f, away, pixelAngle, 0.0f) == doctest::Approx(3.0f));

	// The alpha a star is drawn with, behind a glass that lays little over it, and a glint's.
	const glm::vec3 star{2.0f, 2.0f, 1.5f};
	const glm::vec3 sheen{0.02f, 0.02f, 0.03f};
	const glm::vec3 glint{40.0f, 40.0f, 38.0f};
	CHECK_FALSE(Glsl::MostlyLaid(1.0f, star));
	CHECK_FALSE(Glsl::MostlyLaid(1.0f + Glsl::LaidOver(sheen), star + sheen));
	CHECK(Glsl::MostlyLaid(1.0f + Glsl::LaidOver(glint), star + glint));

	// And a spark's, which no light merely laid comes to.
	CHECK(Glsl::MostlyPassing(1.0f + Glsl::PassingLight(glint), star + glint));
	CHECK_FALSE(Glsl::MostlyPassing(1.0f + Glsl::LaidOver(glint), star + glint));
}


TEST_CASE("Temporal: the camera jumps where it is put, not where what it rides carries it")
{
	CameraView last;
	last.position = {5.0e9, 0.0, 0.0};
	last.frameOrigin = {5.0e9, 0.0, 40.0};
	CameraView now = last;
	CHECK_FALSE(CameraJumped(last, now));

	// A ship at eight kilometres a second, at a slow sixty frames.
	now.position.x += 8.0e3;
	now.frameOrigin.x += 8.0e3;
	CHECK_FALSE(CameraJumped(last, now));

	// Another platform taken as the origin.
	now = last;
	now.frameOrigin = {0.0, 0.0, 0.0};
	CHECK_FALSE(CameraJumped(last, now));

	now.position.x += 2.0 * kCutDistance;
	CHECK(CameraJumped(last, now));
}


TEST_CASE("Temporal: a camera leaps where it is put, not where it speeds up, stalls or changes vehicle")
{
	constexpr double kSeconds = 1.0 / 60.0;
	CameraView last;
	last.position = {5.0e9, 0.0, 0.0};
	last.frameOrigin = {5.0e9, 0.0, 40.0};
	const auto leapt = [&](double before, double after, double seconds, const glm::dvec3 &origin)
	{
		CameraView now = last;
		now.position.x += before * kSeconds;
		CameraView next = now;
		next.position.x += after * seconds;
		next.frameOrigin += origin;
		return CameraLeapt(StepBetween(last, now, kSeconds), StepBetween(now, next, seconds));
	};
	const glm::dvec3 none{0.0};
	CHECK_FALSE(leapt(0.0, 0.0, kSeconds, none));

	// At 300 m/s, over a frame that takes half a second, and as the engine lights.
	CHECK_FALSE(leapt(300.0, 300.0, kSeconds, none));
	CHECK_FALSE(leapt(300.0, 300.0, 0.5, none));
	CHECK_FALSE(leapt(300.0, 310.0, kSeconds, none));

	// Another platform taken as the origin, and its going at eight kilometres a second from one frame
	// to the next where the camera rides it.
	CHECK_FALSE(leapt(0.0, 0.0, kSeconds, {0.0, 70.0, 0.0}));
	CHECK_FALSE(leapt(0.0, 8.0e3, kSeconds, {8.0e3 * kSeconds, 0.0, 0.0}));

	// Three metres to the other side of a door, stood still or at a run.
	CHECK(leapt(0.0, 3.0 / kSeconds, kSeconds, none));
	CHECK(leapt(6.0, -3.0 / kSeconds, kSeconds, none));

	// A view is cut by it in the frame it leaps, and not in those it stands or goes on in.
	std::optional<CameraStep> step;
	CameraView now = last;
	CHECK_FALSE(ViewCut(step, last, now, kSeconds));
	now.position.x += 3.0;
	CHECK_FALSE(PictureCut(last, now, kSeconds));
	CHECK(ViewCut(step, last, now, kSeconds));
	CHECK_FALSE(ViewCut(step, now, now, kSeconds));
	CHECK_FALSE(ViewCut(step, now, now, kSeconds));
}


TEST_CASE("Temporal: a camera is cut to another view, and not turned to it, by how fast it is")
{
	constexpr double kSampleSeconds = 1.0 / 60.0 / 32.0;
	CameraView last;
	last.position = {1.0e9, 0.0, 0.0};
	const auto turned = [&](double radians)
	{
		CameraView now = last;
		now.orientation = glm::angleAxis(radians, glm::dvec3{0.0, 1.0, 0.0}) * last.orientation;
		return CameraCut(last, now, kSampleSeconds);
	};
	CHECK_FALSE(turned(0.0));

	// A whip pan of a quarter turn in a seventh of a second, and a cut to the side or right round.
	CHECK_FALSE(turned(11.0 * kSampleSeconds));
	CHECK(turned(0.05));
	CHECK(turned(-1.5));
	CHECK(turned(3.1));

	// The same view told of by the opposite quaternion.
	CameraView opposite = last;
	opposite.orientation = -last.orientation;
	CHECK_FALSE(CameraCut(last, opposite, kSampleSeconds));
	CameraView far = last;
	far.position.x += 2.0 * kCutDistance;
	CHECK(CameraCut(last, far, kSampleSeconds));
}


TEST_CASE("Temporal: what a cut or a change of view moves over the screen is no motion to blur by")
{
	constexpr double kSeconds = 1.0 / 60.0;
	CameraView last;
	CHECK_FALSE(PictureCut(last, last, kSeconds));
	const auto cut = [&](const auto &change)
	{
		CameraView now = last;
		change(now);
		return PictureCut(last, now, kSeconds);
	};

	// A vehicle at 300 m/s, and a chase view 12 m behind it changed for its cockpit's; a sequence
	// blended to over half a second, one that takes the camera at once, and one that cuts.
	CHECK_FALSE(cut([](CameraView &now) { now.position.x += 300.0 * kSeconds; }));
	CHECK(cut([](CameraView &now) { now.position.x += 12.0; }));
	CHECK_FALSE(cut([](CameraView &now) { now.staged = 0.07f; }));
	CHECK(cut([](CameraView &now) { now.staged = 1.0f; }));
	CHECK(cut([](CameraView &now) { now.cut = true; }));
	CHECK(
	    cut([](CameraView &now) { now.orientation = glm::angleAxis(1.0, glm::dvec3{0.0, 1.0, 0.0}); }));
}


TEST_CASE("Temporal: a line a pixel wide is thin, and the edge or the middle of a surface is not")
{
	const auto thin = [](const char (&rows)[10])
	{
		const auto at = [&](int index) { return rows[index] == '#' ? 1.0f : 0.0f; };
		return Glsl::IsThin(at(0), at(1), at(2), at(3), at(4), at(5), at(6), at(7), at(8), 1.0f);
	};
	CHECK(thin(".#..#..#."));
	CHECK(thin("...###..."));
	CHECK(thin("#...#...#"));
	CHECK(thin("....#...."));
	CHECK_FALSE(thin("##.##.##."));
	CHECK_FALSE(thin("###......"));
	CHECK_FALSE(thin(".##.##..."));

	// Nor is a slope, which has as much on either side.
	CHECK_FALSE(Glsl::IsThin(0.0f, 0.5f, 1.0f, 0.0f, 0.5f, 1.0f, 0.0f, 0.5f, 1.0f, 1.0f));

	// Nor is anything in what is all but even.
	CHECK_FALSE(Glsl::IsThin(0, 0, 0, 0, 0.01f, 0, 0, 0, 0, 0.01f));
}


TEST_CASE("Temporal: a history's age and hold come back from a half float, and it is kept to its box")
{
	const auto stored = [](float value) { return glm::unpackHalf1x16(glm::packHalf1x16(value)); };
	for (const float age : {0.0f, 1.0f, 7.0f, Glsl::kMovingFrames, Glsl::kStillFrames})
		for (const bool painted : {false, true})
		{
			CHECK(Glsl::HistoryAge(stored(Glsl::PackHistory(age, 1.0f, painted))) == age);
			CHECK(Glsl::HistoryPainted(stored(Glsl::PackHistory(age, 1.0f, painted))) == painted);
			CHECK(Glsl::HistoryHold(stored(Glsl::PackHistory(age, 0.0f, painted))) == 0.0f);
			CHECK(Glsl::HistoryHold(stored(Glsl::PackHistory(age, 1.0f, painted))) > 0.8f);
		}

	const glm::vec3 centre{0.5f, 0.1f, -0.1f};
	const glm::vec3 half{0.1f, 0.05f, 0.02f};
	const glm::vec3 inside = centre + half * 0.5f;
	CHECK(Glsl::ClipToBox(inside, centre, half) == inside);
	const glm::vec3 clipped =
	    Glsl::ClipToBox(centre + half * glm::vec3{8.0f, 2.0f, -4.0f}, centre, half);
	const glm::vec3 share = glm::abs(clipped - centre) / half;
	CHECK(std::max({share.x, share.y, share.z}) == doctest::Approx(1.0f).epsilon(1e-3));

	const glm::vec3 colour{12.0f, 0.3f, 2.0f};
	const glm::vec3 back = Glsl::FromLumaChroma(Glsl::LumaChroma(Glsl::Compressed(colour, 0.8f)));
	CHECK(glm::length(Glsl::Expanded(back, 0.8f) - colour) < 0.01f);
	for (const float compressed : {0.1f, 1.0f})
	{
		const glm::vec3 sun{Glsl::kMostRadiance};
		CHECK(
		    Glsl::Expanded(Glsl::Compressed(sun, compressed), compressed).x ==
		    doctest::Approx(sun.x).epsilon(0.02));
	}
}


TEST_CASE(
    "Temporal: what is brighter than the display shows is averaged as light, and the rest as shown")
{
	const auto averaged = [](float bright, float share)
	{
		const float compressed = Glsl::CompressionShare(bright);
		return Glsl::Expanded(Glsl::Compressed(glm::vec3{bright}, compressed) * share, compressed).x;
	};
	CHECK(averaged(30000.0f, 0.9f) > 0.75f * 30000.0f);
	CHECK(averaged(10.0f, 0.5f) < 1.0f);
	CHECK(Glsl::CompressionShare(0.5f) == doctest::Approx(1.0f).epsilon(0.001));
}


TEST_CASE(
    "Temporal: three depths across a surface are level, however steep, and a strut before it is not")
{
	CHECK(Glsl::IsLevel(0.01f, 0.01f, 0.01f));
	CHECK(Glsl::IsLevel(0.005f, 0.01f, 0.015f));
	CHECK_FALSE(Glsl::IsLevel(0.01f, 0.012f, 0.01f));
	CHECK_FALSE(Glsl::IsLevel(0.0f, 0.0f, 0.0f));
}


TEST_CASE("Temporal: where a thing was on the screen holds all of it, and no more than the screen")
{
	const CameraView camera{.orientation = OrientationFromAngles(0.2, 0.0, 0.7), .nearPlane = 0.1f};
	const glm::vec2 viewport{kViewport};
	const glm::mat4 projection =
	    ReversedInfinitePerspective(camera.verticalFov, viewport.x / viewport.y, camera.nearPlane);
	const auto bounds = [&](const glm::dvec3 &view, double radius)
	{ return ScreenBounds(camera, projection, camera.orientation * view, radius, viewport); };
	const glm::dvec3 centre{1.0, -0.5, -6.0};
	const glm::vec4 on = bounds(centre, 0.8);
	for (const glm::dvec3 way :
	     {glm::dvec3{1.0, 0.0, 0.0}, glm::dvec3{-0.6, 0.0, 0.8}, glm::dvec3{0.0, -0.8, 0.6},
	      glm::dvec3{0.0, 1.0, 0.0}})
	{
		const glm::dvec2 at = PixelOf(camera, camera.orientation * (centre + way * 0.8));
		CHECK(at.x >= on.x);
		CHECK(at.x <= on.z);
		CHECK(at.y >= on.y);
		CHECK(at.y <= on.w);
	}
	CHECK(on.z - on.x < 500.0f);
	CHECK(bounds({0.0, 0.0, -0.5}, 1.0) == glm::vec4{0.0f, 0.0f, viewport});
	CHECK(bounds({0.0, 0.0, 9.0}, 1.0) == glm::vec4{0.0f});
	const glm::vec4 off = bounds({90.0, 0.0, -6.0}, 1.0);
	CHECK(off.x == off.z);
}


TEST_CASE("Temporal: where a box is on the screen is by its edges, those that go behind the camera too")
{
	const CameraView camera{.orientation = OrientationFromAngles(0.0, 0.0, 0.0), .nearPlane = 0.1f};
	const glm::vec2 viewport{kViewport};
	const glm::mat4 projection =
	    ReversedInfinitePerspective(camera.verticalFov, viewport.x / viewport.y, camera.nearPlane);
	const auto bounds = [&](const glm::vec3 &centre, const glm::vec3 &half)
	{ return ScreenBounds(projection, centre, half, viewport); };

	// One before the camera is between the pixels of its nearest corners.
	const glm::vec4 before = bounds({0.0f, 0.0f, -6.0f}, {1.0f, 0.5f, 1.0f});
	const glm::dvec2 corner = PixelOf(camera, {-1.0, -0.5, -5.0});
	const glm::dvec2 opposite = PixelOf(camera, {1.0, 0.5, -5.0});
	CHECK(before.x == doctest::Approx(std::min(corner.x, opposite.x)));
	CHECK(before.y == doctest::Approx(std::min(corner.y, opposite.y)));
	CHECK(before.z == doctest::Approx(std::max(corner.x, opposite.x)));
	CHECK(before.w == doctest::Approx(std::max(corner.y, opposite.y)));

	// A lake that the camera stands over goes to three of the screen's edges, and no further up than
	// its far shore.
	const glm::vec4 lake = bounds({0.0f, -2.0f, 0.0f}, {50.0f, 0.01f, 40.0f});
	CHECK(lake.x == 0.0f);
	CHECK(lake.z == viewport.x);
	CHECK(lake.w == viewport.y);
	CHECK(lake.y == doctest::Approx(PixelOf(camera, {0.0, -1.99, -40.0}).y));

	// And one behind it is nowhere.
	CHECK(bounds({0.0f, -2.0f, 60.0f}, {50.0f, 0.01f, 40.0f}) == glm::vec4{0.0f});
}


TEST_CASE("Temporal: a still scene's edges settle into steps between what they divide")
{
	Stage stage;
	if (!stage.pRenderer)
		return;

	// Turned a little about the way the camera looks, so its edges cross the pixels.
	stage.scene.Registry().get<Scene::WorldTransformComponent>(stage.box).matrix =
	    glm::rotate(glm::dmat4{1.0}, 0.2, {0.0, 0.0, 1.0});
	const TextureData first = stage.Shot(0.0);
	stage.Frames(Stage::kSettled);
	const TextureData settled = stage.Shot();
	const TextureData next = stage.Shot();
	CHECK(Difference(first, next) > 30);
	CHECK(Difference(settled, next) <= 6);
}


TEST_CASE(
    "Temporal: a moving box's motion is its own, to a small part of a pixel, and the sky's is none")
{
	Stage stage;
	if (!stage.pRenderer)
		return;
	stage.pRenderer->SetDebugView(DebugView::Motion);

	const double across = 0.04;
	auto &transform = stage.scene.Registry().get<Scene::WorldTransformComponent>(stage.box);
	transform.matrix = glm::translate(glm::dmat4{1.0}, {across, across / 2.0, 0.0});
	const TextureData frame = stage.Shot();
	const double pixelsPerMetre = Stage::kFocal / Stage::kFaceDistance;
	const glm::dvec2 shown = MotionShown(frame, frame.width / 2, frame.height / 2);
	CHECK(std::abs(shown.x - across * pixelsPerMetre) < 0.05);
	CHECK(std::abs(shown.y + across / 2.0 * pixelsPerMetre) < 0.05);
	CHECK(glm::length(MotionShown(frame, 2, 2)) < 0.05);
}


TEST_CASE("Temporal: what is blended over a surface moves as itself, a fringe, a glass and an outline")
{
	Stage stage{StageOptions(), Stage::kLoaded};
	if (!stage.pRenderer)
		return;
	stage.pRenderer->SetDebugView(DebugView::Motion);
	stage.pRenderer->SetFadeInSeconds(0.0f);
	entt::registry &registry = stage.scene.Registry();
	auto &transform = registry.get<Scene::WorldTransformComponent>(stage.box);
	const auto place = [&](double x, double distance, double half)
	{
		transform.matrix = glm::scale(
		    glm::translate(glm::dmat4{1.0}, {x, 0.0, Stage::kCameraDistance - distance}),
		    glm::dvec3{half});
	};
	const auto shownAs = [&](const char *parameters)
	{
		stage.Put(
		    "base/materials/over.material.yaml",
		    std::string{"version: 1\nprogram: mesh\nparameters:\n"} + parameters);
		registry.get<Scene::MeshComponent>(stage.box).material = "materials/over.material.yaml";
		const double half = 0.3;
		const double face = 1.5;
		const double across = 0.006;
		place(0.0, face + half, half);
		stage.Frames(Stage::kSettled);
		place(across, face + half, half);
		const TextureData frame = stage.Shot();
		const glm::dvec2 shown = MotionShown(frame, frame.width / 2, frame.height / 2);
		CHECK(std::abs(shown.x - across * Stage::kFocal / face) < 0.05);
		CHECK(std::abs(shown.y) < 0.05);
	};
	SUBCASE("a fringe")
	{
		// Half covered, by soft coverage, and near enough for a fringe to be drawn (alpha_test.glsl).
		shownAs(
		    "  - {name: baseColor, value: [0.5, 0.5, 0.5, 0.5]}\n"
		    "  - {name: alphaTest, value: [0.33, 1, 0, 0]}\n");
	}
	SUBCASE("a glass")
	{
		shownAs("  - {name: transmission, value: [1, 0, 0, 0]}\n");
	}
	SUBCASE("an outline")
	{
		registry.emplace<Scene::OutlineComponent>(
		    stage.box, Scene::OutlineComponent{.style = Scene::OutlineStyle::Targeted});
		const double distance = 40.0;
		const double across = 0.15;
		place(0.0, distance, 1.0);
		stage.Frames(Stage::kSettled);
		place(across, distance, 1.0);
		const TextureData frame = stage.Shot();
		const double pixelsPerMetre = Stage::kFocal / distance;
		const auto beside = static_cast<std::uint32_t>(frame.width * 0.5 + 1.15 * pixelsPerMetre + 5.0);
		CHECK(std::abs(MotionShown(frame, beside, frame.height / 2).x - across * pixelsPerMetre) < 0.1);
	}
}


TEST_CASE("Temporal: a light far brighter than white keeps all its light, up to its edge")
{
	Stage stage;
	if (!stage.pRenderer)
		return;

	// As bright in the frame as the sun's disc, at an exposure that shows it ten times as bright as the
	// scene's own does; and then at one that shows it as the plain material's is by another.
	const float brighter = 2000.0f;
	const float shown = 0.2f;
	stage.Put(
	    "base/materials/sun.material.yaml", "version: 1\nprogram: mesh\nparameters:\n"
	                                        "  - {name: baseColor, value: [0, 0, 0, 1]}\n"
	                                        "  - {name: emissive, value: [1, 1, 1, 2.0e6]}\n");
	entt::registry &registry = stage.scene.Registry();
	registry.get<Scene::WorldTransformComponent>(stage.box).matrix =
	    glm::rotate(glm::dmat4{1.0}, 0.2, {0.0, 0.0, 1.0});
	const auto middle = [](const TextureData &frame)
	{ return Channel(frame, frame.width / 2, frame.height / 2, 0); };
	stage.pRenderer->SetExposure(ExposureShowing(shown), 1.0f);
	const int whole = middle(stage.Shot());
	stage.pRenderer->SetExposure(ExposureShowing(shown / 2.0f), 1.0f);
	const int half = middle(stage.Shot());

	registry.get<Scene::MeshComponent>(stage.box).material = "materials/sun.material.yaml";
	stage.pRenderer->SetExposure(ExposureShowing(10.0f), 1.0f);
	stage.Frames(Stage::kSettled);
	stage.pRenderer->SetExposure(ExposureShowing(shown / brighter), 1.0f);
	const TextureData frame = stage.Shot();
	CHECK(std::abs(middle(frame) - whole) <= 1);

	// Its edge is where it is half covered, so what is at least half as bright is as large as the box.
	const double side = 2.0 * Stage::kFocal / Stage::kFaceDistance;
	CHECK(CountBright(frame, half) == doctest::Approx(side * side).epsilon(0.01));
}


TEST_CASE("Temporal: a spark is as bright as the frame has it, and leaves nothing behind it")
{
	Stage stage{StageOptions(), Stage::kLoaded};
	if (!stage.pRenderer)
		return;
	entt::registry &registry = stage.scene.Registry();
	auto &transform = registry.get<Scene::WorldTransformComponent>(stage.box);
	SUBCASE("before the sky")
	{
		registry.emplace<Scene::HiddenComponent>(stage.box);
	}
	SUBCASE("behind a pane")
	{
		// Which what is behind it has to be drawn before, and so before the frame is averaged.
		stage.Put(
		    "base/materials/pane.material.yaml", "version: 1\nprogram: mesh\nparameters:\n"
		                                         "  - {name: baseColor, value: [0, 0, 0, 0.1]}\n"
		                                         "  - {name: alphaBlend, value: [1, 0, 0, 0]}\n");
		registry.get<Scene::MeshComponent>(stage.box).material = "materials/pane.material.yaml";
		transform.matrix =
		    glm::scale(glm::translate(glm::dmat4{1.0}, {0.0, 0.0, 2.0}), {3.0, 3.0, 0.01});
	}
	stage.Frames(Stage::kSettled);

	AddSpark(registry);
	stage.Frames(20);
	const TextureData moving = stage.Shot();

	// The clock held, the frame is of this moment alone.
	const TextureData held = stage.Shot(0.0);
	const int bright = 128;
	REQUIRE(CountBright(held, bright) > 4);
	CHECK(CountBright(moving, bright) >= CountBright(held, bright) * 3 / 4);
	const auto away = [&](std::uint32_t x, std::uint32_t y)
	{
		for (std::uint32_t nearY = std::max(y, 2u) - 2; nearY < std::min(y + 3, held.height); ++nearY)
			for (std::uint32_t nearX = std::max(x, 2u) - 2; nearX < std::min(x + 3, held.width);
			     ++nearX)
				if (Channel(held, nearX, nearY, 0) > 2)
					return false;
		return true;
	};
	CHECK(Brightest(moving, away) <= 2);
}


TEST_CASE("Temporal: a spark leaves the edges it passes over as smooth as they were")
{
	// The same frames with it and without, and the last of them of its own moment alone.
	const auto draw = [](bool sparks, TextureData &moving, TextureData &held)
	{
		Stage stage{StageOptions(), Stage::kLoaded};
		if (!stage.pRenderer)
			return false;
		entt::registry &registry = stage.scene.Registry();
		registry.get<Scene::WorldTransformComponent>(stage.box).matrix =
		    glm::rotate(glm::dmat4{1.0}, 0.2, {0.0, 0.0, 1.0});
		stage.Frames(Stage::kSettled);
		if (sparks)
			AddSpark(registry);
		stage.Frames(24);
		moving = stage.Shot();
		held = stage.Shot(0.0);
		return true;
	};
	TextureData smooth;
	TextureData bare;
	TextureData moving;
	TextureData held;
	if (!draw(false, smooth, bare) || !draw(true, moving, held))
		return;
	int left = 0;
	for (std::uint32_t y = 2; y < held.height - 2; ++y)
		for (std::uint32_t x = 2; x < held.width - 2; ++x)
		{
			bool lit = false;
			for (std::uint32_t nearY = y - 2; nearY <= y + 2; ++nearY)
				for (std::uint32_t nearX = x - 2; nearX <= x + 2; ++nearX)
					lit = lit || Channel(held, nearX, nearY, 0) > Channel(bare, nearX, nearY, 0) + 1;
			if (!lit)
				left = std::max(left, std::abs(Channel(moving, x, y, 0) - Channel(smooth, x, y, 0)));
		}
	CHECK(left <= 1);
}


TEST_CASE("Temporal: a thin thing no longer drawn is gone at once, and one the samples miss is not")
{
	Stage stage{StageOptions(), Stage::kLoaded};
	if (!stage.pRenderer)
		return;

	// Upright bars a third of a pixel wide, which most frames' samples miss, and deep enough to be
	// drawn (TooSmallToSee). The outer two are hidden, and the one between them stands.
	entt::registry &registry = stage.scene.Registry();
	const double pixel = Stage::kCameraDistance / Stage::kFocal;
	const auto bar = [&](double x)
	{ return glm::scale(glm::translate(glm::dmat4{1.0}, {x, 0.0, 0.0}), {pixel / 6.0, 0.5, 0.01}); };
	constexpr double kOut = 2.0;
	registry.get<Scene::WorldTransformComponent>(stage.box).matrix = bar(-kOut);
	std::array<entt::entity, 2> others{};
	for (std::size_t index = 0; index < others.size(); ++index)
	{
		others[index] = registry.create();
		registry.emplace<Scene::MeshComponent>(others[index]) =
		    registry.get<Scene::MeshComponent>(stage.box);
		registry.emplace<Scene::WorldTransformComponent>(others[index]).matrix =
		    bar(static_cast<double>(index) * kOut);
	}
	stage.pRenderer->SetFadeInSeconds(0.0f);
	stage.Frames(Stage::kSettled);
	const TextureData before = stage.Shot();
	const auto apart = static_cast<std::uint32_t>(kOut / pixel / 2.0);
	const std::uint32_t middle = before.width / 2;
	const auto between = [&](std::uint32_t x, std::uint32_t)
	{ return x > middle - apart && x < middle + apart; };
	const auto outside = [&](std::uint32_t x, std::uint32_t y) { return !between(x, y); };
	REQUIRE(Brightest(before, outside) > 60);
	registry.emplace<Scene::HiddenComponent>(stage.box);
	registry.emplace<Scene::HiddenComponent>(others[1]);
	for (int frame = 0; frame < 4; ++frame)
	{
		const TextureData after = stage.Shot();
		CHECK(Brightest(after, outside) <= 2);
		CHECK(Brightest(after, between) > Brightest(before, between) * 3 / 4);
	}
}


TEST_CASE("Temporal: a thin shadow that moves over a still wall leaves none where it was")
{
	RendererOptions options = StageOptions();
	options.paths = {.rayShadows = true, .softShadows = false};
	Stage stage{options, Stage::kLoaded};
	if (!stage.pRenderer)
		return;
	if (!stage.pRenderer->Paths().rayShadows.enabled)
	{
		MESSAGE("Not run: " << stage.pRenderer->Paths().rayShadows.why);
		return;
	}
	stage.pRenderer->SetFadeInSeconds(0.0f);
	entt::registry &registry = stage.scene.Registry();
	const auto place = [&](entt::entity entity, const glm::dvec3 &at, const glm::dvec3 &half)
	{
		auto &mesh = registry.get_or_emplace<Scene::MeshComponent>(entity);
		mesh.shape = Scene::Shape::Box;
		mesh.material.clear();
		registry.get_or_emplace<Scene::WorldTransformComponent>(entity).matrix =
		    glm::scale(glm::translate(glm::dmat4{1.0}, at), half);
	};
	place(stage.box, {0.0, 0.0, -0.1}, {15.0, 9.0, 0.1});
	const entt::entity sun = registry.create();
	registry.emplace<Scene::SunComponent>(sun);
	registry.emplace<Scene::WorldTransformComponent>(sun).matrix =
	    glm::translate(glm::dmat4{1.0}, glm::dvec3{-1.0, 0.0, 1.0} * 1.0e11);

	// A rod, all but upright, left of what the camera sees, whose shadow, a pixel wide, is about as far
	// to its right as it is before the wall. It stands, and is moved twelve pixels on.
	const entt::entity rod = registry.create();
	const double pixel = Stage::kCameraDistance / Stage::kFocal;
	const double height = 6.0;
	const auto stand = [&](double x)
	{
		place(rod, {x, 0.0, height}, {pixel / 5.0, 3.0, pixel / 5.0});
		auto &matrix = registry.get<Scene::WorldTransformComponent>(rod).matrix;
		const glm::dvec4 at = matrix[3];
		matrix[3] = {0.0, 0.0, 0.0, 1.0};
		matrix = glm::rotate(glm::dmat4{1.0}, 0.1, {0.0, 0.0, 1.0}) * matrix;
		matrix[3] = at;
	};
	stand(-5.0);
	stage.Frames(Stage::kSettled);
	stand(-5.0 + 12.0 * pixel);
	const TextureData moving = stage.Shot();
	const TextureData held = stage.Shot(0.0);
	const int lit = Channel(held, held.width / 4, held.height / 2, 0);
	const auto dark = [&](const TextureData &frame, std::uint32_t x, std::uint32_t y)
	{ return Channel(frame, x, y, 0) < lit * 9 / 10; };
	int shadowed = 0;
	int left = 0;
	for (std::uint32_t y = held.height / 4; y < held.height * 3 / 4; ++y)
		for (std::uint32_t x = held.width / 2; x < held.width * 3 / 4; ++x)
		{
			bool near = false;
			for (std::uint32_t at = x - 3; at <= x + 3; ++at)
				near = near || dark(held, at, y);
			shadowed += near ? 1 : 0;
			left += !near && dark(moving, x, y) ? 1 : 0;
		}
	CHECK(shadowed > 1000);
	CHECK(left == 0);
}


TEST_CASE(
    "Temporal: a lamp that snaps on is whole in its first frame, and off leaves nothing, thin or not")
{
	Stage stage{StageOptions(), Stage::kLoaded};
	if (!stage.pRenderer)
		return;

	// A wall and before it rods a pixel wide, which are given a hold on their history, and a bulb that
	// glows with the lamp.
	entt::registry &registry = stage.scene.Registry();
	const auto place = [&](entt::entity entity, const glm::dvec3 &at, const glm::dvec3 &half)
	{
		auto &mesh = registry.get_or_emplace<Scene::MeshComponent>(entity);
		mesh.shape = Scene::Shape::Box;
		mesh.material.clear();
		registry.get_or_emplace<Scene::WorldTransformComponent>(entity).matrix =
		    glm::scale(glm::translate(glm::dmat4{1.0}, at), half);
	};
	place(stage.box, {0.0, 0.0, -3.0}, {15.0, 9.0, 0.1});
	const double pixel = Stage::kCameraDistance / Stage::kFocal;
	for (int rod = 0; rod < 9; ++rod)
		place(registry.create(), {-2.0 + 0.5 * rod, 0.0, 0.0}, {pixel / 3.0, 3.0, pixel / 3.0});
	const entt::entity lamp = registry.create();
	auto &light = registry.emplace<Scene::LightComponent>(lamp);
	light.lumens = PointLumens(100'000.0f);
	light.range = 40.0f;
	light.active = false;
	registry.emplace<Scene::WorldTransformComponent>(lamp).matrix =
	    glm::translate(glm::dmat4{1.0}, glm::dvec3{0.0, 0.0, 7.0});
	const entt::entity bulb = registry.create();
	place(bulb, {3.0, 0.0, 0.0}, {0.3, 0.3, 0.3});
	registry.get<Scene::MeshComponent>(bulb).material = "materials/lit.material.yaml";
	registry.get<Scene::MeshComponent>(bulb).glowsWith = lamp;
	auto &level = registry.emplace<Scene::LightLevelComponent>(lamp);

	// Held, a frame is of its own moment, with no history.
	const auto most = [&](float share)
	{
		level.brightness = share;
		const TextureData first = stage.Shot();
		stage.Frames(Stage::kSettled);
		return Difference(first, stage.Shot());
	};
	stage.Frames(Stage::kSettled);
	const TextureData lit = stage.Shot();
	const int bright = Channel(lit, lit.width / 2, lit.height / 4, 0);
	REQUIRE(bright > 60);
	level.brightness = 0.0f;
	const TextureData dark = stage.Shot();
	const auto brightest = [&](const TextureData &frame)
	{
		int value = 0;
		for (std::uint32_t y = 0; y < frame.height; ++y)
			for (std::uint32_t x = 0; x < frame.width; ++x)
				value = std::max(value, Channel(frame, x, y, 0));
		return value;
	};
	CHECK(brightest(dark) <= 1);

	// On again: a wall is as bright at once as it stays, and the edges are of one frame's samples.
	stage.Frames(Stage::kSettled);
	level.brightness = 1.0f;
	const TextureData first = stage.Shot();
	CHECK(
	    std::abs(
	        Channel(first, first.width / 2 + 8, first.height / 4, 0) -
	        Channel(lit, lit.width / 2 + 8, lit.height / 4, 0)) <= 1);
	const std::uint32_t across =
	    lit.width / 2 + static_cast<std::uint32_t>(3.0 * Stage::kFocal / Stage::kCameraDistance);
	CHECK(Channel(first, across, first.height / 2, 0) == Channel(lit, across, lit.height / 2, 0));
	CHECK(Channel(first, across, first.height / 2, 0) > 200);
	CHECK(most(0.0f) <= 1);

	// And by a game's own switch, with no sequence.
	registry.remove<Scene::LightLevelComponent>(lamp);
	light.active = true;
	stage.Frames(Stage::kSettled);
	light.active = false;
	CHECK(brightest(stage.Shot()) <= 1);
}


TEST_CASE("Temporal: a cut leaves nothing of the frame before it")
{
	Stage stage;
	if (!stage.pRenderer)
		return;
	entt::registry &registry = stage.scene.Registry();
	auto &view = registry.get<Scene::CameraComponent>(stage.camera);

	// The clock held, a frame has no history, and is what the frame after a cut has to be.
	SUBCASE("the camera put somewhere else")
	{
		view.position.x += 2.0 * kCutDistance;
		registry.get<Scene::WorldTransformComponent>(stage.box).matrix =
		    glm::translate(glm::dmat4{1.0}, {2.0 * kCutDistance + 0.7, 0.3, 0.0});
	}
	SUBCASE("another camera")
	{
		Scene::CameraComponent other = view;
		other.position.x += 0.7;
		registry.remove<Scene::CameraComponent>(stage.camera);
		registry.emplace<Scene::CameraComponent>(registry.create(), other);
	}
	const TextureData after = stage.Shot();
	CHECK(Difference(after, stage.Shot(0.0)) == 0);

	// Which a frame with a history is not.
	stage.Frames(Stage::kSettled);
	CHECK(Difference(after, stage.Shot()) > 0);
}


TEST_CASE("Temporal: the frame after the camera leaps is whole, with a sequence's cut or none")
{
	Stage stage{StageOptions(), Stage::kLoaded};
	if (!stage.pRenderer)
		return;
	entt::registry &registry = stage.scene.Registry();
	const auto place = [&](entt::entity entity, const glm::dvec3 &at, const glm::dvec3 &half)
	{
		registry.get_or_emplace<Scene::MeshComponent>(entity).shape = Scene::Shape::Box;
		registry.get_or_emplace<Scene::WorldTransformComponent>(entity).matrix =
		    glm::scale(glm::translate(glm::dmat4{1.0}, at), half);
	};

	// Bright rods a pixel wide before the camera, which are given a hold on their history, and far
	// behind them a dark block, alone in view once the camera has leapt past the rods: they are not
	// drawn then, so nothing says that they covered it.
	const double pixel = 2.0 / Stage::kFocal;
	for (int rod = 0; rod < 40; ++rod)
	{
		const entt::entity entity = registry.create();
		place(
		    entity, {-0.6 + 0.03 * rod, 0.0, Stage::kCameraDistance - 2.0},
		    {pixel / 3.0, 3.0, pixel / 3.0});
		registry.get<Scene::MeshComponent>(entity).material = "materials/lit.material.yaml";
	}
	registry.get<Scene::MeshComponent>(stage.box).material.clear();
	place(stage.box, {0.0, 0.0, -8.0}, {6.0, 4.0, 1.0});
	stage.Frames(Stage::kSettled);

	double leap = 0.0;
	bool cut = false;
	SUBCASE("a sequence's cut")
	{
		leap = 3.0;
		cut = true;
	}
	SUBCASE("a teleport")
	{
		leap = 12.0;
	}
	SUBCASE("a step through a door")
	{
		leap = 3.0;
	}
	if (cut)
	{
		auto &player = registry.emplace<Scene::SequencePlayerComponent>(stage.camera);
		player.started = true;
		player.weight = 1.0f;
		player.verticalFovDegrees =
		    registry.get<Scene::CameraComponent>(stage.camera).verticalFovDegrees;
		player.pose.position = {0.0, 0.0, Stage::kCameraDistance};
		stage.Frames(Stage::kSettled);
		player.pose.position.z -= leap;
		player.cut = true;
	}
	else
		registry.get<Scene::CameraComponent>(stage.camera).position.z -= leap;
	const TextureData first = stage.Shot();
	if (cut)
		registry.get<Scene::SequencePlayerComponent>(stage.camera).cut = false;
	stage.Frames(Stage::kSettled);
	const TextureData held = stage.Shot();
	int holes = 0;
	for (std::uint32_t y = 0; y < held.height; ++y)
		for (std::uint32_t x = 0; x < held.width; ++x)
			holes += std::abs(Channel(first, x, y, 1) - Channel(held, x, y, 1)) > 16 ? 1 : 0;
	CHECK(holes == 0);
}


TEST_CASE("Temporal: a small thing that moves fast leaves nothing behind it")
{
	Stage stage;
	if (!stage.pRenderer)
		return;

	// Under a pixel across, so some frames' samples miss it, and six from where it was a frame before.
	const double distance = 1500.0;
	const double pixelsPerMetre = Stage::kFocal / distance;
	const double step = 6.0 / pixelsPerMetre;
	auto &transform = stage.scene.Registry().get<Scene::WorldTransformComponent>(stage.box);
	double across = -20.0 * step;
	const auto move = [&]
	{
		across += step;
		transform.matrix =
		    glm::translate(glm::dmat4{1.0}, {across, 0.0, Stage::kCameraDistance - distance});
	};
	for (int frame = 0; frame < 12; ++frame)
	{
		move();
		stage.Frames(1);
	}
	move();
	const TextureData frame = stage.Shot();
	const int at = static_cast<int>(std::lround(frame.width / 2.0 + across * pixelsPerMetre));
	int left = 0;
	for (std::uint32_t y = 0; y < frame.height; ++y)
		for (std::uint32_t x = 0; x < frame.width; ++x)
			if (std::abs(static_cast<int>(x) - at) > 3)
				left = std::max(left, Channel(frame, x, y, 0));
	CHECK(left <= 2);
}


TEST_CASE("Temporal: still things that ride a moving holder have the motion entities have")
{
	const auto ride = [](bool still, bool byGpu, bool named = false) -> TextureData
	{
		Stage stage{StageOptions(), Stage::kLoaded};
		if (!stage.pRenderer)
			return {};
		stage.pRenderer->SetStillsByGpu(byGpu);
		stage.files.AddMount({"content", JETTISON_COOKED_CONTENT_DIR, false});
		Animation::RegisterRigLoader(stage.resources);
		stage.pRenderer->SetFadeInSeconds(0.0f);
		constexpr const char *kModel = "models/crate.glb";
		entt::registry &registry = stage.scene.Registry();
		registry.destroy(stage.box);
		const entt::entity sun = registry.create();
		registry.emplace<Scene::SunComponent>(sun);
		registry.emplace<Scene::WorldTransformComponent>(sun).matrix =
		    glm::translate(glm::dmat4{1.0}, glm::dvec3{-1.0, 0.5, 1.0} * 1.0e11);
		const entt::entity holder = registry.create();
		registry.emplace<Scene::TransformComponent>(holder);
		std::vector<Scene::StillPlace> places;
		for (const double x : {2.0, -2.0})
		{
			Scene::TransformComponent transform;
			transform.translation.x = x;
			places.insert(places.begin(), Scene::StillPlaceOf(transform));
			if (still)
				continue;
			const entt::entity entity = registry.create();
			registry.emplace<Scene::TransformComponent>(entity, transform);
			registry.emplace<Scene::ParentComponent>(entity, holder);
			registry.emplace<Scene::MeshComponent>(entity).model = kModel;
			registry.emplace<Scene::RigComponent>(entity, stage.resources.Load<Animation::Rig>(kModel));
		}
		if (still)
		{
			Scene::StillModel model;
			model.model = kModel;
			model.rig = stage.resources.Load<Animation::Rig>(kModel);
			model.places = std::make_shared<const std::vector<Scene::StillPlace>>(std::move(places));
			registry.emplace<Scene::StillThingsComponent>(holder).models.push_back(std::move(model));

			// Parts of a group, the holder its placement.
			registry.emplace<Scene::SceneEntityId>(holder, "crates");
			Scene::StillNames names{.ids = "crates/acrates/b", .ends = {8, 16}, .transforms = {}};
			for (const double x : {-2.0, 2.0})
				names.transforms.emplace_back().translation.x = x;
			registry.emplace<Scene::StillPartsComponent>(
			    holder, &stage.resources, holder, std::vector{std::move(names)});
		}
		const Scene::SceneUpdateSystem update{&stage.resources};
		const auto move = [&](double by)
		{
			registry.get<Scene::TransformComponent>(holder).translation.x += by;
			update.Update(registry, 0.0f);
		};
		for (int frame = 0; frame < Stage::kSettled; ++frame)
		{
			if (named && frame == Stage::kSettled - 1)
				CHECK(Scene::FindById(registry, "crates/b") != entt::null);
			move(0.0);
			stage.Frames(1);
		}
		for (int frame = 0; frame < 6; ++frame)
		{
			move(0.05);
			stage.Frames(1);
		}
		move(0.05);
		return stage.Shot();
	};
	const TextureData things = ride(true, false);
	if (things.bytes.empty())
		return;
	CHECK(CountBright(things, 20) > 1000);
	CHECK(Difference(things, ride(false, false)) == 0);
	CHECK(Difference(things, ride(true, true)) == 0);

	// One of them named the frame before they set off, and so an entity, whose history begins then: the
	// other is as it was to the bit.
	for (const bool byGpu : {false, true})
	{
		TextureData named = ride(true, byGpu, true);
		CHECK(Difference(things, named) <= 8);
		for (std::uint32_t y = 0; y < named.height; ++y)
		{
			const std::ptrdiff_t row = std::ptrdiff_t{y} * named.width * 4;
			const std::ptrdiff_t half = std::ptrdiff_t{named.width / 2} * 4;
			std::copy_n(things.bytes.begin() + row + half, half, named.bytes.begin() + row + half);
		}
		CHECK(Difference(things, named) == 0);
	}
}
