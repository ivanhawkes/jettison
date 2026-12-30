#include <jettison/render/PostProcess.h>

#include <doctest/doctest.h>

#include <algorithm>
#include <cmath>
#include <limits>
#include <set>
#include <utility>
#include <vector>

#include <jettison/math/Random.h>
#include <jettison/render/Camera.h>
#include <jettison/scene/Components.h>
#include <jettison/scene/Sequence.h>

// post.glsl compiled as C++, the source the post passes run: it is written in the subset of GLSL that
// GLM accepts.
namespace Glsl
{
using namespace glm;
#include "post.glsl"
} // namespace Glsl

using namespace Jettison;
using namespace Jettison::Render;

namespace
{
// A pixel's circle of confusion, on whichever side of the focus.
float Radius(float depth, float nearPlane, const glm::vec3 &lens)
{
	return std::abs(Glsl::DofCircle(depth, nearPlane, lens));
}


// The bloom filters' taps, a to m and the nine of the upsample, as post.glsl lays them out.
glm::vec3 BloomDownsample(const glm::vec3 (&taps)[13], bool karis)
{
	return Glsl::BloomDownsample(
	    taps[0], taps[1], taps[2], taps[3], taps[4], taps[5], taps[6], taps[7], taps[8], taps[9],
	    taps[10], taps[11], taps[12], karis);
}


glm::vec3 BloomUpsample(const glm::vec3 (&taps)[9])
{
	return Glsl::BloomUpsample(
	    taps[0], taps[1], taps[2], taps[3], taps[4], taps[5], taps[6], taps[7], taps[8]);
}
} // namespace


TEST_CASE("Post: the last rounding keeps a colour's mean between two steps, and a step as it is")
{
	constexpr int kSide = 64;
	for (const float steps : {0.0f, 1.0f, 100.0f, 100.25f, 100.5f, 254.9f, 255.0f})
	{
		double sum = 0.0;
		for (int y = 0; y < kSide; ++y)
			for (int x = 0; x < kSide; ++x)
			{
				const float shown = Glsl::Dithered(glm::vec3{steps / 255.0f}, {x, y}).x;
				const double rounded = std::round(double{shown} * 255.0);
				CHECK(std::abs(rounded - double{steps}) < 1.0);
				sum += rounded;
			}
		CHECK(std::abs((sum / (kSide * kSide)) - double{steps}) < 0.02);
	}
}


TEST_CASE("Post: a pixel's view position is the point the projection put there")
{
	const glm::vec2 viewport{640.0f, 480.0f};
	const float nearPlane = 0.5f;
	const glm::mat4 projection =
	    ReversedInfinitePerspective(glm::radians(60.0f), 640.0f / 480.0f, nearPlane);
	const glm::vec2 scale{projection[0][0], projection[1][1]};
	for (const glm::vec3 point :
	     {glm::vec3{0.0f, 0.0f, -3.0f}, glm::vec3{4.0f, -2.0f, -20.0f},
	      glm::vec3{-150.0f, 90.0f, -900.0f}})
	{
		const glm::vec4 clip = projection * glm::vec4{point, 1.0f};
		const glm::vec3 ndc = glm::vec3{clip} / clip.w;

		// The pixel whose centre the point lands on, and its depth there.
		const glm::vec2 pixel = (glm::vec2{ndc} * 0.5f + 0.5f) * viewport - 0.5f;
		const glm::vec3 back = Glsl::ViewPositionAt(pixel, ndc.z, viewport, scale, nearPlane);
		CHECK(back.x == doctest::Approx(point.x).epsilon(1e-4));
		CHECK(back.y == doctest::Approx(point.y).epsilon(1e-4));
		CHECK(back.z == doctest::Approx(point.z).epsilon(1e-4));
	}

	// A metre at ten metres, on 480 lines at 60 degrees: 480 / 2 / tan(30 degrees) / 10 pixels.
	CHECK(
	    Glsl::ScreenRadius(1.0f, 10.0f, 480.0f, scale.y) ==
	    doctest::Approx(240.0f / std::tan(glm::radians(30.0f)) / 10.0f));
}

namespace
{
// The access of a point on the floor (y = 0, facing up) with a wall along x = wall rising from it,
// sampled as the pass samples it: the spiral's points over the screen land on whichever surface is
// nearer the camera, here looked at from above, so a sample past the wall's foot is on the wall.
float FloorAccess(float x, float wall, float radius)
{
	const glm::vec3 p{x, 0.0f, -10.0f};
	const glm::vec3 n{0.0f, 1.0f, 0.0f};
	float sum = 0.0f;
	for (int index = 0; index < Glsl::kAoSamples; ++index)
	{
		const glm::vec3 sample = Glsl::AoSpiralSample(index, 0.3f);
		glm::vec3 q = p + glm::vec3{sample.x, 0.0f, sample.y} * (sample.z * radius);

		// Past the foot of the wall, the surface the camera sees is the wall's face, as high as the
		// sample is far past the foot.
		if (q.x > wall)
			q = {wall, q.x - wall, q.z};
		sum += Glsl::ObscuranceSample(p, n, q, radius);
	}
	return Glsl::AmbientAccess(sum, float(Glsl::kAoSamples), radius, 1.0f);
}
} // namespace


