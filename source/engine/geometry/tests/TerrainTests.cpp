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


// The tile whose corner is there, the world ending where last says on its right.
Geometry::TerrainPatch Patch(int x, int z, float error = 0.02f, int last = 1 << 20)
{
	Geometry::TerrainPatch patch{kSquares, 1.0f, {}, "ground", error};
	const int side = static_cast<int>(kSquares);
	for (int row = -1; row <= side + 1; ++row)
		for (int column = -1; column <= side + 1; ++column)
			patch.heights.push_back(
			    x + column > last ? std::numeric_limits<float>::quiet_NaN()
			                      : Ground(x + column, z + row));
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
		const auto &part = file.parts.front();
		std::set<float> thresholds{0.0f};
		for (const auto &group : file.groups)
			if (group.bounds.error < FLT_MAX)
				thresholds.insert(group.bounds.error);
		thresholds.insert(*thresholds.rbegin() * 2.0f + 1.0f);
		std::vector<std::vector<std::byte>> pages;
		for (std::size_t page = 0; page < file.pages.size(); ++page)
			pages.push_back(Geometry::DecodeMeshletPage(file, page, "tile.meshlets"));
		std::size_t stride = 0;
		for (const auto &stream : std::span{file.streams}.subspan(part.firstStream, part.streamCount))
			stride += stream.stride;
		for (const float threshold : thresholds)
		{
			Edges edges;
			for (const auto &meshlet : file.meshlets)
			{
				const bool coarseEnough =
				    meshlet.refined == -1 ||
				    file.groups[static_cast<std::size_t>(meshlet.refined)].bounds.error <= threshold;
				if (file.groups[meshlet.group].bounds.error <= threshold || !coarseEnough)
					continue;
				const auto &page = pages[meshlet.page];
				const std::size_t triangles = (stride * file.pages[meshlet.page].vertexCount) +
				                              (std::size_t{meshlet.firstTriangle} * 3);
				for (std::size_t triangle = 0; triangle < meshlet.triangleCount; ++triangle)
				{
					std::array<glm::vec3, 3> corners;
					for (std::size_t corner = 0; corner < 3; ++corner)
					{
						const auto local =
						    std::to_integer<std::uint8_t>(page[triangles + (triangle * 3) + corner]);
						std::memcpy(
						    &corners[corner],
						    page.data() +
						        (std::size_t{meshlet.firstVertex + local} * sizeof(glm::vec3)),
						    sizeof(glm::vec3));
					}
					add(edges, corners, right);
				}
			}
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
