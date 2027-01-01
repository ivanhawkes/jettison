#pragma once

#include <glm/vec2.hpp>
#include <glm/vec3.hpp>
#include <glm/vec4.hpp>

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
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

	// Which biomes there is any ground of in each kBiomeBlock squares a side, a bit each, row after
	// row, four hexadecimal digits each (BiomeBlocksOf); none for a terrain that has none.
	std::optional<std::string> biomes{};
};

// A square of tiles whose heights are one file, and whose collision is. What draws it near comes and
// goes with the camera, all of it together, and its far model stands for it meanwhile
// (docs/terrain.md, "Clusters").
struct TerrainCluster
{
	std::int32_t row{0};
	std::int32_t column{0};

	// Its least and greatest height, in metres.
	float lowest{0.0f};
	float highest{0.0f};

	// The model that stands for it far off, from the same corner as its collision.
	std::string far;

	// What else is drawn on it near, a scene's groups placed at that corner: what was made for it by
	// hand, and then what its roads have.
	std::vector<std::string> groups;

	// Its height field and what is solid of its roads' bridges and of what stands beside them
	// (Physics::ReadCollisionFile), from the cluster's corner of least X and Z.
	std::string collision;

	// Its mean height in each of kReliefSide squares a side (ReliefText), for the shadows of far hills;
	// empty for one cooked before there were any.
	std::string relief;

	// The strongest biome of each kBiomeSquares squares a side, by its place in the index's list, row
	// after row, a hexadecimal digit each (BiomeAt); none for a terrain that has none.
	std::optional<std::string> biomes;

	// The box of all that is solid there, from that corner: a bridge or a cave may reach past the
	// cluster's own edge.
	glm::vec3 least{0.0f};
	glm::vec3 greatest{0.0f};
	std::vector<TerrainTile> tiles;
};

// What a body of water is to the plants by it (docs/terrain.md, "Water"): nothing grows in a barren
// one.
enum class TerrainWaterKind : std::uint8_t
{
	Fresh,
	Brackish,
	Salt,
	Barren
};

// A kind of plant that grows on a terrain by the thousand, drawn and nothing else (docs/terrain.md,
// "Plants"): a file of its own, defs/plants/<name>.yaml, which the index holds whole.
struct TerrainPlant
{
	// Its file's, which its place on the ground is drawn from too, so that it stays where it grew
	// whatever other kinds a terrain has.
	std::string name;

	// Each stands by its root at its origin, one of them drawn as often as another.
	std::vector<std::string> models;

	// How far off a model's next level takes over from the one before, in metres; past the last it is
	// the last still.
	std::vector<float> levels;

	// The terrain's material it grows on by itself, and its mask has more or less of it there; where
	// none is given it grows where its mask has it.
	std::string material;

	// How much of it grows there by itself amid that material, and how much where it gives way to
	// another, from nought to one.
	glm::vec2 grows{1.0f, 0.0f};

	// Whether it stands in groups with none between, on as much of the ground as it grows on.
	bool grouped{false};

	// Where it grows besides, as a material lies by them (Cook::TerrainMaterial).
	std::optional<glm::vec2> slope;
	std::optional<glm::vec2> height;

	// Where it grows by a terrain's water, in metres of it over its foot, least and greatest, below
	// nought for ground above its surface; how far from its shore on the level, either way, at most;
	// and in which kinds, any but barren for none. It thins out towards the ends of each. Without a
	// depth it grows on dry ground alone, and with one by water alone.
	std::optional<glm::vec2> depth;
	std::optional<float> shore;
	std::vector<TerrainWaterKind> water;

	// To a square metre, where it is whole.
	float density{1.0f};

	// The least and the most of its model's own size.
	glm::vec2 scale{0.8f, 1.2f};

	// The share of it that is young growth, from nought to one: small ones are then many and tall ones
	// few, and it is low where it thins out.
	float young{0.0f};

