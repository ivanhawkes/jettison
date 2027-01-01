#include "Water.h"

#include <glm/common.hpp>
#include <glm/ext/vector_int2_sized.hpp>
#include <glm/geometric.hpp>
#include <glm/vector_relational.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <optional>

#include <jettison/math/Random.h>

namespace Jettison::Cook
{
namespace
{
// How far from a barren water's shore the ground is dead where it does not say, in metres, and the
// share of that within which nothing grows. It thins back to all of it over the rest.
constexpr float kDeadGround = 4.0f;
constexpr double kQuiteDead = 0.5;

// It reaches less far in one place than in the next, down to this share of what it says, over so many
// metres.
constexpr double kLeastDead = 0.5;
constexpr double kDeadPatch = 4.0;


double DistanceTo(const std::array<glm::dvec2, 2> &line, const glm::dvec2 &place)
{
	const glm::dvec2 along = line[1] - line[0];
	const double length = glm::dot(along, along);
	const double share =
	    length > 0.0 ? std::clamp(glm::dot(place - line[0], along) / length, 0.0, 1.0) : 0.0;
	return glm::distance(place, line[0] + (along * share));
}


// The share of its dead ground's width that a barren water reaches at a place, by that alone, so that
// two tiles agree on their join.
double DeadReach(const glm::dvec2 &place)
{
	const glm::dvec2 patch = place / kDeadPatch;
	const glm::i64vec2 least{glm::floor(patch)};
	const glm::dvec2 along = glm::smoothstep(0.0, 1.0, patch - glm::dvec2{least});
	const auto chance = [&](std::int64_t right, std::int64_t down)
	{
		return Math::Random::FromKeys(
		           static_cast<std::uint64_t>(least.x + right),
		           static_cast<std::uint64_t>(least.y + down))
		    .NextDouble();
	};
	return glm::mix(
	    kLeastDead, 1.0,
	    glm::mix(
	        glm::mix(chance(0, 0), chance(1, 0), along.x),
	        glm::mix(chance(0, 1), chance(1, 1), along.x), along.y));
}


bool Holds(const Geometry::TerrainWater &water, const glm::dvec2 &place)
{
	return glm::all(glm::lessThanEqual(glm::abs(place - water.middle), water.size * 0.5));
}


// Where a water's surface meets the ground, a line at most on each of its triangles, within bounds
// given in samples.
std::vector<std::array<glm::dvec2, 2>> ShoresOf(
    const Geometry::TerrainWater &water, const TerrainField &field, double spacing,
    const glm::i64vec2 &first, const glm::i64vec2 &last)
{
	struct Corner
	{
		glm::dvec2 place;
		std::optional<double> over;
	};
	std::vector<std::array<glm::dvec2, 2>> shores;
	const std::int64_t across = last.x - first.x + 1;
	std::vector<Corner> corners;
	for (std::int64_t row = first.y; row <= last.y; ++row)
		for (std::int64_t column = first.x; column <= last.x; ++column)
		{
			const glm::dvec2 place = glm::dvec2{column, row} * spacing;
			corners.push_back({place, field.Height(place)});
			if (corners.back().over)
				*corners.back().over -= water.height;
		}
	const auto cornerAt = [&](std::int64_t row, std::int64_t column) -> const Corner &
	{ return corners[static_cast<std::size_t>((row * across) + column)]; };
	for (std::int64_t row = 0; row < last.y - first.y; ++row)
		for (std::int64_t column = 0; column + 1 < across; ++column)
			for (const std::int64_t east : {0, 1})
			{
				const std::array triangle{
				    &cornerAt(row, column), &cornerAt(row + 1 - east, column + east),
				    &cornerAt(row + 1, column + 1)};
				if (std::ranges::any_of(triangle, [](const Corner *pAt) { return !pAt->over; }))
					continue;
				std::array<glm::dvec2, 2> line{};
				std::size_t met = 0;
				for (std::size_t from = 0; from < triangle.size(); ++from)
				{
					const Corner &one = *triangle[from];
					const Corner &two = *triangle[(from + 1) % triangle.size()];
					if ((*one.over < 0.0) != (*two.over < 0.0))
						line[met++] =
						    glm::mix(one.place, two.place, *one.over / (*one.over - *two.over));
				}
				if (met == line.size() && Holds(water, (line[0] + line[1]) * 0.5))
					shores.push_back(line);
			}
	return shores;
}
} // namespace


std::vector<WaterAt> WatersOf(
    std::span<const Geometry::TerrainWater> waters, const TerrainSource &source,
    const TerrainField &field, const GridPlace &tile, double asked)
{
	const double spacing = source.spacing;
	const std::int64_t side = std::int64_t{source.squares} * kPaintTexels;
	const glm::dvec2 corner = glm::dvec2{tile.column, tile.row} * (spacing * source.squares);
	const glm::dvec2 end = corner + (spacing * source.squares);
	const auto placeAt = [&](std::int64_t row, std::int64_t column)
	{
		return corner +
		       (glm::dvec2{PlaceOfTexel(column, source.squares), PlaceOfTexel(row, source.squares)} *
		        spacing);
	};

	std::vector<WaterAt> found;
	for (const Geometry::TerrainWater &water : waters)
	{
		const bool isBarren = water.kind == Geometry::TerrainWaterKind::Barren;
		const double dead = water.dead.value_or(kDeadGround);
		const double reach = isBarren ? dead : asked;
		const glm::dvec2 from = glm::max(water.middle - (water.size * 0.5), corner - reach);
		const glm::dvec2 to = glm::min(water.middle + (water.size * 0.5), end + reach);
		if (glm::any(glm::greaterThan(from, to)))
			continue;
		found.resize(static_cast<std::size_t>(side * side));

		std::vector<double> shore(found.size(), std::numeric_limits<double>::infinity());
		const auto texelsTo = [&](const glm::dvec2 &place)
		{ return (place - corner) * (kPaintTexels / spacing); };
		if (reach > 0.0)
			for (const std::array<glm::dvec2, 2> &line : ShoresOf(
			         water, field, spacing, glm::i64vec2{glm::floor(from / spacing)},
			         glm::i64vec2{glm::ceil(to / spacing)}))
			{
				const glm::i64vec2 first = glm::max(
				    glm::i64vec2{glm::floor(texelsTo(glm::min(line[0], line[1]) - reach))} -
				        std::int64_t{1},
				    std::int64_t{0});
				const glm::i64vec2 last = glm::min(
				    glm::i64vec2{glm::ceil(texelsTo(glm::max(line[0], line[1]) + reach))}, side - 1);
				for (std::int64_t row = first.y; row <= last.y; ++row)
					for (std::int64_t column = first.x; column <= last.x; ++column)
					{
						double &nearest = shore[static_cast<std::size_t>((row * side) + column)];
						nearest = std::min(nearest, DistanceTo(line, placeAt(row, column)));
					}
			}

		for (std::int64_t row = 0; row < side; ++row)
			for (std::int64_t column = 0; column < side; ++column)
			{
				const auto texel = static_cast<std::size_t>((row * side) + column);
				const glm::dvec2 place = placeAt(row, column);
				const std::optional<double> ground = field.Height(place);
				if (!ground)
					continue;
				WaterAt &at = found[texel];
				const double depth = water.height - *ground;
				const double away = shore[texel];
				if (depth > 0.0 && Holds(water, place))
				{
					if (!at.IsUnder() || water.height > at.pWater->height)
						at = {&water, depth, away, at.alive};
				}
				else if (isBarren)
				{
					// Ground as far above it or below as it reaches is out of it.
					if (const double within = dead * DeadReach(place);
					    away < within && std::abs(depth) <= dead)
						at.alive = std::min(
						    at.alive, std::max((away / within) - kQuiteDead, 0.0) / (1.0 - kQuiteDead));
				}
				else if (!at.IsUnder() && depth <= 0.0 && away < at.shore)
					at = {&water, depth, away, at.alive};
			}
	}
	return found;
}
} // namespace Jettison::Cook
