#pragma once

#include <glm/glm.hpp>

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

#include <jettison/render/Clusters.h>

namespace Jettison::Render
{

// The frame's decals (docs/rendering.md, "Decals") as decals.glsl has them, whose functions these are,
// compiled as C++.

// One of the frame's, std430: decals.glsl's Decal.
struct GpuDecal
{
	// From render space to the box, a row for each of its axes.
	glm::vec4 across{0.0f};
	glm::vec4 up{0.0f};
	glm::vec4 outward{0.0f};

	// xy: how many times its picture goes across the box and up it, z: how much of it shows.
	glm::vec4 laid{1.0f, 1.0f, 1.0f, 0.0f};

	// x: where its material's block starts in the frame's material buffer.
	glm::uvec4 material{0u};
};
static_assert(sizeof(GpuDecal) == 80);
static_assert(offsetof(GpuDecal, up) == 16);
static_assert(offsetof(GpuDecal, outward) == 32);
static_assert(offsetof(GpuDecal, laid) == 48);
static_assert(offsetof(GpuDecal, material) == 64);

// The head of the frame's decals, which they follow (decals.glsl's DecalList).
struct GpuDecalHead
{
	std::uint32_t inView{0};
	std::uint32_t mirrored{0};
	glm::uvec2 padding{0u};
};
static_assert(sizeof(GpuDecalHead) == 16);

// The head of the slabs the decals of a ray's hit are found by, which their bits follow (decals.glsl's
// DecalSlabs).
struct GpuDecalSlabs
{
	glm::vec4 from{0.0f};
	glm::vec4 perMetre{0.0f};
	std::uint32_t words{0};
	std::uint32_t padding[3]{};
};
static_assert(sizeof(GpuDecalSlabs) == 48);
static_assert(offsetof(GpuDecalSlabs, words) == 32);

// Of what a decal's box is within, in the camera's space.
struct DecalReach
{
	glm::vec3 centre{0.0f};
	glm::vec3 extent{0.0f};
};

// The slabs of the decals, in their order, and their bits, in place of those there were.
GpuDecalSlabs SlabDecals(std::span<const DecalReach> decals, std::vector<std::uint32_t> &bits);

// Whether the slabs find a decal at a place.
bool SlabsHold(
    const GpuDecalSlabs &slabs, std::span<const std::uint32_t> bits, std::size_t decal,
    const glm::vec3 &at);

// A box's three rows, given what takes it, from -1 to 1 along each axis, to the world, and where the
// camera is; the rest of the decal is the renderer's to give.
GpuDecal PackDecal(const glm::dmat4 &world, const glm::dvec3 &camera);

// How much of a decal a surface with a normal takes at a depth in its box, from -1 to 1.
float DecalShare(const glm::vec3 &normal, const GpuDecal &decal, float depth);

// Whether a cluster lists the decal: always where any of the box is in it, and at times off its edge.
bool DecalReachesCluster(const GpuDecal &decal, const glm::mat3 &view, const ClusterBox &bounds);

} // namespace Jettison::Render
