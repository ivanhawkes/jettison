#pragma once

#include <cstdint>
#include <map>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <jettison/geometry/Terrain.h>

#include "Biomes.h"
#include "Terrain.h"

namespace Jettison::Cook
{
// The kinds of plant a terrain names are files here, one a kind, and where each is painted is an image
// a cluster beside the terrain's paint, terrain/<name>/plants/<kind>/r0-c-1.png, of the same size and
// kind (docs/terrain.md, "Plants").
inline constexpr std::string_view kPlantsDirectory = "defs/plants/";
inline constexpr std::string_view kPlantMasks = "plants/";

// Its name is the caller's to set. Throws std::runtime_error naming the path for text that is not one,
// or a value out of range.
Geometry::TerrainPlant ReadPlant(std::string_view text, const std::string &path);

// How much grows at each texel of a tile, a byte a channel, 255 where it is whole.
struct TileCover
{
	// By the terrain's kinds, or with biomes by the channels of the texel's own
	// (Geometry::TerrainBiome).
	TileWeights channels;

	// Which it has any of.
	PlantKinds kinds;

	// The strongest biome of each square, row after row, none without biomes.
	std::vector<std::uint8_t> biomes;

	// Which are in each block or beside it, as far as a plant may look (Geometry::BiomeBlocksOf).
	std::vector<std::uint16_t> blocks;
};

// Where a terrain's plants grow.
class PlantCover
{
  public:
	// Of one kind, by its place in the list, and one cluster.
	using Place = std::pair<std::size_t, GridPlace>;

	// The field and the roads outlive it. The biomes are the source's, with what grows in each: a kind
	// in none of them grows in all, as one of a terrain without does. Throws std::runtime_error naming
	// a kind that grows on a material the terrain does not have, or a biome of too many.
	PlantCover(
	    const TerrainSource &source, std::vector<Geometry::TerrainPlant> plants,
	    std::span<const Biome> biomes, const TerrainField &field, const Roads &roads,
	    std::map<Place, std::vector<std::uint8_t>> masks,
	    std::map<Place, std::vector<std::uint8_t>> biomePaint);

	const std::vector<Geometry::TerrainPlant> &Plants() const
	{
		return m_plants;
	}

	// What grows in each, as the index has it; none without.
	const std::vector<Geometry::TerrainBiome> &Biomes() const
	{
		return m_biomes;
	}

	// What grows on a tile, given what the ground there is of. None on a road or its shoulder.
	TileCover Tile(const GridPlace &tile, const TileWeights &ground) const;

	// The kinds that want water of which the terrain, by its path, has none.
	std::vector<std::string> Warnings(const std::string &path) const;

  private:
	// One that grows at a place by its place in the list, and the share of it a biome has, none for one
	// of no biome.
	struct Growing
	{
		std::size_t plant;
		std::optional<float> share;
	};

	TerrainSource m_source;
	std::vector<Geometry::TerrainPlant> m_plants;
	std::vector<Geometry::TerrainBiome> m_biomes;

	// By biome, or all there are where there is none, in the order of their channels.
	std::vector<std::vector<Growing>> m_growing;
	TerrainBiomes m_where;
	const TerrainField &m_field;
	const Roads &m_roads;
	std::map<Place, std::vector<std::uint8_t>> m_masks;
};

// A tile's samples, a texel each: its height in red, its high byte, and green, of the terrain's range
// from lowest to highest, and its normal's x and z in blue and alpha, from -1 to 1.
TextureLevel HeightImage(const TerrainField &field, const GridPlace &tile, std::uint32_t squares);
} // namespace Jettison::Cook
