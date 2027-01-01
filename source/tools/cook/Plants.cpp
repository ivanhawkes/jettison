#include "Plants.h"

#include <glm/trigonometric.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <format>
#include <limits>
#include <optional>
#include <stdexcept>

#include <jettison/core/Text.h>
#include <jettison/reflect/Reflect.h>
#include <jettison/serialise/Archive.h>

#include "Water.h"

namespace Jettison::Cook
{
namespace
{
constexpr Serialise::FormatVersion kPlantVersion{1};

constexpr double kWhole = std::numeric_limits<std::uint8_t>::max();

// The most of a kind to a square metre, and how far off one may be drawn, in metres: past either a
// frame would place millions.
constexpr float kDensest = 64.0f;
constexpr float kFurthestDrawn = 400.0f;

// The most models and levels a kind has: what a frame's list of them has room for
// (Render::kMostPlantModels).
constexpr std::size_t kMostModels = 4;
constexpr std::size_t kMostLevels = 4;

// The grey of a kind's paint, of 255, that leaves what grows by itself as it is
// (jettison_ground.py's AS_IT_GROWS).
constexpr double kAsItGrows = 128.0;

// The share of its whole over which a range of depth thins out at each end, in no more metres than
// these, and a reach from a shore at its far one.
constexpr double kRangeEdge = 0.25;
constexpr double kDeepestEdge = 0.5;

// How near a hole nothing grows, in squares: as far as a texel's cover reaches when it is drawn.
constexpr double kClearOfHoles = 0.5;


bool Between(float value, float least, float most)
{
	// Written so a NaN is out of range too.
	return value >= least && value <= most;
}


// How a range thins out at an end, by how far within it a value is and over how much it does.
double Within(double inside, double over)
{
	return std::clamp(inside / over, 0.0, 1.0);
}


bool Takes(const Geometry::TerrainPlant &plant, Geometry::TerrainWaterKind kind)
{
	return kind != Geometry::TerrainWaterKind::Barren &&
	       (plant.water.empty() || std::ranges::find(plant.water, kind) != plant.water.end());
}


double GrownBy(const Geometry::TerrainPlant &plant, const WaterAt &at)
{
	const double alive = plant.living.value_or(true) ? at.alive : 1.0;
	if (!plant.depth)
		return at.IsUnder() ? 0.0 : alive;
	if (at.pWater == nullptr || !Takes(plant, at.pWater->kind))
		return 0.0;
	const glm::dvec2 depth{*plant.depth};
	const double shore = plant.shore ? Within(*plant.shore - at.shore, *plant.shore * kRangeEdge) : 1.0;
	return alive * shore *
	       Within(
	           std::min(at.depth - depth.x, depth.y - at.depth),
	           std::min((depth.y - depth.x) * kRangeEdge, kDeepestEdge));
}


// What grows by itself, painted over: as it is under kAsItGrows, none under black and whole under
// white.
double Painted(double grown, double paint)
{
	return paint <= kAsItGrows ? grown * paint / kAsItGrows
	                           : grown + ((1.0 - grown) * (paint - kAsItGrows) / (kWhole - kAsItGrows));
}


std::string ProblemOf(const Geometry::TerrainPlant &plant)
{
	if (plant.models.empty() || plant.models.size() > kMostModels)
		return std::format("it has 1 to {} models", kMostModels);
	if (plant.levels.size() >= kMostLevels || !std::ranges::is_sorted(plant.levels) ||
	    !std::ranges::all_of(plant.levels, [](float at) { return Between(at, 0.0f, kFurthestDrawn); }))
		return std::format("its levels are {} distances at most, nearest first", kMostLevels - 1);
	if (!IsRule(plant.slope) || !IsRule(plant.height))
		return "it grows by a slope or a height that is not two different numbers";
	if (!plant.depth && (plant.shore || !plant.water.empty()))
		return "it has a shore or a kind of water, and no depth to say how much of it";
	if (plant.depth && !(std::isfinite(plant.depth->x) && std::isfinite(plant.depth->y) &&
	                     plant.depth->x < plant.depth->y))
		return "its depth is two numbers of metres, the lesser first";
	if (plant.depth && plant.depth->x < 0.0f && !plant.shore)
		return "its depth goes above the water, and it has no shore to say how far from it";
	if (plant.shore && !(*plant.shore > 0.0f && *plant.shore <= kFurthestShore))
		return std::format("its shore is above 0 and at most {}", kFurthestShore);
	if (std::ranges::find(plant.water, Geometry::TerrainWaterKind::Barren) != plant.water.end())
		return "it is to grow in barren water, which is the kind that nothing grows in";
	if (!Between(plant.density, std::numeric_limits<float>::min(), kDensest))
		return std::format("its density is above 0 and at most {}", kDensest);
	if (!Between(plant.distance, 1.0f, kFurthestDrawn))
		return std::format("its distance is 1 to {}", kFurthestDrawn);
	if (!(plant.scale.x > 0.0f) || !Between(plant.scale.y, plant.scale.x, 10.0f))
		return "its scale is two numbers above 0, the lesser first, and 10 at most";
	if (!Between(plant.lean, 0.0f, 60.0f) || !Between(plant.clumps.x, 0.5f, 100.0f) ||
	    !Between(plant.sway, 0.0f, 1.0f))
		return "its lean is 0 to 60, its clumps 0.5 to 100 across, and its sway 0 to 1";
	if (!Between(plant.vary.x, 1.0f, 1000.0f))
		return "its patches are 1 to 1000 across";
	for (const float share :
	     {plant.grows.x, plant.grows.y, plant.clumps.y, plant.vary.y, plant.dry.r, plant.dry.g,
	      plant.dry.b, plant.dry.a, plant.tint, plant.through, plant.shade, plant.young})
		if (!Between(share, 0.0f, 1.0f))
			return "how much of it grows, is thinned between clumps and varies, its dry colour and "
			       "share, tint, through and shade are 0 to 1";
	return {};
}
} // namespace


Geometry::TerrainPlant ReadPlant(std::string_view text, const std::string &path)
{
	Geometry::RegisterTerrainTypes();
	Geometry::TerrainPlant plant;
	try
	{
		plant = Serialise::YamlArchive::Read<Geometry::TerrainPlant>(text, kPlantVersion);
	}
	catch (const std::exception &error)
	{
		throw std::runtime_error(std::format("{}: it is not a plant: {}", path, error.what()));
	}
	if (const std::string problem = ProblemOf(plant); !problem.empty())
		throw std::runtime_error(std::format("{}: {}", path, problem));
	return plant;
}


PlantCover::PlantCover(
    const TerrainSource &source, std::vector<Geometry::TerrainPlant> plants,
    std::span<const Biome> biomes, const TerrainField &field, const Roads &roads,
    std::map<Place, std::vector<std::uint8_t>> masks,
    std::map<Place, std::vector<std::uint8_t>> biomePaint)
    : m_source{source}, m_plants{std::move(plants)}, m_where{source, field, std::move(biomePaint)},
      m_field{field}, m_roads{roads}, m_masks{std::move(masks)}
{
	// Those of no biome, which grow in every one.
	std::vector<Growing> everywhere;
	for (std::size_t plant = 0; plant < m_plants.size(); ++plant)
		if (std::ranges::none_of(
		        biomes,
		        [&](const Biome &biome)
		        {
			        return std::ranges::find(biome.grows, m_plants[plant].name, &BiomePlant::plant) !=
			               biome.grows.end();
		        }))
			everywhere.push_back({plant, std::nullopt});
	for (const Biome &biome : biomes)
	{
		std::vector<Growing> &growing = m_growing.emplace_back();
		for (const BiomePlant &grown : biome.grows)
			growing.push_back(
			    {static_cast<std::size_t>(
			         std::ranges::find(m_plants, grown.plant, &Geometry::TerrainPlant::name) -
			         m_plants.begin()),
			     grown.share});
		growing.insert(growing.end(), everywhere.begin(), everywhere.end());
		Geometry::TerrainBiome &listed = m_biomes.emplace_back(Geometry::TerrainBiome{biome.name, {}});
		std::vector<std::string> own;
		std::vector<std::string> shared;
		for (const auto &[plant, share] : growing)
		{
			listed.plants.push_back(static_cast<std::uint32_t>(plant));
			(share ? own : shared).push_back(m_plants[plant].name);
		}
		if (growing.size() > Geometry::kMostBiomePlants)
			throw std::runtime_error(
			    std::format(
			        "{}{}.yaml: a biome has {} kinds at most, and this has {}: {} of its own ({}) "
			        "and {} that the terrain has grow in every one ({})",
			        kBiomesDirectory, biome.name, Geometry::kMostBiomePlants, growing.size(),
			        own.size(), Core::Join(own, ", "), shared.size(), Core::Join(shared, ", ")));
	}
	if (m_growing.empty())
		m_growing.push_back(std::move(everywhere));

	for (const Geometry::TerrainPlant &plant : m_plants)
		if (!plant.material.empty() &&
		    std::ranges::find(source.materials, plant.material, &TerrainMaterial::material) ==
		        source.materials.end())
			throw std::runtime_error(
			    std::format(
			        "{}{}.yaml: it grows on '{}', which the terrain does not have", kPlantsDirectory,
			        plant.name, plant.material));
}


std::vector<std::string> PlantCover::Warnings(const std::string &path) const
{
	std::vector<std::string> warnings;
	for (const Geometry::TerrainPlant &plant : m_plants)
	{
		if (!plant.depth || std::ranges::any_of(
		                        m_source.water, [&](const Geometry::TerrainWater &water)
		                        { return Takes(plant, water.kind); }))
			continue;
		std::vector<std::string> kinds;
		for (const Geometry::TerrainWaterKind kind : plant.water)
			kinds.emplace_back(Reflect::EnumName(kind));
		warnings.push_back(
		    std::format(
		        "{}{}.yaml: it grows by {}water, and {} has none, so it grows nowhere",
		        kPlantsDirectory, plant.name, kinds.empty() ? "" : Core::Join(kinds, " or ") + " ",
		        path));
	}
	return warnings;
}


TileCover PlantCover::Tile(const GridPlace &tile, const TileWeights &ground) const
{
	const std::int64_t side = ground.side;
	const std::int64_t tiles = m_source.tiles;
	const auto clusterOf = [&](std::int64_t at)
	{ return static_cast<std::int32_t>((at >= 0 ? at : at - tiles + 1) / tiles); };
	const GridPlace cluster{clusterOf(tile.row), clusterOf(tile.column)};
	const std::int64_t firstRow = (tile.row - (cluster.row * tiles)) * side;
	const std::int64_t firstColumn = (tile.column - (cluster.column * tiles)) * side;
	const Geometry::TerrainPatch patch = m_field.Patch(tile);

	// The ground nearest a texel: how far it leans, in degrees, and its height.
	const auto groundAt = [&](std::int64_t row, std::int64_t column)
	{
		const std::int64_t nearRow = std::lround(PlaceOfTexel(row, m_source.squares));
		const std::int64_t nearColumn = std::lround(PlaceOfTexel(column, m_source.squares));
		const double height = patch.heights[static_cast<std::size_t>(
		    ((nearRow + patch.ring) * static_cast<std::int64_t>(patch.Side())) + nearColumn +
		    patch.ring)];
		return std::pair{
		    glm::degrees(std::acos(double{Geometry::NormalAt(patch, nearRow, nearColumn).y})), height};
	};

	// Which biome each texel is of, and by the biomes the tile has any of, how many channels it needs.
	TileCover cover;
	std::vector<std::uint8_t> biomes;
	std::optional<TerrainBiomes::OnTile> where;
	std::size_t channels = m_growing.front().size();
	if (!m_biomes.empty())
	{
		where.emplace(m_where, tile);
		biomes.reserve(static_cast<std::size_t>(side * side));
		const std::int64_t across = Geometry::BiomeBlocksAlong(m_source.squares);
		cover.blocks.resize(static_cast<std::size_t>(across * across));

		// A plant's chance takes it to a texel beside its own (plant_place.comp).
		const auto blockOf = [&](std::int64_t texel)
		{
			return std::clamp<std::int64_t>(texel, 0, side - 1) /
			       (std::int64_t{kPaintTexels} * Geometry::kBiomeBlock);
		};
		for (std::int64_t row = 0; row < side; ++row)
			for (std::int64_t column = 0; column < side; ++column)
			{
				const auto [lean, height] = groundAt(row, column);
				biomes.push_back(where->At(row, column, lean, height));
				for (const std::int64_t down : {blockOf(row - 1), blockOf(row + 1)})
					for (const std::int64_t along : {blockOf(column - 1), blockOf(column + 1)})
						cover.blocks[static_cast<std::size_t>((down * across) + along)] |=
						    static_cast<std::uint16_t>(1u << biomes.back());
				if (row % kPaintTexels == 0 && column % kPaintTexels == 0)
					cover.biomes.push_back(where->StrongestAt(row, column, lean, height));
			}
		channels = 0;
		for (std::size_t biome = 0; biome < m_biomes.size(); ++biome)
			if (std::ranges::find(biomes, static_cast<std::uint8_t>(biome)) != biomes.end())
				channels = std::max(channels, Geometry::kBiomeChannels + m_growing[biome].size());
	}

	struct Kind
	{
		std::size_t plant;
		std::optional<float> share;
		const Geometry::TerrainPlant *pPlant;
		const std::vector<std::uint8_t> *pMask;
		std::optional<std::size_t> material;
	};
	std::vector<std::vector<Kind>> growing;
	for (const std::vector<Growing> &every : m_growing)
	{
		std::vector<Kind> &kinds = growing.emplace_back();
		for (const auto &[plant, share] : every)
		{
			const auto mask = m_masks.find({plant, cluster});
			kinds.push_back(
			    {plant, share, &m_plants[plant], mask == m_masks.end() ? nullptr : &mask->second,
			     std::nullopt});
			if (!m_plants[plant].material.empty())
				kinds.back().material = static_cast<std::size_t>(
				    std::ranges::find(
				        m_source.materials, m_plants[plant].material, &TerrainMaterial::material) -
				    m_source.materials.begin());
		}
	}

	double asked = 0.0;
	for (const Geometry::TerrainPlant &plant : m_plants)
		asked = std::max(asked, double{plant.shore.value_or(0.0f)});
	const std::vector<WaterAt> waters = WatersOf(m_source.water, m_source, m_field, tile, asked);
	cover.channels = {ground.side, channels, {}};
	std::vector<std::uint8_t> &weights = cover.channels.weights;
	weights.reserve(static_cast<std::size_t>(side * side) * channels);
	for (std::int64_t row = 0; row < side; ++row)
		for (std::int64_t column = 0; column < side; ++column)
		{
			const double z = PlaceOfTexel(row, m_source.squares);
			const double x = PlaceOfTexel(column, m_source.squares);
			const auto [lean, height] = groundAt(row, column);
			const glm::dvec2 place =
			    glm::dvec2{
			        (static_cast<double>(m_source.squares) * tile.column) + x,
			        (static_cast<double>(m_source.squares) * tile.row) + z} *
			    double{m_source.spacing};
			double clear = 1.0;
			for (const RoadPlace &road : m_roads.At(place))
				clear = std::min(
				    clear, 1.0 - std::max(
				                     RoadLaid(road, double{m_source.spacing} / kPaintTexels),
				                     ShoulderLaid(road)));
			for (const double down : {-kClearOfHoles, 0.0, kClearOfHoles})
				for (const double along : {-kClearOfHoles, 0.0, kClearOfHoles})
					if (m_field.IsOpen(
					        glm::dvec2{
					            (static_cast<double>(m_source.squares) * tile.column) + x + along,
					            (static_cast<double>(m_source.squares) * tile.row) + z + down} *
					        double{m_source.spacing}))
						clear = 0.0;
			const auto texel = static_cast<std::size_t>((row * side) + column);
			const auto grownAt = [&](const Kind &kind)
			{
				double grown = kind.share ? 1.0 : 0.0;
				if (kind.material)
				{
					const double share =
					    ground.weights[(texel * ground.materials) + *kind.material] / kWhole;
					const double edge = 4.0 * share * (1.0 - share);
					grown = std::min(
					    (share * double{kind.pPlant->grows.x}) + (edge * double{kind.pPlant->grows.y}),
					    1.0);
				}
				grown *= double{kind.share.value_or(1.0f)};
				if (kind.pMask != nullptr)
				{
					const double paint = (*kind.pMask)[static_cast<std::size_t>(
					    ((firstRow + row) * side * tiles) + firstColumn + column)];
					grown = kind.material || kind.share ? Painted(grown, paint) : paint / kWhole;
				}
				grown *= clear * Ruled(kind.pPlant->slope, lean) * Ruled(kind.pPlant->height, height);
				if (!waters.empty())
					grown *= GrownBy(*kind.pPlant, waters[texel]);
				else if (kind.pPlant->depth)
					grown = 0.0;
				return grown;
			};
			if (!biomes.empty())
				weights.insert(weights.end(), {biomes[texel], 0});
			for (const Kind &kind : growing[biomes.empty() ? 0 : biomes[texel]])
			{
				weights.push_back(static_cast<std::uint8_t>(std::lround(grownAt(kind) * kWhole)));
				if (weights.back() != 0)
					cover.kinds.set(kind.plant);
			}
			if (!biomes.empty())
			{
				// Of all that are mixed there, and not the one chance took: its shade would lie in
				// squares of a texel, where its few plants may not stand.
				const TerrainBiomes::OnTile::Shares mix = where->MixAt(row, column, lean, height);
				double shade = 0.0;
				for (std::size_t biome = 0; biome < growing.size(); ++biome)
					if (const double share = mix[biome]; share > 0.0)
						for (const Kind &kind : growing[biome])
							shade += share * grownAt(kind) * double{kind.pPlant->shade};
				weights.resize((texel + 1) * channels);
				weights[(texel * channels) + kShadeChannel] =
				    static_cast<std::uint8_t>(std::lround(std::min(shade, 1.0) * kWhole));
			}
		}
	return cover;
}


TextureLevel HeightImage(const TerrainField &field, const GridPlace &tile, std::uint32_t squares)
{
	const std::vector<std::optional<std::uint16_t>> samples = field.Tile(tile, 0);
	const Geometry::TerrainPatch patch = field.Patch(tile);
	const std::uint32_t side = squares + 1;
	TextureLevel image{side, side, {}};
	image.pixels.reserve(samples.size() * kWeightChannels);
	const auto packed = [](float along)
	{ return static_cast<std::uint8_t>(std::lround((along * 0.5f + 0.5f) * kWhole)); };
	for (std::uint32_t row = 0; row < side; ++row)
		for (std::uint32_t column = 0; column < side; ++column)
		{
			const std::uint16_t height = *samples[(std::size_t{row} * side) + column];
			const glm::vec3 normal = Geometry::NormalAt(patch, row, column);
			image.pixels.push_back(static_cast<std::uint8_t>(height >> 8u));
			image.pixels.push_back(static_cast<std::uint8_t>(height & 0xFFu));
			image.pixels.push_back(packed(normal.x));
			image.pixels.push_back(packed(normal.z));
		}
	return image;
}
} // namespace Jettison::Cook
