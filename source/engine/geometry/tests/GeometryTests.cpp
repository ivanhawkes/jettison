#include <doctest/doctest.h>

#include <fastgltf/core.hpp>
#include <fastgltf/glm_element_traits.hpp>
#include <fastgltf/tools.hpp>
#include <glm/glm.hpp>
#include <unistd.h>

#include <algorithm>
#include <array>
#include <cfloat>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <format>
#include <fstream>
#include <functional>
#include <limits>
#include <map>
#include <optional>
#include <set>
#include <span>
#include <stdexcept>
#include <string>
#include <thread>
#include <tuple>
#include <utility>
#include <vector>

#include <jettison/core/File.h>
#include <jettison/core/Log.h>
#include <jettison/geometry/Cook.h>
#include <jettison/geometry/GltfFile.h>
#include <jettison/geometry/Meshlets.h>
#include <jettison/geometry/TextureMap.h>
#include <jettison/test/LogCapture.h>

#include "Thickness.h"

using namespace Jettison;

namespace
{
std::vector<std::byte> ReadContent(const char *relative)
{
	return Core::ReadFile(std::filesystem::path{JETTISON_TEST_CONTENT_DIR} / relative);
}


template <typename T> void Append(std::vector<std::byte> &bytes, const std::vector<T> &values)
{
	const auto *pBytes = reinterpret_cast<const std::byte *>(values.data());
	bytes.insert(bytes.end(), pBytes, pBytes + (values.size() * sizeof(T)));
}


// A model of one mesh, its indices of 32 bits, on a node of its default scene where it has one.
std::vector<std::byte> MeshGlb(
    const std::vector<glm::vec3> &positions, const std::vector<glm::vec2> &texCoords,
    const std::vector<std::uint32_t> &indices, bool withScene = true)
{
	fastgltf::Asset asset;
	std::vector<std::byte> bytes;
	Append(bytes, positions);
	Append(bytes, texCoords);
	Append(bytes, indices);
	const std::size_t positionBytes = positions.size() * sizeof(glm::vec3);
	const std::size_t texCoordBytes = texCoords.size() * sizeof(glm::vec2);
	fastgltf::Buffer buffer{};
	buffer.byteLength = bytes.size();
	buffer.data = fastgltf::sources::Vector{std::move(bytes)};
	asset.buffers.push_back(std::move(buffer));
	const auto view = [&](std::size_t offset, std::size_t length)
	{
		fastgltf::BufferView bufferView{};
		bufferView.bufferIndex = 0;
		bufferView.byteOffset = offset;
		bufferView.byteLength = length;
		asset.bufferViews.push_back(std::move(bufferView));
	};
	view(0, positionBytes);
	view(positionBytes, texCoordBytes);
	view(positionBytes + texCoordBytes, indices.size() * sizeof(std::uint32_t));
	const auto accessor = [&](std::size_t bufferView, std::size_t count, fastgltf::AccessorType type,
	                          fastgltf::ComponentType componentType)
	{
		fastgltf::Accessor made{};
		made.bufferViewIndex = bufferView;
		made.count = count;
		made.type = type;
		made.componentType = componentType;
		asset.accessors.push_back(std::move(made));
	};
	accessor(0, positions.size(), fastgltf::AccessorType::Vec3, fastgltf::ComponentType::Float);
	accessor(1, texCoords.size(), fastgltf::AccessorType::Vec2, fastgltf::ComponentType::Float);
	accessor(2, indices.size(), fastgltf::AccessorType::Scalar, fastgltf::ComponentType::UnsignedInt);
	auto min = fastgltf::AccessorBoundsArray::ForType<double>(3);
	auto max = fastgltf::AccessorBoundsArray::ForType<double>(3);
	for (int axis = 0; axis < 3; ++axis)
	{
		min.data<double>()[axis] = 1e9;
		max.data<double>()[axis] = -1e9;
		for (const glm::vec3 &position : positions)
		{
			min.data<double>()[axis] = std::min(min.data<double>()[axis], double{position[axis]});
			max.data<double>()[axis] = std::max(max.data<double>()[axis], double{position[axis]});
		}
	}
	asset.accessors[0].min = std::move(min);
	asset.accessors[0].max = std::move(max);

	fastgltf::Primitive primitive{};
	primitive.attributes = {{"POSITION", 0}, {"TEXCOORD_0", 1}};
	primitive.indicesAccessor = 2;
	fastgltf::Mesh mesh{};
	mesh.name = "rock";
	mesh.primitives.push_back(std::move(primitive));
	asset.meshes.push_back(std::move(mesh));
	fastgltf::Node node{};
	node.name = "rock";
	node.meshIndex = 0;
	asset.nodes.push_back(std::move(node));
	if (withScene)
	{
		asset.scenes.push_back({{0}, "scene"});
		asset.defaultScene = 0;
	}

	fastgltf::Exporter exporter;
	auto written = exporter.writeGltfBinary(asset);
	REQUIRE(written.error() == fastgltf::Error::None);
	return std::move(written.get().output);
}


// A rock: an icosphere subdivided four times (5120 triangles), its radius displaced so the simplifier
// has detail to take away, with texture coordinates, each scaled by texCoordScale, and no normals, so
// the cook makes both.
std::vector<std::byte> MakeRock(bool withScene = true, glm::vec2 texCoordScale = glm::vec2{1.0f})
{
	const float t = (1.0f + std::sqrt(5.0f)) / 2.0f;
	std::vector<glm::vec3> positions{{-1, t, 0}, {1, t, 0}, {-1, -t, 0}, {1, -t, 0},
	                                 {0, -1, t}, {0, 1, t}, {0, -1, -t}, {0, 1, -t},
	                                 {t, 0, -1}, {t, 0, 1}, {-t, 0, -1}, {-t, 0, 1}};
	std::vector<std::uint32_t> indices{0, 11, 5, 0, 5,  1,  0,  1,  7,  0,  7, 10, 0, 10, 11,
	                                   1, 5,  9, 5, 11, 4,  11, 10, 2,  10, 7, 6,  7, 1,  8,
	                                   3, 9,  4, 3, 4,  2,  3,  2,  6,  3,  6, 8,  3, 8,  9,
	                                   4, 9,  5, 2, 4,  11, 6,  2,  10, 8,  6, 7,  9, 8,  1};
	for (int subdivision = 0; subdivision < 4; ++subdivision)
	{
		std::map<std::pair<std::uint32_t, std::uint32_t>, std::uint32_t> midpoints;
		const auto midpoint = [&](std::uint32_t a, std::uint32_t b)
		{
			const auto key = std::minmax(a, b);
			const auto [found, inserted] =
			    midpoints.try_emplace(key, static_cast<std::uint32_t>(positions.size()));
			if (inserted)
				positions.push_back((positions[a] + positions[b]) * 0.5f);
			return found->second;
		};
		std::vector<std::uint32_t> finer;
		for (std::size_t index = 0; index < indices.size(); index += 3)
		{
			const std::uint32_t a = indices[index], b = indices[index + 1], c = indices[index + 2];
			const std::uint32_t ab = midpoint(a, b), bc = midpoint(b, c), ca = midpoint(c, a);
			finer.insert(finer.end(), {a, ab, ca, b, bc, ab, c, ca, bc, ab, bc, ca});
		}
		indices = std::move(finer);
	}
	std::vector<glm::vec2> texCoords;
	for (glm::vec3 &position : positions)
	{
		const glm::vec3 direction = glm::normalize(position);
		position = direction * (1.0f + 0.1f * std::sin(5.0f * direction.x) *
		                                   std::sin(7.0f * direction.y) * std::sin(3.0f * direction.z));
		texCoords.push_back(
		    texCoordScale * glm::vec2{
		                        0.5f + std::atan2(direction.z, direction.x) / 6.2831853f,
		                        std::acos(std::clamp(direction.y, -1.0f, 1.0f)) / 3.1415927f});
	}

	return MeshGlb(positions, texCoords, indices, withScene);
}


std::unique_ptr<Geometry::GltfFile> Cook(
    const std::vector<std::byte> &bytes, const char *name, const Geometry::LodSettings &settings = {})
{
	const auto source = Geometry::GltfFile::Parse(bytes, name);
	const auto cooked = Geometry::CookModel(*source, settings, "key-1");
	return Geometry::GltfFile::Parse(cooked, name);
}


// A face to morph: a 5 x 5 grid in the XY plane facing +Z, with normals and texture coordinates, and
// two morph targets, jawOpen and eyeBlinkLeft, named in its extras and weighed 0.5 and 0 by its mesh.
// jawOpen moves every vertex 0.1 along Z, dense; eyeBlinkLeft moves three vertices and their normals,
// sparse (as Blender writes shape keys by default, with no view under the sparse values), or dense.
std::vector<std::byte> MakeFace(bool sparse)
{
	constexpr int kSide = 5;
	std::vector<glm::vec3> positions;
	std::vector<glm::vec3> normals;
	std::vector<glm::vec2> texCoords;
	for (int y = 0; y < kSide; ++y)
		for (int x = 0; x < kSide; ++x)
		{
			positions.emplace_back(0.25f * static_cast<float>(x), 0.25f * static_cast<float>(y), 0.0f);
			normals.emplace_back(0.0f, 0.0f, 1.0f);
			texCoords.emplace_back(
			    0.25f * static_cast<float>(x), 1.0f - (0.25f * static_cast<float>(y)));
		}
	std::vector<std::uint32_t> indices;
	for (std::uint32_t y = 0; y + 1 < kSide; ++y)
		for (std::uint32_t x = 0; x + 1 < kSide; ++x)
		{
			const std::uint32_t at = (y * kSide) + x;
			indices.insert(indices.end(), {at, at + 1, at + kSide + 1, at, at + kSide + 1, at + kSide});
		}
	const std::vector<glm::vec3> jaw(positions.size(), glm::vec3{0.0f, 0.0f, 0.1f});
	const std::vector<std::uint16_t> blinkIndices{6, 7, 12, 0};
	const std::vector<glm::vec3> blinkPositions{{0, 0, 0.25f}, {0, 0, 0.2f}, {0.05f, 0, 0.15f}};
	const std::vector<glm::vec3> blinkNormals{{0.2f, 0, 0}, {0.1f, 0.1f, 0}, {0, -0.2f, 0}};
	std::vector<glm::vec3> denseBlinkPositions(positions.size(), glm::vec3{0.0f});
	std::vector<glm::vec3> denseBlinkNormals(positions.size(), glm::vec3{0.0f});
	for (std::size_t index = 0; index < blinkPositions.size(); ++index)
	{
		denseBlinkPositions[blinkIndices[index]] = blinkPositions[index];
		denseBlinkNormals[blinkIndices[index]] = blinkNormals[index];
	}

	fastgltf::Asset asset;
	std::vector<std::byte> bytes;
	const auto view = [&](const auto &values)
	{
		bytes.resize((bytes.size() + 3) / 4 * 4);
		fastgltf::BufferView made{};
		made.bufferIndex = 0;
		made.byteOffset = bytes.size();
		made.byteLength = values.size() * sizeof(values[0]);
		Append(bytes, values);
		asset.bufferViews.push_back(std::move(made));
		return asset.bufferViews.size() - 1;
	};
	const auto accessor = [&](std::optional<std::size_t> bufferView, std::size_t count,
	                          fastgltf::AccessorType type, fastgltf::ComponentType componentType)
	{
		fastgltf::Accessor made{};
		if (bufferView)
			made.bufferViewIndex = *bufferView;
		made.count = count;
		made.type = type;
		made.componentType = componentType;
		asset.accessors.push_back(std::move(made));
		return asset.accessors.size() - 1;
	};
	const auto vec3 = [&](std::optional<std::size_t> bufferView)
	{
		return accessor(
		    bufferView, positions.size(), fastgltf::AccessorType::Vec3, fastgltf::ComponentType::Float);
	};
	const auto bounded = [&](std::size_t index, const std::vector<glm::vec3> &values)
	{
		auto min = fastgltf::AccessorBoundsArray::ForType<double>(3);
		auto max = fastgltf::AccessorBoundsArray::ForType<double>(3);
		for (int axis = 0; axis < 3; ++axis)
		{
			min.data<double>()[axis] = 0.0;
			max.data<double>()[axis] = 0.0;
			for (const glm::vec3 &value : values)
			{
				min.data<double>()[axis] = std::min(min.data<double>()[axis], double{value[axis]});
				max.data<double>()[axis] = std::max(max.data<double>()[axis], double{value[axis]});
			}
		}
		asset.accessors[index].min = std::move(min);
		asset.accessors[index].max = std::move(max);
	};
	const std::size_t position = vec3(view(positions));
	bounded(position, positions);
	const std::size_t normal = vec3(view(normals));
	const std::size_t texCoord = accessor(
	    view(texCoords), texCoords.size(), fastgltf::AccessorType::Vec2,
	    fastgltf::ComponentType::Float);
	const std::size_t index = accessor(
	    view(indices), indices.size(), fastgltf::AccessorType::Scalar,
	    fastgltf::ComponentType::UnsignedInt);
	const std::size_t jawPosition = vec3(view(jaw));
	bounded(jawPosition, jaw);
	std::size_t blinkPosition = 0;
	std::size_t blinkNormal = 0;
	if (sparse)
	{
		// The indices' fourth, a pad to whole words, is past the sparse count.
		const std::size_t indexView = view(blinkIndices);
		const auto sparseOf = [&](const std::vector<glm::vec3> &values)
		{
			const std::size_t made = vec3(std::nullopt);
			asset.accessors[made].sparse = fastgltf::SparseAccessor{
			    blinkPositions.size(), indexView, 0,
			    view(values),          0,         fastgltf::ComponentType::UnsignedShort};
			return made;
		};
		blinkPosition = sparseOf(blinkPositions);
		blinkNormal = sparseOf(blinkNormals);
	}
	else
	{
		blinkPosition = vec3(view(denseBlinkPositions));
		blinkNormal = vec3(view(denseBlinkNormals));
	}
	bounded(blinkPosition, denseBlinkPositions);
	fastgltf::Buffer buffer{};
	buffer.byteLength = bytes.size();
	buffer.data = fastgltf::sources::Vector{std::move(bytes)};
	asset.buffers.push_back(std::move(buffer));

	fastgltf::Primitive primitive{};
	primitive.attributes = {{"POSITION", position}, {"NORMAL", normal}, {"TEXCOORD_0", texCoord}};
	primitive.indicesAccessor = index;
	primitive.targets = {
	    {{"POSITION", jawPosition}}, {{"POSITION", blinkPosition}, {"NORMAL", blinkNormal}}};
	fastgltf::Mesh mesh{};
	mesh.name = "face";
	mesh.weights = {0.5f, 0.0f};
	mesh.primitives.push_back(std::move(primitive));
	asset.meshes.push_back(std::move(mesh));
	fastgltf::Node node{};
	node.name = "face";
	node.meshIndex = 0;
	asset.nodes.push_back(std::move(node));
	asset.scenes.push_back({{0}, "scene"});
	asset.defaultScene = 0;

	fastgltf::Exporter exporter;
	exporter.setExtrasWriteCallback(
	    [](std::size_t, fastgltf::Category category, void *) -> std::optional<std::string>
	    {
		    if (category != fastgltf::Category::Meshes)
			    return std::nullopt;
		    return R"({"targetNames":["jawOpen","eyeBlinkLeft"]})";
	    });
	auto written = exporter.writeGltfBinary(asset);
	REQUIRE(written.error() == fastgltf::Error::None);
	return std::move(written.get().output);
}


// An attribute's values as three floats each, whatever it is stored as.
std::vector<glm::vec3> Vec3s(const fastgltf::Asset &asset, std::size_t accessor)
{
	std::vector<glm::vec3> values(asset.accessors[accessor].count);
	fastgltf::iterateAccessorWithIndex<glm::vec3>(
	    asset, asset.accessors[accessor], [&](glm::vec3 value, std::size_t at) { values[at] = value; });
	return values;
}


// A primitive's positions and normals with its targets' deltas added at these weights, the normals
// made unit again, as the deform pass applies them.
std::pair<std::vector<glm::vec3>, std::vector<glm::vec3>> Morphed(
    const fastgltf::Asset &asset, const fastgltf::Primitive &primitive,
    const std::vector<float> &weights)
{
	auto positions = Vec3s(asset, primitive.findAttribute("POSITION")->accessorIndex);
	auto normals = Vec3s(asset, primitive.findAttribute("NORMAL")->accessorIndex);
	for (std::size_t target = 0; target < primitive.targets.size(); ++target)
		for (const auto &attribute : primitive.targets[target])
		{
			if (attribute.name != "POSITION" && attribute.name != "NORMAL")
				continue;
			const auto deltas = Vec3s(asset, attribute.accessorIndex);
			auto &values = attribute.name == "POSITION" ? positions : normals;
			for (std::size_t vertex = 0; vertex < values.size(); ++vertex)
				values[vertex] += weights[target] * deltas[vertex];
		}
	for (glm::vec3 &normal : normals)
		normal = glm::normalize(normal);
	return {positions, normals};
}


std::size_t Triangles(
    const fastgltf::Asset &asset, const fastgltf::Mesh &mesh, const Geometry::MeshLevel &level)
{
	std::size_t count = 0;
	for (std::uint32_t index = 0; index < level.primitiveCount; ++index)
		count +=
		    asset.accessors[*mesh.primitives[level.firstPrimitive + index].indicesAccessor].count / 3;
	return count;
}


std::vector<glm::vec3> Positions(const fastgltf::Asset &asset, const fastgltf::Primitive &primitive)
{
	const auto &accessor = asset.accessors[primitive.findAttribute("POSITION")->accessorIndex];
	std::vector<glm::vec3> positions(accessor.count);
	fastgltf::iterateAccessorWithIndex<glm::vec3>(
	    asset, accessor, [&](glm::vec3 position, std::size_t index) { positions[index] = position; });
	return positions;
}


// One triangle with a COLOR_0 and a WEIGHTS_0 of these values, a vertex each.
std::vector<std::byte> MakeTriangle(
    const std::vector<glm::vec4> &colours, const std::vector<glm::vec4> &weights)
{
	const std::vector<glm::vec3> positions{{0, 0, 0}, {1, 0, 0}, {0, 1, 0}};
	fastgltf::Asset asset;
	std::vector<std::byte> bytes;
	Append(bytes, positions);
	Append(bytes, colours);
	Append(bytes, weights);
	fastgltf::Buffer buffer{};
	buffer.byteLength = bytes.size();
	buffer.data = fastgltf::sources::Vector{std::move(bytes)};
	asset.buffers.push_back(std::move(buffer));
	const std::size_t sizes[] = {sizeof(glm::vec3) * 3, sizeof(glm::vec4) * 3, sizeof(glm::vec4) * 3};
	std::size_t offset = 0;
	for (std::size_t index = 0; index < 3; ++index)
	{
		fastgltf::BufferView view{};
		view.bufferIndex = 0;
		view.byteOffset = offset;
		view.byteLength = sizes[index];
		asset.bufferViews.push_back(std::move(view));
		offset += sizes[index];
		fastgltf::Accessor accessor{};
		accessor.bufferViewIndex = index;
		accessor.count = 3;
		accessor.type = index == 0 ? fastgltf::AccessorType::Vec3 : fastgltf::AccessorType::Vec4;
		accessor.componentType = fastgltf::ComponentType::Float;
		asset.accessors.push_back(std::move(accessor));
	}
	fastgltf::Primitive primitive{};
	primitive.attributes = {{"POSITION", 0}, {"COLOR_0", 1}, {"WEIGHTS_0", 2}};
	fastgltf::Mesh mesh{};
	mesh.name = "triangle";
	mesh.primitives.push_back(std::move(primitive));
	asset.meshes.push_back(std::move(mesh));
	fastgltf::Node node{};
	node.meshIndex = 0;
	asset.nodes.push_back(std::move(node));
	asset.scenes.push_back({{0}, "scene"});
	asset.defaultScene = 0;

	fastgltf::Exporter exporter;
	auto written = exporter.writeGltfBinary(asset);
	REQUIRE(written.error() == fastgltf::Error::None);
	return std::move(written.get().output);
}


// An attribute of the cooked triangle's first primitive, by the vertex's position, since the cook
// reorders vertices.
std::map<std::pair<float, float>, glm::vec4> ByPosition(
    const fastgltf::Asset &asset, const char *attribute)
{
	const auto &primitive = asset.meshes[0].primitives[0];
	const auto positions = Positions(asset, primitive);
	std::map<std::pair<float, float>, glm::vec4> values;
	fastgltf::iterateAccessorWithIndex<glm::vec4>(
	    asset, asset.accessors[primitive.findAttribute(attribute)->accessorIndex],
	    [&](glm::vec4 value, std::size_t index)
	    { values[{positions[index].x, positions[index].y}] = value; });
	return values;
}


// A .gltf of one triangle whose positions are in a file of their own at uri.
std::string TriangleWithBuffer(const std::string &uri)
{
	return R"({"asset":{"version":"2.0"},"buffers":[{"uri":")" + uri +
	       R"(","byteLength":36}],"bufferViews":[{"buffer":0,"byteLength":36}],)"
	       R"("accessors":[{"bufferView":0,"componentType":5126,"count":3,"type":"VEC3"}],)"
	       R"("meshes":[{"primitives":[{"attributes":{"POSITION":0}}]}],"nodes":[{"mesh":0}],)"
	       R"("scenes":[{"nodes":[0]}],"scene":0})";
}


std::span<const std::byte> AsBytes(const std::string &text)
{
	return std::as_bytes(std::span{text});
}


// A .gltf whose buffer 0 is three positions, (0, 0, 0), (1, 0, 0) and (0, 1, 0), embedded, with the
// rest of its buffers and the rest of the file after it.
std::string WithTriangleData(const std::string &rest)
{
	return R"({"asset":{"version":"2.0"},"buffers":[{"uri":"data:application/octet-stream;base64,)"
	       R"(AAAAAAAAAAAAAAAAAACAPwAAAAAAAAAAAAAAAAAAgD8AAAAA","byteLength":36})" +
	       rest + "}";
}


// One mesh node, its mesh one primitive of these attributes, and these mesh extras.
std::string OneMesh(const std::string &attributes, const std::string &extras = "{}")
{
	return R"("meshes":[{"primitives":[{"attributes":)" + attributes + R"(}],"extras":)" + extras +
	       R"(}],"nodes":[{"mesh":0}],"scenes":[{"nodes":[0]}],"scene":0)";
}


// The triangle, with these accessors on a view of all of buffer 0, and the rest of the file after.
std::string TriangleAccessors(const std::string &accessors, const std::string &rest)
{
	return WithTriangleData(
	    R"(],"bufferViews":[{"buffer":0,"byteLength":36}],"accessors":)" + accessors + "," + rest);
}


// The triangle's positions as one view compressed with these parameters, decoding into buffer 1.
std::string Compressed(
    const char *mode, std::size_t stride, std::size_t count, const char *offset = "0",
    const char *source = "0", const char *viewOffset = "0")
{
	return WithTriangleData(
	    R"(,{"byteLength":36}],"extensionsUsed":["EXT_meshopt_compression"],)"
	    R"("extensionsRequired":["EXT_meshopt_compression"],"bufferViews":[{"buffer":1,"byteOffset":)" +
	    std::string{viewOffset} + R"(,"byteLength":)" + std::to_string(stride * count) +
	    R"(,"extensions":{"EXT_meshopt_compression":{"buffer":)" + source + R"(,"byteOffset":)" +
	    offset + R"(,"byteLength":36,"byteStride":)" + std::to_string(stride) + R"(,"count":)" +
	    std::to_string(count) + R"(,"mode":")" + mode +
	    R"("}}}],"accessors":[{"bufferView":0,"componentType":5126,"count":3,"type":"VEC3"}],)" +
	    OneMesh(R"({"POSITION":0})"));
}


