#include <jettison/render/Temporal.h>

#include <glm/gtc/constants.hpp>
#include <glm/gtc/quaternion.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <limits>

namespace Jettison::Render
{
// The shaders' own source, as C++: temporal.glsl is written in the subset of GLSL that GLM accepts.
namespace Glsl
{
using namespace glm;
#include "temporal.glsl"
} // namespace Glsl

namespace
{
constexpr std::uint32_t kPhases{Glsl::kTemporalPhases};
static_assert(kMostGone == Glsl::kMostGone);

constexpr std::size_t kBoxCorners = 8;

// How near the camera's own plane a box's edge is followed on its way behind it, in metres.
constexpr float kLeastBoxDepth = 1.0e-3f;

// No two samples are taken as nearer in time than this: two at one time turn by a rounding.
constexpr double kLeastCutSeconds = 1.0e-4;

// How far the camera moved between two frames, in metres, measured in the system or from the frame's
// origin, whichever is less, so neither a fast platform it rides nor another taken as the origin moves
// it.
double MovedBetween(const CameraView &last, const CameraView &now)
{
	const CameraStep step = StepBetween(last, now, 0.0);
	return std::min(glm::length(step.inSystem), glm::length(step.fromOrigin));
}


// More of the camera than this taken by a sequence, or given back, within a frame is no blend.
constexpr float kMostBlended = 0.5f;


// An index's digits in the base, mirrored about the point.
float RadicalInverse(std::uint32_t index, std::uint32_t base)
{
	const float digit = 1.0f / static_cast<float>(base);
	float place = digit;
	float value = 0.0f;
	for (; index != 0; index /= base, place *= digit)
		value += static_cast<float>(index % base) * place;
	return value;
}
} // namespace


glm::vec2 TemporalJitter(std::uint32_t index)
{
	return SampleJitter(index % kPhases);
}


glm::vec2 SampleJitter(std::uint32_t index)
{
	// From 1: the sequence's first is the corner in both.
	const std::uint32_t phase = index + 1;
	return glm::vec2{RadicalInverse(phase, 2), RadicalInverse(phase, 3)} - 0.5f;
}


glm::mat4 Jittered(glm::mat4 projection, const glm::vec2 &jitter, const glm::vec2 &viewport)
{
	// Clip space's w is minus the view's z, which this column is multiplied by.
	projection[2][0] -= 2.0f * jitter.x / viewport.x;
	projection[2][1] -= 2.0f * jitter.y / viewport.y;
	return projection;
}


double TurnBetween(const CameraView &last, const CameraView &now)
{
	const double turned =
	    glm::angle(glm::normalize(glm::conjugate(last.orientation) * now.orientation));
	return std::min(turned, glm::two_pi<double>() - turned);
}


bool CameraCut(const CameraView &last, const CameraView &now, double seconds)
{
	return CameraJumped(last, now) ||
	       TurnBetween(last, now) > kCutTurn * std::max(seconds, kLeastCutSeconds);
}


bool PictureCut(const CameraView &last, const CameraView &now, double seconds)
{
	return now.cut || std::abs(now.staged - last.staged) > kMostBlended ||
	       CameraCut(last, now, seconds) || MovedBetween(last, now) > kCutSpeed * seconds;
}


CameraStep StepBetween(const CameraView &last, const CameraView &now, double seconds)
{
	return {
	    now.position - last.position,
	    (now.position - now.frameOrigin) - (last.position - last.frameOrigin), seconds};
}


bool CameraLeapt(const CameraStep &last, const CameraStep &now)
{
	const double share = now.seconds / last.seconds;
	return std::min(
	           glm::length(now.inSystem - last.inSystem * share),
	           glm::length(now.fromOrigin - last.fromOrigin * share)) > kLeap;
}


bool ViewCut(
    std::optional<CameraStep> &step, const CameraView &last, const CameraView &now, double seconds)
{
	bool cut = PictureCut(last, now, seconds);
	if (seconds <= 0.0)
		return cut;
	const CameraStep went = StepBetween(last, now, seconds);
	cut = cut || (step && CameraLeapt(*step, went));
	step = cut ? std::nullopt : std::optional{went};
	return cut;
}


bool CameraJumped(const CameraView &last, const CameraView &now)
{
	return MovedBetween(last, now) > kCutDistance;
}


glm::vec4 ScreenBounds(
    const CameraView &camera, const glm::mat4 &projection, const glm::dvec3 &centre, double radius,
    const glm::vec2 &viewport)
{
	// Of the box about the sphere along the camera's axes, whose corners are the farthest out at its
	// near or its far side.
	const glm::dvec3 view = glm::conjugate(camera.orientation) * centre;
	const glm::dvec2 depths{-view.z - radius, -view.z + radius};
	if (depths.y <= 0.0)
		return glm::vec4{0.0f};
	if (depths.x <= static_cast<double>(camera.nearPlane))
		return {0.0f, 0.0f, viewport};
	glm::vec4 bounds{0.0f};
	for (glm::length_t axis = 0; axis < 2; ++axis)
	{
		const double scale = projection[axis][axis];
		const auto at = [&](double place, double depth)
		{ return (scale * place / depth * 0.5 + 0.5) * static_cast<double>(viewport[axis]); };
		const auto [least, most] = std::minmax(
		    {at(view[axis] - radius, depths.x), at(view[axis] - radius, depths.y),
		     at(view[axis] + radius, depths.x), at(view[axis] + radius, depths.y)});
		const auto edge = static_cast<double>(viewport[axis]);
		bounds[axis] = static_cast<float>(std::clamp(least, 0.0, edge));
		bounds[axis + 2] = static_cast<float>(std::clamp(most, 0.0, edge));
	}
	return bounds;
}


glm::vec4 ScreenBounds(
    const glm::mat4 &toClip, const glm::vec3 &centre, const glm::vec3 &halfSize,
    const glm::vec2 &viewport)
{
	std::array<glm::vec4, kBoxCorners> corners{};
	for (std::size_t corner = 0; corner < corners.size(); ++corner)
	{
		const glm::vec3 side{
		    (corner & 1u) != 0 ? 1.0f : -1.0f, (corner & 2u) != 0 ? 1.0f : -1.0f,
		    (corner & 4u) != 0 ? 1.0f : -1.0f};
		corners.at(corner) = toClip * glm::vec4{centre + side * halfSize, 1.0f};
	}
	glm::vec2 least{std::numeric_limits<float>::max()};
	glm::vec2 most{std::numeric_limits<float>::lowest()};
	const auto take = [&](const glm::vec4 &clip)
	{
		const glm::vec2 at = (glm::vec2{clip} / clip.w * 0.5f + 0.5f) * viewport;
		least = glm::min(least, at);
		most = glm::max(most, at);
	};
	for (std::size_t from = 0; from < corners.size(); ++from)
	{
		const glm::vec4 &corner = corners.at(from);
		if (corner.w >= kLeastBoxDepth)
			take(corner);

		// And where the edges from it go behind the camera.
		for (const std::size_t axis : {1u, 2u, 4u})
			if (const glm::vec4 &other = corners.at(from ^ axis);
			    corner.w >= kLeastBoxDepth && other.w < kLeastBoxDepth)
				take(glm::mix(corner, other, (corner.w - kLeastBoxDepth) / (corner.w - other.w)));
	}
	if (least.x > most.x)
		return glm::vec4{0.0f};
	return {glm::clamp(least, glm::vec2{0.0f}, viewport), glm::clamp(most, glm::vec2{0.0f}, viewport)};
}
} // namespace Jettison::Render
