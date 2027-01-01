#include <jettison/render/WaterWaves.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <numbers>

#include <jettison/math/Random.h>

namespace Jettison::Render
{
// The shaders' own source, as C++, in a namespace of its own: Plants.cpp has wind.glsl too.
namespace Glsl::Waves
{
using namespace glm;
#include "wind.glsl"

#include "water.glsl"
} // namespace Glsl::Waves
static_assert(
    kWaterTiles == Glsl::Waves::kWaterTiles && kWaterTileTexels == Glsl::Waves::kWaterTileTexels);
namespace
{
// The least and the most times a wave goes across its tile: fewer, and there are too few whole numbers
// to choose from; more, and it has too few texels to be round.
constexpr double kLeastAcross = 16.0;
constexpr double kMostAcross = 64.0;

// How far to either side of the way they go the waves are spread, in radians: the longest, and the
// shortest, which go nearly every way.
constexpr double kSpread = 0.7;
constexpr double kShortSpread = 2.3;

// By what power of their length the shorter waves are the steeper: all as steep, the longest stood out
// as even crests that crossed in lozenges.
constexpr double kShortSteeper = 0.15;

constexpr double kGravity = 9.81;

// The least share of light, and the least metres it is left after, that water is worked out by: one
// that lets none through is as good as black, and not endlessly so.
constexpr float kLeastLeft = 1.0e-4f;
constexpr float kLeastLeftAfter = 1.0e-3f;

constexpr glm::length_t kLastTile = kWaterTiles - 1;

// Which of the draws the waves are.
constexpr std::uint64_t kSeed = 1;
} // namespace


std::vector<WaterWave> WaterWaves()
{
	Math::Random random{kSeed};
	const double shortest = double{Glsl::Waves::kWaterTileSizes[kLastTile]} / kMostAcross;
	std::vector<WaterWave> waves;
	for (glm::length_t tile = 0; tile <= kLastTile; ++tile)
	{
		const std::size_t first = waves.size();
		while (waves.size() < first + Glsl::Waves::kWaterTileWaves)
		{
			// As many of each length by the octave, and none twice.
			const double share = (static_cast<double>(waves.size() - first) + random.NextDouble()) /
			                     Glsl::Waves::kWaterTileWaves;
			const double times = kLeastAcross * std::pow(kMostAcross / kLeastAcross, share);
			const double fine = std::max(
			    std::log(double{Glsl::Waves::kWaterTileSizes[tile]} / times) / std::log(shortest), 0.0);
			const double way =
			    (std::lerp(kSpread, kShortSpread, fine) * (2.0 * random.NextDouble() - 1.0)) -
			    double{Glsl::Waves::kWaterTileTurns[tile]};
			const glm::vec2 across{
			    std::round(times * std::cos(way)), std::round(times * std::sin(way))};
			if (std::ranges::any_of(
			        waves.begin() + static_cast<std::ptrdiff_t>(first), waves.end(),
			        [&](const WaterWave &wave) { return wave.across == across; }))
				continue;
			waves.push_back(
			    {.across = across,
			     .start = random.NextFloat(),
			     .length = Glsl::Waves::kWaterTileSizes[tile] / glm::length(across)});
		}
	}
	double squares = 0.0;
	for (WaterWave &wave : waves)
	{
		wave.steep = static_cast<float>(std::pow(double{wave.length}, -kShortSteeper));
		squares += 0.5 * double{wave.steep} * double{wave.steep};
	}
	for (WaterWave &wave : waves)
		wave.steep /= static_cast<float>(std::sqrt(squares));
	return waves;
}


glm::vec4 GpuWaterWave(const WaterWave &wave, float longest, double seconds)
{
	// At the speed deep water gives its length, but whole times in the slow turn, or it would jump as
	// that comes round.
	constexpr double kTurn = 2.0 * std::numbers::pi;
	const double metres = double{wave.length} * double{longest};
	const double times = std::max(
	    std::round(std::sqrt(kGravity / (kTurn * metres)) * double{Glsl::Waves::kTreeTurn}), 1.0);
	const double round = double{wave.start} - (times * seconds / double{Glsl::Waves::kTreeTurn});
	return {
	    wave.across, static_cast<float>(round - std::floor(round)),
	    wave.steep / glm::length(wave.across)};
}


float SwellRises(float height)
{
	return Glsl::Waves::kSwellMost * height;
}


GpuUnderwater PackUnderwater(
    const WaterLook &look, const glm::mat4 &toRender, const glm::vec3 &least, const glm::vec3 &most,
    float moment)
{
	const glm::mat3 axes{toRender};
	if (glm::determinant(axes) == 0.0f)
		return {};
	const glm::vec3 at = glm::inverse(axes) * -glm::vec3{toRender[3]};
	const float tall = glm::length(axes[1]);
	if (at.x < least.x || at.x > most.x || at.z < least.z || at.z > most.z || at.y < least.y)
		return {};

	// The swell as the vertices have it over the camera (mesh.vert's SwellPositions).
	const float deep = (most.y - at.y) * tall;
	float rises = 0.0f;
	if (look.swell.x > 0.0f)
	{
		const glm::vec2 room =
		    glm::vec2{glm::length(axes[0]), glm::length(axes[2])} *
		    glm::min(
		        glm::vec2{at.x - least.x, at.z - least.z}, glm::vec2{most.x - at.x, most.z - at.z});
		const glm::vec3 onWater = axes * glm::vec3{at.x, most.y, at.z};
		rises = glm::smoothstep(0.0f, Glsl::Waves::kSwellEdge, glm::min(room.x, room.y)) *
		        Glsl::Waves::SwellAt({onWater.x, onWater.z}, 0.0f, look.swell, moment).x;
	}
	if (deep + rises <= 0.0f)
		return {};

	// How deep it is taken from the water at rest, or the whole picture would go lighter and darker
	// with each wave that comes over.
	const glm::vec3 left = glm::clamp(glm::vec3{look.volume}, kLeastLeft, 1.0f);
	const float surface = std::max(deep, 0.0f);

	// shortcut: its surface is taken to fill its mesh's bounds, so past the corner of a round one what
	// is seen would have no haze; upgrade with the mesh's own outline where such water is seen from
	// inside.
	const glm::mat3 rows = glm::transpose(glm::inverse(axes));
	const glm::vec3 half = 0.5f * (most - least);
	const glm::vec3 off = (at - 0.5f * (most + least)) / half;
	return {
	    .stops = glm::vec4{-glm::log(left) / std::max(look.volume.a, kLeastLeftAfter), 1.0f},
	    .depth = glm::vec4{axes[1] / tall, surface},
	    .deep = glm::vec4{glm::vec3{look.deep}, surface + SwellRises(look.swell.x)},
	    .across = glm::vec4{rows[0] / half.x, off.x},
	    .along = glm::vec4{rows[2] / half.z, off.z}};
}


SwellSheet SwellRings()
{
	constexpr int kHalf = Glsl::Waves::kSwellSide / 2;
	constexpr int kAcross = (2 * kHalf) + 1;
	SwellSheet sheet;
	const auto corner = [](std::uint32_t ring, int x, int z)
	{
		return (ring * kAcross * kAcross) +
		       static_cast<std::uint32_t>(((z + kHalf) * kAcross) + x + kHalf);
	};
	for (std::uint32_t ring = 0; ring < Glsl::Waves::kSwellRings; ++ring)
		for (int z = -kHalf; z <= kHalf; ++z)
			for (int x = -kHalf; x <= kHalf; ++x)
				sheet.corners.emplace_back(x, ring, z);

	// Square after square of cells inwards: a line from the eye crosses them in their order. Each is
	// halved from its lowest corner to its highest, which none of its halves is turned over by where a
	// hole moves up to it.
	for (std::uint32_t ring = Glsl::Waves::kSwellRings; ring-- > 0;)
		for (int square = kHalf - 1; square >= (ring > 0 ? kHalf / 2 : 0); --square)
			for (int z = -square - 1; z <= square; ++z)
				for (int x = -square - 1; x <= square; ++x)
				{
					if (z != -square - 1 && z != square && x != -square - 1 && x != square)
						continue;
					const std::array<std::uint32_t, 4> cell{
					    corner(ring, x, z), corner(ring, x, z + 1), corner(ring, x + 1, z),
					    corner(ring, x + 1, z + 1)};
					for (const std::size_t at : {0u, 1u, 3u, 0u, 3u, 2u})
						sheet.indices.push_back(cell.at(at));
				}
	return sheet;
}
} // namespace Jettison::Render
