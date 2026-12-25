#include <jettison/geometry/Opacity.h>

#include <doctest/doctest.h>
#include <fastgltf/base64.hpp>

#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <format>
#include <memory>
#include <stdexcept>
#include <string>

#include <jettison/geometry/GltfFile.h>
#include <jettison/geometry/Material.h>

using namespace Jettison::Geometry;

namespace
{
constexpr std::uint32_t kTexels = 64;
constexpr std::uint32_t kHole = 20;


// A square of so many metres, its texture over it once, as a model file.
std::unique_ptr<GltfFile> Square(float metres)
{
	const std::array<float, 20> vertices{0.0f,   0.0f, 0.0f, metres, 0.0f, 0.0f, metres,
	                                     metres, 0.0f, 0.0f, metres, 0.0f, 0.0f, 0.0f,
	                                     1.0f,   0.0f, 1.0f, 1.0f,   0.0f, 1.0f};
	const std::array<std::uint32_t, 6> indices{0, 1, 2, 0, 2, 3};
	std::array<std::uint8_t, sizeof vertices + sizeof indices> bytes{};
	std::memcpy(bytes.data(), vertices.data(), sizeof vertices);
	std::memcpy(bytes.data() + sizeof vertices, indices.data(), sizeof indices);
	const std::string text = std::format(
	    R"({{"asset":{{"version":"2.0"}},"buffers":[{{"byteLength":104,"uri":)"
	    R"("data:application/octet-stream;base64,{}"}}],"bufferViews":[)"
	    R"({{"buffer":0,"byteOffset":0,"byteLength":48}},{{"buffer":0,"byteOffset":48,"byteLength":32}},)"
	    R"({{"buffer":0,"byteOffset":80,"byteLength":24}}],"accessors":[)"
	    R"({{"bufferView":0,"componentType":5126,"count":4,"type":"VEC3","min":[0,0,0],"max":[{},{},0]}},)"
	    R"({{"bufferView":1,"componentType":5126,"count":4,"type":"VEC2"}},)"
	    R"({{"bufferView":2,"componentType":5125,"count":6,"type":"SCALAR"}}],"meshes":[{{"primitives":)"
	    R"([{{"attributes":{{"POSITION":0,"TEXCOORD_0":1}},"indices":2}}]}}],"nodes":[{{"mesh":0}}]}})",
	    fastgltf::base64::encode(bytes.data(), bytes.size()), metres, metres);
	return GltfFile::Parse(std::as_bytes(std::span{text}), "square.gltf");
}


// There but for a square hole in the middle, and its levels, each a mean of the one before.
std::vector<AlphaLevel> Holed()
{
	std::vector<AlphaLevel> levels{
	    {kTexels, kTexels, std::vector<std::uint8_t>(kTexels * kTexels, 255)}};
	for (std::uint32_t y = kHole; y < kTexels - kHole; ++y)
		for (std::uint32_t x = kHole; x < kTexels - kHole; ++x)
			levels[0].alpha[(y * kTexels) + x] = 0;
	while (levels.back().width > 1)
	{
		const AlphaLevel &above = levels.back();
		const std::uint32_t side = above.width / 2;
		AlphaLevel below{side, side, {}};
		for (std::uint32_t y = 0; y < side; ++y)
			for (std::uint32_t x = 0; x < side; ++x)
			{
				const std::size_t first = (std::size_t{y} * 2 * above.width) + (x * 2);
				below.alpha.push_back(
				    static_cast<std::uint8_t>(
				        (above.alpha[first] + above.alpha[first + 1] +
				         above.alpha[first + above.width] + above.alpha[first + above.width + 1]) /
				        4));
			}
		levels.push_back(std::move(below));
	}
	return levels;
}


const CutOut kCutOut{"textures/holed-color.ktx2", "", 1.0f, {0.5f, 0.0f}};
} // namespace


TEST_CASE("Opacity: a hole is not there, what is round it is, and only its edge is looked into")
{
	// Two breadths: the coarsest level baked for is the finest itself, and the third.
	for (const float metres : {1.0f, 0.0128f})
	{
		CAPTURE(metres);
		const std::unique_ptr<GltfFile> square = Square(metres);
		const std::optional<OpacityPart> part = BakeOpacity(*square, 0, 0, kCutOut, Holed());
		REQUIRE(part);
		REQUIRE(part->indices.size() == 2);
		CHECK(part->cutOut == HashOf(kCutOut));
		constexpr int kSteps = 100;
		int undecided = 0;
		int read = 0;
		for (int i = 0; i < kSteps; ++i)
			for (int j = 0; i + j < kSteps; ++j)
				for (std::size_t triangle = 0; triangle < 2; ++triangle)
				{
					const float u = (static_cast<float>(i) + 0.3f) / kSteps;
					const float v = (static_cast<float>(j) + 0.3f) / kSteps;
					const glm::vec2 uv = triangle == 0 ? glm::vec2{u + v, v} : glm::vec2{u, u + v};
					const glm::vec2 off = glm::abs(uv - 0.5f) * static_cast<float>(kTexels);
					const float edge = (kTexels / 2.0f) - kHole;
					const float outside = std::max(off.x, off.y) - edge;
					const std::optional<bool> there = OpacityAt(*part, triangle, u, v);
					++read;
					undecided += there ? 0 : 1;

					// Wherever it is said, it is so, and away from the edge it is said.
					if (there)
						CHECK(*there == (outside > 0.0f));
					else
						CHECK(std::abs(outside) < (metres == 1.0f ? 4.0f : 16.0f));
				}
		CHECK(undecided * 2 < read);
	}

	// As many threads as its caller has give the same.
	int run = 0;
	const std::unique_ptr<GltfFile> square = Square(1.0f);
	CHECK(
	    BakeOpacity(
	        *square, 0, 0, kCutOut, Holed(),
	        [&](std::size_t count, const std::function<void(std::size_t)> &body)
	        {
		        for (std::size_t index = count; index-- > 0; ++run)
			        body(index);
	        }) == BakeOpacity(*square, 0, 0, kCutOut, Holed()));
	CHECK(run == 1);
}


