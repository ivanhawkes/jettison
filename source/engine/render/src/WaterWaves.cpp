#include <jettison/render/WaterWaves.h>

#include <algorithm>
#include <cmath>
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
} // namespace Jettison::Render
