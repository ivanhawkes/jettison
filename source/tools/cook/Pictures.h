#pragma once

#include <cstdint>
#include <functional>
#include <vector>

#include <glm/vec3.hpp>

#include <jettison/geometry/GltfFile.h>

#include "Texture.h"

namespace Jettison::Cook
{
// A tree drawn from all round it (picture_frames.glsl), for the picture program, its lengths in metres:
// a square of pictures in one image.
struct Pictures
{
	// The middle of its bounds, half of them along each axis, and the ball about the middle that holds
	// it, which each picture just covers.
	glm::vec3 middle{0.0f};
	glm::vec3 half{0.0f};
	float radius{0.0f};

	// sRGB, and in the alpha whether a leaf is seen, a limb or, where less than half of a texel is
	// covered, nothing.
	std::vector<TextureLevel> colour;

	// The normal across and up the picture, facing who looks, and in the alpha how high it stands
	// towards who looks, from one side of the ball to the other.
	std::vector<TextureLevel> surface;
};

struct PictureMaterial
{
	// By a mesh's texture coordinates, sRGB.
	std::vector<TextureLevel> colour;
	glm::vec3 tint{1.0f};
	bool leaf{false};
	// Whether it reads its mesh's colours.
	bool coloured{true};
};

// The parts of a tree as Geometry::WriteTree has it, by its materials in their order: so many pictures
// a side, each of so many texels a side, a power of two. The same bytes whatever the threads.
Pictures DrawPictures(
    const Geometry::GltfFile &tree, const std::vector<PictureMaterial> &materials, std::uint32_t across,
    std::uint32_t side,
    const std::function<void(std::size_t, const std::function<void(std::size_t)> &)> &parallelFor);
} // namespace Jettison::Cook
