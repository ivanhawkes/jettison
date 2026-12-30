#include <jettison/render/PostProcess.h>

#include <jettison/scene/Components.h>
#include <jettison/scene/Sequence.h>

namespace Jettison::Render
{
// The shaders' own source, as C++: post.glsl is written in the subset of GLSL that GLM accepts.
namespace Glsl
{
using namespace glm;
#include "post.glsl"
} // namespace Glsl

static_assert(Glsl::kNoSeed == 0xffffu);
static_assert(Glsl::kBloomLevels == int{kBloomLevels});
static_assert(Glsl::kFloodSteps == int{kFloodSteps});
static_assert(Glsl::kDofTile == int{kLensTile});
static_assert(Glsl::kStencilUnprocessed == kStencilUnprocessed);

std::uint8_t StencilBits(const Scene::MaskComponent *mask, bool outlined)
{
	std::uint32_t bits = outlined ? kStencilOutlined : 0u;
	if (mask != nullptr)
	{
		if (mask->cockpit)
			bits |= kStencilCockpit;
		if (mask->unprocessed)
			bits |= kStencilUnprocessed;
		bits |= (std::uint32_t{mask->game} & 31u) << kStencilGameShift;
	}
	return static_cast<std::uint8_t>(bits);
}


std::uint32_t ObjectId(std::uint32_t draw, std::uint32_t outline)
{
	const std::uint32_t object = draw < kMaxObjectIds ? draw + 1 : 0u;
	const std::uint32_t mark = outline < kMaxOutlines ? outline + 1 : 0u;
	return object | (mark << 16);
}


std::uint32_t SweepTile(std::uint32_t height)
{
	return static_cast<std::uint32_t>(Glsl::SweepTile(static_cast<int>(height)));
}


std::vector<glm::uvec2> BloomExtents(glm::uvec2 frame)
{
	std::vector<glm::uvec2> extents;
	glm::uvec2 extent = frame;
	for (int level = 0; level < Glsl::kBloomLevels; ++level)
	{
		extent = glm::max(extent / 2u, glm::uvec2{1u});
		extents.push_back(extent);
	}
	return extents;
}

namespace Post
{
int FloodStride(int step)
{
	return Glsl::FloodStride(step);
}


bool LensSupported(float fNumber, float focus, float verticalScale)
{
	const float focal = Glsl::DofFocalLength(verticalScale);
	return fNumber >= Scene::kLeastFNumber && fNumber <= Scene::kMostFNumber &&
	       focal >= Scene::kShortestFocalLength && focal <= Scene::kLongestFocalLength &&
	       focus >= Scene::kNearestFocusFocalLengths * focal;
}
} // namespace Post
} // namespace Jettison::Render
