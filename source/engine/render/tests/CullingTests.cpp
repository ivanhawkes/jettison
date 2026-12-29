// What the frame leaves out (render/Culling.h), against brute force: a sphere the frustum test drops
// has no point inside the projection's clip volume, one a planet's horizon hides has every point
// behind the planet along the line of sight, and a caster a cascade leaves out has no point in the
// prism its map shadows. Each is also checked to leave out what it should, so a test that kept
// everything would fail too.

#include <doctest/doctest.h>

#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>

#include <algorithm>
#include <cmath>
#include <numbers>
#include <vector>

#include <jettison/math/Random.h>
#include <jettison/render/Camera.h>
#include <jettison/render/Culling.h>
#include <jettison/render/Shadows.h>
#include <jettison/render/Texture.h>

using namespace Jettison::Render;

namespace
{
constexpr double kAspect = 16.0 / 9.0;


// Points spread evenly over a sphere's surface (a Fibonacci lattice), and its centre.
std::vector<glm::dvec3> SurfacePoints(const Jettison::Math::DSphere &sphere, int count = 400)
{
	std::vector<glm::dvec3> points{sphere.centre};
	const double golden = std::numbers::pi * (3.0 - std::sqrt(5.0));
	for (int index = 0; index < count; ++index)
	{
		const double y = 1.0 - 2.0 * (index + 0.5) / count;
		const double across = std::sqrt(1.0 - y * y);
		const double angle = golden * index;
		points.push_back(
		    sphere.centre +
		    sphere.radius * glm::dvec3{std::cos(angle) * across, y, std::sin(angle) * across});
	}
	return points;
}


// And through its volume, on concentric shells.
std::vector<glm::dvec3> VolumePoints(const Jettison::Math::DSphere &sphere)
{
	std::vector<glm::dvec3> points;
	for (const double shell : {0.25, 0.5, 0.75, 1.0})
		for (const glm::dvec3 &point : SurfacePoints({sphere.centre, sphere.radius * shell}, 200))
			points.push_back(point);
	return points;
}


CameraView RandomCamera(Jettison::Math::Random &random)
{
	CameraView camera;
	camera.orientation = OrientationFromAngles(
	    random.NextDouble() * 2.0 - 1.0, random.NextDouble() - 0.5, random.NextDouble() * 6.28);
	camera.verticalFov = glm::radians(random.Range(30.0f, 70.0f));
	camera.nearPlane = random.Range(0.1f, 1.0f);
	return camera;
}


bool InsideClipVolume(const CameraView &camera, const glm::dvec3 &point)
{
	const glm::dmat4 projection{
	    ReversedInfinitePerspective(camera.verticalFov, static_cast<float>(kAspect), camera.nearPlane)};
	const glm::dmat4 view{glm::mat4_cast(glm::conjugate(camera.orientation))};
	const glm::dvec4 clip = projection * view * glm::dvec4{point, 1.0};

	// Reversed: depth is 1 on the near plane and falls towards 0 at infinity.
	return clip.w > 0.0 && std::abs(clip.x) <= clip.w && std::abs(clip.y) <= clip.w && clip.z <= clip.w;
}


// Whether the line of sight from the camera to a point meets the sphere before the point does.
bool HiddenBy(const Jettison::Math::DSphere &occluder, const glm::dvec3 &point)
{
	const double length = glm::length(point);
	const glm::dvec3 direction = point / length;
	const double along = glm::dot(occluder.centre, direction);
	const double missSquared = glm::dot(occluder.centre, occluder.centre) - along * along;
	const double radiusSquared = occluder.radius * occluder.radius;
	if (missSquared > radiusSquared)
		return false;
	const double entry = along - std::sqrt(radiusSquared - missSquared);
	return entry > 0.0 && entry < length;
}
} // namespace


TEST_CASE("Culling: a sphere the frustum leaves out has no point inside the view")
{
	Jettison::Math::Random random{5};
	int culled = 0;
	int kept = 0;
	for (int trial = 0; trial < 2000; ++trial)
	{
		const CameraView camera = RandomCamera(random);
		const Frustum frustum = ViewFrustum(camera, kAspect);
		const Jettison::Math::DSphere sphere{
		    glm::dvec3{
		        random.Range(-60.0f, 60.0f), random.Range(-60.0f, 60.0f), random.Range(-60.0f, 60.0f)},
		    double{random.Range(0.1f, 15.0f)}};
		if (Intersects(frustum, sphere))
		{
			++kept;
			continue;
		}
		++culled;
		for (const glm::dvec3 &point : VolumePoints(sphere))
		{
			CAPTURE(trial);
			REQUIRE_FALSE(InsideClipVolume(camera, point));
		}
	}

	// The view covers a fraction of the space around the camera, so most spheres are left out.
	CHECK(culled > 1000);
	CHECK(kept > 100);
}


