#pragma once

#include <array>
#include <bitset>
#include <compare>
#include <cstddef>
#include <cstdint>
#include <map>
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

#include <jettison/geometry/Material.h>
#include <jettison/geometry/Terrain.h>
#include <jettison/physics/Shape.h>

#include "Roads.h"
#include "Texture.h"

namespace Jettison::Cook
{
// A terrain's source is terrain/<name>.terrain.yaml, its heights the images beside it in
// terrain/<name>/, one a cluster by its row and column, r0-c-1.png, and its paint one more a cluster
// for each material that has any, terrain/<name>/<material>/r0-c-1.png (docs/terrain.md, "The files").
inline constexpr std::string_view kTerrainExtension = ".terrain.yaml";
inline constexpr std::string_view kTerrainSourceDirectory = "terrain/";
inline constexpr std::string_view kTerrainImageExtension = ".png";

// Where a cluster's holes are marked, beside its paint, as a material has its own directory: a grey
// image of a texel a square, open where it is over half.
inline constexpr std::string_view kHolesDirectory = "holes";

// Where the maps laid over it are (GroundMaps.h).
inline constexpr std::string_view kMapsDirectory = "over";

// The texels of paint, and so of a tile's weights, along a square's side: half a metre each where the
// heights are a metre apart.
inline constexpr std::uint32_t kPaintTexels = 2;

// The most materials a tile has, and the ground's program reads (assets/shaders/include/ground.glsl).
inline constexpr std::size_t kMostTileMaterials = 8;

// The channels of an image of weights, a material each.
inline constexpr int kWeightChannels = 4;

// How far from a shore anything goes by it, in metres: a plant that grows by water, or ground a barren
// one has killed. What the cook looks over for each shore is its square.
inline constexpr float kFurthestShore = 50.0f;

// A material the ground is laid of. The first of a terrain's lies under all of it, and each after it
// over those before, first where its slope and height have it and then where it is painted.
struct TerrainMaterial
{
	// The library material's name.
	std::string material;

	// What it is to a foot or a wheel (Physics::HeightField::surfaces), its material's name when empty.
	std::string surface;

	// Where it lies unpainted, by the ground's lean in degrees and its height in metres: nowhere at the
	// first of the two, whole from the second on, whichever is the greater; where it has both, by both.
	// One with neither lies where it is painted.
	std::optional<glm::vec2> slope;
	std::optional<glm::vec2> height;
};

// A biome of a terrain (Biomes.h), by its file's name. The first lies under all of it, and each after
// it over those before, as a material does.
struct LaidBiome
{
	std::string biome;

	// Where it lies unpainted, none at the first of the two and whole from the second on: by the
	// ground's lean and height, and by how far off the nearest water is, in metres, its own ground
	// being at none. By all that it gives.
	std::optional<glm::vec2> slope;
	std::optional<glm::vec2> height;
	std::optional<glm::vec2> shore;

	// The kinds of water that is, any but barren for none.
	std::vector<Geometry::TerrainWaterKind> water;
};

// Where the samples of the maps of a cluster or a tile are: beside each other, half a texel in from its
// edges, or with the first and the last on the edges, which the next one has too.
enum class MapEdges : std::uint8_t
{
	Apart,
	Shared
};

// Which way the ground leans where a normal map's green is more than a half: up its image, as OpenGL's,
// Blender's and World Machine's do, or down it, as DirectX's do.
enum class MapGreen : std::uint8_t
{
	Up,
	Down
};

// How a terrain's maps are laid over its materials.
struct MapSettings
{
	// How much of the colour's and of the normal's shows, from nought to one.
	float color{1.0f};
	float normal{1.0f};
	MapGreen green{MapGreen::Up};
	MapEdges edges{MapEdges::Apart};
};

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

	// At least one, none named twice.
	std::vector<TerrainMaterial> materials;

	// The kinds of plant that grow on it (Plants.h), none named twice.
	std::vector<std::string> plants;

	std::vector<Geometry::TerrainWater> water;

	// None named twice, and how many metres two whose paint meets are mixed over.
	std::vector<LaidBiome> biomes;
	float border{16.0f};

	// False, and it is cooked as if it named no biomes: what it names itself grows, by its own rules.
	bool growByBiome{true};

	MapSettings over;
};

// The share of what goes by a rule at a value: none at the first of its two, whole from the second on,
// whichever is the greater, and whole for no rule.
double Ruled(const std::optional<glm::vec2> &rule, double value);

// Whether it is none, or two different numbers.
bool IsRule(const std::optional<glm::vec2> &rule);

// Which of a terrain's kinds of plant there are any of, by their places in its index.
using PlantKinds = std::bitset<Geometry::kMostPlantsByBiome>;