// A mesh of one set of vertices with no normals, a primitive for each list of triangles, named by
// this many nodes.
std::vector<std::byte> MakeParts(
    const std::vector<glm::vec3> &positions, const std::vector<std::vector<std::uint32_t>> &parts,
    std::size_t nodes = 1)
{
	fastgltf::Asset asset;
	std::vector<std::byte> bytes;
	Append(bytes, positions);
	asset.bufferViews.push_back({});
	asset.bufferViews[0].byteLength = bytes.size();
	asset.accessors.push_back({});
	asset.accessors[0].bufferViewIndex = 0;
	asset.accessors[0].count = positions.size();
	asset.accessors[0].type = fastgltf::AccessorType::Vec3;
	asset.accessors[0].componentType = fastgltf::ComponentType::Float;
	fastgltf::Mesh mesh{};
	for (const std::vector<std::uint32_t> &indices : parts)
	{
		fastgltf::BufferView view{};
		view.byteOffset = bytes.size();
		view.byteLength = indices.size() * sizeof(std::uint32_t);
		asset.bufferViews.push_back(std::move(view));
		Append(bytes, indices);
		fastgltf::Accessor accessor{};
		accessor.bufferViewIndex = asset.bufferViews.size() - 1;
		accessor.count = indices.size();
		accessor.type = fastgltf::AccessorType::Scalar;
		accessor.componentType = fastgltf::ComponentType::UnsignedInt;
		asset.accessors.push_back(std::move(accessor));
		fastgltf::Primitive primitive{};
		primitive.attributes = {{"POSITION", 0}};
		primitive.indicesAccessor = asset.accessors.size() - 1;
		mesh.primitives.push_back(std::move(primitive));
	}
	fastgltf::Buffer buffer{};
	buffer.byteLength = bytes.size();
	buffer.data = fastgltf::sources::Vector{std::move(bytes)};
	asset.buffers.push_back(std::move(buffer));
	asset.meshes.push_back(std::move(mesh));
	for (std::size_t index = 0; index < nodes; ++index)
	{
		fastgltf::Node node{};
		node.meshIndex = 0;
		asset.nodes.push_back(std::move(node));
	}
	asset.scenes.push_back({{0}, "scene"});
	asset.defaultScene = 0;

	fastgltf::Exporter exporter;
	auto written = exporter.writeGltfBinary(asset);
	REQUIRE(written.error() == fastgltf::Error::None);
	return std::move(written.get().output);
}


// A mesh of these triangles and no normals, its one set of vertices named by this many primitives,
// and the mesh by this many nodes.
std::vector<std::byte> MakeMesh(
    const std::vector<glm::vec3> &positions, const std::vector<std::uint32_t> &indices,
    std::size_t primitives = 1, std::size_t nodes = 1)
{
	return MakeParts(positions, std::vector(primitives, indices), nodes);
}


// A strip of triangles over this many vertices, each vertex used, with no normals.
std::vector<std::byte> MakeStrip(std::uint32_t vertexCount)
{
	std::vector<glm::vec3> positions;
	positions.reserve(vertexCount);
	for (std::uint32_t vertex = 0; vertex < vertexCount; ++vertex)
	{
		const std::uint32_t column = vertex / 2;
		positions.emplace_back(static_cast<float>(column), static_cast<float>(vertex % 2), 0.0f);
	}
	std::vector<std::uint32_t> indices;
	for (std::uint32_t first = 0; first + 2 < vertexCount; ++first)
		indices.insert(indices.end(), {first, first + 1, first + 2});
	return MakeMesh(positions, indices);
}


// A square grid of side by side vertices, two triangles a cell, gently bumped so the simplifier has
// something to keep and much to take away (share.py's), with no normals.
std::vector<std::byte> MakeGrid(std::uint32_t side, std::size_t primitives = 1, std::size_t nodes = 1)
{
	std::vector<glm::vec3> positions;
	for (std::uint32_t row = 0; row < side; ++row)
		for (std::uint32_t column = 0; column < side; ++column)
		{
			const auto x = static_cast<float>(column);
			const auto z = static_cast<float>(row);
			positions.emplace_back(x, 0.1f * std::sin(0.3f * x) * std::cos(0.3f * z), z);
		}
	std::vector<std::uint32_t> indices;
	for (std::uint32_t row = 0; row + 1 < side; ++row)
		for (std::uint32_t column = 0; column + 1 < side; ++column)
		{
			const std::uint32_t corner = (row * side) + column;
			indices.insert(
			    indices.end(),
			    {corner, corner + side, corner + 1, corner + 1, corner + side, corner + side + 1});
		}
	return MakeMesh(positions, indices, primitives, nodes);
}


// A GLB with one edit to its JSON chunk's text, from the first from to to, padded as the format
// requires.
std::vector<std::byte> EditJson(
    const std::vector<std::byte> &glb, const std::string &from, const std::string &to)
{
	std::uint32_t length{};
	std::memcpy(&length, glb.data() + 12, sizeof length);
	std::string json{reinterpret_cast<const char *>(glb.data() + 20), length};
	const auto found = json.find(from);
	REQUIRE(found != std::string::npos);
	json.replace(found, from.size(), to);
	json.resize((json.size() + 3) / 4 * 4, ' ');
	const auto jsonLength = static_cast<std::uint32_t>(json.size());
	const auto total = static_cast<std::uint32_t>(glb.size() - length + json.size());
	std::vector<std::byte> edited{glb.begin(), glb.begin() + 12};
	std::memcpy(edited.data() + 8, &total, sizeof total);
	const auto *pLength = reinterpret_cast<const std::byte *>(&jsonLength);
	edited.insert(edited.end(), pLength, pLength + sizeof jsonLength);
	edited.insert(edited.end(), glb.begin() + 16, glb.begin() + 20);
	const auto *pJson = reinterpret_cast<const std::byte *>(json.data());
	edited.insert(edited.end(), pJson, pJson + json.size());
	edited.insert(edited.end(), glb.begin() + 20 + length, glb.end());
	return edited;
}


std::pair<glm::vec3, glm::vec3> Extent(const std::vector<glm::vec3> &positions)
{
	glm::vec3 low{1e9f}, high{-1e9f};
	for (const glm::vec3 &position : positions)
	{
		low = glm::min(low, position);
		high = glm::max(high, position);
	}
	return {low, high};
}
} // namespace


TEST_CASE("A cooked mesh's levels have fewer triangles and errors that grow")
{
	const auto file = Cook(MakeRock(), "rock.glb");
	const auto &asset = file->Asset();
	const auto levels = file->Levels(0);
	REQUIRE(levels.size() >= 3);
	CHECK(levels.front().error == 0.0f);
	CHECK(Triangles(asset, asset.meshes[0], levels.front()) == 5120);
	for (std::size_t index = 1; index < levels.size(); ++index)
	{
		CHECK(levels[index].error > levels[index - 1].error);

		// Measured on this rock, up to three times what the simplifier reckons.
		CHECK(levels[index].stray > levels[index].error);
		CHECK(levels[index].stray < 5.0f * levels[index].error);
		CHECK(
		    Triangles(asset, asset.meshes[0], levels[index]) <
		    Triangles(asset, asset.meshes[0], levels[index - 1]));
	}

	// The default is five percent of the extent, about 0.1 m on a rock 2 m across.
	CHECK(levels.back().error < 0.11f);
	CHECK(file->CookKey() == "key-1");

	// Rays are traced against the coarsest level within the setting's share of the extent, about 2 m:
	// here one percent, 0.02 m. The default is too fine for any level of a rock but the finest.
	Geometry::LodSettings coarse;
	coarse.rayTracingError = 0.01f;
	const auto source = Geometry::GltfFile::Parse(MakeRock(), "rock.glb");
	const std::uint32_t traced =
	    Geometry::GltfFile::Parse(Geometry::CookModel(*source, coarse, "key"), "rock.glb")
	        ->RayTracingLevel(0);
	REQUIRE(traced > 0);
	REQUIRE(traced < levels.size());
	CHECK(levels[traced].error < 0.025f);
	if (traced + 1 < levels.size())
		CHECK(levels[traced + 1].error > 0.015f);
	CHECK(file->RayTracingLevel(0) == 0);
	Geometry::LodSettings exact;
	exact.rayTracingError = 0.0f;
	const auto finest =
	    Geometry::GltfFile::Parse(Geometry::CookModel(*source, exact, "key"), "rock.glb");
	CHECK(finest->RayTracingLevel(0) == 0);
}


TEST_CASE("The cook gives the same bytes twice")
{
	const auto bytes = MakeRock();
	const auto source = Geometry::GltfFile::Parse(bytes, "rock.glb");
	CHECK(Geometry::CookModel(*source, {}, "key") == Geometry::CookModel(*source, {}, "key"));
	CHECK(Geometry::CookModel(*source, {}, "key") != Geometry::CookModel(*source, {}, "another key"));
}


TEST_CASE("A cooked mesh's tangents follow glTF's convention: V down the image, the bitangent up it")
{
	// A triangle in the XY plane facing +Z, U along +X and V (down the image) towards -Y, so the
	// image's up is +Y: the tangent is +X and the bitangent, cross(normal, tangent) * w, +Y for w = 1.
	// MikkTSpace on glTF's V as it is gives w = -1, its bitangent down the image, against glTF's normal
	// maps' green; Blender 5.2.3 exports a plane laid out so with w = 1 (measured 2026-12-02), as
	// three.js negates MikkTSpace's sign for glTF.
	const std::string text = std::string{R"({"asset": {"version": "2.0"}, "nodes": [{"mesh": 0}],
		"buffers": [{"byteLength": 96, "uri": "data:application/octet-stream;base64,)"} +
	                         "AAAAAAAAAAAAAAAAAACAPwAAAAAAAAAAAAAAAAAAgD8AAAAAAAAAAAAAAAAAAIA/"
	                         "AAAAAAAAAAAAAIA/AAAAAAAAAAAAAIA/AAAAAAAAgD8AAIA/AACAPwAAAAAAAAAA" +
	                         R"("}],
		"bufferViews": [{"buffer": 0, "byteLength": 96}],
		"accessors": [
			{"bufferView": 0, "componentType": 5126, "count": 3, "type": "VEC3"},
			{"bufferView": 0, "byteOffset": 36, "componentType": 5126, "count": 3, "type": "VEC3"},
			{"bufferView": 0, "byteOffset": 72, "componentType": 5126, "count": 3, "type": "VEC2"}],
		"meshes": [{"primitives": [{"attributes": {"POSITION": 0, "NORMAL": 1, "TEXCOORD_0": 2}}]}],
		"scenes": [{"nodes": [0]}], "scene": 0})";
	std::vector<std::byte> bytes(text.size());
	std::memcpy(bytes.data(), text.data(), text.size());
	const auto file = Cook(bytes, "tangent.gltf");
	const auto &cooked = file->Asset().meshes[0].primitives[0];
	const auto attribute = cooked.findAttribute("TANGENT");
	REQUIRE(attribute != cooked.attributes.end());
	std::size_t count = 0;
	fastgltf::iterateAccessor<glm::vec4>(
	    file->Asset(), file->Asset().accessors[attribute->accessorIndex],
	    [&](glm::vec4 tangent)
	    {
		    CHECK(tangent.x == doctest::Approx(1.0f).epsilon(0.001));
		    CHECK(tangent.y == doctest::Approx(0.0f).epsilon(0.001));
		    CHECK(tangent.w == 1.0f);
		    ++count;
	    });
	CHECK(count == 3);
}


TEST_CASE("A cooked mesh's tangents are made on the texture coordinate set its normal map reads")
{
	// The triangle above with a second set, U along +Y and V along +X, which its material's normal
	// map reads: the tangent is +Y, and the bitangent, against V, -X for w = 1.
	const std::string text = std::string{R"({"asset": {"version": "2.0"}, "nodes": [{"mesh": 0}],
		"buffers": [{"byteLength": 96, "uri": "data:application/octet-stream;base64,)"} +
	                         "AAAAAAAAAAAAAAAAAACAPwAAAAAAAAAAAAAAAAAAgD8AAAAAAAAAAAAAAAAAAIA/"
	                         "AAAAAAAAAAAAAIA/AAAAAAAAAAAAAIA/AAAAAAAAgD8AAIA/AACAPwAAAAAAAAAA" +
	                         R"("}, {"byteLength": 24,
			"uri": "data:application/octet-stream;base64,AAAAAAAAAAAAAAAAAACAPwAAgD8AAAAA"}],
		"bufferViews": [{"buffer": 0, "byteLength": 96}, {"buffer": 1, "byteLength": 24}],
		"accessors": [
			{"bufferView": 0, "componentType": 5126, "count": 3, "type": "VEC3"},
			{"bufferView": 0, "byteOffset": 36, "componentType": 5126, "count": 3, "type": "VEC3"},
			{"bufferView": 0, "byteOffset": 72, "componentType": 5126, "count": 3, "type": "VEC2"},
			{"bufferView": 1, "componentType": 5126, "count": 3, "type": "VEC2"}],
		"images": [{"uri": "data:image/png;base64,AAAA"}], "textures": [{"source": 0}],
		"materials": [{"name": "relief", "normalTexture": {"index": 0, "texCoord": 1}}],
		"meshes": [{"primitives": [{"attributes": {"POSITION": 0, "NORMAL": 1, "TEXCOORD_0": 2,
			"TEXCOORD_1": 3}, "material": 0}]}],
		"scenes": [{"nodes": [0]}], "scene": 0})";
	std::vector<std::byte> bytes(text.size());
	std::memcpy(bytes.data(), text.data(), text.size());
	const auto tangentOf = [](const std::vector<std::byte> &cooked)
	{
		const auto file = Geometry::GltfFile::Parse(cooked, "relief.gltf");
		const auto &primitive = file->Asset().meshes[0].primitives[0];
		const auto attribute = primitive.findAttribute("TANGENT");
		REQUIRE(attribute != primitive.attributes.end());
		std::vector<glm::vec4> tangents;
		fastgltf::iterateAccessor<glm::vec4>(
		    file->Asset(), file->Asset().accessors[attribute->accessorIndex],
		    [&](glm::vec4 tangent) { tangents.push_back(tangent); });
		REQUIRE(tangents.size() == 3);
		for (const glm::vec4 &tangent : tangents)
			CHECK(tangent == tangents.front());
		return tangents.front();
	};
	const auto source = Geometry::GltfFile::Parse(bytes, "relief.gltf");
	const Geometry::SetRoles roles{{"unique", "trim"}, {}, {}};
	const glm::vec4 byGltf = tangentOf(Geometry::CookModel(*source, {}, "key", {}, roles));
	CHECK(byGltf.x == doctest::Approx(0.0f).epsilon(0.001));
	CHECK(byGltf.y == doctest::Approx(1.0f).epsilon(0.001));
	CHECK(byGltf.w == 1.0f);

	// A library material's normal map reads its set by role, which stands over the glTF's.
	const auto withRole = [&](const char *role)
	{
		const Geometry::LibraryMaterial library{"materials/relief.material.yaml", {role}, {}, role};
		return tangentOf(Geometry::CookModel(*source, {}, "key", {}, roles, {&library, 1}));
	};
	CHECK(withRole("trim").y == doctest::Approx(1.0f).epsilon(0.001));
	const glm::vec4 byUnique = withRole("unique");
	CHECK(byUnique.x == doctest::Approx(1.0f).epsilon(0.001));
	CHECK(byUnique.w == 1.0f);
}


TEST_CASE("A cooked mesh keeps its finest surface, and gains normals and tangents")
{
	const auto bytes = MakeRock();
	const auto source = Geometry::GltfFile::Parse(bytes, "rock.glb");
	const auto file = Cook(bytes, "rock.glb");
	const auto &cooked = file->Asset().meshes[0].primitives[0];
	const auto [sourceLow, sourceHigh] =
	    Extent(Positions(source->Asset(), source->Asset().meshes[0].primitives[0]));
	const auto [low, high] = Extent(Positions(file->Asset(), cooked));
	CHECK(low == sourceLow);
	CHECK(high == sourceHigh);
	CHECK(cooked.findAttribute("NORMAL") != cooked.attributes.end());
	CHECK(cooked.findAttribute("TANGENT") != cooked.attributes.end());

	// Normals are stored in 16 bits and read back as unit vectors.
	const auto &normals = file->Asset().accessors[cooked.findAttribute("NORMAL")->accessorIndex];
	CHECK(normals.componentType == fastgltf::ComponentType::Short);
	fastgltf::iterateAccessor<glm::vec3>(
	    file->Asset(), normals,
	    [](glm::vec3 normal) { CHECK(glm::length(normal) == doctest::Approx(1.0f).epsilon(0.001)); });
}


TEST_CASE("A cooked model keeps its rig, clips and image")
{
	const auto bytes = ReadContent("models/arm.glb");
	const auto source = Geometry::GltfFile::Parse(bytes, "arm.glb");
	const auto file = Cook(bytes, "arm.glb");
	const auto &before = source->Asset();
	const auto &after = file->Asset();

	REQUIRE(after.nodes.size() == before.nodes.size());
	for (std::size_t index = 0; index < before.nodes.size(); ++index)
		CHECK(after.nodes[index].name == before.nodes[index].name);
	REQUIRE(after.skins.size() == 1);
	CHECK(after.skins[0].joints == before.skins[0].joints);
	const auto matrices = [](const fastgltf::Asset &asset)
	{
		std::vector<glm::mat4> read;
		fastgltf::iterateAccessor<glm::mat4>(
		    asset, asset.accessors[*asset.skins[0].inverseBindMatrices],
		    [&](const glm::mat4 &matrix) { read.push_back(matrix); });
		return read;
	};
	CHECK(matrices(after) == matrices(before));

	REQUIRE(after.animations.size() == 1);
	REQUIRE(after.animations[0].samplers.size() == before.animations[0].samplers.size());
	for (std::size_t index = 0; index < before.animations[0].samplers.size(); ++index)
	{
		const auto &beforeSampler = before.animations[0].samplers[index];
		const auto &afterSampler = after.animations[0].samplers[index];
		CHECK(afterSampler.interpolation == beforeSampler.interpolation);
		const auto values = [](const fastgltf::Asset &asset, std::size_t accessor)
		{
			std::vector<glm::vec4> read;
			const auto &readAccessor = asset.accessors[accessor];
			if (readAccessor.type == fastgltf::AccessorType::Vec4)
				fastgltf::iterateAccessor<glm::vec4>(
				    asset, readAccessor, [&](glm::vec4 value) { read.push_back(value); });
			else if (readAccessor.type == fastgltf::AccessorType::Vec3)
				fastgltf::iterateAccessor<glm::vec3>(
				    asset, readAccessor, [&](glm::vec3 value) { read.emplace_back(value, 0.0f); });
			else
				fastgltf::iterateAccessor<float>(
				    asset, readAccessor, [&](float value) { read.emplace_back(value); });
			return read;
		};
		CHECK(values(after, afterSampler.inputAccessor) == values(before, beforeSampler.inputAccessor));
		CHECK(
		    values(after, afterSampler.outputAccessor) == values(before, beforeSampler.outputAccessor));
	}

	const auto &primitive = after.meshes[0].primitives[0];
	CHECK(primitive.findAttribute("JOINTS_0") != primitive.attributes.end());
	CHECK(primitive.findAttribute("WEIGHTS_0") != primitive.attributes.end());
	REQUIRE(after.images.size() == 1);
	const auto image = [](const fastgltf::Asset &asset)
	{
		const auto &view = std::get<fastgltf::sources::BufferView>(asset.images[0].data);
		const auto bytes = fastgltf::DefaultBufferDataAdapter{}(asset, view.bufferViewIndex);
		return std::vector<std::byte>{bytes.begin(), bytes.end()};
	};
	CHECK(image(after) == image(before));
	CHECK(
	    std::get<fastgltf::sources::BufferView>(after.images[0].data).mimeType ==
	    fastgltf::MimeType::PNG);
}


TEST_CASE("A cooked mesh of several primitives has each, with its material, in every level")
{
	const auto file = Cook(ReadContent("models/crate.glb"), "crate.glb");
	const auto &mesh = file->Asset().meshes[0];
	for (const Geometry::MeshLevel &level : file->Levels(0))
	{
		REQUIRE(level.primitiveCount == 2);
		CHECK(mesh.primitives[level.firstPrimitive].materialIndex == 0u);
		CHECK(mesh.primitives[level.firstPrimitive + 1].materialIndex == 1u);
	}
}


namespace
{
// A grid of 24 by 24 vertices, its left half bumped and its right flat, and its two halves' triangles.
std::pair<std::vector<glm::vec3>, std::array<std::vector<std::uint32_t>, 2>> Halves()
{
	constexpr std::uint32_t side = 24;
	constexpr std::uint32_t middle = side / 2;
	std::vector<glm::vec3> positions;
	for (std::uint32_t row = 0; row < side; ++row)
		for (std::uint32_t column = 0; column < side; ++column)
		{
			const auto x = static_cast<float>(column);
			const auto z = static_cast<float>(row);
			const float y = column < middle ? 0.3f * std::sin(0.5f * x) * std::cos(0.5f * z) : 0.0f;
			positions.emplace_back(x, y, z);
		}
	std::array<std::vector<std::uint32_t>, 2> halves;
	for (std::uint32_t row = 0; row + 1 < side; ++row)
		for (std::uint32_t column = 0; column + 1 < side; ++column)
		{
			const std::uint32_t corner = (row * side) + column;
			halves[column < middle ? 0 : 1].insert(
			    halves[column < middle ? 0 : 1].end(),
			    {corner, corner + side, corner + 1, corner + 1, corner + side, corner + side + 1});
		}
	return {positions, halves};
}
} // namespace


TEST_CASE("Primitives that meet stay joined at every cooked level")
{
	// An edge only one triangle uses lies on the grid's outline; one inside it is a crack.
	const auto [positions, halves] = Halves();
	const auto file = Cook(MakeParts(positions, {halves[0], halves[1]}), "halves.glb");
	const fastgltf::Asset &asset = file->Asset();
	const fastgltf::Mesh &mesh = asset.meshes[0];
	REQUIRE(file->Levels(0).size() > 1);
	for (const Geometry::MeshLevel &level : file->Levels(0))
	{
		std::map<std::array<float, 6>, int> edges;
		for (std::uint32_t index = 0; index < level.primitiveCount; ++index)
		{
			const fastgltf::Primitive &primitive = mesh.primitives[level.firstPrimitive + index];
			const std::vector<glm::vec3> corners = Positions(asset, primitive);
			std::vector<std::uint32_t> indices;
			fastgltf::iterateAccessor<std::uint32_t>(
			    asset, asset.accessors[*primitive.indicesAccessor],
			    [&](std::uint32_t at) { indices.push_back(at); });
			for (std::size_t first = 0; first < indices.size(); first += 3)
				for (std::size_t side = 0; side < 3; ++side)
				{
					glm::vec3 a = corners[indices[first + side]];
					glm::vec3 b = corners[indices[first + ((side + 1) % 3)]];
					if (std::tie(b.x, b.z) < std::tie(a.x, a.z))
						std::swap(a, b);
					++edges[{a.x, a.y, a.z, b.x, b.y, b.z}];
				}
		}
		CAPTURE(level.firstPrimitive);
		for (const auto &[edge, uses] : edges)
		{
			const auto outline = [&](std::size_t axis, float at)
			{ return edge[axis] == at && edge[axis + 3] == at; };
			if (uses == 1)
				CHECK((outline(0, 0.0f) || outline(0, 23.0f) || outline(2, 0.0f) || outline(2, 23.0f)));
		}
	}
}


