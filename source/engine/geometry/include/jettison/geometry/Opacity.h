#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include <glm/glm.hpp>

#include <jettison/geometry/Cook.h>

// Where a cut-out primitive's triangles are there and where they are not, baked by the cook for the
// device to look up in place of a ray looking into the texture (docs/rendering.md, "Opacity
// micromaps").
namespace Jettison::Geometry
{
class GltfFile;
struct MaterialDefinition;

// What cuts a material out: its base colour's texture and the role of the set it is read through, the
// alpha the texture's is multiplied by, and mesh's alphaTest.
struct CutOut
{
	std::string texture;
	std::string uv;
	float alpha{1.0f};
	glm::vec2 test{0.0f};
};

// None for a material that is not cut out by a texture that stays as it is: of another program than
// mesh, whole, with no texture, or animating what cuts it out.
std::optional<CutOut> CutOutOf(const MaterialDefinition &material);

// What tells one from another: a bake is good for a material of the hash it was made with.
std::uint64_t HashOf(const CutOut &cutOut);

// A level of a texture's alpha, a byte a texel, row by row.
struct AlphaLevel
{
	std::uint32_t width{0};
	std::uint32_t height{0};
	std::vector<std::uint8_t> alpha;
};

// The most times a triangle's edges are halved: 4096 micro-triangles, more than the specification asks
// of a device, so the renderer asks it (ChoosePaths).
inline constexpr std::uint32_t kMostOpacitySubdivision = 6;

// A primitive's triangles, as VK_EXT_opacity_micromap has them: each has two bits a micro-triangle,
// along the curve Vulkan orders them by, or is all one state.
struct OpacityPart
{
	std::uint32_t mesh{0};
	std::uint32_t primitive{0};

	// The hash of what cuts it out (HashOf).
	std::uint64_t cutOut{0};

	// By triangle, its place in subdivisions, or its one state, as -1 less the state
	// (VkOpacityMicromapSpecialIndexEXT).
	std::vector<std::int32_t> indices;

	// How often each triangle with micro-triangles has its edges halved, and their states in turn, each
	// triangle's from a byte of its own.
	std::vector<std::uint8_t> subdivisions;
	std::vector<std::byte> states;

	bool operator==(const OpacityPart &) const = default;
};

// A model's opacity file, <name>.opacity beside its cooked GLB, whose cook key it repeats.
struct OpacityFile
{
	std::string cookKey;
	std::vector<OpacityPart> parts;

	bool operator==(const OpacityFile &) const = default;
};

// How many bytes the states of a triangle whose edges are halved so often take.
std::size_t OpacityBytes(std::uint32_t subdivision);

// The place of a micro-triangle, by the barycentrics of a point in it, along that curve (the reference
// code of VK_EXT_opacity_micromap).
std::uint32_t MicroTriangleIndex(float u, float v, std::uint32_t subdivision);

// Whether a triangle of a part is there at a hit's barycentrics; none where the ray must look.
std::optional<bool> OpacityAt(const OpacityPart &part, std::size_t triangle, float u, float v);

// The bake of a primitive of a cooked model, by its texture's levels: there, or not, where every place
// in the micro-triangle is, at every level a ray reads it at, from the finest to the one whose texels
// are kOpacityBreadth broad; else the ray looks. A micro-triangle is about a texel of that coarsest
// level. None for a primitive with no such texture coordinates, or whose vertices' colours thin it.
//
// shortcut: a broader ray, one that starts further off, is answered as at that level; bake a coarser
// one too when distant foliage in shadow looks sharper than its texture's level.
std::optional<OpacityPart> BakeOpacity(
    const GltfFile &model, std::uint32_t mesh, std::uint32_t primitive, const CutOut &cutOut,
    std::span<const AlphaLevel> levels, const ParallelFor &parallelFor = {});

std::vector<std::byte> WriteOpacityFile(const OpacityFile &file);

// Throws std::runtime_error naming the file for bytes that are not one, cut short or with bytes left
// over, and for an index, a subdivision or a count of states out of range.
OpacityFile ReadOpacityFile(std::span<const std::byte> bytes, std::string_view name);
} // namespace Jettison::Geometry