TEST_CASE("Culling: a sphere whose centre is in view is kept, whatever its size")
{
	Jettison::Math::Random random{6};
	for (int trial = 0; trial < 500; ++trial)
	{
		const CameraView camera = RandomCamera(random);
		const glm::dvec3 forward = camera.orientation * glm::dvec3{0.0, 0.0, -1.0};
		const Jettison::Math::DSphere sphere{
		    forward * double{random.Range(1.0f, 1.0e7f)}, double{random.Range(0.0f, 1.0f)}};
		CHECK(Intersects(ViewFrustum(camera, kAspect), sphere));
	}

	// Behind the camera, and clear of the near plane, nothing is.
	const CameraView camera;
	CHECK_FALSE(Intersects(ViewFrustum(camera, kAspect), {{0.0, 0.0, 5.0}, 1.0}));
	CHECK(Intersects(ViewFrustum(camera, kAspect), {{0.0, 0.0, 5.0}, 6.0}));
}


TEST_CASE("Culling: what a planet's horizon hides is behind the planet along every line of sight")
{
	Jettison::Math::Random random{7};
	int hidden = 0;
	for (int trial = 0; trial < 3000; ++trial)
	{
		// An Earth-sized planet some way below, and spheres around and beyond it.
		const double radius = 6.371e6;
		const glm::dvec3 axis = glm::normalize(
		    glm::dvec3{
		        random.Range(-1.0f, 1.0f), random.Range(-1.0f, 1.0f), random.Range(-1.0f, 1.0f)});
		const HorizonOccluder planet{{axis * (radius + double{random.Range(1.0e3f, 2.0e6f)}), radius}};
		const glm::dvec3 offset{
		    random.Range(-1.0f, 1.0f), random.Range(-1.0f, 1.0f), random.Range(-1.0f, 1.0f)};
		const Jettison::Math::DSphere sphere{
		    planet.sphere.centre * double{random.Range(0.5f, 2.5f)} + offset * 8.0e6,
		    double{random.Range(1.0f, 2.0e6f)}};
		if (!Occludes(planet, sphere))
			continue;
		++hidden;
		for (const glm::dvec3 &point : SurfacePoints(sphere))
		{
			CAPTURE(trial);
			REQUIRE(HiddenBy(planet.sphere, point));
		}
	}
	CHECK(hidden > 200);
}


TEST_CASE("Culling: a station over the planet is hidden from the far side, and not from above")
{
	const double radius = 6.371e6;

	// The camera 400 km up; a station as high on the far side of the planet, and one beside the camera.
	const HorizonOccluder planet{{{0.0, -(radius + 4.0e5), 0.0}, radius}};
	const Jettison::Math::DSphere farSide{{0.0, -2.0 * (radius + 4.0e5), 0.0}, 100.0};
	const Jettison::Math::DSphere beside{{200.0, 0.0, 0.0}, 100.0};

	// How far the horizon is from the camera.
	const double horizon = std::sqrt((radius + 4.0e5) * (radius + 4.0e5) - radius * radius);
	CHECK(Occludes(planet, farSide));
	CHECK_FALSE(Occludes(planet, beside));

	// The planet's own bounds are never hidden by itself, and a camera inside it hides nothing.
	CHECK_FALSE(Occludes(planet, {planet.sphere.centre, radius * 1.001}));
	CHECK_FALSE(Occludes({{{0.0, 0.0, 0.0}, 10.0}}, farSide));

	// A sphere straddling the horizon's plane is not wholly behind it.
	const glm::dvec3 tangent = glm::normalize(glm::dvec3{radius, -horizon, 0.0});
	CHECK_FALSE(Occludes(planet, {tangent * horizon * 1.5, 1.0e5}));
}