TEST_CASE("A cooked level's error is its primitives' largest, whatever their order")
{
	const auto [positions, halves] = Halves();
	const auto errors = [&](const std::vector<std::vector<std::uint32_t>> &parts)
	{
		const auto file = Cook(MakeParts(positions, parts), "halves.glb");
		std::vector<float> found;
		for (const Geometry::MeshLevel &level : file->Levels(0))
			found.push_back(level.error);
		return found;
	};
	const std::vector<float> curvedFirst = errors({halves[0], halves[1]});
	REQUIRE(curvedFirst.size() > 1);
	CHECK(curvedFirst.back() > 0.0f);
	CHECK(errors({halves[1], halves[0]}) == curvedFirst);
}


TEST_CASE("A file that was not cooked is one level of error 0, with no cook key")
{
	const auto file = Geometry::GltfFile::Parse(ReadContent("models/crate.glb"), "crate.glb");
	REQUIRE(file->Levels(0).size() == 1);
	CHECK(file->Levels(0).front().primitiveCount == 2);
	CHECK(file->Levels(0).front().error == 0.0f);
	CHECK(file->CookKey().empty());
}


TEST_CASE("The cook refuses what it cannot cook, naming the file")
{
	const auto bytes = MakeRock(false);
	const auto source = Geometry::GltfFile::Parse(bytes, "sceneless.glb");
	CHECK_THROWS_WITH_AS(
	    Geometry::CookModel(*source, {}, "key"), doctest::Contains("sceneless.glb"),
	    std::runtime_error);

	const auto rock = MakeRock();
	const auto withScene = Geometry::GltfFile::Parse(rock, "rock.glb");
	Geometry::LodSettings settings;
	settings.reduction = 1.0f;
	CHECK_THROWS_WITH_AS(
	    Geometry::CookModel(*withScene, settings, "key"), doctest::Contains("rock.glb"),
	    std::runtime_error);
}


TEST_CASE(
    "A colour outside [0, 1] is kept exactly as float, and a weight outside it is clamped, with a "
    "warning")
{
	const Test::LogCapture capture{{}, Core::Severity::Warning};
	const auto file = Cook(
	    MakeTriangle(
	        {{1.5f, -0.25f, 0.5f, 1.0f}, {0.0f, 1.0f, 2.0f, 1.0f}, {0.25f, 0.5f, 0.75f, 1.0f}},
	        {{1.25f, 0.0f, 0.0f, 0.0f}, {0.5f, 0.5f, 0.0f, 0.0f}, {1.0f, 0.0f, 0.0f, 0.0f}}),
	    "triangle.glb");
	std::vector<std::string> warnings;
	for (const Test::CapturedRecord &record : capture.Records())
		if (record.severity == Core::Severity::Warning)
			warnings.push_back(record.message);
	const auto &asset = file->Asset();
	const auto &primitive = asset.meshes[0].primitives[0];

	const auto &colourAccessor = asset.accessors[primitive.findAttribute("COLOR_0")->accessorIndex];
	CHECK(colourAccessor.componentType == fastgltf::ComponentType::Float);
	auto colours = ByPosition(asset, "COLOR_0");
	CHECK(colours[{0.0f, 0.0f}] == glm::vec4{1.5f, -0.25f, 0.5f, 1.0f});
	CHECK(colours[{1.0f, 0.0f}] == glm::vec4{0.0f, 1.0f, 2.0f, 1.0f});
	CHECK(colours[{0.0f, 1.0f}] == glm::vec4{0.25f, 0.5f, 0.75f, 1.0f});

	const auto &weightAccessor = asset.accessors[primitive.findAttribute("WEIGHTS_0")->accessorIndex];
	CHECK(weightAccessor.componentType == fastgltf::ComponentType::UnsignedShort);
	CHECK(weightAccessor.normalized);
	auto weights = ByPosition(asset, "WEIGHTS_0");
	CHECK(weights[{0.0f, 0.0f}].x == 1.0f);
	CHECK(weights[{1.0f, 0.0f}].x == doctest::Approx(0.5f).epsilon(0.0001));
	REQUIRE(warnings.size() == 1);
	CHECK(warnings[0].find("triangle.glb") != std::string::npos);
	CHECK(warnings[0].find("WEIGHTS_0") != std::string::npos);
}


TEST_CASE("Colours and weights within [0, 1] are stored in 16 bits normalised")
{
	const auto file = Cook(
	    MakeTriangle(
	        {{1.0f, 0.0f, 1.0f, 1.0f}, {0.0f, 1.0f, 0.5f, 1.0f}, {0.25f, 0.5f, 0.75f, 1.0f}},
	        {{1.0f, 0.0f, 0.0f, 0.0f}, {0.5f, 0.5f, 0.0f, 0.0f}, {1.0f, 0.0f, 0.0f, 0.0f}}),
	    "triangle.glb");
	const auto &asset = file->Asset();
	const auto &primitive = asset.meshes[0].primitives[0];
	for (const char *attribute : {"COLOR_0", "WEIGHTS_0"})
	{
		const auto &accessor = asset.accessors[primitive.findAttribute(attribute)->accessorIndex];
		CHECK(accessor.componentType == fastgltf::ComponentType::UnsignedShort);
		CHECK(accessor.normalized);
	}
	CHECK(ByPosition(asset, "COLOR_0")[{0.0f, 0.0f}] == glm::vec4{1.0f, 0.0f, 1.0f, 1.0f});
}


TEST_CASE("A cooked model given KTX 2 images names them through KHR_texture_basisu")
{
	const auto bytes = ReadContent("models/arm.glb");
	const auto source = Geometry::GltfFile::Parse(bytes, "arm.glb");
	const std::vector<std::vector<std::byte>> images{{std::byte{1}, std::byte{2}, std::byte{3}}};
	const auto cooked = Geometry::CookModel(*source, {}, "key", images);
	const auto file = Geometry::GltfFile::Parse(cooked, "arm.glb");
	const auto &asset = file->Asset();

	for (const auto *pList : {&asset.extensionsUsed, &asset.extensionsRequired})
		CHECK(std::ranges::find(*pList, "KHR_texture_basisu") != pList->end());
	REQUIRE(asset.textures.size() == source->Asset().textures.size());
	for (const auto &texture : asset.textures)
	{
		CHECK_FALSE(texture.imageIndex.has_value());
		CHECK(texture.basisuImageIndex.has_value());
	}
	const auto &view = std::get<fastgltf::sources::BufferView>(asset.images[0].data);
	CHECK(view.mimeType == fastgltf::MimeType::KTX2);
	const auto stored = fastgltf::DefaultBufferDataAdapter{}(asset, view.bufferViewIndex);
	CHECK(std::vector<std::byte>{stored.begin(), stored.end()} == images[0]);

	const std::vector<std::vector<std::byte>> tooMany(2);
	CHECK_THROWS_WITH_AS(
	    Geometry::CookModel(*source, {}, "key", tooMany), doctest::Contains("arm.glb"),
	    std::runtime_error);
}


TEST_CASE("A .gltf's buffer in a file of its own is read from its directory, and only from within it")
{
	const auto directory = std::filesystem::temp_directory_path() /
	                       ("jettison-geometry-buffers-" + std::to_string(getpid()));
	std::filesystem::remove_all(directory);
	std::filesystem::create_directories(directory / "inside");
	const std::vector<glm::vec3> positions{{0, 0, 0}, {1, 0, 0}, {0, 1, 0}};
	for (const auto &path : {directory / "inside" / "triangle.bin", directory / "outside.bin"})
	{
		std::ofstream stream{path, std::ios::binary};
		stream.write(reinterpret_cast<const char *>(positions.data()), sizeof(glm::vec3) * 3);
	}
	const std::string gltf = TriangleWithBuffer("triangle.bin");

	const auto file = Geometry::GltfFile::Parse(AsBytes(gltf), "triangle.gltf", directory / "inside");
	CHECK(Positions(file->Asset(), file->Asset().meshes[0].primitives[0]) == positions);

	CHECK_THROWS_WITH_AS(
	    Geometry::GltfFile::Parse(AsBytes(gltf), "triangle.gltf"), doctest::Contains("triangle.gltf"),
	    std::runtime_error);
	std::filesystem::create_symlink(directory / "outside.bin", directory / "inside" / "link.bin");
	for (const std::string &uri :
	     {std::string{"../outside.bin"}, (directory / "outside.bin").string(), std::string{"link.bin"}})
		CHECK_THROWS_WITH_AS(
		    Geometry::GltfFile::Parse(
		        AsBytes(TriangleWithBuffer(uri)), "escape.gltf", directory / "inside"),
		    doctest::Contains("outside its directory: escape.gltf"), std::runtime_error);
	CHECK_THROWS_WITH_AS(
	    Geometry::GltfFile::Parse(
	        AsBytes(TriangleWithBuffer("missing.bin")), "missing.gltf", directory / "inside"),
	    doctest::Contains("missing.gltf"), std::runtime_error);
	std::filesystem::remove_all(directory);
}


TEST_CASE(
    "A .gltf's buffer file is read only as far as its buffers declare, and they are held to 1 GiB")
{
	const auto directory = std::filesystem::temp_directory_path() /
	                       ("jettison-geometry-buffer-lengths-" + std::to_string(getpid()));
	std::filesystem::remove_all(directory);
	std::filesystem::create_directories(directory);
	std::vector<glm::vec3> positions{{0, 0, 0}, {1, 0, 0}, {0, 1, 0}};
	positions.resize(1000, glm::vec3{7.0f});
	{
		std::ofstream stream{directory / "long.bin", std::ios::binary};
		stream.write(
		    reinterpret_cast<const char *>(positions.data()),
		    static_cast<std::streamsize>(positions.size() * sizeof(glm::vec3)));
	}
	const auto withBuffers = [](const std::string &buffers)
	{
		return R"({"asset":{"version":"2.0"},"buffers":[)" + buffers +
		       R"(],"bufferViews":[{"buffer":0,"byteLength":36}],)"
		       R"("accessors":[{"bufferView":0,"componentType":5126,"count":3,"type":"VEC3"}],)" +
		       OneMesh(R"({"POSITION":0})") + "}";
	};

	// Two buffers naming one file of 12,000 bytes (uri.gltf's 16 named one of 64 MiB, each read whole).
	const auto file = Geometry::GltfFile::Parse(
	    AsBytes(
	        withBuffers(R"({"uri":"long.bin","byteLength":36},{"uri":"./long.bin","byteLength":24})")),
	    "long.gltf", directory);
	const auto &buffers = file->Asset().buffers;
	REQUIRE(buffers.size() == 2);
	for (std::size_t index = 0; index < 2; ++index)
	{
		const auto &bytes = std::get<fastgltf::sources::Vector>(buffers[index].data).bytes;
		REQUIRE(bytes.size() == buffers[index].byteLength);
		CHECK(std::memcmp(bytes.data(), positions.data(), bytes.size()) == 0);
	}
	CHECK(
	    Positions(file->Asset(), file->Asset().meshes[0].primitives[0]) ==
	    std::vector(positions.begin(), positions.begin() + 3));

	CHECK_THROWS_WITH_AS(
	    Geometry::GltfFile::Parse(
	        AsBytes(withBuffers(
	            R"({"uri":"long.bin","byteLength":600000000},)"
	            R"({"uri":"long.bin","byteLength":600000000})")),
	        "vast.gltf", directory),
	    doctest::Contains("buffer files are declared longer than 1073741824 bytes together: vast.gltf"),
	    std::runtime_error);
	CHECK_THROWS_WITH_AS(
	    Geometry::GltfFile::Parse(
	        AsBytes(withBuffers(R"({"uri":"long.bin","byteLength":12004})")), "short.gltf", directory),
	    doctest::Contains("shorter than the buffer: short.gltf"), std::runtime_error);
	std::filesystem::remove_all(directory);
}


TEST_CASE(
    "An accessor outside its view or buffer, or a primitive's attributes of two counts, is refused")
{
	constexpr const char *kPositions =
	    R"({"bufferView":0,"componentType":5126,"count":3,"type":"VEC3"})";
	const std::string twoPositions = R"({"bufferView":0,"componentType":5126,"count":2,"type":"VEC3"})";
	const std::string position = OneMesh(R"({"POSITION":0})");
	const std::pair<std::string, const char *> cases[] = {
	    // Normals past the positions' count, which a reader sized by POSITION wrote past.
	    {TriangleAccessors(
	         "[" + twoPositions + "," + kPositions + "]", OneMesh(R"({"POSITION":0,"NORMAL":1})")),
	     "different counts"},
	    {TriangleAccessors(
	         R"([{"bufferView":0,"componentType":5126,"count":4,"type":"VEC3"}])", position),
	     "outside its view or buffer"},
	    {TriangleAccessors(
	         R"([{"bufferView":0,"byteOffset":4,"componentType":5126,"count":3,"type":"VEC3"}])",
	         position),
	     "outside its view or buffer"},
	    {WithTriangleData(
	         R"(],"bufferViews":[{"buffer":0,"byteLength":48}],"accessors":[)" +
	         std::string{kPositions} + "]," + position),
	     "buffer view 0 lies outside its buffer"},
	    {TriangleAccessors(
	         R"([{"bufferView":0,"componentType":5126,"count":3,"type":"VEC3","sparse":{"count":1,)"
	         R"("indices":{"bufferView":0,"componentType":5125},"values":{"bufferView":0}}}])",
	         position),
	     "sparse"},
	    {TriangleAccessors(
	         "[" + std::string{kPositions} + "]", OneMesh(R"({"POSITION":0,"NORMAL":7})")),
	     "lacks"},
	    {TriangleAccessors(
	         "[" + std::string{kPositions} + "]",
	         OneMesh(R"({"POSITION":0})") + R"(,"skins":[{"joints":[0],"inverseBindMatrices":7}])"),
	     "lacks"},
	};
	for (const auto &[gltf, reason] : cases)
	{
		CAPTURE(gltf);
		CHECK_THROWS_WITH_AS(
		    Geometry::GltfFile::Parse(AsBytes(gltf), "bad.gltf"), doctest::Contains(reason),
		    std::runtime_error);
		CHECK_THROWS_WITH_AS(
		    Geometry::GltfFile::Parse(AsBytes(gltf), "bad.gltf"), doctest::Contains("bad.gltf"),
		    std::runtime_error);
	}
	CHECK(
	    Geometry::GltfFile::Parse(
	        AsBytes(TriangleAccessors("[" + std::string{kPositions} + "]", position)), "good.gltf"));
}


TEST_CASE(
    "A compressed view that breaks EXT_meshopt_compression, lies outside its buffers or is misaligned, "
    "is refused")
{
	const std::pair<std::string, const char *> cases[] = {
	    {Compressed("ATTRIBUTES", 3, 12), "breaks EXT_meshopt_compression"},
	    {Compressed("TRIANGLES", 2, 5), "breaks EXT_meshopt_compression"},
	    {Compressed("TRIANGLES", 3, 3), "breaks EXT_meshopt_compression"},
	    {Compressed("INDICES", 1, 36), "breaks EXT_meshopt_compression"},
	    // An offset that wraps past the end of memory to land within the buffer.
	    {Compressed("ATTRIBUTES", 4, 9, "18446744073709551600"), "out of its buffers' range"},
	    // More than the codec decodes 36 bytes to: 1,024 bytes each for attributes, and 37 bytes
	    // needed for 20 triangles, or for 32 indices.
	    {Compressed("ATTRIBUTES", 4, 9217), "claims more than meshoptimizer's codec decodes"},
	    {Compressed("ATTRIBUTES", 4, 67108864), "claims more than meshoptimizer's codec decodes"},
	    {Compressed("TRIANGLES", 2, 60), "claims more than meshoptimizer's codec decodes"},
	    {Compressed("INDICES", 4, 32), "claims more than meshoptimizer's codec decodes"},
	    // Views at offsets their numbers are misaligned at, the first found by the gltf fuzz target.
	    {Compressed("TRIANGLES", 2, 3, "0", "0", "1"), "not a multiple of its numbers' alignment"},
	    {Compressed("INDICES", 4, 3, "0", "0", "2"), "not a multiple of its numbers' alignment"},
	    {Compressed("ATTRIBUTES", 4, 3, "0", "0", "2"), "not a multiple of its numbers' alignment"},
	};
	for (const auto &[gltf, reason] : cases)
	{
		CAPTURE(gltf);
		CHECK_THROWS_WITH_AS(
		    Geometry::GltfFile::Parse(AsBytes(gltf), "compressed.gltf"), doctest::Contains(reason),
		    std::runtime_error);
	}
}


TEST_CASE(
    "Levels that are empty, whose finest error is not 0, or whose errors are negative, past a float or "
    "shrinking, are refused")
{
	constexpr const char *kPositions =
	    R"([{"bufferView":0,"componentType":5126,"count":3,"type":"VEC3"}])";
	for (const char *levels : {"[]", R"([{"primitives":1,"error":1}])"})
	{
		CAPTURE(levels);
		const std::string gltf = TriangleAccessors(
		    kPositions,
		    OneMesh(R"({"POSITION":0})", std::string{R"({"jettison":{"levels":)"} + levels + "}}"));
		CHECK_THROWS_WITH_AS(
		    Geometry::GltfFile::Parse(AsBytes(gltf), "levels.gltf"),
		    doctest::Contains("extras are malformed: levels.gltf"), std::runtime_error);
	}

	const auto twoLevels = [&](const char *finest, const char *second, const char *end = "}]}")
	{
		return TriangleAccessors(
		    kPositions,
		    std::string{
		        R"("meshes":[{"primitives":[{"attributes":{"POSITION":0}},{"attributes":{"POSITION":0}}],)"} +
		        R"("extras":{"jettison":{"levels":[{"primitives":1,"error":)" + finest +
		        R"(},{"primitives":1,"error":)" + second + end +
		        R"(}}],"nodes":[{"mesh":0}],"scenes":[{"nodes":[0]}],"scene":0)");
	};

	// The finest level's error, which the format makes 0, given as 1 to both (finest-error.gltf).
	for (const auto &[finest, second] : {std::pair{"1", "1"}, {"0", "-0.25"}, {"0", "1e300"}})
	{
		CAPTURE(finest);
		CAPTURE(second);
		CHECK_THROWS_WITH_AS(
		    Geometry::GltfFile::Parse(AsBytes(twoLevels(finest, second)), "levels.gltf"),
		    doctest::Contains("extras are malformed"), std::runtime_error);
	}
	const auto file = Geometry::GltfFile::Parse(AsBytes(twoLevels("0", "0.5")), "levels.gltf");
	REQUIRE(file->Levels(0).size() == 2);
	CHECK(file->Levels(0)[1].error == 0.5f);
	CHECK(file->RayTracingLevel(0) == 0);

	// How far a level strays, its error where that was not measured.
	CHECK(file->Levels(0)[1].stray == 0.5f);
	const auto strays =
	    Geometry::GltfFile::Parse(AsBytes(twoLevels("0", R"(0.5,"stray":1.5)")), "levels.gltf");
	CHECK(strays->Levels(0)[1].stray == 1.5f);
	for (const char *second : {R"(0.5,"stray":-1)", R"(0.5,"stray":"1")"})
		CHECK_THROWS_WITH_AS(
		    Geometry::GltfFile::Parse(AsBytes(twoLevels("0", second)), "levels.gltf"),
		    doctest::Contains("extras are malformed"), std::runtime_error);

	// The level rays are traced against is one of them.
	const auto traced = [&](const char *level)
	{ return twoLevels("0", (std::string{"0.5}],\"rayTracingLevel\":"} + level).c_str(), "}"); };
	CHECK(Geometry::GltfFile::Parse(AsBytes(traced("1")), "levels.gltf")->RayTracingLevel(0) == 1);
	for (const char *level : {"2", "-1", "0.5", "\"1\""})
	{
		CAPTURE(level);
		CHECK_THROWS_WITH_AS(
		    Geometry::GltfFile::Parse(AsBytes(traced(level)), "levels.gltf"),
		    doctest::Contains("extras are malformed"), std::runtime_error);
	}
}


TEST_CASE(
    "Sets in a mesh's extras that are not as the cook writes them, or not as many as the mesh has, are "
    "refused")
{
	constexpr const char *kPositions =
	    R"([{"bufferView":0,"componentType":5126,"count":3,"type":"VEC3"}])";
	const auto withSets = [&](const std::string &sets)
	{
		return TriangleAccessors(
		    kPositions, OneMesh(
		                    R"({"POSITION":0})",
		                    R"({"jettison":{"levels":[{"primitives":1,"error":0}],)" + sets + "}}"));
	};
	for (const char *sets :
	     {R"("uvSets":[{"role":"unique","offset":[0,0,0],"scale":[1,1]}])",
	      R"("uvSets":[{"role":"unique","offset":[0,0],"scale":[1,"x"]}])",
	      R"("uvSets":[{"role":3,"offset":[0,0],"scale":[1,1]}])",
	      R"("uvSets":[{"role":"unique","offset":[0,0],"scale":[1,1e300]}])", R"("uvSets":{})",
	      R"("colorSets":["a","b","c","d","e","f","g","h","i"])", R"("colorSets":[1])"})
	{
		CAPTURE(sets);
		CHECK_THROWS_WITH_AS(
		    Geometry::GltfFile::Parse(AsBytes(withSets(sets)), "sets.gltf"),
		    doctest::Contains("extras are malformed: sets.gltf"), std::runtime_error);
	}
	CHECK_THROWS_WITH_AS(
	    Geometry::GltfFile::Parse(
	        AsBytes(withSets(R"("uvSets":[{"role":"unique","offset":[0,0],"scale":[1,1]}])")),
	        "sets.gltf"),
	    doctest::Contains("name 1 texture coordinate sets for mesh 0, which has 0: sets.gltf"),
	    std::runtime_error);
	const auto none =
	    Geometry::GltfFile::Parse(AsBytes(withSets(R"("uvSets":[],"colorSets":[])")), "sets.gltf");
	CHECK(none->Sets(0).texCoords.empty());
	CHECK(none->Sets(0).colors.empty());
}


