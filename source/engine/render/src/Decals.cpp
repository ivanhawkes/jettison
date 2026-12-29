#include <jettison/render/Decals.h>

#include <algorithm>

#include <jettison/math/Integer.h>

namespace Jettison::Render
{
namespace Glsl
{
using namespace glm;
#include "decals.glsl"
} // namespace Glsl

static_assert(sizeof(Glsl::Decal) == sizeof(GpuDecal));

namespace
{
constexpr std::uint32_t kBitsPerWord = 32;

// Each decal is taken to be this much larger each way, in metres, than it is, so that no rounding, here
// or on the GPU, puts a place on its edge a slab off.
constexpr float kSlabMargin = 0.01f;


Glsl::Decal ToGlsl(const GpuDecal &decal)
{
	return {decal.across, decal.up, decal.outward, decal.laid, decal.material};
}
} // namespace


GpuDecalSlabs SlabDecals(std::span<const DecalReach> decals, std::vector<std::uint32_t> &bits)
{
	GpuDecalSlabs slabs;
	bits.clear();
	if (decals.empty())
		return slabs;
	glm::vec3 least = decals.front().centre;
	glm::vec3 most = least;
	for (const DecalReach &decal : decals)
	{
		least = glm::min(least, decal.centre - decal.extent - kSlabMargin);
		most = glm::max(most, decal.centre + decal.extent + kSlabMargin);
	}
	const glm::vec3 perMetre = float{Glsl::kDecalSlabs} / (most - least);
	slabs.from = glm::vec4{least, 0.0f};
	slabs.perMetre = glm::vec4{perMetre, 0.0f};
	slabs.words = Math::DivideUp(static_cast<std::uint32_t>(decals.size()), kBitsPerWord);
	bits.resize(std::size_t{3} * Glsl::kDecalSlabs * slabs.words);
	for (std::size_t index = 0; index < decals.size(); ++index)
	{
		const DecalReach &decal = decals[index];
		const glm::vec3 low = (decal.centre - decal.extent - kSlabMargin - least) * perMetre;
		const glm::vec3 high = (decal.centre + decal.extent + kSlabMargin - least) * perMetre;
		for (int axis = 0; axis < 3; ++axis)
		{
			const auto last = std::min(static_cast<std::uint32_t>(high[axis]), Glsl::kDecalSlabs - 1);
			for (auto slab = static_cast<std::uint32_t>(std::max(low[axis], 0.0f)); slab <= last;
			     ++slab)
				bits
				    [(static_cast<std::size_t>(axis) * Glsl::kDecalSlabs + slab) * slabs.words +
				     index / kBitsPerWord] |= 1u << (index % kBitsPerWord);
		}
	}
	return slabs;
}


bool SlabsHold(
    const GpuDecalSlabs &slabs, std::span<const std::uint32_t> bits, std::size_t decal,
    const glm::vec3 &at)
{
	const glm::vec3 slab = (at - glm::vec3{slabs.from}) * glm::vec3{slabs.perMetre};
	for (int axis = 0; axis < 3; ++axis)
	{
		if (!(slab[axis] >= 0.0f && slab[axis] < float{Glsl::kDecalSlabs}))
			return false;
		const std::size_t row =
		    static_cast<std::size_t>(axis) * Glsl::kDecalSlabs + static_cast<std::size_t>(slab[axis]);
		if ((bits[row * slabs.words + decal / kBitsPerWord] >> (decal % kBitsPerWord) & 1u) == 0)
			return false;
	}
	return true;
}


GpuDecal PackDecal(const glm::dmat4 &world, const glm::dvec3 &camera)
{
	const glm::dmat3 toBox = glm::inverse(glm::dmat3{world});
	const glm::dvec3 offset = toBox * (camera - glm::dvec3{world[3]});
	const glm::dmat3 rows = glm::transpose(toBox);
	GpuDecal decal;
	decal.across = glm::vec4{glm::dvec4{rows[0], offset.x}};
	decal.up = glm::vec4{glm::dvec4{rows[1], offset.y}};
	decal.outward = glm::vec4{glm::dvec4{rows[2], offset.z}};
	return decal;
}


float DecalShare(const glm::vec3 &normal, const GpuDecal &decal, float depth)
{
	return Glsl::DecalShare(normal, decal.outward, depth);
}


bool DecalReachesCluster(const GpuDecal &decal, const glm::mat3 &view, const ClusterBox &bounds)
{
	return Glsl::DecalReachesCluster(ToGlsl(decal), view, bounds.minimum, bounds.maximum);
}
} // namespace Jettison::Render