TEST_CASE("Post: a flat surface is not occluded, and a corner more the nearer it is")
{
	const float radius = 2.0f;

	// The wall far off: the floor alone, every sample in its plane.
	CHECK(FloorAccess(0.0f, 100.0f, radius) == doctest::Approx(1.0f));
	const float far = FloorAccess(0.0f, 1.0f, radius);
	const float near = FloorAccess(0.0f, 0.4f, radius);
	const float foot = FloorAccess(0.0f, 0.05f, radius);
	CHECK(far < 1.0f);
	CHECK(near < far);
	CHECK(foot < near);
	CHECK(foot >= 0.0f);

	// A point below the floor's plane, the floor's own quantised depth, is under the bias.
	CHECK(
	    Glsl::ObscuranceSample(
	        {0.0f, 0.0f, -10.0f}, {0.0f, 1.0f, 0.0f}, {0.3f, 0.01f, -10.0f}, radius) == 0.0f);

	// Nothing past the radius counts.
	CHECK(
	    Glsl::ObscuranceSample(
	        {0.0f, 0.0f, -10.0f}, {0.0f, 1.0f, 0.0f}, {0.0f, 2.5f, -10.0f}, radius) == 0.0f);
}


TEST_CASE("Post: every pixel of a 4 x 4 turns its spiral its own way, and the pattern repeats")
{
	std::set<float> angles;
	for (int y = 0; y < 4; ++y)
		for (int x = 0; x < 4; ++x)
		{
			angles.insert(Glsl::AoPixelAngle(x, y));
			CHECK(Glsl::AoPixelAngle(x + 4, y + 8) == Glsl::AoPixelAngle(x, y));
		}
	CHECK(angles.size() == 16);

	// The spiral's samples reach out from the middle to the radius.
	CHECK(Glsl::AoSpiralSample(0, 0.0f).z < Glsl::AoSpiralSample(Glsl::kAoSamples - 1, 0.0f).z);
	CHECK(Glsl::AoSpiralSample(Glsl::kAoSamples - 1, 0.0f).z < 1.0f);
}


namespace
{
// The access of a point on a floor at the origin, facing up, with a wall rising from it at x = wall, as
// the screen's samples see it by a camera far off that looks along a direction: each lands where its
// line of sight meets the floor or the wall. The mean of the blur's sixteen pixels.
float ScreenAccess(float wall, const glm::vec3 &look, float radius)
{
	const glm::vec3 right = glm::normalize(glm::cross(look, glm::vec3{0.0f, 1.0f, 0.0f}));
	const glm::vec3 up = glm::cross(right, look);
	float access = 0.0f;
	for (int pixel = 0; pixel < 16; ++pixel)
	{
		float sum = 0.0f;
		for (int index = 0; index < Glsl::kAoSamples; ++index)
		{
			const glm::vec3 sample =
			    Glsl::AoSpiralSample(index, Glsl::AoPixelAngle(pixel / 4, pixel % 4));
			const glm::vec3 from = (right * sample.x + up * sample.y) * (sample.z * radius);
			const glm::vec3 floor = from - look * (from.y / look.y);
			const glm::vec3 seen = floor.x <= wall ? floor : from + look * ((wall - from.x) / look.x);
			if (seen.y >= -1e-4f)
				sum += Glsl::ObscuranceSample({}, {0.0f, 1.0f, 0.0f}, seen, radius);
		}
		access += Glsl::AmbientAccess(sum, float(Glsl::kAoSamples), radius, 1.0f) / 16.0f;
	}
	return access;
}


// The same by rays.
float RayAccess(float wall, float radius)
{
	float access = 0.0f;
	for (int pixel = 0; pixel < 16; ++pixel)
	{
		float sum = 0.0f;
		for (int ray = 0; ray < Glsl::kAoRays; ++ray)
		{
			const glm::vec3 way = Glsl::AoRayDirection(ray, pixel / 4, pixel % 4);
			if (way.x > 0.0f && wall / way.x < radius)
				sum += Glsl::AoRayObscurance(wall / way.x, radius);
		}
		access += Glsl::AmbientAccessByRays(sum, 1.0f) / 16.0f;
	}
	return access;
}
} // namespace


TEST_CASE("Post: by rays a wall darkens the floor before it as the screen's samples do")
{
	// Over the directions it is seen from, none within 9 degrees of the floor, where few samples land.
	const float radius = 2.0f;
	Math::Random random{46};
	std::vector<glm::vec3> looks;
	while (looks.size() < 200)
	{
		const float along = random.Range(0.0f, 1.0f);
		const float down = random.Range(-1.0f, 0.0f);
		const glm::vec3 look = glm::normalize(glm::vec3{along, down, random.Range(-1.0f, 1.0f)});
		if (look.y < -0.15f && look.x > 0.05f)
			looks.push_back(look);
	}
	for (const float wall : {0.05f, 0.1f, 0.2f, 0.4f, 0.6f, 0.8f, 1.0f, 1.5f})
	{
		float screen = 0.0f;
		for (const glm::vec3 &look : looks)
			screen += ScreenAccess(wall, look, radius) / static_cast<float>(looks.size());
		CAPTURE(wall);
		CHECK(RayAccess(wall, radius) == doctest::Approx(screen).epsilon(0.06));
	}

	// Past the radius nothing counts, and at the surface all of a ray does.
	CHECK(RayAccess(radius, radius) == 1.0f);
	CHECK(Glsl::AoRayObscurance(radius * 1.5f, radius) == 0.0f);
	CHECK(Glsl::AoRayObscurance(0.0f, radius) == 1.0f);
	CHECK(Glsl::AoRayObscurance(radius * Glsl::kAoNearEnough, radius) >= 0.95f);
	CHECK(Glsl::AmbientAccessByRays(float(Glsl::kAoRays), 1.0f) == 0.0f);

	// A place shut in on most sides keeps some: Cycles has 0.23 to 0.26 of the open sky's light where
	// 0.54 is kept out by rays, within a sheet bent about a post, and 0.11 to 0.13 where 0.62 is.
	CHECK(
	    Glsl::AmbientAccessByRays(0.54f * float(Glsl::kAoRays), 1.0f) ==
	    doctest::Approx(0.25f).epsilon(0.03));
	CHECK(Glsl::AmbientAccessByRays(0.62f * float(Glsl::kAoRays), 1.0f) > 0.1f);
}


