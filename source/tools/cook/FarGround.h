#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>
#include <vector>

#include <glm/vec4.hpp>

#include "Terrain.h"
#include "Texture.h"

namespace Jettison::Cook
{
// How ground looks from far off (docs/terrain.md, "Far off"): an image a tile of its colour, which its
// materials make as the ground's program blends them near, but in which nothing repeats; and in its
// alpha its occlusion, the mean of its materials' times how much of the sky each place sees.

// The most texels along a side of a cluster's far image: two metres each at a kilometre a cluster.
inline constexpr std::uint32_t kClusterFarTexels = 512;

// What far ground is made of a library material by: its colour map at the level its samples are taken
// at, in linear light and by its tint, with its height in the alpha.
struct FarMaterial
{
	double repeat{1.0};
	float relief{0.0f};
	std::uint32_t width{1};
	std::uint32_t height{1};
	std::vector<glm::vec4> texels{glm::vec4{1.0f}};

	// The mean of its orm map's.
	float occlusion{1.0f};
};

// Of the files of its colour and orm maps, either empty for a material with none, for paint whose
// texels are so many metres.
FarMaterial ReadFarMaterial(
    const GroundLayer &layer, std::span<const std::byte> colorMap, std::span<const std::byte> ormMap,
    double paintTexel);

// How much of the sky each corner of a tile's squares sees above the slope it is on, from nought to
// one, row after row, by the ground within a tile's side of it and kSkyReach.
std::vector<float> SkySeen(
    const TerrainSource &source, const TerrainField &field, const GridPlace &tile);

// A tile's far image, level by level, of its weights' side, sRGB with a linear alpha. Its materials are
// given by their places in the terrain's list, and what each of that list is made by, null for one the
// tile does not have. On the line two tiles meet on, both have the same at every level.
std::vector<TextureLevel> FarImage(
    const TerrainSource &source, const GridPlace &tile, const TileWeights &weights,
    std::span<const std::uint8_t> materials, std::span<const FarMaterial *const> made,
    std::span<const float> sky);

// A cluster's, from its tiles', row after row, each at the finest level at which they come to
// kClusterFarTexels at most. Throws std::runtime_error for tiles that are not all of a size.
std::vector<TextureLevel> ClusterFarImage(
    std::span<const std::vector<TextureLevel>> tiles, std::uint32_t across);
} // namespace Jettison::Cook