TEST_CASE(
    "A texture coordinate set is cooked to 16 bits over its own range, and read back within a step of "
    "it")
{
	// A tiling set, a dozen repeats across and three back the other way.
	const auto source = Geometry::GltfFile::Parse(MakeRock(true, {12.0f, -3.0f}), "tiled.glb");
	const auto cooked = Geometry::GltfFile::Parse(Geometry::CookModel(*source, {}, "key"), "tiled.glb");
	const auto &sets = cooked->Sets(0);
	REQUIRE(sets.texCoords.size() == 1);
	CHECK(sets.texCoords[0].role == Geometry::kDefaultTexCoordRole);
	CHECK(sets.colors.empty());

	const auto read = [](const fastgltf::Asset &asset, const fastgltf::Primitive &primitive)
	{
		const auto &accessor = asset.accessors[primitive.findAttribute("TEXCOORD_0")->accessorIndex];
		std::vector<glm::vec2> values(accessor.count);
		fastgltf::iterateAccessorWithIndex<glm::vec2>(
		    asset, accessor, [&](glm::vec2 value, std::size_t index) { values[index] = value; });
		return std::pair{accessor.componentType, values};
	};
	const auto &sourceAsset = source->Asset();
	const auto &sourcePrimitive = sourceAsset.meshes[0].primitives[0];
	const auto sourcePositions = Positions(sourceAsset, sourcePrimitive);
	const auto [sourceType, sourceValues] = read(sourceAsset, sourcePrimitive);
	std::map<std::tuple<float, float, float>, glm::vec2> byPosition;
	glm::vec2 low{FLT_MAX};
	glm::vec2 high{-FLT_MAX};
	for (std::size_t vertex = 0; vertex < sourcePositions.size(); ++vertex)
	{
		const glm::vec3 &position = sourcePositions[vertex];
		byPosition[{position.x, position.y, position.z}] = sourceValues[vertex];
		low = glm::min(low, sourceValues[vertex]);
		high = glm::max(high, sourceValues[vertex]);
	}
	const Geometry::TexCoordSet &set = sets.texCoords[0];
	CHECK(set.offset[0] == low.x);
	CHECK(set.offset[1] == low.y);
	CHECK(set.offset[0] + set.scale[0] == doctest::Approx(high.x));
	CHECK(set.offset[1] + set.scale[1] == doctest::Approx(high.y));
	CHECK(high.x - low.x > 11.0f);

	const auto &asset = cooked->Asset();
	const auto &primitive = asset.meshes[0].primitives[0];
	const auto [type, values] = read(asset, primitive);
	CHECK(type == fastgltf::ComponentType::UnsignedShort);
	const auto positions = Positions(asset, primitive);
	const glm::vec2 step = glm::vec2{set.scale[0], set.scale[1]} / 65535.0f;
	for (std::size_t vertex = 0; vertex < positions.size(); ++vertex)
	{
		const glm::vec3 &position = positions[vertex];
		const auto found = byPosition.find({position.x, position.y, position.z});
		REQUIRE(found != byPosition.end());
		const glm::vec2 back = glm::vec2{set.offset[0], set.offset[1]} +
		                       glm::vec2{set.scale[0], set.scale[1]} * values[vertex];
		CHECK(std::abs(back.x - found->second.x) <= step.x);
		CHECK(std::abs(back.y - found->second.y) <= step.y);
	}
}


TEST_CASE("A fallback buffer is made as long as its views reach, and one reaching too far is refused")
{
	const auto source = Geometry::GltfFile::Parse(MakeRock(), "rock.glb");
	const auto cooked = Geometry::CookModel(*source, {}, "key");
	const auto declared = [&](const std::vector<std::byte> &glb)
	{
		const auto file = Geometry::GltfFile::Parse(glb, "rock.glb");
		const auto &buffer = file->Asset().buffers[1];
		return std::get<fastgltf::sources::Vector>(buffer.data).bytes.size();
	};
	const std::size_t length = declared(cooked);
	const std::string fallback = R"({"fallback":true}},"byteLength":)";

	// A terabyte declared, which was allocated, and the views' reach made.
	const auto vast = EditJson(cooked, fallback + std::to_string(length), fallback + "1099511627776");
	CHECK(declared(vast) == length);

	// A view placed a terabyte in, within what the buffer declares: past the buffer's limit.
	const auto far = EditJson(
	    EditJson(cooked, fallback + std::to_string(length), fallback + "2199023255552"),
	    R"({"buffer":1,)", R"({"buffer":1,"byteOffset":1099511627776,)");
	CHECK_THROWS_WITH_AS(
	    Geometry::GltfFile::Parse(far, "far.glb"),
	    doctest::Contains("fallback buffers decode to more than 1073741824 bytes: far.glb"),
	    std::runtime_error);

	// Four fallbacks of four views at the view's limit, each naming the same stream (bomb.gltf, 2 KB,
	// once 16 bytes, now the 256 KiB the codec needs for the view): refused on the views alone, before
	// 4 GiB is allocated for them.
	std::string buffers =
	    R"("buffers":[{"byteLength":262146,"uri":"data:application/octet-stream;base64,)" +
	    std::string(349528, 'A') + R"("})";
	std::string views = R"("bufferViews":[)";
	for (int buffer = 1; buffer <= 4; ++buffer)
	{
		buffers +=
		    R"(,{"byteLength":1073741824,"extensions":{"EXT_meshopt_compression":{"fallback":true}}})";
		for (int view = 0; view < 4; ++view)
			views +=
			    std::string{buffer == 1 && view == 0 ? "" : ","} + R"({"buffer":)" +
			    std::to_string(buffer) + R"(,"byteOffset":)" + std::to_string(view * 268435456) +
			    R"(,"byteLength":268435456,"byteStride":4,"extensions":{"EXT_meshopt_compression":)"
			    R"({"buffer":0,"byteLength":262146,"byteStride":4,"count":67108864,)"
			    R"("mode":"ATTRIBUTES"}}})";
	}
	const std::string bomb =
	    R"({"asset":{"version":"2.0"},"extensionsUsed":["EXT_meshopt_compression"],)"
	    R"("extensionsRequired":["EXT_meshopt_compression"],"scenes":[{"nodes":[]}],)" +
	    buffers + "]," + views + "]}";
	CHECK_THROWS_WITH_AS(
	    Geometry::GltfFile::Parse(AsBytes(bomb), "bomb.gltf"),
	    doctest::Contains("fallback buffers decode to more than 1073741824 bytes: bomb.gltf"),
	    std::runtime_error);

	// A view that would decode to more than its limit.
	CHECK_THROWS_WITH_AS(
	    Geometry::GltfFile::Parse(AsBytes(Compressed("ATTRIBUTES", 256, 1048577)), "large.gltf"),
	    doctest::Contains("decodes to more than 268435456 bytes: large.gltf"), std::runtime_error);
}


TEST_CASE("An accessor of a type or component type its use does not allow is refused")
{
	constexpr const char *kPositions =
	    R"({"bufferView":0,"componentType":5126,"count":3,"type":"VEC3"})";
	const auto withSecond = [&](const std::string &second, const std::string &rest)
	{ return TriangleAccessors("[" + std::string{kPositions} + "," + second + "]", rest); };
	const std::string times = R"({"bufferView":0,"componentType":5126,"count":3,"type":"SCALAR"})";
	const auto clip = [](const char *path)
	{
		return OneMesh(R"({"POSITION":0})") +
		       R"(,"animations":[{"samplers":[{"input":1,"output":0}],)"
		       R"("channels":[{"sampler":0,"target":{"node":0,"path":")" +
		       std::string{path} + R"("}}]}])";
	};
	const std::pair<std::string, const char *> cases[] = {
	    // A heap overflow, and fastgltf's assertion, when position-vec2 and position-scalar-read were
	    // read as positions.
	    {TriangleAccessors(
	         R"([{"bufferView":0,"componentType":5126,"count":3,"type":"VEC2"}])",
	         OneMesh(R"({"POSITION":0})")),
	     "accessor 0 is not a type or component type glTF allows for POSITION"},
	    {TriangleAccessors(
	         R"([{"bufferView":0,"componentType":5126,"count":3,"type":"SCALAR"}])",
	         OneMesh(R"({"POSITION":0})")),
	     "allows for POSITION"},
	    {withSecond(
	         R"({"bufferView":0,"componentType":5121,"normalized":true,"count":3,"type":"VEC3"})",
	         OneMesh(R"({"POSITION":0,"NORMAL":1})")),
	     "allows for NORMAL"},
	    {withSecond(
	         R"({"bufferView":0,"componentType":5121,"normalized":true,"count":3,"type":"VEC4"})",
	         OneMesh(R"({"POSITION":0,"JOINTS_0":1})")),
	     "allows for JOINTS_0"},
	    {withSecond(
	         R"({"bufferView":0,"componentType":5126,"count":3,"type":"VEC3"})",
	         OneMesh(R"({"POSITION":0,"TEXCOORD_0":1})")),
	     "allows for TEXCOORD_0"},
	    {withSecond(
	         times, R"("meshes":[{"primitives":[{"attributes":{"POSITION":0},"indices":1}]}],)"
	                R"("nodes":[{"mesh":0}],"scenes":[{"nodes":[0]}],"scene":0)"),
	     "allows for indices"},
	    {withSecond(
	         R"({"bufferView":0,"componentType":5123,"normalized":true,"count":3,"type":"SCALAR"})",
	         R"("meshes":[{"primitives":[{"attributes":{"POSITION":0},"indices":1}]}],)"
	         R"("nodes":[{"mesh":0}],"scenes":[{"nodes":[0]}],"scene":0)"),
	     "allows for indices"},
	    {withSecond(
	         times,
	         OneMesh(R"({"POSITION":0})") + R"(,"skins":[{"joints":[0],"inverseBindMatrices":0}])"),
	     "allows for inverse-bind matrices"},
	    {withSecond(times, clip("rotation")), "allows for a clip's rotations"},
	    {withSecond(times, clip("weights")), "allows for a clip's weights"},
	    // A path glTF does not define, found by the gltf fuzz target, read as a scale of vec4s.
	    {withSecond(times, clip("rota&ion")), "has a channel of a path glTF does not define"},
	    {TriangleAccessors(
	         "[" + std::string{kPositions} + "]",
	         OneMesh(R"({"POSITION":0})") +
	             R"(,"animations":[{"samplers":[{"input":0,"output":0}],)"
	             R"("channels":[{"sampler":0,"target":{"node":0,"path":"translation"}}]}])"),
	     "allows for a clip's times"},
	};
	for (const auto &[gltf, reason] : cases)
	{
		CAPTURE(gltf);
		CHECK_THROWS_WITH_AS(
		    Geometry::GltfFile::Parse(AsBytes(gltf), "typed.gltf"),
		    doctest::Contains(std::string{reason} + ": typed.gltf"), std::runtime_error);
	}

	// Quantised positions, as KHR_mesh_quantization allows, an application's own attribute of any
	// type, and a clip's translations.
	for (const std::string &gltf :
	     {TriangleAccessors(
	          R"([{"bufferView":0,"componentType":5122,"normalized":true,"count":3,"type":"VEC3"}])",
	          OneMesh(R"({"POSITION":0})")),
	      withSecond(
	          R"({"bufferView":0,"componentType":5125,"count":3,"type":"SCALAR"})",
	          OneMesh(R"({"POSITION":0,"_HEAT":1})")),
	      withSecond(times, clip("translation"))})
	{
		CAPTURE(gltf);
		CHECK(Geometry::GltfFile::Parse(AsBytes(gltf), "typed.gltf"));
	}
}


TEST_CASE("An index naming what the file lacks, or nodes that are not trees, is refused")
{
	const std::string positions = R"([{"bufferView":0,"componentType":5126,"count":3,"type":"VEC3"}])";
	const std::string position = OneMesh(R"({"POSITION":0})");
	const auto withNodes = [&](const std::string &nodes)
	{
		return TriangleAccessors(
		    positions, R"("meshes":[{"primitives":[{"attributes":{"POSITION":0}}]}],"nodes":)" + nodes +
		                   R"(,"scenes":[{"nodes":[0]}],"scene":0)");
	};
	const std::pair<std::string, const char *> cases[] = {
	    // A read through a wild pointer when image-view's image was read.
	    {TriangleAccessors(
	         positions, position + R"(,"images":[{"bufferView":999,"mimeType":"image/png"}])"),
	     "image 0 names buffer view 999"},
	    {WithTriangleData(
	         R"(],"bufferViews":[{"buffer":5,"byteLength":36}],"accessors":)" + positions + "," +
	         position),
	     "buffer view 0 names buffer 5"},
	    // A compressed view's source out of range (badbuf.gltf), once a std::out_of_range naming no
	    // file.
	    {Compressed("ATTRIBUTES", 4, 9, "0", "7"), "buffer view 0 names buffer 7"},
	    {TriangleAccessors(
	         R"([{"bufferView":4,"componentType":5126,"count":3,"type":"VEC3"}])", position),
	     "accessor 0 names buffer view 4"},
	    {TriangleAccessors(positions, position + R"(,"textures":[{"source":3}])"),
	     "texture 0 names image 3"},
	    {TriangleAccessors(
	         positions,
	         position + R"(,"textures":[{"extensions":{"KHR_texture_basisu":{"source":3}}}])"),
	     "texture 0 names image 3"},
	    {TriangleAccessors(
	         positions,
	         position + R"(,"images":[{"uri":"a.png"}],"textures":[{"source":0,"sampler":2}])"),
	     "texture 0 names sampler 2"},
	    {TriangleAccessors(
	         positions,
	         position + R"(,"materials":[{"pbrMetallicRoughness":{"baseColorTexture":{"index":3}}}])"),
	     "material 0 names texture 3"},
	    {TriangleAccessors(positions, position + R"(,"materials":[{"emissiveTexture":{"index":3}}])"),
	     "material 0 names texture 3"},
	    {TriangleAccessors(
	         positions, R"("meshes":[{"primitives":[{"attributes":{"POSITION":0},"material":2}]}],)"
	                    R"("nodes":[{"mesh":0}],"scenes":[{"nodes":[0]}],"scene":0)"),
	     "mesh 0 names material 2"},
	    {withNodes(R"([{"mesh":3}])"), "node 0 names mesh 3"},
	    {withNodes(R"([{"mesh":0,"skin":3}])"), "node 0 names skin 3"},
	    {withNodes(R"([{"mesh":0,"camera":3}])"), "node 0 names camera 3"},
	    {withNodes(R"([{"mesh":0,"children":[3]}])"), "node 0 names node 3"},
	    {TriangleAccessors(positions, position + R"(,"skins":[{"joints":[3]}])"),
	     "skin 0 names node 3"},
	    {TriangleAccessors(positions, position + R"(,"skins":[{"joints":[0],"skeleton":3}])"),
	     "skin 0 names node 3"},
	    {TriangleAccessors(
	         positions, R"("meshes":[{"primitives":[{"attributes":{"POSITION":0}}]}],)"
	                    R"("nodes":[{"mesh":0}],"scenes":[{"nodes":[3]}],"scene":0)"),
	     "scene 0 names node 3"},
	    {TriangleAccessors(
	         positions, R"("meshes":[{"primitives":[{"attributes":{"POSITION":0}}]}],)"
	                    R"("nodes":[{"mesh":0}],"scenes":[{"nodes":[0]}],"scene":3)"),
	     "default scene is scene 3"},
	    {TriangleAccessors(
	         positions, position +
	                        R"(,"animations":[{"samplers":[{"input":0,"output":0}],)"
	                        R"("channels":[{"sampler":3,"target":{"node":0,"path":"scale"}}]}])"),
	     "animation 0 names sampler 3"},
	    {TriangleAccessors(
	         positions, position +
	                        R"(,"animations":[{"samplers":[{"input":0,"output":0}],)"
	                        R"("channels":[{"sampler":0,"target":{"node":3,"path":"scale"}}]}])"),
	     "animation 0 names node 3"},
	    {TriangleAccessors(
	         positions, position +
	                        R"(,"animations":[{"samplers":[{"input":0,"output":3}],)"
	                        R"("channels":[{"sampler":0,"target":{"node":0,"path":"scale"}}]}])"),
	     "animation 0 names accessor 3"},
	    {withNodes(R"([{"mesh":0,"children":[0]}])"), "a node that is its own ancestor"},
	    {withNodes(R"([{"mesh":0},{"children":[2]},{"children":[1]}])"),
	     "a node that is its own ancestor"},
	    {withNodes(R"([{"mesh":0,"children":[2]},{"children":[2]},{}])"), "node 2 has two parents"},
	};
	for (const auto &[gltf, reason] : cases)
	{
		CAPTURE(gltf);
		CHECK_THROWS_WITH_AS(
		    Geometry::GltfFile::Parse(AsBytes(gltf), "indexed.gltf"), doctest::Contains(reason),
		    std::runtime_error);
		CHECK_THROWS_WITH_AS(
		    Geometry::GltfFile::Parse(AsBytes(gltf), "indexed.gltf"), doctest::Contains("indexed.gltf"),
		    std::runtime_error);
	}
	CHECK(
	    Geometry::GltfFile::Parse(
	        AsBytes(withNodes(R"([{"children":[1,2]},{"mesh":0},{"children":[3]},{}])")),
	        "trees.gltf"));
}


TEST_CASE("An accessor with no view, all zeros, is refused, however few it reads as")
{
	// zeros.gltf's 22,369,620 positions, which the bake made into 2.8 GiB, and zero-accessor-huge's
	// count.
	for (const char *count : {"3", "22369620", "18446744073709551615"})
	{
		CAPTURE(count);
		const std::string gltf = TriangleAccessors(
		    std::string{R"([{"componentType":5126,"type":"VEC3","count":)"} + count + "}]",
		    OneMesh(R"({"POSITION":0})"));
		CHECK_THROWS_WITH_AS(
		    Geometry::GltfFile::Parse(AsBytes(gltf), "zeros.gltf"),
		    doctest::Contains("accessor 0 has no buffer view: zeros.gltf"), std::runtime_error);
	}
}


TEST_CASE("What a file's primitives give its readers is held to a view's worth, each read counted")
{
	// The counts alone are checked, before any reader's bytes, so none needs to hold what it claims.
	const auto file = [](const std::string &count, const std::string &meshes, const char *nodes,
	                     const std::string &indices = "3")
	{
		return TriangleAccessors(
		    R"([{"bufferView":0,"componentType":5126,"type":"VEC3","count":)" + count +
		        R"(},{"bufferView":0,"componentType":5125,"type":"SCALAR","count":)" + indices + "}]",
		    R"("meshes":[{"primitives":)" + meshes + R"(}],"nodes":)" + nodes +
		        R"(,"scenes":[{"nodes":[0]}],"scene":0)");
	};
	const std::string one = R"([{"attributes":{"POSITION":0}}])";
	const std::string two = R"([{"attributes":{"POSITION":0}},{"attributes":{"POSITION":0}}])";
	const std::string apart = R"([{"attributes":{"POSITION":0}},{"attributes":{"POSITION":1}}])";
	const std::string half = "11184811";

	// A clip of one sampler of a million keys, named by this many channels, each of which the rig
	// reader reads apart (anim.py's, 128 channels, made it take 2.5 GiB).
	const auto clip = [](int channels)
	{
		std::string named;
		for (int channel = 0; channel < channels; ++channel)
			named += std::string{channel == 0 ? "" : ","} +
			         R"({"sampler":0,"target":{"node":0,"path":"translation"}})";
		return TriangleAccessors(
		    R"([{"bufferView":0,"componentType":5126,"type":"VEC3","count":3},)"
		    R"({"bufferView":0,"componentType":5126,"type":"SCALAR","count":1000000},)"
		    R"({"bufferView":0,"componentType":5126,"type":"VEC3","count":1000000}])",
		    OneMesh(R"({"POSITION":0})") +
		        R"(,"animations":[{"samplers":[{"input":1,"output":2}],"channels":[)" + named + "]}]");
	};
	const std::pair<std::string, const char *> refused[] = {
	    // Two primitives naming two accessors, which every reader reads apart.
	    {file(half, apart, R"([{"mesh":0}])", half),
	     "primitives give its readers more than 22369621 vertices"},
	    // One mesh in two nodes, which the bake reads twice.
	    {file(half, one, R"([{"mesh":0,"children":[1]},{"mesh":0}])"),
	     "primitives give its readers more than 22369621 vertices"},
	    {file("22369622", one, R"([{"mesh":0}])"),
	     "primitives give its readers more than 22369621 vertices"},
	    {file("3", R"([{"attributes":{"POSITION":0},"indices":1}])", R"([{"mesh":0}])", "67108865"),
	     "primitives give its readers more than 67108864 indices"},
	    // A primitive with no indices is drawn by as many as its vertices.
	    {TriangleAccessors(
	         R"([{"bufferView":0,"componentType":5126,"type":"VEC3","count":22369618},)"
	         R"({"bufferView":0,"componentType":5125,"type":"SCALAR","count":44739247},)"
	         R"({"bufferView":0,"componentType":5126,"type":"VEC3","count":3}])",
	         R"("meshes":[{"primitives":[{"attributes":{"POSITION":0}},)"
	         R"({"attributes":{"POSITION":2},"indices":1}]}],"nodes":[{"mesh":0}],)"
	         R"("scenes":[{"nodes":[0]}],"scene":0)"),
	     "primitives give its readers more than 67108864 indices"},
	    {clip(9), "clips give its readers more than 16777216 keys"},
	};
	for (const auto &[gltf, reason] : refused)
	{
		CAPTURE(gltf.substr(0, 1000));
		CHECK_THROWS_WITH_AS(
		    Geometry::GltfFile::Parse(AsBytes(gltf), "reads.gltf"),
		    doctest::Contains(std::string{reason} + " together: reads.gltf"), std::runtime_error);
	}

	// Within the limits, it is the bounds that refuse these counts: two primitives naming one
	// accessor, as a cooked file's levels do (z2k2.gltf), are read once by the renderer and the bake.
	for (const std::string &gltf :
	     {file(half, one, R"([{"mesh":0}])"), file(half, two, R"([{"mesh":0}])"), clip(8)})
	{
		CAPTURE(gltf.substr(0, 1000));
		CHECK_THROWS_WITH_AS(
		    Geometry::GltfFile::Parse(AsBytes(gltf), "reads.gltf"),
		    doctest::Contains("outside its view or buffer"), std::runtime_error);
	}
}


TEST_CASE(
    "Indices are 16-bit up to 65,535 vertices, so none is 65535, which glTF forbids, and 32-bit past")
{
	Geometry::LodSettings settings;
	settings.maxLevels = 1;
	for (const auto &[vertices, type] :
	     {std::pair{65535u, fastgltf::ComponentType::UnsignedShort},
	      std::pair{65536u, fastgltf::ComponentType::UnsignedInt}})
	{
		CAPTURE(vertices);
		const auto file = Cook(MakeStrip(vertices), "strip.glb", settings);
		const auto &asset = file->Asset();
		const auto &primitive = asset.meshes[0].primitives[0];
		REQUIRE(asset.accessors[primitive.findAttribute("POSITION")->accessorIndex].count == vertices);
		const auto &indices = asset.accessors[*primitive.indicesAccessor];
		CHECK(indices.componentType == type);
		std::uint32_t largest = 0;
		fastgltf::iterateAccessor<std::uint32_t>(
		    asset, indices, [&](std::uint32_t index) { largest = std::max(largest, index); });
		CHECK(largest == vertices - 1);
	}
}


TEST_CASE("A cooked file is one the reader takes, its levels' vertices counted once, or it is refused")
{
	// Twelve levels at most, as levels.yaml gave the grid of 2,250,000 vertices that cooked to a file
	// the reader refused, its eleven levels each counting the grid's vertices (grid.py).
	Geometry::LodSettings settings;
	settings.maxLevels = 12;
	const auto cooked = Cook(MakeGrid(40), "grid.glb", settings);
	const auto &asset = cooked->Asset();
	const std::size_t levels = cooked->Levels(0).size();
	REQUIRE(levels >= 5);
	const auto &primitives = asset.meshes[0].primitives;
	const std::size_t vertices =
	    asset.accessors[primitives[0].findAttribute("POSITION")->accessorIndex].count;
	std::size_t indices = 0;
	for (const auto &primitive : primitives)
		indices += asset.accessors[*primitive.indicesAccessor].count;

	// As many nodes naming the mesh, each a read, as its levels' indices allow: its vertices are
	// within the limit counted once, and past it counted for every level.
	const std::size_t nodes = 67108864 / indices;
	REQUIRE(nodes * vertices <= 22369621);
	REQUIRE(nodes * vertices * levels > 22369621);
	CHECK(Cook(MakeGrid(40, 1, nodes), "grid.glb", settings)->Levels(0).size() == levels);

	// As many as the source's own indices allow, which its levels' pass: refused, naming the source.
	const auto bytes = MakeGrid(40, 1, 67108864 / (39 * 39 * 6));
	const auto source = Geometry::GltfFile::Parse(bytes, "past.glb");
	CHECK_THROWS_WITH_AS(
	    Geometry::CookModel(*source, settings, "key"), doctest::Contains("Cannot cook past.glb: "),
	    std::runtime_error);
	CHECK_THROWS_WITH_AS(
	    Geometry::CookModel(*source, settings, "key"), doctest::Contains("more than 67108864 indices"),
	    std::runtime_error);
}


