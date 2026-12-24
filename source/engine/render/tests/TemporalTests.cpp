#include <jettison/render/Temporal.h>

#include <doctest/doctest.h>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <memory>
#include <set>
#include <utility>
#include <vector>

#include <glm/ext/matrix_transform.hpp>
#include <glm/glm.hpp>
#include <glm/gtc/color_space.hpp>
#include <glm/gtc/packing.hpp>

#include <jettison/core/File.h>
#include <jettison/jobs/IoWorker.h>
#include <jettison/jobs/WorkerPool.h>
#include <jettison/render/DebugDraw.h>
#include <jettison/render/IRenderer.h>
#include <jettison/render/Overlay.h>
#include <jettison/render/Texture.h>
#include <jettison/resource/ResourceManager.h>
#include <jettison/scene/Components.h>
#include <jettison/scene/Scene.h>
#include <jettison/test/LogCapture.h>
#include <jettison/test/Scratch.h>
#include <jettison/vfs/FileSystem.h>

#include "DeviceFixture.h"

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
	const float aspect = static_cast<float>(kViewport.x / kViewport.y);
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


// A box a camera looks at squarely, offscreen under temporal anti-aliasing, on the device the suite's
// others take, with nothing round it.
class Stage : public Test::Scratch
{
  public:
	static constexpr double kCameraDistance = 8.0;
	static constexpr double kFaceDistance = kCameraDistance - 1.0;

	Stage() : Test::Scratch{"temporal-tests"}
	{
		files.AddMount({"assets", JETTISON_ENGINE_ASSET_DIR, false});
		std::filesystem::create_directories(Path("base"));
		files.AddMount({"base", Path("base"), false});
		Put("base/materials/lit.material.yaml", "version: 1\nprogram: mesh\nparameters:\n"
		                                        "  - {name: baseColor, value: [0, 0, 0, 1]}\n"
		                                        "  - {name: emissive, value: [1, 1, 1, 1]}\n");
		RendererOptions options;
		options.antialiasing = Antialiasing::Temporal;
		pRenderer = OffscreenRenderer(files, resources, workers, options);
		if (!pRenderer)
			return;
		pRenderer->SetBloom(0.0f);
		entt::registry &registry = scene.Registry();

		// The scene update's, not run here: the draws are collected past those hidden.
		registry.storage<Scene::HiddenComponent>();
		camera = registry.create();
		registry.emplace<Scene::CameraComponent>(
		    camera, Scene::CameraComponent{
		                .position = {0.0, 0.0, kCameraDistance},
		                .rotation = glm::vec3{0.0f},
		                .verticalFovDegrees = 90.0f});
		box = registry.create();
		auto &mesh = registry.emplace<Scene::MeshComponent>(box);
		mesh.shape = Scene::Shape::Box;
		mesh.material = "materials/lit.material.yaml";
		registry.emplace<Scene::WorldTransformComponent>(box);
		Frames(kSettled);
	}


	// The clock moves on a frame before each, unless it is held.
	void Frames(int count, double step = 1.0 / 60.0)
	{
		for (int frame = 0; frame < count; ++frame)
		{
			seconds += step;
			worker.WaitIdle();
			resources.Update();
			pRenderer->BeginUi();
			pRenderer->EndUi();
			pRenderer->Render(scene, {}, frameUi, {}, seconds);
		}
	}


	TextureData Shot(double step = 1.0 / 60.0)
	{
		const std::filesystem::path path = Path("shot.png");
		pRenderer->RequestScreenshot(path);
		Frames(1, step);
		pRenderer->Finish();
		return DecodeImageTopLevel(Core::ReadFile(path), false, "shot.png");
	}

	// Frames enough for the scene's material to be in and a history whole.
	static constexpr int kSettled = 48;

	Vfs::FileSystem files;
	Jobs::IoWorker worker;
	Jobs::WorkerPool workers{2};
	Resource::ResourceManager resources{files, worker, {.hotReload = false}};
	Scene::Scene scene{&resources};
	Overlay frameUi;
	double seconds{0.0};
	entt::entity camera{entt::null};
	entt::entity box{entt::null};

	// Null where there is no device.
	std::unique_ptr<IRenderer> pRenderer;
};


// The most any channel of any pixel differs by between two frames.
int Difference(const TextureData &a, const TextureData &b)
{
	REQUIRE(a.bytes.size() == b.bytes.size());
	int most = 0;
	for (std::size_t at = 0; at < a.bytes.size(); ++at)
		most = std::max(
		    most, std::abs(std::to_integer<int>(a.bytes[at]) - std::to_integer<int>(b.bytes[at])));
	return most;
}


int Channel(const TextureData &frame, std::uint32_t x, std::uint32_t y, std::size_t channel)
{
	return std::to_integer<int>(frame.bytes[(std::size_t{y} * frame.width + x) * 4 + channel]);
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
	const float aspect = static_cast<float>(kViewport.x / kViewport.y);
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
	{
		CHECK(Glsl::HistoryAge(stored(Glsl::PackHistory(age, 1.0f))) == age);
		CHECK(Glsl::HistoryHold(stored(Glsl::PackHistory(age, 0.0f))) == 0.0f);
		CHECK(Glsl::HistoryHold(stored(Glsl::PackHistory(age, 1.0f))) > 0.8f);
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

	// The debug view's scale: a half is still, and an eighth is a pixel; the screenshot is encoded
	// sRGB.
	const auto pixels = [](int value)
	{ return (glm::convertSRGBToLinear(glm::vec3{static_cast<float>(value) / 255.0f}).x - 0.5) * 8.0; };
	const double across = 0.04;
	auto &transform = stage.scene.Registry().get<Scene::WorldTransformComponent>(stage.box);
	transform.matrix = glm::translate(glm::dmat4{1.0}, {across, across / 2.0, 0.0});
	const TextureData frame = stage.Shot();
	const double pixelsPerMetre = frame.height * 0.5 / Stage::kFaceDistance;
	const std::uint32_t x = frame.width / 2;
	const std::uint32_t y = frame.height / 2;
	CHECK(std::abs(pixels(Channel(frame, x, y, 0)) - across * pixelsPerMetre) < 0.05);
	CHECK(std::abs(pixels(Channel(frame, x, y, 1)) + across / 2.0 * pixelsPerMetre) < 0.05);
	CHECK(std::abs(pixels(Channel(frame, 2, 2, 0))) < 0.05);
	CHECK(std::abs(pixels(Channel(frame, 2, 2, 1))) < 0.05);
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


TEST_CASE("Temporal: a small thing that moves fast leaves nothing behind it")
{
	Stage stage;
	if (!stage.pRenderer)
		return;

	// Under three pixels across, and six from where it was a frame before.
	const double distance = 400.0;
	const double pixelsPerMetre = 540.0 / distance;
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
	REQUIRE(frame.height == 1080);
	const int at = static_cast<int>(std::lround(frame.width / 2.0 + across * pixelsPerMetre));
	int brightest = 0;
	int left = 0;
	for (std::uint32_t y = 0; y < frame.height; ++y)
		for (std::uint32_t x = 0; x < frame.width; ++x)
		{
			int &most = std::abs(static_cast<int>(x) - at) <= 3 ? brightest : left;
			most = std::max(most, Channel(frame, x, y, 0));
		}
	CHECK(brightest > 60);
	CHECK(left <= 2);
}
