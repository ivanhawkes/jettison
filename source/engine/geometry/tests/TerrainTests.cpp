#include <jettison/geometry/Terrain.h>

#include <doctest/doctest.h>
#include <fastgltf/core.hpp>
#include <fastgltf/glm_element_traits.hpp>
#include <fastgltf/tools.hpp>
#include <glm/glm.hpp>

#include <algorithm>
#include <array>
#include <cfloat>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <limits>
#include <map>
#include <set>
#include <span>
#include <stdexcept>
#include <utility>
#include <vector>

#include <jettison/geometry/Cook.h>
#include <jettison/geometry/GltfFile.h>
#include <jettison/geometry/Meshlets.h>

using namespace Jettison;

TEST_CASE("A terrain's index says which biome a place is in, and nothing for a map that is not whole")
{
	Geometry::TerrainIndex index;
	index.spacing = 2.0f;
	index.squares = 8;
	index.tiles = 1;
	CHECK(Geometry::BiomeAt(index, {1.0, 1.0}) == nullptr);
	index.biomes = {{"plain", {}}, {"fen", {}}};
	index.clusters.resize(2);
	index.clusters[0].row = -1;
	index.clusters[0].biomes = "0110";
	index.clusters[1].biomes = "10f";
	const auto at = [&](double x, double z)
	{
		const Geometry::TerrainBiome *pBiome = Geometry::BiomeAt(index, {x, z});
		return pBiome == nullptr ? std::string{} : pBiome->name;
	};
	CHECK(at(1.0, -15.0) == "plain");
	CHECK(at(9.0, -15.0) == "fen");
	CHECK(at(7.9, -0.1) == "fen");
	CHECK(at(15.9, -7.9) == "plain");

	// Short of a square, past the last, and off the ground.
	CHECK(at(1.0, 1.0).empty());
	index.clusters[1].biomes = "10f1";
	CHECK(at(1.0, 1.0) == "fen");
	CHECK(at(1.0, 9.0).empty());
	CHECK(at(17.0, 1.0).empty());
}