TEST_CASE("Primitives that share their vertices are read once, but the cook reads them apart")
{
	// A thousand primitives with no indices naming one accessor of 22,401 vertices, all zero: within
	// the limit read once, and past it read apart, as the cook reads each.
	std::string primitives;
	for (int primitive = 0; primitive < 1000; ++primitive)
		primitives += std::string{primitive == 0 ? "" : ","} + R"({"attributes":{"POSITION":0}})";
	const std::string gltf =
	    R"({"asset":{"version":"2.0"},"buffers":[{"byteLength":268812,)"
	    R"("uri":"data:application/octet-stream;base64,)" +
	    std::string(358416, 'A') +
	    R"("}],"bufferViews":[{"buffer":0,"byteLength":268812}],)"
	    R"("accessors":[{"bufferView":0,"componentType":5126,"count":22401,"type":"VEC3"}],)"
	    R"("meshes":[{"primitives":[)" +
	    primitives + R"(]}],"nodes":[{"mesh":0}],"scenes":[{"nodes":[0]}],"scene":0})";
	const auto source = Geometry::GltfFile::Parse(AsBytes(gltf), "soup.gltf");
	CHECK_THROWS_WITH_AS(
	    Geometry::CookModel(*source, {}, "key"),
	    doctest::Contains(
	        "Cannot cook soup.gltf: its primitives' vertices and their targets' deltas are more than "
	        "22369621"),
	    std::runtime_error);
}


TEST_CASE("Primitives that share their vertices are given normals summed once over them all")
{
	// share.py's mesh, many primitives naming one grid's vertices and indices, with no normals: each
	// primitive summed all of them: 1,600 of share.py's took 22.9 s in a Debug build, and these 1,000
	// 2.3 s, 0.12 s summed once (measured 2026-11-28).
	Geometry::LodSettings settings;
	settings.maxLevels = 1;
	constexpr std::size_t kPrimitives = 1000;
	const auto one = Cook(MakeGrid(17), "one.glb", settings);
	const auto many = Cook(MakeGrid(17, kPrimitives), "many.glb", settings);
	const auto normals = [](const fastgltf::Asset &asset, const fastgltf::Primitive &primitive)
	{
		const auto &accessor = asset.accessors[primitive.findAttribute("NORMAL")->accessorIndex];
		std::vector<glm::vec3> read(accessor.count);
		fastgltf::iterateAccessorWithIndex<glm::vec3>(
		    asset, accessor, [&](glm::vec3 normal, std::size_t index) { read[index] = normal; });
		return read;
	};
	const auto expected = normals(one->Asset(), one->Asset().meshes[0].primitives[0]);
	const auto &primitives = many->Asset().meshes[0].primitives;
	REQUIRE(primitives.size() == kPrimitives);
	float farthest = 0.0f;
	for (const auto &primitive : primitives)
	{
		const auto read = normals(many->Asset(), primitive);
		REQUIRE(read.size() == expected.size());
		for (std::size_t vertex = 0; vertex < read.size(); ++vertex)
			farthest = std::max(farthest, glm::length(read[vertex] - expected[vertex]));
	}
	CHECK(farthest < 1e-4f);
}


TEST_CASE("Compressed views naming the same bytes of a stream are refused before any is decoded")
{
	// overlap.gltf: four views of 256 MiB in one fallback, each naming the same 256 KiB of stream,
	// which made the reader allocate 1 GiB before the stream failed to decode.
	std::string views;
	for (int view = 0; view < 4; ++view)
		views += std::string{view == 0 ? "" : ","} + R"({"buffer":1,"byteOffset":)" +
		         std::to_string(view * 268435456) +
		         R"(,"byteLength":268435456,"byteStride":4,"extensions":{"EXT_meshopt_compression":)"
		         R"({"buffer":0,"byteLength":262146,"byteStride":4,"count":67108864,)"
		         R"("mode":"ATTRIBUTES"}}})";
	const std::string overlap =
	    R"({"asset":{"version":"2.0"},"extensionsUsed":["EXT_meshopt_compression"],)"
	    R"("extensionsRequired":["EXT_meshopt_compression"],"scenes":[{"nodes":[]}],)"
	    R"("buffers":[{"byteLength":262146,"uri":"data:application/octet-stream;base64,)" +
	    std::string(349528, 'A') +
	    R"("},{"byteLength":1073741824,"extensions":{"EXT_meshopt_compression":{"fallback":true}}}],)"
	    R"("bufferViews":[)" +
	    views + "]}";
	CHECK_THROWS_WITH_AS(
	    Geometry::GltfFile::Parse(AsBytes(overlap), "overlap.gltf"),
	    doctest::Contains("name the same bytes of a stream, which the cook never writes: overlap.gltf"),
	    std::runtime_error);
}


namespace
{
// A cooked model's meshlet file, and each of its pages decoded.
struct Cut
{
	Geometry::MeshletFile file;
	std::vector<std::vector<std::byte>> pages;
};


Cut CookCut(
    const std::vector<std::byte> &bytes, const char *name,
    const Geometry::MeshletSettings &settings = {})
{
	const auto cooked = Cook(bytes, name);
	Cut cut{Geometry::CookMeshlets(*cooked, settings, "key-1"), {}};
	for (std::size_t page = 0; page < cut.file.pages.size(); ++page)
		cut.pages.push_back(Geometry::DecodeMeshletPage(cut.file, page, name));
	return cut;
}


using Triangle = std::array<glm::vec3, 3>;


// A meshlet's triangles, by the positions its page holds.
std::vector<Triangle> MeshletTriangles(
    const Cut &cut, const Geometry::MeshletPart &part, const Geometry::Meshlet &meshlet)
{
	const auto streams = std::span{cut.file.streams}.subspan(part.firstStream, part.streamCount);
	REQUIRE(streams.front().name == "POSITION");
	std::size_t streamBytes = 0;
	for (const auto &stream : streams)
		streamBytes += stream.stride;
	const auto &page = cut.pages[meshlet.page];
	const std::size_t vertices = cut.file.pages[meshlet.page].vertexCount;
	const auto position = [&](std::uint8_t local)
	{
		glm::vec3 value;
		std::memcpy(
		    &value, page.data() + (std::size_t{meshlet.firstVertex + local} * sizeof(glm::vec3)),
		    sizeof value);
		return value;
	};
	const std::byte *pTriangles =
	    page.data() + (streamBytes * vertices) + (std::size_t{meshlet.firstTriangle} * 3);
	std::vector<Triangle> triangles;
	for (std::uint32_t triangle = 0; triangle < meshlet.triangleCount; ++triangle)
	{
		const auto corner = [&](std::size_t at)
		{
			return position(
			    std::to_integer<std::uint8_t>(pTriangles[(std::size_t{triangle} * 3) + at]));
		};
		triangles.push_back({corner(0), corner(1), corner(2)});
	}
	return triangles;
}


// The triangles a part draws at an error threshold: each meshlet whose group's error is over it and
// whose refined group's is not.
std::vector<Triangle> TrianglesAt(const Cut &cut, const Geometry::MeshletPart &part, float threshold)
{
	std::vector<Triangle> triangles;
	for (std::uint32_t index = part.firstMeshlet; index < part.firstMeshlet + part.meshletCount;
	     ++index)
	{
		const Geometry::Meshlet &meshlet = cut.file.meshlets[index];
		const bool coarseEnough =
		    meshlet.refined == -1 ||
		    cut.file.groups[static_cast<std::size_t>(meshlet.refined)].bounds.error <= threshold;
		if (cut.file.groups[meshlet.group].bounds.error <= threshold || !coarseEnough)
			continue;
		const std::vector<Triangle> own = MeshletTriangles(cut, part, meshlet);
		triangles.insert(triangles.end(), own.begin(), own.end());
	}
	return triangles;
}


// Each edge, its ends welded by position, with the triangles that have it.
std::map<std::pair<std::array<float, 3>, std::array<float, 3>>, int> Edges(
    const std::vector<Triangle> &triangles)
{
	const auto key = [](glm::vec3 point) { return std::array{point.x, point.y, point.z}; };
	std::map<std::pair<std::array<float, 3>, std::array<float, 3>>, int> edges;
	for (const Triangle &triangle : triangles)
		for (std::size_t corner = 0; corner < 3; ++corner)
		{
			auto a = key(triangle[corner]);
			auto b = key(triangle[(corner + 1) % 3]);
			if (b < a)
				std::swap(a, b);
			++edges[{a, b}];
		}
	return edges;
}


// The thresholds at which a part's cut changes, and one past them all: every cut it has.
std::vector<float> Thresholds(const Geometry::MeshletFile &file, const Geometry::MeshletPart &part)
{
	std::set<float> errors{0.0f};
	for (std::uint32_t group = part.firstGroup; group < part.firstGroup + part.groupCount; ++group)
		if (file.groups[group].bounds.error < FLT_MAX)
			errors.insert(file.groups[group].bounds.error);
	errors.insert(*errors.rbegin() * 2.0f + 1.0f);
	return {errors.begin(), errors.end()};
}
} // namespace


TEST_CASE(
    "Every cut of a closed mesh's meshlet hierarchy is closed, and coarser as its threshold grows")
{
	const Cut cut = CookCut(MakeRock(), "rock.glb");
	REQUIRE(cut.file.parts.size() == 1);
	const auto &part = cut.file.parts.front();
	CHECK(part.depthCount > 1);
	const std::vector<float> thresholds = Thresholds(cut.file, part);
	REQUIRE(thresholds.size() > 2);
	std::size_t last = std::numeric_limits<std::size_t>::max();
	for (const float threshold : thresholds)
	{
		CAPTURE(threshold);
		const std::vector<Triangle> triangles = TrianglesAt(cut, part, threshold);
		REQUIRE_FALSE(triangles.empty());
		CHECK(triangles.size() <= last);
		last = triangles.size();
		for (const auto &[edge, count] : Edges(triangles))
			REQUIRE(count == 2);
	}
	CHECK(TrianglesAt(cut, part, 0.0f).size() == 5120);
	CHECK(last < 5120 / 4);
}


// Right in shape however far its triangles reach, so by shape alone the light of the fold ran out over
// the flat sides (J165).
TEST_CASE("A fold's light stays beside it, at every cooked level and every cut")
{
	constexpr std::uint32_t kSide = 65;
	constexpr float kFold = 32.0f;
	std::vector<glm::vec3> positions;
	std::vector<std::uint32_t> indices;
	for (std::uint32_t row = 0; row < kSide; ++row)
		for (std::uint32_t column = 0; column < kSide; ++column)
		{
			const auto x = static_cast<float>(column);
			positions.emplace_back(x, 0.9f * std::max(0.0f, x - kFold), static_cast<float>(row));
			if (row + 1 == kSide || column + 1 == kSide)
				continue;
			const std::uint32_t corner = (row * kSide) + column;
			indices.insert(
			    indices.end(),
			    {corner, corner + kSide, corner + 1, corner + 1, corner + kSide, corner + kSide + 1});
		}

	// How far a triangle with a corner on the fold, whose normal is neither side's, reaches from it.
	const auto reach = [](const std::vector<Triangle> &triangles)
	{
		float furthest = 0.0f;
		for (const Triangle &triangle : triangles)
			if (std::ranges::any_of(triangle, [](const glm::vec3 &at) { return at.x == kFold; }))
				for (const glm::vec3 &at : triangle)
					furthest = std::max(furthest, std::abs(at.x - kFold));
		return furthest;
	};

	const std::vector<std::byte> folded = MakeMesh(positions, indices);
	const auto file = Cook(folded, "fold.glb");
	const fastgltf::Asset &asset = file->Asset();
	REQUIRE(file->Levels(0).size() > 3);
	for (const Geometry::MeshLevel &level : file->Levels(0))
	{
		const fastgltf::Primitive &primitive = asset.meshes[0].primitives[level.firstPrimitive];
		const std::vector<glm::vec3> corners = Positions(asset, primitive);
		std::vector<glm::vec3> used;
		fastgltf::iterateAccessor<std::uint32_t>(
		    asset, asset.accessors[*primitive.indicesAccessor],
		    [&](std::uint32_t at) { used.push_back(corners[at]); });
		std::vector<Triangle> triangles;
		for (std::size_t first = 0; first < used.size(); first += 3)
			triangles.push_back({used[first], used[first + 1], used[first + 2]});
		CAPTURE(triangles.size());
		CHECK(reach(triangles) <= 2.0f);
	}

	const Cut cut = CookCut(folded, "fold.glb");
	const auto &part = cut.file.parts.front();
	std::size_t last = 0;
	for (const float threshold : Thresholds(cut.file, part))
	{
		CAPTURE(threshold);
		const std::vector<Triangle> triangles = TrianglesAt(cut, part, threshold);
		CHECK(reach(triangles) <= 2.0f);
		last = triangles.size();
	}
	CHECK(last < indices.size() / 3 / 16);
}


TEST_CASE("A crate of hard edges, which keep the simplifier from it, still has a coarser cut")
{
	const Cut cut = CookCut(ReadContent("models/crate.glb"), "crate.glb");
	std::size_t finest = 0;
	std::size_t coarsest = 0;
	for (const Geometry::MeshletPart &part : cut.file.parts)
	{
		finest += TrianglesAt(cut, part, 0.0f).size();
		coarsest += TrianglesAt(cut, part, Thresholds(cut.file, part).back()).size();
	}
	CHECK(coarsest < finest / 2);
}


TEST_CASE("Primitives that meet stay joined at every cut")
{
	// The halves meet at x zero, each with vertices of its own there; the right's are at negative zero,
	// as a mirrored half's are.
	constexpr std::uint32_t kSide = 48;
	constexpr std::uint32_t kJoin = kSide / 2;
	std::vector<glm::vec3> positions;
	for (const float join : {0.0f, -0.0f})
		for (std::uint32_t row = 0; row < kSide; ++row)
			for (std::uint32_t column = 0; column < kSide; ++column)
			{
				const float x =
				    column == kJoin ? join : static_cast<float>(column) - static_cast<float>(kJoin);
				const auto z = static_cast<float>(row);
				positions.emplace_back(x, 0.1f * std::sin(0.3f * x) * std::cos(0.3f * z), z);
			}
	std::vector<std::vector<std::uint32_t>> halves(2);
	for (std::uint32_t row = 0; row + 1 < kSide; ++row)
		for (std::uint32_t column = 0; column + 1 < kSide; ++column)
		{
			const std::uint32_t half = column < kJoin ? 0 : 1;
			const std::uint32_t corner = (half * kSide * kSide) + (row * kSide) + column;
			halves[half].insert(
			    halves[half].end(),
			    {corner, corner + kSide, corner + 1, corner + 1, corner + kSide, corner + kSide + 1});
		}
	const Cut cut = CookCut(MakeParts(positions, halves), "halves.glb");
	REQUIRE(cut.file.parts.size() == 2);

	// At every pair of cuts, an edge only one triangle has lies on the grid's outer border.
	const auto onBorder = [](const std::array<float, 3> &point)
	{
		constexpr auto kLeft = -static_cast<float>(kJoin);
		constexpr auto kLast = static_cast<float>(kSide - 1);
		return point[0] == kLeft || point[0] == kLeft + kLast || point[2] == 0.0f || point[2] == kLast;
	};
	for (const float left : Thresholds(cut.file, cut.file.parts[0]))
		for (const float right : Thresholds(cut.file, cut.file.parts[1]))
		{
			std::vector<Triangle> triangles = TrianglesAt(cut, cut.file.parts[0], left);
			const std::vector<Triangle> others = TrianglesAt(cut, cut.file.parts[1], right);
			triangles.insert(triangles.end(), others.begin(), others.end());
			for (const auto &[edge, count] : Edges(triangles))
			{
				CAPTURE(left);
				CAPTURE(right);
				REQUIRE(count <= 2);
				if (count == 1)
					REQUIRE((onBorder(edge.first) && onBorder(edge.second)));
			}
		}
}


TEST_CASE(
    "A meshlet's cone holds its triangles' normals, and culls it only where none faces the viewer")
{
	const Cut cut = CookCut(MakeRock(), "rock.glb");
	REQUIRE(cut.file.parts.size() == 1);
	const auto &part = cut.file.parts.front();
	std::size_t cullable = 0;
	for (const Geometry::Meshlet &meshlet : cut.file.meshlets)
	{
		CAPTURE(&meshlet - cut.file.meshlets.data());
		REQUIRE(meshlet.coneCutoff >= 0.0f);
		REQUIRE(meshlet.coneCutoff <= 1.0f);
		if (meshlet.coneCutoff == 1.0f)
			continue;
		++cullable;
		CHECK(glm::length(meshlet.coneAxis) == doctest::Approx(1.0f).epsilon(0.01));
		const float least = std::sqrt(1.0f - (meshlet.coneCutoff * meshlet.coneCutoff));
		const std::vector<Triangle> triangles = MeshletTriangles(cut, part, meshlet);

		// Viewers round the meshlet: where the rule culls it, every triangle shows its back.
		const glm::vec3 centre = meshlet.bounds.centre;
		const float distance = 4.0f * meshlet.bounds.radius + 1.0f;
		for (const glm::vec3 direction :
		     {-meshlet.coneAxis, meshlet.coneAxis, glm::vec3{1, 0, 0}, glm::vec3{0, 1, 0},
		      glm::vec3{0, 0, 1}, glm::normalize(glm::vec3{-1, -1, -1})})
		{
			const glm::vec3 viewer = centre + (direction * distance);
			const glm::vec3 toCentre = centre - viewer;
			const bool culled = glm::dot(toCentre, meshlet.coneAxis) >=
			                    (meshlet.coneCutoff * glm::length(toCentre)) + meshlet.bounds.radius;
			for (const Triangle &triangle : triangles)
			{
				const glm::vec3 normal =
				    glm::cross(triangle[1] - triangle[0], triangle[2] - triangle[0]);
				if (glm::length(normal) == 0.0f)
					continue;
				CHECK(glm::dot(glm::normalize(normal), meshlet.coneAxis) >= least - 1e-3f);
				if (culled)
					CHECK(glm::dot(normal, triangle[0] - viewer) >= 0.0f);
			}
		}

		// Seen from straight behind, a cone narrower than a hemisphere culls it.
		const glm::vec3 behind = centre - (meshlet.coneAxis * distance);
		if (meshlet.coneCutoff < 0.5f)
			CHECK(
			    glm::dot(centre - behind, meshlet.coneAxis) >=
			    (meshlet.coneCutoff * glm::length(centre - behind)) + meshlet.bounds.radius);
	}
	CHECK(cullable > cut.file.meshlets.size() / 2);
}


TEST_CASE("A meshlet hierarchy's errors never shrink towards its roots")
{
	const Cut cut = CookCut(MakeRock(), "rock.glb");
	const auto &file = cut.file;
	for (const Geometry::Meshlet &meshlet : file.meshlets)
	{
		const float own = file.groups[meshlet.group].bounds.error;
		if (meshlet.refined == -1)
		{
			CHECK(meshlet.bounds.error == 0.0f);
			continue;
		}
		const float refined = file.groups[static_cast<std::size_t>(meshlet.refined)].bounds.error;
		CHECK(meshlet.bounds.error == refined);
		CHECK(refined <= own);
		CHECK(
		    file.groups[static_cast<std::size_t>(meshlet.refined)].depth <
		    file.groups[meshlet.group].depth);
	}
	for (const Geometry::MeshletNode &node : file.nodes)
		for (std::uint32_t child = node.firstChild; child < node.firstChild + node.childCount; ++child)
		{
			CHECK(file.nodes[child].bounds.error <= node.bounds.error);
			CHECK(
			    glm::distance(file.nodes[child].bounds.centre, node.bounds.centre) +
			        file.nodes[child].bounds.radius <=
			    node.bounds.radius * 1.0001f + 1e-5f);
		}
}


TEST_CASE("A meshlet file round-trips, the same bytes every time")
{
	const auto cooked = Cook(MakeRock(), "rock.glb");
	const Geometry::MeshletFile file = Geometry::CookMeshlets(*cooked, {}, "key-1");
	const std::vector<std::byte> bytes = Geometry::WriteMeshletFile(file, "rock.meshlets");
	CHECK(Geometry::ReadMeshletFile(bytes, "rock.meshlets") == file);
	CHECK(
	    Geometry::WriteMeshletFile(Geometry::CookMeshlets(*cooked, {}, "key-1"), "rock.meshlets") ==
	    bytes);
	CHECK(file.cookKey == "key-1");

	// The pages hold every attribute the GLB stores, as it stores them.
	const auto &primitive = cooked->Asset().meshes[0].primitives[0];
	REQUIRE(file.streams.size() == primitive.attributes.size());
	for (std::size_t index = 0; index < file.streams.size(); ++index)
	{
		const auto &accessor = cooked->Asset().accessors[primitive.attributes[index].accessorIndex];
		CHECK(file.streams[index].name == primitive.attributes[index].name);
		CHECK(file.streams[index].componentType == static_cast<std::uint32_t>(accessor.componentType));
		CHECK(file.streams[index].normalized == accessor.normalized);
	}
}


namespace
{
// A crown of leaves a tenth of a metre long, each two folded triangles by itself, turned every way.
std::vector<std::byte> MakeLeaves()
{
	std::vector<glm::vec3> positions;
	std::vector<glm::vec2> texCoords;
	std::vector<std::uint32_t> indices;
	for (std::uint32_t leaf = 0; leaf < 4000; ++leaf)
	{
		const float turn = static_cast<float>(leaf) * 2.39996f;
		const float height = 1.0f - (2.0f * (static_cast<float>(leaf) + 0.5f) / 4000.0f);
		const float out = std::sqrt(1.0f - (height * height));
		const glm::vec3 way{out * std::cos(turn), height, out * std::sin(turn)};
		const glm::vec3 along = glm::normalize(glm::cross(way, glm::vec3{0.3f, 0.2f, 0.9f}));
		const glm::vec3 across = glm::cross(way, along);
		const glm::vec3 root = way * (1.0f + (0.5f * std::sin(static_cast<float>(leaf))));
		const auto first = static_cast<std::uint32_t>(positions.size());
		for (const glm::vec3 &corner :
		     {root, root + (along * 0.04f) + (across * 0.03f) + (way * 0.01f), root + (along * 0.1f),
		      root + (along * 0.04f) - (across * 0.03f) + (way * 0.01f)})
			positions.push_back(corner);
		for (const glm::vec2 &corner : {glm::vec2{0, 0.5f}, {0.4f, 1}, {1, 0.5f}, {0.4f, 0}})
			texCoords.push_back(corner);
		for (const std::uint32_t corner : {0u, 1u, 2u, 0u, 2u, 3u})
			indices.push_back(first + corner);
	}
	return MeshGlb(positions, texCoords, indices);
}


float AreaOf(const std::vector<Triangle> &triangles)
{
	float area = 0.0f;
	for (const Triangle &triangle : triangles)
		area += glm::length(glm::cross(triangle[1] - triangle[0], triangle[2] - triangle[0])) / 2.0f;
	return area;
}
} // namespace


