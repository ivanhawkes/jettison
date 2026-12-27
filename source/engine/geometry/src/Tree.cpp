#include <jettison/geometry/Tree.h>

#include <fastgltf/core.hpp>
#include <fastgltf/glm_element_traits.hpp>
#include <fastgltf/tools.hpp>

#include <algorithm>
#include <cmath>
#include <format>
#include <functional>
#include <limits>
#include <map>
#include <optional>
#include <stdexcept>
#include <string>
#include <utility>

#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>
#include <glm/mat4x4.hpp>
#include <glm/vec2.hpp>
#include <glm/vec4.hpp>

#include <jettison/geometry/GltfBuilder.h>

namespace Jettison::Geometry
{
namespace
{
constexpr std::size_t kNone = std::numeric_limits<std::size_t>::max();

constexpr std::string_view kInstancing = "EXT_mesh_gpu_instancing";

// How far a place's scales along its axes may be from each other, as a share.
constexpr float kScaleTolerance = 0.01f;

// The triangles of one material of a mesh.
struct Surface
{
	std::optional<std::size_t> material;
	std::vector<glm::vec3> positions;
	std::vector<glm::vec3> normals;
	std::vector<glm::vec2> texCoords;
	std::vector<glm::vec4> colours;
	std::vector<std::uint32_t> indices;
};


std::runtime_error Error(const GltfFile &file, std::string_view what)
{
	return std::runtime_error(std::format("Tree {}: {}", file.Name(), what));
}


glm::mat4 TransformOf(const glm::vec3 &at, const glm::quat &turn, const glm::vec3 &scale)
{
	return glm::translate(glm::mat4{1.0f}, at) * glm::mat4_cast(turn) *
	       glm::scale(glm::mat4{1.0f}, scale);
}


// GltfFile has every node's as its parts.
glm::mat4 TransformOf(const fastgltf::Node &node)
{
	const auto &local = std::get<fastgltf::TRS>(node.transform);
	return TransformOf(
	    {local.translation[0], local.translation[1], local.translation[2]},
	    {local.rotation[3], local.rotation[0], local.rotation[1], local.rotation[2]},
	    {local.scale[0], local.scale[1], local.scale[2]});
}


// Each node's transform in the model's space and the node above it, kNone for a root.
struct Hierarchy
{
	std::vector<glm::mat4> placed;
	std::vector<std::size_t> above;
};


Hierarchy HierarchyOf(const fastgltf::Asset &asset, std::size_t scene)
{
	Hierarchy nodes{
	    std::vector<glm::mat4>(asset.nodes.size(), glm::mat4{1.0f}),
	    std::vector<std::size_t>(asset.nodes.size(), kNone)};
	std::vector<std::size_t> pending;
	for (const std::size_t root : asset.scenes[scene].nodeIndices)
	{
		nodes.placed[root] = TransformOf(asset.nodes[root]);
		pending.push_back(root);
	}
	while (!pending.empty())
	{
		const std::size_t node = pending.back();
		pending.pop_back();
		for (const std::size_t child : asset.nodes[node].children)
		{
			// Met once, so a cycle ends.
			if (nodes.above[child] != kNone)
				continue;
			nodes.above[child] = node;
			nodes.placed[child] = nodes.placed[node] * TransformOf(asset.nodes[child]);
			pending.push_back(child);
		}
	}
	return nodes;
}


TreePlace PlaceOf(const GltfFile &file, const glm::mat4 &transform, std::uint32_t bone)
{
	const glm::vec3 scales{
	    glm::length(glm::vec3{transform[0]}), glm::length(glm::vec3{transform[1]}),
	    glm::length(glm::vec3{transform[2]})};
	const float scale = scales.x;
	if (!(scale > 0.0f) || std::abs(scales.y - scale) > kScaleTolerance * scale ||
	    std::abs(scales.z - scale) > kScaleTolerance * scale ||
	    glm::determinant(glm::mat3{transform}) <= 0.0f)
		throw Error(file, "a part's place has scales that differ along its axes, or mirrors");
	return {
	    glm::vec3{transform[3]},
	    glm::normalize(
	        glm::quat_cast(
	            glm::mat3{
	                glm::vec3{transform[0]} / scales.x, glm::vec3{transform[1]} / scales.y,
	                glm::vec3{transform[2]} / scales.z})),
	    scale, bone};
}


template <typename Value>
std::vector<Value> Read(const fastgltf::Asset &asset, const fastgltf::Accessor &accessor)
{
	std::vector<Value> values(accessor.count);
	fastgltf::iterateAccessorWithIndex<Value>(
	    asset, accessor, [&](Value value, std::size_t index) { values[index] = value; });
	return values;
}


std::vector<Surface> SurfacesOf(const GltfFile &source, std::size_t mesh)
{
	const fastgltf::Asset &asset = source.Asset();
	std::vector<Surface> surfaces;
	for (const fastgltf::Primitive &primitive : asset.meshes.at(mesh).primitives)
	{
		Surface &surface = surfaces.emplace_back();
		if (primitive.materialIndex)
			surface.material = *primitive.materialIndex;
		for (const fastgltf::Attribute &attribute : primitive.attributes)
		{
			const fastgltf::Accessor &accessor = asset.accessors.at(attribute.accessorIndex);
			const std::string_view name{attribute.name};
			if (name == "POSITION")
				surface.positions = Read<glm::vec3>(asset, accessor);
			else if (name == "NORMAL")
				surface.normals = Read<glm::vec3>(asset, accessor);
			else if (name == "TEXCOORD_0")
				surface.texCoords = Read<glm::vec2>(asset, accessor);
			else if (name == "COLOR_0" && accessor.type == fastgltf::AccessorType::Vec4)
				surface.colours = Read<glm::vec4>(asset, accessor);
			else if (name == "COLOR_0")
				for (const glm::vec3 &colour : Read<glm::vec3>(asset, accessor))
					surface.colours.emplace_back(colour, 1.0f);
			else if (name != "JOINTS_0" && name != "WEIGHTS_0")
				throw Error(
				    source, std::format(
				                "mesh '{}' has {}, which a tree's parts do not keep",
				                asset.meshes[mesh].name, name));
		}
		if (primitive.type != fastgltf::PrimitiveType::Triangles || surface.positions.empty() ||
		    surface.normals.empty() || !primitive.indicesAccessor)
			throw Error(
			    source,
			    std::format(
			        "mesh '{}' is not of indexed triangles with normals", asset.meshes[mesh].name));
		surface.indices = Read<std::uint32_t>(asset, asset.accessors.at(*primitive.indicesAccessor));
	}
	return surfaces;
}


// The surfaces at a place, each into that of its material, which it is merged with.
void Merge(std::vector<Surface> &into, const std::vector<Surface> &surfaces, const TreePlace &place)
{
	for (const Surface &surface : surfaces)
	{
		auto found = std::ranges::find(into, surface.material, &Surface::material);
		if (found == into.end())
		{
			into.emplace_back().material = surface.material;
			found = into.end() - 1;
		}
		const auto first = static_cast<std::uint32_t>(found->positions.size());
		for (const glm::vec3 &position : surface.positions)
			found->positions.push_back(place.at + (place.turn * (place.scale * position)));
		for (const glm::vec3 &normal : surface.normals)
			found->normals.push_back(place.turn * normal);
		found->texCoords.insert(
		    found->texCoords.end(), surface.texCoords.begin(), surface.texCoords.end());
		found->texCoords.resize(found->positions.size());
		found->colours.insert(found->colours.end(), surface.colours.begin(), surface.colours.end());
		found->colours.resize(found->positions.size(), glm::vec4{1.0f});
		for (const std::uint32_t index : surface.indices)
			found->indices.push_back(first + index);
	}
}


std::size_t AddMesh(
    fastgltf::Asset &out, GltfBuilder &builder, std::string_view name,
    const std::vector<Surface> &surfaces)
{
	using enum fastgltf::AccessorType;
	constexpr auto kFloat = fastgltf::ComponentType::Float;
	fastgltf::Mesh mesh{};
	mesh.name = name;
	for (const Surface &surface : surfaces)
	{
		fastgltf::Primitive primitive{};
		primitive.type = fastgltf::PrimitiveType::Triangles;
		const std::size_t position = builder.Add(surface.positions, Vec3, kFloat);
		SetBoundsOf(
		    out.accessors[position], {&surface.positions.front().x, surface.positions.size() * 3}, 3);
		primitive.attributes.push_back({"POSITION", position});
		primitive.attributes.push_back({"NORMAL", builder.Add(surface.normals, Vec3, kFloat)});
		if (!surface.texCoords.empty())
			primitive.attributes.push_back(
			    {"TEXCOORD_0", builder.Add(surface.texCoords, Vec2, kFloat)});
		if (!surface.colours.empty())
			primitive.attributes.push_back({"COLOR_0", builder.Add(surface.colours, Vec4, kFloat)});
		primitive.indicesAccessor =
		    builder.Add(surface.indices, Scalar, fastgltf::ComponentType::UnsignedInt);
		if (surface.material)
			primitive.materialIndex = *surface.material;
		mesh.primitives.push_back(std::move(primitive));
	}
	out.meshes.push_back(std::move(mesh));
	return out.meshes.size() - 1;
}


// The source's joints, each after the one it hangs from.
std::vector<std::size_t> JointsOf(const GltfFile &source, const Hierarchy &nodes)
{
	const fastgltf::Asset &asset = source.Asset();
	if (asset.skins.size() != 1 || asset.skins.front().joints.empty())
		throw Error(source, "a tree has one skin, whose joints are its bones");
	std::vector<std::pair<std::size_t, std::size_t>> byDepth;
	for (const std::size_t joint : asset.skins.front().joints)
	{
		std::size_t depth = 0;
		for (std::size_t at = joint; nodes.above[at] != kNone; at = nodes.above[at])
			++depth;
		byDepth.emplace_back(depth, joint);
	}
	std::ranges::sort(byDepth);
	std::vector<std::size_t> joints;
	for (const auto &[depth, joint] : byDepth)
		joints.push_back(joint);
	return joints;
}


// The place among the joints of the nearest one above a node, kNone for none.
std::size_t JointAbove(const Hierarchy &nodes, const std::vector<std::size_t> &joints, std::size_t node)
{
	for (std::size_t at = nodes.above[node]; at != kNone; at = nodes.above[at])
		if (const auto found = std::ranges::find(joints, at); found != joints.end())
			return static_cast<std::size_t>(found - joints.begin());
	return kNone;
}
} // namespace


std::vector<std::byte> WriteTree(const GltfFile &source)
{
	const fastgltf::Asset &asset = source.Asset();
	if (asset.scenes.empty())
		throw Error(source, "it has no scene");
	for (const fastgltf::Image &image : asset.images)
		if (!std::holds_alternative<fastgltf::sources::URI>(image.data))
			throw Error(source, "its images are within it; export them as files");
	const Hierarchy nodes = HierarchyOf(asset, asset.defaultScene.value_or(0));
	const std::vector<std::size_t> joints = JointsOf(source, nodes);

	// The bones at rest, with no scale of their own.
	std::vector<glm::mat4> bones;
	for (const std::size_t joint : joints)
	{
		const TreePlace place = PlaceOf(source, nodes.placed[joint], 0);
		bones.push_back(TransformOf(place.at, place.turn, glm::vec3{1.0f}));
	}

	std::map<std::size_t, std::vector<TreePlace>> parts;
	std::map<std::string, std::size_t, std::less<>> far;
	const std::vector<bool> drawn = SceneNodes(asset);
	for (std::size_t index = 0; index < asset.nodes.size(); ++index)
	{
		const fastgltf::Node &node = asset.nodes[index];
		const std::string_view name{node.name};
		if (!node.meshIndex || !drawn[index] || name.starts_with(kCollisionNodePrefix))
			continue;
		if (name.starts_with(kFarNodePrefix))
		{
			far.emplace(name.substr(kFarNodePrefix.size()), *node.meshIndex);
			continue;
		}

		// A skinned mesh's vertices are in the model's space at rest, wherever its node is.
		const std::size_t above = JointAbove(nodes, joints, index);
		const auto bone = static_cast<std::uint32_t>(above == kNone || node.skinIndex ? 0 : above);
		parts[*node.meshIndex].push_back(
		    PlaceOf(source, node.skinIndex ? glm::mat4{1.0f} : nodes.placed[index], bone));
	}
	if (parts.empty())
		throw Error(source, "it has no part");

	fastgltf::Asset out;
	out.assetInfo = asset.assetInfo;
	out.extensionsUsed = asset.extensionsUsed;
	if (std::ranges::find(out.extensionsUsed, kInstancing) == out.extensionsUsed.end())
		out.extensionsUsed.emplace_back(kInstancing);
	out.images = asset.images;
	out.materials = asset.materials;
	out.samplers = asset.samplers;
	out.textures = asset.textures;
	GltfBuilder builder{out};

	std::vector<Surface> merged;
	for (const auto &[mesh, places] : parts)
	{
		const auto found = far.find(std::string_view{asset.meshes[mesh].name});
		const std::vector<Surface> surfaces =
		    SurfacesOf(source, found == far.end() ? mesh : found->second);
		if (found != far.end())
			far.erase(found);
		for (const TreePlace &place : places)
			Merge(merged, surfaces, place);
	}
	if (!far.empty())
		throw Error(source, std::format("node {}{} names no part", kFarNodePrefix, far.begin()->first));

	const auto add = [&](std::string_view name)
	{
		out.nodes.emplace_back().name = name;
		return out.nodes.size() - 1;
	};
	out.nodes[add("tree")].meshIndex = AddMesh(out, builder, "tree", merged);
	const std::size_t firstBone = out.nodes.size();
	fastgltf::Scene partsScene{};
	partsScene.name = kTreePartsScene;
	for (std::size_t bone = 0; bone < bones.size(); ++bone)
	{
		const std::size_t node = add(asset.nodes[joints[bone]].name);
		const std::size_t parent = JointAbove(nodes, joints, joints[bone]);
		const TreePlace rest = PlaceOf(
		    source, parent == kNone ? bones[bone] : glm::inverse(bones[parent]) * bones[bone], 0);
		fastgltf::TRS local;
		local.translation = fastgltf::math::fvec3{rest.at.x, rest.at.y, rest.at.z};
		local.rotation = fastgltf::math::fquat{rest.turn.x, rest.turn.y, rest.turn.z, rest.turn.w};
		out.nodes[node].transform = local;
		if (parent == kNone)
			partsScene.nodeIndices.push_back(node);
		else
			out.nodes[firstBone + parent].children.push_back(node);
	}
	for (const auto &[mesh, places] : parts)
	{
		const std::string name{asset.meshes[mesh].name};
		const std::size_t cooked = AddMesh(out, builder, name, SurfacesOf(source, mesh));
		for (std::uint32_t bone = 0; bone < bones.size(); ++bone)
		{
			std::vector<glm::vec3> at;
			std::vector<glm::vec4> turns;
			std::vector<glm::vec3> scales;
			for (const TreePlace &place : places)
			{
				if (place.bone != bone)
					continue;
				const TreePlace local = PlaceOf(
				    source,
				    glm::inverse(bones[bone]) *
				        TransformOf(place.at, place.turn, glm::vec3{place.scale}),
				    bone);
				at.push_back(local.at);
				turns.emplace_back(local.turn.x, local.turn.y, local.turn.z, local.turn.w);
				scales.emplace_back(local.scale);
			}
			if (at.empty())
				continue;
			using enum fastgltf::AccessorType;
			constexpr auto kFloat = fastgltf::ComponentType::Float;
			const std::size_t node = add(name);
			out.nodes[node].meshIndex = cooked;
			auto &attributes = out.nodes[node].instancingAttributes;
			attributes.push_back({"TRANSLATION", builder.Add(at, Vec3, kFloat)});
			attributes.push_back({"ROTATION", builder.Add(turns, Vec4, kFloat)});
			attributes.push_back({"SCALE", builder.Add(scales, Vec3, kFloat)});
			out.nodes[firstBone + bone].children.push_back(node);
		}
	}
	out.scenes.push_back({{std::size_t{0}}, "tree"});
	out.scenes.push_back(std::move(partsScene));
	out.defaultScene = 0;
	builder.Finish();
	fastgltf::Exporter exporter;
	auto written = exporter.writeGltfBinary(out);
	if (written.error() != fastgltf::Error::None)
		throw Error(
		    source,
		    std::format(
		        "fastgltf could not write it ({})", fastgltf::getErrorMessage(written.error())));
	return std::move(written.get().output);
}


std::vector<TreePart> ReadTree(const GltfFile &file)
{
	const fastgltf::Asset &asset = file.Asset();
	const auto scene = std::ranges::find_if(
	    asset.scenes, [](const fastgltf::Scene &each) { return each.name == kTreePartsScene; });
	std::vector<TreePart> parts;
	if (scene == asset.scenes.end())
		return parts;
	const Hierarchy nodes = HierarchyOf(asset, static_cast<std::size_t>(scene - asset.scenes.begin()));

	// Its bones are the nodes that draw nothing, in the file's order.
	std::vector<std::uint32_t> bones(asset.nodes.size(), 0);
	std::uint32_t bone = 0;
	for (std::size_t node = 0; node < asset.nodes.size(); ++node)
		if (!asset.nodes[node].meshIndex)
			bones[node] = bone++;
	for (std::size_t index = 0; index < asset.nodes.size(); ++index)
	{
		const fastgltf::Node &node = asset.nodes[index];
		if (node.instancingAttributes.empty() || !node.meshIndex || nodes.above[index] == kNone)
			continue;
		std::vector<glm::vec3> at;
		std::vector<glm::vec4> turns;
		std::vector<glm::vec3> scales;
		for (const fastgltf::Attribute &attribute : node.instancingAttributes)
		{
			const fastgltf::Accessor &accessor = asset.accessors[attribute.accessorIndex];
			const std::string_view name{attribute.name};
			if (name == "TRANSLATION")
				at = Read<glm::vec3>(asset, accessor);
			else if (name == "ROTATION")
				turns = Read<glm::vec4>(asset, accessor);
			else if (name == "SCALE")
				scales = Read<glm::vec3>(asset, accessor);
		}
		if (at.empty() || turns.size() != at.size() || scales.size() != at.size())
			throw Error(file, "its parts are not placed by a translation, a rotation and a scale");
		auto part = std::ranges::find(parts, *node.meshIndex, &TreePart::mesh);
		if (part == parts.end())
		{
			parts.emplace_back().mesh = *node.meshIndex;
			part = parts.end() - 1;
		}
		for (std::size_t place = 0; place < at.size(); ++place)
		{
			const glm::quat turn = glm::normalize(
			    glm::quat{turns[place].w, turns[place].x, turns[place].y, turns[place].z});
			part->places.push_back(PlaceOf(
			    file, nodes.placed[index] * TransformOf(at[place], turn, scales[place]),
			    bones[nodes.above[index]]));
		}
	}
	return parts;
}
} // namespace Jettison::Geometry