namespace
{
constexpr std::uint32_t kSquares = 64;


// Rolling and rough by the metre, level for a stretch, over the whole ground.
float Ground(int x, int z)
{
	const auto wave = [](int at, double length) { return std::sin(at * 6.283185307179586 / length); };
	const double rolling = 1.5 * wave(x, 47.0) * wave(z + 9, 38.0);
	const double rough = (x * 7919 + z * 104729) % 97 / 97.0 * 0.05;
	return z > 20 && z < 40 ? 0.0f : static_cast<float>(rolling + rough);
}


// Two flat sides that meet in a fold across the tile, which a triangle down either is right about but
// for its light.
float Folded(int x, int z)
{
	return 0.9f * static_cast<float>(std::max(x, z));
}


// The tile whose corner is there, the world ending where last says on its right.
Geometry::TerrainPatch Patch(
    int x, int z, float error = 0.02f, int last = 1 << 20, float (*ground)(int, int) = Ground)
{
	Geometry::TerrainPatch patch{kSquares, 1.0f, {}, error};
	const int side = static_cast<int>(kSquares);
	for (int row = -1; row <= side + 1; ++row)
		for (int column = -1; column <= side + 1; ++column)
			patch.heights.push_back(
			    x + column > last ? std::numeric_limits<float>::quiet_NaN()
			                      : ground(x + column, z + row));
	return patch;
}


struct Mesh
{
	std::vector<glm::vec3> positions;
	std::vector<glm::vec3> normals;
	std::vector<std::uint32_t> indices;
};


Mesh Read(const Geometry::GltfFile &file, std::size_t primitive = 0)
{
	const fastgltf::Asset &asset = file.Asset();
	const fastgltf::Primitive &read = asset.meshes.front().primitives.at(primitive);
	Mesh mesh;
	const auto &positions = asset.accessors[read.findAttribute("POSITION")->accessorIndex];
	const auto &normals = asset.accessors[read.findAttribute("NORMAL")->accessorIndex];
	const auto &indices = asset.accessors[*read.indicesAccessor];
	mesh.positions.resize(positions.count);
	mesh.normals.resize(normals.count);
	mesh.indices.resize(indices.count);
	fastgltf::copyFromAccessor<glm::vec3>(asset, positions, mesh.positions.data());
	fastgltf::copyFromAccessor<glm::vec3>(asset, normals, mesh.normals.data());
	fastgltf::copyFromAccessor<std::uint32_t>(asset, indices, mesh.indices.data());
	return mesh;
}


Mesh Tile(const Geometry::TerrainPatch &patch)
{
	return Read(*Geometry::GltfFile::Parse(Geometry::TerrainTileModel(patch, "tile.glb"), "tile.glb"));
}


// The height of the mesh over a place, by the triangle over it.
float HeightAt(const Mesh &mesh, glm::vec2 at)
{
	for (std::size_t corner = 0; corner < mesh.indices.size(); corner += 3)
	{
		const glm::vec3 a = mesh.positions[mesh.indices[corner]];
		const glm::vec3 b = mesh.positions[mesh.indices[corner + 1]];
		const glm::vec3 c = mesh.positions[mesh.indices[corner + 2]];
		const auto across = [&](const glm::vec3 &from, const glm::vec3 &to)
		{ return ((at.y - from.z) * (to.x - from.x)) - ((at.x - from.x) * (to.z - from.z)); };
		const float toC = across(b, a);
		const float toA = across(c, b);
		const float toB = across(a, c);
		if (toA < -1e-3f || toB < -1e-3f || toC < -1e-3f)
			continue;
		return ((a.y * toA) + (b.y * toB) + (c.y * toC)) / (toA + toB + toC);
	}
	return std::numeric_limits<float>::quiet_NaN();
}


using Triangle = std::array<glm::vec3, 3>;


// The triangles a meshlet file draws where an error up to the threshold is let be.
std::vector<Triangle> CutAt(const Geometry::MeshletFile &file, float threshold)
{
	const auto &part = file.parts.front();
	std::size_t stride = 0;
	for (const auto &stream : std::span{file.streams}.subspan(part.firstStream, part.streamCount))
		stride += stream.stride;
	std::vector<std::vector<std::byte>> pages;
	for (std::size_t page = 0; page < file.pages.size(); ++page)
		pages.push_back(Geometry::DecodeMeshletPage(file, page, "tile.meshlets"));
	std::vector<Triangle> cut;
	for (const auto &meshlet : file.meshlets)
	{
		const bool coarseEnough =
		    meshlet.refined == -1 ||
		    file.groups[static_cast<std::size_t>(meshlet.refined)].bounds.error <= threshold;
		if (file.groups[meshlet.group].bounds.error <= threshold || !coarseEnough)
			continue;
		const auto &page = pages[meshlet.page];
		const std::size_t triangles =
		    (stride * file.pages[meshlet.page].vertexCount) + (std::size_t{meshlet.firstTriangle} * 3);
		for (std::size_t triangle = 0; triangle < meshlet.triangleCount; ++triangle)
			for (std::size_t corner = 0; corner < 3; ++corner)
			{
				if (corner == 0)
					cut.emplace_back();
				const auto local =
				    std::to_integer<std::uint8_t>(page[triangles + (triangle * 3) + corner]);
				std::memcpy(
				    &cut.back()[corner],
				    page.data() + (std::size_t{meshlet.firstVertex + local} * sizeof(glm::vec3)),
				    sizeof(glm::vec3));
			}
	}
	return cut;
}


// The normal of the folded ground at a sample, by its neighbours either side.
glm::vec3 FoldedNormal(int x, int z)
{
	return glm::normalize(
	    glm::vec3{
	        (Folded(x - 1, z) - Folded(x + 1, z)) / 2.0f, 1.0f,
	        (Folded(x, z - 1) - Folded(x, z + 1)) / 2.0f});
}


// How many of the folded tile's samples are drawn with a normal more than the degrees from their own.
int Leaning(std::span<const Triangle> triangles, float degrees)
{
	std::set<std::pair<int, int>> leaning;
	const auto normalAt = [](const glm::vec3 &vertex)
	{ return FoldedNormal(static_cast<int>(vertex.x), static_cast<int>(vertex.z)); };
	for (const auto &[a, b, c] : triangles)
	{
		const float area = ((b.z - a.z) * (c.x - a.x)) - ((b.x - a.x) * (c.z - a.z));
		if (area <= 0.0f)
			continue;
		const auto [left, east] = std::minmax({a.x, b.x, c.x});
		const auto [top, south] = std::minmax({a.z, b.z, c.z});
		for (int z = static_cast<int>(top); z <= static_cast<int>(south); ++z)
			for (int x = static_cast<int>(left); x <= static_cast<int>(east); ++x)
			{
				const auto right = static_cast<float>(x) - a.x;
				const auto below = static_cast<float>(z) - a.z;
				const float toB = ((below * (c.x - a.x)) - (right * (c.z - a.z))) / area;
				const float toC = (((b.z - a.z) * right) - ((b.x - a.x) * below)) / area;
				if (toB < 0.0f || toC < 0.0f || toB + toC > 1.0f)
					continue;
				const glm::vec3 drawn = glm::normalize(
				    normalAt(a) * (1.0f - toB - toC) + normalAt(b) * toB + normalAt(c) * toC);
				if (glm::dot(drawn, FoldedNormal(x, z)) < std::cos(glm::radians(degrees)))
					leaning.emplace(x, z);
			}
	}
	return static_cast<int>(leaning.size());
}
} // namespace


