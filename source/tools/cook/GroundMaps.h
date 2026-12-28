#pragma once

#include <array>
#include <compare>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <glm/vec2.hpp>
#include <glm/vec3.hpp>
#include <glm/vec4.hpp>

#include "FarGround.h"
#include "Roads.h"
#include "Terrain.h"

namespace Jettison::Cook
{
// Maps laid over the ground (docs/terrain.md, "Maps laid over it"): pictures of its colour and of which
// way it faces, from a terrain tool or a brush, over all of a terrain, a cluster or a tile, each finer
// one over the coarser. They lie over its materials and do not replace them.

enum class MapKind : std::uint8_t
{
	Color,
	Normal
};

// How much of the terrain a map is over: coarser first, as they are laid.
enum class MapReach : std::uint8_t
{
	Whole,
	Cluster,
	Tile
};

struct MapPlace
{
	MapReach reach{MapReach::Whole};

	// Its cluster's or its tile's, nought for the whole.
	GridPlace place;

	auto operator<=>(const MapPlace &) const = default;
};

// What a map is by its file's name within kMapsDirectory and without its extension, whole-color,
// clusters/r0-c0-normal or tiles/r3-c7-color, and none for any other name.
std::optional<std::pair<MapKind, MapPlace>> MapNamed(std::string_view name);

// The most texels along a side of what a tile is given of its maps, and of a map.
inline constexpr std::uint32_t kMostLaidTexels = 4096;
inline constexpr std::uint32_t kMostMapTexels = 8192;

// A terrain's maps of one kind.
class GroundMaps
{
  public:
	using Files = std::map<MapPlace, std::string>;
	using Reader = std::function<std::vector<std::byte>(const std::string &file)>;
	using Loop = std::function<void(std::size_t count, const std::function<void(std::size_t)> &body)>;

	// What a tile has of them: how many texels along a side, none for a tile that nothing covers, and a
	// key of all that decides them but what the ground is laid of.
	struct Laid
	{
		std::uint32_t side{0};
		std::uint64_t key{0};
	};

	// Every map is read here, and again when it is laid: a world's, all held at once, would be many
	// gigabytes. shortcut: each time the cook runs, as the terrain's other images are; keep the hashes
	// in the record once a world has hundreds. Throws std::runtime_error naming the file for one of
	// ground the terrain does not have, or that cannot be read.
	GroundMaps(
	    MapKind kind, const TerrainSource &source, std::span<const GridPlace> tiles, const Roads &roads,
	    const Files &files, Reader read, const Loop &loop);
	~GroundMaps();

	Laid On(const GridPlace &tile) const;

	// What is laid at each texel of a tile, so many a side, row after row: a colour in linear light, or
	// the mean of the normals there by the world's axes, times how much it covers, and that. On the
	// line two tiles meet on, both have the same.
	std::vector<glm::vec4> Lay(const GridPlace &tile, std::uint32_t side, const Loop &loop) const;

	// Adds a tile to what Warnings judges its maps by, given its ground, what lies on it and the mean
	// colours of that, by their places in the terrain's list.
	void Judge(
	    const GridPlace &tile, const Geometry::TerrainPatch &patch, const TileWeights &weights,
	    std::span<const glm::vec3> means) const;

	// What looks wrong with the maps, by the tiles judged.
	std::vector<std::string> Warnings() const;

  private:
	struct Map;
	struct Pictures;

	// What is laid at a place times how much it covers, and that; and the finest map there.
	struct Sample
	{
		glm::dvec4 value{0.0};
		const Map *pMap{nullptr};
	};

	// The map of a reach that covers any of a tile, or null.
	const Map *At(MapReach reach, const GridPlace &tile) const;
	Pictures PicturesOf(const GridPlace &tile) const;

	// By x and z in squares over the whole terrain, over a breadth of so many.
	Sample LaidAt(
	    const Pictures &pictures, const GridPlace &tile, const glm::dvec2 &place, double breadth) const;

	// How much is left of a map of a cluster or a tile, near one that has none.
	double Fade(const Map &map, const glm::dvec2 &place) const;
	std::uint64_t KeyOf(const Map &map, const GridPlace &tile) const;

	MapKind m_kind;
	TerrainSource m_source;

	// How much of them shows.
	double m_shows;
	Reader m_read;
	std::map<MapPlace, std::unique_ptr<Map>> m_maps;

	// The terrain's clusters and tiles.
	std::set<MapPlace> m_ground;
	std::map<GridPlace, Laid> m_laid;

	// How much a tile's roads and their shoulders leave of the maps, as its weights lie, for one with
	// any.
	std::map<GridPlace, std::vector<std::uint8_t>> m_left;
};

} // namespace Jettison::Cook