TEST_CASE("Post: the 4 x 4 the blur averages traces every ray of one even set, a pixel's all round it")
{
	std::set<std::pair<float, float>> rays;
	for (int pixel = 0; pixel < 16; ++pixel)
	{
		glm::vec2 mean{0.0f};
		for (int ray = 0; ray < Glsl::kAoRays; ++ray)
		{
			const glm::vec3 way = Glsl::AoRayDirection(ray, pixel / 4, pixel % 4);
			CHECK(glm::length(way) == doctest::Approx(1.0f));
			CHECK(way.z > 0.0f);
			CHECK(way == Glsl::AoRayDirection(ray, pixel / 4 + 4, pixel % 4 + 8));
			rays.insert({way.x, way.y});
			mean += glm::normalize(glm::vec2{way}) / float(Glsl::kAoRays);
		}
		CHECK(glm::length(mean) < 0.5f);
	}
	CHECK(rays.size() == std::size_t{16} * Glsl::kAoRays);
}


TEST_CASE("Post: a ray about a normal keeps its angles, whichever way a surface that is seen faces")
{
	for (const glm::vec3 &facing :
	     {glm::vec3{0.0f, 0.0f, 1.0f}, glm::vec3{1.0f, 0.0f, 0.0f}, glm::vec3{-0.6f, 0.7f, 0.1f},
	      glm::vec3{0.3f, -0.9f, -0.2f}})
	{
		const glm::vec3 normal = glm::normalize(facing);
		const glm::vec3 x = Glsl::AoAboutNormal({1.0f, 0.0f, 0.0f}, normal);
		const glm::vec3 y = Glsl::AoAboutNormal({0.0f, 1.0f, 0.0f}, normal);
		const glm::vec3 z = Glsl::AoAboutNormal({0.0f, 0.0f, 1.0f}, normal);
		CHECK(glm::length(z - normal) < 1e-6f);
		CHECK(glm::length(glm::cross(x, y) - z) < 1e-5f);
		CHECK(glm::length(x) == doctest::Approx(1.0f));
	}
}


TEST_CASE("Post: the blur keeps to a surface, and specular occlusion leaves the open alone")
{
	CHECK(Glsl::AoBlurWeight(10.0f, 10.0f) == 1.0f);
	CHECK(Glsl::AoBlurWeight(10.0f, 10.2f) > 0.5f);
	CHECK(Glsl::AoBlurWeight(10.0f, 11.0f) == 0.0f);

	// Spread from the half size it goes by how far off the pixel's plane a neighbour is, whose own is
	// all but alone beside another's, and of two that are both of others the nearer counts.
	CHECK(Glsl::AoSpreadWeight(0.0f) == 1.0f);
	CHECK(Glsl::AoSpreadWeight(1.0f) > 0.9f);
	CHECK(Glsl::AoSpreadWeight(-20.0f) < 1e-3f);
	CHECK(Glsl::AoSpreadWeight(20.0f) > 10.0f * Glsl::AoSpreadWeight(40.0f));

	// What a texel of the half size keeps comes out of its 32 bits, and no surface is taken for the
	// sky.
	const auto seen = Glsl::AoSeen(0.4f, 123.4f, 2u);
	CHECK(Glsl::AoSeenAccess(seen) == doctest::Approx(0.4f).epsilon(1e-6));
	CHECK(Glsl::AoSeenDepth(seen) == doctest::Approx(123.4f).epsilon(1e-4));
	CHECK(Glsl::AoSeenPixel(seen) == glm::ivec2{0, 1});
	CHECK(Glsl::AoSeen(0.0f, 0.1f, 0u) != 0u);

	CHECK(Glsl::SpecularAccess(0.7f, 1.0f, 0.5f) == doctest::Approx(1.0f));
	CHECK(Glsl::SpecularAccess(0.7f, 0.0f, 1.0f) == doctest::Approx(0.0f).epsilon(0.01));

	// A mirror square on slips past what darkens a rough surface.
	CHECK(Glsl::SpecularAccess(1.0f, 0.5f, 0.0f) > Glsl::SpecularAccess(1.0f, 0.5f, 1.0f));
}


TEST_CASE("Post: the bloom filters keep a flat image, and the first one tames a lone bright pixel")
{
	const glm::vec3 grey{0.4f, 0.5f, 0.6f};
	glm::vec3 down[13];
	glm::vec3 up[9];
	std::fill(std::begin(down), std::end(down), grey);
	std::fill(std::begin(up), std::end(up), grey);
	for (const bool karis : {false, true})
	{
		const glm::vec3 kept = BloomDownsample(down, karis);
		CHECK(kept.x == doctest::Approx(grey.x));
		CHECK(kept.z == doctest::Approx(grey.z));
	}
	CHECK(BloomUpsample(up).y == doctest::Approx(grey.y));

	// The top level of a flat frame holds every level's copy of it, and applying it keeps the frame.
	const glm::vec3 top = grey * float(Glsl::kBloomLevels);
	CHECK(Glsl::ApplyBloom(grey, top, 0.3f).x == doctest::Approx(grey.x));

	// A star in the middle tap, a thousand times its neighbours.
	down[4] = glm::vec3{400.0f};
	const glm::vec3 plain = BloomDownsample(down, false);
	const glm::vec3 tamed = BloomDownsample(down, true);
	CHECK(tamed.x < plain.x * 0.1f);
	CHECK(tamed.x > grey.x);
}


