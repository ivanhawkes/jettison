#pragma once

#include <glm/glm.hpp>

#include <cstddef>
#include <cstdint>

#include <jettison/render/Camera.h>

namespace Jettison::Render
{
// Temporal anti-aliasing (docs/rendering-effects.md, "Temporal anti-aliasing"): what the renderer gives
// its passes of the last frame, and when there is none to give.

// Where in its pixels the frame of an index is drawn, in pixels off their middles, within a half either
// way: the Halton sequence of 2 and 3, eight places over which any few in a row are spread evenly, and
// then the same again. By the frame's index alone, so a run draws what the last one did.
glm::vec2 TemporalJitter(std::uint32_t index);

// A projection that draws everything that far off, in pixels of the viewport.
glm::mat4 Jittered(glm::mat4 projection, const glm::vec2 &jitter, const glm::vec2 &viewport);

// How many frames of its history a surface may keep (GpuInstanceMotion::frames): as many as the resolve
// lets any; or, of a draw whose screen was drawn again this frame, few enough that the last reading
// does not show through the new one.
inline constexpr float kWholeHistory = 1024.0f;
inline constexpr float kRedrawnHistory = 1.0f;

// Farther than this between two frames, in metres, the camera did not move there but was put there: the
// history is of somewhere else. A vehicle's own speed carries the camera with it
// (CameraView::frameOrigin).
inline constexpr double kCutDistance = 1000.0;

// Whether the camera jumped between two frames, measured both in the system and from the frame's
// origin, so neither a fast platform it rides nor another platform taken as the origin is a jump.
bool CameraJumped(const CameraView &last, const CameraView &now);

// An opaque instance of the view as the last frame had it, beside its GpuInstance (motion.glsl's
// InstanceMotion).
struct GpuInstanceMotion
{
	glm::mat4 lastModel{1.0f};
	std::uint32_t firstVertex{0};
	std::uint32_t vertices{0};
	float frames{0.0f};
	float unused{0.0f};
};
static_assert(sizeof(GpuInstanceMotion) == 80);
static_assert(offsetof(GpuInstanceMotion, firstVertex) == 64);

// What goes before the instances (motion.glsl's Motions).
struct GpuMotions
{
	glm::mat4 lastViewProjection{1.0f};
	glm::vec4 jitter{0.0f};
};
static_assert(sizeof(GpuMotions) == 80);
static_assert(offsetof(GpuMotions, jitter) == 64);
} // namespace Jettison::Render