TEST_CASE("A terrain tile keeps to its heights within its error, its vertices on its samples")
{
	const Mesh whole = Tile(Patch(0, 0, 0.0f));
	const Mesh tile = Tile(Patch(0, 0));
	MESSAGE("triangles whole ", whole.indices.size() / 3, ", within 2 cm ", tile.indices.size() / 3);
	CHECK(whole.indices.size() <= std::size_t{kSquares} * kSquares * 6);
	CHECK(tile.indices.size() < whole.indices.size() * 3 / 4);
	for (const std::uint32_t index : tile.indices)
	{
		const glm::vec3 vertex = tile.positions[index];
		const auto x = static_cast<int>(vertex.x);
		const auto z = static_cast<int>(vertex.z);
		REQUIRE(vertex == glm::vec3{static_cast<float>(x), Ground(x, z), static_cast<float>(z)});
	}
	float furthest = 0.0f;
	for (int z = 0; z <= static_cast<int>(kSquares); z += 3)
		for (int x = 0; x <= static_cast<int>(kSquares); x += 3)
		{
			const float drawn = HeightAt(tile, {static_cast<float>(x), static_cast<float>(z)});
			REQUIRE(std::isfinite(drawn));
			furthest = std::max(furthest, std::abs(drawn - Ground(x, z)));
		}
	CHECK(furthest <= 0.0201f);
	CHECK(furthest > 0.001f);
}


// The triangles down a flat side drew the fold's light out over it in fingers metres long (2026-12-27).
TEST_CASE("A terrain tile's light keeps to its ground beside a fold, simplified and at any cut")
{
	const auto source = Geometry::GltfFile::Parse(
	    Geometry::TerrainTileModel(Patch(0, 0, 0.02f, 1 << 20, Folded), "tile.glb"), "tile.glb");
	const Mesh tile = Read(*source);
	std::vector<Triangle> triangles;
	for (std::size_t corner = 0; corner < tile.indices.size(); corner += 3)
		triangles.push_back(
		    {tile.positions[tile.indices[corner]], tile.positions[tile.indices[corner + 1]],
		     tile.positions[tile.indices[corner + 2]]});
	MESSAGE("triangles ", triangles.size());
	CHECK(triangles.size() < std::size_t{kSquares} * kSquares);
	CHECK(Leaning(triangles, 5.1f) == 0);

	const auto cooked =
	    Geometry::GltfFile::Parse(Geometry::CookModel(*source, {}, "key", {}, {}), "tile.glb");
	const auto file = Geometry::CookMeshlets(*cooked, {}, "key", true);
	for (const float error : {0.0f, 0.02f, 0.1f, 0.5f})
	{
		const std::vector<Triangle> cut = CutAt(file, error);
		MESSAGE("within ", error, " m, ", cut.size(), " triangles, leaning ", Leaning(cut, 10.0f));
		CHECK(Leaning(cut, 10.0f) == 0);
	}
}


