// The depth pyramid's test (render/DepthPyramid.h), which is depth_pyramid.glsl compiled as C++, the
// source the task stage runs: what it hides is hidden at every pixel, checked against a depth image by
// casting each pixel's ray at the sphere.

#include <doctest/doctest.h>

#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <optional>
#include <random>
#include <vector>

#include <jettison/render/Camera.h>
#include <jettison/render/DepthPyramid.h>

using namespace Jettison::Render;

namespace
{
constexpr glm::uvec2 kViewport{101, 67};
constexpr float kAspect = 101.0f / 67.0f;


// A pyramid over a depth image: each texel the least depth of the pixels it covers, by what a level
// means rather than as depth_pyramid.comp builds one level from another.
std::vector<float> Build(const PyramidLayout &layout, const std::vector<float> &image)
{
	std::vector<float> depths(layout.texels, 1.0f);
	for (std::uint32_t index = 0; index < layout.levelCount; ++index)
	{
		const glm::uvec4 &level = layout.levels.at(index);
		const std::uint32_t tile = 2u << index;
		for (std::uint32_t y = 0; y < kViewport.y; ++y)
			for (std::uint32_t x = 0; x < kViewport.x; ++x)
			{
				float &texel = depths.at(level.x + (y / tile * level.y) + (x / tile));
				texel = std::min(texel, image.at((y * kViewport.x) + x));
			}
	}
	return depths;
}


CameraView MakeCamera()
{
	CameraView camera;
	camera.verticalFov = glm::radians(60.0f);
	camera.nearPlane = 0.1f;
	return camera;
}


glm::mat4 Projection(const CameraView &camera)
{
	return ReversedInfinitePerspective(camera.verticalFov, kAspect, camera.nearPlane);
}


// The depth the sphere's front has at a pixel's centre, none where the pixel misses it.
std::optional<double> DepthAt(
    const CameraView &camera, const glm::vec4 &sphere, std::uint32_t x, std::uint32_t y)
{
	const Jettison::Math::DRay ray =
	    ScreenRay(camera, glm::dvec2{x + 0.5, y + 0.5}, glm::dvec2{kViewport});
	const glm::dvec3 centre{sphere};
	const double along = glm::dot(centre, ray.direction);
	const double inside = (double{sphere.w} * sphere.w) - (glm::dot(centre, centre) - (along * along));
	if (inside < 0.0)
		return std::nullopt;
	const glm::dvec3 hit = ray.direction * (along - std::sqrt(inside));
	return double{camera.nearPlane} / -(glm::conjugate(camera.orientation) * hit).z;
}
} // namespace


