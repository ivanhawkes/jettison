#include <jettison/geometry/Terrain.h>

#include <glm/ext/vector_int2_sized.hpp>
#include <glm/geometric.hpp>
#include <glm/vec2.hpp>
#include <meshoptimizer.h>

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <format>
#include <iterator>
#include <limits>
#include <numeric>
#include <optional>
#include <stdexcept>
#include <utility>

#include <jettison/geometry/GltfBuilder.h>
#include <jettison/reflect/Reflect.h>

namespace Jettison::Geometry
{
namespace
{
// How often a tile is simplified, at most, before it is left whole: the sample's take 10 to 20.
constexpr int kTries = 64;

// The most a drawn normal may lean from the ground's own at a sample, as the cosine of 5 degrees: the
// heights alone let a flat side keep one triangle from a fold to far off, down which the fold's light
// was smeared.
constexpr float kLeastAlike = 0.99619f;

// The same as a length between the two, the sine of it, for the simplifier's weights.
constexpr float kMostApart = 0.08716f;

// A far model's segments along each of its edges, 16 m each of a cluster of 1,024, and its triangles
// without its skirt: with that, two pages of meshlets at most (docs/terrain.md, "Clusters").
constexpr std::uint32_t kFarSegments = 64;
constexpr std::size_t kFarTriangles = 7'000;

// The error, in metres, at which a normal of a far model as far off as kMostApart weighs as much as its
// height: a pixel of it at the kilometre from which it is seen.
constexpr float kFarError = 1.0f;

// How deep a far model's skirt is, in its errors: one for each side of a join, and as much again for
// the coarser cuts of both.
constexpr float kSkirtErrors = 4.0f;

// A height in a relief's text: the greatest there is, and its digits.
constexpr float kMostHeight = 65'535.0f;
constexpr std::size_t kReliefDigits = 4;


glm::dvec3 CornerOf(
    const TerrainIndex &index, std::int32_t row, std::int32_t column, std::uint32_t squares)
{
	const double side = double{index.spacing} * squares;
	return {column * side, 0.0, row * side};
}


// The samples of a patch by their row and column, its ring's from below nought to past its last.
class Samples
{
  public:
	explicit Samples(const TerrainPatch &patch) : m_patch{patch}
	{
	}


	float At(std::int64_t row, std::int64_t column) const
	{
		const auto side = static_cast<std::int64_t>(m_patch.Side());
		const std::int64_t ring = m_patch.ring;
		return m_patch.heights[static_cast<std::size_t>((row + ring) * side + column + ring)];
	}


	// The slope at a sample, by those so far either side, or by one where the world ends.
	glm::vec3 Normal(std::int64_t row, std::int64_t column, std::int64_t reach = 1) const
	{
		const float here = At(row, column);
		const auto rise = [&](float before, float after)
		{
			const bool first = std::isnan(before);
			const bool last = std::isnan(after);
			const float across =
			    (first || last ? 1.0f : 2.0f) * m_patch.spacing * static_cast<float>(reach);
			return ((last ? here : after) - (first ? here : before)) / across;
		};
		return glm::normalize(
		    glm::vec3{
		        -rise(At(row, column - reach), At(row, column + reach)), 1.0f,
		        -rise(At(row - reach, column), At(row + reach, column))});
	}