TEST_CASE("Post: the jump flood finds each pixel's nearest seed, as a search of every seed does")
{
	constexpr int kWidth = 96;
	constexpr int kHeight = 64;
	const glm::uvec2 none{Glsl::kNoSeed};
	const auto cell = [](int x, int y)
	{ return static_cast<std::size_t>(y) * kWidth + static_cast<std::size_t>(x); };
	std::vector<glm::uvec2> grid(std::size_t{kWidth} * kHeight, none);
	std::vector<glm::uvec2> seeds;
	Math::Random random{7, 0};

	// Two blobs and a scatter, as outlined shapes and their stray pixels would be.
	for (int y = 0; y < kHeight; ++y)
		for (int x = 0; x < kWidth; ++x)
		{
			const bool blob = glm::distance(glm::vec2(x, y), glm::vec2(30, 30)) < 8.0f ||
			                  (x > 60 && x < 70 && y > 10 && y < 50);
			if (blob || random.NextDouble() < 0.002)
			{
				grid[cell(x, y)] = {x, y};
				seeds.emplace_back(x, y);
			}
		}
	for (int step = 0; step < Glsl::kFloodSteps; ++step)
	{
		const int stride = Post::FloodStride(step);
		std::vector<glm::uvec2> next(grid.size(), none);
		for (int y = 0; y < kHeight; ++y)
			for (int x = 0; x < kWidth; ++x)
			{
				glm::uvec2 best = none;
				for (int dy = -1; dy <= 1; ++dy)
					for (int dx = -1; dx <= 1; ++dx)
					{
						const int sx = x + dx * stride;
						const int sy = y + dy * stride;
						if (sx < 0 || sy < 0 || sx >= kWidth || sy >= kHeight)
							continue;
						best = Glsl::NearerSeed(glm::uvec2(x, y), best, grid[cell(sx, sy)]);
					}
				next[cell(x, y)] = best;
			}
		grid = std::move(next);
	}
	CHECK(Post::FloodStride(0) == 16);
	CHECK(Post::FloodStride(Glsl::kFloodSteps - 1) == 1);

	int exact = 0;
	int reached = 0;
	float worst = 0.0f;
	for (int y = 0; y < kHeight; ++y)
		for (int x = 0; x < kWidth; ++x)
		{
			float nearest = std::numeric_limits<float>::max();
			for (const glm::uvec2 seed : seeds)
				nearest = std::min(nearest, glm::distance(glm::vec2(x, y), glm::vec2(seed)));
			if (nearest > 24.0f)
				continue;
			++reached;
			const glm::uvec2 found = grid[cell(x, y)];
			REQUIRE(found.x != Glsl::kNoSeed);
			const float distance = glm::distance(glm::vec2(x, y), glm::vec2(found));
			worst = std::max(worst, distance - nearest);
			if (distance - nearest < 1e-4f)
				++exact;
		}

	// Jump flooding can miss the nearest by a little where two seeds' regions meet; within a glow's
	// widest reach it misses by under a pixel, and almost never at all.
	CHECK(worst < 1.0f);
	CHECK(exact > reached * 99 / 100);
}


TEST_CASE("Post: a glow fades to nothing at its width")
{
	CHECK(Glsl::GlowFalloff(0.0f, 12.0f) == 1.0f);
	CHECK(Glsl::GlowFalloff(6.0f, 12.0f) == doctest::Approx(0.25f));
	CHECK(Glsl::GlowFalloff(12.0f, 12.0f) == 0.0f);
	CHECK(Glsl::GlowFalloff(30.0f, 12.0f) == 0.0f);
}


TEST_CASE("Post: stencil bits, object IDs and the bloom levels")
{
	CHECK(StencilBits(nullptr, false) == 0);
	CHECK(StencilBits(nullptr, true) == kStencilOutlined);
	const Scene::MaskComponent mask{true, true, 21};
	CHECK(StencilBits(&mask, false) == (kStencilCockpit | kStencilUnprocessed | (21u << 3)));

	// As the prepass writes it, a float, and as the outline passes read it back.
	const std::uint32_t id = ObjectId(1234, 7);
	CHECK((id & 0xffffu) == 1235);
	CHECK(Glsl::ObjectOutline(static_cast<float>(id)) == 8);
	CHECK(
	    Glsl::ObjectOutline(static_cast<float>(ObjectId(kMaxObjectIds - 1, kMaxOutlines - 1))) == 255);
	CHECK(Glsl::ObjectOutline(static_cast<float>(ObjectId(3, kMaxOutlines))) == 0);
	CHECK((ObjectId(kMaxObjectIds, kMaxOutlines) & 0xffffu) == 0);

	const auto extents = BloomExtents({640, 480});
	REQUIRE(extents.size() == std::size_t(Glsl::kBloomLevels));
	CHECK(extents.front() == glm::uvec2{320, 240});
	CHECK(extents.back() == glm::uvec2{20, 15});
	CHECK(BloomExtents({40, 3}).back() == glm::uvec2{1, 1});
}