TEST_CASE("Each meshlet size gives a hierarchy within its bounds")
{
	for (const auto &[vertices, triangles] :
	     {std::pair{64u, 124u}, std::pair{128u, 128u}, std::pair{128u, 256u}})
	{
		CAPTURE(vertices);
		const Cut cut = CookCut(MakeRock(), "rock.glb", {vertices, triangles});
		for (const Geometry::Meshlet &meshlet : cut.file.meshlets)
		{
			CHECK(meshlet.vertexCount <= vertices);
			CHECK(meshlet.triangleCount <= triangles);
		}
		CHECK(TrianglesAt(cut, cut.file.parts.front(), 0.0f).size() == 5120);
	}
}


TEST_CASE("Leaves cover as much at every cut, where a surface simplified so goes bare")
{
	const std::vector<std::byte> bytes = MakeLeaves();
	const Cut leaves = CookCut(bytes, "leaves.glb", {128, 128, true});
	const Geometry::MeshletPart &part = leaves.file.parts.front();
	const std::vector<Triangle> finest = TrianglesAt(leaves, part, 0.0f);
	REQUIRE(finest.size() == 8000);
	std::size_t coarsest = finest.size();
	for (const float threshold : Thresholds(leaves.file, part))
	{
		const std::vector<Triangle> triangles = TrianglesAt(leaves, part, threshold);
		coarsest = std::min(coarsest, triangles.size());
		CHECK(AreaOf(triangles) > 0.95f * AreaOf(finest));
	}
	CHECK(coarsest < finest.size() / 30);

	// What has moved out is within the sphere it is culled by.
	for (const Geometry::Meshlet &meshlet : leaves.file.meshlets)
		for (const Triangle &triangle : MeshletTriangles(leaves, part, meshlet))
			for (const glm::vec3 &corner : triangle)
				REQUIRE(
				    glm::distance(corner, meshlet.bounds.centre) <=
				    meshlet.bounds.radius * 1.0001f + 1e-5f);

	const Cut surface = CookCut(bytes, "leaves.glb");
	const Geometry::MeshletPart &bare = surface.file.parts.front();
	CHECK(
	    AreaOf(TrianglesAt(surface, bare, Thresholds(surface.file, bare).back())) <
	    0.1f * AreaOf(finest));
}


TEST_CASE("A skinned primitive has no meshlets")
{
	const auto cooked = Cook(ReadContent("models/arm.glb"), "arm.glb");
	CHECK(Geometry::CookMeshlets(*cooked, {}, "key").parts.empty());
}


TEST_CASE("A meshlet file that does not hold what it claims is refused, naming it")
{
	const auto cooked = Cook(MakeRock(), "rock.glb");
	const Geometry::MeshletFile file = Geometry::CookMeshlets(*cooked, {}, "key-1");
	const std::vector<std::byte> bytes = Geometry::WriteMeshletFile(file, "rock.meshlets");
	const auto refused = [](const Geometry::MeshletFile &edited, const char *what)
	{
		CAPTURE(what);
		CHECK_THROWS_WITH_AS(
		    Geometry::WriteMeshletFile(edited, "rock.meshlets"), doctest::Contains("rock.meshlets"),
		    std::runtime_error);
	};

	CHECK_THROWS_WITH_AS(
	    Geometry::ReadMeshletFile(std::span{bytes}.first(bytes.size() - 1), "rock.meshlets"),
	    doctest::Contains("rock.meshlets"), std::runtime_error);
	std::vector<std::byte> longer = bytes;
	longer.push_back(std::byte{0});
	CHECK_THROWS_AS(Geometry::ReadMeshletFile(longer, "rock.meshlets"), std::runtime_error);
	std::vector<std::byte> notOne = bytes;
	notOne[0] = std::byte{'X'};
	CHECK_THROWS_WITH_AS(
	    Geometry::ReadMeshletFile(notOne, "rock.meshlets"), doctest::Contains("not a meshlet file"),
	    std::runtime_error);
	CHECK_THROWS_AS(Geometry::CookMeshlets(*cooked, {2, 124}, "key"), std::runtime_error);
	CHECK_THROWS_AS(Geometry::CookMeshlets(*cooked, {64, 300}, "key"), std::runtime_error);

	auto edited = file;
	edited.meshlets.front().vertexCount = file.settings.maxVertices + 1;
	refused(edited, "a meshlet past its vertices");
	edited = file;
	edited.meshlets.back().refined = static_cast<std::int32_t>(file.groups.size());
	refused(edited, "a refined group past the groups");

	// A meshlet simplified from its own group, or from one no finer, is in no cut at any threshold.
	const auto linked = std::ranges::find_if(
	    file.meshlets, [](const Geometry::Meshlet &meshlet) { return meshlet.refined != -1; });
	REQUIRE(linked != file.meshlets.end());
	const auto linkedIndex = static_cast<std::size_t>(linked - file.meshlets.begin());
	edited = file;
	edited.meshlets[linkedIndex].refined = static_cast<std::int32_t>(linked->group);
	refused(edited, "a meshlet simplified from its own group");
	edited = file;
	edited.groups[static_cast<std::size_t>(linked->refined)].bounds.error =
	    file.groups[linked->group].bounds.error * 2.0f + 1.0f;
	refused(edited, "a meshlet simplified from a group of more error than its own");
	edited = file;
	edited.pages.back().size += 1;
	refused(edited, "a page past the page data");
	edited = file;
	edited.nodes.back().firstChild = 0;
	edited.nodes.back().childCount = 1;
	edited.nodes.back().group = -1;
	refused(edited, "a node whose child is a root");
	edited = file;
	edited.groups.front().bounds.error = std::nanf("");
	refused(edited, "an error that is not a number");
	edited = file;
	edited.streams.front().stride = 13;
	refused(edited, "a stride not of whole words");
	edited = file;
	edited.parts.front().pageCount -= 1;
	refused(edited, "meshlets on no page");
	edited = file;
	edited.meshlets.front().coneCutoff = std::nanf("");
	refused(edited, "a cone's cutoff that is not a number");
	edited = file;
	edited.meshlets.front().coneAxis.y = 1.5f;
	refused(edited, "a cone's axis past a unit's");

	// A page's bytes that decode to a triangle past its meshlet's vertices.
	edited = file;
	const auto &page = edited.pages.front();
	for (std::size_t offset = page.offset; offset < page.offset + page.size; ++offset)
		edited.pageData[offset] = std::byte{0xff};
	CHECK_THROWS_WITH_AS(
	    Geometry::DecodeMeshletPage(edited, 0, "rock.meshlets"), doctest::Contains("rock.meshlets"),
	    std::runtime_error);
}


TEST_CASE("A meshlet file's head is read from its first bytes, and refused where the file disagrees")
{
	const auto cooked = Cook(MakeRock(), "rock.glb");
	const Geometry::MeshletFile file = Geometry::CookMeshlets(*cooked, {}, "key-1");
	const std::vector<std::byte> bytes = Geometry::WriteMeshletFile(file, "rock.meshlets");
	const std::span<const std::byte> all{bytes};
	const std::uint64_t fileSize = bytes.size();
	const std::uint64_t headBytes = Geometry::ReadMeshletHeadSize(
	    all.first(Geometry::kMeshletPrefixBytes), fileSize, "rock.meshlets");
	CHECK(headBytes == fileSize - file.pageData.size());

	// The head holds all but the page data, which the file's size says is there.
	Geometry::MeshletFile headless = file;
	headless.pageData.clear();
	CHECK(Geometry::ReadMeshletHead(all.first(headBytes), fileSize, "rock.meshlets") == headless);

	const auto refused = [&](std::span<const std::byte> head, std::uint64_t size, const char *what)
	{
		CAPTURE(what);
		CHECK_THROWS_WITH_AS(
		    Geometry::ReadMeshletHead(head, size, "rock.meshlets"), doctest::Contains("rock.meshlets"),
		    std::runtime_error);
	};
	const auto withHeadBytes = [&](std::uint64_t declared)
	{
		std::vector<std::byte> edited = bytes;
		std::memcpy(edited.data() + 4, &declared, sizeof declared);
		return edited;
	};

	// A head length that is not where the head's records end, shorter, longer, or past the file.
	for (const std::uint64_t declared : {headBytes - 4, headBytes + 4, fileSize + 1})
	{
		CAPTURE(declared);
		const std::vector<std::byte> edited = withHeadBytes(declared);
		CHECK_THROWS_WITH_AS(
		    Geometry::ReadMeshletFile(edited, "rock.meshlets"), doctest::Contains("rock.meshlets"),
		    std::runtime_error);
		refused(
		    std::span{edited}.first(std::min(declared, fileSize)), fileSize, "a head length that lies");
	}
	const std::vector<std::byte> tiny = withHeadBytes(Geometry::kMeshletPrefixBytes - 1);
	CHECK_THROWS_AS(
	    Geometry::ReadMeshletHeadSize(
	        std::span{tiny}.first(Geometry::kMeshletPrefixBytes), fileSize, "rock.meshlets"),
	    std::runtime_error);

	// A page outside the page data the file holds, with an offset that would wrap a sum.
	std::vector<std::byte> farPage = bytes;
	const std::uint64_t wrapping = std::numeric_limits<std::uint64_t>::max() - 2;
	std::memcpy(
	    farPage.data() + headBytes - sizeof(std::uint64_t) - (6 * sizeof(std::uint32_t)), &wrapping,
	    sizeof wrapping);
	refused(std::span{farPage}.first(headBytes), fileSize, "a page past the page data");
	CHECK_THROWS_AS(Geometry::ReadMeshletFile(farPage, "rock.meshlets"), std::runtime_error);

	// A file cut short: in its head, and in its page data, which the head's page table reaches.
	CHECK_THROWS_AS(
	    Geometry::ReadMeshletHeadSize(all.first(headBytes - 1), headBytes - 1, "rock.meshlets"),
	    std::runtime_error);
	CHECK_THROWS_AS(
	    Geometry::ReadMeshletHeadSize(all.first(Geometry::kMeshletPrefixBytes - 1), 8, "rock.meshlets"),
	    std::runtime_error);
	refused(all.first(headBytes), fileSize - 1, "a file cut short in its pages");
	refused(all.first(headBytes), headBytes, "a file with no pages");
}


TEST_CASE(
    "A material whose texture reads a set its own primitive lacks is refused, whatever the mesh's "
    "other "
    "primitives have")
{
	// The first primitive has two sets; the second has none, and its material reads set 1.
	const std::string lacking =
	    R"({"asset": {"version": "2.0"}, "buffers": [{"byteLength": 96, )"
	    R"("uri": "data:application/octet-stream;base64,)"
	    R"(AAAAAAAAAAAAAAAAAACAPwAAAAAAAAAAAAAAAAAAgD8AAAAAAAAAQAAAAAAAAAAA)"
	    R"(AABAQAAAAAAAAAAAAAAAQAAAgD8AAAAAAACAPgAAgD4AAEA/AACAPgAAgD4AAEA/"}], )"
	    R"("bufferViews": [{"buffer": 0, "byteOffset": 0, "byteLength": 36}, {"buffer": 0, )"
	    R"("byteOffset": 36, "byteLength": 36}, {"buffer": 0, "byteOffset": 72, )"
	    R"("byteLength": 24}], "accessors": [{"bufferView": 0, "componentType": 5126, )"
	    R"("count": 3, "type": "VEC3"}, {"bufferView": 1, "componentType": 5126, "count": 3, )"
	    R"("type": "VEC3"}, {"bufferView": 2, "componentType": 5126, "count": 3, )"
	    R"("type": "VEC2"}], "meshes": [{"primitives": [{"attributes": {"POSITION": 0, )"
	    R"("TEXCOORD_0": 2, "TEXCOORD_1": 2}}, {"attributes": {"POSITION": 1}, )"
	    R"("material": 0}]}], "nodes": [{"mesh": 0}], "scenes": [{"nodes": [0]}], "scene": 0, )"
	    R"("materials": [{"pbrMetallicRoughness": {"baseColorTexture": {"index": 0, )"
	    R"("texCoord": 1}}}], "images": [{"uri": "unused.png"}], "textures": [{"source": 0}]})";
	const Geometry::SetRoles roles{{"unique", "trim"}, {}, "missing-material-set.gltf.yaml"};
	const auto source =
	    Geometry::GltfFile::Parse(std::as_bytes(std::span{lacking}), "missing-material-set.gltf");
	CHECK_THROWS_WITH_AS(
	    Geometry::CookModel(*source, {}, "key", {}, roles),
	    doctest::Contains("primitive 1 has no TEXCOORD_1 (uvSets in missing-material-set.gltf.yaml)"),
	    std::runtime_error);

	// On the primitive that has both sets, it is not refused for them.
	std::string having = lacking;
	const std::string from = R"({"attributes": {"POSITION": 1}, "material": 0})";
	REQUIRE(having.find(from) != std::string::npos);
	having.replace(having.find(from), from.size(), R"({"attributes": {"POSITION": 1}})");
	having.replace(having.find(R"("TEXCOORD_1": 2}})"), 17, R"("TEXCOORD_1": 2}, "material": 0})");
	const auto good = Geometry::GltfFile::Parse(std::as_bytes(std::span{having}), "having.gltf");
	CHECK_THROWS_WITH_AS(
	    Geometry::CookModel(*good, {}, "key", {}, roles), doctest::Contains("is not embedded"),
	    std::runtime_error);
}


TEST_CASE(
    "A cooked material's extras carry its library material, read back, and a library material on a "
    "primitive is held to the sets that primitive has")
{
	// The first primitive has two sets; the second has one, and both are on material 0.
	const std::string model =
	    R"({"asset": {"version": "2.0"}, "buffers": [{"byteLength": 96, )"
	    R"("uri": "data:application/octet-stream;base64,)"
	    R"(AAAAAAAAAAAAAAAAAACAPwAAAAAAAAAAAAAAAAAAgD8AAAAAAAAAQAAAAAAAAAAA)"
	    R"(AABAQAAAAAAAAAAAAAAAQAAAgD8AAAAAAACAPgAAgD4AAEA/AACAPgAAgD4AAEA/"}], )"
	    R"("bufferViews": [{"buffer": 0, "byteOffset": 0, "byteLength": 36}, {"buffer": 0, )"
	    R"("byteOffset": 36, "byteLength": 36}, {"buffer": 0, "byteOffset": 72, )"
	    R"("byteLength": 24}], "accessors": [{"bufferView": 0, "componentType": 5126, )"
	    R"("count": 3, "type": "VEC3"}, {"bufferView": 1, "componentType": 5126, "count": 3, )"
	    R"("type": "VEC3"}, {"bufferView": 2, "componentType": 5126, "count": 3, )"
	    R"("type": "VEC2"}], "meshes": [{"primitives": [{"attributes": {"POSITION": 0, )"
	    R"("TEXCOORD_0": 2, "TEXCOORD_1": 2}, "material": 0}, {"attributes": {"POSITION": 1, )"
	    R"("TEXCOORD_0": 2}, "material": 0}]}], "nodes": [{"mesh": 0}], "scenes": [{"nodes": [0]}], )"
	    R"("scene": 0, "materials": [{"name": "hull"}]})";
	const Geometry::SetRoles roles{{"unique", "trim"}, {}, "library.gltf.yaml"};
	const auto source = Geometry::GltfFile::Parse(std::as_bytes(std::span{model}), "library.gltf");
	CHECK(source->LibraryMaterial(0).empty());

	const std::vector<Geometry::LibraryMaterial> unique{{"materials/hull.material.yaml", {""}, "", {}}};
	const auto cooked = Geometry::CookModel(*source, {}, "key", {}, roles, unique);
	CHECK(
	    Geometry::GltfFile::Parse(cooked, "library.glb")->LibraryMaterial(0) ==
	    "materials/hull.material.yaml");

	const std::vector<Geometry::LibraryMaterial> trim{
	    {"materials/hull.material.yaml", {"trim"}, "", {}}};
	CHECK_THROWS_WITH_AS(
	    Geometry::CookModel(*source, {}, "key", {}, roles, trim),
	    doctest::Contains(
	        "library.gltf: library material materials/hull.material.yaml reads the texture coordinate "
	        "set 'trim', which mesh '' primitive 1 lacks (its sets' roles in library.gltf.yaml)"),
	    std::runtime_error);
	const std::vector<Geometry::LibraryMaterial> wear{{"materials/hull.material.yaml", {}, "wear", {}}};
	CHECK_THROWS_WITH_AS(
	    Geometry::CookModel(*source, {}, "key", {}, roles, wear),
	    doctest::Contains("reads the colour set 'wear', which mesh '' primitive 0 lacks"),
	    std::runtime_error);
	CHECK_THROWS_WITH_AS(
	    Geometry::CookModel(*source, {}, "key", {}, roles, std::vector<Geometry::LibraryMaterial>(2)),
	    doctest::Contains("it has 1 materials and was given 2 library materials"), std::runtime_error);
}


TEST_CASE("A material's cook extras that name no library material are refused as malformed")
{
	const auto parse = [](const std::string &extras)
	{
		const std::string model =
		    R"({"asset": {"version": "2.0"}, "materials": [{"name": "hull", "extras": )" + extras +
		    "}]}";
		return Geometry::GltfFile::Parse(std::as_bytes(std::span{model}), "extras.gltf");
	};
	CHECK(
	    parse(R"({"jettison": {"material": "materials/hull.material.yaml"}})")->LibraryMaterial(0) ==
	    "materials/hull.material.yaml");
	CHECK(parse(R"({"other": 1})")->LibraryMaterial(0).empty());
	for (const char *malformed :
	     {R"({"jettison": {}})", R"({"jettison": {"material": 3}})",
	      R"({"jettison": {"material": ""}})"})
		CHECK_THROWS_WITH_AS(
		    parse(malformed), doctest::Contains("cook extras are malformed: extras.gltf"),
		    std::runtime_error);
}


TEST_CASE("A texture's map word is the last of its name's, a detail layer's with detail- before it")
{
	CHECK(Geometry::MapWord("textures/props/crate/crate-sides-color.png") == "color");
	CHECK(Geometry::MapWord("hull-plating-a-detail-normal.png") == "detail-normal");
	CHECK(Geometry::MapWord("textures/trims/livery-mask-b.png") == "mask-b");
	CHECK(Geometry::MapWord("textures/ships/hauler-a/hauler-a-orm.ktx2") == "orm");
	CHECK(Geometry::MapWord("panel-color.linear.png") == "color");
	CHECK(Geometry::MapWord("detail-normal.png") == "normal");
	CHECK(!Geometry::MapWord("textures/panel.png"));
	CHECK(!Geometry::MapWord("textures/color.png"));
	CHECK(!Geometry::MapWord("textures/panel-albedo.png"));
	CHECK(!Geometry::MapWord("textures/panelcolor.png"));

	CHECK(Geometry::IsColourMap("color"));
	CHECK(Geometry::IsColourMap("emissive"));
	CHECK(!Geometry::IsColourMap("detail-color"));
	CHECK(!Geometry::IsColourMap("normal"));
	CHECK(!Geometry::IsColourMap("mask"));
}


TEST_CASE("A collision- node draws nothing once cooked, and a mesh only such nodes name is left out")
{
	const std::string text = TriangleAccessors(
	    R"([{"bufferView":0,"componentType":5126,"count":3,"type":"VEC3"}])",
	    R"("meshes":[{"primitives":[{"attributes":{"POSITION":0}}]},)"
	    R"({"primitives":[{"attributes":{"POSITION":0}}]},{"primitives":[{"attributes":{"POSITION":0}}]}],)"
	    R"("nodes":[{"name":"hull","mesh":0,"children":[1,2]},{"name":"collision-hull","mesh":1},)"
	    R"({"name":"collision-mesh-deck","mesh":0},{"name":"spare","mesh":2}],)"
	    R"("scenes":[{"nodes":[0,3]}],"scene":0)");
	const auto source = Geometry::GltfFile::Parse(AsBytes(text), "hull.gltf");
	const auto cooked = Geometry::GltfFile::Parse(Geometry::CookModel(*source, {}, "key"), "hull.glb");
	const fastgltf::Asset &asset = cooked->Asset();

	// The hull's mesh, drawn by a node beside the collision node that names it, and the spare node's.
	CHECK(asset.meshes.size() == 2);
	REQUIRE(asset.nodes.size() == 4);
	REQUIRE(asset.nodes[0].meshIndex.has_value());
	CHECK(*asset.nodes[0].meshIndex == 0);
	CHECK(asset.nodes[1].name == "collision-hull");
	CHECK(!asset.nodes[1].meshIndex.has_value());
	CHECK(!asset.nodes[2].meshIndex.has_value());
	REQUIRE(asset.nodes[3].meshIndex.has_value());
	CHECK(*asset.nodes[3].meshIndex == 1);
	CHECK(cooked->Levels(1).size() == 1);
}


TEST_CASE("Morph targets, sparse or dense, cook to every level and morph as the source's do")
{
	for (const bool sparse : {true, false})
	{
		CAPTURE(sparse);
		const auto bytes = MakeFace(sparse);
		const auto source = Geometry::GltfFile::Parse(bytes, "face.glb");
		CHECK(source->TargetNames(0) == std::vector<std::string>{"jawOpen", "eyeBlinkLeft"});
		const auto file = Cook(bytes, "face.glb");
		const fastgltf::Asset &cooked = file->Asset();
		CHECK(file->TargetNames(0) == source->TargetNames(0));
		const fastgltf::Mesh &mesh = cooked.meshes[0];
		CHECK(mesh.weights == decltype(mesh.weights){0.5f, 0.0f});

		// Every level reads the finest's targets, as it reads its vertices.
		REQUIRE(file->Levels(0).size() >= 1);
		CHECK(Geometry::FirstSharing(mesh) == std::vector<std::size_t>(mesh.primitives.size(), 0));
		const fastgltf::Primitive &finest = mesh.primitives[0];
		REQUIRE(finest.targets.size() == 2);

		// Written sparse where that is less to hold, whatever the source was: jawOpen, which moves
		// every vertex, dense; eyeBlinkLeft, which moves three of the 25, sparse, with no view below.
		const auto positionOf = [&](std::size_t target) -> const fastgltf::Accessor &
		{
			return cooked.accessors[std::ranges::find(
			                            finest.targets[target], "POSITION", &fastgltf::Attribute::name)
			                            ->accessorIndex];
		};
		CHECK(!positionOf(0).sparse);
		REQUIRE(positionOf(1).sparse);
		CHECK(positionOf(1).sparse->count == 3);
		CHECK(!positionOf(1).bufferViewIndex);

		// The cook made each target's tangents, stored as glTF allows a target's.
		for (const auto &target : finest.targets)
		{
			const auto tangent = std::ranges::find(target, "TANGENT", &fastgltf::Attribute::name);
			REQUIRE(tangent != target.end());
			CHECK(cooked.accessors[tangent->accessorIndex].type == fastgltf::AccessorType::Vec3);
		}
		const auto tangentDeltas = [&](std::size_t target)
		{
			return Vec3s(
			    cooked, std::ranges::find(finest.targets[target], "TANGENT", &fastgltf::Attribute::name)
			                ->accessorIndex);
		};

		// jawOpen moves the face along its normal, which turns no tangent; eyeBlinkLeft turns some.
		for (const glm::vec3 &delta : tangentDeltas(0))
			CHECK(glm::length(delta) < 1e-4f);
		const auto blink = tangentDeltas(1);
		CHECK(
		    std::ranges::any_of(
		        blink, [](const glm::vec3 &delta) { return glm::length(delta) > 1e-3f; }));

		// Weighed, a negative weight and one past 1 among them, the cooked face's vertices morph as
		// the source's do: positions exactly, normals within their 16 bits. The cook reorders the
		// vertices, so each is found by its rest position.
		for (const std::vector<float> &weights :
		     {std::vector<float>{0.7f, -0.4f}, std::vector<float>{1.5f, 1.0f}})
		{
			const auto [sourcePositions, sourceNormals] =
			    Morphed(source->Asset(), source->Asset().meshes[0].primitives[0], weights);
			const auto [positions, normals] = Morphed(cooked, finest, weights);
			const auto rest = Positions(cooked, finest);
			const auto sourceRest = Positions(source->Asset(), source->Asset().meshes[0].primitives[0]);
			REQUIRE(rest.size() == sourceRest.size());
			for (std::size_t vertex = 0; vertex < rest.size(); ++vertex)
			{
				const auto found = std::ranges::find(sourceRest, rest[vertex]);
				REQUIRE(found != sourceRest.end());
				const auto at = static_cast<std::size_t>(found - sourceRest.begin());
				CHECK(positions[vertex] == sourcePositions[at]);
				CHECK(glm::length(normals[vertex] - sourceNormals[at]) < 1e-3f);
			}
		}
	}
}