TEST_CASE("Depth pyramid: a view's levels halve, rounded up, to one texel, one after another")
{
	const PyramidLayout layout = MakePyramidLayout({960, 540});
	REQUIRE(layout.levelCount == 10);
	CHECK(layout.levels[0] == glm::uvec4{0, 480, 270, 0});
	CHECK(layout.levels[1] == glm::uvec4{129'600, 240, 135, 0});
	CHECK(layout.levels[2] == glm::uvec4{162'000, 120, 68, 0});
	CHECK(layout.levels[9] == glm::uvec4{layout.texels - 1, 1, 1, 0});
	CHECK(MakePyramidLayout({1, 1}).texels == 1);

	// Past what the levels cover, the coarsest is left at more than a texel, not written past the last.
	CHECK(MakePyramidLayout({40'000, 1}).levelCount == kPyramidLevels);
}


TEST_CASE("Depth pyramid: a sphere it hides is behind the image at every pixel")
{
	CameraView camera = MakeCamera();
	camera.orientation = glm::angleAxis(0.7, glm::normalize(glm::dvec3{0.3, 1.0, 0.2}));
	const PyramidLayout layout = MakePyramidLayout(kViewport);
	const GpuPyramidView view = MakePyramidView(camera, Projection(camera), camera, 0);
	std::mt19937 random{41};
	const auto between = [&](float low, float high)
	{ return low + ((high - low) * static_cast<float>(random()) / 4294967296.0f); };

	int hidden = 0;
	int seen = 0;
	int pixels = 0;
	for (int picture = 0; picture < 20; ++picture)
	{
		// A near wall with holes to a far one, their edges anywhere.
		const float wall = between(2.0f, 20.0f);
		std::vector<float> image(std::size_t{kViewport.x} * kViewport.y, camera.nearPlane / wall);
		for (int hole = 0; hole < 4; ++hole)
		{
			const std::uint32_t left = random() % kViewport.x;
			const std::uint32_t top = random() % kViewport.y;
			for (std::uint32_t y = top; y < std::min(top + 9, kViewport.y); ++y)
				for (std::uint32_t x = left; x < std::min(left + 9, kViewport.x); ++x)
					image[(y * kViewport.x) + x] = hole == 0 ? 0.0f : camera.nearPlane / 60.0f;
		}
		const std::vector<float> depths = Build(layout, image);
		for (int each = 0; each < 400; ++each)
		{
			const float distance = between(0.5f, 80.0f);
			const glm::vec3 inView{
			    between(-1.1f, 1.1f) * distance, between(-0.8f, 0.8f) * distance, -distance};
			const glm::vec4 sphere{
			    glm::vec3{camera.orientation * glm::dvec3{inView}},
			    distance * std::exp(between(-7.0f, 0.0f))};
			if (!PyramidHidesSphere(sphere, view, kViewport, layout, depths))
			{
				++seen;
				continue;
			}
			++hidden;
			for (std::uint32_t y = 0; y < kViewport.y; ++y)
				for (std::uint32_t x = 0; x < kViewport.x; ++x)
					if (const auto depth = DepthAt(camera, sphere, x, y))
					{
						++pixels;
						REQUIRE(*depth < image[(y * kViewport.x) + x]);
					}
		}
	}
	CHECK(hidden > 1000);
	CHECK(seen > 1000);
	CHECK(pixels > 10'000);
}


TEST_CASE("Depth pyramid: what it cannot judge is not hidden")
{
	const CameraView camera = MakeCamera();
	const PyramidLayout layout = MakePyramidLayout(kViewport);
	const GpuPyramidView view = MakePyramidView(camera, Projection(camera), camera, 0);
	const auto hides = [&](const glm::vec4 &sphere, const GpuPyramidView &through, float wall)
	{
		const std::vector<float> depths(layout.texels, wall);
		return PyramidHidesSphere(sphere, through, kViewport, layout, depths);
	};
	const float wall = camera.nearPlane / 10.0f;
	const glm::vec4 behind{0.0f, 0.0f, -20.0f, 1.0f};
	CHECK(hides(behind, view, wall));

	// Nothing drawn, no pyramid, a sphere touching the wall, one about the camera, one behind it, and
	// one off the screen.
	CHECK_FALSE(hides(behind, view, 0.0f));
	CHECK_FALSE(hides(behind, GpuPyramidView{}, wall));
	CHECK_FALSE(hides({0.0f, 0.0f, -11.0f, 1.0f}, view, wall));
	CHECK_FALSE(hides({0.0f, 0.0f, -20.0f, 25.0f}, view, wall));
	CHECK_FALSE(hides({0.0f, 0.0f, 20.0f, 1.0f}, view, wall));
	CHECK_FALSE(hides({100.0f, 0.0f, -20.0f, 1.0f}, view, wall));
}


TEST_CASE("Depth pyramid: the last frame's is read where it was drawn from, in the camera's own frame")
{
	// A pyramid with a wall over the left half of the view, 10 m off, and nothing over the right.
	CameraView drawn = MakeCamera();
	drawn.frameOrigin = {1.496e11, 0.0, 0.0};
	drawn.position = drawn.frameOrigin + glm::dvec3{0.0, 0.0, 5.0};
	const PyramidLayout layout = MakePyramidLayout(kViewport);
	std::vector<float> image(std::size_t{kViewport.x} * kViewport.y, 0.0f);
	for (std::uint32_t y = 0; y < kViewport.y; ++y)
		for (std::uint32_t x = 0; x < kViewport.x / 2; ++x)
			image[(y * kViewport.x) + x] = drawn.nearPlane / 10.0f;
	const std::vector<float> depths = Build(layout, image);

	// The station has moved half a kilometre along its orbit since, and the camera 4 m to its left in
	// the station's frame, turned to the right.
	CameraView now = drawn;
	now.frameOrigin.z += 500.0;
	now.position = now.frameOrigin + glm::dvec3{-4.0, 0.0, 5.0};
	now.orientation = glm::angleAxis(-0.5, glm::dvec3{0.0, 1.0, 0.0});
	const GpuPyramidView view = MakePyramidView(drawn, Projection(drawn), now, 0);

	// Two spheres 20 m from where the first camera was, one each side of its view, by where they are
	// from the camera now.
	const auto hides = [&](const glm::dvec3 &inStation)
	{
		const glm::vec3 centre = ToRenderSpace(now.frameOrigin + inStation, now.position);
		return PyramidHidesSphere({centre, 0.5f}, view, kViewport, layout, depths);
	};
	CHECK(hides({-5.0, 0.0, -15.0}));
	CHECK_FALSE(hides({5.0, 0.0, -15.0}));
}