TEST_CASE("A terrain tile's hole is as it was given, at any cut, and the ground round it is as it was")
{
	Geometry::TerrainPatch patch = Patch(0, 0);
	patch.holes.resize(patch.heights.size());
	const auto isHole = [](int x, int z) { return x >= 10 && x <= 17 && z >= 12 && z <= 15; };
	const auto side = static_cast<int>(patch.Side());
	for (int z = 0; z <= static_cast<int>(kSquares); ++z)
		for (int x = 0; x <= static_cast<int>(kSquares); ++x)
			patch.holes[static_cast<std::size_t>(((z + 1) * side) + x + 1)] = isHole(x, z);

	// The squares that touch one, but for the half of two whose corner on it is not on the cut.
	constexpr double kCut = (9.0 * 5.0) - 1.0;
	const auto areaOf = [](const glm::vec3 &a, const glm::vec3 &b, const glm::vec3 &c)
	{ return 0.5 * double{((b.z - a.z) * (c.x - a.x)) - ((b.x - a.x) * (c.z - a.z))}; };
	const auto raw = Geometry::TerrainTileModel(patch, "tile.glb");
	const auto file = Geometry::GltfFile::Parse(raw, "tile.glb");
	const Mesh mesh = Read(*file);
	double area = 0.0;
	for (std::size_t corner = 0; corner < mesh.indices.size(); corner += 3)
		area += areaOf(
		    mesh.positions[mesh.indices[corner]], mesh.positions[mesh.indices[corner + 1]],
		    mesh.positions[mesh.indices[corner + 2]]);
	CHECK(area == doctest::Approx((kSquares * kSquares) - kCut));
	CHECK(std::isnan(HeightAt(mesh, {13.5f, 13.5f})));
	CHECK(std::isnan(HeightAt(mesh, {9.6f, 13.5f})));
	CHECK(std::abs(HeightAt(mesh, {8.5f, 13.5f}) - HeightAt(Tile(Patch(0, 0)), {8.5f, 13.5f})) < 0.04f);

	const Geometry::MeshletFile meshlets = Geometry::CookMeshlets(*file, {}, "key", true);
	for (const float threshold : {0.0f, 0.1f, 1.0f, 100.0f})
	{
		CAPTURE(threshold);
		double drawn = 0.0;
		for (const auto &[a, b, c] : CutAt(meshlets, threshold))
			drawn += areaOf(a, b, c);
		CHECK(drawn == doctest::Approx((kSquares * kSquares) - kCut));
	}

	patch.holes.assign(patch.heights.size(), true);
	CHECK_THROWS_WITH_AS(
	    Geometry::TerrainTileModel(patch, "tile.glb"), "Terrain tile.glb: it is all a hole",
	    std::runtime_error);
}


TEST_CASE("Two terrain tiles have the same vertices and normals along their join")
{
	const Mesh left = Tile(Patch(0, 0));
	const Mesh right = Tile(Patch(static_cast<int>(kSquares), 0));
	constexpr auto kSide = static_cast<float>(kSquares);

	// By their place along the join: only vertices a triangle has.
	const auto along = [](const Mesh &mesh, float x)
	{
		std::map<float, std::pair<float, glm::vec3>> edge;
		for (const std::uint32_t index : mesh.indices)
			if (mesh.positions[index].x == x)
				edge[mesh.positions[index].z] = {mesh.positions[index].y, mesh.normals[index]};
		return edge;
	};
	const auto first = along(left, kSide);
	CHECK(first.size() == kSquares + 1);
	CHECK(first == along(right, 0.0f));

	// The world's edge has the slope of the one side there is.
	const Mesh last = Tile(Patch(0, 0, 0.02f, static_cast<int>(kSquares)));
	for (const auto &[z, vertex] : along(last, kSide))
	{
		REQUIRE(std::isfinite(vertex.second.x));
		const int row = static_cast<int>(z);
		const int side = static_cast<int>(kSquares);
		REQUIRE(
		    -vertex.second.x / vertex.second.y ==
		    doctest::Approx(Ground(side, row) - Ground(side - 1, row)).epsilon(0.001));
	}
}


