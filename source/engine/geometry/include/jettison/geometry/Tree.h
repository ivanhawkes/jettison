#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include <glm/ext/quaternion_float.hpp>
#include <glm/vec3.hpp>

#include <jettison/geometry/GltfFile.h>

namespace Jettison::Geometry
{
// A tree of parts (docs/trees.md, "A tree's file"): a trunk and a few branches, each stored once and
// placed many times. A cooked tree is a model like any other, of the tree far off, merged into one
// mesh, in its default scene; its parts are in a scene of their own, which nothing but ReadTree looks
// at.
inline constexpr std::string_view kTreePartsScene = "tree-parts";

// A source's node of this prefix is not the tree's: its mesh is what stands far off for the mesh named
// by the rest of its name.
inline constexpr std::string_view kFarNodePrefix = "far-";

// Where the cook writes the material of a cooked tree's pictures (docs/trees.md), by its model's path.
std::string TreePicturesPath(std::string_view model);

// Where a part stands in the tree.
struct TreePlace
{
	glm::vec3 at{0.0f};
	glm::quat turn{1.0f, 0.0f, 0.0f, 0.0f};
	float scale{1.0f};
};

struct TreePart
{
	// By its index in the file.
	std::size_t mesh{0};
	std::vector<TreePlace> places;
};

// The raw GLB of the tree a glTF's scene is, for CookModel: its parts the meshes of its nodes, each
// node a place of one, at rest, whatever bones they hang from. The far mesh is all of them merged, by
// the meshes of the far- nodes where there are any, and a warning is logged where they have not the
// area of those they stand for. Throws std::runtime_error naming the source for a
// mesh with no normals or an attribute the parts do not keep (all but one set of texture coordinates
// and one of colours), a place not of one scale, a far- node naming no part, or an image within the
// file.
std::vector<std::byte> WriteTree(const GltfFile &source);

// The parts of a cooked tree, in their meshes' order; none for a model that is not one. Throws
// std::runtime_error naming the file for places not of one scale.
std::vector<TreePart> ReadTree(const GltfFile &file);
} // namespace Jettison::Geometry