	// How far it leans at most, in degrees.
	float lean{10.0f};

	// How many metres a clump of it is across, and how much thinner and lower it is between them, from
	// nought to one.
	glm::vec2 clumps{3.0f, 0.5f};

	// How many metres a patch of taller, lighter or drier ones is across, and how much they differ,
	// from nought to one.
	glm::vec2 vary{10.0f, 0.0f};

	// A dry one's colour, linear, and the share of them, more in one patch than in another.
	glm::vec4 dry{0.0f};

	// How far off the last of it is drawn, in metres, at the everyday level.
	float distance{40.0f};

	// How far a metre of it is carried by a wind of a metre a second, in metres.
	float sway{0.02f};

	// How much of the ground's colour its top takes, from nought to one; its root has all of it.
	float tint{0.0f};

	// How much of the light behind it comes through it, from nought to one.
	float through{0.3f};

	// How dark the ground is under it where it is whole, from nought to one.
	float shade{0.3f};

	// False for what is no plant, a pebble or a shell, which dead ground does not thin; true for none.
	std::optional<bool> living;
};

// A country of a terrain (docs/terrain.md, "Biomes"), by its file's name, and the kinds of plant that
// grow there, by their places in the index's list: in the order of its tiles' cover, from the channel
// kBiomeChannels on, after its own number and how dark the ground is under them all.
struct TerrainBiome
{
	std::string name;
	std::vector<std::uint32_t> plants;
};

// A lake or a pool on a terrain: all the ground within its bounds that is lower than its surface. The
// terrain draws none of it; its plants, and a game, are told where it is.
struct TerrainWater
{
	// By x and z, in metres.
	glm::dvec2 middle{0.0};
	glm::dvec2 size{0.0};

	// Its surface's.
	float height{0.0f};

	TerrainWaterKind kind{TerrainWaterKind::Fresh};

	// How far from the shore of a barren one the ground is dead, in metres: the cook's own number for
	// none.
	std::optional<float> dead;

	// The terrain's material that dead ground and a barren one's bed are laid of, under any paint: as
	// they were for none.
	std::string ground;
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

	// By the channels of its tiles' cover, where it has no biomes.
	std::vector<TerrainPlant> plants;

	std::vector<TerrainWater> water;

	// In the order they are laid. None for a terrain whose plants go by no biome.
	std::optional<std::vector<TerrainBiome>> biomes;
};

// The most kinds a terrain has: the channels of three images. The ground is darkened beneath the first
// eight alone, so that a pixel of it reads two.
inline constexpr std::size_t kMostTerrainPlants = 12;
inline constexpr std::size_t kMostShadingPlants = 8;

// The most biomes a terrain has, a hexadecimal digit's; the channels of a tile's cover that are no
// kind's, and so the most kinds a biome has; and the most of all of them together, a bit each in the
// floats its ground's program has for them.
inline constexpr std::size_t kMostTerrainBiomes = 16;
inline constexpr std::size_t kBiomeChannels = 2;
inline constexpr std::size_t kMostBiomePlants = kMostTerrainPlants - kBiomeChannels;
inline constexpr std::size_t kPlantsAFloat = 24;
inline constexpr std::size_t kMostPlantsByBiome = 5 * kPlantsAFloat;

// How many squares of the ground are one of the map of its biomes, along a side.
inline constexpr std::uint32_t kBiomeSquares = 4;

// How many are one of the blocks a tile's plants are sought by.
inline constexpr std::uint32_t kBiomeBlock = 16;

inline constexpr std::string_view kTerrainDirectory = "defs/terrain";
inline constexpr std::uint32_t kTerrainIndexVersion = 1;

// Registers TerrainIndex with Reflect. Safe to call any number of times.
void RegisterTerrainTypes();

// Where a tile's or a cluster's corner is from the terrain's origin.
glm::dvec3 PlaceOf(const TerrainIndex &index, const TerrainTile &tile);
glm::dvec3 PlaceOf(const TerrainIndex &index, const TerrainCluster &cluster);