TEST_CASE("Two terrain tiles meet with no gap at every pair of cuts and of levels")
{
	constexpr auto kSide = static_cast<float>(kSquares);
	using Point = std::array<float, 3>;
	using Edges = std::map<std::pair<Point, Point>, int>;
	const auto add = [](Edges &edges, std::array<glm::vec3, 3> triangle, float right)
	{
		for (std::size_t corner = 0; corner < 3; ++corner)
		{
			const glm::vec3 &from = triangle[corner];
			const glm::vec3 &to = triangle[(corner + 1) % 3];
			Point a{from.x + right, from.y, from.z};
			Point b{to.x + right, to.y, to.z};
			if (b < a)
				std::swap(a, b);
			++edges[{a, b}];
		}
	};
	// An edge only one triangle has lies on the outer border of the two.
	const auto closed = [](const Edges &edges)
	{
		const auto outside = [](const Point &a, const Point &b)
		{
			return (a[0] == b[0] && (a[0] == 0.0f || a[0] == 2.0f * kSide)) ||
			       (a[2] == b[2] && (a[2] == 0.0f || a[2] == kSide));
		};
		return std::ranges::all_of(
		    edges,
		    [&](const auto &edge)
		    {
			    const auto &[from, to] = edge.first;
			    return edge.second == 2 || (edge.second == 1 && outside(from, to));
		    });
	};

	std::array<std::vector<Edges>, 2> levels;
	std::array<std::vector<Edges>, 2> cuts;
	for (std::size_t tile = 0; tile < 2; ++tile)
	{
		const float right = tile == 0 ? 0.0f : kSide;
		const auto source = Geometry::GltfFile::Parse(
		    Geometry::TerrainTileModel(Patch(static_cast<int>(right), 0), "tile.glb"), "tile.glb");
		const auto cooked =
		    Geometry::GltfFile::Parse(Geometry::CookModel(*source, {}, "key", {}, {}), "tile.glb");
		for (const Geometry::MeshLevel &level : cooked->Levels(0))
		{
			REQUIRE(level.primitiveCount == 1);
			const Mesh mesh = Read(*cooked, level.firstPrimitive);
			Edges edges;
			for (std::size_t corner = 0; corner < mesh.indices.size(); corner += 3)
				add(edges,
				    {mesh.positions[mesh.indices[corner]], mesh.positions[mesh.indices[corner + 1]],
				     mesh.positions[mesh.indices[corner + 2]]},
				    right);
			levels[tile].push_back(std::move(edges));
		}

		const auto file = Geometry::CookMeshlets(*cooked, {}, "key", true);
		std::set<float> thresholds{0.0f};
		for (const auto &group : file.groups)
			if (group.bounds.error < FLT_MAX)
				thresholds.insert(group.bounds.error);
		thresholds.insert(*thresholds.rbegin() * 2.0f + 1.0f);
		for (const float threshold : thresholds)
		{
			Edges edges;
			for (const Triangle &corners : CutAt(file, threshold))
				add(edges, corners, right);
			REQUIRE_FALSE(edges.empty());
			cuts[tile].push_back(std::move(edges));
		}
	}

	CHECK(levels[0].size() > 1);
	CHECK(cuts[0].size() > 2);
	for (const auto &sides : {levels, cuts})
		for (std::size_t left = 0; left < sides[0].size(); ++left)
			for (std::size_t right = 0; right < sides[1].size(); ++right)
			{
				CAPTURE(left);
				CAPTURE(right);
				Edges both = sides[0][left];
				for (const auto &[edge, triangles] : sides[1][right])
					both[edge] += triangles;
				REQUIRE(closed(both));
			}
}


