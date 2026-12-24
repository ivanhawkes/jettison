#include <jettison/render/DepthPyramid.h>

#include <algorithm>

namespace Jettison::Render
{
// The shaders' own source, as C++: depth_pyramid.glsl is written in the subset of GLSL that GLM
// accepts.
namespace Glsl
{
using namespace glm;
#include "depth_pyramid.glsl"
} // namespace Glsl

static_assert(Glsl::kPyramidLevels == kPyramidLevels);
static_assert(Glsl::kOcclusionOff == static_cast<std::uint32_t>(MeshletOcclusion::Off));
static_assert(Glsl::kOcclusionEarly == static_cast<std::uint32_t>(MeshletOcclusion::Early));
static_assert(Glsl::kOcclusionLate == static_cast<std::uint32_t>(MeshletOcclusion::Late));
static_assert(Glsl::kOcclusionShown == static_cast<std::uint32_t>(MeshletOcclusion::Shown));


PyramidLayout MakePyramidLayout(const glm::uvec2 &viewport)
{
	PyramidLayout layout;
	glm::uvec2 size = viewport;
	do
	{
		size = (size + 1u) / 2u;
		layout.levels[layout.levelCount++] = {layout.texels, size, 0u};
		layout.texels += size.x * size.y;
	} while (size != glm::uvec2{1u} && layout.levelCount < kPyramidLevels);
	return layout;
}


GpuPyramidView MakePyramidView(
    const CameraView &drawn, const glm::mat4 &projection, const CameraView &camera,
    std::uint64_t address)
{
	const glm::dvec3 moved =
	    (camera.position - camera.frameOrigin) - (drawn.position - drawn.frameOrigin);
	GpuPyramidView view;
	view.view = RenderViewMatrix(drawn);
	view.view[3] = view.view * glm::vec4{glm::vec3{moved}, 1.0f};
	view.lens = {projection[0][0], projection[1][1], drawn.nearPlane, 1.0f};
	constexpr std::uint32_t kWordBits = 32;
	view.address = {
	    static_cast<std::uint32_t>(address), static_cast<std::uint32_t>(address >> kWordBits), 0u, 0u};
	return view;
}


bool PyramidHidesSphere(
    const glm::vec4 &sphere, const GpuPyramidView &view, const glm::uvec2 &viewport,
    const PyramidLayout &layout, std::span<const float> depths)
{
	Glsl::PyramidView glsl;
	glsl.view = view.view;
	glsl.lens = view.lens;
	glsl.address = view.address;
	const Glsl::PyramidFootprint footprint =
	    Glsl::PyramidFootprintOf(sphere, glsl, glm::vec2{viewport});
	if (footprint.nearest == Glsl::kPyramidNeverHidden)
		return false;
	const glm::uvec4 &level = layout.levels[footprint.level];
	const auto depth = [&](std::uint32_t x, std::uint32_t y)
	{ return depths[Glsl::PyramidTexel(level, x, y)]; };
	const glm::uvec4 &at = footprint.texels;
	return Glsl::PyramidHides(
	    footprint,
	    std::min({depth(at.x, at.y), depth(at.z, at.y), depth(at.x, at.w), depth(at.z, at.w)}));
}
} // namespace Jettison::Render