// The squares of a cluster's map of biomes along its side.
std::uint32_t BiomeSideOf(const TerrainIndex &index);

// The biome a place is in, by x and z from the terrain's origin: the strongest of the kBiomeSquares
// round it. Null where there is no cluster, or no biomes.
const TerrainBiome *BiomeAt(const TerrainIndex &index, const glm::dvec2 &place);

// The blocks along a tile's side, and the biomes of each as the tile has them: empty for a tile
// without, or whose text is not one.
std::uint32_t BiomeBlocksAlong(std::uint32_t squares);
std::vector<std::uint16_t> BiomeBlocksOf(const TerrainTile &tile, std::uint32_t squares);

// The squares of a cluster's relief along its side: 16 m each of a cluster of 1,024.
inline constexpr std::uint32_t kReliefSide = 64;

// A cluster's relief as the index has it: the mean of the samples in and round each square, row after
// row, from 0 at the lowest of them all to 65,535 at the highest, four hexadecimal digits each. One
// text and not a list, which would be a quarter of a million values to parse for 8 km. The samples are
// a square of so many along a side.
std::string ReliefText(std::span<const std::uint16_t> heights, std::uint32_t samples);

// The whole field's mean heights, coarse and in metres, row after row along +Z, each along +X.
struct TerrainRelief
{
	// The corner of the first, from the terrain's origin.
	glm::dvec2 start{0.0};

	// A square's side.
	double cell{1.0};
	std::uint32_t columns{0};
	std::uint32_t rows{0};
	float lowest{0.0f};
	float highest{0.0f};

	// The lowest where there is no cluster.
	std::vector<float> heights;
};

// The most squares along a relief's side: 8 km of 16 m. A wider terrain's are twice as broad, or four
// times.
inline constexpr std::uint32_t kMostReliefSide = 512;

// Null where a cluster has none, or the terrain is more than kMostReliefSide clusters across. Throws
// std::runtime_error naming the cluster for one that is not as ReliefText writes it.
std::shared_ptr<const TerrainRelief> ReliefOf(const TerrainIndex &index);

// A tile's ground, for TerrainTileModel.
struct TerrainPatch
{
	// Along its side.
	std::uint32_t squares{0};
	float spacing{1.0f};

	// Its samples in metres, with a ring of more round them for the normals: row after row along +Z,
	// each along +X. NaN in the ring where the world ends.
	std::vector<float> heights;

	// How far the ground drawn may be from its samples, in metres, straight up or down.
	float error{0.0f};

	// How many samples wide the ring is.
	std::uint32_t ring{1};

	// Which of heights have no ground, empty where all have: a triangle with a corner on one is not
	// drawn, as none is collided with (Physics::HeightField::holes). Its height is still what the light
	// on the ground beside it goes by.
	std::vector<bool> holes{};

	// Its samples along a side of heights, ring and all.
	std::size_t Side() const
	{
		return std::size_t{squares} + 1 + (std::size_t{2} * ring);
	}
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

// The ring a cluster's patch needs for TerrainFarModel.
std::uint32_t TerrainFarRing(std::uint32_t squares);

// A cluster's ground as a model of few triangles, however rough it is, its corner at the origin, for
// CookModel. Its edges keep the same few samples whichever of the two clusters there it is made from,
// so that two far models meet. A tile's edge has every sample, so the edge is raised until it is
// nowhere under the ground, and has a skirt down to below it: a far model beside tiles leaves no gap
// from either side. Its normals are the ground's over some metres round, as far off as it is seen.
// The same patch gives the same bytes. Throws std::runtime_error naming the cluster as
// TerrainTileModel does.
std::vector<std::byte> TerrainFarModel(const TerrainPatch &patch, std::string_view name);
} // namespace Jettison::Geometry