TEST_CASE("Opacity: a triangle of one state has no micro-triangles, whatever its alpha is")
{
	const std::unique_ptr<GltfFile> square = Square(1.0f);
	const auto states = [&](std::uint8_t alpha, const CutOut &cutOut)
	{
		const std::vector<AlphaLevel> flat{{4, 4, std::vector<std::uint8_t>(16, alpha)}};
		const std::optional<OpacityPart> part = BakeOpacity(*square, 0, 0, cutOut, flat);
		REQUIRE(part);
		CHECK(part->subdivisions.empty());
		return part->indices;
	};
	using Indices = std::vector<std::int32_t>;
	CHECK(states(255, kCutOut) == Indices{-2, -2});
	CHECK(states(0, kCutOut) == Indices{-1, -1});

	// So near the cutoff that the device's own filter may read it either way.
	CHECK(states(128, kCutOut) == Indices{-4, -4});

	// Soft coverage stops a share of a ray between none and the whole, which is for the shader to say,
	// and the material's own alpha thins it.
	CHECK(states(200, {"a", "", 1.0f, {0.33f, 2.0f}}) == Indices{-2, -2});
	CHECK(states(40, {"a", "", 1.0f, {0.33f, 2.0f}}) == Indices{-4, -4});
	CHECK(states(2, {"a", "", 1.0f, {0.33f, 2.0f}}) == Indices{-1, -1});
	CHECK(states(200, {"a", "", 0.5f, {0.33f, 2.0f}}) == Indices{-4, -4});

	// A set the mesh lacks is no bake.
	CHECK_FALSE(BakeOpacity(*square, 0, 0, {"a", "detail", 1.0f, {0.5f, 0.0f}}, Holed()));
}


TEST_CASE("Opacity: what cuts a material out is its texture and its own values, and nothing that moves")
{
	const auto cutOut = [](const std::string &text)
	{ return CutOutOf(ReadMaterial("version: 1\n" + text, "leaf.material.yaml")); };
	const std::string test = "parameters:\n  - {name: alphaTest, value: [0.5, 0, 0, 0]}\n";
	const std::string texture = "textures:\n  - {slot: baseColor, path: textures/leaf-color.ktx2}\n";
	const std::optional<CutOut> plain = cutOut("program: mesh\n" + test + texture);
	REQUIRE(plain);
	CHECK(plain->texture == "textures/leaf-color.ktx2");
	CHECK(plain->test.x == 0.5f);
	const std::optional<CutOut> thinned =
	    cutOut("program: mesh\n" + test + "  - {name: baseColor, value: [1, 1, 1, 0.5]}\n" + texture);
	REQUIRE(thinned);
	CHECK(HashOf(*thinned) != HashOf(*plain));

	CHECK_FALSE(cutOut("program: mesh\n" + texture));
	CHECK_FALSE(cutOut("program: mesh\n" + test));
	CHECK_FALSE(cutOut("program: cards\n" + test + texture));
	CHECK_FALSE(cutOut(
	    "program: mesh\n" + test + texture +
	    "animated:\n  - {name: baseColor, wave: Sine, period: 4, from: [1, 1, 1, 0], to: [1, 1, 1, "
	    "1]}\n"));
}


TEST_CASE("Opacity: the file reads back as it was, and a broken one is refused")
{
	const std::optional<OpacityPart> part = BakeOpacity(*Square(1.0f), 0, 0, kCutOut, Holed());
	REQUIRE(part);
	const OpacityFile file{"key-1", {*part, *part}};
	const std::vector<std::byte> bytes = WriteOpacityFile(file);
	CHECK(ReadOpacityFile(bytes, "a.opacity") == file);
	for (const std::size_t size : {std::size_t{0}, std::size_t{3}, std::size_t{30}, bytes.size() - 1})
		CHECK_THROWS_AS(ReadOpacityFile(std::span{bytes}.first(size), "a.opacity"), std::runtime_error);
	std::vector<std::byte> longer = bytes;
	longer.push_back({});
	CHECK_THROWS_AS(ReadOpacityFile(longer, "a.opacity"), std::runtime_error);

	// An index past the triangles that have micro-triangles, and too fine a one.
	OpacityFile broken = file;
	broken.parts[0].indices[0] = 9;
	CHECK_THROWS_AS(ReadOpacityFile(WriteOpacityFile(broken), "a.opacity"), std::runtime_error);
	broken = file;
	broken.parts[0].subdivisions[0] = kMostOpacitySubdivision + 1;
	CHECK_THROWS_AS(ReadOpacityFile(WriteOpacityFile(broken), "a.opacity"), std::runtime_error);
}
