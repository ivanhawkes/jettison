#include <jettison/geometry/Tree.h>

#include <fastgltf/core.hpp>
#include <fastgltf/glm_element_traits.hpp>
#include <fastgltf/tools.hpp>

#include <algorithm>
#include <cmath>
#include <format>
#include <functional>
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

#include "GeometryLog.h"
#include <jettison/core/Log.h>
#include <jettison/geometry/GltfBuilder.h>

namespace Jettison::Geometry
{
namespace
{
constexpr std::string_view kInstancing = "EXT_mesh_gpu_instancing";

// How far a place's scales along its axes may be from each other, as a share.
constexpr float kScaleTolerance = 0.01f;

// How far the area of a tree far off may be from its parts', as a share, before the cook warns.
constexpr double kAreaTolerance = 0.1;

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


// Each node's transform in the model's space.
std::vector<glm::mat4> PlacedOf(const fastgltf::Asset &asset, std::size_t scene)
{
	std::vector<glm::mat4> placed(asset.nodes.size(), glm::mat4{1.0f});
	std::vector<bool> met(asset.nodes.size(), false);
	std::vector<std::size_t> pending;
	for (const std::size_t root : asset.scenes[scene].nodeIndices)
	{
		placed[root] = TransformOf(asset.nodes[root]);
		pending.push_back(root);
	}
	while (!pending.empty())
	{
		const std::size_t node = pending.back();
		pending.pop_back();
		for (const std::size_t child : asset.nodes[node].children)
		{
			// Met once, so a cycle ends.
			if (met[child])
				continue;
			met[child] = true;
			placed[child] = placed[node] * TransformOf(asset.nodes[child]);
			pending.push_back(child);
		}
	}
	return placed;
}


TreePlace PlaceOf(const GltfFile &file, const glm::mat4 &transform)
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
	    scale};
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


double AreaOf(const std::vector<Surface> &surfaces)
{
	double area = 0.0;
	for (const Surface &surface : surfaces)
		for (std::size_t corner = 0; corner + 2 < surface.indices.size(); corner += 3)
		{
			const glm::vec3 &first = surface.positions.at(surface.indices[corner]);
			area += 0.5 * double{glm::length(
			                  glm::cross(
			                      surface.positions.at(surface.indices[corner + 1]) - first,
			                      surface.positions.at(surface.indices[corner + 2]) - first))};
		}
	return area;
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

} // namespace


std::vector<std::byte> WriteTree(const GltfFile &source)
{
	const fastgltf::Asset &asset = source.Asset();
	if (asset.scenes.empty())
		throw Error(source, "it has no scene");
	for (const fastgltf::Image &image : asset.images)
		if (!std::holds_alternative<fastgltf::sources::URI>(image.data))
			throw Error(source, "its images are within it; export them as files");
	const std::vector<glm::mat4> placed = PlacedOf(asset, asset.defaultScene.value_or(0));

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
		parts[*node.meshIndex].push_back(
		    PlaceOf(source, node.skinIndex ? glm::mat4{1.0f} : placed[index]));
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
	double area = 0.0;
	double farArea = 0.0;
	for (const auto &[mesh, places] : parts)
	{
		const auto found = far.find(std::string_view{asset.meshes[mesh].name});
		const double partArea = AreaOf(SurfacesOf(source, mesh));
		const std::vector<Surface> surfaces =
		    SurfacesOf(source, found == far.end() ? mesh : found->second);
		if (found != far.end())
			far.erase(found);
		for (const TreePlace &place : places)
		{
			Merge(merged, surfaces, place);
			area += partArea * place.scale * place.scale;
			farArea += AreaOf(surfaces) * place.scale * place.scale;
		}
	}
	if (std::abs(farArea - area) > kAreaTolerance * area)
		Core::Log(
		    Core::Severity::Warning, kGeometry,
		    "Tree {}: its parts are {:.1f} m2 and what stands for them far off, which rays meet, "
		    "{:.1f}: "
		    "the light under it is wrong by as much; make its leaves {:.2f} times as large",
		    source.Name(), area, farArea, std::sqrt(area / std::max(farArea, 1e-9)));
	if (!far.empty())
		throw Error(source, std::format("node {}{} names no part", kFarNodePrefix, far.begin()->first));

	const auto add = [&](std::string_view name)
	{
		out.nodes.emplace_back().name = name;
		return out.nodes.size() - 1;
	};
	out.nodes[add("tree")].meshIndex = AddMesh(out, builder, "tree", merged);
	fastgltf::Scene partsScene{};
	partsScene.name = kTreePartsScene;
	for (const auto &[mesh, places] : parts)
	{
		const std::string name{asset.meshes[mesh].name};
		std::vector<glm::vec3> at;
		std::vector<glm::vec4> turns;
		std::vector<glm::vec3> scales;
		for (const TreePlace &place : places)
		{
			at.push_back(place.at);
			turns.emplace_back(place.turn.x, place.turn.y, place.turn.z, place.turn.w);
			scales.emplace_back(place.scale);
		}
		using enum fastgltf::AccessorType;
		constexpr auto kFloat = fastgltf::ComponentType::Float;
		const std::size_t node = add(name);
		out.nodes[node].meshIndex = AddMesh(out, builder, name, SurfacesOf(source, mesh));
		auto &attributes = out.nodes[node].instancingAttributes;
		attributes.push_back({"TRANSLATION", builder.Add(at, Vec3, kFloat)});
		attributes.push_back({"ROTATION", builder.Add(turns, Vec4, kFloat)});
		attributes.push_back({"SCALE", builder.Add(scales, Vec3, kFloat)});
		partsScene.nodeIndices.push_back(node);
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


std::string TreePicturesPath(std::string_view model)
{
	return std::format("{}--pictures.material.yaml", model.substr(0, model.rfind('.')));
}


std::vector<TreePart> ReadTree(const GltfFile &file)
{
	const fastgltf::Asset &asset = file.Asset();
	const auto scene = std::ranges::find_if(
	    asset.scenes, [](const fastgltf::Scene &each) { return each.name == kTreePartsScene; });
	std::vector<TreePart> parts;
	if (scene == asset.scenes.end())
		return parts;
	for (const std::size_t index : scene->nodeIndices)
	{
		const fastgltf::Node &node = asset.nodes[index];
		if (node.instancingAttributes.empty() || !node.meshIndex)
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
		TreePart &part = parts.emplace_back();
		part.mesh = *node.meshIndex;
		for (std::size_t place = 0; place < at.size(); ++place)
		{
			const glm::quat turn = glm::normalize(
			    glm::quat{turns[place].w, turns[place].x, turns[place].y, turns[place].z});
			part.places.push_back(PlaceOf(file, TransformOf(at[place], turn, scales[place])));
		}
	}
	return parts;
}
} // namespace Jettison::Geometry
