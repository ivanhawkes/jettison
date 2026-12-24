#include <jettison/geometry/GltfBuilder.h>

#include <doctest/doctest.h>

#include <array>
#include <cstdint>
#include <limits>
#include <span>
#include <string>
#include <vector>

using namespace Jettison::Geometry;


TEST_CASE("GltfBuilder: every view starts on a word, and the buffer ends on one")
{
	fastgltf::Asset asset;
	GltfBuilder builder{asset};
	const std::array<std::uint16_t, 3> shorts{1, 2, 3};
	const std::vector<float> floats{1.0f, 2.0f};
	const std::size_t first =
	    builder.Add(shorts, fastgltf::AccessorType::Scalar, fastgltf::ComponentType::UnsignedShort);
	const std::size_t second =
	    builder.Add(floats, fastgltf::AccessorType::Scalar, fastgltf::ComponentType::Float);
	const std::size_t strided =
	    builder.AddView(std::as_bytes(std::span{floats}), 8, fastgltf::BufferTarget::ArrayBuffer);
	builder.Finish();

	REQUIRE(asset.bufferViews.size() == 3);
	CHECK(asset.bufferViews[0].byteOffset == 0);
	CHECK(asset.bufferViews[0].byteLength == 6);
	CHECK(asset.bufferViews[1].byteOffset == 8);
	CHECK(asset.bufferViews[2].byteOffset == 16);
	CHECK(asset.bufferViews[strided].byteStride == 8);
	CHECK(asset.bufferViews[strided].target == fastgltf::BufferTarget::ArrayBuffer);
	CHECK(asset.accessors[first].count == 3);
	CHECK(asset.accessors[first].bufferViewIndex == 0);
	CHECK(asset.accessors[second].count == 2);
	CHECK(asset.accessors[second].componentType == fastgltf::ComponentType::Float);
	REQUIRE(asset.buffers.size() == 1);
	CHECK(asset.buffers[0].byteLength == 24);
}


TEST_CASE("GltfBuilder: a compressed view decodes into a fallback buffer after the binary one")
{
	fastgltf::Asset asset;
	GltfBuilder builder{asset};
	const std::vector<unsigned char> encoded(5, 7);
	const std::size_t view = builder.AddCompressedView(
	    encoded, 3, 12, fastgltf::MeshoptCompressionMode::Attributes,
	    fastgltf::BufferTarget::ArrayBuffer);
	builder.Finish();

	REQUIRE(asset.buffers.size() == 2);
	CHECK(asset.buffers[0].byteLength == 8);
	CHECK(asset.buffers[1].byteLength == 36);
	CHECK(asset.bufferViews[view].bufferIndex == 1);
	CHECK(asset.bufferViews[view].byteStride == 12);
	REQUIRE(asset.bufferViews[view].meshoptCompression);
	CHECK(asset.bufferViews[view].meshoptCompression->byteLength == 5);
}


TEST_CASE("GltfBuilder: an accessor's bounds are each component's least and greatest value")
{
	fastgltf::Asset asset;
	asset.accessors.emplace_back();
	const std::vector<float> values{1.0f, -2.0f, 3.0f, 0.5f, 4.0f, -1.0f};
	SetBoundsOf(asset.accessors[0], values, 2);
	REQUIRE(asset.accessors[0].min);
	REQUIRE(asset.accessors[0].max);
	REQUIRE(asset.accessors[0].min->size() == 2);
	const double *pMin = asset.accessors[0].min->data<double>();
	const double *pMax = asset.accessors[0].max->data<double>();
	CHECK(pMin[0] == 1.0);
	CHECK(pMin[1] == -2.0);
	CHECK(pMax[0] == 4.0);
	CHECK(pMax[1] == 0.5);
}


TEST_CASE("GltfBuilder: a mesh's extras hold its target names and wrinkle regions, after the cook's")
{
	CHECK(MeshExtras({}, {}).empty());
	const std::vector<std::string> names{"jawOpen", "wrinkle.forehead"};
	const std::vector<WrinkleRegion> regions{{.name = "forehead", .drivers = {{"jawOpen", 0.5f}}}};
	CHECK(MeshExtras(names, {}) == R"({"targetNames":["jawOpen","wrinkle.forehead"]})");
	CHECK(
	    MeshExtras({}, regions) ==
	    R"({"wrinkleRegions":[{"name":"forehead","drivers":{"jawOpen":0.5}}]})");
	CHECK(
	    MeshExtras(names, regions, R"("jettison":{})") ==
	    R"({"jettison":{},"targetNames":["jawOpen","wrinkle.forehead"],)"
	    R"("wrinkleRegions":[{"name":"forehead","drivers":{"jawOpen":0.5}}]})");

	PoseDriver driver;
	driver.joint = "neck";
	driver.poses = {{}, {{0.0f, 1.0f, 0.0f, 0.0f}, {{"jawOpen", 0.5f}}}};
	CHECK(
	    MeshExtras({}, {}, {}, std::span{&driver, 1}) ==
	    R"({"poseDrivers":[{"joint":"neck","measure":"swing","poses":[{"rotation":[0,0,0,1],"shapes":{}},)"
	    R"({"rotation":[1,0,0,0],"shapes":{"jawOpen":0.5}}]}]})");
}