// Which of the kBiomeChannels has how dark the ground is under a biome's plants. The first has its
// number.
inline constexpr std::size_t kShadeChannel = 1;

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

// A cluster's paint of one material: 255 where it is whole. Throws std::runtime_error naming the image
// for one that is not grey and of that size.
std::vector<std::uint8_t> ReadPaint(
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

	// Raises or cuts the ground to meet its roads, within its lowest and highest, and opens it in their
	// tunnels' mouths.
	void Meet(const Roads &roads);

	// Opens the holes, by the clusters' marks, a byte a square. A sample has no ground where every one
	// of the four squares round it is marked, and a triangle with such a corner is not there: so the
	// edge of a hole is that of its marks, but for a corner of them it may cut across, and is never
	// past it.
	void Open(std::map<GridPlace, std::vector<std::uint8_t>> marks);

	// The cluster's height field, its corner at the origin.
	Physics::HeightField Cluster(const GridPlace &cluster) const;

	// The tile's samples with a ring of so many round them, of one for its patch, none where the world
	// ends.
	std::vector<std::optional<std::uint16_t>> Tile(const GridPlace &tile, std::int64_t ring = 1) const;

	Geometry::TerrainPatch Patch(const GridPlace &tile) const;

	// The whole cluster's samples, with the ring its far model needs.
	Geometry::TerrainPatch FarPatch(const GridPlace &cluster) const;

	bool Has(const GridPlace &cluster) const;

	// The ground's height at a place by x and z, on the triangles it is stood on by, none where there
	// is none.
	std::optional<double> Height(const glm::dvec2 &place) const;

	// The cluster a place is on, there or not.
	GridPlace ClusterAt(const glm::dvec2 &place) const;

	// Whether a hole is at a place by x and z.
	bool IsOpen(const glm::dvec2 &place) const;

	// The samples of a cluster or a tile with no ground, by their places in it, row after row.
	std::vector<std::uint32_t> Holes(const GridPlace &cluster) const;
	std::vector<std::uint32_t> TileHoles(const GridPlace &tile) const;

  private:
	// The one rule of what a hole takes away, which all that is made of the ground goes by.
	bool IsHole(std::int64_t row, std::int64_t column) const;
	std::vector<std::uint32_t> HolesFrom(
	    std::int64_t row, std::int64_t column, std::int64_t squares) const;

	// Those of a patch from a sample, its ring's too, as TerrainPatch has them.
	std::vector<bool> PatchHoles(
	    std::int64_t row, std::int64_t column, const Geometry::TerrainPatch &patch) const;

	// The triangle a place is on, by its corners' rows and columns: the first the square's of least X
	// and Z, and the last the one across (Physics::HeightField).
	std::array<std::array<std::int64_t, 2>, 3> TriangleAt(const glm::dvec2 &place) const;
	std::optional<std::uint16_t> At(std::int64_t row, std::int64_t column) const;

	// An image's sample in metres, NaN for none.
	float HeightOf(const std::optional<std::uint16_t> &sample) const;

	TerrainSource m_source;

	// Along a cluster's side.
	std::int64_t m_squares;
	std::map<GridPlace, std::vector<std::uint16_t>> m_clusters;
	std::map<GridPlace, std::vector<std::uint8_t>> m_marks;

	// The samples a tunnel's mouth has cut away, by row and column over the whole terrain.
	std::set<std::pair<std::int64_t, std::int64_t>> m_cut;
};

// How much of each of the terrain's materials lies at each texel of a tile, row after row along +Z: a
// byte a material, which add up to 255. An edge's texel is of the line the tiles meet on, so that both
// have it alike.
struct TileWeights
{
	std::uint32_t side{0};
	std::size_t materials{0};
	std::vector<std::uint8_t> weights;
};

// Where a terrain's materials lie.
class TerrainPaint
{
  public:
	// Of one material, by its place in the source's list, and one cluster.
	using Place = std::pair<std::size_t, GridPlace>;

	// The field and the roads outlive it. Throws std::runtime_error naming a road of a material the
	// terrain does not have.
	TerrainPaint(
	    const TerrainSource &source, const TerrainField &field, const Roads &roads,
	    std::map<Place, std::vector<std::uint8_t>> paint);

	TileWeights Tile(const GridPlace &tile) const;

  private:
	// The share painted of a material at a texel counted over the whole terrain, none past its end.
	std::optional<std::uint8_t> PaintAt(
	    std::size_t material, std::int64_t row, std::int64_t column) const;

	TerrainSource m_source;
	const TerrainField &m_field;
	const Roads &m_roads;

