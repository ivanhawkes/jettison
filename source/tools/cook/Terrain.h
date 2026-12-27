#pragma once

#include <compare>
#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include <jettison/geometry/Terrain.h>
#include <jettison/physics/Shape.h>

namespace Jettison::Cook
{
// A terrain's source is terrain/<name>.terrain.yaml, and its heights the images beside it in
// terrain/<name>/, one a cluster by its row and column: r0-c-1.png (docs/terrain.md, "The files").
inline constexpr std::string_view kTerrainExtension = ".terrain.yaml";
inline constexpr std::string_view kTerrainSourceDirectory = "terrain/";
inline constexpr std::string_view kHeightsExtension = ".png";

struct TerrainSource
{
	// What an image's 0 and its 65535 stand for, in metres.
	float lowest{0.0f};
	float highest{0.0f};

	// Between two samples, in metres.
	float spacing{1.0f};

	// Along a tile's side, and the tiles along a cluster's.
	std::uint32_t squares{256};
	std::uint32_t tiles{4};

	// How far the ground drawn may be from its heights, in metres: TerrainPatch::error.
	float error{0.02f};

	// The library material's name.
	std::string material;
};

// Throws std::runtime_error naming the path for text that is not one, or a value out of range.
TerrainSource ReadTerrainSource(std::string_view text, const std::string &path);

// A cluster's or a tile's place in its grid, rows along +Z and columns along +X, below nought behind
// the origin.
struct GridPlace
{
	std::int32_t row{0};
	std::int32_t column{0};

	auto operator<=>(const GridPlace &) const = default;
};

// The name a place's files have, r0-c-1, and the place a name is of, none for any other name.
std::string NameOf(const GridPlace &place);
std::optional<GridPlace> PlaceNamed(std::string_view name);

// An image's 16-bit samples, a side of them given. Throws std::runtime_error naming the image for one
// that is not grey, of 16 bits and of that size.
std::vector<std::uint16_t> ReadHeights(
    std::span<const std::byte> image, const std::string &name, std::uint64_t side);

// A terrain's heights whole, which everything of it is made from, so that what changes them is done
// here once and before any is cut.
class TerrainField
{
  public:
	// The clusters' samples. Throws std::runtime_error for two that meet and differ on a sample they
	// share, naming both by the directory given.
	TerrainField(
	    const TerrainSource &source, std::map<GridPlace, std::vector<std::uint16_t>> clusters,
	    std::string_view directory);

	// The cluster's height field, its corner at the origin.
	Physics::HeightField Cluster(const GridPlace &cluster) const;

	// The tile's samples with a ring of one round them, for its patch, none where the world ends.
	std::vector<std::optional<std::uint16_t>> Tile(const GridPlace &tile) const;

	Geometry::TerrainPatch Patch(const GridPlace &tile) const;

  private:
	std::optional<std::uint16_t> At(std::int64_t row, std::int64_t column) const;

	TerrainSource m_source;

	// Along a cluster's side.
	std::int64_t m_squares;
	std::map<GridPlace, std::vector<std::uint16_t>> m_clusters;
};
} // namespace Jettison::Cook
