#include <doctest/doctest.h>

#include <fastgltf/core.hpp>
#include <fastgltf/types.hpp>

#include <algorithm>
#include <memory>
#include <vector>

#include <glm/vec3.hpp>

#include <jettison/geometry/Cook.h>
#include <jettison/geometry/GltfFile.h>
#include <jettison/geometry/Tree.h>

#include <jettison/test/TreeSource.h>

using namespace Jettison;

namespace
{
std::size_t TrianglesOf(const Geometry::GltfFile &file, std::size_t mesh)
{
	const fastgltf::Asset &asset = file.Asset();
	std::size_t triangles = 0;
	for (const fastgltf::Primitive &primitive : asset.meshes.at(mesh).primitives)
		triangles += asset.accessors.at(*primitive.indicesAccessor).count / 3;
	return triangles;
}
} // namespace

TEST_CASE("A tree keeps each part once with its places, and is merged into one mesh far off")
{
	const auto source = Geometry::GltfFile::Parse(Test::MakeTree("far-branch"), "tree.glb");
	const auto raw = Geometry::GltfFile::Parse(Geometry::WriteTree(*source), "tree.glb");
	Geometry::LodSettings levels;
	levels.maxLevels = 1;
	const auto cooked = Geometry::GltfFile::Parse(Geometry::CookModel(*raw, levels, "key"), "tree.glb");

	// What a reader that knows nothing of trees sees is the tree far off: the trunk, and a triangle a
	// branch.
	const std::vector<bool> drawn = Geometry::SceneNodes(cooked->Asset());
	REQUIRE(std::ranges::count(drawn, true) == 1);
	REQUIRE(drawn.front());
	CHECK(TrianglesOf(*cooked, *cooked->Asset().nodes.front().meshIndex) == 3);

	const std::vector<Geometry::TreePart> parts = Geometry::ReadTree(*cooked);
	REQUIRE(parts.size() == 2);
	REQUIRE(parts[0].places.size() == 1);
	CHECK(TrianglesOf(*cooked, parts[0].mesh) == 1);
	CHECK(TrianglesOf(*cooked, parts[1].mesh) == 2);
	REQUIRE(parts[1].places.size() == 2);
	const Geometry::TreePlace &low = parts[1].places[0];
	const Geometry::TreePlace &high = parts[1].places[1];
	CHECK(low.bone == 0);
	CHECK(high.bone == 1);
	CHECK(glm::distance(low.at, glm::vec3{1.0f, 0.0f, 0.0f}) < 1e-5f);
	CHECK(glm::distance(high.at, glm::vec3{1.0f, Test::kTreeBoneHeight, 0.0f}) < 1e-5f);
	CHECK(low.scale == doctest::Approx(1.0f));
	CHECK(high.scale == doctest::Approx(2.0f));
	CHECK(Geometry::ReadTree(*source).empty());
}

TEST_CASE("A tree is refused for a far node of no part, and for a place squashed along an axis")
{
	const auto stray = Geometry::GltfFile::Parse(Test::MakeTree("far-twig"), "tree.glb");
	CHECK_THROWS_WITH(Geometry::WriteTree(*stray), "Tree tree.glb: node far-twig names no part");
	const auto squashed = Geometry::GltfFile::Parse(Test::MakeTree("far-branch", 0.5f), "tree.glb");
	CHECK_THROWS_WITH(
	    Geometry::WriteTree(*squashed),
	    "Tree tree.glb: a part's place has scales that differ along its axes, or mirrors");
}
