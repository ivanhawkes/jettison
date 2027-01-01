#include "Terrain.h"

#include <glm/trigonometric.hpp>
#include <glm/vec3.hpp>
#include <stb_image.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <format>
#include <limits>
#include <memory>
#include <stdexcept>
#include <utility>

#include <jettison/core/Text.h>
#include <jettison/reflect/Reflect.h>
#include <jettison/serialise/Archive.h>

#include "Water.h"

namespace Jettison::Cook
{
namespace
{
constexpr Serialise::FormatVersion kTerrainVersion{1};

// The furthest a cluster's row or column is from nought: at a kilometre a cluster it is past what
// physics takes, and a tile's own row stays far within its 32 bits.
constexpr std::int32_t kFurthestPlace = 10'000;

// The most tiles along a cluster's side and squares along a tile's: 4 km and 1 km at a metre.
constexpr std::uint32_t kMostTiles = 16;
constexpr std::uint32_t kMostSquares = 1024;

// The most materials a whole terrain has, which a byte a square of its collision can tell apart.
constexpr std::size_t kMostMaterials = 256;

// The program ground's materials are of, whose parameters and slots ReadGroundLayer knows.
constexpr std::string_view kLaidProgram = "mesh";

// The widest border between two biomes, in metres.
constexpr float kWidestBorder = 200.0f;

constexpr std::uint8_t kWhole = std::numeric_limits<std::uint8_t>::max();

// The grey over which a hole's mark opens its square.
constexpr std::uint8_t kOpen = kWhole / 2;

// The fewest texels along a side of a level of weights: a block of the encoding, and past two, where a
// texel would be of both of a tile's edges and have to be alike in every tile.
constexpr std::uint32_t kFewestWeightTexels = 4;

// How far a tile's side may be from whole repeats of a texture, as a share of one: a hair of a pixel of
// it.
constexpr double kRepeatSlack = 1.0e-4;


void RegisterTypes()
{
	static const bool registered = []
	{
		using namespace Reflect;
		Geometry::RegisterTerrainTypes();
		RegisterType<TerrainMaterial>("Cook.TerrainMaterial")
		    .Field<&TerrainMaterial::material>("material", Attribute::Saved)
		    .Field<&TerrainMaterial::surface>("surface", Attribute::Saved)
		    .Field<&TerrainMaterial::slope>("slope", Attribute::Saved)
		    .Field<&TerrainMaterial::height>("height", Attribute::Saved);
		RegisterEnum<MapEdges>("Cook.MapEdges")
		    .Value<MapEdges::Apart>("apart")
		    .Value<MapEdges::Shared>("shared");
		RegisterEnum<MapGreen>("Cook.MapGreen").Value<MapGreen::Up>("up").Value<MapGreen::Down>("down");
		RegisterType<MapSettings>("Cook.MapSettings")
		    .Field<&MapSettings::color>("color", Attribute::Saved)
		    .Field<&MapSettings::normal>("normal", Attribute::Saved)
		    .Field<&MapSettings::green>("green", Attribute::Saved)
		    .Field<&MapSettings::edges>("edges", Attribute::Saved);
		RegisterType<LaidBiome>("Cook.LaidBiome")
		    .Field<&LaidBiome::biome>("biome", Attribute::Saved)
		    .Field<&LaidBiome::slope>("slope", Attribute::Saved)
		    .Field<&LaidBiome::height>("height", Attribute::Saved)
		    .Field<&LaidBiome::shore>("shore", Attribute::Saved)
		    .Field<&LaidBiome::water>("water", Attribute::Saved);
		RegisterType<TerrainSource>("Cook.TerrainSource")
		    .Field<&TerrainSource::lowest>("lowest", Attribute::Saved)
		    .Field<&TerrainSource::highest>("highest", Attribute::Saved)
		    .Field<&TerrainSource::spacing>("spacing", Attribute::Saved)
		    .Field<&TerrainSource::squares>("squares", Attribute::Saved)
		    .Field<&TerrainSource::tiles>("tiles", Attribute::Saved)
		    .Field<&TerrainSource::error>("error", Attribute::Saved)
		    .Field<&TerrainSource::materials>("materials", Attribute::Saved)
		    .Field<&TerrainSource::plants>("plants", Attribute::Saved)
		    .Field<&TerrainSource::water>("water", Attribute::Saved)
		    .Field<&TerrainSource::biomes>("biomes", Attribute::Saved)
		    .Field<&TerrainSource::border>("border", Attribute::Saved)
		    .Field<&TerrainSource::growByBiome>("growByBiome", Attribute::Saved)
		    .Field<&TerrainSource::over>("over", Attribute::Saved);
		return true;
	}();
	(void)registered;
}


// Shares that add up to a whole number, rounded so that they still do: each down, and what that leaves
// given one each to those that lost most, of two alike the first.
void Round(std::span<const double> shares, std::span<std::uint8_t> rounded)
{
	double sum = 0.0;
	int given = 0;
	for (std::size_t index = 0; index < shares.size(); ++index)
	{
		sum += shares[index];
		rounded[index] = static_cast<std::uint8_t>(shares[index]);
		given += rounded[index];
	}
	for (long left = std::lround(sum) - given; left > 0; --left)
	{
		std::size_t most = 0;
		for (std::size_t index = 1; index < shares.size(); ++index)
			if (shares[index] - rounded[index] > shares[most] - rounded[most])
				most = index;
		++rounded[most];
	}
}


// What is wrong with a terrain's materials, or empty.
std::string MaterialsProblem(const std::vector<TerrainMaterial> &materials)
{
	if (materials.empty() || materials.size() > kMostMaterials)
		return std::format("a terrain has 1 to {} materials", kMostMaterials);
	if (materials.front().slope || materials.front().height)
		return std::format(
		    "'{}', the first of the materials, lies under all the ground, and so by no slope or height",
		    materials.front().material);
	for (auto material = materials.begin(); material != materials.end(); ++material)
	{
		if (material->material.empty())
			return "a material has no name";
		if (material->material == kHolesDirectory)
			return std::format("'{}' is where its holes are marked, and no material", kHolesDirectory);
		if (material->material == kMapsDirectory)
			return std::format("'{}' is where the maps over it are, and no material", kMapsDirectory);
		if (std::ranges::find(
		        materials.begin(), material, material->material, &TerrainMaterial::material) !=
		    material)
			return std::format("'{}' is among the materials twice", material->material);
		for (const std::optional<glm::vec2> &rule : {material->slope, material->height})
			if (rule && (!std::isfinite(rule->x) || !std::isfinite(rule->y) || rule->x == rule->y))
				return std::format(
				    "'{}' lies by a slope or a height that is not two different numbers",
				    material->material);
	}
	return {};
}


// What is wrong with a terrain's biomes, or empty.
std::string BiomesProblem(const TerrainSource &source)
{
	const std::vector<LaidBiome> &biomes = source.biomes;
	if (biomes.size() > Geometry::kMostTerrainBiomes)
		return std::format(
		    "a terrain has {} biomes at most, and '{}' is one more", Geometry::kMostTerrainBiomes,
		    biomes[Geometry::kMostTerrainBiomes].biome);
	if (!(source.border >= 0.0f && source.border <= kWidestBorder))
		return std::format("its border between biomes is 0 to {} across", kWidestBorder);
	for (auto biome = biomes.begin(); biome != biomes.end(); ++biome)
	{
		if (biome->biome.empty())
			return "a biome has no name";
		if (std::ranges::find(biomes.begin(), biome, biome->biome, &LaidBiome::biome) != biome)
			return std::format("'{}' is among the biomes twice", biome->biome);
		if (biome == biomes.begin() && (biome->slope || biome->height || biome->shore))
			return std::format(
			    "'{}', the first of the biomes, is all that no other claims, and so by no rule",
			    biome->biome);
		if (!IsRule(biome->slope) || !IsRule(biome->height) || !IsRule(biome->shore))
			return std::format(
			    "'{}' lies by a slope, a height or a shore that is not two different numbers",
			    biome->biome);
		if (biome->shore && (std::min(biome->shore->x, biome->shore->y) < 0.0f ||
		                     std::max(biome->shore->x, biome->shore->y) > kFurthestShore))
			return std::format(
			    "'{}' lies by a shore that is not 0 to {} off", biome->biome, kFurthestShore);
		if (!biome->shore && !biome->water.empty())
			return std::format(
			    "'{}' lies by a kind of water, and has no shore to say how near", biome->biome);
	}
	return {};
}


// The cluster a sample or a tile is in, along one axis, and which of its own it is.
std::pair<std::int32_t, std::int64_t> Within(std::int64_t at, std::int64_t across)
{
	const std::int64_t cluster = (at >= 0 ? at : at - across + 1) / across;
	return {static_cast<std::int32_t>(cluster), at - (cluster * across)};
}
} // namespace


double Ruled(const std::optional<glm::vec2> &rule, double value)
{
	return rule ? std::clamp((value - double{rule->x}) / (double{rule->y} - double{rule->x}), 0.0, 1.0)
	            : 1.0;
}


bool IsRule(const std::optional<glm::vec2> &rule)
{
	return !rule || (std::isfinite(rule->x) && std::isfinite(rule->y) && rule->x != rule->y);
}


TerrainSource ReadTerrainSource(std::string_view text, const std::string &path)
{
	RegisterTypes();
	TerrainSource source;
	try
	{
		source = Serialise::YamlArchive::Read<TerrainSource>(text, kTerrainVersion);
	}
	catch (const std::exception &error)
	{
		throw std::runtime_error(std::format("{}: it is not a terrain: {}", path, error.what()));
	}

	// Written so a NaN is out of range too.
	const bool heights =
	    std::isfinite(source.lowest) && std::isfinite(source.highest) && source.lowest < source.highest;
	const bool measures = std::isfinite(source.spacing) && source.spacing > 0.0f &&
	                      std::isfinite(source.error) && source.error >= 0.0f;
	const bool counts = source.squares >= 2 && source.squares <= kMostSquares && source.tiles >= 1 &&
	                    source.tiles <= kMostTiles;
	if (!heights || !measures || !counts)
		throw std::runtime_error(
		    std::format(
		        "{}: a terrain needs its lowest under its highest, a spacing above 0, an error of at "
		        "least 0, 2 to {} squares a tile and 1 to {} tiles a cluster",
		        path, kMostSquares, kMostTiles));
	if (const std::string problem = MaterialsProblem(source.materials); !problem.empty())
		throw std::runtime_error(std::format("{}: {}", path, problem));
	for (const float shows : {source.over.color, source.over.normal})
		if (!(shows >= 0.0f && shows <= 1.0f))
			throw std::runtime_error(
			    std::format("{}: how much of the maps over it shows is from 0 to 1", path));
	if (const std::string problem = BiomesProblem(source); !problem.empty())
		throw std::runtime_error(std::format("{}: {}", path, problem));
	if (!source.growByBiome)
		source.biomes.clear();

	// With biomes it is a biome's that are counted (PlantCover).
	std::vector<std::string> plants = source.plants;
	std::ranges::sort(plants);
	if ((source.biomes.empty() && plants.size() > Geometry::kMostTerrainPlants) ||
	    std::ranges::adjacent_find(plants) != plants.end())
		throw std::runtime_error(
		    std::format(
		        "{}: a terrain has {} kinds of plant at most, each once", path,
		        Geometry::kMostTerrainPlants));
	for (const Geometry::TerrainWater &water : source.water)
	{
		if (!std::isfinite(water.middle.x) || !std::isfinite(water.middle.y) ||
		    !(water.size.x > 0.0 && water.size.y > 0.0) || !std::isfinite(water.height))
			throw std::runtime_error(
			    std::format(
			        "{}: water has a middle by x and z, a size above 0 along each and a height", path));
		if (water.kind != Geometry::TerrainWaterKind::Barren && (water.dead || !water.ground.empty()))
			throw std::runtime_error(
			    std::format(
			        "{}: water that is not barren has dead ground round it, and only barren water "
			        "kills "
			        "what grows by it",
			        path));
		if (water.dead && !(*water.dead >= 0.0f && *water.dead <= kFurthestShore))
			throw std::runtime_error(
			    std::format("{}: the dead ground round water is 0 to {} across", path, kFurthestShore));
		if (!water.ground.empty() &&
		    std::ranges::find(source.materials, water.ground, &TerrainMaterial::material) ==
		        source.materials.end())
			throw std::runtime_error(
			    std::format(
			        "{}: the dead ground round water is of '{}', which is not among its materials",
			        path, water.ground));
	}
	return source;
}


std::string NameOf(const GridPlace &place)
{
	return std::format("r{}-c{}", place.row, place.column);
}


std::optional<GridPlace> PlaceNamed(std::string_view name)
{
	const std::size_t column = name.find("-c");
	if (!name.starts_with('r') || column == std::string_view::npos)
		return std::nullopt;
	const auto row = Core::ParseNumber<std::int32_t>(name.substr(1, column - 1));
	const auto along = Core::ParseNumber<std::int32_t>(name.substr(column + 2));
	if (!row || !along || std::abs(std::int64_t{*row}) > kFurthestPlace ||
	    std::abs(std::int64_t{*along}) > kFurthestPlace)
		return std::nullopt;

	// One spelling a place, so that no two files are of one.
	const GridPlace place{*row, *along};
	return NameOf(place) == name ? std::optional{place} : std::nullopt;
}


std::vector<std::uint16_t> ReadHeights(
    std::span<const std::byte> image, const std::string &name, std::uint64_t side)
{
	const auto *pImage = reinterpret_cast<const stbi_uc *>(image.data());
	const int length = static_cast<int>(image.size());
	int width = 0;
	int height = 0;
	int channels = 0;
	if (stbi_info_from_memory(pImage, length, &width, &height, &channels) == 0)
		throw std::runtime_error(std::format("Cannot decode {}: {}", name, stbi_failure_reason()));
	if (channels != 1 || stbi_is_16_bit_from_memory(pImage, length) == 0 ||
	    static_cast<std::uint64_t>(width) != side || static_cast<std::uint64_t>(height) != side)
		throw std::runtime_error(
		    std::format(
		        "{}: a cluster's heights are a grey image of 16 bits, {} by {}, and it is {} by {} of "
		        "{} channels",
		        name, side, side, width, height, channels));
	const std::unique_ptr<stbi_us, decltype(&stbi_image_free)> pSamples{
	    stbi_load_16_from_memory(pImage, length, &width, &height, &channels, 1), &stbi_image_free};
	if (!pSamples)
		throw std::runtime_error(std::format("Cannot decode {}: {}", name, stbi_failure_reason()));
	return {pSamples.get(), pSamples.get() + (side * side)};
}


std::vector<std::uint8_t> ReadPaint(
    std::span<const std::byte> image, const std::string &name, std::uint64_t side)
{
	int width = 0;
	int height = 0;
	int channels = 0;
	const std::unique_ptr<stbi_uc, decltype(&stbi_image_free)> pTexels{
	    stbi_load_from_memory(
	        reinterpret_cast<const stbi_uc *>(image.data()), static_cast<int>(image.size()), &width,
	        &height, &channels, 0),
	    &stbi_image_free};
	if (!pTexels)
		throw std::runtime_error(std::format("Cannot decode {}: {}", name, stbi_failure_reason()));
	if (channels != 1 || static_cast<std::uint64_t>(width) != side ||
	    static_cast<std::uint64_t>(height) != side)
		throw std::runtime_error(
		    std::format(
		        "{}: a cluster's paint is a grey image, {} by {}, and it is {} by {} of {} channels",
		        name, side, side, width, height, channels));
	return {pTexels.get(), pTexels.get() + (side * side)};
}


TerrainField::TerrainField(
    const TerrainSource &source, std::map<GridPlace, std::vector<std::uint16_t>> clusters,
    std::string_view directory)
    : m_source{source}, m_squares{std::int64_t{source.squares} * source.tiles},
      m_clusters{std::move(clusters)}
{
	// Each two that meet once, at an edge or a corner.
	constexpr std::array<GridPlace, 4> kAfter{{{0, 1}, {1, -1}, {1, 0}, {1, 1}}};
	const std::int64_t side = m_squares + 1;
	for (const auto &[place, samples] : m_clusters)
		for (const GridPlace &step : kAfter)
		{
			const GridPlace other{place.row + step.row, place.column + step.column};
			const auto found = m_clusters.find(other);
			if (found == m_clusters.end())
				continue;
			for (std::int64_t row = step.row * m_squares; row < side; ++row)
				for (std::int64_t column = std::max<std::int64_t>(step.column, 0) * m_squares;
				     column < (step.column < 0 ? 1 : side); ++column)
				{
					const auto here = samples[static_cast<std::size_t>((row * side) + column)];
					const auto there = found->second[static_cast<std::size_t>(
					    ((row - (step.row * m_squares)) * side) + column - (step.column * m_squares))];
					if (here != there)
						throw std::runtime_error(
						    std::format(
						        "{0}{1}{3} and {0}{2}{3} meet and differ: a sample of theirs is {4} in "
						        "the first and {5} in the second",
						        directory, NameOf(place), NameOf(other), kTerrainImageExtension, here,
						        there));
				}
		}
}


void TerrainField::Meet(const Roads &roads)
{
	const Physics::HeightField range{0, m_source.spacing, m_source.lowest, m_source.highest, {}};
	constexpr double kSteps = std::numeric_limits<std::uint16_t>::max();
	for (auto &[place, samples] : m_clusters)
		for (std::int64_t row = 0; row <= m_squares; ++row)
			for (std::int64_t column = 0; column <= m_squares; ++column)
			{
				std::uint16_t &sample =
				    samples[static_cast<std::size_t>((row * (m_squares + 1)) + column)];
				const glm::dvec2 at{(place.column * m_squares) + column, (place.row * m_squares) + row};
				const std::optional<double> height = roads.Height(
				    at * double{m_source.spacing}, double{Physics::HeightOf(range, sample)});
				if (roads.IsCut(at * double{m_source.spacing}))
					m_cut.emplace(std::llround(at.y), std::llround(at.x));
				if (height)
					sample = static_cast<std::uint16_t>(std::lround(
					    std::clamp(
					        (*height - double{m_source.lowest}) /
					            (double{m_source.highest} - double{m_source.lowest}),
					        0.0, 1.0) *
					    kSteps));
			}
}


std::optional<std::uint16_t> TerrainField::At(std::int64_t row, std::int64_t column) const
{
	// A sample on a join is in the clusters either side of it, one of which may not be there.
	const auto [clusterRow, rowIn] = Within(row, m_squares);
	const auto [clusterColumn, columnIn] = Within(column, m_squares);
	for (const std::int32_t up : {0, 1})
		for (const std::int32_t left : {0, 1})
		{
			if ((up == 1 && rowIn != 0) || (left == 1 && columnIn != 0))
				continue;
			const auto found = m_clusters.find({clusterRow - up, clusterColumn - left});
			if (found != m_clusters.end())
				return found->second[static_cast<std::size_t>(
				    ((rowIn + (up * m_squares)) * (m_squares + 1)) + columnIn + (left * m_squares))];
		}
	return std::nullopt;
}


void TerrainField::Open(std::map<GridPlace, std::vector<std::uint8_t>> marks)
{
	m_marks = std::move(marks);
}


bool TerrainField::IsHole(std::int64_t row, std::int64_t column) const
{
	if (m_cut.contains({row, column}))
		return true;
	if (m_marks.empty())
		return false;
	for (const std::int64_t up : {1, 0})
		for (const std::int64_t left : {1, 0})
		{
			const auto [clusterRow, rowIn] = Within(row - up, m_squares);
			const auto [clusterColumn, columnIn] = Within(column - left, m_squares);
			const auto found = m_marks.find({clusterRow, clusterColumn});
			if (found == m_marks.end() ||
			    found->second[static_cast<std::size_t>((rowIn * m_squares) + columnIn)] <= kOpen)
				return false;
		}
	return true;
}


bool TerrainField::IsOpen(const glm::dvec2 &place) const
{
	return std::ranges::any_of(
	    TriangleAt(place), [&](const auto &corner) { return IsHole(corner[0], corner[1]); });
}


std::vector<std::uint32_t> TerrainField::HolesFrom(
    std::int64_t row, std::int64_t column, std::int64_t squares) const
{
	std::vector<std::uint32_t> holes;
	if (!m_marks.empty() || !m_cut.empty())
		for (std::int64_t down = 0; down <= squares; ++down)
			for (std::int64_t along = 0; along <= squares; ++along)
				if (IsHole(row + down, column + along))
					holes.push_back(static_cast<std::uint32_t>((down * (squares + 1)) + along));
	return holes;
}


std::vector<std::uint32_t> TerrainField::Holes(const GridPlace &cluster) const
{
	return HolesFrom(cluster.row * m_squares, cluster.column * m_squares, m_squares);
}


std::vector<std::uint32_t> TerrainField::TileHoles(const GridPlace &tile) const
{
	const std::int64_t squares = m_source.squares;
	return HolesFrom(tile.row * squares, tile.column * squares, squares);
}


std::vector<bool> TerrainField::PatchHoles(
    std::int64_t row, std::int64_t column, const Geometry::TerrainPatch &patch) const
{
	const std::vector<std::uint32_t> holes = HolesFrom(row, column, patch.squares);
	if (holes.empty())
		return {};
	std::vector<bool> open(patch.heights.size());
	const std::size_t side = std::size_t{patch.squares} + 1;
	for (const std::uint32_t hole : holes)
		open[((hole / side + patch.ring) * patch.Side()) + (hole % side) + patch.ring] = true;
	return open;
}


Physics::HeightField TerrainField::Cluster(const GridPlace &cluster) const
{
	Physics::HeightField field{
	    static_cast<std::uint32_t>(m_squares + 1), m_source.spacing, m_source.lowest, m_source.highest,
	    m_clusters.at(cluster)};
	if (std::vector<std::uint32_t> holes = Holes(cluster); !holes.empty())
		field.holes = std::move(holes);
	return field;
}


std::vector<std::optional<std::uint16_t>> TerrainField::Tile(
    const GridPlace &tile, std::int64_t ring) const
{
	const std::int64_t squares = m_source.squares;
	const std::int64_t side = squares + 1 + (2 * ring);
	std::vector<std::optional<std::uint16_t>> samples;
	samples.reserve(static_cast<std::size_t>(side * side));
	for (std::int64_t row = -ring; row <= squares + ring; ++row)
		for (std::int64_t column = -ring; column <= squares + ring; ++column)
			samples.push_back(At((tile.row * squares) + row, (tile.column * squares) + column));
	return samples;
}


Geometry::TerrainPatch TerrainField::Patch(const GridPlace &tile) const
{
	Geometry::TerrainPatch patch{
	    .squares = m_source.squares,
	    .spacing = m_source.spacing,
	    .heights = {},
	    .error = m_source.error};
	for (const std::optional<std::uint16_t> &sample : Tile(tile))
		patch.heights.push_back(HeightOf(sample));
	const std::int64_t squares = m_source.squares;
	patch.holes = PatchHoles(tile.row * squares, tile.column * squares, patch);
	return patch;
}


Geometry::TerrainPatch TerrainField::FarPatch(const GridPlace &cluster) const
{
	Geometry::TerrainPatch patch{
	    .squares = static_cast<std::uint32_t>(m_squares), .spacing = m_source.spacing, .heights = {}};
	patch.ring = Geometry::TerrainFarRing(patch.squares);
	patch.heights.reserve(patch.Side() * patch.Side());
	const std::int64_t ring = patch.ring;
	for (std::int64_t row = -ring; row <= m_squares + ring; ++row)
		for (std::int64_t column = -ring; column <= m_squares + ring; ++column)
			patch.heights.push_back(
			    HeightOf(At((cluster.row * m_squares) + row, (cluster.column * m_squares) + column)));
	patch.holes = PatchHoles(cluster.row * m_squares, cluster.column * m_squares, patch);
	return patch;
}


float TerrainField::HeightOf(const std::optional<std::uint16_t> &sample) const
{
	const Physics::HeightField range{0, m_source.spacing, m_source.lowest, m_source.highest, {}};
	return sample ? Physics::HeightOf(range, *sample) : std::numeric_limits<float>::quiet_NaN();
}


bool TerrainField::Has(const GridPlace &cluster) const
{
	return m_clusters.contains(cluster);
}


std::array<std::array<std::int64_t, 2>, 3> TerrainField::TriangleAt(const glm::dvec2 &place) const
{
	const glm::dvec2 at = place / double{m_source.spacing};
	const glm::dvec2 corner = glm::floor(at);
	const glm::dvec2 in = at - corner;
	const auto row = static_cast<std::int64_t>(corner.y);
	const auto column = static_cast<std::int64_t>(corner.x);
	const std::int64_t east = in.x > in.y ? 1 : 0;
	return {{{row, column}, {row + 1 - east, column + east}, {row + 1, column + 1}}};
}


std::optional<double> TerrainField::Height(const glm::dvec2 &place) const
{
	const auto corners = TriangleAt(place);
	const std::optional<std::uint16_t> first = At(corners[0][0], corners[0][1]);
	const std::optional<std::uint16_t> side = At(corners[1][0], corners[1][1]);
	const std::optional<std::uint16_t> across = At(corners[2][0], corners[2][1]);
	if (!first || !side || !across || IsOpen(place))
		return std::nullopt;
	const glm::dvec2 at = place / double{m_source.spacing};
	const glm::dvec2 in = at - glm::floor(at);
	const auto [much, little] = std::pair{std::max(in.x, in.y), std::min(in.x, in.y)};
	const double height = HeightOf(first);
	const double beside = HeightOf(side);
	return height + (much * (beside - height)) + (little * (double{HeightOf(across)} - beside));
}


GridPlace TerrainField::ClusterAt(const glm::dvec2 &place) const
{
	const glm::dvec2 cluster =
	    glm::floor(place / (double{m_source.spacing} * static_cast<double>(m_squares)));
	return {static_cast<std::int32_t>(cluster.y), static_cast<std::int32_t>(cluster.x)};
}


TerrainPaint::TerrainPaint(
    const TerrainSource &source, const TerrainField &field, const Roads &roads,
    std::map<Place, std::vector<std::uint8_t>> paint)
    : m_source{source}, m_field{field}, m_roads{roads}, m_paint{std::move(paint)}
{
	for (const RoadSource &road : roads.Sources())
	{
		std::array<std::size_t, 2> &places = m_roadMaterials.emplace_back();
		for (std::size_t which = 0; which < places.size(); ++which)
		{
			const std::string &name = which == 0 ? road.material : road.shoulder;
			const auto found = std::ranges::find(source.materials, name, &TerrainMaterial::material);
			places[which] = static_cast<std::size_t>(found - source.materials.begin());
			if (found == source.materials.end() && !name.empty())
				throw std::runtime_error(
				    std::format(
				        "{}: it is laid of '{}', which is not among its terrain's materials", road.path,
				        name));
		}
	}
}


std::optional<std::uint8_t> TerrainPaint::PaintAt(
    std::size_t material, std::int64_t row, std::int64_t column) const
{
	const std::int64_t across = std::int64_t{m_source.squares} * m_source.tiles * kPaintTexels;
	const auto [clusterRow, rowIn] = Within(row, across);
	const auto [clusterColumn, columnIn] = Within(column, across);
	const GridPlace cluster{clusterRow, clusterColumn};
	if (!m_field.Has(cluster))
		return std::nullopt;
	const auto found = m_paint.find({material, cluster});
	return found == m_paint.end()
	           ? std::uint8_t{0}
	           : found->second[static_cast<std::size_t>((rowIn * across) + columnIn)];
}


TileWeights TerrainPaint::Tile(const GridPlace &tile) const
{
	const std::vector<TerrainMaterial> &materials = m_source.materials;
	const std::int64_t squares = m_source.squares;
	const std::int64_t side = squares * kPaintTexels;
	TileWeights tileWeights{static_cast<std::uint32_t>(side), materials.size(), {}};
	tileWeights.weights.resize(static_cast<std::size_t>(side * side) * materials.size());

	// The ground's height and lean at each sample, which a texel's are worked out between.
	std::vector<double> heights;
	std::vector<double> leans;
	if (std::ranges::any_of(materials, [](const TerrainMaterial &m) { return m.slope || m.height; }))
	{
		const Geometry::TerrainPatch patch = m_field.Patch(tile);
		for (std::int64_t row = 0; row <= squares; ++row)
			for (std::int64_t column = 0; column <= squares; ++column)
			{
				heights.push_back(
				    patch.heights[static_cast<std::size_t>(((row + 1) * (squares + 3)) + column + 1)]);
				leans.push_back(
				    glm::degrees(std::acos(double{Geometry::NormalAt(patch, row, column).y})));
			}
	}

	const auto placeOf = [&](std::int64_t texel) { return PlaceOfTexel(texel, squares); };
	const auto between = [&](const std::vector<double> &samples, double z, double x)
	{
		const auto row = static_cast<std::int64_t>(z);
		const auto column = static_cast<std::int64_t>(x);
		const auto along = [&](std::int64_t line)
		{
			const auto first = static_cast<std::size_t>((line * (squares + 1)) + column);
			const double share = x - static_cast<double>(column);
			return share == 0.0 ? samples[first]
			                    : samples[first] + (share * (samples[first + 1] - samples[first]));
		};
		const double share = z - static_cast<double>(row);
		return share == 0.0 ? along(row) : along(row) + (share * (along(row + 1) - along(row)));
	};
	const auto ruled = [](const std::optional<glm::vec2> &rule, double value)
	{
		return rule ? std::clamp(
		                  (value - double{rule->x}) / (double{rule->y} - double{rule->x}), 0.0, 1.0)
		            : 1.0;
	};

	// The paint at a texel, at an edge the mean of what lies either side of it.
	const GridPlace cluster{
	    Within(tile.row, m_source.tiles).first, Within(tile.column, m_source.tiles).first};
	const std::int64_t across = side * m_source.tiles;
	std::vector<const std::vector<std::uint8_t> *> own(materials.size());
	for (std::size_t material = 0; material < own.size(); ++material)
		if (const auto found = m_paint.find({material, cluster}); found != m_paint.end())
			own[material] = &found->second;
	const auto painted = [&](std::size_t material, std::int64_t row, std::int64_t column)
	{
		if (row != 0 && row != side - 1 && column != 0 && column != side - 1)
			return own[material] == nullptr
			           ? 0.0
			           : static_cast<double>((*own[material])[static_cast<std::size_t>(
			                 (((Within(tile.row, m_source.tiles).second * side) + row) * across) +
			                 (Within(tile.column, m_source.tiles).second * side) + column)]) /
			                 kWhole;
		int sum = 0;
		int count = 0;
		for (const std::int64_t up : {0, 1})
			for (const std::int64_t left : {0, 1})
			{
				if ((up == 1 && row != 0 && row != side - 1) ||
				    (left == 1 && column != 0 && column != side - 1))
					continue;
				if (const std::optional<std::uint8_t> paint = PaintAt(
				        material, (tile.row * side) + row + (row == 0 ? -up : up),
				        (tile.column * side) + column + (column == 0 ? -left : left)))
				{
					sum += *paint;
					++count;
				}
			}
		return static_cast<double>(sum) / (count * kWhole);
	};

	std::vector<bool> hasPaint(materials.size());
	for (const auto &[place, paint] : m_paint)
		hasPaint[place.first] = true;
	std::vector<double> shares(materials.size());
	std::vector<double> ofRoads(materials.size());
	const auto lay = [&](std::size_t material, double over)
	{
		for (double &share : shares)
			share *= 1.0 - over;
		shares[material] += over;
	};
	// What barren water has killed the ground of, by material.
	std::vector<std::pair<std::size_t, std::vector<WaterAt>>> dead;
	for (const Geometry::TerrainWater &water : m_source.water)
		if (!water.ground.empty())
			if (std::vector<WaterAt> found = WatersOf({&water, 1}, m_source, m_field, tile, 0.0);
			    !found.empty())
				dead.emplace_back(
				    static_cast<std::size_t>(
				        std::ranges::find(materials, water.ground, &TerrainMaterial::material) -
				        materials.begin()),
				    std::move(found));
	for (std::int64_t row = 0; row < side; ++row)
		for (std::int64_t column = 0; column < side; ++column)
		{
			std::ranges::fill(shares, 0.0);
			shares[0] = 1.0;
			for (std::size_t index = 1; index < materials.size(); ++index)
				if (const TerrainMaterial &material = materials[index];
				    material.slope || material.height)
					lay(index,
					    ruled(material.slope, between(leans, placeOf(row), placeOf(column))) *
					        ruled(material.height, between(heights, placeOf(row), placeOf(column))));
			for (const auto &[material, waters] : dead)
			{
				const WaterAt &at = waters[static_cast<std::size_t>((row * side) + column)];
				lay(material, at.IsUnder() ? 1.0 : 1.0 - at.alive);
			}
			for (std::size_t index = 0; index < materials.size(); ++index)
				if (hasPaint[index])
					lay(index, painted(index, row, column));

			// The roads' shoulders, and then the roads.
			const std::vector<RoadPlace> roads = m_roads.At(
			    (glm::dvec2{tile.column * squares, tile.row * squares} +
			     glm::dvec2{placeOf(column), placeOf(row)}) *
			    double{m_source.spacing});
			if (!roads.empty())
				for (const std::size_t which : {1u, 0u})
				{
					std::ranges::fill(ofRoads, 0.0);
					for (const RoadPlace &road : roads)
						if (const std::size_t material = m_roadMaterials[road.road][which];
						    material < materials.size())
							ofRoads[material] = std::max(
							    ofRoads[material],
							    which == 0 ? RoadLaid(road, double{m_source.spacing} / kPaintTexels)
							               : ShoulderLaid(road));
					for (std::size_t index = 0; index < materials.size(); ++index)
						if (ofRoads[index] > 0.0)
							lay(index, ofRoads[index]);
				}
			for (double &share : shares)
				share *= kWhole;
			Round(
			    shares, std::span{tileWeights.weights}.subspan(
			                static_cast<std::size_t>((row * side) + column) * materials.size(),
			                materials.size()));
		}
	return tileWeights;
}


double PlaceOfTexel(std::int64_t texel, std::int64_t squares)
{
	const std::int64_t side = squares * kPaintTexels;
	if (texel == 0 || texel == side - 1)
		return texel == 0 ? 0.0 : static_cast<double>(squares);
	return (static_cast<double>(texel) + 0.5) / kPaintTexels;
}


bool HasLevelBelow(std::uint32_t side)
{
	return side % 2 == 0 && side / 2 >= kFewestWeightTexels;
}


std::pair<std::uint32_t, std::uint32_t> HalvedFrom(std::uint32_t at, std::uint32_t side)
{
	if (at == 0 || at == (side / 2) - 1)
		return at == 0 ? std::pair{0u, 0u} : std::pair{side - 1, side - 1};
	return {2 * at, (2 * at) + 1};
}


std::vector<std::uint8_t> MaterialsOf(const TileWeights &weights)
{
	std::vector<bool> any(weights.materials);
	for (std::size_t index = 0; index < weights.weights.size(); ++index)
		if (weights.weights[index] != 0)
			any[index % weights.materials] = true;
	std::vector<std::uint8_t> materials;
	for (std::size_t material = 0; material < any.size(); ++material)
		if (any[material])
			materials.push_back(static_cast<std::uint8_t>(material));
	return materials;
}


std::vector<std::uint8_t> StrongestOf(const TileWeights &weights)
{
	const std::size_t squares = weights.side / kPaintTexels;
	std::vector<std::uint8_t> strongest;
	strongest.reserve(squares * squares);
	std::vector<int> sums(weights.materials);
	for (std::size_t square = 0; square < squares * squares; ++square)
	{
		std::ranges::fill(sums, 0);
		for (std::size_t down = 0; down < kPaintTexels; ++down)
			for (std::size_t along = 0; along < kPaintTexels; ++along)
			{
				const std::size_t row = (square / squares * kPaintTexels) + down;
				const std::size_t column = (square % squares * kPaintTexels) + along;
				for (std::size_t material = 0; material < sums.size(); ++material)
					sums[material] +=
					    weights.weights[(((row * weights.side) + column) * sums.size()) + material];
			}
		strongest.push_back(static_cast<std::uint8_t>(std::ranges::max_element(sums) - sums.begin()));
	}
	return strongest;
}


std::vector<std::vector<TextureLevel>> WeightImages(
    const TileWeights &weights, std::span<const std::uint8_t> materials, bool byBiome)
{
	const std::size_t count = materials.size();
	constexpr std::size_t kChannels = kWeightChannels;
	std::vector<std::vector<TextureLevel>> images((count + kChannels - 1) / kChannels);

	// A level's weights, a byte for each of the tile's materials.
	std::vector<std::uint8_t> level;
	level.reserve(std::size_t{weights.side} * weights.side * count);
	for (std::size_t texel = 0; texel < std::size_t{weights.side} * weights.side; ++texel)
		for (const std::uint8_t material : materials)
			level.push_back(weights.weights[(texel * weights.materials) + material]);
	std::vector<double> means(count);
	for (std::uint32_t side = weights.side;; side /= 2)
	{
		for (std::size_t image = 0; image < images.size(); ++image)
		{
			TextureLevel &written = images[image].emplace_back(TextureLevel{side, side, {}});
			written.pixels.reserve(std::size_t{side} * side * kChannels);
			for (std::size_t texel = 0; texel < std::size_t{side} * side; ++texel)
				for (std::size_t channel = 0; channel < kChannels; ++channel)
				{
					const std::size_t material = (image * kChannels) + channel;
					written.pixels.push_back(
					    material < count ? level[(texel * count) + material] : std::uint8_t{0});
				}
		}
		if (!HasLevelBelow(side))
			return images;
		const std::uint32_t below = side / 2;
		std::vector<std::uint8_t> halved(std::size_t{below} * below * count);
		for (std::uint32_t row = 0; row < below; ++row)
			for (std::uint32_t column = 0; column < below; ++column)
			{
				const auto [top, bottom] = HalvedFrom(row, side);
				const auto [left, right] = HalvedFrom(column, side);
				for (std::size_t material = 0; material < count; ++material)
				{
					const auto at = [&](std::uint32_t down, std::uint32_t along)
					{ return int{level[(((std::size_t{down} * side) + along) * count) + material]}; };
					means[material] =
					    (at(top, left) + at(top, right) + at(bottom, left) + at(bottom, right)) / 4.0;
					if (byBiome)
						means[material] = material == kShadeChannel
						                      ? std::floor(means[material])
						                      : static_cast<double>(at(top, left));
				}
				Round(
				    means,
				    std::span{halved}.subspan(((std::size_t{row} * below) + column) * count, count));
			}
		level = std::move(halved);
	}
}


namespace
{
std::runtime_error NotLaid(const std::string &path, const std::string &problem)
{
	return std::runtime_error(std::format("{}: ground cannot be laid of it: {}", path, problem));
}


GroundLayer ReadLayer(const Geometry::MaterialDefinition &material, const std::string &path)
{
	const auto refuse = [&](const std::string &problem) { return NotLaid(path, problem); };
	if (material.program != kLaidProgram)
		throw refuse(std::format("its program is '{}' and not '{}'", material.program, kLaidProgram));
	if (!material.animated.empty())
		throw refuse("its parameters move, and the ground's do not");
	GroundLayer layer;
	bool surfaced = false;
	for (const Geometry::MaterialParameter &parameter : material.parameters)
	{
		if (parameter.name == "ground")
		{
			layer.repeat = parameter.value.x;
			layer.relief = parameter.value.y;
		}
		else if (parameter.name == "metallicRoughness")
		{
			layer.metallic = parameter.value.x;
			layer.roughness = parameter.value.y;
			surfaced = true;
		}
		else if (parameter.name == "normalScale")
			layer.normalScale = parameter.value.x;
		else if (parameter.name == "baseColor")
			layer.baseColor = parameter.value;
		else if (parameter.name == "alphaTest")
			layer.cut = parameter.value.x;
		else
			throw refuse(std::format("the ground's program has no '{}'", parameter.name));
	}
	for (const Geometry::MaterialTexture &texture : material.textures)
	{
		if (texture.slot == "baseColor")
			layer.colorMap = texture.path;
		else if (texture.slot == "normal")
			layer.normalMap = texture.path;
		else if (texture.slot == "orm")
			layer.ormMap = texture.path;
		else
			throw refuse(std::format("the ground's program has no texture '{}'", texture.slot));
	}

	// Mesh's own default is in its program's file, which a game's tree has not.
	if (!surfaced)
		throw refuse("it does not say its metallicRoughness");
	return layer;
}
} // namespace


GroundLayer ReadRoadStrip(const Geometry::MaterialDefinition &material, const std::string &path)
{
	const GroundLayer layer = ReadLayer(material, path);
	if (layer.metallic != 0.0f || layer.baseColor != glm::vec4{1.0f})
		throw NotLaid(path, "a road's strip has no metallic or baseColor of its own");
	return layer;
}


GroundLayer ReadGroundLayer(
    const Geometry::MaterialDefinition &material, const std::string &path, double side)
{
	const auto refuse = [&](const std::string &problem) { return NotLaid(path, problem); };
	const GroundLayer layer = ReadLayer(material, path);
	if (layer.cut != 0.0f)
		throw refuse("the ground's program has no 'alphaTest' but for a road's strip");
	const double repeats = side / double{layer.repeat};
	if (!(layer.repeat > 0.0f) || !(layer.relief >= 0.0f) || !std::isfinite(repeats))
		throw refuse(
		    "its parameter 'ground' is not the metres a repeat of its textures covers, above nought, "
		    "and "
		    "then the depth of its relief in metres");
	if (repeats < 1.0 - kRepeatSlack || std::abs(repeats - std::round(repeats)) > kRepeatSlack)
		throw refuse(
		    std::format(
		        "a repeat of {} m does not divide a tile of {} m, and would break off at its edge",
		        layer.repeat, side));
	return layer;
}


Geometry::MaterialDefinition TileMaterial(
    std::span<const GroundLayer> layers, std::span<const std::string> weights, double side,
    const std::string &far, const std::optional<TileStrip> &strip,
    const std::optional<TilePlants> &plants, const std::optional<LandformGround> &landform,
    const std::optional<TileOver> &over)
{
	Geometry::MaterialDefinition material;
	material.program = "ground";
	material.parameters.push_back(
	    {"ground",
	     {static_cast<float>(1.0 / side), static_cast<float>(layers.size()), far.empty() ? 0.0f : 1.0f,
	      0.0f}});
	const auto texture = [&](std::string slot, const std::string &path)
	{
		if (!path.empty())
			material.textures.push_back({std::move(slot), path, {}, {}});
	};
	for (std::size_t index = 0; index < layers.size(); ++index)
	{
		const GroundLayer &layer = layers[index];
		material.parameters.push_back(
		    {std::format("layer{}", index),
		     {1.0f / layer.repeat, layer.relief, layer.normalScale, layer.roughness}});
		material.parameters.push_back(
		    {std::format("tint{}", index), {glm::vec3{layer.baseColor}, layer.metallic}});
		texture(std::format("color{}", index), layer.colorMap);
		texture(std::format("normal{}", index), layer.normalMap);
		texture(std::format("orm{}", index), layer.ormMap);
	}
	for (std::size_t index = 0; index < weights.size(); ++index)
		texture(std::format("weights{}", index), weights[index]);
	texture("far", far);
	if (strip)
	{
		material.parameters.push_back(
		    {"road",
		     {static_cast<float>(1.0 / strip->repeat), strip->layer.cut, strip->layer.normalScale,
		      strip->layer.roughness}});
		texture("road", strip->image);
		texture("roadColor", strip->layer.colorMap);
		texture("roadNormal", strip->layer.normalMap);
		texture("roadOrm", strip->layer.ormMap);
	}
	if (plants)
	{
		const std::array<float, Geometry::kMostShadingPlants> &shades = plants->shades;
		const auto some = [&](std::size_t word)
		{
			const PlantKinds first{(1ull << Geometry::kPlantsAFloat) - 1};
			return static_cast<float>(
			    ((plants->kinds >> (word * Geometry::kPlantsAFloat)) & first).to_ulong());
		};
		material.parameters.push_back(
		    {"plants", {some(0), plants->range.x, plants->range.y, plants->distance}});
		material.parameters.push_back({"shade0", {shades[0], shades[1], shades[2], shades[3]}});
		material.parameters.push_back({"shade1", {shades[4], shades[5], shades[6], shades[7]}});
		if ((plants->kinds >> Geometry::kPlantsAFloat).any())
			material.parameters.push_back({"kinds", {some(1), some(2), some(3), some(4)}});
		for (std::size_t index = 0; index < plants->cover.size(); ++index)
			texture(std::format("cover{}", index), plants->cover[index]);
		texture("heights", plants->heights);
	}
	if (landform)
	{
		material.parameters.push_back(
		    {"landform", {1.0f, static_cast<float>(landform->weighed), 0.0f, 0.0f}});
		for (std::size_t rule = 0; rule < landform->rules.size(); ++rule)
			material.parameters.push_back(
			    {std::format("rule{}", rule), glm::vec4{landform->rules[rule], 1.0f}});
	}
	if (over)
	{
		material.parameters.push_back(
		    {"over",
		     {over->color.empty() ? 0.0f : 1.0f, over->normal.empty() ? 0.0f : 1.0f, 0.0f, 0.0f}});
		if (!over->color.empty())
			texture("overColor", over->color);
		if (!over->normal.empty())
			texture("overNormal", over->normal);
	}
	return material;
}
} // namespace Jettison::Cook
