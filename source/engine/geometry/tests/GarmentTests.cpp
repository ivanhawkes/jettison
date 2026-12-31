#include <jettison/geometry/Garment.h>

#include <doctest/doctest.h>
#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <jettison/core/File.h>
#include <jettison/geometry/Cook.h>
#include <jettison/geometry/GltfFile.h>
#include <jettison/test/Glb.h>

using namespace Jettison;
using namespace Jettison::Geometry;

namespace
{
constexpr std::size_t kColumns = 3;
constexpr std::size_t kRows = 4;

// A sheet of 10 cm squares hanging down from a row that is held, each square its own four vertices, as
// an exporter splits them.
GarmentSource Sheet()
{
	GarmentSource source;
	const auto corner = [&](std::size_t column, std::size_t row)
	{
		GarmentVertex vertex;
		vertex.position = {0.1f * static_cast<float>(column), -0.1f * static_cast<float>(row), 0.0f};
		vertex.free = 0.25f * static_cast<float>(row);
		vertex.weights[0] = 2.0f;
		source.vertices.push_back(vertex);
	};
	for (std::size_t row = 0; row + 1 < kRows; ++row)
		for (std::size_t column = 0; column + 1 < kColumns; ++column)
		{
			const auto first = static_cast<std::uint32_t>(source.vertices.size());
			corner(column, row);
			corner(column + 1, row);
			corner(column, row + 1);
			corner(column + 1, row + 1);
			source.triangles.push_back({first, first + 2, first + 1});
			source.triangles.push_back({first + 1, first + 2, first + 3});
		}
	return source;
}


std::size_t Count(const Garment &garment, GarmentLinkKind kind)
{
	return static_cast<std::size_t>(std::ranges::count(garment.links, kind, &GarmentLink::kind));
}


std::vector<std::byte> ReadCoat()
{
	return Core::ReadFile(
	    std::filesystem::path{JETTISON_TEST_CONTENT_DIR} / "models" / "person-in-coat.glb");
}


// The bytes with one text of the file's JSON put for another, no longer, so its lengths hold.
std::vector<std::byte> With(std::vector<std::byte> bytes, std::string_view from, std::string to)
{
	REQUIRE(to.size() <= from.size());
	to.resize(from.size(), ' ');
	const std::string_view text{reinterpret_cast<const char *>(bytes.data()), bytes.size()};
	const std::size_t at = text.find(from);
	REQUIRE(at != std::string_view::npos);
	std::ranges::copy(std::as_bytes(std::span{to}), bytes.begin() + static_cast<std::ptrdiff_t>(at));
	return bytes;
}
} // namespace


TEST_CASE(
    "Garment: a sheet is sewn where its vertices meet, and hangs by its lengths from what is held")
{
	Garment garment = MakeGarment({"wool", 0.5f, {}}, Sheet());
	garment.skinJoints = 7;
	CHECK(garment.freeVertices == kColumns * (kRows - 1));
	REQUIRE(garment.vertices.size() == kColumns * kRows);
	CHECK(garment.triangles.size() == 12);
	CHECK(garment.area == doctest::Approx(0.06f));

	// Its sides and its squares' both diagonals, less the held row's own; and across each fold.
	CHECK(Count(garment, GarmentLinkKind::Edge) == 15);
	CHECK(Count(garment, GarmentLinkKind::Shear) == 12);
	CHECK(Count(garment, GarmentLinkKind::Bend) == 7);
	for (const GarmentLink &link : garment.links)
		CHECK(
		    link.length ==
		    doctest::Approx(
		        glm::distance(garment.vertices[link.a].position, garment.vertices[link.b].position)));

	REQUIRE(garment.tethers.size() == garment.freeVertices);
	for (const GarmentTether &tether : garment.tethers)
	{
		CHECK(garment.vertices[tether.held].free == 0.0f);
		CHECK(tether.length == doctest::Approx(-garment.vertices[tether.free].position.y));
	}

	// A free vertex is posed by a joint of its own after the skin's, and a held one by the skin.
	for (std::size_t index = 0; index < garment.vertices.size(); ++index)
	{
		const auto joint = garment.JointAt(garment.vertices[index].position);
		CHECK(joint.has_value() == (index < garment.freeVertices));
		if (joint)
			CHECK(*joint == garment.skinJoints + index);
		CHECK(garment.vertices[index].weights[0] == 1.0f);
	}
	CHECK_FALSE(garment.JointAt({5.0f, 0.0f, 0.0f}).has_value());
}