TEST_CASE("Post: depth of field's circle of confusion is a thin lens's, and its gather a disc's")
{
	// A 50 mm lens on the 24 mm sensor is a vertical scale of 50 / 12, at f/2 focused at 5 m: at
	// infinity a circle f^2 / (N (s - f)) = 0.0025 / 9.9 m across, over 24 mm of 1080 lines.
	const float scale = 50.0f / 12.0f;
	const float nearPlane = 0.1f;
	const glm::vec3 lens = Glsl::DofLens(2.0f, 5.0f, scale, 1080.0f);
	const float infinity = Radius(0.0f, nearPlane, lens);
	CHECK(infinity == doctest::Approx(0.5f * 0.0025f / 9.9f / 0.024f * 1080.0f).epsilon(1e-4));

	// The same, flipped as the projection's y is.
	CHECK(
	    Radius(0.0f, nearPlane, Glsl::DofLens(2.0f, 5.0f, -scale, 1080.0f)) ==
	    doctest::Approx(infinity));

	// Stopped down twice as far, half the circle.
	CHECK(
	    Radius(0.0f, nearPlane, Glsl::DofLens(4.0f, 5.0f, scale, 1080.0f)) ==
	    doctest::Approx(infinity * 0.5f));

	// By the reversed depth, near / view depth: none at the focus, half the infinity's at twice it,
	// and before the focus as large as a point as far before it is behind, clamped to the widest the
	// gather takes.
	const auto depthAt = [&](float viewDepth) { return nearPlane / viewDepth; };
	CHECK(Radius(depthAt(5.0f), nearPlane, lens) == doctest::Approx(0.0f));
	CHECK(Radius(depthAt(10.0f), nearPlane, lens) == doctest::Approx(infinity * 0.5f));
	CHECK(Radius(depthAt(2.5f), nearPlane, lens) == doctest::Approx(infinity).epsilon(1e-4));
	CHECK(Radius(depthAt(0.2f), nearPlane, lens) == Glsl::kDofMaxRadius);

	// A sharp pixel is the frame's own, a pixel of two or more the blur alone.
	CHECK(Glsl::DofBlend(0.0f) == 0.0f);
	CHECK(Glsl::DofBlend(0.5f) == 0.0f);
	CHECK(Glsl::DofBlend(1.0f) == doctest::Approx(0.5f));
	CHECK(Glsl::DofBlend(2.0f) == 1.0f);

	// A tap counts as far as its own circle reaches the pixel.
	CHECK(Glsl::DofReaches(4.0f, 2.0f) == 1.0f);
	CHECK(Glsl::DofReaches(0.0f, 3.0f) == 0.0f);
	CHECK(Glsl::DofReaches(2.5f, 3.0f) == doctest::Approx(0.5f));

	// The taps of each of the four pixels that share them out fill the unit disc evenly: each inside
	// it, the outermost near its edge, and their mean at its centre, as a gather over a flat image
	// keeps it.
	for (int place = 0; place < 4; ++place)
	{
		glm::vec2 sum{0.0f};
		float outermost = 0.0f;
		for (int index = 0; index < Glsl::kDofSamples; ++index)
		{
			const glm::vec2 tap = Glsl::DofDiscSample(index, place);
			CHECK(glm::length(tap) <= 1.0f);
			outermost = std::max(outermost, glm::length(tap));
			sum += tap;
		}
		CHECK(outermost > 0.95f);
		CHECK(glm::length(sum / static_cast<float>(Glsl::kDofSamples)) < 0.05f);
	}
}


TEST_CASE("Post: what is transparent is blurred by its own depth, by how much of the pixel it is")
{
	// Focused at 5 m, f/2 at 50 mm, on 1080 lines.
	const float nearPlane = 0.1f;
	const glm::vec3 lens = Glsl::DofLens(2.0f, 5.0f, 2.0f * 0.05f / 0.024f, 1080.0f);
	const auto depthAt = [&](float away) { return nearPlane / away; };
	const auto circle = [&](float behind, float laid, float counts)
	{
		return Glsl::DofLayeredCircle(depthAt(behind), depthAt(laid) * counts, counts, nearPlane, lens);
	};
	const float infinity = Glsl::DofCircle(0.0f, nearPlane, lens);
	CHECK(infinity > 0.0f);
	CHECK(Glsl::DofCircle(depthAt(2.5f), nearPlane, lens) == doctest::Approx(-infinity).epsilon(1e-4));

	// With nothing over it, or a clear pane, a surface's circle is its own.
	CHECK(circle(5.0f, 1.0f, 0.0f) == doctest::Approx(0.0f));
	CHECK(circle(5.0f, 1.0f, Glsl::kDofLayerLeast) == doctest::Approx(0.0f));
	CHECK(circle(10.0f, 5.0f, 0.1f) == doctest::Approx(infinity * 0.5f));

	// A flame in focus before a blurred wall is sharp; one before the focus blurs before a sharp wall.
	CHECK(circle(10.0f, 5.0f, 1.0f) == doctest::Approx(0.0f).epsilon(0.001));
	CHECK(circle(5.0f, 2.5f, 0.9f) == doctest::Approx(-infinity).epsilon(1e-3));

	// Half smoke before the focus and half a far wall is as wide as both, and not in focus between
	// them.
	CHECK(std::abs(circle(1.0e6f, 2.5f, 0.5f)) == doctest::Approx(infinity).epsilon(1e-3));

	// What it counts: its cover, or its share of the light beside middle grey, a flame's hiding
	// nothing.
	CHECK(Glsl::DofLayerCounts(0.0f, 0.0f) == 0.0f);
	CHECK(Glsl::DofLayerCounts(0.0f, 0.6f) == 0.6f);
	CHECK(Glsl::DofLayerCounts(Glsl::kDofLightBehind, 0.0f) == doctest::Approx(0.5f));
	CHECK(Glsl::DofLayerCounts(4.0f, 0.04f) > Glsl::kDofLayerMost);
	CHECK(Glsl::DofLayerCounts(std::numeric_limits<float>::infinity(), 0.0f) <= 1.0f);
}


