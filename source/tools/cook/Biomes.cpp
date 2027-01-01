#include "Biomes.h"

#include <glm/common.hpp>
#include <glm/ext/vector_int2_sized.hpp>

#include <algorithm>
#include <cmath>
#include <format>
#include <limits>
#include <optional>
#include <stdexcept>

#include <jettison/reflect/Reflect.h>
#include <jettison/serialise/Archive.h>

namespace Jettison::Cook
{
namespace
{
constexpr Serialise::FormatVersion kBiomeVersion{1};

constexpr double kWhole = std::numeric_limits<std::uint8_t>::max();

// The places of a tile's texels to a square, its edges' among them: what chance goes by is whole
// numbers of these.
constexpr double kPlaces = 2.0 * kPaintTexels;

// How many places each way over a border a texel's mix is the mean of.
constexpr int kMixPlaces = 4;


void RegisterTypes()
{
	static const bool registered = []
	{
		using namespace Reflect;
		RegisterType<BiomePlant>("Cook.BiomePlant")
		    .Field<&BiomePlant::plant>("plant", Attribute::Saved)
		    .Field<&BiomePlant::share>("share", Attribute::Saved);
		RegisterType<Biome>("Cook.Biome").Field<&Biome::grows>("grows", Attribute::Saved);
		return true;
	}();
	(void)registered;
}


// How far each of a tile's texels is from the water a biome goes by, none over what it is under.
std::vector<double> ShoresOf(
    const LaidBiome &biome, const TerrainSource &source, const TerrainField &field,
    const GridPlace &tile)
{
	// As fresh: what barren water does to plants is no matter here, and its shore is one as any other.
	std::vector<Geometry::TerrainWater> waters;
	for (Geometry::TerrainWater water : source.water)
		if (biome.water.empty() ? water.kind != Geometry::TerrainWaterKind::Barren
		                        : std::ranges::find(biome.water, water.kind) != biome.water.end())
		{
			water.kind = Geometry::TerrainWaterKind::Fresh;
			waters.push_back(water);
		}
	const double furthest = double{std::max(biome.shore->x, biome.shore->y)};
	std::vector<double> shores;
	for (const WaterAt &at : WatersOf(waters, source, field, tile, furthest))
		shores.push_back(at.IsUnder() ? 0.0 : at.shore);
	return shores;
}
} // namespace


Biome ReadBiome(std::string_view text, const std::string &path)
{
	RegisterTypes();
	Biome biome;
	try
	{
		biome = Serialise::YamlArchive::Read<Biome>(text, kBiomeVersion);
	}
	catch (const std::exception &error)
	{
		throw std::runtime_error(std::format("{}: it is not a biome: {}", path, error.what()));
	}
	for (auto grown = biome.grows.begin(); grown != biome.grows.end(); ++grown)
	{
		if (std::ranges::find(biome.grows.begin(), grown, grown->plant, &BiomePlant::plant) != grown)
			throw std::runtime_error(std::format("{}: '{}' grows there twice", path, grown->plant));
		if (!(grown->share > 0.0f && grown->share <= 1.0f))
			throw std::runtime_error(
			    std::format("{}: the share of '{}' is above 0 and at most 1", path, grown->plant));
	}
	return biome;
}


TerrainBiomes::TerrainBiomes(
    const TerrainSource &source, const TerrainField &field,
    std::map<Place, std::vector<std::uint8_t>> paint)
    : m_source{source}, m_field{field}, m_paint{std::move(paint)}
{
}


TerrainBiomes::OnTile::OnTile(const TerrainBiomes &biomes, const GridPlace &tile)
    : m_biomes{biomes}, m_tile{tile}
{
	for (const LaidBiome &biome : biomes.m_source.biomes)
		m_shores.push_back(
		    biome.shore ? ShoresOf(biome, biomes.m_source, biomes.m_field, tile)
		                : std::vector<double>{});
}


glm::dvec2 TerrainBiomes::OnTile::PlaceAt(std::int64_t row, std::int64_t column) const
{
	const std::int64_t squares = m_biomes.m_source.squares;
	return glm::dvec2{m_tile.column * squares, m_tile.row * squares} +
	       glm::dvec2{PlaceOfTexel(column, squares), PlaceOfTexel(row, squares)};
}


Math::Random TerrainBiomes::OnTile::ChanceAt(std::int64_t row, std::int64_t column) const
{
	const glm::i64vec2 key{glm::round(PlaceAt(row, column) * kPlaces)};
	return Math::Random::FromKeys(static_cast<std::uint64_t>(key.x), static_cast<std::uint64_t>(key.y));
}


std::uint8_t TerrainBiomes::OnTile::At(
    std::int64_t row, std::int64_t column, double lean, double height) const
{
	Math::Random random = ChanceAt(row, column);
	const double across = double{m_biomes.m_source.border} / double{m_biomes.m_source.spacing};
	const double along = random.NextDouble() - 0.5;
	const double down = random.NextDouble() - 0.5;
	const Shares shares = SharesAt(row, column, lean, height, glm::dvec2{along, down} * across);
	double left = random.NextDouble();
	std::size_t chosen = 0;
	for (std::size_t biome = 0; biome < shares.size() && left >= 0.0; ++biome)
		if (shares[biome] > 0.0)
		{
			chosen = biome;
			left -= shares[biome];
		}
	return static_cast<std::uint8_t>(chosen);
}


std::uint8_t TerrainBiomes::OnTile::StrongestAt(
    std::int64_t row, std::int64_t column, double lean, double height) const
{
	const Shares shares = SharesAt(row, column, lean, height, glm::dvec2{0.0});
	return static_cast<std::uint8_t>(std::ranges::max_element(shares) - shares.begin());
}


TerrainBiomes::OnTile::Shares TerrainBiomes::OnTile::MixAt(
    std::int64_t row, std::int64_t column, double lean, double height) const
{
	// A place by chance in each of as many squares as the border is cut into: evenly spaced ones
	// would show as steps.
	Math::Random random = ChanceAt(row, column);
	const double across = double{m_biomes.m_source.border} / double{m_biomes.m_source.spacing};
	Shares mix{};
	for (int down = 0; down < kMixPlaces; ++down)
		for (int along = 0; along < kMixPlaces; ++along)
		{
			const double x = ((along + random.NextDouble()) / kMixPlaces) - 0.5;
			const double z = ((down + random.NextDouble()) / kMixPlaces) - 0.5;
			const Shares shares = SharesAt(row, column, lean, height, glm::dvec2{x, z} * across);
			for (std::size_t biome = 0; biome < mix.size(); ++biome)
				mix[biome] += shares[biome] / (kMixPlaces * kMixPlaces);
		}
	return mix;
}


TerrainBiomes::OnTile::Shares TerrainBiomes::OnTile::SharesAt(
    std::int64_t row, std::int64_t column, double lean, double height, const glm::dvec2 &aside) const
{
	const TerrainSource &source = m_biomes.m_source;
	Shares shares{};
	shares[0] = 1.0;
	const auto lay = [&](std::size_t biome, double share)
	{
		for (double &other : shares)
			other *= 1.0 - share;
		shares[biome] += share;
	};
	const auto texel = static_cast<std::size_t>((row * source.squares * kPaintTexels) + column);
	for (std::size_t index = 1; index < source.biomes.size(); ++index)
	{
		const LaidBiome &biome = source.biomes[index];
		if (!biome.slope && !biome.height && !biome.shore)
			continue;
		const double away =
		    m_shores[index].empty() ? std::numeric_limits<double>::infinity() : m_shores[index][texel];
		lay(index, Ruled(biome.slope, lean) * Ruled(biome.height, height) * Ruled(biome.shore, away));
	}

	// Past the terrain's end it is the tile's own paint, to its edge.
	const glm::dvec2 place = PlaceAt(row, column);
	const auto clusterOf = [&](const glm::i64vec2 &square)
	{ return m_biomes.m_field.ClusterAt((glm::dvec2{square} + 0.5) * double{source.spacing}); };
	glm::i64vec2 square{glm::floor(place + aside)};
	if (!m_biomes.m_field.Has(clusterOf(square)))
	{
		const std::int64_t squares = source.squares;
		const glm::i64vec2 first{m_tile.column * squares, m_tile.row * squares};
		square = glm::clamp(glm::i64vec2{glm::floor(place)}, first, first + squares - std::int64_t{1});
	}
	const GridPlace cluster = clusterOf(square);
	const std::int64_t across = std::int64_t{source.squares} * source.tiles;
	const glm::i64vec2 within = square - (glm::i64vec2{cluster.column, cluster.row} * across);
	for (std::size_t index = 0; index < source.biomes.size(); ++index)
		if (const auto paint = m_biomes.m_paint.find({index, cluster}); paint != m_biomes.m_paint.end())
			lay(index,
			    paint->second[static_cast<std::size_t>((within.y * across) + within.x)] / kWhole);
	return shares;
}
} // namespace Jettison::Cook
