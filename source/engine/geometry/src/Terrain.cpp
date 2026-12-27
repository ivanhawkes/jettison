#include <jettison/geometry/Terrain.h>

#include <fastgltf/core.hpp>
#include <glm/geometric.hpp>
#include <glm/vec2.hpp>
#include <meshoptimizer.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <format>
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


glm::dvec3 CornerOf(
    const TerrainIndex &index, std::int32_t row, std::int32_t column, std::uint32_t squares)
{
	const double side = double{index.spacing} * squares;
	return {column * side, 0.0, row * side};
}


// The samples of a patch by their row and column, from -1 to one past its last.
class Samples
{
  public:
	explicit Samples(const TerrainPatch &patch) : m_patch{patch}
	{
	}


	float At(std::int64_t row, std::int64_t column) const
	{
		const std::int64_t side = std::int64_t{m_patch.squares} + 3;
		return m_patch.heights[static_cast<std::size_t>((row + 1) * side + column + 1)];
	}


	// The slope at a sample, by its neighbours either side, or by one where the world ends.
	glm::vec3 Normal(std::int64_t row, std::int64_t column) const
	{
		const float here = At(row, column);
		const auto rise = [&](float before, float after)
		{
			const bool first = std::isnan(before);
			const bool last = std::isnan(after);
			const float across = (first || last ? 1.0f : 2.0f) * m_patch.spacing;
			return ((last ? here : after) - (first ? here : before)) / across;
		};
		return glm::normalize(
		    glm::vec3{
		        -rise(At(row, column - 1), At(row, column + 1)), 1.0f,
		        -rise(At(row - 1, column), At(row + 1, column))});
	}

  private:
	const TerrainPatch &m_patch;
};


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
} // namespace


void RegisterTerrainTypes()
{
	static const bool registered = []
	{
		using namespace Reflect;
		RegisterType<TerrainTile>("Terrain.Tile")
		    .Field<&TerrainTile::row>("row", Attribute::Saved)
		    .Field<&TerrainTile::column>("column", Attribute::Saved)
		    .Field<&TerrainTile::model>("model", Attribute::Saved);
		RegisterType<TerrainCluster>("Terrain.Cluster")
		    .Field<&TerrainCluster::row>("row", Attribute::Saved)
		    .Field<&TerrainCluster::column>("column", Attribute::Saved)
		    .Field<&TerrainCluster::collision>("collision", Attribute::Saved)
		    .Field<&TerrainCluster::tiles>("tiles", Attribute::Saved);
		RegisterType<TerrainIndex>("Terrain.Index")
		    .Field<&TerrainIndex::start>("start", Attribute::Saved)
		    .Field<&TerrainIndex::spacing>("spacing", Attribute::Saved)
		    .Field<&TerrainIndex::squares>("squares", Attribute::Saved)
		    .Field<&TerrainIndex::tiles>("tiles", Attribute::Saved)
		    .Field<&TerrainIndex::clusters>("clusters", Attribute::Saved);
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


glm::vec3 NormalAt(const TerrainPatch &patch, std::int64_t row, std::int64_t column)
{
	return Samples{patch}.Normal(row, column);
}


std::vector<std::byte> TerrainTileModel(const TerrainPatch &patch, std::string_view name)
{
	const std::uint32_t side = patch.squares + 1;
	const std::size_t ringed = std::size_t{side} + 2;
	if (patch.squares == 0 || patch.heights.size() != ringed * ringed)
		throw std::runtime_error(
		    std::format(
		        "Terrain tile {}: {} heights are not those of {} squares a side", name,
		        patch.heights.size(), patch.squares));
	const Samples samples{patch};
	std::vector<glm::vec3> positions;
	std::vector<glm::vec3> normals;
	positions.reserve(std::size_t{side} * side);
	normals.reserve(positions.capacity());
	for (std::uint32_t row = 0; row < side; ++row)
		for (std::uint32_t column = 0; column < side; ++column)
		{
			const float height = samples.At(row, column);
			if (!std::isfinite(height))
				throw std::runtime_error(std::format("Terrain tile {}: a height is not finite", name));
			positions.emplace_back(
			    static_cast<float>(column) * patch.spacing, height,
			    static_cast<float>(row) * patch.spacing);
			normals.push_back(samples.Normal(row, column));
		}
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
	triangles = Simplify(patch, positions, normals, triangles);

	fastgltf::Asset asset;
	GltfBuilder builder{asset};
	const std::size_t position =
	    builder.Add(positions, fastgltf::AccessorType::Vec3, fastgltf::ComponentType::Float);
	SetBoundsOf(asset.accessors[position], {&positions.front().x, positions.size() * 3}, 3);
	const std::size_t normal =
	    builder.Add(normals, fastgltf::AccessorType::Vec3, fastgltf::ComponentType::Float);
	fastgltf::Primitive primitive{};
	primitive.type = fastgltf::PrimitiveType::Triangles;
	primitive.attributes.push_back({"POSITION", position});
	primitive.attributes.push_back({"NORMAL", normal});
	primitive.indicesAccessor =
	    builder.Add(triangles, fastgltf::AccessorType::Scalar, fastgltf::ComponentType::UnsignedInt);
	primitive.materialIndex = 0;
	fastgltf::Material material{};
	material.name = kTerrainMaterial;
	asset.materials.push_back(std::move(material));
	fastgltf::Mesh mesh{};
	mesh.name = name;
	mesh.primitives.push_back(std::move(primitive));
	asset.meshes.push_back(std::move(mesh));
	fastgltf::Node node{};
	node.name = name;
	node.meshIndex = 0;
	asset.nodes.push_back(std::move(node));
	asset.scenes.push_back({{std::size_t{0}}, std::string{name}});
	asset.defaultScene = 0;
	builder.Finish();
	fastgltf::Exporter exporter;
	auto written = exporter.writeGltfBinary(asset);
	if (written.error() != fastgltf::Error::None)
		throw std::runtime_error(
		    std::format(
		        "Terrain tile {}: fastgltf could not write it ({})", name,
		        fastgltf::getErrorMessage(written.error())));
	return std::move(written.get().output);
}
} // namespace Jettison::Geometry