TEST_CASE(
    "Garment: a fold is how far an edge is out from between the corners across it, as it was drawn")
{
	GarmentSource roof = Sheet();
	for (GarmentVertex &vertex : roof.vertices)
		vertex.position.z = 0.1f * std::abs(vertex.position.x - 0.1f);
	for (GarmentSource source : {Sheet(), roof})
	{
		const bool flat = source.vertices[0].position.z == 0.0f;
		CAPTURE(flat);
		const Garment garment = MakeGarment({"wool", 0.5f, {}}, std::move(source));

		// Every edge that two triangles meet at.
		REQUIRE(garment.folds.size() == 13);
		std::size_t risen = 0;
		for (const GarmentFold &fold : garment.folds)
		{
			std::array<glm::vec3, 4> at{};
			glm::vec3 out{0.0f};
			float sum = 0.0f;
			for (std::size_t each = 0; each < at.size(); ++each)
			{
				at[each] = garment.vertices[fold.vertices[each]].position;
				out += fold.shares[each] * at[each];
				sum += fold.shares[each];
			}
			CHECK(sum == doctest::Approx(0.0f));
			const glm::vec3 normal = glm::normalize(glm::cross(at[1] - at[0], at[3] - at[2]));
			CHECK(glm::distance(out, fold.rise * normal) < 1e-5f);
			risen += std::abs(fold.rise) > 1e-3f;
		}
		CHECK(risen == (flat ? 0u : 3u));
	}
}


TEST_CASE("Garment: what its neighbours do to a vertex is the turn and the stretch of the cloth there")
{
	GarmentSource source = Sheet();
	for (GarmentVertex &vertex : source.vertices)
		vertex.position.z = 4.0f * vertex.position.x * vertex.position.y;
	const Garment garment = MakeGarment({"wool", 0.5f, {}}, std::move(source));
	const glm::mat3 turn = glm::mat3_cast(glm::angleAxis(0.7f, glm::normalize(glm::vec3{1, 2, 3})));
	const glm::mat3 stretch = turn * glm::mat3{1.4f, 0, 0, 0.2f, 0.9f, 0, 0, 0, 1};
	for (const glm::mat3 &made : {glm::mat3{1.0f}, turn, stretch})
		for (std::uint32_t vertex = 0; vertex < garment.freeVertices; ++vertex)
		{
			const GarmentVertex &at = garment.vertices[vertex];
			glm::mat3 found = glm::outerProduct(made * at.normal, at.normalPull);
			for (const GarmentPull &pull : garment.pulls)
				if (pull.vertex == vertex)
					found += glm::outerProduct(
					    made * (garment.vertices[pull.neighbour].position - at.position), pull.pull);
			for (glm::length_t column = 0; column < 3; ++column)
				CHECK(glm::distance(found[column], made[column]) < 1e-4f);
		}
}


TEST_CASE("Garment: a pattern gives the lengths at rest, whatever shape the cloth is drawn in")
{
	// Cut half as wide again as it is drawn, gathered; and flat, though drawn with a fold at every row.
	GarmentSource source = Sheet();
	for (const GarmentVertex &vertex : source.vertices)
		source.pattern.emplace_back(1.5f * vertex.position.x, vertex.position.y);
	for (GarmentVertex &vertex : source.vertices)
		vertex.position.z = vertex.position.y < -0.05f && vertex.position.y > -0.15f ? 0.03f : 0.0f;
	const Garment garment = MakeGarment({"wool", 0.5f, {}}, std::move(source));
	for (const GarmentLink &link : garment.links)
	{
		const glm::vec3 way = garment.vertices[link.b].position - garment.vertices[link.a].position;
		CAPTURE(way.x);
		CAPTURE(way.y);
		CHECK(
		    link.length == doctest::Approx(glm::length(glm::vec2{1.5f * way.x, way.y})).epsilon(1e-3));
	}
}