TEST_CASE("A terrain tile is refused heights that are not its own number or not finite")
{
	Geometry::TerrainPatch patch = Patch(0, 0);
	patch.heights.pop_back();
	CHECK_THROWS_AS((void)Geometry::TerrainTileModel(patch, "tile.glb"), std::runtime_error);
	patch = Patch(0, 0);
	patch.heights[(kSquares + 3) * 2 + 5] = std::numeric_limits<float>::quiet_NaN();
	CHECK_THROWS_AS((void)Geometry::TerrainTileModel(patch, "tile.glb"), std::runtime_error);
}


namespace
{
constexpr std::uint32_t kFarSquares = 256;
constexpr float kFarSide = static_cast<float>(kFarSquares);


// Hills a few metres high with a sharp ridge, rough by the metre.
float Hills(int x, int z)
{
	const auto wave = [](double at, double length)
	{ return std::sin(at * 6.283185307179586 / length); };
	const double ridge = std::max(0.0, 9.0 - std::abs(x - (0.4 * z) - 60.0) * 0.5);
	return static_cast<float>(
	    (4.0 * wave(x, 170.0) * wave(z + 31, 130.0)) + ridge +
	    ((x * 7919 + z * 104729) % 97 / 97.0 * 0.1));
}


// The cluster there, its corner so many of itself from the origin, the world ending on the right where
// last says.
Mesh Far(int row, int column, int last = 1 << 20)
{
	Geometry::TerrainPatch patch{.squares = kFarSquares, .spacing = 1.0f, .heights = {}};
	patch.ring = Geometry::TerrainFarRing(kFarSquares);
	const int side = static_cast<int>(kFarSquares);
	const int ring = static_cast<int>(patch.ring);
	for (int z = (row * side) - ring; z <= ((row + 1) * side) + ring; ++z)
		for (int x = (column * side) - ring; x <= ((column + 1) * side) + ring; ++x)
			patch.heights.push_back(x > last ? std::numeric_limits<float>::quiet_NaN() : Hills(x, z));
	return Read(*Geometry::GltfFile::Parse(Geometry::TerrainFarModel(patch, "far.glb"), "far.glb"));
}


// Its upright triangles, which its skirt is alone, are not the ground's.
bool Upright(const Mesh &mesh, std::size_t triangle)
{
	const glm::vec3 &a = mesh.positions[mesh.indices[triangle]];
	const glm::vec3 &b = mesh.positions[mesh.indices[triangle + 1]];
	const glm::vec3 &c = mesh.positions[mesh.indices[triangle + 2]];
	return ((b.z - a.z) * (c.x - a.x)) - ((b.x - a.x) * (c.z - a.z)) == 0.0f;
}


// The greatest height at each place along an edge: the ground's and not the skirt's foot.
std::map<float, float> EdgeOf(const Mesh &mesh, int axis, float at)
{
	std::map<float, float> edge;
	for (const std::uint32_t index : mesh.indices)
		if (const glm::vec3 &vertex = mesh.positions[index]; vertex[axis] == at)
		{
			const auto [found, added] = edge.try_emplace(vertex[2 - axis], vertex.y);
			found->second = std::max(found->second, vertex.y);
		}
	return edge;
}
} // namespace


