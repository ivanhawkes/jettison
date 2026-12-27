#pragma once

#include <glm/vec2.hpp>
#include <glm/vec3.hpp>

#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace Jettison::Geometry
{
// A tile of a terrain: a model of its own, from its corner of least X and Z.
struct TerrainTile
{
	// Over the whole terrain, along +Z and +X, below nought behind its origin.
	std::int32_t row{0};
	std::int32_t column{0};
	std::string model;
};

// A square of tiles whose heights are one file, and whose collision is.
struct TerrainCluster
{
	std::int32_t row{0};
	std::int32_t column{0};

	// Its height field (Physics::ReadCollisionFile), from the cluster's corner of least X and Z.
	std::string collision;
	std::vector<TerrainTile> tiles;
};

// Where a terrain's ground is (docs/terrain.md, "The files"): what the cook writes of one beside its
// tiles, a definition under kTerrainDirectory by the terrain's name, which a server reads as a client
// does. In metres, in the terrain's own axes.
struct TerrainIndex
{
	// The least X and Z of its clusters. Row 0 and column 0 start at its origin.
	glm::dvec2 start{0.0};

	// Between two samples.
	float spacing{1.0f};

	// Along a tile's side, and the tiles along a cluster's.
	std::uint32_t squares{0};
	std::uint32_t tiles{0};

	// By row, then column, as each cluster's tiles are.
	std::vector<TerrainCluster> clusters;
};

inline constexpr std::string_view kTerrainDirectory = "defs/terrain";
inline constexpr std::uint32_t kTerrainIndexVersion = 1;

// Registers TerrainIndex with Reflect. Safe to call any number of times.
void RegisterTerrainTypes();

// Where a tile's or a cluster's corner is from the terrain's origin.
glm::dvec3 PlaceOf(const TerrainIndex &index, const TerrainTile &tile);
glm::dvec3 PlaceOf(const TerrainIndex &index, const TerrainCluster &cluster);

// A tile's ground, for TerrainTileModel.
struct TerrainPatch
{
	// Along its side.
	std::uint32_t squares{0};
	float spacing{1.0f};

	// Its samples in metres, with a ring of one more round them for the normals: squares + 3 a side,
	// row after row along +Z, each along +X. NaN in the ring where the world ends.
	std::vector<float> heights;

	// How far the ground drawn may be from its samples, in metres, straight up or down.
	float error{0.0f};
};

// The ground's normal at one of a tile's own samples, by its neighbours either side, or by one where
// the world ends: what light and what lies by a slope both take, and the same from either tile of a
// join.
glm::vec3 NormalAt(const TerrainPatch &patch, std::int64_t row, std::int64_t column);

// The name of the one material a tile's model has, which its cook binds.
inline constexpr std::string_view kTerrainMaterial = "ground";

// The tile as a glTF model for CookModel, its corner at the origin: its squares cut as a height field's
// are (Physics::HeightField), then simplified within its error, each vertex kept being one of its
// samples, where it was, and every one along its edge kept, so that two tiles meet whatever each is
// simplified to. Its normals are the heights', not the triangles', so light shows no join. It has no
// texture coordinates. The same patch gives the same bytes. Throws std::runtime_error naming the tile
// for heights that are not finite, or not as many as its squares ask.
std::vector<std::byte> TerrainTileModel(const TerrainPatch &patch, std::string_view name);
} // namespace Jettison::Geometry