TEST_CASE("Garment: a finished mesh is held by the joints of what is nearest to it, in their shares")
{
	// A row more is held, so that its first squares are none that hang.
	GarmentSource source = Sheet();
	for (GarmentVertex &vertex : source.vertices)
		vertex.free = std::max(vertex.free - 0.25f, 0.0f);
	Garment garment = MakeGarment({"wool", 0.5f, {}}, std::move(source));
	garment.skinJoints = 7;
	CHECK(garment.held.size() == 4);
	const GarmentSurface surface{garment};
	for (const glm::vec3 &place :
	     {glm::vec3{0.03f, -0.22f, 0.01f}, glm::vec3{0.17f, -0.13f, -0.01f}, glm::vec3{0.1f, -0.2f, 0},
	      glm::vec3{0.25f, -0.35f, 0.0f}})
	{
		const GarmentHold hold = surface.At(place);
		REQUIRE(hold.free);
		glm::vec3 on{0.0f};
		for (std::size_t corner = 0; corner < 3; ++corner)
			on += hold.shares[corner] * garment.vertices[hold.joints[corner] - 7].position;
		const glm::vec3 nearest = glm::clamp(place, {0.0f, -0.3f, 0.0f}, {0.2f, 0.0f, 0.0f});
		CHECK(glm::distance(on, nearest) < 1e-5f);
		CHECK(hold.away == doctest::Approx(glm::distance(place, nearest)));
	}
	CHECK_FALSE(surface.At({0.05f, -0.04f, 0.01f}).free);
}


TEST_CASE("Garment: what cannot be simulated is refused, with where it is as Blender has it")
{
	const auto refused = [](const std::function<void(GarmentSource &)> &spoil, const char *says)
	{
		GarmentSource source = Sheet();
		spoil(source);
		CHECK_THROWS_WITH_AS(
		    MakeGarment({"wool", 0.5f, {}}, std::move(source)), doctest::Contains(says),
		    std::runtime_error);
	};
	refused(
	    [](GarmentSource &source)
	    {
		    for (GarmentVertex &vertex : source.vertices)
			    vertex.free = 0.0f;
	    },
	    "nothing of it is free");
	refused(
	    [](GarmentSource &source)
	    {
		    for (GarmentVertex &vertex : source.vertices)
			    vertex.free = 1.0f;
	    },
	    "is free and nothing holds it");
	refused(
	    [](GarmentSource &source) { source.vertices[2].free = 1.5f; },
	    "(0.000, 0.000, -0.100) in Blender");
	refused(
	    [](GarmentSource &source) { source.vertices[2].weights[0] = 0.0f; },
	    "has no weights to a bone");
	refused(
	    [](GarmentSource &source)
	    {
		    for (const GarmentVertex &vertex : source.vertices)
			    source.pattern.emplace_back(100.0f * vertex.position);
	    },
	    "a pattern is in metres");
}


TEST_CASE("Garment: a coat made in Blender is the same garment once it is cooked")
{
	const std::vector<std::byte> bytes = ReadCoat();
	const auto source = GltfFile::Parse(bytes, "coat.glb");
	const auto cooked = GltfFile::Parse(CookModel(*source, {}, "key"), "coat.glb");
	std::size_t found = 0;
	for (std::size_t mesh = 0; mesh < source->Asset().meshes.size(); ++mesh)
	{
		const Garment *pBefore = source->GarmentOf(mesh);
		const Garment *pAfter = cooked->GarmentOf(mesh);
		REQUIRE((pBefore == nullptr) == (pAfter == nullptr));
		if (pBefore == nullptr)
			continue;
		++found;
		CHECK(pAfter->mark.cloth == "wool");
		CHECK(pAfter->mark.reach == 0.6f);
		CHECK(pAfter->freeVertices == 540);
		CHECK(pAfter->skinJoints == 18);
		CHECK(pAfter->triangles.size() == pBefore->triangles.size());
		CHECK(pAfter->links.size() == pBefore->links.size());
		REQUIRE(pAfter->vertices.size() == pBefore->vertices.size());
		for (std::size_t vertex = 0; vertex < pAfter->vertices.size(); ++vertex)
			CHECK(pAfter->vertices[vertex].position == pBefore->vertices[vertex].position);
	}
	CHECK(found == 1);
}


TEST_CASE("Garment: a finished mesh follows the simulated one by its name, cooked or not")
{
	const std::vector<std::byte> bytes = Test::GlbWith(
	    ReadCoat(), R"("name":"Person","primitives")",
	    R"("extras":{"garment":{"follows":"Coat"}},"name":"Person","primitives")");
	const auto source = GltfFile::Parse(bytes, "coat.glb");
	const auto cooked = GltfFile::Parse(CookModel(*source, {}, "key"), "coat.glb");
	for (const GltfFile *pFile : {source.get(), cooked.get()})
	{
		CHECK(pFile->GarmentOf(0) != nullptr);
		CHECK(pFile->IsFollowed(0));
		CHECK_FALSE(pFile->Follows(0).has_value());
		CHECK(pFile->GarmentOf(1) == nullptr);
		CHECK_FALSE(pFile->IsFollowed(1));
		CHECK(pFile->Follows(1) == 0);
		CHECK(pFile->GarmentMarkOf(1)->follows == "Coat");
	}

	// On a skin of its own, though it is of the same bones.
	const std::vector<std::byte> apart = Test::GlbWith(
	    Test::GlbWith(bytes, R"("name":"Person","skin":0)", R"("name":"Person","skin":1)"),
	    R"("skins":[)", R"("skins":[{"joints":[23,10,3,2,0,1,6,5,4,9,8,7,15,13,11,20,18,16]},)");
	CHECK_THROWS_WITH_AS(
	    GltfFile::Parse(apart, "coat.glb"), doctest::Contains("on another skeleton"),
	    std::runtime_error);
}