TEST_CASE("A far model is few triangles, near its ground, and faces up")
{
	const Mesh far = Far(0, 0);
	std::size_t skirt = 0;
	Mesh ground = far;
	ground.indices.clear();
	for (std::size_t triangle = 0; triangle < far.indices.size(); triangle += 3)
	{
		const glm::vec3 &a = far.positions[far.indices[triangle]];
		const glm::vec3 &b = far.positions[far.indices[triangle + 1]];
		const glm::vec3 &c = far.positions[far.indices[triangle + 2]];
		const glm::vec3 faces = glm::cross(b - a, c - a);
		if (Upright(far, triangle))
		{
			// Outwards along an edge, where it is seen from.
			for (const int axis : {0, 2})
				for (const float at : {0.0f, kFarSide})
					if (a[axis] == at && b[axis] == at && c[axis] == at)
					{
						++skirt;
						CHECK((at == 0.0f ? -faces[axis] : faces[axis]) > 0.0f);
					}
			continue;
		}
		CHECK(faces.y > 0.0f);
		ground.indices.insert(
		    ground.indices.end(),
		    {far.indices[triangle], far.indices[triangle + 1], far.indices[triangle + 2]});
	}
	CHECK(skirt == std::size_t{4} * 64 * 2);
	CHECK(ground.indices.size() / 3 <= 7000);
	float furthest = 0.0f;
	for (int z = 0; z <= static_cast<int>(kFarSquares); z += 5)
		for (int x = 0; x <= static_cast<int>(kFarSquares); x += 5)
		{
			const float drawn = HeightAt(ground, {static_cast<float>(x), static_cast<float>(z)});
			REQUIRE(std::isfinite(drawn));
			furthest = std::max(furthest, std::abs(drawn - Hills(x, z)));
		}
	MESSAGE("triangles ", ground.indices.size() / 3, ", furthest off ", furthest, " m");
	CHECK(furthest < 1.0f);
}


TEST_CASE("Far models meet along their joins, and nowhere there under the ground or without a skirt")
{
	const Mesh here = Far(0, 0);
	const Mesh right = Far(0, 1);
	const Mesh below = Far(1, 0);
	const Mesh across = Far(1, 1);
	constexpr int kX = 0;
	constexpr int kZ = 2;
	const std::map<float, float> join = EdgeOf(here, kX, kFarSide);
	CHECK(join.size() == 65);
	CHECK(join == EdgeOf(right, kX, 0.0f));
	CHECK(EdgeOf(here, kZ, kFarSide) == EdgeOf(below, kZ, 0.0f));
	CHECK(EdgeOf(across, kX, 0.0f).at(0.0f) == join.at(kFarSide));
	float raised = 0.0f;
	for (auto from = join.begin(), to = std::next(from); to != join.end(); ++from, ++to)
		for (int z = static_cast<int>(from->first); z <= static_cast<int>(to->first); ++z)
		{
			const float way = (static_cast<float>(z) - from->first) / (to->first - from->first);
			const float over =
			    std::lerp(from->second, to->second, way) - Hills(static_cast<int>(kFarSquares), z);
			CHECK(over > -1e-4f);
			raised = std::max(raised, over);
		}
	CHECK(raised > 0.0f);

	// The skirt's foot is under the ground's every sample there.
	std::map<float, float> foot;
	for (const std::uint32_t index : here.indices)
		if (const glm::vec3 &vertex = here.positions[index]; vertex.x == kFarSide)
		{
			const auto [found, added] = foot.try_emplace(vertex.z, vertex.y);
			found->second = std::min(found->second, vertex.y);
		}
	for (const auto &[z, height] : foot)
		CHECK(height < join.at(z) - raised);

	// The world's edge is made from the one side there is.
	const Mesh last = Far(0, 0, static_cast<int>(kFarSquares));
	for (const glm::vec3 &normal : last.normals)
		REQUIRE(std::isfinite(normal.x));
}