TEST_CASE("A mesh's targets' tangents are made through the parallel-for given, to the same bytes")
{
	const auto source = Geometry::GltfFile::Parse(MakeFace(true), "face.glb");

	// Each target on a thread of its own, the last started first, as a budget's threads may take them.
	std::size_t asked = 0;
	const Geometry::ParallelFor reversed =
	    [&](std::size_t count, const std::function<void(std::size_t index)> &body)
	{
		asked += count;
		std::vector<std::jthread> threads;
		for (std::size_t index = count; index-- > 0;)
			threads.emplace_back(body, index);
	};
	CHECK(
	    Geometry::CookModel(*source, {}, "key", {}, {}, {}, {}, reversed) ==
	    Geometry::CookModel(*source, {}, "key"));
	CHECK(asked == 2);
}


TEST_CASE("A mesh whose shapes move its vertices keeps its finest level alone")
{
	// The face's grid is flat, so the simplifier would take most of it, the vertices blinking with
	// it, as nothing measures the shapes' movement: it is drawn at its finest whatever the distance.
	const auto file = Cook(MakeFace(false), "face.glb");
	CHECK(file->Levels(0).size() == 1);

	// The same grid with no shapes is simplified as ever.
	CHECK(Cook(MakeGrid(5), "grid.glb")->Levels(0).size() > 1);
}


TEST_CASE("Morph targets that break glTF's rules are refused, naming the file")
{
	constexpr const char *kPositions =
	    R"({"bufferView":0,"componentType":5126,"count":3,"type":"VEC3"})";
	const auto sparse = [](const char *count, const char *indexType, const char *indexView = "0")
	{
		return std::string{R"({"componentType":5126,"count":3,"type":"VEC3","sparse":{"count":)"} +
		       count + R"(,"indices":{"bufferView":)" + indexView + R"(,"componentType":)" + indexType +
		       R"(},"values":{"bufferView":0}}})";
	};
	const auto file =
	    [&](const std::string &target, const std::string &meshExtras = "{}", const char *weights = "")
	{
		return WithTriangleData(
		    std::string{
		        R"(],"bufferViews":[{"buffer":0,"byteLength":36},{"buffer":0,"byteLength":4}],)"} +
		    R"("accessors":[)" + kPositions + "," + target +
		    R"(],"meshes":[{"primitives":[{"attributes":{"POSITION":0},"targets":[{"POSITION":1}]}],)" +
		    weights + R"("extras":)" + meshExtras +
		    R"(}],"nodes":[{"mesh":0}],"scenes":[{"nodes":[0]}],"scene":0)");
	};

	// A sparse target of one delta, its index a byte of zero, with no view under it: read, its target
	// named by number.
	const std::string valid = file(sparse("1", "5121"));
	const auto parsed = Geometry::GltfFile::Parse(AsBytes(valid), "morph.gltf");
	CHECK(parsed->TargetNames(0) == std::vector<std::string>{"0"});

	const std::pair<std::string, const char *> cases[] = {
	    // Sparse, but not a target's.
	    {WithTriangleData(
	         std::string{R"(],"bufferViews":[{"buffer":0,"byteLength":36}],"accessors":[)"} +
	         sparse("1", "5121") + "]," + OneMesh(R"({"POSITION":0})")),
	     "sparse and not a morph target's"},
	    // Indices of zero and zero, which do not rise.
	    {file(sparse("2", "5121")), "indices that do not rise within its count"},
	    // Three 32-bit indices from a view of 4 bytes.
	    {file(sparse("3", "5125", "1")), "indices or values outside their views"},
	    {file(sparse("1", "5126")), "indices of a type glTF does not allow"},
	    {file(sparse("4", "5121")), "no indices, or more than its count"},
	    // A target of two deltas for three vertices.
	    {file(R"({"bufferView":0,"componentType":5126,"count":2,"type":"VEC3"})"),
	     "of a count not its vertices'"},
	    {file(sparse("1", "5121"), "{}", R"("weights":[0.5,0.5],)"), "weights for mesh 0 number 2"},
	    {file(sparse("1", "5121"), R"({"targetNames":["jawOpen","jawLeft"]})"),
	     "name 2 morph targets for mesh 0"},
	    {file(sparse("1", "5121"), R"({"targetNames":[1]})"), "extras are malformed"},
	};
	for (const auto &[text, message] : cases)
	{
		CAPTURE(message);
		CHECK_THROWS_WITH_AS(
		    Geometry::GltfFile::Parse(AsBytes(text), "morph.gltf"),
		    doctest::Contains(std::string{message}), std::runtime_error);
	}
}


TEST_CASE(
    "Wrinkle regions are read from a mesh's extras and cooked, a region's own channel with no deltas")
{
	// A triangle of two targets: browInnerUp, its positions as deltas, and wrinkle.forehead, zeros with
	// no view.
	const auto model = [](const std::string &regions,
	                      const std::string &names = R"(["browInnerUp","wrinkle.forehead"])")
	{
		return TriangleAccessors(
		    R"([{"bufferView":0,"componentType":5126,"count":3,"type":"VEC3"},)"
		    R"({"componentType":5126,"count":3,"type":"VEC3"}])",
		    R"("meshes":[{"primitives":[{"attributes":{"POSITION":0},)"
		    R"("targets":[{"POSITION":0},{"POSITION":1}]}],"extras":{"targetNames":)" +
		        names + R"(,"wrinkleRegions":)" + regions +
		        R"(}}],"nodes":[{"mesh":0}],"scenes":[{"nodes":[0]}],"scene":0)");
	};
	// Two unnamed regions, mask channels no region uses, are no region named twice.
	const std::string text = model(
	    R"([{"name":"forehead","drivers":{"browInnerUp":0.5}},{"name":"","drivers":{}},)"
	    R"({"name":"crows","drivers":{}},{"name":"","drivers":{}}])");
	const auto source = Geometry::GltfFile::Parse(AsBytes(text), "wrinkles.gltf");
	const auto cooked =
	    Geometry::GltfFile::Parse(Geometry::CookModel(*source, {}, "key"), "wrinkles.glb");
	for (const auto *pFile : {source.get(), cooked.get()})
	{
		const auto &regions = pFile->WrinkleRegions(0);
		REQUIRE(regions.size() == 4);
		CHECK(regions[0].name == "forehead");
		REQUIRE(regions[0].drivers.size() == 1);
		CHECK(regions[0].drivers[0].shape == "browInnerUp");
		CHECK(regions[0].drivers[0].gain == 0.5f);
		CHECK(regions[1].name.empty());
		CHECK(regions[2].name == "crows");
		CHECK(regions[2].drivers.empty());
		CHECK(regions[3].name.empty());
	}
	CHECK(cooked->TargetNames(0) == source->TargetNames(0));

	// The region's own channel keeps its place among the targets and none of its deltas.
	const fastgltf::Asset &asset = cooked->Asset();
	const fastgltf::Primitive &finest = asset.meshes[0].primitives[0];
	REQUIRE(finest.targets.size() == 2);
	const fastgltf::Accessor &moving = asset.accessors[finest.targets[0][0].accessorIndex];
	CHECK((moving.bufferViewIndex.has_value() || moving.sparse.has_value()));
	REQUIRE(finest.targets[1].size() == 1);
	CHECK(finest.targets[1][0].name == "POSITION");
	CHECK(!asset.accessors[finest.targets[1][0].accessorIndex].bufferViewIndex.has_value());
	CHECK(Vec3s(asset, finest.targets[1][0].accessorIndex) == std::vector<glm::vec3>(3));

	// The most a mesh has, a MetaHuman's 44 and four more, are read; one more is refused.
	std::string most = "[";
	for (int region = 0; region < 48; ++region)
		most += std::format(R"({}{{"name":"r{}","drivers":{{}}}})", region == 0 ? "" : ",", region);
	CHECK(
	    Geometry::GltfFile::Parse(
	        AsBytes(model(most + "]", R"(["browInnerUp","wrinkle.r0"])")), "wrinkles.gltf")
	        ->WrinkleRegions(0)
	        .size() == 48);
	const std::pair<std::string, const char *> cases[] = {
	    {model(most + R"(,{"name":"r48","drivers":{}}])"), "extras are malformed"},
	    {model(R"([{"name":"forehead","drivers":{"browInnerUp":"high"}}])"), "extras are malformed"},
	    {model(R"([{"name":"forehead"}])"), "extras are malformed"},
	    {model(R"([{"name":"","drivers":{"browInnerUp":1}},{"name":"forehead","drivers":{}}])"),
	     "with no name and drivers"},
	    {model(R"([{"name":"forehead","drivers":{}},{"name":"forehead","drivers":{}}])"),
	     "named twice, 'forehead'"},
	    {model(R"([{"name":"forehead","drivers":{"jawOpen":1}}])"),
	     "'forehead' driven by 'jawOpen', which is not a shape of its"},
	    {model(R"([{"name":"forehead","drivers":{"wrinkle.forehead":1}}])"),
	     "driven by 'wrinkle.forehead', which is not a shape of its"},
	    {model(R"([{"name":"forehead","drivers":{"browInnerUp":1,"browInnerUp":2}}])"),
	     "'forehead' driven twice by 'browInnerUp'"},
	    {model(R"([{"name":"crows","drivers":{}}])"),
	     "channel 'wrinkle.forehead' for a region it lacks"},
	    // A view-less accessor that is no target's.
	    {TriangleAccessors(
	         R"([{"bufferView":0,"componentType":5126,"count":3,"type":"VEC3"},)"
	         R"({"componentType":5126,"count":3,"type":"VEC3"}])",
	         OneMesh(R"({"POSITION":0,"NORMAL":1})")),
	     "accessor 1 has no buffer view"},
	};
	for (const auto &[bad, message] : cases)
	{
		CAPTURE(message);
		CHECK_THROWS_WITH_AS(
		    Geometry::GltfFile::Parse(AsBytes(bad), "wrinkles.gltf"),
		    doctest::Contains(std::string{message}), std::runtime_error);
	}
}


TEST_CASE(
    "Pose drivers are read from a mesh's extras and cooked, and one malformed or singular refused")
{
	const auto model = [](const std::string &drivers)
	{
		return TriangleAccessors(
		    R"([{"bufferView":0,"componentType":5126,"count":3,"type":"VEC3"}])",
		    R"("meshes":[{"primitives":[{"attributes":{"POSITION":0},)"
		    R"("targets":[{"POSITION":0},{"POSITION":0},{"POSITION":0}]}],)"
		    R"("extras":{"targetNames":["bulge","crease","ctrl.jaw"],"poseDrivers":)" +
		        drivers +
		        R"(}}],"nodes":[{"mesh":0,"name":"arm","children":[1,2,3]},{"name":"elbow"},{"name":"twin"},)"
		        R"({"name":"twin"}],"scenes":[{"nodes":[0]}],"scene":0)");
	};
	// A driver on the joint of poses at rest and bent a quarter turn about X, that one weighing shapes.
	const auto elbow = [](const std::string &shapes, const std::string &joint = "elbow",
	                      const std::string &bent = "[0.7071,0,0,0.7071]", const std::string &more = "")
	{
		return R"({"joint":")" + joint + R"(",)" + more +
		       R"("poses":[{"rotation":[0,0,0,1],"shapes":{}},)" + R"({"rotation":)" + bent +
		       R"(,"shapes":)" + shapes + "}]}";
	};
	const std::string text = model(
	    "[" + elbow(R"({"crease":0.5})") + "," +
	    elbow(R"({"bulge":-1.25})", "arm", "[0,1,0,0]", R"("measure":"twist",)") + "]");
	const auto source = Geometry::GltfFile::Parse(AsBytes(text), "drivers.gltf");
	const auto cooked =
	    Geometry::GltfFile::Parse(Geometry::CookModel(*source, {}, "key"), "drivers.glb");
	for (const auto *pFile : {source.get(), cooked.get()})
	{
		const auto &drivers = pFile->PoseDrivers(0);
		REQUIRE(drivers.size() == 2);
		CHECK(drivers[0].joint == "elbow");
		CHECK(drivers[0].measure == Geometry::PoseMeasure::Swing);
		CHECK(drivers[0].node == 1);
		CHECK(drivers[0].targets == std::vector<std::size_t>{1});
		REQUIRE(drivers[0].poses.size() == 2);
		CHECK(drivers[0].poses[0].shapes.empty());
		CHECK(drivers[0].poses[1].rotation == glm::quat{0.7071f, 0.7071f, 0.0f, 0.0f});
		REQUIRE(drivers[0].poses[1].shapes.size() == 1);
		CHECK(drivers[0].poses[1].shapes[0].shape == "crease");
		CHECK(drivers[0].poses[1].shapes[0].weight == 0.5f);
		CHECK(drivers[1].measure == Geometry::PoseMeasure::Twist);
		CHECK(drivers[1].node == 0);
		CHECK(drivers[1].targets == std::vector<std::size_t>{0});
		CHECK(drivers[1].poses[1].shapes[0].weight == -1.25f);
		std::array<float, 2> weights{};
		drivers[1].solver.Weigh(glm::quat{0.0f, 0.0f, 1.0f, 0.0f}, weights);
		CHECK(weights[1] == doctest::Approx(1.0f));
	}

	const std::string malformed = "pose drivers that are not each a joint";
	const std::string bulge = R"({"bulge":1})";
	const std::pair<std::string, std::string> cases[] = {
	    {"{}", malformed},
	    {R"([{"poses":[]}])", malformed},
	    {R"([{"joint":"elbow","poses":[{"rotation":[0,0,0,1],"shapes":{"bulge":1}}]}])", malformed},
	    {R"([{"joint":"elbow","poses":[{"shapes":{}},{"shapes":{"bulge":1}}]}])", malformed},
	    {"[" + elbow(bulge, "elbow", "[1,0,0]") + "]", malformed},
	    {"[" + elbow(bulge, "elbow", "[1.2,0,0,0]") + "]", malformed},
	    {"[" + elbow(bulge, "elbow", "[0,0,0,0]") + "]", malformed},
	    {"[" + elbow(R"({"bulge":"full"})") + "]", malformed},
	    {"[" + elbow(R"({"bulge":1e60})") + "]", malformed},
	    {"[" + elbow(bulge, "elbow", "[1,0,0,0]", R"("measure":"bend",)") + "]", malformed},
	    {"[" + elbow(bulge, "wrist") + "]", "on joint 'wrist', which no node is named"},
	    {"[" + elbow(bulge, "twin") + "]", "on joint 'twin', which 2 nodes are named"},
	    {"[" + elbow(R"({"swell":1})") + "]", "driving 'swell', which is not a shape of its"},
	    {"[" + elbow(R"({"ctrl.jaw":1})") + "]", "driving 'ctrl.jaw', which is not a shape of its"},
	    {"[" + elbow(R"({"bulge":1,"bulge":1})") + "]", "weighing 'bulge' twice in a pose"},
	    {"[" + elbow(bulge) + "," + elbow(bulge, "arm") + "]", "driving 'bulge', which another drives"},
	    {"[" + elbow("{}") + "]", "driving no shape"},
	    {"[" + elbow(bulge, "elbow", "[0,1,0,0]") + "]",
	     "mesh 0 has a pose driver on joint 'elbow', whose poses 0 and 1 are within 1 degree of each "
	     "other "
	     "by its swing: drivers.gltf"},
	};
	for (const auto &[drivers, message] : cases)
	{
		CAPTURE(drivers);
		CHECK_THROWS_WITH_AS(
		    Geometry::GltfFile::Parse(AsBytes(model(drivers)), "drivers.gltf"),
		    doctest::Contains(message.c_str()), std::runtime_error);
	}

	// The most poses a driver has are read, and one more refused.
	const auto poses = [&](int count)
	{
		std::string driver = R"([{"joint":"elbow","poses":[)";
		for (int pose = 0; pose < count; ++pose)
		{
			const double half = 0.045 * pose;
			driver += std::format(
			    R"({}{{"rotation":[{},0,0,{}],"shapes":{{"bulge":1}}}})", pose == 0 ? "" : ",",
			    std::sin(half), std::cos(half));
		}
		return model(driver + "]}]");
	};
	CHECK(
	    Geometry::GltfFile::Parse(AsBytes(poses(32)), "drivers.gltf")->PoseDrivers(0)[0].poses.size() ==
	    32);
	CHECK_THROWS_WITH_AS(
	    Geometry::GltfFile::Parse(AsBytes(poses(33)), "drivers.gltf"),
	    doctest::Contains(malformed.c_str()), std::runtime_error);
}


namespace
{
enum class Shape
{
	Cube,
	Plate,
};

// A node of a model of authored levels, drawing a mesh of its own (or another piece's, or none) under a
// piece's node, or a scene root.
struct Piece
{
	explicit Piece(std::string pieceName) : name{std::move(pieceName)}
	{
	}

	std::string name;
	std::optional<std::size_t> parent;
	std::optional<std::size_t> sharesMeshOf;
	bool empty{false};
	bool aside{false};
	bool spiked{false};
	std::optional<std::pair<std::vector<glm::vec3>, std::vector<std::uint32_t>>> surface;
	Shape shape{Shape::Cube};
	float scale{1.0f};
	glm::vec3 translation{0.0f};

	Piece In(std::size_t parentPiece) &&
	{
		parent = parentPiece;
		return std::move(*this);
	}

	Piece Sharing(std::size_t piece) &&
	{
		sharesMeshOf = piece;
		return std::move(*this);
	}

	Piece Empty() &&
	{
		empty = true;
		return std::move(*this);
	}

	// These triangles in place of the shape's.
	Piece Of(std::vector<glm::vec3> positions, std::vector<std::uint32_t> indices) &&
	{
		surface.emplace(std::move(positions), std::move(indices));
		return std::move(*this);
	}

	// A cube's corner at (0.5, 0.5, 0.5) pulled out to (1.5, 1.5, 1.5).
	Piece Spiked() &&
	{
		spiked = true;
		return std::move(*this);
	}

	// A root of a second scene, which is not the default.
	Piece Aside() &&
	{
		aside = true;
		return std::move(*this);
	}

	Piece Plated() &&
	{
		shape = Shape::Plate;
		return std::move(*this);
	}

	Piece Scaled(float by) &&
	{
		scale = by;
		return std::move(*this);
	}

	Piece Moved(const glm::vec3 &by) &&
	{
		translation = by;
		return std::move(*this);
	}
};


// A unit cube about the origin, or a plate of 12 by 12 vertices, bumped so the simplifier has levels to
// make, which a piece scales.
std::pair<std::vector<glm::vec3>, std::vector<std::uint32_t>> ShapeOf(Shape shape, float scale)
{
	std::vector<glm::vec3> positions;
	std::vector<std::uint32_t> indices;
	if (shape == Shape::Cube)
	{
		for (std::uint32_t corner = 0; corner < 8; ++corner)
			positions.emplace_back(
			    (corner & 1u) != 0 ? 0.5f : -0.5f, (corner & 2u) != 0 ? 0.5f : -0.5f,
			    (corner & 4u) != 0 ? 0.5f : -0.5f);
		const std::uint32_t faces[6][4] = {{0, 4, 6, 2}, {1, 3, 7, 5}, {0, 1, 5, 4},
		                                   {2, 6, 7, 3}, {0, 2, 3, 1}, {4, 5, 7, 6}};
		for (const auto &face : faces)
			indices.insert(indices.end(), {face[0], face[1], face[2], face[0], face[2], face[3]});
	}
	else
	{
		constexpr std::uint32_t side = 12;
		for (std::uint32_t row = 0; row < side; ++row)
			for (std::uint32_t column = 0; column < side; ++column)
			{
				const auto x = static_cast<float>(column);
				const auto z = static_cast<float>(row);
				positions.emplace_back(x, 0.1f * std::sin(0.3f * x) * std::cos(0.3f * z), z);
			}
		for (std::uint32_t row = 0; row + 1 < side; ++row)
			for (std::uint32_t column = 0; column + 1 < side; ++column)
			{
				const std::uint32_t corner = (row * side) + column;
				indices.insert(
				    indices.end(),
				    {corner, corner + side, corner + 1, corner + 1, corner + side, corner + side + 1});
			}
	}
	for (glm::vec3 &position : positions)
		position *= scale;
	return {positions, indices};
}


// A model of these pieces, a mesh and a node each, in a scene of its roots.
std::vector<std::byte> MakePieces(const std::vector<Piece> &pieces)
{
	fastgltf::Asset asset;
	std::vector<std::byte> bytes;
	for (const Piece &piece : pieces)
	{
		auto [positions, indices] = piece.surface ? *piece.surface : ShapeOf(piece.shape, piece.scale);
		if (piece.spiked)
			positions[7] = glm::vec3{1.5f};
		fastgltf::BufferView positionView{};
		positionView.byteOffset = bytes.size();
		positionView.byteLength = positions.size() * sizeof(glm::vec3);
		Append(bytes, positions);
		asset.bufferViews.push_back(std::move(positionView));
		fastgltf::Accessor positionAccessor{};
		positionAccessor.bufferViewIndex = asset.bufferViews.size() - 1;
		positionAccessor.count = positions.size();
		positionAccessor.type = fastgltf::AccessorType::Vec3;
		positionAccessor.componentType = fastgltf::ComponentType::Float;
		asset.accessors.push_back(std::move(positionAccessor));
		fastgltf::Primitive primitive{};
		primitive.attributes = {{"POSITION", asset.accessors.size() - 1}};

		fastgltf::BufferView indexView{};
		indexView.byteOffset = bytes.size();
		indexView.byteLength = indices.size() * sizeof(std::uint32_t);
		Append(bytes, indices);
		asset.bufferViews.push_back(std::move(indexView));
		fastgltf::Accessor indexAccessor{};
		indexAccessor.bufferViewIndex = asset.bufferViews.size() - 1;
		indexAccessor.count = indices.size();
		indexAccessor.type = fastgltf::AccessorType::Scalar;
		indexAccessor.componentType = fastgltf::ComponentType::UnsignedInt;
		asset.accessors.push_back(std::move(indexAccessor));
		primitive.indicesAccessor = asset.accessors.size() - 1;
		fastgltf::Mesh mesh{};
		mesh.primitives.push_back(std::move(primitive));
		asset.meshes.push_back(std::move(mesh));
	}
	fastgltf::Buffer buffer{};
	buffer.byteLength = bytes.size();
	buffer.data = fastgltf::sources::Vector{std::move(bytes)};
	asset.buffers.push_back(std::move(buffer));
	fastgltf::Scene scene{};
	fastgltf::Scene asideScene{};
	for (std::size_t index = 0; index < pieces.size(); ++index)
	{
		const Piece &piece = pieces[index];
		fastgltf::Node node{};
		node.name = piece.name;
		if (!piece.empty)
			node.meshIndex = piece.sharesMeshOf.value_or(index);
		fastgltf::TRS transform{};
		transform.translation = {piece.translation.x, piece.translation.y, piece.translation.z};
		node.transform = transform;
		asset.nodes.push_back(std::move(node));
		if (!piece.parent)
			(piece.aside ? asideScene : scene).nodeIndices.push_back(index);
	}
	for (std::size_t index = 0; index < pieces.size(); ++index)
		if (pieces[index].parent)
			asset.nodes[*pieces[index].parent].children.push_back(index);
	asset.scenes.push_back(std::move(scene));
	if (!asideScene.nodeIndices.empty())
		asset.scenes.push_back(std::move(asideScene));
	asset.defaultScene = 0;

	fastgltf::Exporter exporter;
	auto written = exporter.writeGltfBinary(asset);
	REQUIRE(written.error() == fastgltf::Error::None);
	return std::move(written.get().output);
}


std::vector<std::uint32_t> Nodes(const Geometry::NodeLevelGroup &group)
{
	return group.nodes;
}


std::vector<std::byte> CookPieces(const std::vector<Piece> &pieces, const char *name = "levels.glb")
{
	const auto source = Geometry::GltfFile::Parse(MakePieces(pieces), name);
	return Geometry::CookModel(*source, {}, "key-1");
}


// A cooked file's JSON text, and its level groups' text in it.
std::string JsonOf(const std::vector<std::byte> &glb)
{
	std::uint32_t length{};
	std::memcpy(&length, glb.data() + 12, sizeof length);
	return {reinterpret_cast<const char *>(glb.data() + 20), length};
}


std::string GroupsText(const std::vector<std::byte> &glb)
{
	const std::string json = JsonOf(glb);
	const auto first = json.find("\"levelGroups\":");
	REQUIRE(first != std::string::npos);
	return json.substr(first, json.find("}]", first) + 2 - first);
}
} // namespace


