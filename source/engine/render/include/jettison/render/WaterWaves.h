#pragma once

#include <cstdint>
#include <vector>

#include <glm/glm.hpp>

#include <jettison/render/FrameData.h>

namespace Jettison::Render
{
// water.glsl's: how many tiles the waves are summed into, and the texels to a side of each.
inline constexpr std::uint32_t kWaterTiles = 3;
inline constexpr std::uint32_t kWaterTileTexels = 256;

// What all water's ripples are multiplied by for the run, over what its material says: how steep they
// are and how far apart.
struct Ripples
{
	float strength{1.0f};
	float spacing{1.0f};
};

// The same of the swell of water that has one: how high it is and how far apart its waves are.
struct SwellScale
{
	float height{1.0f};
	float spacing{1.0f};
};

// The most and the least of any of them, but that ripples and a swell may be flat.
inline constexpr float kMostRipples = 8.0f;
inline constexpr float kLeastRippleSpacing = 0.1f;

// One of the waves a tile of water is summed from (docs/rendering.md, "Water").
struct WaterWave
{
	// How many times it goes across the tile each way: whole numbers, so that the tile joins up.
	glm::vec2 across{0.0f};

	// How far round it starts, in turns, its length by the longest wave's, and how steep it is at most,
	// all the waves together being of a mean square slope of one.
	float start{0.0f};
	float length{0.0f};
	float steep{0.0f};
};

// The waves of every tile, one tile's after another's: the same every time.
std::vector<WaterWave> WaterWaves();

// A wave as water_waves.comp reads it, for water whose longest wave is so many metres, so many seconds
// into the scene: xy: how many times it goes across the tile, z: how far round it is, in turns, w: its
// slope by those.
glm::vec4 GpuWaterWave(const WaterWave &wave, float longest, double seconds);

// The most a swell of so many metres' height rises over the water, in metres (water.glsl).
float SwellRises(float height);

// What water.program.yaml's parameters of these names say of a water: what it is seen from inside by.
struct WaterLook
{
	glm::vec4 volume{0.0f};
	glm::vec4 deep{0.0f};
	glm::vec4 swell{0.0f};
};

// The water a camera at the origin is in, of one whose mesh has these bounds and stands there; stops.a
// is 0 where it is over the water or beside it. The swell is where it has got to by the wind's moment.
// A mesh as thin as a sheet has water under it all the way down, and one thicker than a quarter of a
// metre has it to its own bottom.
GpuUnderwater PackUnderwater(
    const WaterLook &look, const glm::mat4 &toRender, const glm::vec3 &least, const glm::vec3 &most,
    float moment);

// The sheet water with a swell is drawn by (water.glsl's SwellPlace): corners of square rings of cells
// about the eye, x and z in cells and y the ring, and its triangles, the furthest first, so that a
// crest is drawn over what it hides with no depth of its own.
struct SwellSheet
{
	std::vector<glm::vec3> corners;
	std::vector<std::uint32_t> indices;
};
SwellSheet SwellRings();
} // namespace Jettison::Render
