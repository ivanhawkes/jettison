#pragma once

#include <doctest/doctest.h>

#include <fastgltf/core.hpp>
#include <fastgltf/glm_element_traits.hpp>
#include <fastgltf/types.hpp>

#include <cstddef>
#include <cstdint>
#include <string_view>
#include <utility>
#include <vector>

#include <glm/vec3.hpp>
#include <glm/vec4.hpp>

#include <jettison/geometry/GltfBuilder.h>

namespace Jettison::Test
{
inline constexpr float kTreeBoneHeight = 2.0f;
// The colour of every corner of it.
inline constexpr glm::vec4 kTreeColour{0.0f, 1.0f, 0.0f, 1.0f};

// A trunk of one triangle on two bones, the second kTreeBoneHeight up the first; a branch of two
// triangles on each bone, a metre out from it, the second's twice as large; and one triangle for it far
// off.
inline std::vector<std::byte> MakeTree(std::string_view farNode, float squash = 1.0f)
{
	using enum fastgltf::AccessorType;
	constexpr auto kFloat = fastgltf::ComponentType::Float;
	fastgltf::Asset asset;
	Geometry::GltfBuilder builder{asset};
	asset.materials.emplace_back().name = "leaf";
	const auto mesh = [&](std::string_view name, std::uint32_t triangles)
	{
		std::vector<glm::vec3> positions;
		std::vector<std::uint32_t> indices;
		for (std::uint32_t triangle = 0; triangle < triangles; ++triangle)
			for (const glm::vec3 corner : {glm::vec3{0, 0, 0}, glm::vec3{1, 0, 0}, glm::vec3{0, 1, 0}})
			{
				indices.push_back(static_cast<std::uint32_t>(positions.size()));
				positions.push_back(corner + glm::vec3{0.0f, 0.0f, static_cast<float>(triangle)});
			}
		fastgltf::Primitive primitive{};
		primitive.type = fastgltf::PrimitiveType::Triangles;
		const std::size_t position = builder.Add(positions, Vec3, kFloat);
		Geometry::SetBoundsOf(
		    asset.accessors[position], {&positions.front().x, positions.size() * 3}, 3);
		primitive.attributes.push_back({"POSITION", position});
		primitive.attributes.push_back(
		    {"NORMAL", builder.Add(std::vector(positions.size(), glm::vec3{0, 0, 1}), Vec3, kFloat)});
		primitive.attributes.push_back(
		    {"COLOR_0", builder.Add(std::vector(positions.size(), kTreeColour), Vec4, kFloat)});
		primitive.indicesAccessor = builder.Add(indices, Scalar, fastgltf::ComponentType::UnsignedInt);
		primitive.materialIndex = 0;
		fastgltf::Mesh &added = asset.meshes.emplace_back();
		added.name = name;
		added.primitives.push_back(std::move(primitive));
	};
	mesh("trunk", 1);
	mesh("branch", 2);
	mesh("branch-coarse", 1);
	const auto node = [&](std::string_view name, fastgltf::math::fvec3 at,
	                      fastgltf::math::fvec3 scale) -> fastgltf::Node &
	{
		fastgltf::Node &added = asset.nodes.emplace_back();
		added.name = name;
		fastgltf::TRS local;
		local.translation = at;
		local.scale = scale;
		added.transform = local;
		return added;
	};
	node("low", {0, 0, 0}, {1, 1, 1}).children = {1, 2};
	node("high", {0, kTreeBoneHeight, 0}, {1, 1, 1}).children = {3};
	node("a", {1, 0, 0}, {1, 1, 1}).meshIndex = 1;
	node("b", {1, 0, 0}, {2, 2 * squash, 2}).meshIndex = 1;
	fastgltf::Node &trunk = node("trunk", {0, 0, 0}, {1, 1, 1});
	trunk.meshIndex = 0;
	trunk.skinIndex = 0;
	node(farNode, {5, 5, 5}, {1, 1, 1}).meshIndex = 2;
	asset.skins.emplace_back().joints = {0, 1};
	asset.scenes.push_back({{0, 4, 5}, "Scene"});
	asset.defaultScene = 0;
	builder.Finish();
	fastgltf::Exporter exporter;
	auto written = exporter.writeGltfBinary(asset);
	REQUIRE(written.error() == fastgltf::Error::None);
	return std::move(written.get().output);
}
} // namespace Jettison::Test