TEST_CASE("Post: a small bright point out of focus is a filled disc, not the taps that found it")
{
	// A point two half-size pixels wide before the focus, of the widest circle, and how much of it each
	// half-size pixel about it gathers, by the four that share the taps out.
	constexpr int kSide = 32;
	constexpr int kPoint = kSide / 2;
	std::vector<float> covers;
	for (int y = 0; y < kSide; ++y)
		for (int x = 0; x < kSide; ++x)
		{
			float sum = 0.0f;
			for (int index = 0; index < Glsl::kDofSamples; ++index)
			{
				const glm::vec2 offset =
				    Glsl::DofDiscSample(index, (x & 1) + 2 * (y & 1)) * Glsl::kDofMaxRadius;
				const glm::ivec2 found{
				    glm::floor(glm::vec2{x, y} + 0.5f + 0.5f * offset) - glm::vec2{kPoint}};
				if (found.x >= 0 && found.x < 2 && found.y >= 0 && found.y < 2)
					sum += Glsl::DofNearCover(
					    Glsl::kDofMaxRadius, glm::length(offset), Glsl::kDofMaxRadius);
			}
			covers.push_back(sum);
		}

	// What the mix shows within the disc, at the half-size pixels' corners, where a sample is the mean
	// of the four about it.
	const auto unevenness = [&covers](float spread)
	{
		const auto sample = [&covers](glm::vec2 at)
		{
			const glm::vec2 from = at - 0.5f;
			const glm::ivec2 first{glm::floor(from)};
			const glm::vec2 part = from - glm::vec2{first};
			const auto cover = [&](int x, int y)
			{ return covers[static_cast<std::size_t>((first.y + y) * kSide + first.x + x)]; };
			return glm::mix(
			    glm::mix(cover(0, 0), cover(1, 0), part.x), glm::mix(cover(0, 1), cover(1, 1), part.x),
			    part.y);
		};
		float least = std::numeric_limits<float>::infinity();
		float most = 0.0f;
		for (int y = -5; y <= 5; ++y)
			for (int x = -5; x <= 5; ++x)
			{
				if (x * x + y * y > 25)
					continue;
				float mean = 0.0f;
				for (int down = -1; down <= 1; ++down)
					for (int along = -1; along <= 1; ++along)
						mean += sample(
						            glm::vec2{kPoint + 1 + x, kPoint + 1 + y} +
						            glm::vec2{along, down} * spread) /
						        9.0f;
				least = std::min(least, mean);
				most = std::max(most, mean);
			}
		return most / least;
	};
	CHECK(unevenness(Glsl::DofFillSpread(Glsl::kDofMaxRadius)) < 3.0f);
	// By the four that share the taps out alone, part of the disc has no light.
	CHECK(std::isinf(unevenness(Glsl::DofFillSpread(0.0f))));
	CHECK(Glsl::DofFillSpread(2.0f) == Glsl::kDofFillLeast);
}


TEST_CASE("Post: a near surface's blur spreads over the sharp pixels behind it by how much it covers")
{
	// A tap spreads where it is before the focus and nearer than the pixel by more than a texel's
	// circle, over a pixel far behind the focus too, whose own circle is the wider.
	CHECK(Glsl::DofSpreads(-8.0f, 0.0f));
	CHECK(Glsl::DofSpreads(-8.0f, 4.0f));
	CHECK(Glsl::DofSpreads(-8.0f, 13.0f));
	CHECK_FALSE(Glsl::DofSpreads(8.0f, 0.0f));
	CHECK_FALSE(Glsl::DofSpreads(-8.0f, -8.0f));
	CHECK_FALSE(Glsl::DofSpreads(-1.5f, 0.0f));
	CHECK_FALSE(Glsl::DofSpreads(-5.0f, -4.0f));

	// A near surface over x < 0, each of its pixels blurred over a circle of 8 pixels, before a sharp
	// one: the cover the gather finds at a sharp pixel x from its edge, gathering over reach, the mean
	// of the four that share the taps out. Of a strip of it, how much of one lies in the disc.
	const auto cover = [](float x, float reach, float width = std::numeric_limits<float>::infinity())
	{
		constexpr float kNear = 8.0f;
		float mean = 0.0f;
		for (int place = 0; place < 4; ++place)
		{
			float sum = 0.0f;
			for (int index = 0; index < Glsl::kDofSamples; ++index)
			{
				const glm::vec2 offset = Glsl::DofDiscSample(index, place) * reach;
				const float at = x + offset.x;
				if (at < 0.0f && at >= -width)
					sum += Glsl::DofNearCover(kNear, glm::length(offset), reach);
			}
			mean += 0.25f * std::min(sum, 1.0f);
		}
		return mean;
	};

	// Half at its edge, as a disc's blur of an edge has it, whether the gather reaches as far as the
	// surface's circle or twice as far; less a little way out, none past its circle, all within.
	CHECK(cover(0.0f, 8.0f) == doctest::Approx(0.5f));
	CHECK(cover(0.0f, 16.0f) == doctest::Approx(0.5f).epsilon(0.1));
	CHECK(cover(4.0f, 8.0f) == doctest::Approx(0.2f).epsilon(0.15));
	CHECK(cover(9.5f, 8.0f) == 0.0f);
	CHECK(cover(-12.0f, 16.0f) == 1.0f);

	// A strip two pixels wide, thinner than the gaps between the taps of one pixel, is missed nowhere
	// its blur reaches, and covers what a disc's blur of it does: its area in the disc over the disc's.
	for (float x = -7.0f; x <= 5.0f; x += 0.25f)
	{
		CAPTURE(x);
		const float middle = x + 1.0f;
		const float chord = 2.0f * std::sqrt(std::max(64.0f - middle * middle, 0.0f));
		CHECK(
		    cover(x, 8.0f, 2.0f) ==
		    doctest::Approx(2.0f * chord / (glm::pi<float>() * 64.0f)).epsilon(0.5));
	}

	// The reach is found from a pixel's tile and those beside it, so a tile is no narrower than the
	// widest circle.
	CHECK(static_cast<float>(Glsl::kDofTile) >= Glsl::kDofMaxRadius);

	// The nearest of the four pixels a half-size one stands for is taken with those blurred as it is.
	CHECK(Glsl::DofAlike(-8.0f, -8.0f) == 1.0f);
	CHECK(Glsl::DofAlike(-7.0f, -8.0f) == doctest::Approx(0.5f));
	CHECK(Glsl::DofAlike(0.0f, -8.0f) == 0.0f);
}