TEST_CASE("Culling: a caster a cascade leaves out has no point in the prism its map shadows")
{
	CameraView camera;
	camera.position = {1.496e11, 2.1e6, -6.4e6};
	camera.frameOrigin = camera.position;
	camera.orientation = OrientationFromAngles(-0.2, 0.0, 0.7);
	camera.verticalFov = glm::radians(50.0f);
	camera.nearPlane = 0.5f;
	const glm::dvec3 towardsSun = glm::normalize(glm::dvec3{-0.8, 0.35, 0.45});
	const SunShadows shadows =
	    FitSunShadows(camera, static_cast<float>(kAspect), towardsSun, ShadowSettings{});

	Jettison::Math::Random random{8};
	int culled = 0;
	int kept = 0;
	for (const ShadowCascade &cascade : shadows.cascades)
		for (int trial = 0; trial < 1500; ++trial)
		{
			const double reach = 4.0 * cascade.radius;
			const Jettison::Math::DSphere sphere{
			    glm::dvec3{
			        random.Range(-1.0f, 1.0f), random.Range(-1.0f, 1.0f), random.Range(-1.0f, 1.0f)} *
			        reach,
			    double{random.Range(0.01f, 0.5f)} * cascade.radius};
			if (CastsInto(cascade, sphere))
			{
				++kept;
				continue;
			}
			++culled;
			for (const glm::dvec3 &point : VolumePoints(sphere))
			{
				const glm::dvec4 map = glm::dmat4{cascade.matrix} * glm::dvec4{point, 1.0};
				CAPTURE(trial);
				REQUIRE_FALSE((std::abs(map.x) <= 1.0 && std::abs(map.y) <= 1.0 && map.z >= 0.0));
			}
		}
	CHECK(culled > 1000);
	CHECK(kept > 200);

	// A planet beside a cascade, out of the sun's way, is left out of it; the same planet between the
	// sun and the cascade is in it, as is a caster however far sunwards, and not one beyond its far
	// side.
	const double radius = 6.371e6;
	const glm::dvec3 across = glm::normalize(glm::cross(towardsSun, glm::dvec3{0.0, 1.0, 0.0}));
	for (const ShadowCascade &cascade : shadows.cascades)
	{
		const glm::dvec3 center{
		    glm::inverse(glm::dmat4{cascade.matrix}) * glm::dvec4{0.0, 0.0, 0.5, 1.0}};
		CHECK_FALSE(CastsInto(
		    cascade, {center - towardsSun * (radius * 0.5) + across * (radius + 4.0e5), radius}));
		CHECK(CastsInto(cascade, {center + towardsSun * (radius + 4.0e5), radius}));
		// The float matrix's rounding across the sun grows with the distance: over the close map's
		// metre or so a thousand kilometres sunwards is as far as a point stays on its square.
		const double sunwards = &cascade == &shadows.cascades[kCloseShadowMap] ? 1.0e6 : 1.0e9;
		CHECK(CastsInto(cascade, {center + towardsSun * sunwards, 1.0}));
		CHECK_FALSE(CastsInto(cascade, {center - towardsSun * 1.0e4, 1.0}));
	}
}


TEST_CASE("Culling: a level of detail is the coarsest whose projected error is under the threshold")
{
	CameraView camera;
	camera.verticalFov = glm::radians(60.0f);
	camera.nearPlane = 0.5f;
	const LodSelection selection = MakeLodSelection(camera, 1080.0, 1.0);

	// 1080 pixels over twice tan(30 degrees).
	CHECK(selection.pixelsPerRadian == doctest::Approx(1080.0 / (2.0 * std::tan(glm::radians(30.0)))));

	const std::vector<ModelLod> lods{{0, 1, 0.0f}, {1, 1, 0.001f}, {2, 1, 0.004f}, {3, 1, 0.016f}};

	// An error of e metres at distance d covers e * pixelsPerRadian / d pixels: the level whose error
	// times the scale is under d / pixelsPerRadian.
	const double scale = 10.0;
	for (const double distance : {1.0, 10.0, 50.0, 100.0, 500.0, 5000.0})
	{
		const Jettison::Math::DSphere sphere{{0.0, 0.0, -(distance + 10.0)}, 10.0};
		const std::uint32_t chosen = SelectLod(lods, scale, sphere, selection);
		CAPTURE(distance);
		CHECK(ProjectedError(lods[chosen].error * scale, sphere, selection) <= 1.0 + 1e-9);
		if (chosen + 1 < lods.size())
			CHECK(ProjectedError(lods[chosen + 1].error * scale, sphere, selection) > 1.0);
	}

	// From inside the bounds, the distance is the near plane's, and the finest level is drawn.
	CHECK(SelectLod(lods, scale, {{0.0, 0.0, 0.0}, 10.0}, selection) == 0u);

	// Far enough off, the coarsest.
	CHECK(SelectLod(lods, scale, {{0.0, 0.0, -1.0e6}, 10.0}, selection) == 3u);
}