TEST_CASE("A far model of a cluster of any size has its corners")
{
	for (const std::uint32_t squares : {2u, 3u, 16u, 100u})
	{
		CAPTURE(squares);
		Geometry::TerrainPatch patch{.squares = squares, .spacing = 2.0f, .heights = {}};
		patch.ring = Geometry::TerrainFarRing(squares);
		patch.heights.assign(patch.Side() * patch.Side(), 5.0f);
		const Mesh far =
		    Read(*Geometry::GltfFile::Parse(Geometry::TerrainFarModel(patch, "far.glb"), "far.glb"));
		const float side = static_cast<float>(squares) * 2.0f;
		for (const glm::vec2 corner : {glm::vec2{0.0f}, glm::vec2{side, 0.0f}, glm::vec2{side}})
			CHECK(HeightAt(far, corner) == 5.0f);
		CHECK(HeightAt(far, glm::vec2{side * 0.3f, side * 0.6f}) == doctest::Approx(5.0f));
	}
	Geometry::TerrainPatch narrow = Patch(0, 0);
	narrow.ring = 0;
	CHECK_THROWS_AS((void)Geometry::TerrainFarModel(narrow, "far.glb"), std::runtime_error);
}


TEST_CASE("A terrain's relief is the mean of its heights, square by square over the whole field")
{
	// Two clusters of 128 squares of 2 m that meet along x = 0, up from west to east, half a metre a
	// square.
	constexpr std::uint32_t kSamples = 129;
	Geometry::TerrainIndex index;
	index.spacing = 2.0f;
	index.squares = 64;
	index.tiles = 2;
	for (const std::int32_t column : {-1, 0})
	{
		std::vector<std::uint16_t> heights;
		for (std::uint32_t row = 0; row < kSamples; ++row)
			for (std::uint32_t sample = 0; sample < kSamples; ++sample)
				heights.push_back(static_cast<std::uint16_t>(1'000 + sample * 5));
		Geometry::TerrainCluster cluster;
		cluster.row = 3;
		cluster.column = column;
		cluster.lowest = static_cast<float>(column) * 64.0f;
		cluster.highest = cluster.lowest + 64.0f;
		cluster.relief = Geometry::ReliefText(heights, kSamples);
		index.clusters.push_back(cluster);
	}
	const auto relief = Geometry::ReliefOf(index);
	REQUIRE(relief);
	CHECK(relief->start == glm::dvec2{-256.0, 768.0});
	CHECK(relief->cell == 4.0);
	CHECK(relief->rows == Geometry::kReliefSide);
	REQUIRE(relief->columns == 2 * Geometry::kReliefSide);
	CHECK(relief->lowest == -64.0f);
	CHECK(relief->highest == 64.0f);
	for (std::uint32_t row = 0; row < relief->rows; row += 21)
		for (std::uint32_t column = 0; column < relief->columns; ++column)
			CHECK(
			    relief->heights[(row * relief->columns) + column] ==
			    doctest::Approx(static_cast<float>(column) + 0.5f - 64.0f).epsilon(0.001));

	// Wider than the most there is, two squares are one, and where there is no cluster it is the
	// lowest.
	index.clusters.back().column = 8;
	const auto wide = Geometry::ReliefOf(index);
	REQUIRE(wide);
	CHECK(wide->cell == 8.0);
	CHECK(wide->columns == 10 * Geometry::kReliefSide / 2);
	CHECK(wide->heights[0] == doctest::Approx(-63.0f).epsilon(0.001));
	CHECK(wide->heights[40] == -64.0f);
	index.clusters.back().column = 1'000'000;
	CHECK(!Geometry::ReliefOf(index));
	index.clusters.back().column = 0;

	// None for ground cooked before there was any, and one that is not its text is refused.
	const std::string whole = index.clusters.back().relief;
	index.clusters.back().relief.clear();
	CHECK(!Geometry::ReliefOf(index));
	index.clusters.back().relief = whole.substr(1);
	CHECK_THROWS_AS((void)Geometry::ReliefOf(index), std::runtime_error);
	index.clusters.back().relief = "00-1" + whole.substr(4);
	CHECK_THROWS_AS((void)Geometry::ReliefOf(index), std::runtime_error);
	CHECK(!Geometry::ReliefOf({}));

	// Level ground is its lowest.
	index.clusters.back().relief =
	    Geometry::ReliefText(std::vector<std::uint16_t>(std::size_t{kSamples} * kSamples, 7), kSamples);
	CHECK(Geometry::ReliefOf(index)->heights.back() == 0.0f);
}