TEST_CASE("Garment: a file's mark that is wrong, or asks for what is not built, is refused with why")
{
	const std::vector<std::byte> bytes = ReadCoat();
	constexpr std::string_view kMark = R"("garment":{"cloth":"wool","reach":0.6})";
	const auto refused = [&](std::string to, const char *says)
	{
		CAPTURE(to);
		CHECK_THROWS_WITH_AS(
		    GltfFile::Parse(With(bytes, kMark, std::move(to)), "coat.glb"), doctest::Contains(says),
		    std::runtime_error);
	};
	refused(R"("garment":{"cloth":"wool"})", "has no reach");
	refused(R"("garment":{"reach":0.6})", "names no cloth");
	refused(R"("garment":{"cloth":"wool","reach":0})", "a distance above 0");
	refused(R"("garment":{"cloth":"wool","reech":1})", "has 'reech', which is nothing a garment has");
	refused(R"("garment":{"follows":"Coat"})", "'Coat' follows 'Coat', and no garment of that name");
	refused(
	    R"("garment":{"follows":"C","reach":1})", "follows 'C', whose cloth it is of, and gives more");
	refused(R"("garment":{"follows":""})", "follows what is not a mesh's name");
	refused(
	    R"("garment":{"cloth":"wool","layer":1})", "is a layer of an outfit, which is not built yet");
	CHECK_THROWS_WITH_AS(
	    GltfFile::Parse(With(bytes, "\"_FREE\"", "\"_FREX\""), "coat.glb"),
	    doctest::Contains("garment 'Coat' has no _FREE: coat.glb"), std::runtime_error);
}


TEST_CASE("Garment: its levels of detail are as far off as they are when it is worn bent")
{
	const std::vector<std::byte> bytes = ReadCoat();
	const auto cooked = [](const std::vector<std::byte> &file)
	{ return GltfFile::Parse(CookModel(*GltfFile::Parse(file, "coat.glb"), {}, "key"), "coat.glb"); };
	const auto coat = cooked(bytes);
	const auto stiff = cooked(With(bytes, "\"garment\":", "\"garmint\":"));
	REQUIRE_FALSE(stiff->GarmentMarkOf(0));
	const auto levels = coat->Levels(0);
	REQUIRE(levels.size() > 1);
	REQUIRE(stiff->Levels(0).size() > 1);
	CHECK(levels[0].error == 0.0f);

	// Its squares are 4 cm to a side, whose diagonals are 7 mm from a bend of 6 cm, and it is flat
	// enough at rest that half of its triangles are as good as all.
	CHECK(levels[1].error > 0.007f);
	CHECK(stiff->Levels(0)[1].error < 0.005f);
	for (std::size_t index = 1; index < levels.size(); ++index)
		CHECK(levels[index].error >= levels[index - 1].error);
	CHECK(coat->RayTracingLevel(0) == 0);
}


TEST_CASE("Garment: what a rod's extras make of it is as they say, and the cook keeps it")
{
	const auto source = GltfFile::Parse(ReadCoat(), "coat.glb");
	const auto cooked = GltfFile::Parse(CookModel(*source, {}, "key"), "coat.glb");
	std::size_t over = 0;
	for (const GltfFile *pFile : {source.get(), cooked.get()})
		for (std::size_t node = 0; node < pFile->Asset().nodes.size(); ++node)
		{
			const std::string_view name{pFile->Asset().nodes[node].name};
			CAPTURE(name);
			const RodMark mark = pFile->RodMarkOf(node);
			if (!name.starts_with(kCapsuleNodePrefix))
			{
				CHECK(mark.round == 1.0f);
				CHECK_FALSE(mark.over);
				continue;
			}

			// The figure is all boxes.
			CHECK(mark.round < 0.2f);
			CHECK(
			    mark.over == (name.starts_with("capsule-forearm") || name.starts_with("capsule-hand")));
			over += mark.over;
		}
	CHECK(over == 8);
}
