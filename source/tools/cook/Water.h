#pragma once

#include <limits>
#include <span>
#include <vector>

#include <jettison/geometry/Terrain.h>

#include "Terrain.h"

namespace Jettison::Cook
{
// The water that counts at a texel: the one over it, the highest of two, or else that whose shore is
// the nearest, but for barren ones, which are no shore to live by.
struct WaterAt
{
	const Geometry::TerrainWater *pWater{nullptr};

	// How far its surface is over the ground, below nought where it is under it, and how far its shore
	// is on the level, no further than any plant asks for.
	double depth{0.0};
	double shore{std::numeric_limits<double>::infinity()};

	// What barren ones near by leave of what would grow there.
	double alive{1.0};

	bool IsUnder() const
	{
		return pWater != nullptr && depth > 0.0;
	}
};


// The water at each of a tile's texels of paint, row after row, or none at all for a tile with none
// near, with the shores of what is not barren found as far off as is asked, in metres.
std::vector<WaterAt> WatersOf(
    std::span<const Geometry::TerrainWater> waters, const TerrainSource &source,
    const TerrainField &field, const GridPlace &tile, double asked);
} // namespace Jettison::Cook