TEST_CASE("Nodes named _lod<N> that share a parent are the levels of one group, finest first")
{
	// A MetaHuman's names, and Blender's, the levels out of order; a lone level is a node, not a group.
	const auto file = Geometry::GltfFile::Parse(
	    MakePieces({
	        Piece{"head_lod2_mesh"},
	        Piece{"head_lod0_mesh"},
	        Piece{"body_lod1"},
	        Piece{"head_lod1_mesh"},
	        Piece{"body_lod0"},
	        Piece{"teeth_lod0_mesh"},
	        Piece{"hand_lod1"},
	        Piece{"tool_lod1a"},
	        Piece{"tool_lod0a"},
	        Piece{"plain"},
	    }),
	    "figure.glb");
	const auto groups = file->LevelGroups();
	REQUIRE(groups.size() == 2);
	CHECK(groups[0].name == "body");
	CHECK(Nodes(groups[0]) == std::vector<std::uint32_t>{4, 2});
	CHECK(groups[1].name == "head_mesh");
	CHECK(Nodes(groups[1]) == std::vector<std::uint32_t>{1, 3, 0});

	// A file that was not cooked is one level, exact: the finest at 0, the rest as coarse as can be.
	constexpr float coarsest = std::numeric_limits<float>::max();
	CHECK(groups[0].errors == std::vector<float>{0.0f, coarsest});
	CHECK(groups[1].errors == std::vector<float>{0.0f, coarsest, coarsest});
}


TEST_CASE("A level group is among the nodes of one parent, or one root")
{
	// Two arms under their sides, each with its own levels, are two groups of one name; a level under
	// each side, one group's levels in different places, are none.
	const auto file = Geometry::GltfFile::Parse(
	    MakePieces({
	        Piece{"left"},
	        Piece{"right"},
	        Piece{"arm_lod0"}.In(0),
	        Piece{"arm_lod1"}.In(0),
	        Piece{"arm_lod0"}.In(1),
	        Piece{"arm_lod1"}.In(1),
	        Piece{"leg_lod0"}.In(0),
	        Piece{"leg_lod1"}.In(1),
	    }),
	    "sides.glb");
	const auto groups = file->LevelGroups();
	REQUIRE(groups.size() == 2);
	CHECK(groups[0].name == "arm");
	CHECK(Nodes(groups[0]) == std::vector<std::uint32_t>{2, 3});
	CHECK(groups[1].name == "arm");
	CHECK(Nodes(groups[1]) == std::vector<std::uint32_t>{4, 5});
}


TEST_CASE("A level group is of the nodes the default scene draws")
{
	// A level in another scene, a preview, is no level of the drawn one's group: the drawn mesh is
	// whole, and the mesh the preview shares with a drawn level is drawn once.
	const auto file = Geometry::GltfFile::Parse(
	    MakePieces({
	        Piece{"panel_lod0"}.Aside(),
	        Piece{"panel_lod1"},
	        Piece{"rock_lod0"},
	        Piece{"rock_lod1"}.Scaled(1.01f),
	        Piece{"preview"}.Aside().Sharing(2),
	    }),
	    "scenes.glb");
	const auto groups = file->LevelGroups();
	REQUIRE(groups.size() == 1);
	CHECK(groups[0].name == "rock");
	CHECK(Nodes(groups[0]) == std::vector<std::uint32_t>{2, 3});
}


TEST_CASE("A level group that is not whole, or whose levels differ, is refused, naming it")
{
	const std::pair<std::vector<Piece>, const char *> cases[] = {
	    {{Piece{"head_lod0"}, Piece{"head_lod2"}}, "does not have each of the levels 0 to 1 once"},
	    {{Piece{"head_lod1"}, Piece{"head_lod2"}}, "does not have each of the levels 0 to 1 once"},
	    {{Piece{"head_lod0"}, Piece{"head_lod0"}, Piece{"head_lod1"}},
	     "does not have each of the levels 0 to 2 once"},
	    {{Piece{"head_lod0"}, Piece{"head_lod1"}.Moved({0.0f, 0.1f, 0.0f})},
	     "levels that differ in transform"},
	    {{Piece{"head_lod0"}, Piece{"head_lod1"}, Piece{"shown"}, Piece{"head_lod2"},
	      Piece{"other"}.Sharing(1)},
	     "a level whose mesh another node draws"},
	    {{Piece{"head_lod0"}, Piece{"head_lod1"}.Sharing(0)}, "a level whose mesh another node draws"},
	};
	for (const auto &[pieces, message] : cases)
	{
		CAPTURE(message);
		CHECK_THROWS_WITH_AS(
		    Geometry::GltfFile::Parse(MakePieces(pieces), "figure.glb"),
		    doctest::Contains("figure.glb"), std::runtime_error);
		CHECK_THROWS_WITH_AS(
		    Geometry::GltfFile::Parse(MakePieces(pieces), "figure.glb"), doctest::Contains(message),
		    std::runtime_error);
		CHECK_THROWS_WITH_AS(
		    Geometry::GltfFile::Parse(MakePieces(pieces), "figure.glb"), doctest::Contains("head"),
		    std::runtime_error);
	}
}


TEST_CASE("A level group in a file not cooked whose member's mesh has levels of its own is refused")
{
	// A cooked file whose plate the cook gave levels, its scene's extras renamed away so it reads as
	// not cooked, and the plate's node renamed into the head's group, its names the same length.
	std::vector<std::byte> glb =
	    CookPieces({Piece{"head_lod0"}, Piece{"head_lod1"}, Piece{"abcdefghi"}.Plated()});
	REQUIRE(Geometry::GltfFile::Parse(glb, "figure.glb")->Levels(2).size() > 1);
	std::string json = JsonOf(glb);
	for (std::size_t at = json.find("\"abcdefghi\""); at != std::string::npos;
	     at = json.find("\"abcdefghi\"", at))
		json.replace(at, 11, "\"head_lod2\"");
	const std::size_t extras = json.find("\"jettison\"", json.find("\"scenes\""));
	REQUIRE(extras != std::string::npos);
	json.replace(extras, 10, "\"jettisoX\"");
	std::memcpy(glb.data() + 20, json.data(), json.size());
	CHECK_THROWS_WITH_AS(
	    Geometry::GltfFile::Parse(glb, "figure.glb"),
	    doctest::Contains("level group head has a node whose mesh is of more than one level"),
	    std::runtime_error);
}


TEST_CASE("A level group of more than kMaxGroupLevels levels is refused, naming it")
{
	const auto levels = [](std::size_t count)
	{
		std::vector<Piece> pieces;
		pieces.reserve(count);
		for (std::size_t level = 0; level < count; ++level)
			pieces.emplace_back("head_lod" + std::to_string(level));
		return MakePieces(pieces);
	};
	const auto file = Geometry::GltfFile::Parse(levels(Geometry::kMaxGroupLevels), "figure.glb");
	REQUIRE(file->LevelGroups().size() == 1);
	CHECK(file->LevelGroups()[0].nodes.size() == Geometry::kMaxGroupLevels);
	CHECK_THROWS_WITH_AS(
	    Geometry::GltfFile::Parse(levels(Geometry::kMaxGroupLevels + 1), "figure.glb"),
	    doctest::Contains("head has more than 16 levels: figure.glb"), std::runtime_error);
}


TEST_CASE("The cook measures an authored level against the finest, and its errors never fall")
{
	// A unit cube and its levels as cubes 1 % and 0.5 % larger: each corner of a larger cube lies
	// 0.005 * sqrt(3) from the unit cube's, the furthest either mesh strays; the third level strays
	// less than the second, so it is given the second's.
	const std::vector<Piece> pieces = {
	    Piece{"cube_lod0"},
	    Piece{"cube_lod1"}.Scaled(1.01f),
	    Piece{"cube_lod2"}.Scaled(1.005f),
	    Piece{"plate"}.Plated(),
	};
	const auto bytes = CookPieces(pieces);
	CHECK(bytes == CookPieces(pieces));
	const auto cooked = Geometry::GltfFile::Parse(bytes, "levels.glb");
	const auto groups = cooked->LevelGroups();
	REQUIRE(groups.size() == 1);
	CHECK(groups[0].name == "cube");
	CHECK(Nodes(groups[0]) == std::vector<std::uint32_t>{0, 1, 2});
	REQUIRE(groups[0].errors.size() == 3);
	CHECK(groups[0].errors[0] == 0.0f);
	CHECK(groups[0].errors[1] == doctest::Approx(0.005 * std::sqrt(3.0)).epsilon(0.001));
	CHECK(groups[0].errors[2] == groups[0].errors[1]);

	// Each authored level is one level of its own mesh; a mesh in no group is simplified as ever.
	for (std::size_t mesh = 0; mesh < 3; ++mesh)
		CHECK(cooked->Levels(mesh).size() == 1);
	CHECK(cooked->Levels(3).size() > 1);

	// What the reader reads is what the cook measured.
	const auto source = Geometry::GltfFile::Parse(MakePieces(pieces), "levels.glb");
	CHECK(source->LevelGroups()[0].errors[1] == std::numeric_limits<float>::max());
	CHECK(cooked->Asset().nodes[1].name == "cube_lod1");
}


TEST_CASE("The cook measures an authored level both ways, so one missing a spike strays by it")
{
	// The plain cube's corners all lie near the spiked one's surface; the spike's tip lies sqrt(3)
	// from the plain cube.
	const auto cooked = Geometry::GltfFile::Parse(
	    CookPieces({Piece{"cube_lod0"}.Spiked(), Piece{"cube_lod1"}}), "levels.glb");
	REQUIRE(cooked->LevelGroups().size() == 1);
	CHECK(cooked->LevelGroups()[0].errors[1] == doctest::Approx(std::sqrt(3.0)).epsilon(0.001));
}


TEST_CASE("The cook's level error is the furthest any vertex of either surface lies from the other")
{
	// The nearest point of a triangle to a point, from its regions (Ericson, "Real-Time Collision
	// Detection", 5.1.5).
	const auto nearest = [](glm::dvec3 p, glm::dvec3 a, glm::dvec3 b, glm::dvec3 c)
	{
		const glm::dvec3 ab = b - a;
		const glm::dvec3 ac = c - a;
		const glm::dvec3 ap = p - a;
		const double d1 = glm::dot(ab, ap);
		const double d2 = glm::dot(ac, ap);
		if (d1 <= 0.0 && d2 <= 0.0)
			return a;
		const glm::dvec3 bp = p - b;
		const double d3 = glm::dot(ab, bp);
		const double d4 = glm::dot(ac, bp);
		if (d3 >= 0.0 && d4 <= d3)
			return b;
		const double vc = (d1 * d4) - (d3 * d2);
		if (vc <= 0.0 && d1 >= 0.0 && d3 <= 0.0)
			return a + (ab * (d1 / (d1 - d3)));
		const glm::dvec3 cp = p - c;
		const double d5 = glm::dot(ab, cp);
		const double d6 = glm::dot(ac, cp);
		if (d6 >= 0.0 && d5 <= d6)
			return c;
		const double vb = (d5 * d2) - (d1 * d6);
		if (vb <= 0.0 && d2 >= 0.0 && d6 <= 0.0)
			return a + (ac * (d2 / (d2 - d6)));
		const double va = (d3 * d6) - (d5 * d4);
		if (va <= 0.0 && (d4 - d3) >= 0.0 && (d5 - d6) >= 0.0)
			return b + ((c - b) * ((d4 - d3) / ((d4 - d3) + (d5 - d6))));
		const double denominator = 1.0 / (va + vb + vc);
		return a + (ab * (vb * denominator)) + (ac * (vc * denominator));
	};
	using Surface = std::pair<std::vector<glm::vec3>, std::vector<std::uint32_t>>;
	const auto furthest = [&](const Surface &from, const Surface &to)
	{
		double most = 0.0;
		for (const glm::vec3 &vertex : from.first)
		{
			double least = std::numeric_limits<double>::max();
			for (std::size_t corner = 0; corner < to.second.size(); corner += 3)
				least = std::min(
				    least, glm::distance(
				               glm::dvec3{vertex},
				               nearest(
				                   vertex, to.first[to.second[corner]], to.first[to.second[corner + 1]],
				                   to.first[to.second[corner + 2]])));
			most = std::max(most, least);
		}
		return most;
	};

	// The rock, and the rock with each vertex jittered 3 cm: a vertex near a cell's side has its
	// nearest triangle in the cell beside it often enough, where a search that stopped at the first
	// triangle it met would not look.
	const auto rock = Geometry::GltfFile::Parse(MakeRock(), "rock.glb");
	const fastgltf::Primitive &primitive = rock->Asset().meshes[0].primitives[0];
	Surface fine{Positions(rock->Asset(), primitive), {}};
	fastgltf::iterateAccessor<std::uint32_t>(
	    rock->Asset(), rock->Asset().accessors[*primitive.indicesAccessor],
	    [&](std::uint32_t index) { fine.second.push_back(index); });
	Surface coarse = fine;
	for (std::size_t vertex = 0; vertex < coarse.first.size(); ++vertex)
	{
		const auto at = static_cast<float>(vertex + 1);
		coarse.first[vertex] +=
		    0.03f *
		    glm::normalize(
		        glm::vec3{std::sin(at * 12.9898f), std::sin(at * 78.233f), std::sin(at * 37.719f)});
	}
	const double expected = std::max(furthest(fine, coarse), furthest(coarse, fine));
	const auto cooked = Geometry::GltfFile::Parse(
	    CookPieces(
	        {Piece{"rock_lod0"}.Of(fine.first, fine.second),
	         Piece{"rock_lod1"}.Of(coarse.first, coarse.second)}),
	    "levels.glb");
	REQUIRE(cooked->LevelGroups().size() == 1);
	CHECK(cooked->LevelGroups()[0].errors[1] == doctest::Approx(expected).epsilon(1e-5));
}


TEST_CASE("A cooked file's level groups that break the reader's rules are refused")
{
	const std::vector<Piece> pieces = {
	    Piece{"cube_lod0"},      Piece{"cube_lod1"}.Scaled(1.01f), Piece{"cube_lod2"}.Scaled(1.02f),
	    Piece{"plate"}.Plated(), Piece{"nothing"}.Empty(),
	};
	const auto bytes = CookPieces(pieces);
	const std::string groups = GroupsText(bytes);
	const auto edited = [&](const std::string &text) { return EditJson(bytes, groups, text); };
	CHECK_NOTHROW(Geometry::GltfFile::Parse(edited(groups), "levels.glb"));
	const auto group = [](const std::string &nodes, const std::string &errors)
	{ return R"("levelGroups":[{"name":"cube","nodes":)" + nodes + R"(,"errors":)" + errors + "}]"; };

	// Equal errors do not fall: 0.05 as a double is less than the float the cook wrote it from.
	CHECK_NOTHROW(Geometry::GltfFile::Parse(edited(group("[0,1,2]", "[0,0.05,0.05]")), "levels.glb"));
	const std::pair<std::string, const char *> cases[] = {
	    {R"("levelGroups":{})", "extras are malformed"},
	    {R"("levelGroups":[{"name":"cube","nodes":[0,1,2]}])", "extras are malformed"},
	    {group("[0,1,2]", "[0.5,1,2]"), "extras are malformed"},
	    {group("[0,1,2]", "[0,2,1]"), "extras are malformed"},
	    {group("[0,1,2]", "[0,1,1e39]"), "extras are malformed"},
	    {group("[0,1,-2]", "[0,1,2]"), "extras are malformed"},
	    {group("[0]", "[0]"), "fewer than two nodes"},
	    {group("[0,1,2]", "[0,1]"), "a different number of errors and nodes"},
	    {group("[0,1,99]", "[0,1,2]"), "a node the file lacks"},
	    {group("[0,1,4]", "[0,1,2]"), "draws no mesh, or one of more than one level"},
	    {group("[0,1,3]", "[0,1,2]"), "draws no mesh, or one of more than one level"},
	    {group("[0,1,1]", "[0,1,2]"), "names a node that another group, or it, names too"},
	    {group("[0,2,1]", "[0,1,2]"), "are not the groups its node names make"},
	    {R"("levelGroups":[])", "are not the groups its node names make"},
	};
	for (const auto &[text, message] : cases)
	{
		CAPTURE(text);
		CHECK_THROWS_WITH_AS(
		    Geometry::GltfFile::Parse(edited(text), "levels.glb"), doctest::Contains(message),
		    std::runtime_error);
	}
}


TEST_CASE(
    "Thickness: a slab reads its depth over the cone, thicker in step, and open space as the most")
{
	// A closed box a metre across and depth deep, centred on the origin: its twelve triangles.
	const auto box = [](float depth)
	{
		const float h = 0.5f;
		const float d = depth * 0.5f;
		const std::array<glm::vec3, 8> c{{
		    {-h, -h, -d},
		    {h, -h, -d},
		    {h, h, -d},
		    {-h, h, -d},
		    {-h, -h, d},
		    {h, -h, d},
		    {h, h, d},
		    {-h, h, d},
		}};
		const std::array<int, 36> faces{0, 2, 1, 0, 3, 2, 4, 5, 6, 4, 6, 7, 0, 1, 5, 0, 5, 4,
		                                1, 2, 6, 1, 6, 5, 2, 3, 7, 2, 7, 6, 3, 0, 4, 3, 4, 7};
		std::vector<glm::vec3> triangles;
		triangles.reserve(faces.size());
		for (const int corner : faces)
			triangles.push_back(c[static_cast<std::size_t>(corner)]);
		return triangles;
	};
	// From the top face's centre, inwards: the harmonic mean of depth / cos over a 45-degree cone,
	// even in solid angle, is depth over the cone's mean cosine, (1 + cos 45) / 2.
	const std::array<glm::vec3, 1> top{glm::vec3{0.0f, 0.0f, 0.002f}};
	const std::array<glm::vec3, 1> up{glm::vec3{0.0f, 0.0f, 1.0f}};
	const float meanCosine = (1.0f + std::sqrt(0.5f)) * 0.5f;
	const std::vector<float> thin = Geometry::BakeThickness(top, up, box(0.004f));
	REQUIRE(thin.size() == 1);
	CHECK(thin[0] == doctest::Approx(0.004f / meanCosine).epsilon(0.02));
	const std::array<glm::vec3, 1> deeperTop{glm::vec3{0.0f, 0.0f, 0.004f}};
	const std::vector<float> thick = Geometry::BakeThickness(deeperTop, up, box(0.008f));
	CHECK(thick[0] == doctest::Approx(thin[0] * 2.0f).epsilon(0.01));

	// Facing into open space, or with no triangles at all, nothing is hit: the most baked.
	const std::array<glm::vec3, 1> down{glm::vec3{0.0f, 0.0f, -1.0f}};
	CHECK(Geometry::BakeThickness(top, down, box(0.004f))[0] == Geometry::kMaxThickness);
	CHECK(Geometry::BakeThickness(top, up, {})[0] == Geometry::kMaxThickness);
}


TEST_CASE("A model is a .gltf or .glb in any case, and nothing else is")
{
	CHECK(Geometry::IsGltf("models/rock.glb"));
	CHECK(Geometry::IsGltf("models/Rock.GLB"));
	CHECK(Geometry::IsGltf("scene.gltf"));
	CHECK(Geometry::IsGltf("scene.GlTf"));
	CHECK_FALSE(Geometry::IsGltf("rock.png"));
	CHECK_FALSE(Geometry::IsGltf("glb"));
	CHECK_FALSE(Geometry::IsGltf("rock.glb.yaml"));
}


TEST_CASE("Geometry: a mip level weighs every pixel above it once, an odd side's last three to one")
{
	using Jettison::Geometry::HalveImage;

	// Three by one, one channel: the first pixel below takes all three.
	const std::vector<std::uint8_t> row{10, 20, 60};
	CHECK(HalveImage<std::uint8_t>(row, 3, 1, 1, false) == std::vector<std::uint8_t>{30});

	// Five by two: two pixels below, the second of three columns; each rounded to the nearest.
	const std::vector<std::uint16_t> wide{0, 2, 4, 6, 9, 1, 3, 5, 7, 9};
	CHECK(HalveImage<std::uint16_t>(wide, 5, 2, 1, false) == std::vector<std::uint16_t>{2, 7});

	// sRGB colour is averaged in light, alpha as it is: black and white make 188, not 128.
	const std::vector<std::uint8_t> pair{0, 0, 0, 0, 255, 255, 255, 255};
	CHECK(
	    HalveImage<std::uint8_t>(pair, 2, 1, 4, true) == std::vector<std::uint8_t>{188, 188, 188, 128});
	CHECK(
	    HalveImage<std::uint8_t>(pair, 2, 1, 4, false) ==
	    std::vector<std::uint8_t>{128, 128, 128, 128});
}


TEST_CASE(
    "Geometry: an image brought down to any size has each pixel's mean in light, by what it covers")
{
	using Jettison::Geometry::ShrinkImage;

	// Three by one to two: each takes a whole pixel and half of the middle one, which is white.
	const std::vector<std::uint8_t> row{0, 0, 0, 255, 255, 255, 0, 0, 0};
	const std::vector<std::uint8_t> third(6, 156);
	CHECK(ShrinkImage(row, 3, 1, 2, 1) == third);
	CHECK(ShrinkImage(row, 1, 3, 1, 2) == third);

	// The channels stay apart, a flat colour is what it was, and the same size is the same image.
	const std::vector<std::uint8_t> flat{10,  100, 250, 10,  100, 250, 10,  100, 250, 10,
	                                     100, 250, 10,  100, 250, 10,  100, 250, 10,  100,
	                                     250, 10,  100, 250, 10,  100, 250, 10,  100, 250};
	CHECK(
	    ShrinkImage(flat, 5, 2, 3, 1) ==
	    std::vector<std::uint8_t>{10, 100, 250, 10, 100, 250, 10, 100, 250});
	CHECK(ShrinkImage(row, 3, 1, 3, 1) == row);
}
