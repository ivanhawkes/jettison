#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <map>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <glm/vec2.hpp>

#include <jettison/geometry/Terrain.h>
#include <jettison/math/Random.h>

#include "Terrain.h"
#include "Water.h"

namespace Jettison::Cook
{
// The biomes a terrain names are files here, one a biome, and where each is painted is an image a
// cluster beside the terrain's paint, terrain/<name>/biomes/<biome>/r0-c-1.png, of a texel a square
// (docs/terrain.md, "Biomes").
inline constexpr std::string_view kBiomesDirectory = "defs/biomes/";
inline constexpr std::string_view kBiomeMasks = "biomes/";
inline constexpr std::uint32_t kBiomeTexels = 1;

// A kind of plant that grows in a biome, and how much of its own density it has there.
struct BiomePlant
{
	std::string plant;
	float share{1.0f};
};

struct Biome
{
	std::string name;
	std::vector<BiomePlant> grows;
};

// Its name is the caller's to set. Throws std::runtime_error naming the path for text that is not one,
// or a value out of range.
Biome ReadBiome(std::string_view text, const std::string &path);

// Where a terrain's biomes are: by their rules and then by paint, which wins.
class TerrainBiomes
{
  public:
	// Of one biome, by its place in the source's list, and one cluster.
	using Place = std::pair<std::size_t, GridPlace>;

	// The field outlives it.
	TerrainBiomes(
	    const TerrainSource &source, const TerrainField &field,
	    std::map<Place, std::vector<std::uint8_t>> paint);

	// On one tile, at a texel of its paint whose ground leans so many degrees and is so high.
	class OnTile
	{
	  public:
		// The biomes outlive it.
		OnTile(const TerrainBiomes &biomes, const GridPlace &tile);

		// One of those there, by chance, as often as there is of it: what stands on one texel is of one
		// biome, and two that meet are mixed. A texel on a join has the same from either tile.
		std::uint8_t At(std::int64_t row, std::int64_t column, double lean, double height) const;

		// The one there is most of, which no chance has a part in.
		std::uint8_t StrongestAt(
		    std::int64_t row, std::int64_t column, double lean, double height) const;

		// How much there is of each, in all one.
		using Shares = std::array<double, Geometry::kMostTerrainBiomes>;

		// How often At would take each, were it asked many times.
		Shares MixAt(std::int64_t row, std::int64_t column, double lean, double height) const;

	  private:
		glm::dvec2 PlaceAt(std::int64_t row, std::int64_t column) const;

		// The same at every cook and from either tile of a join.
		Math::Random ChanceAt(std::int64_t row, std::int64_t column) const;

		// Its paint being that so many squares aside.
		Shares SharesAt(
		    std::int64_t row, std::int64_t column, double lean, double height,
		    const glm::dvec2 &aside) const;

		const TerrainBiomes &m_biomes;
		GridPlace m_tile;

		// By biome, of one that goes by water: how far off it is, in metres.
		std::vector<std::vector<double>> m_shores;
	};

  private:
	TerrainSource m_source;
	const TerrainField &m_field;
	std::map<Place, std::vector<std::uint8_t>> m_paint;
};
} // namespace Jettison::Cook
