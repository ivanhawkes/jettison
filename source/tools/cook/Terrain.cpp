#include "Terrain.h"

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


void RegisterTypes()
{
	static const bool registered = []
	{
		using namespace Reflect;
		RegisterType<TerrainSource>("Cook.TerrainSource")
		    .Field<&TerrainSource::lowest>("lowest", Attribute::Saved)
		    .Field<&TerrainSource::highest>("highest", Attribute::Saved)
		    .Field<&TerrainSource::spacing>("spacing", Attribute::Saved)
		    .Field<&TerrainSource::squares>("squares", Attribute::Saved)
		    .Field<&TerrainSource::tiles>("tiles", Attribute::Saved)
		    .Field<&TerrainSource::error>("error", Attribute::Saved)
		    .Field<&TerrainSource::material>("material", Attribute::Saved);
		return true;
	}();
	(void)registered;
}


// The cluster a sample or a tile is in, along one axis, and which of its own it is.
std::pair<std::int32_t, std::int64_t> Within(std::int64_t at, std::int64_t across)
{
	const std::int64_t cluster = (at >= 0 ? at : at - across + 1) / across;
	return {static_cast<std::int32_t>(cluster), at - (cluster * across)};
}
} // namespace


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
	if (!heights || !measures || !counts || source.material.empty())
		throw std::runtime_error(
		    std::format(
		        "{}: a terrain needs its lowest under its highest, a spacing above 0, an error of at "
		        "least 0, 2 to {} squares a tile, 1 to {} tiles a cluster, and a material",
		        path, kMostSquares, kMostTiles));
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
						        directory, NameOf(place), NameOf(other), kHeightsExtension, here,
						        there));
				}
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


Physics::HeightField TerrainField::Cluster(const GridPlace &cluster) const
{
	return {
	    static_cast<std::uint32_t>(m_squares + 1), m_source.spacing, m_source.lowest, m_source.highest,
	    m_clusters.at(cluster)};
}


std::vector<std::optional<std::uint16_t>> TerrainField::Tile(const GridPlace &tile) const
{
	const std::int64_t squares = m_source.squares;
	std::vector<std::optional<std::uint16_t>> samples;
	samples.reserve(static_cast<std::size_t>((squares + 3) * (squares + 3)));
	for (std::int64_t row = -1; row <= squares + 1; ++row)
		for (std::int64_t column = -1; column <= squares + 1; ++column)
			samples.push_back(At((tile.row * squares) + row, (tile.column * squares) + column));
	return samples;
}


Geometry::TerrainPatch TerrainField::Patch(const GridPlace &tile) const
{
	Geometry::TerrainPatch patch{
	    m_source.squares, m_source.spacing, {}, m_source.material, m_source.error};
	const Physics::HeightField range{0, m_source.spacing, m_source.lowest, m_source.highest, {}};
	for (const std::optional<std::uint16_t> &sample : Tile(tile))
		patch.heights.push_back(
		    sample ? Physics::HeightOf(range, *sample) : std::numeric_limits<float>::quiet_NaN());
	return patch;
}
} // namespace Jettison::Cook