  private:
	const TerrainPatch &m_patch;
};


// Leaves out the triangles, their corners the patch's own samples by number, that have one with no
// ground. Throws std::runtime_error naming the tile where none is left.
void LeaveOutHoles(
    const TerrainPatch &patch, std::vector<std::uint32_t> &triangles, std::string_view name)
{
	if (patch.holes.empty())
		return;
	const std::size_t side = std::size_t{patch.squares} + 1;
	const auto isHole = [&](std::uint32_t vertex)
	{
		return bool{
		    patch.holes[((vertex / side + patch.ring) * patch.Side()) + (vertex % side) + patch.ring]};
	};
	std::size_t kept = 0;
	for (std::size_t index = 0; index < triangles.size(); index += 3)
		if (!isHole(triangles[index]) && !isHole(triangles[index + 1]) && !isHole(triangles[index + 2]))
		{
			std::copy_n(
			    triangles.begin() + static_cast<std::ptrdiff_t>(index), 3,
			    triangles.begin() + static_cast<std::ptrdiff_t>(kept));
			kept += 3;
		}
	triangles.resize(kept);
	if (triangles.empty())
		throw std::runtime_error(std::format("Terrain {}: it is all a hole", name));
}


// The height of a patch's ground anywhere on it, its squares cut as they are collided with.
float GroundAt(std::span<const glm::vec3> samples, std::int64_t side, double x, double z)
{
	const auto column = std::min(static_cast<std::int64_t>(x), side - 2);
	const auto row = std::min(static_cast<std::int64_t>(z), side - 2);
	const auto height = [&](std::int64_t down, std::int64_t along)
	{ return double{samples[static_cast<std::size_t>(((row + down) * side) + column + along)].y}; };
	const double right = x - static_cast<double>(column);
	const double below = z - static_cast<double>(row);
	const double corner = height(0, 0);
	const double across = height(1, 1);
	return static_cast<float>(
	    right > below ? corner + (right * (height(0, 1) - corner)) + (below * (across - height(0, 1)))
	                  : corner + (below * (height(1, 0) - corner)) + (right * (across - height(1, 0))));
}


// Whether the triangles, their corners the patch's samples by number, keep to its ground within its
// error everywhere, straight up or down: two such surfaces are furthest apart over a sample, or where
// an edge of one crosses an edge of the other. And whether their normals keep to the samples' over each
// (kLeastAlike). Locks the sample nearest where each triangle that does not is furthest off, every one
// its normal strays at, and all that one turned under itself covers.
bool KeepsTo(
    const TerrainPatch &patch, std::span<const glm::vec3> samples, std::span<const glm::vec3> normals,
    std::span<const std::uint32_t> triangles, std::vector<std::uint8_t> &locks)
{
	const std::int64_t side = std::int64_t{patch.squares} + 1;
	struct Corner
	{
		std::int64_t x;
		std::int64_t z;
		double height;
	};
	const auto cornerOf = [&](std::uint32_t vertex)
	{ return Corner{vertex % side, vertex / side, double{samples[vertex].y}}; };

	// The square of samples that far about one, each way.
	const auto lockRound = [&](std::int64_t x, std::int64_t z, std::int64_t reach)
	{
		for (std::int64_t row = std::max(z - reach, std::int64_t{0});
		     row <= std::min(z + reach, side - 1); ++row)
			for (std::int64_t column = std::max(x - reach, std::int64_t{0});
			     column <= std::min(x + reach, side - 1); ++column)
				locks[static_cast<std::size_t>((row * side) + column)] = meshopt_SimplifyVertex_Lock;
	};

	// Where one is locked already, those round it are, which leaves its own triangles to it.
	const auto lock = [&](std::int64_t x, std::int64_t z)
	{ lockRound(x, z, locks[static_cast<std::size_t>((z * side) + x)] == 0 ? 0 : 1); };
	bool keeps = true;
	for (std::size_t index = 0; index < triangles.size(); index += 3)
	{
		const std::array<Corner, 3> corners{
		    cornerOf(triangles[index]), cornerOf(triangles[index + 1]), cornerOf(triangles[index + 2])};
		const auto &[a, b, c] = corners;
		const std::int64_t area = ((b.z - a.z) * (c.x - a.x)) - ((b.x - a.x) * (c.z - a.z));
		const auto [left, right] = std::minmax({a.x, b.x, c.x});
		const auto [top, bottom] = std::minmax({a.z, b.z, c.z});
		if (area < 0)
		{
			lockRound(left, top, std::max(right - left, bottom - top));
			keeps = false;
			continue;
		}
		float furthest = patch.error;
		std::optional<glm::dvec2> strayed;
		const auto measure = [&](double x, double z, double height)
		{
			const float stray = std::abs(static_cast<float>(height) - GroundAt(samples, side, x, z));
			if (stray > furthest)
			{
				furthest = stray;
				strayed = {x, z};
			}
		};

		// An upright one covers no sample, and what lies either side of it has its edges.
		if (area > 0)
			for (std::int64_t z = top; z <= bottom; ++z)
				for (std::int64_t x = left; x <= right; ++x)
				{
					const std::int64_t toB = ((z - a.z) * (c.x - a.x)) - ((x - a.x) * (c.z - a.z));
					const std::int64_t toC = ((b.z - a.z) * (x - a.x)) - ((b.x - a.x) * (z - a.z));
					if (toB < 0 || toC < 0 || toB + toC > area)
						continue;
					measure(
					    static_cast<double>(x), static_cast<double>(z),
					    a.height + (((b.height - a.height) * static_cast<double>(toB)) +
					                ((c.height - a.height) * static_cast<double>(toC))) /
					                   static_cast<double>(area));
					const glm::vec3 drawn = glm::normalize(
					    normals[triangles[index]] * static_cast<float>(area - toB - toC) +
					    normals[triangles[index + 1]] * static_cast<float>(toB) +
					    normals[triangles[index + 2]] * static_cast<float>(toC));
					const auto sample = static_cast<std::size_t>((z * side) + x);
					if (glm::dot(drawn, normals[sample]) < kLeastAlike)
					{
						lock(x, z);
						keeps = false;
					}
				}
		for (std::size_t corner = 0; corner < corners.size(); ++corner)
		{
			const Corner &from = corners[corner];
			const Corner &to = corners[(corner + 1) % corners.size()];
			const std::int64_t along = to.x - from.x;
			const std::int64_t down = to.z - from.z;

			// The lines of samples it crosses, of either way and of the squares' cuts.
			for (const std::int64_t crossed : {std::abs(along), std::abs(down), std::abs(along - down)})
				for (std::int64_t line = 1; line < crossed; ++line)
				{
					const double way = static_cast<double>(line) / static_cast<double>(crossed);
					measure(
					    static_cast<double>(from.x) + (way * static_cast<double>(along)),
					    static_cast<double>(from.z) + (way * static_cast<double>(down)),
					    from.height + (way * (to.height - from.height)));
				}
		}
		if (!strayed)
			continue;
		keeps = false;

		lock(std::llround(strayed->x), std::llround(strayed->y));
	}
	return keeps;
}


// The simplifier's own error is a mean over what an edge took away, reckoned in floats over the whole
// tile, which at 256 m are off by centimetres: so what it makes is measured, and made again with the
// samples it strayed from kept, until it strays from none.
std::vector<std::uint32_t> Simplify(
    const TerrainPatch &patch, std::span<const glm::vec3> samples, std::span<const glm::vec3> normals,
    const std::vector<std::uint32_t> &whole)
{
	std::vector<std::uint8_t> locks(samples.size());

	// A normal as far off as it may be weighs as much as a height that is: the simplifier takes the
	// error as a share of the tile's side.
	const float weight = patch.error / (static_cast<float>(patch.squares) * patch.spacing * kMostApart);
	const std::array<float, 3> weights{weight, weight, weight};
	for (int attempt = 0; attempt < kTries; ++attempt)
	{
		std::vector<std::uint32_t> kept(whole.size());
		kept.resize(meshopt_simplifyWithAttributes(
		    kept.data(), whole.data(), whole.size(), &samples.front().x, samples.size(),
		    sizeof(glm::vec3), &normals.front().x, sizeof(glm::vec3), weights.data(), weights.size(),
		    locks.data(), 0, patch.error, meshopt_SimplifyLockBorder | meshopt_SimplifyErrorAbsolute,
		    nullptr));
		if (KeepsTo(patch, samples, normals, kept, locks))
			return kept;
	}
	return whole;
}


// The positions of a patch's own samples, its corner at the origin.
std::vector<glm::vec3> PositionsOf(const TerrainPatch &patch, std::string_view name)
{
	const std::uint32_t side = patch.squares + 1;
	if (patch.squares == 0 || patch.heights.size() != patch.Side() * patch.Side())
		throw std::runtime_error(
		    std::format(
		        "Terrain {}: {} heights are not those of {} squares a side", name, patch.heights.size(),
		        patch.squares));
	const Samples samples{patch};
	std::vector<glm::vec3> positions;
	positions.reserve(std::size_t{side} * side);
	for (std::uint32_t row = 0; row < side; ++row)
		for (std::uint32_t column = 0; column < side; ++column)
		{
			const float height = samples.At(row, column);
			if (!std::isfinite(height))
				throw std::runtime_error(std::format("Terrain {}: a height is not finite", name));
			positions.emplace_back(
			    static_cast<float>(column) * patch.spacing, height,
			    static_cast<float>(row) * patch.spacing);
		}
	return positions;
}


// The samples a far model's edge keeps, along one of its sides: the first and the last among them.
std::vector<std::uint32_t> FarEdge(std::uint32_t squares)
{
	const std::uint32_t segments = std::min(squares, kFarSegments);
	std::vector<std::uint32_t> kept;
	for (std::uint32_t segment = 0; segment <= segments; ++segment)
		kept.push_back(segment * squares / segments);
	return kept;
}


// How far under the ground a straight line between two of its samples goes, at the furthest: nothing
// where the world ends before the second.
float Under(const Samples &samples, glm::i64vec2 from, glm::i64vec2 to)
{
	const float first = samples.At(from.y, from.x);
	const float last = samples.At(to.y, to.x);
	if (std::isnan(first) || std::isnan(last))
		return 0.0f;
	const std::int64_t steps = std::max(std::abs(to.x - from.x), std::abs(to.y - from.y));
	float under = 0.0f;
	for (std::int64_t step = 1; step < steps; ++step)
	{
		const glm::i64vec2 at = from + ((to - from) * step) / steps;
		const float way = static_cast<float>(step) / static_cast<float>(steps);
		under = std::max(under, samples.At(at.y, at.x) - std::lerp(first, last, way));
	}
	return under;
}


// How far a sample that both edges either side of a join keep is raised, so that neither segment of the
// edge from it is under the ground: by its whole neighbourhood, a corner's other clusters' segments
// included, so that all of them raise it alike.
float Raise(
    const Samples &samples, std::span<const std::uint32_t> kept, std::size_t row, std::size_t column)
{
	const auto last = static_cast<std::int64_t>(kept.size()) - 1;
	const std::int64_t squares = kept.back();

	// The next cluster keeps the same of its own.
	const auto placeOf = [&](std::int64_t index)
	{
		const std::int64_t cluster = index < 0 ? -1 : (index > last ? 1 : 0);
		return std::int64_t{kept[static_cast<std::size_t>(index - (cluster * last))]} +
		       (cluster * squares);
	};
	const auto z = static_cast<std::int64_t>(row);
	const auto x = static_cast<std::int64_t>(column);
	const glm::i64vec2 at{placeOf(x), placeOf(z)};
	float raise = 0.0f;
	if (z == 0 || z == last)
		for (const std::int64_t next : {x - 1, x + 1})
			raise = std::max(raise, Under(samples, at, {placeOf(next), at.y}));
	if (x == 0 || x == last)
		for (const std::int64_t next : {z - 1, z + 1})
			raise = std::max(raise, Under(samples, at, {at.x, placeOf(next)}));
	return raise;
}
} // namespace


void RegisterTerrainTypes()
{
	static const bool registered = []
	{
		using namespace Reflect;
		RegisterType<TerrainTile>("Terrain.Tile")
		    .Field<&TerrainTile::row>("row", Attribute::Saved)
		    .Field<&TerrainTile::column>("column", Attribute::Saved)
		    .Field<&TerrainTile::model>("model", Attribute::Saved)
		    .Field<&TerrainTile::biomes>("biomes", Attribute::Saved);
		RegisterType<TerrainCluster>("Terrain.Cluster")
		    .Field<&TerrainCluster::row>("row", Attribute::Saved)
		    .Field<&TerrainCluster::column>("column", Attribute::Saved)
		    .Field<&TerrainCluster::lowest>("lowest", Attribute::Saved)
		    .Field<&TerrainCluster::highest>("highest", Attribute::Saved)
		    .Field<&TerrainCluster::far>("far", Attribute::Saved)
		    .Field<&TerrainCluster::groups>("groups", Attribute::Saved)
		    .Field<&TerrainCluster::collision>("collision", Attribute::Saved)
		    .Field<&TerrainCluster::relief>("relief", Attribute::Saved)
		    .Field<&TerrainCluster::biomes>("biomes", Attribute::Saved)
		    .Field<&TerrainCluster::least>("least", Attribute::Saved)
		    .Field<&TerrainCluster::greatest>("greatest", Attribute::Saved)
		    .Field<&TerrainCluster::tiles>("tiles", Attribute::Saved);
		RegisterEnum<TerrainWaterKind>("Terrain.WaterKind")
		    .Value<TerrainWaterKind::Fresh>("fresh")
		    .Value<TerrainWaterKind::Brackish>("brackish")
		    .Value<TerrainWaterKind::Salt>("salt")
		    .Value<TerrainWaterKind::Barren>("barren");
		RegisterType<TerrainPlant>("Terrain.Plant")
		    .Field<&TerrainPlant::name>("name", Attribute::Saved)
		    .Field<&TerrainPlant::models>("models", Attribute::Saved)
		    .Field<&TerrainPlant::levels>("levels", Attribute::Saved)
		    .Field<&TerrainPlant::material>("material", Attribute::Saved)
		    .Field<&TerrainPlant::grows>("grows", Attribute::Saved)
		    .Field<&TerrainPlant::grouped>("grouped", Attribute::Saved)
		    .Field<&TerrainPlant::slope>("slope", Attribute::Saved)
		    .Field<&TerrainPlant::height>("height", Attribute::Saved)
		    .Field<&TerrainPlant::depth>("depth", Attribute::Saved)
		    .Field<&TerrainPlant::shore>("shore", Attribute::Saved)
		    .Field<&TerrainPlant::water>("water", Attribute::Saved)
		    .Field<&TerrainPlant::density>("density", Attribute::Saved)
		    .Field<&TerrainPlant::scale>("scale", Attribute::Saved)
		    .Field<&TerrainPlant::young>("young", Attribute::Saved)
		    .Field<&TerrainPlant::lean>("lean", Attribute::Saved)
		    .Field<&TerrainPlant::clumps>("clumps", Attribute::Saved)
		    .Field<&TerrainPlant::vary>("vary", Attribute::Saved)
		    .Field<&TerrainPlant::dry>("dry", Attribute::Saved)
		    .Field<&TerrainPlant::distance>("distance", Attribute::Saved)
		    .Field<&TerrainPlant::sway>("sway", Attribute::Saved)
		    .Field<&TerrainPlant::tint>("tint", Attribute::Saved)
		    .Field<&TerrainPlant::through>("through", Attribute::Saved)
		    .Field<&TerrainPlant::shade>("shade", Attribute::Saved)
		    .Field<&TerrainPlant::living>("living", Attribute::Saved);
		RegisterType<TerrainBiome>("Terrain.Biome")
		    .Field<&TerrainBiome::name>("name", Attribute::Saved)
		    .Field<&TerrainBiome::plants>("plants", Attribute::Saved);
		RegisterType<TerrainWater>("Terrain.Water")
		    .Field<&TerrainWater::middle>("middle", Attribute::Saved)
		    .Field<&TerrainWater::size>("size", Attribute::Saved)
		    .Field<&TerrainWater::height>("height", Attribute::Saved)
		    .Field<&TerrainWater::kind>("kind", Attribute::Saved)
		    .Field<&TerrainWater::dead>("dead", Attribute::Saved)
		    .Field<&TerrainWater::ground>("ground", Attribute::Saved);
		RegisterType<TerrainIndex>("Terrain.Index")
		    .Field<&TerrainIndex::start>("start", Attribute::Saved)
		    .Field<&TerrainIndex::spacing>("spacing", Attribute::Saved)
		    .Field<&TerrainIndex::squares>("squares", Attribute::Saved)
		    .Field<&TerrainIndex::tiles>("tiles", Attribute::Saved)
		    .Field<&TerrainIndex::clusters>("clusters", Attribute::Saved)
		    .Field<&TerrainIndex::plants>("plants", Attribute::Saved)
		    .Field<&TerrainIndex::water>("water", Attribute::Saved)
		    .Field<&TerrainIndex::biomes>("biomes", Attribute::Saved);
		return true;
	}();
	(void)registered;
}


glm::dvec3 PlaceOf(const TerrainIndex &index, const TerrainTile &tile)
{
	return CornerOf(index, tile.row, tile.column, index.squares);
}


glm::dvec3 PlaceOf(const TerrainIndex &index, const TerrainCluster &cluster)
{
	return CornerOf(index, cluster.row, cluster.column, index.squares * index.tiles);
}


std::uint32_t BiomeSideOf(const TerrainIndex &index)
{
	return ((index.squares * index.tiles) + kBiomeSquares - 1) / kBiomeSquares;
}


const TerrainBiome *BiomeAt(const TerrainIndex &index, const glm::dvec2 &place)
{
	if (!index.biomes)
		return nullptr;
	const double side = double{index.spacing} * index.squares * index.tiles;
	const glm::dvec2 cluster = glm::floor(place / side);
	const auto found = std::ranges::find_if(
	    index.clusters, [&](const TerrainCluster &one)
	    { return double{cluster.y} == one.row && double{cluster.x} == one.column; });
	const std::uint32_t across = BiomeSideOf(index);
	if (found == index.clusters.end() || !found->biomes ||
	    found->biomes->size() != std::size_t{across} * across)
		return nullptr;
	const glm::dvec2 within = (place - (cluster * side)) / (double{index.spacing} * kBiomeSquares);
	const auto at = [&](double along)
	{ return std::min(static_cast<std::size_t>(along), std::size_t{across} - 1); };
	const std::string_view digit =
	    std::string_view{*found->biomes}.substr((at(within.y) * across) + at(within.x), 1);
	std::size_t biome = 0;
	if (std::from_chars(digit.begin(), digit.end(), biome, 16).ec != std::errc{} ||
	    biome >= index.biomes->size())
		return nullptr;
	return &(*index.biomes)[biome];
}


std::uint32_t BiomeBlocksAlong(std::uint32_t squares)
{
	return (squares + kBiomeBlock - 1) / kBiomeBlock;
}


std::vector<std::uint16_t> BiomeBlocksOf(const TerrainTile &tile, std::uint32_t squares)
{
	constexpr std::size_t kDigits = 4;
	const std::size_t across = BiomeBlocksAlong(squares);
	if (!tile.biomes || tile.biomes->size() != across * across * kDigits)
		return {};
	std::vector<std::uint16_t> blocks(across * across);
	for (std::size_t block = 0; block < blocks.size(); ++block)
	{
		const char *pFirst = tile.biomes->data() + (block * kDigits);
		if (const auto read = std::from_chars(pFirst, pFirst + kDigits, blocks[block], 16);
		    read.ec != std::errc{} || read.ptr != pFirst + kDigits)
			return {};
	}
	return blocks;
}


std::string ReliefText(std::span<const std::uint16_t> heights, std::uint32_t samples)
{
	const auto [lowest, highest] = std::ranges::minmax(heights);
	const double range = std::max(highest - lowest, 1);
	std::string text;
	text.reserve(std::size_t{kReliefSide} * kReliefSide * kReliefDigits);

	// The samples on a square's edges are its own and its neighbour's, so a slope's mean is its
	// middle's height.
	const auto edge = [&](std::uint32_t square)
	{ return std::size_t{square} * (samples - 1) / kReliefSide; };
	for (std::uint32_t row = 0; row < kReliefSide; ++row)
		for (std::uint32_t column = 0; column < kReliefSide; ++column)
		{
			double sum = 0.0;
			for (std::size_t z = edge(row); z <= edge(row + 1); ++z)
				for (std::size_t x = edge(column); x <= edge(column + 1); ++x)
					sum += heights[(z * samples) + x];
			const auto count = static_cast<double>(
			    (edge(row + 1) - edge(row) + 1) * (edge(column + 1) - edge(column) + 1));
			const double share = ((sum / count) - lowest) / range;
			std::format_to(
			    std::back_inserter(text), "{:04x}",
			    static_cast<std::uint32_t>(std::lround(share * kMostHeight)));
		}
	return text;
}


std::shared_ptr<const TerrainRelief> ReliefOf(const TerrainIndex &index)
{
	const auto bare = [](const TerrainCluster &cluster) { return cluster.relief.empty(); };
	if (index.clusters.empty() || std::ranges::any_of(index.clusters, bare))
		return nullptr;
	const auto rows = std::ranges::minmax(index.clusters, {}, &TerrainCluster::row);
	const auto columns = std::ranges::minmax(index.clusters, {}, &TerrainCluster::column);
	const std::int64_t down = std::int64_t{rows.max.row} - rows.min.row + 1;
	const std::int64_t across = std::int64_t{columns.max.column} - columns.min.column + 1;
	if (std::max(down, across) > kMostReliefSide)
		return nullptr;

	// So many of the clusters' own squares, each way, to one.
	std::uint32_t joined = 1;
	while (std::max(down, across) * (kReliefSide / joined) > kMostReliefSide)
		joined *= 2;
	const std::uint32_t side = kReliefSide / joined;
	auto relief = std::make_shared<TerrainRelief>();
	relief->cell = double{index.spacing} * index.squares * index.tiles / side;
	const glm::dvec3 corner =
	    CornerOf(index, rows.min.row, columns.min.column, index.squares * index.tiles);
	relief->start = {corner.x, corner.z};
	relief->rows = static_cast<std::uint32_t>(down) * side;
	relief->columns = static_cast<std::uint32_t>(across) * side;
	relief->lowest = std::ranges::min(index.clusters, {}, &TerrainCluster::lowest).lowest;
	relief->highest = std::ranges::max(index.clusters, {}, &TerrainCluster::highest).highest;
	relief->heights.assign(std::size_t{relief->rows} * relief->columns, relief->lowest);
	for (const TerrainCluster &cluster : index.clusters)
	{
		const auto refuse = [&]
		{
			throw std::runtime_error(
			    std::format(
			        "the terrain's cluster r{}-c{}: its relief is not one", cluster.row,
			        cluster.column));
		};
		if (cluster.relief.size() != std::size_t{kReliefSide} * kReliefSide * kReliefDigits)
			refuse();
		const auto heightAt = [&](std::uint32_t row, std::uint32_t column)
		{
			const char *const first =
			    cluster.relief.data() + ((std::size_t{row} * kReliefSide + column) * kReliefDigits);
			std::uint16_t height = 0;
			const auto [last, error] = std::from_chars(first, first + kReliefDigits, height, 16);
			if (error != std::errc{} || last != first + kReliefDigits)
				refuse();
			return cluster.lowest + (cluster.highest - cluster.lowest) * (height / kMostHeight);
		};
		const auto top = static_cast<std::size_t>(cluster.row - rows.min.row) * side;
		const auto left = static_cast<std::size_t>(cluster.column - columns.min.column) * side;
		for (std::uint32_t row = 0; row < side; ++row)
			for (std::uint32_t column = 0; column < side; ++column)
			{
				float sum = 0.0f;
				for (std::uint32_t z = 0; z < joined; ++z)
					for (std::uint32_t x = 0; x < joined; ++x)
						sum += heightAt((row * joined) + z, (column * joined) + x);
				relief->heights[((top + row) * relief->columns) + left + column] =
				    sum / static_cast<float>(joined * joined);
			}
	}
	return relief;
}


glm::vec3 NormalAt(const TerrainPatch &patch, std::int64_t row, std::int64_t column)
{
	return Samples{patch}.Normal(row, column);
}


std::vector<std::byte> TerrainTileModel(const TerrainPatch &patch, std::string_view name)
{
	const std::uint32_t side = patch.squares + 1;
	const Samples samples{patch};
	const std::vector<glm::vec3> positions = PositionsOf(patch, name);
	std::vector<glm::vec3> normals;
	normals.reserve(positions.size());
	for (std::uint32_t row = 0; row < side; ++row)
		for (std::uint32_t column = 0; column < side; ++column)
			normals.push_back(samples.Normal(row, column));
	std::vector<std::uint32_t> triangles;
	triangles.reserve(std::size_t{patch.squares} * patch.squares * 6);
	for (std::uint32_t row = 0; row < patch.squares; ++row)
		for (std::uint32_t column = 0; column < patch.squares; ++column)
		{
			const std::uint32_t corner = (row * side) + column;
			const std::uint32_t opposite = corner + side + 1;
			triangles.insert(
			    triangles.end(), {corner, corner + side, opposite, corner, opposite, corner + 1});
		}
	LeaveOutHoles(patch, triangles, name);
	triangles = Simplify(patch, positions, normals, triangles);

	const ModelPart ground{
	    std::string{kTerrainMaterial}, positions, std::move(normals), {}, std::move(triangles)};
	return WriteModel({&ground, 1}, name);
}


std::uint32_t TerrainFarRing(std::uint32_t squares)
{
	const std::uint32_t segments = std::min(squares, kFarSegments);
	return (squares + segments - 1) / segments;
}


std::vector<std::byte> TerrainFarModel(const TerrainPatch &patch, std::string_view name)
{
	const std::uint32_t side = patch.squares + 1;
	if (patch.squares < 2 || patch.ring != TerrainFarRing(patch.squares))
		throw std::runtime_error(std::format("Terrain {}: it is no patch for a far model", name));
	const Samples samples{patch};
	const std::vector<glm::vec3> ground = PositionsOf(patch, name);
	std::vector<glm::vec3> positions = ground;
	std::vector<glm::vec3> normals;
	normals.reserve(positions.size());
	const std::int64_t reach = std::max<std::int64_t>(patch.ring / 2, 1);
	for (std::uint32_t row = 0; row < side; ++row)
		for (std::uint32_t column = 0; column < side; ++column)
			normals.push_back(samples.Normal(row, column, reach));

	// The samples kept along the edge, once round it so that the ground is on the left, and a skirt
	// under each: as deep as it is raised, and as the edge's line between two may be over the ground.
	const std::vector<std::uint32_t> kept = FarEdge(patch.squares);
	const std::size_t last = kept.size() - 1;
	std::vector<glm::u32vec2> round;
	round.reserve(4 * last);
	for (std::size_t index = 0; index < last; ++index)
		round.emplace_back(0, index);
	for (std::size_t index = 0; index < last; ++index)
		round.emplace_back(index, last);
	for (std::size_t index = last; index > 0; --index)
		round.emplace_back(last, index);
	for (std::size_t index = last; index > 0; --index)
		round.emplace_back(index, 0);
	const auto vertexOf = [&](const glm::u32vec2 &place)
	{ return (kept[place.y] * side) + kept[place.x]; };
	std::vector<std::uint32_t> edge;
	for (const glm::u32vec2 &place : round)
	{
		edge.push_back(vertexOf(place));
		positions[edge.back()].y += Raise(samples, kept, place.y, place.x);
	}

	// Every square but those along the edge, whose outer sides are the edge's segments: each a fan from
	// its two ends to the samples one row in.
	std::vector<std::uint32_t> whole;
	const auto at = [&](std::uint32_t row, std::uint32_t column) { return (row * side) + column; };
	for (std::uint32_t row = 1; row + 1 < patch.squares; ++row)
		for (std::uint32_t column = 1; column + 1 < patch.squares; ++column)
			whole.insert(
			    whole.end(), {at(row, column), at(row + 1, column), at(row + 1, column + 1),
			                  at(row, column), at(row + 1, column + 1), at(row, column + 1)});
	const std::uint32_t inner = patch.squares - 1;
	const auto fan = [&](const auto &place, bool turned)
	{
		const auto add = [&](std::uint32_t a, std::uint32_t b, std::uint32_t c)
		{ whole.insert(whole.end(), {a, turned ? c : b, turned ? b : c}); };
		for (std::size_t segment = 0; segment < last; ++segment)
		{
			const std::uint32_t from = std::clamp(kept[segment], 1u, inner);
			const std::uint32_t to = std::clamp(kept[segment + 1], 1u, inner);
			const std::uint32_t middle = std::midpoint(from, to);
			const std::uint32_t first = place(0, kept[segment]);
			const std::uint32_t second = place(0, kept[segment + 1]);
			for (std::uint32_t along = from; along < to; ++along)
				add(along < middle ? first : second, place(1, along), place(1, along + 1));
			add(first, place(1, middle), second);
		}
	};
	fan([&](std::uint32_t in, std::uint32_t along) { return at(in, along); }, false);
	fan([&](std::uint32_t in, std::uint32_t along) { return at(along, in); }, true);
	fan([&](std::uint32_t in, std::uint32_t along) { return at(patch.squares - in, along); }, true);
	fan([&](std::uint32_t in, std::uint32_t along) { return at(along, patch.squares - in); }, false);
	LeaveOutHoles(patch, whole, name);

	const float weight = kFarError / (static_cast<float>(patch.squares) * patch.spacing * kMostApart);
	const std::array<float, 3> weights{weight, weight, weight};
	std::vector<std::uint32_t> triangles(whole.size());
	triangles.resize(meshopt_simplifyWithAttributes(
	    triangles.data(), whole.data(), whole.size(), &positions.front().x, positions.size(),
	    sizeof(glm::vec3), &normals.front().x, sizeof(glm::vec3), weights.data(), weights.size(),
	    nullptr, std::min(kFarTriangles * 3, whole.size()), std::numeric_limits<float>::max(),
	    meshopt_SimplifyLockBorder | meshopt_SimplifyErrorAbsolute, nullptr));

	// How far it is from every sample under it.
	float error = 0.0f;
	for (std::size_t index = 0; index < triangles.size(); index += 3)
	{
		const glm::dvec3 a{positions[triangles[index]]};
		const glm::dvec3 b{positions[triangles[index + 1]]};
		const glm::dvec3 c{positions[triangles[index + 2]]};
		const double area = ((b.z - a.z) * (c.x - a.x)) - ((b.x - a.x) * (c.z - a.z));
		if (!(area > 0.0))
			continue;
		const auto columnOf = [&](double x)
		{ return static_cast<std::uint32_t>(std::lround(x / patch.spacing)); };
		for (std::uint32_t row = columnOf(std::min({a.z, b.z, c.z}));
		     row <= columnOf(std::max({a.z, b.z, c.z})); ++row)
			for (std::uint32_t column = columnOf(std::min({a.x, b.x, c.x}));
			     column <= columnOf(std::max({a.x, b.x, c.x})); ++column)
			{
				const glm::dvec3 sample{ground[at(row, column)]};
				const double toB =
				    (((sample.z - a.z) * (c.x - a.x)) - ((sample.x - a.x) * (c.z - a.z))) / area;
				const double toC =
				    (((b.z - a.z) * (sample.x - a.x)) - ((b.x - a.x) * (sample.z - a.z))) / area;
				if (toB < 0.0 || toC < 0.0 || toB + toC > 1.0)
					continue;
				const double height = a.y + (toB * (b.y - a.y)) + (toC * (c.y - a.y));
				error = std::max(error, static_cast<float>(std::abs(height - sample.y)));
			}
	}

	// The skirt under the edge, hung last so that it takes nothing from the ground.
	const auto below = static_cast<std::uint32_t>(positions.size());
	for (const std::uint32_t vertex : edge)
	{
		positions.push_back(positions[vertex]);
		positions.back().y -= kSkirtErrors * error;
		normals.push_back(normals[vertex]);
	}
	for (std::uint32_t index = 0; index < edge.size(); ++index)
	{
		const std::uint32_t next = (index + 1) % static_cast<std::uint32_t>(edge.size());
		triangles.insert(
		    triangles.end(),
		    {edge[index], below + index, edge[next], edge[next], below + index, below + next});
	}

	// Only the samples kept.
	std::vector<std::uint32_t> remap(positions.size());
	const std::size_t used = meshopt_optimizeVertexFetchRemap(
	    remap.data(), triangles.data(), triangles.size(), positions.size());
	const auto pack = [&](std::vector<glm::vec3> &values)
	{
		meshopt_remapVertexBuffer(
		    values.data(), values.data(), values.size(), sizeof(glm::vec3), remap.data());
		values.resize(used);
	};
	pack(positions);
	pack(normals);
	meshopt_remapIndexBuffer(triangles.data(), triangles.data(), triangles.size(), remap.data());
	const ModelPart far{
	    std::string{kTerrainMaterial},
	    std::move(positions),
	    std::move(normals),
	    {},
	    std::move(triangles)};
	return WriteModel({&far, 1}, name);
}
} // namespace Jettison::Geometry