TEST_CASE("Culling: a level of detail is kept inside the hysteresis band and changed outside it")
{
	CameraView camera;
	camera.verticalFov = glm::radians(60.0f);
	camera.nearPlane = 0.5f;
	const LodSelection selection = MakeLodSelection(camera, 1080.0, 1.0);
	const std::vector<ModelLod> lods{{0, 1, 0.0f}, {1, 1, 0.001f}, {2, 1, 0.004f}, {3, 1, 0.016f}};
	const double scale = 10.0;
	const auto at = [](double distance)
	{ return Jettison::Math::DSphere{{0.0, 0.0, -(distance + 10.0)}, 10.0}; };

	// Where level 2's error covers the threshold: further off it is chosen afresh, nearer level 1.
	const double switchDistance = double{lods[2].error} * scale * selection.pixelsPerRadian;
	CHECK(SelectLod(lods, scale, at(switchDistance * 1.05), selection) == 2u);
	CHECK(SelectLod(lods, scale, at(switchDistance * 0.95), selection) == 1u);

	// Nearer, level 2 is kept until its error covers kLodHysteresis pixels; further, level 1 is kept
	// until level 2's covers no more than 1 / kLodHysteresis.
	CHECK(SelectLod(lods, scale, at(switchDistance * 0.95), selection, 2u) == 2u);
	CHECK(SelectLod(lods, scale, at(switchDistance / kLodHysteresis * 1.05), selection, 2u) == 2u);
	CHECK(SelectLod(lods, scale, at(switchDistance / kLodHysteresis * 0.95), selection, 2u) == 1u);
	CHECK(SelectLod(lods, scale, at(switchDistance * 1.05), selection, 1u) == 1u);
	CHECK(SelectLod(lods, scale, at(switchDistance * kLodHysteresis * 0.95), selection, 1u) == 1u);
	CHECK(SelectLod(lods, scale, at(switchDistance * kLodHysteresis * 1.05), selection, 1u) == 2u);

	// Outside the band the choice is made afresh, however far it moves: from the finest to the
	// coarsest at once, and back.
	CHECK(SelectLod(lods, scale, at(1.0e6), selection, 0u) == 3u);
	CHECK(SelectLod(lods, scale, at(1.0), selection, 3u) == 0u);

	// A level the model does not have is no previous level.
	CHECK(SelectLod(lods, scale, at(switchDistance * 0.95), selection, 7u) == 1u);
}


TEST_CASE("Culling: bounds through a transform keep every vertex inside")
{
	const ModelBounds bounds{{0.5f, -0.25f, 0.0f}, 2.0f};
	glm::dmat4 transform{1.0};
	transform = glm::translate(transform, glm::dvec3{1.0e7, -3.0, 4.0});
	transform = glm::rotate(transform, 0.7, glm::normalize(glm::dvec3{1.0, 2.0, 3.0}));
	transform = glm::scale(transform, glm::dvec3{30.0, 6.0, 6.0});
	const Jettison::Math::DSphere sphere = TransformBounds(bounds, transform);
	CHECK(sphere.radius == doctest::Approx(60.0));
	CHECK(MaxScale(transform) == doctest::Approx(30.0));
	CHECK(MinScale(transform) == doctest::Approx(6.0));
	for (const glm::dvec3 &local : SurfacePoints({glm::dvec3{bounds.center}, double{bounds.radius}}))
	{
		const glm::dvec3 world{transform * glm::dvec4{local, 1.0}};
		CHECK(glm::length(world - sphere.centre) <= sphere.radius * (1.0 + 1e-9));
	}

	// A child turned under a parent scaled unevenly is sheared: its longest axis is sqrt(2.5) long,
	// but it stretches along the parent's x by 2, which the bounds still hold.
	const glm::dmat4 sheared = glm::scale(glm::dmat4{1.0}, glm::dvec3{2.0, 1.0, 1.0}) *
	                           glm::rotate(glm::dmat4{1.0}, glm::radians(45.0), glm::dvec3{0, 0, 1});
	CHECK(MaxScale(sheared) >= 2.0);
	const Jettison::Math::DSphere shearedSphere = TransformBounds(bounds, sheared);
	for (const glm::dvec3 &local : SurfacePoints({glm::dvec3{bounds.center}, double{bounds.radius}}))
	{
		const glm::dvec3 world{sheared * glm::dvec4{local, 1.0}};
		CHECK(glm::length(world - shearedSphere.centre) <= shearedSphere.radius * (1.0 + 1e-9));
	}
}


