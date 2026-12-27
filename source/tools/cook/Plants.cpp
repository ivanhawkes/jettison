#include "Plants.h"

#include <glm/trigonometric.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <format>
#include <limits>
#include <optional>
#include <stdexcept>

#include <jettison/serialise/Archive.h>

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

// How near a hole nothing grows, in squares: as far as a texel's cover reaches when it is drawn.
constexpr double kClearOfHoles = 0.5;


bool Between(float value, float least, float most)
{
	// Written so a NaN is out of range too.
	return value >= least && value <= most;
}


bool IsRule(const std::optional<glm::vec2> &rule)
{
	return !rule || (std::isfinite(rule->x) && std::isfinite(rule->y) && rule->x != rule->y);
}


double Ruled(const std::optional<glm::vec2> &rule, double value)
{
	return rule ? std::clamp((value - double{rule->x}) / (double{rule->y} - double{rule->x}), 0.0, 1.0)
	            : 1.0;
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
	      plant.dry.b, plant.dry.a, plant.tint, plant.through, plant.shade})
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
    const TerrainSource &source, std::vector<Geometry::TerrainPlant> plants, const TerrainField &field,
    const Roads &roads, std::map<Place, std::vector<std::uint8_t>> masks)
    : m_source{source}, m_plants{std::move(plants)}, m_field{field}, m_roads{roads},
      m_masks{std::move(masks)}
{
	for (const Geometry::TerrainPlant &plant : m_plants)
		if (!plant.material.empty() &&
		    std::ranges::find(source.materials, plant.material, &TerrainMaterial::material) ==
		        source.materials.end())
			throw std::runtime_error(
			    std::format(
			        "{}{}.yaml: it grows on '{}', which the terrain does not have", kPlantsDirectory,
			        plant.name, plant.material));
}


TileWeights PlantCover::Tile(const GridPlace &tile, const TileWeights &ground) const
{
	const std::int64_t side = ground.side;
	const std::int64_t tiles = m_source.tiles;
	const auto clusterOf = [&](std::int64_t at)
	{ return static_cast<std::int32_t>((at >= 0 ? at : at - tiles + 1) / tiles); };
	const GridPlace cluster{clusterOf(tile.row), clusterOf(tile.column)};
	const std::int64_t firstRow = (tile.row - (cluster.row * tiles)) * side;
	const std::int64_t firstColumn = (tile.column - (cluster.column * tiles)) * side;
	const Geometry::TerrainPatch patch = m_field.Patch(tile);

	struct Kind
	{
		const Geometry::TerrainPlant *pPlant;
		const std::vector<std::uint8_t> *pMask;
		std::optional<std::size_t> material;
	};
	std::vector<Kind> kinds;
	for (std::size_t kind = 0; kind < m_plants.size(); ++kind)
	{
		const auto mask = m_masks.find({kind, cluster});
		kinds.push_back(
		    {&m_plants[kind], mask == m_masks.end() ? nullptr : &mask->second, std::nullopt});
		if (!m_plants[kind].material.empty())
			kinds.back().material = static_cast<std::size_t>(
			    std::ranges::find(
			        m_source.materials, m_plants[kind].material, &TerrainMaterial::material) -
			    m_source.materials.begin());
	}

	TileWeights cover{ground.side, m_plants.size(), {}};
	cover.weights.reserve(static_cast<std::size_t>(side * side) * m_plants.size());
	for (std::int64_t row = 0; row < side; ++row)
		for (std::int64_t column = 0; column < side; ++column)
		{
			const double z = PlaceOfTexel(row, m_source.squares);
			const double x = PlaceOfTexel(column, m_source.squares);
			const std::int64_t nearRow = std::lround(z);
			const std::int64_t nearColumn = std::lround(x);
			const double height = patch.heights[static_cast<std::size_t>(
			    ((nearRow + patch.ring) * static_cast<std::int64_t>(patch.Side())) + nearColumn +
			    patch.ring)];
			const double lean =
			    glm::degrees(std::acos(double{Geometry::NormalAt(patch, nearRow, nearColumn).y}));
			double clear = 1.0;
			for (const RoadPlace &road : m_roads.At(
			         glm::dvec2{
			             (static_cast<double>(m_source.squares) * tile.column) + x,
			             (static_cast<double>(m_source.squares) * tile.row) + z} *
			         double{m_source.spacing}))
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
			for (const Kind &kind : kinds)
			{
				double grown = 0.0;
				if (kind.material)
				{
					const double share =
					    ground.weights[(texel * ground.materials) + *kind.material] / kWhole;
					const double edge = 4.0 * share * (1.0 - share);
					grown = std::min(
					    (share * double{kind.pPlant->grows.x}) + (edge * double{kind.pPlant->grows.y}),
					    1.0);
				}
				if (kind.pMask != nullptr)
				{
					const double paint = (*kind.pMask)[static_cast<std::size_t>(
					    ((firstRow + row) * side * tiles) + firstColumn + column)];
					grown = kind.material ? Painted(grown, paint) : paint / kWhole;
				}
				grown *= clear * Ruled(kind.pPlant->slope, lean) * Ruled(kind.pPlant->height, height);
				cover.weights.push_back(static_cast<std::uint8_t>(std::lround(grown * kWhole)));
			}
		}
	return cover;
}


std::uint32_t KindsOf(const TileWeights &cover)
{
	std::uint32_t kinds = 0;
	for (std::size_t index = 0; index < cover.weights.size(); ++index)
		if (cover.weights[index] != 0)
			kinds |= 1u << (index % cover.materials);
	return kinds;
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