TEST_CASE("Post: a lens's circle is the thin lens's for any lens a real camera has, and no other is")
{
	// At the range's corners, on 2160 lines with a near plane of 0.1 m, the circle is the thin lens's
	// worked in double precision, f^2 / (N (s - f)) |1 - s / d|, to a hundredth of a pixel or 1e-4 of
	// it; at the focus that is under a hundredth of a pixel, drawn sharp.
	const float nearPlane = 0.1f;
	const float lines = 2160.0f;
	const double sensor = 0.024;
	for (const float fNumber : {Scene::kLeastFNumber, Scene::kMostFNumber})
		for (const float focal : {Scene::kShortestFocalLength, Scene::kLongestFocalLength})
			for (const float focus : {Scene::kNearestFocusFocalLengths * focal, Scene::kFarthestFocus})
			{
				const float scale = 2.0f * focal / static_cast<float>(sensor);
				REQUIRE(Post::LensSupported(fNumber, focus, scale));
				const glm::vec3 lens = Glsl::DofLens(fNumber, focus, scale, lines);
				const double f = 0.5 * sensor * double{scale};
				const auto s = double{focus};
				for (const double viewDepth : {s, 0.5 * s, 2.0 * s, 1.0, double{nearPlane}, 0.0})
				{
					const float depth =
					    viewDepth > 0.0 ? static_cast<float>(nearPlane / viewDepth) : 0.0f;
					const double sOverD = s * double{depth} / double{nearPlane};
					const double thin = f * f / (double{fNumber} * (s - f)) * std::abs(1.0 - sOverD);
					const double expected =
					    std::min(0.5 * thin / sensor * double{lines}, double{Glsl::kDofMaxRadius});
					const float radius = Radius(depth, nearPlane, lens);
					CAPTURE(fNumber);
					CAPTURE(focal);
					CAPTURE(focus);
					CAPTURE(viewDepth);
					CHECK(std::abs(double{radius} - expected) <= 0.01 + 1e-4 * expected);
					if (viewDepth == s)
						CHECK(radius < 0.01f);
				}
			}

	// Every other lens is refused: the cross-review's f/1e-7 focused at 0.625 m and f/2e-38 at 3e38 m,
	// and past each end of the range.
	const float scale = 2.0f;
	CHECK_FALSE(Post::LensSupported(1.0e-7f, 0.625f, scale));
	CHECK_FALSE(Post::LensSupported(2.0e-38f, 3.0e38f, scale));
	CHECK_FALSE(Post::LensSupported(0.69f, 5.0f, scale));
	CHECK_FALSE(Post::LensSupported(65.0f, 5.0f, scale));
	CHECK_FALSE(Post::LensSupported(2.0f, 0.047f, scale));
	CHECK_FALSE(Post::LensSupported(2.0f, 5.0f, 0.7f));
	CHECK_FALSE(Post::LensSupported(2.0f, 5.0f, 101.0f));
	CHECK_FALSE(Post::LensSupported(std::numeric_limits<float>::quiet_NaN(), 5.0f, scale));
	CHECK(Post::LensSupported(2.0f, 0.048f, scale));

	// A focus past the farthest, the distance to a far target, is drawn as the farthest's, which is
	// infinity's to within the tolerance above: f/1.4 on 1080 lines at 2e9 m, 3e38 m and infinity.
	const glm::vec3 farthest = Glsl::DofLens(1.4f, Scene::kFarthestFocus, scale, 1080.0f);
	for (const float focus : {2.0e9f, 3.0e38f, std::numeric_limits<float>::infinity()})
	{
		CAPTURE(focus);
		CHECK(Post::LensSupported(1.4f, focus, scale));
		const glm::vec3 lens = Glsl::DofLens(1.4f, focus, scale, 1080.0f);
		for (const float depth : {0.0f, 1.0e-9f, 0.01f, 1.0f})
		{
			CHECK(Radius(depth, 0.1f, lens) == Radius(depth, 0.1f, farthest));
			CHECK(std::isfinite(Radius(depth, 0.1f, lens)));
		}
		CHECK(Radius(0.0f, 0.1f, lens) < 0.01f);
	}
}


