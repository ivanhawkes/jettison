#include <jettison/render/Plants.h>

#include <algorithm>
#include <cmath>
#include <numbers>

#include <jettison/core/Hash.h>
#include <jettison/geometry/Terrain.h>

namespace Jettison::Render
{
// The shaders' own source, as C++: both are written in the subset of GLSL that GLM accepts.
namespace Glsl
{
using namespace glm;
#define inout
#include "ground.glsl"
#include "plants.glsl"
#include "wind.glsl"
#undef inout
} // namespace Glsl

static_assert(Glsl::kPlantPatchPlants == kPlantPatchPlants);
static_assert(Glsl::kGroundPlants == kGroundPlantsParameter);
static_assert(Glsl::kGroundKinds == kGroundKindsParameter);

namespace
{
// The uses of a cell's hash that a place comes by (plant_place.comp).
constexpr std::uint32_t kRankUse = 2;
constexpr std::uint32_t kAcrossUse = 3;
constexpr std::uint32_t kDownUse = 4;

// High's, by which the grids are made: half as many again, half as far again.
constexpr float kHighDensity = 1.5f;
constexpr float kHighDistance = 1.5f;

// How many times a second a plant flutters to a metre a second of wind, and at the least.
constexpr double kFlutterRate = 0.18;
constexpr double kLeastFlutter = 0.4;


bool Outside(const Frustum &frustum, const glm::dvec3 &least, const glm::dvec3 &most)
{
	return std::ranges::any_of(
	    frustum.planes,
	    [&](const glm::dvec4 &plane)
	    {
		    const glm::dvec3 furthest{
		        plane.x > 0.0 ? most.x : least.x, plane.y > 0.0 ? most.y : least.y,
		        plane.z > 0.0 ? most.z : least.z};
		    return glm::dot(glm::dvec3{plane}, furthest) + plane.w < 0.0;
	    });
}


double Wrapped(double value, double turn)
{
	return value - (std::floor(value / turn) * turn);
}
} // namespace


PlantReach ReachOf(PlantDetail detail)
{
	switch (detail)
	{
		case PlantDetail::Off: return {};
		case PlantDetail::On: return {1.0f, 1.0f / kHighDensity};
		case PlantDetail::High: return {kHighDistance, 1.0f};
	}
	return {};
}


PlantGrid PlantGridOf(float density, std::size_t models, float clump, double side)
{
	const double patches =
	    side * std::sqrt(double{density} * double{kHighDensity} / static_cast<double>(models)) /
	    kPlantPatchCells;
	return {
	    static_cast<std::uint32_t>(std::max(std::lround(patches), 1L)) * kPlantPatchCells,
	    static_cast<std::uint32_t>(std::max(std::lround(side / double{clump}), 1L))};
}


void SeePatches(
    const PlantGrid &grid, const PlantStand &stand, const Frustum &frustum,
    std::vector<SeenPatch> &seen)
{
	const std::uint32_t patches = grid.cells / kPlantPatchCells;
	const double side = stand.side / patches;
	const double above =
	    std::max({stand.corner.y + stand.lowest, -(stand.corner.y + stand.highest + stand.tall), 0.0});
	if (above > stand.distance)
		return;
	const double across = std::sqrt((stand.distance * stand.distance) - (above * above));

	// The patches about the camera, which is at the origin, along one axis.
	const auto within = [&](double corner)
	{
		const auto last = static_cast<double>(patches - 1);
		return std::pair{
		    static_cast<std::uint32_t>(std::clamp(std::floor((-corner - across) / side), 0.0, last)),
		    static_cast<std::uint32_t>(std::clamp(std::floor((-corner + across) / side), 0.0, last))};
	};
	const auto apart = [&](double corner, std::uint32_t patch)
	{
		const double from = corner + (side * patch);
		return std::max({from, -(from + side), 0.0});
	};
	const auto [top, bottom] = within(stand.corner.z);
	const auto [left, right] = within(stand.corner.x);
	for (std::uint32_t row = top; row <= bottom; ++row)
		for (std::uint32_t column = left; column <= right; ++column)
		{
			const double away = glm::length(
			    glm::dvec3{apart(stand.corner.x, column), above, apart(stand.corner.z, row)});
			if (away > stand.distance)
				continue;
			const glm::dvec3 least =
			    stand.corner + glm::dvec3{
			                       (side * column) - stand.reach, stand.lowest - stand.reach,
			                       (side * row) - stand.reach};
			const glm::dvec3 most =
			    stand.corner + glm::dvec3{
			                       (side * (column + 1)) + stand.reach, stand.highest + stand.tall,
			                       (side * (row + 1)) + stand.reach};
			if (Outside(frustum, least, most))
				continue;
			const auto level = static_cast<std::uint32_t>(
			    std::ranges::upper_bound(stand.levels, static_cast<float>(away)) -
			    stand.levels.begin());
			seen.push_back(
			    {away, (column * kPlantPatchCells) | ((row * kPlantPatchCells) << 16u), level});
		}
}


bool PatchHas(
    const PlantGrid &grid, const SeenPatch &patch, std::span<const std::uint16_t> blocks,
    std::uint32_t squares, std::uint32_t biomes)
{
	const std::uint32_t across = Geometry::BiomeBlocksAlong(squares);

	// The blocks of its first cell and of its last, along one axis.
	const auto within = [&](std::uint32_t cell)
	{
		const std::uint32_t last = ((cell + kPlantPatchCells) * squares) - 1;
		return std::pair{
		    cell * squares / grid.cells / Geometry::kBiomeBlock,
		    last / grid.cells / Geometry::kBiomeBlock};
	};
	const auto [left, right] = within(patch.cells & 0xFFFFu);
	const auto [top, bottom] = within(patch.cells >> 16u);
	for (std::uint32_t row = top; row <= bottom; ++row)
		for (std::uint32_t column = left; column <= right; ++column)
			if ((blocks[(std::size_t{row} * across) + column] & biomes) != 0)
				return true;
	return false;
}


std::uint32_t PlantSeed(std::string_view kind, std::size_t model)
{
	return static_cast<std::uint32_t>(Core::HashCombine(Core::Fnv1a64(kind), model));
}


PlantPlace PlantPlaceOf(std::uint32_t seed, const PlantGrid &grid, glm::ivec2 tile, glm::uvec2 cell)
{
	const auto cells = static_cast<int>(grid.cells);
	const auto clumps = static_cast<int>(grid.clumps);
	const std::uint32_t hash = Glsl::PlantHashOf(
	    seed, (tile.x * cells) + static_cast<int>(cell.y), (tile.y * cells) + static_cast<int>(cell.x));
	const glm::vec2 at =
	    (glm::vec2{cell} +
	     glm::vec2{Glsl::PlantChance(hash, kAcrossUse), Glsl::PlantChance(hash, kDownUse)}) /
	    static_cast<float>(grid.cells);
	return {
	    at, Glsl::PlantChance(hash, kRankUse),
	    Glsl::PlantClump(seed, tile.x * clumps, tile.y * clumps, at * static_cast<float>(grid.clumps))};
}


float PlantGroup(float clump, float grown)
{
	return Glsl::PlantGroup(clump, grown);
}


float PlantsLeft(float away, float distance, float whole)
{
	return Glsl::PlantsLeft(away, distance, whole);
}


float PlantGrowth(float rank, float left)
{
	return Glsl::PlantGrowth(rank, left);
}


float PlantSizeOf(float chance, float young)
{
	return Glsl::PlantSizeOf(chance, young);
}


float PlantEdge(float grown, float thick, float young)
{
	return Glsl::PlantEdge(grown, thick, young);
}


float PlantTallest(float scale, float vary)
{
	return scale * (1.0f + vary) * (1.0f + Glsl::kPlantEdge);
}


GpuWind WindAt(const glm::dvec2 &velocity, const glm::dvec3 &camera, double seconds)
{
	const double speed = glm::length(velocity);
	const glm::dvec2 way = speed > 0.0 ? velocity / speed : glm::dvec2{1.0, 0.0};
	const glm::dvec2 place =
	    (glm::dvec2{camera.x, camera.z} - (velocity * seconds)) / double{Glsl::kGustSize};
	return {
	    glm::vec4{
	        Wrapped(place.x, Glsl::kWindCells), Wrapped(place.y, Glsl::kWindCells),
	        Wrapped(seconds * (kLeastFlutter + (kFlutterRate * speed)), 1.0), speed},
	    glm::vec4{
	        way, Wrapped(seconds / double{Glsl::kTreeTurn}, 1.0),
	        Wrapped(seconds / double{Glsl::kSwellTurn}, 1.0)}};
}


glm::vec2 BlownBy(const GpuWind &wind, const glm::vec2 &place, float own)
{
	return Glsl::WindAt(place, own, Glsl::Wind{wind.moment, wind.way});
}
} // namespace Jettison::Render
