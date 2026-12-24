#include <jettison/render/Temporal.h>

#include <algorithm>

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
	// From 1: the sequence's first is the corner in both.
	const std::uint32_t phase = index % kPhases + 1;
	return glm::vec2{RadicalInverse(phase, 2), RadicalInverse(phase, 3)} - 0.5f;
}


glm::mat4 Jittered(glm::mat4 projection, const glm::vec2 &jitter, const glm::vec2 &viewport)
{
	// Clip space's w is minus the view's z, which this column is multiplied by.
	projection[2][0] -= 2.0f * jitter.x / viewport.x;
	projection[2][1] -= 2.0f * jitter.y / viewport.y;
	return projection;
}


bool CameraJumped(const CameraView &last, const CameraView &now)
{
	const double inSystem = glm::length(now.position - last.position);
	const double fromOrigin =
	    glm::length((now.position - now.frameOrigin) - (last.position - last.frameOrigin));
	return std::min(inSystem, fromOrigin) > kCutDistance;
}
} // namespace Jettison::Render
