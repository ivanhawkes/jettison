#pragma once

#include <glm/glm.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>

#include <jettison/render/Camera.h>

namespace Jettison::Render
{
// The depth pyramid the camera's meshlets are culled against (docs/rendering.md, "Occlusion culling"):
// its layout, the views it is read through, and its test on the CPU, which is
// assets/shaders/include/depth_pyramid.glsl compiled as C++, the source the task stage runs.

// Which of the meshlets the view keeps a pass draws, by what hides them: depth_pyramid.glsl's
// kOcclusionOff and the rest.
enum class MeshletOcclusion : std::uint32_t
{
	// Every one: a frame with no occlusion culling, and every shadow cascade.
	Off,
	// Before this frame's pyramid is built: those the last frame's does not hide.
	Early,
	// After it: the rest, but for those it hides.
	Late,
	// The opaque pass's: every one this frame's pyramid does not hide.
	Shown,
};

inline constexpr std::uint32_t kPyramidLevels = 14;

// The invocations along each axis of a workgroup of depth_pyramid.comp.
inline constexpr std::uint32_t kPyramidGroupSize = 8;

// The levels of a view's pyramid, finest first, down to one texel: each its first texel's place in the
// buffer (x) and its width and height (y, z), a depth a texel.
struct PyramidLayout
{
	std::array<glm::uvec4, kPyramidLevels> levels{};
	std::uint32_t levelCount{0};
	std::uint32_t texels{0};
};

// The viewport in pixels, neither side 0.
PyramidLayout MakePyramidLayout(const glm::uvec2 &viewport);

// depth_pyramid.glsl's PyramidView, std140.
struct GpuPyramidView
{
	alignas(16) glm::mat4 view{1.0f};
	alignas(16) glm::vec4 lens{0.0f};
	alignas(16) glm::uvec4 address{0u};
};
static_assert(sizeof(GpuPyramidView) == 96);
static_assert(offsetof(GpuPyramidView, lens) == 64);
static_assert(offsetof(GpuPyramidView, address) == 80);

// The view of a pyramid drawn by one camera, with its projection, for spheres in another's render
// space, the camera's own among them. What stood still between the two is taken to have done so in the
// frame each camera moves in (CameraView::frameOrigin), so a body in orbit is where it was. The
// address is its buffer's on the device.
GpuPyramidView MakePyramidView(
    const CameraView &drawn, const glm::mat4 &projection, const CameraView &camera,
    std::uint64_t address);

// Whether the pyramid, its depths laid out as the layout has them, hides a sphere (xyz its centre in
// the view's render space, w its radius).
bool PyramidHidesSphere(
    const glm::vec4 &sphere, const GpuPyramidView &view, const glm::uvec2 &viewport,
    const PyramidLayout &layout, std::span<const float> depths);
} // namespace Jettison::Render