	// By road, its own material and its shoulder's, by their places in the source's list; none past its
	// end.
	std::vector<std::array<std::size_t, 2>> m_roadMaterials;
	std::map<Place, std::vector<std::uint8_t>> m_paint;
};

// Where a texel of a tile's weights is along its side, in squares: an edge's on the edge itself.
double PlaceOfTexel(std::int64_t texel, std::int64_t squares);

// Whether an image a tile has one of, that many texels a side, has a level below, and which two of its
// rows, or its columns, one of that level is the mean of: at an edge the one along it, so that two
// tiles that meet have the same there at every level.
bool HasLevelBelow(std::uint32_t side);
std::pair<std::uint32_t, std::uint32_t> HalvedFrom(std::uint32_t at, std::uint32_t side);

// The materials a tile has any of, by their places in the terrain's list, in its order.
std::vector<std::uint8_t> MaterialsOf(const TileWeights &weights);

// Which of the terrain's materials there is most of on each square of a tile, row after row; of two as
// strong, the first.
std::vector<std::uint8_t> StrongestOf(const TileWeights &weights);

// A tile's weights of those materials as images of four channels, a material each and nought in one
// left over, level by level (HalvedFrom), none smaller than four texels a side. Not to be encoded in
// blocks: UASTC, of blocks where three materials met, put two tiles' weights 67 of 255 apart on their
// join. Where a texel is of one biome (Plants.h) a level's is one of the four it stands for, as no mean
// of two biomes' channels says anything, but for how dark the ground is, which is their mean.
std::vector<std::vector<TextureLevel>> WeightImages(
    const TileWeights &weights, std::span<const std::uint8_t> materials, bool byBiome = false);

// A library material as the ground's program lays it.
struct GroundLayer
{
	// The metres a repeat of its textures covers, and how far under the surface its colour's alpha of
	// nought lies: mesh.program.yaml's ground.
	float repeat{0.0f};
	float relief{0.0f};
	float normalScale{1.0f};
	glm::vec4 baseColor{1.0f};
	float metallic{0.0f};
	float roughness{0.0f};

	// Of a road's strip: under which of its colour's alpha it is broken away, and the ground shows.
	float cut{0.0f};

	// Empty for a slot it leaves to its fallback.
	std::string colorMap;
	std::string normalMap;
	std::string ormMap;
};

// Throws std::runtime_error naming the material for one ground cannot be laid of: of another program
// than mesh, with a parameter, a texture or an animation the ground's program has no place for, or
// whose repeat does not divide a tile's side, in metres, so that it would not run on from one tile to
// the next.
GroundLayer ReadGroundLayer(
    const Geometry::MaterialDefinition &material, const std::string &path, double side);

// A library material as the ground's program lays it along a road. Throws as ReadGroundLayer does, but
// asks for no repeat, which is the road's to say.
GroundLayer ReadRoadStrip(const Geometry::MaterialDefinition &material, const std::string &path);

// What a tile with a road has besides: its strip, the metres a repeat of it covers, and the image of
// where it is laid.
struct TileStrip
{
	GroundLayer layer;
	double repeat{0.0};
	std::string image;
};

// What a tile that plants grow on has besides (Plants.h): which kinds do, the images of their cover and
// the one of its heights, what those stand for, how dark the ground is under each kind, and how far off
// the furthest of them is drawn.
struct TilePlants
{
	PlantKinds kinds;
	std::vector<std::string> cover;
	std::string heights;
	glm::vec2 range{0.0f};
	std::array<float, Geometry::kMostShadingPlants> shades{};
	float distance{0.0f};
};

// The textures of what is laid over a tile (GroundMaps.h), empty for none of the kind.
struct TileOver
{
	std::string color;
	std::string normal;
};

// The most rules by slope a model set into the ground is laid by, as the ground's program has room for.
inline constexpr std::size_t kMostLandformRules = 4;

// What the material of a model set into the ground has besides (Landform.h): how many of its layers its
// tile's weights have, and the terrain's rules by slope in their order, from and to in degrees, and of
// which of its layers.
struct LandformGround
{
	std::size_t weighed{0};
	std::vector<glm::vec3> rules;
};

// The material of a tile of that side, in metres, over the program ground: its layers in order, the
// textures of their weights, none for a tile of one, its far image, empty for none, its road's
// strip, its plants and the maps over it. With no layers it is a whole cluster's, seen from far off.
Geometry::MaterialDefinition TileMaterial(
    std::span<const GroundLayer> layers, std::span<const std::string> weights, double side,
    const std::string &far, const std::optional<TileStrip> &strip = std::nullopt,
    const std::optional<TilePlants> &plants = std::nullopt,
    const std::optional<LandformGround> &landform = std::nullopt,
    const std::optional<TileOver> &over = std::nullopt);
} // namespace Jettison::Cook
