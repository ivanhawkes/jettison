#include <jettison/render/Culling.h>

#include <glm/gtc/matrix_access.hpp>

#include <algorithm>
#include <cmath>

namespace Jettison::Render
{
namespace
{
// The cosine past which two of a transform's axes are not at right angles, but sheared: a turn
// built from a float quaternion leaves its axes within about 1e-7 of them, a real shear far past.
constexpr double kShearTolerance = 1.0e-5;
} // namespace


Math::DSphere TransformBounds(const ModelBounds &bounds, const glm::dmat4 &renderTransform)
{
	const glm::dvec3 center{renderTransform * glm::dvec4{glm::dvec3{bounds.center}, 1.0}};
	return {center, double{bounds.radius} * MaxScale(renderTransform)};
}


double MaxScale(const glm::dmat4 &transform)
{
	const glm::dvec3 x{transform[0]};
	const glm::dvec3 y{transform[1]};
	const glm::dvec3 z{transform[2]};
	const double longest = std::max({glm::length(x), glm::length(y), glm::length(z)});

	// Axes at right angles stretch no direction more than the longest of them. A sheared transform
	// (a rotated child of a parent scaled unevenly) can stretch a direction between its axes
	// further, which the root of all nine entries squared bounds from above, so a sphere scaled by
	// it still holds what the transform makes of it.
	const auto square = [](const glm::dvec3 &axis) { return glm::dot(axis, axis); };
	const auto sheared = [&](const glm::dvec3 &a, const glm::dvec3 &b)
	{ return std::abs(glm::dot(a, b)) > kShearTolerance * std::sqrt(square(a) * square(b)); };
	if (sheared(x, y) || sheared(y, z) || sheared(z, x))
		return std::sqrt(square(x) + square(y) + square(z));
	return longest;
}


double MiddleScale(const glm::dmat4 &transform)
{
	std::array<double, 3> scales{
	    glm::length(glm::dvec3{transform[0]}), glm::length(glm::dvec3{transform[1]}),
	    glm::length(glm::dvec3{transform[2]})};
	std::ranges::sort(scales);
	return scales[1];
}


double MinScale(const glm::dmat4 &transform)
{
	return std::min(
	    {glm::length(glm::dvec3{transform[0]}), glm::length(glm::dvec3{transform[1]}),
	     glm::length(glm::dvec3{transform[2]})});
}


Frustum ViewFrustum(const CameraView &camera, double aspect)
{
	const glm::dvec3 right = camera.orientation * glm::dvec3{1.0, 0.0, 0.0};
	const glm::dvec3 up = camera.orientation * glm::dvec3{0.0, 1.0, 0.0};
	const glm::dvec3 forward = camera.orientation * glm::dvec3{0.0, 0.0, -1.0};
	const double tanY = TanHalfFov(camera);
	const double tanX = tanY * aspect;

	// A point at depth d along the view is inside the left side when its offset to the right is more
	// than -d tan(x), which is a plane through the camera with normal right + tan(x) forward.
	const auto side = [](const glm::dvec3 &across, const glm::dvec3 &along, double slope)
	{ return glm::dvec4{glm::normalize(across + along * slope), 0.0}; };
	Frustum frustum;
	frustum.planes[0] = glm::dvec4{forward, -double{camera.nearPlane}};
	frustum.planes[1] = side(right, forward, tanX);
	frustum.planes[2] = side(-right, forward, tanX);
	frustum.planes[3] = side(up, forward, tanY);
	frustum.planes[4] = side(-up, forward, tanY);
	return frustum;
}


bool Occludes(const HorizonOccluder &occluder, const Math::DSphere &sphere)
{
	const double distance = glm::length(occluder.sphere.centre);
	const double radius = occluder.sphere.radius;
	if (distance <= radius || radius <= 0.0)
		return false;
	const glm::dvec3 axis = occluder.sphere.centre / distance;

	// The horizon is the circle the lines of sight graze; its plane is this far along the axis.
	const double horizon = (distance * distance - radius * radius) / distance;
	const double along = glm::dot(sphere.centre, axis);
	if (along - sphere.radius < horizon)
		return false;

	// Inside the cone: the sphere's angle off the axis, and its own angular radius, within the cone's.
	const double offAxis = std::atan2(glm::length(glm::cross(sphere.centre, axis)), along);
	const double extent = std::asin(std::min(sphere.radius / glm::length(sphere.centre), 1.0));
	const double cone = std::asin(radius / distance);
	return offAxis + extent <= cone;
}


bool CastsInto(const ShadowCascade &cascade, const Math::DSphere &sphere)
{
	// The map's x and y run from -1 to 1 and its depth from 1 on the sun's side to 0 on the far side
	// (Shadows.h); each row of the matrix is one of them, its length the units a metre is. What can
	// shadow the map is what reaches into the prism of its square, from its far side sunwards without
	// end, since the shadow pass clamps the depth of what is beyond its sun side.
	const glm::dmat4 matrix{cascade.matrix};
	const auto row = [&](int index) { return glm::dvec3{glm::row(matrix, index)}; };

	// How far outside the square the sphere's centre is across the sun, in metres.
	double outsideSquared = 0.0;
	for (int axis = 0; axis < 2; ++axis)
	{
		const double perMetre = glm::length(row(axis));
		const double value = glm::dot(row(axis), sphere.centre) + matrix[3][axis];
		const double outside = std::max(std::abs(value) - 1.0, 0.0) / perMetre;
		outsideSquared += outside * outside;
	}
	const double radiusSquared = sphere.radius * sphere.radius;
	if (outsideSquared > radiusSquared)
		return false;

	// Over the square, the sphere reaches furthest sunwards where it is nearest the square, by the
	// half chord there; it shadows the map unless even that is beyond the far side.
	const double depth = glm::dot(row(2), sphere.centre) + matrix[3][2];
	const double reach = std::sqrt(radiusSquared - outsideSquared) * glm::length(row(2));
	return depth + reach >= 0.0;
}


LodSelection MakeLodSelection(const CameraView &camera, double viewportHeight, double thresholdPixels)
{
	return {viewportHeight / (2.0 * TanHalfFov(camera)), thresholdPixels, double{camera.nearPlane}};
}


double ProjectedError(double error, const Math::DSphere &sphere, const LodSelection &selection)
{
	const double distance = std::max(glm::length(sphere.centre) - sphere.radius, selection.nearPlane);
	return error * selection.pixelsPerRadian / distance;
}


float TreePartsShare(double grain, const Math::DSphere &sphere, const LodSelection &selection)
{
	const double pixels = ProjectedError(grain, sphere, selection);
	return static_cast<float>(
	    std::clamp((pixels - kTreePartsFrom) / (kTreePartsWhole - kTreePartsFrom), 0.0, 1.0));
}


bool TooSmallToSee(
    double breadth, const Math::DSphere &sphere, const LodSelection &selection, double pixels)
{
	return ProjectedError(2.0 * breadth, sphere, selection) < pixels;
}


std::uint32_t SelectLod(
    std::span<const ModelLod> lods, double scale, const Math::DSphere &sphere,
    const LodSelection &selection, std::optional<std::uint32_t> previous)
{
	const auto projected = [&](std::size_t level)
	{ return ProjectedError(double{lods[level].error} * scale, sphere, selection); };
	if (previous && *previous < lods.size())
	{
		const std::size_t level = *previous;
		const bool fineEnough = projected(level) <= selection.thresholdPixels * kLodHysteresis;
		const bool coarserTooCoarse = level + 1 == lods.size() ||
		                              projected(level + 1) > selection.thresholdPixels / kLodHysteresis;
		if (fineEnough && coarserTooCoarse)
			return *previous;
	}
	for (std::size_t level = lods.size(); level-- > 1;)
		if (projected(level) <= selection.thresholdPixels)
			return static_cast<std::uint32_t>(level);
	return 0;
}


TexelView MakeTexelView(const CameraView &camera, double width, double height)
{
	const double rows = std::max(height, 1.0);
	const double aspect = width / rows;
	const double tangent = TanHalfFov(camera);
	TexelView view;
	view.frustum = ViewFrustum(camera, aspect);
	view.rotation = glm::dmat3{glm::mat3{RenderViewMatrix(camera)}};
	view.pixelsAtMetre =
	    0.5 * rows / tangent * std::sqrt(1.0 + tangent * tangent * (1.0 + aspect * aspect));
	view.nearPlane = camera.nearPlane;
	return view;
}


double TexelPixelsOf(
    const TexelView &view, const Math::DSphere &bounds, const glm::dmat4 &renderTransform)
{
	if (!Intersects(view.frustum, bounds))
		return 0.0;
	const double depth = -(view.rotation * bounds.centre).z - bounds.radius;
	return view.pixelsAtMetre * MaxScale(renderTransform) / std::max(depth, view.nearPlane);
}


double CascadeTexelPixels(const ShadowCascade &cascade, const glm::dmat4 &renderTransform)
{
	if (!(cascade.texelSize > 0.0f))
		return 0.0;
	return MaxScale(renderTransform) / double{cascade.texelSize};
}
} // namespace Jettison::Render