TEST_CASE("Culling: a draw's texels are wanted by its most stretched axis, and by its finest cascade")
{
	CameraView camera;
	camera.verticalFov = glm::radians(60.0f);
	camera.nearPlane = 0.1f;
	const TexelView view = MakeTexelView(camera, 1920.0, 1080.0);

	// A plane ahead scaled 64 across and 1 through: a unit along it covers 64 times the pixels one
	// at a scale of 1 does, where its smallest scale took it for the same.
	const Jettison::Math::DSphere ahead{{0.0, 0.0, -10.0}, 1.0};
	const glm::dmat4 unit{1.0};
	const double plain = TexelPixelsOf(view, ahead, MaxScale(unit));
	CHECK(plain > 0.0);
	CHECK(
	    TexelPixelsOf(view, ahead, MaxScale(glm::scale(unit, glm::dvec3{64.0, 64.0, 1.0}))) ==
	    doctest::Approx(64.0 * plain));

	// Not below what is wanted already, in the view or out of it.
	CHECK(TexelPixelsOf(view, ahead, 1.0, plain / 2.0) == plain);
	CHECK(TexelPixelsOf(view, ahead, 1.0, plain * 2.0) == plain * 2.0);

	// A card 10 km sunwards, behind the camera with the sun behind it: the view draws none of it, and
	// the first cascade, which keeps it, draws it at its own texels, as finely as one beside the
	// camera. Coordinates 0.05 a metre over a 2048 texture sample level 1.29 there, which the want
	// covers; the want by the camera's distance was level 4.
	const SunShadows shadows = FitSunShadows(
	    camera, static_cast<float>(1920.0 / 1080.0), glm::dvec3{0.0, 0.0, 1.0}, ShadowSettings{});
	const ShadowCascade &first = shadows.cascades[0];
	const Jettison::Math::DSphere card{{0.0, 0.0, 1.0e4}, 1.0};
	CHECK(TexelPixelsOf(view, card, MaxScale(unit)) == 0.0);
	REQUIRE(CastsInto(first, card));
	const double cast = CascadeTexelPixels(first, MaxScale(unit));
	CHECK(cast == doctest::Approx(1.0 / first.texelSize));
	CHECK(
	    CascadeTexelPixels(first, MaxScale(glm::scale(unit, glm::dvec3{2.0}))) ==
	    doctest::Approx(2.0 * cast));
	CHECK(WantedTextureLevel(cast / 0.05, 2048, 2048, 12) <= 1);
}


TEST_CASE("Culling: a draw narrower than a pixel in two of its directions is too small to see")
{
	CameraView camera;
	camera.verticalFov = glm::radians(50.0f);
	const LodSelection selection = MakeLodSelection(camera, 480.0, 1.0);
	const auto breadth = [](const glm::dvec3 &scale)
	{ return std::sqrt(3.0) * MiddleScale(glm::scale(glm::dmat4{1.0}, scale)); };
	const auto seen = [&](const glm::dvec3 &scale, double distance)
	{
		// A unit box, its sphere's radius the square root of three, through the scale.
		const double radius = std::sqrt(3.0) * std::max({scale.x, scale.y, scale.z});
		return !TooSmallToSee(
		    breadth(scale), {{0.0, 0.0, -(distance + radius)}, radius}, selection, 1.0);
	};
	CHECK(
	    MiddleScale(glm::scale(glm::dmat4{1.0}, glm::dvec3{0.5, 90.0, 0.02})) == doctest::Approx(0.5));

	// A painted stroke a metre wide and 180 m long on a pad, from a kilometre and a half at 480
	// lines: under a pixel across however long it is. From 300 m, it is seen.
	CHECK_FALSE(seen({0.5, 0.02, 90.0}, 1500.0));
	CHECK(seen({0.5, 0.02, 90.0}, 300.0));

	// The pad's plate it is painted on, as thin and 80 m wide, is seen from as far.
	CHECK(seen({40.0, 0.025, 90.0}, 1500.0));

	// So is anything near the camera, however small.
	CHECK(seen({0.01, 0.01, 0.01}, 0.0));
}


TEST_CASE(
    "Culling: a tree goes over to its parts as the leaves of what it is far off grow on the screen")
{
	constexpr double kGrain = 0.1;
	LodSelection selection;
	selection.pixelsPerRadian = 1000.0;
	const auto share = [&](double distance)
	{ return TreePartsShare(kGrain, {glm::dvec3{0.0, 0.0, -distance}, 0.0}, selection); };
	CHECK(share(kGrain * 1000.0 / kTreePartsFrom + 1.0) == 0.0f);
	CHECK(share(kGrain * 1000.0 / kTreePartsWhole - 1.0) == 1.0f);
	const float between = share(kGrain * 1000.0 / ((kTreePartsFrom + kTreePartsWhole) / 2.0));
	CHECK(between == doctest::Approx(0.5f));
}
