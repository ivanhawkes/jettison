#pragma once

#include <cstdint>
#include <vector>

#include <glm/glm.hpp>

namespace Jettison::Render
{
// water.glsl's: how many tiles the waves are summed into, and the texels to a side of each.
inline constexpr std::uint32_t kWaterTiles = 3;
inline constexpr std::uint32_t kWaterTileTexels = 256;

// One of the waves a tile of water is summed from (docs/rendering.md, "Water").
struct WaterWave
{
	// How many times it goes across the tile each way: whole numbers, so that the tile joins up.
	glm::vec2 across{0.0f};

	// How far round it starts, in turns, and its length by the longest wave's.
	float start{0.0f};
	float length{0.0f};
};

// The waves of every tile, one tile's after another's: the same every time.
std::vector<WaterWave> WaterWaves();

// A wave as water_waves.comp reads it, for water whose longest wave is so many metres, so many seconds
// into the scene: xy: how many times it goes across the tile, z: how far round it is, in turns, w: its
// slope by those, all the waves together being of a mean square slope of one.
glm::vec4 GpuWaterWave(const WaterWave &wave, float longest, double seconds);
} // namespace Jettison::Render