TEST_CASE("Post: a sweep is the shutter's share of a motion, and no tile's side is shorter than any")
{
	for (const int height : {64, 540, 720, 1080, 1440, 2160})
	{
		const int side = 2 * Glsl::SweepTile(height);
		CHECK((height + side - 1) / side <= Glsl::kSweepRows);
		CHECK(SweepTile(static_cast<std::uint32_t>(height)) * 2 == static_cast<std::uint32_t>(side));
	}
	const glm::vec2 sweep = Glsl::SweepOf({12.0f, -16.0f}, 0.5f, 34.0f);
	CHECK(sweep.x == doctest::Approx(3.0f));
	CHECK(sweep.y == doctest::Approx(-4.0f));
	const glm::vec2 longest = Glsl::SweepOf({300.0f, -400.0f}, 1.0f, 34.0f);
	CHECK(glm::length(longest) == doctest::Approx(34.0f));
	CHECK(longest.y / longest.x == doctest::Approx(-4.0f / 3.0f));

	// Any four pixels in a row or a column take the four shares, and all of them the whole of a long
	// sweep evenly; of a short one each has the same, which leave no gaps.
	CHECK(Glsl::SweepAlong(3, 0, 8.0f) == Glsl::SweepAlong(3, 3, 8.0f));
	for (int at = 0; at < 8; ++at)
	{
		std::set<int> row;
		std::set<int> column;
		for (int next = 0; next < 4; ++next)
		{
			row.insert(Glsl::SweepTurn(at + next, 3));
			column.insert(Glsl::SweepTurn(3, at + next));
		}
		CHECK(row.size() == 4);
		CHECK(column.size() == 4);
	}
	std::set<float> places;
	for (int turn = 0; turn < Glsl::kSweepTurns; ++turn)
		for (int tap = 0; tap < Glsl::kSweepTaps; ++tap)
			places.insert(Glsl::SweepAlong(tap, turn, 1.0e6f));
	float before = -1.0f - 1.0f / 32.0f;
	for (const float place : places)
	{
		CHECK(place - before == doctest::Approx(2.0f / 32.0f).epsilon(1e-4));
		before = place;
	}
}


TEST_CASE("Post: what passes covers a pixel for as long as it is over it, and only from before it")
{
	// A half plane that sweeps over still ground, its edge so far from the pixel: over it for the share
	// of the sweep past that, whatever longer sweep the taps are spread along.
	for (const float reach : {20.0f, 40.0f})
		for (const float edge : {-15.0f, -5.0f, 0.0f, 5.0f, 15.0f})
		{
			float cover = 0.0f;
			for (int turn = 0; turn < Glsl::kSweepTurns; ++turn)
				for (int tap = 0; tap < Glsl::kSweepTaps; ++tap)
				{
					const float along = Glsl::SweepAlong(tap, turn, reach) * reach;
					if (along > edge)
						cover += Glsl::SweepCover(20.0f, std::abs(along), reach) / 4.0f;
				}
			CAPTURE(reach);
			CAPTURE(edge);
			CHECK(cover == doctest::Approx((20.0f - edge) / 40.0f).epsilon(0.08));
		}

	// By depths near and far, and against the sky; and nothing is before what it moves together with.
	const auto before = [](float tap, float here)
	{
		const auto kept = [](float distance)
		{ return Glsl::SweepDepth(std::isinf(distance) ? 0.0f : 0.1f / distance); };
		CHECK(Glsl::SweepBefore({5.0f, 0.0f, kept(tap)}, {5.3f, 0.0f, kept(here)}) == 0.0f);
		return Glsl::SweepBefore({5.0f, 0.0f, kept(tap)}, {0.0f, 1.0f, kept(here)});
	};
	const float sky = std::numeric_limits<float>::infinity();
	for (const float distance : {1.0f, 100.0f, 50'000.0f})
	{
		CHECK(before(distance, distance) == 0.0f);
		CHECK(before(distance, 1.05f * distance) == 1.0f);
		CHECK(before(1.05f * distance, distance) == 0.0f);
		CHECK(before(distance, sky) == 1.0f);
	}
	CHECK(before(sky, sky) == 0.0f);
	CHECK(before(sky, 10.0f) == 0.0f);
}


TEST_CASE(
    "Post: light flares from nothing at the brightness it begins at, and less the nearer the frame's "
    "edge")
{
	CHECK(Glsl::FlareLight(glm::vec3{Glsl::kFlareLeast}) == glm::vec3{0.0f});
	float last = 0.0f;
	for (float light = Glsl::kFlareLeast; light < 1.0e6f; light *= 1.1f)
	{
		const float flared = Glsl::FlareLight(glm::vec3{light, 0.0f, 0.0f}).x;
		CHECK(flared >= last);
		CHECK(flared - last < 0.11f * light);
		CHECK(flared < Glsl::kFlareMost * 40.0f);
		last = flared;
	}
	const glm::vec2 size{320.0f, 180.0f};
	const float radius = Glsl::kFlareDisc * size.y;
	CHECK(Glsl::FlareWithin(size * 0.5f, size) == 1.0f);
	CHECK(Glsl::FlareWithin({radius, 90.0f}, size) == 0.0f);
	CHECK(Glsl::FlareWithin({160.0f, size.y - 2.0f * radius}, size) == doctest::Approx(0.5f));
}
