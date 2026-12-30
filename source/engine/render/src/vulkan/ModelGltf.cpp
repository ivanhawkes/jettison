#include "vulkan/Model.h"

#include <jettison/core/Log.h>
#include <jettison/geometry/GltfFile.h>
#include <jettison/geometry/Tree.h>
#include <jettison/vfs/FileSystem.h>

#include <fastgltf/core.hpp>
#include <fastgltf/glm_element_traits.hpp>
#include <fastgltf/tools.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <format>
#include <limits>
#include <optional>
#include <span>
#include <stdexcept>
#include <type_traits>
#include <utility>
#include <variant>

#include <glm/gtc/packing.hpp>

#include "RenderLog.h"

namespace Jettison::Render
{
namespace
{
constexpr std::uint32_t kTexCoordComponents = 2;

constexpr std::uint32_t kRgbComponents = 3;

constexpr std::uint32_t kRgbaComponents = 4;


// The primitive's base colour image, and whether it is KTX 2: a cooked file's textures name theirs
// through KHR_texture_basisu alone, with no fallback.
void ReadBaseColorImageData(
    const fastgltf::Asset &asset, const fastgltf::Primitive &primitive, const std::string &path,
    ModelPrimitive &target)
{
	if (!primitive.materialIndex)
		return;
	if (*primitive.materialIndex >= asset.materials.size())
		throw std::runtime_error("glTF material index is out of range: " + path);
	const auto &baseColorTexture = asset.materials[*primitive.materialIndex].pbrData.baseColorTexture;
	if (!baseColorTexture)
		return;
	target.baseColorTexCoord = baseColorTexture->texCoordIndex;
	if (baseColorTexture->textureIndex >= asset.textures.size())
		throw std::runtime_error("glTF base-color texture index is out of range: " + path);
	const auto &texture = asset.textures[baseColorTexture->textureIndex];
	target.baseColorKtx2 = texture.basisuImageIndex.has_value();
	const auto &imageIndex = target.baseColorKtx2 ? texture.basisuImageIndex : texture.imageIndex;
	if (!imageIndex || *imageIndex >= asset.images.size())
		throw std::runtime_error("glTF base-color image is missing: " + path);

	const auto &image = asset.images[*imageIndex];
	const auto imageData = std::visit(
	    [&](const auto &source) -> std::span<const std::byte>
	    {
		    using Source = std::decay_t<decltype(source)>;
		    if constexpr (std::is_same_v<Source, fastgltf::sources::BufferView>)
			    return fastgltf::DefaultBufferDataAdapter{}(asset, source.bufferViewIndex);
		    else if constexpr (std::is_same_v<Source, fastgltf::sources::Array>)
			    return {source.bytes.data(), source.bytes.size_bytes()};
		    else if constexpr (std::is_same_v<Source, fastgltf::sources::Vector>)
			    return {source.bytes.data(), source.bytes.size()};
		    else if constexpr (std::is_same_v<Source, fastgltf::sources::ByteView>)
			    return source.bytes;
		    else
			    return {};
	    },
	    image.data);
	if (imageData.empty())
		throw std::runtime_error("Unsupported glTF base-color image source: " + path);
	target.baseColorImageData.assign(imageData.begin(), imageData.end());
}


// Each of a mesh's sets of a kind as the model stores it, before any is read: the most components any
// primitive's accessor has (a colour's alpha, which is one for an RGB colour), and 16 bits unsigned
// normalised where every primitive that has it has it so, as a cooked file's do, float otherwise.
std::vector<VertexSetStream> SetStreams(
    const fastgltf::Asset &asset, const fastgltf::Mesh &mesh, std::size_t count,
    std::string_view prefix, std::uint32_t components)
{
	std::vector<VertexSetStream> sets(count);
	for (std::size_t set = 0; set < count; ++set)
	{
		sets[set].components = components;
		sets[set].type = VertexSetStream::Type::Unorm16;
		const std::string name = std::format("{}{}", prefix, set);
		for (const auto &primitive : mesh.primitives)
		{
			const auto attribute = primitive.findAttribute(name);
			if (attribute == primitive.attributes.end())
				continue;
			const auto &accessor = asset.accessors[attribute->accessorIndex];
			if (accessor.type == fastgltf::AccessorType::Vec4)
				sets[set].components = kRgbaComponents;
			if (accessor.componentType != fastgltf::ComponentType::UnsignedShort ||
			    !accessor.normalized)
				sets[set].type = VertexSetStream::Type::Float;
		}
	}
	return sets;
}


// Whether a primitive of the mesh lacks the attribute.
bool SomePrimitiveLacks(const fastgltf::Mesh &mesh, const std::string &name)
{
	return std::ranges::any_of(
	    mesh.primitives, [&](const fastgltf::Primitive &primitive)
	    { return primitive.findAttribute(name) == primitive.attributes.end(); });
}


// A primitive's values of a set, appended to the set's: each present one's first two components taken
// through dequant (offset xy, scale zw), missing ones as fill, an RGB colour's alpha one.
void ReadSet(
    const fastgltf::Asset &asset, const fastgltf::Primitive &primitive, const std::string &name,
    std::size_t vertexCount, float fill, const glm::vec4 &dequant, VertexSetStream &set)
{
	const std::size_t first = set.values.size();
	set.values.resize(first + (vertexCount * set.components), fill);
	const auto attribute = primitive.findAttribute(name);
	if (attribute == primitive.attributes.end())
		return;
	const auto &accessor = asset.accessors[attribute->accessorIndex];
	const auto store = [&](const auto &value, std::size_t index)
	{
		for (glm::length_t component = 0; component < value.length(); ++component)
		{
			float stored = value[component];
			constexpr auto kDequantScale = static_cast<glm::length_t>(kTexCoordComponents);
			if (component < kDequantScale)
				stored = dequant[component] + (dequant[component + kDequantScale] * stored);
			set.values[first + (index * set.components) + static_cast<std::size_t>(component)] = stored;
		}
	};
	switch (accessor.type)
	{
		case fastgltf::AccessorType::Vec2:
			fastgltf::iterateAccessorWithIndex<glm::vec2>(asset, accessor, store);
			break;
		case fastgltf::AccessorType::Vec3:
			fastgltf::iterateAccessorWithIndex<glm::vec3>(asset, accessor, store);
			break;
		default: fastgltf::iterateAccessorWithIndex<glm::vec4>(asset, accessor, store); break;
	}
}


// A primitive's morph targets' deltas by vertex, appended to morph's (MorphTargets): a target's
// POSITION, NORMAL and TANGENT, zero where it has none, and a vertex's deltas only of the targets that
// move it, in target order. Sparse or not, as fastgltf's accessor tools read either; only the deltas
// that move a vertex are held, so a sparse target costs its values, as the reader counts it
// (Geometry::GltfFile::Parse), not a delta a vertex.
void ReadTargets(
    const fastgltf::Asset &asset, const fastgltf::Primitive &primitive, std::size_t vertexCount,
    MorphTargets &morph)
{
	constexpr std::array<std::string_view, 3> kMorphed{"POSITION", "NORMAL", "TANGENT"};
	constexpr std::uint32_t kNone = std::numeric_limits<std::uint32_t>::max();

	// Gathered target by target, then placed by vertex in gathering order, so each vertex's stay in
	// target order: a count and a scatter, as the vertices are a dense range already known, where a
	// stable sort took most of a large face's decode (Betty's: 800 ms, and 421 ms so, measured
	// by the render review, 2026-12-09).
	std::vector<std::pair<std::uint32_t, MorphDelta>> moved;
	std::vector<std::uint32_t> slot(vertexCount, kNone);
	for (std::size_t target = 0; target < primitive.targets.size(); ++target)
	{
		const std::size_t first = moved.size();
		const auto &attributes = primitive.targets[target];
		for (std::size_t kind = 0; kind < kMorphed.size(); ++kind)
		{
			const auto attribute =
			    std::ranges::find(attributes, kMorphed[kind], &fastgltf::Attribute::name);
			if (attribute == attributes.end())
				continue;
			fastgltf::iterateAccessorWithIndex<glm::vec3>(
			    asset, asset.accessors[attribute->accessorIndex],
			    [&](glm::vec3 value, std::size_t index)
			    {
				    if (value == glm::vec3{0.0f})
					    return;
				    std::uint32_t &at = slot[index];
				    if (at == kNone)
				    {
					    at = static_cast<std::uint32_t>(moved.size());
					    moved.emplace_back(
					        static_cast<std::uint32_t>(index),
					        MorphDelta{static_cast<std::uint32_t>(target), {}, {}, {}});
				    }
				    MorphDelta &delta = moved[at].second;
				    (kind == 0 ? delta.position : kind == 1 ? delta.normal : delta.tangent) = value;
			    });
		}
		for (std::size_t at = first; at < moved.size(); ++at)
			slot[moved[at].first] = kNone;
	}
	if (morph.first.empty())
		morph.first.push_back(0);

	// slot is each vertex's count, then where its next delta goes.
	std::ranges::fill(slot, 0);
	for (const auto &[vertex, delta] : moved)
		++slot[vertex];
	auto next = static_cast<std::uint32_t>(morph.deltas.size());
	for (std::uint32_t &at : slot)
	{
		const std::uint32_t count = at;
		at = next;
		next += count;
		morph.first.push_back(next);
	}
	morph.deltas.resize(next);
	for (const auto &[vertex, delta] : moved)
		morph.deltas[slot[vertex]++] = delta;
}


// A primitive's vertices, its normals and tangents left zero where the file has none.
std::vector<Vertex> ReadVertices(
    const fastgltf::Asset &asset, const fastgltf::Primitive &primitive, std::size_t skinJoints)
{
	const auto positionAttribute = primitive.findAttribute("POSITION");
	if (positionAttribute == primitive.attributes.end())
		throw std::runtime_error("glTF triangle primitive has no POSITION attribute");

	const auto &positionAccessor = asset.accessors[positionAttribute->accessorIndex];
	std::vector<glm::vec3> positions(positionAccessor.count);
	fastgltf::iterateAccessorWithIndex<glm::vec3>(
	    asset, positionAccessor, [&](glm::vec3 value, std::size_t index) { positions[index] = value; });
	std::vector<glm::vec3> normals(positionAccessor.count, glm::vec3{0.0f});
	if (const auto attribute = primitive.findAttribute("NORMAL");
	    attribute != primitive.attributes.end())
	{
		fastgltf::iterateAccessorWithIndex<glm::vec3>(
		    asset, asset.accessors[attribute->accessorIndex],
		    [&](glm::vec3 value, std::size_t index) { normals[index] = value; });
	}
	std::vector<glm::vec4> tangents(positionAccessor.count, glm::vec4{0.0f});
	if (const auto attribute = primitive.findAttribute("TANGENT");
	    attribute != primitive.attributes.end())
	{
		fastgltf::iterateAccessorWithIndex<glm::vec4>(
		    asset, asset.accessors[attribute->accessorIndex],
		    [&](glm::vec4 value, std::size_t index) { tangents[index] = value; });
	}
	std::vector<glm::u16vec4> joints(positionAccessor.count, glm::u16vec4{0});
	std::vector<glm::vec4> weights(positionAccessor.count, glm::vec4{0.0f});
	std::vector<glm::u16vec4> joints1(positionAccessor.count, glm::u16vec4{0});
	std::vector<glm::vec4> weights1(positionAccessor.count, glm::vec4{0.0f});
	const auto jointsAttribute = primitive.findAttribute("JOINTS_0");
	const auto weightsAttribute = primitive.findAttribute("WEIGHTS_0");
	const auto jointsAttribute1 = primitive.findAttribute("JOINTS_1");
	const auto weightsAttribute1 = primitive.findAttribute("WEIGHTS_1");
	if (skinJoints != 0 && jointsAttribute == primitive.attributes.end())
		throw std::runtime_error("Skinned glTF primitive is missing JOINTS_0 and WEIGHTS_0");
	if ((jointsAttribute == primitive.attributes.end()) !=
	    (weightsAttribute == primitive.attributes.end()))
		throw std::runtime_error("glTF primitive must provide both JOINTS_0 and WEIGHTS_0");
	if ((jointsAttribute1 == primitive.attributes.end()) !=
	    (weightsAttribute1 == primitive.attributes.end()))
		throw std::runtime_error("glTF primitive must provide both JOINTS_1 and WEIGHTS_1");
	if (jointsAttribute1 != primitive.attributes.end() && jointsAttribute == primitive.attributes.end())
		throw std::runtime_error("glTF JOINTS_1 requires JOINTS_0");
	if (jointsAttribute != primitive.attributes.end())
	{
		if (skinJoints == 0)
			throw std::runtime_error("glTF primitive has skin attributes but its node has no skin");
		fastgltf::iterateAccessorWithIndex<glm::u16vec4>(
		    asset, asset.accessors[jointsAttribute->accessorIndex],
		    [&](glm::u16vec4 value, std::size_t index) { joints[index] = value; });
		fastgltf::iterateAccessorWithIndex<glm::vec4>(
		    asset, asset.accessors[weightsAttribute->accessorIndex],
		    [&](glm::vec4 value, std::size_t index) { weights[index] = value; });
		if (jointsAttribute1 != primitive.attributes.end())
		{
			fastgltf::iterateAccessorWithIndex<glm::u16vec4>(
			    asset, asset.accessors[jointsAttribute1->accessorIndex],
			    [&](glm::u16vec4 value, std::size_t index) { joints1[index] = value; });
			fastgltf::iterateAccessorWithIndex<glm::vec4>(
			    asset, asset.accessors[weightsAttribute1->accessorIndex],
			    [&](glm::vec4 value, std::size_t index) { weights1[index] = value; });
		}
	}

	std::vector<Vertex> vertices;
	vertices.reserve(positions.size());
	for (std::size_t index = 0; index < positions.size(); ++index)
	{
		Vertex vertex{};
		vertex.pos = positions[index];
		vertex.normal = normals[index];
		vertex.tangent = tangents[index];
		vertex.joints = glm::uvec4{joints[index]};
		vertex.weights = weights[index];
		vertex.joints1 = glm::uvec4{joints1[index]};
		vertex.weights1 = weights1[index];
		const float weightSum = vertex.weights.x + vertex.weights.y + vertex.weights.z +
		                        vertex.weights.w + vertex.weights1.x + vertex.weights1.y +
		                        vertex.weights1.z + vertex.weights1.w;
		if (weightSum > 0.0f)
		{
			vertex.weights /= weightSum;
			vertex.weights1 /= weightSum;
		}
		if (skinJoints != 0)
		{
			// Indexing a glm vector narrows to its length_type (int), and the joint
			// indices in the vertex are 32-bit unsigned, so the count joins them there
			// rather than narrowing six times per vertex.
			const auto jointCount = static_cast<glm::uvec4::value_type>(skinJoints);
			for (int influence = 0; influence < 4; ++influence)
			{
				if ((vertex.weights[influence] > 0.0f && vertex.joints[influence] >= jointCount) ||
				    (vertex.weights1[influence] > 0.0f && vertex.joints1[influence] >= jointCount))
					throw std::runtime_error("glTF vertex joint index exceeds the skin joint count");

				// The shader reads every influence's joint matrix, weighed or not, so one of no weight
				// is pointed at the first joint rather than past the skin's.
				if (!(vertex.weights[influence] > 0.0f))
					vertex.joints[influence] = 0;
				if (!(vertex.weights1[influence] > 0.0f))
					vertex.joints1[influence] = 0;
			}
		}
		vertices.push_back(vertex);
	}
	return vertices;
}

} // namespace


std::unique_ptr<ModelSet> ModelSet::FromGltf(const Geometry::GltfFile &file)
{
	const fastgltf::Asset &asset = file.Asset();
	const std::string &path = file.Name();

	// For each mesh, the fewest joints of the skins of the nodes drawing it, 0 for one a node draws
	// without a skin: its vertices' joint indices must hold for every node, and the rig that poses
	// them is the animation module's.
	std::vector<std::optional<std::size_t>> skinJoints(asset.meshes.size());
	const std::vector<bool> drawn = Geometry::SceneNodes(asset);
	for (std::size_t nodeIndex = 0; nodeIndex < asset.nodes.size(); ++nodeIndex)
	{
		const fastgltf::Node &node = asset.nodes[nodeIndex];

		// A collision- node's mesh is the collision bake's, never drawn, as the cook strips it.
		if (!node.meshIndex || !drawn[nodeIndex] ||
		    std::string_view{node.name}.starts_with(Geometry::kCollisionNodePrefix))
			continue;
		if (*node.meshIndex >= asset.meshes.size())
			throw std::runtime_error("glTF mesh index is out of range: " + path);
		std::size_t joints = 0;
		if (node.skinIndex)
		{
			if (*node.skinIndex >= asset.skins.size())
				throw std::runtime_error("glTF skin index is out of range: " + path);
			joints = asset.skins[*node.skinIndex].joints.size();
		}
		std::optional<std::size_t> &fewest = skinJoints[*node.meshIndex];
		fewest = std::min(fewest.value_or(joints), joints);
	}
	const auto first =
	    std::ranges::find_if(skinJoints, [](const auto &joints) { return joints.has_value(); });
	if (first == skinJoints.end())
		throw std::runtime_error("glTF model has no mesh node: " + path);
	const auto whole = static_cast<std::size_t>(first - skinJoints.begin());
	const std::vector<Geometry::TreePart> tree = Geometry::ReadTree(file);
	for (const Geometry::TreePart &part : tree)
		skinJoints.at(part.mesh) = 0;

	// A model is named as its file, with its mesh's index when the file has several.
	auto pSet = std::make_unique<ModelSet>();
	pSet->source = file.Stamp();
	pSet->meshes.resize(asset.meshes.size());
	for (std::size_t mesh = 0; mesh < asset.meshes.size(); ++mesh)
		if (skinJoints[mesh] && !file.IsFollowed(mesh))
			pSet->meshes[mesh] = Model::FromGltf(
			    file, mesh, *skinJoints[mesh],
			    asset.meshes.size() == 1 ? path : std::format("{}#{}", path, mesh));
	// The whole is a part that stands there once, so that the wind has it as it has them.
	if (!tree.empty())
		pSet->meshes[whole]->m_places.push_back(
		    {glm::vec3{0.0f}, 1.0f, glm::uvec2{0u, glm::packSnorm2x16({0.0f, 1.0f})}, glm::uvec2{0u}});
	for (const Geometry::TreePart &part : tree)
	{
		Model &model = *pSet->meshes[part.mesh];
		for (const Geometry::TreePlace &place : part.places)
			model.m_places.push_back(
			    {place.at, place.scale,
			     glm::uvec2{
			         glm::packSnorm2x16({place.turn.x, place.turn.y}),
			         glm::packSnorm2x16({place.turn.z, place.turn.w})},
			     glm::uvec2{0u}});
		pSet->meshes[whole]->m_parts.push_back(&model);
	}
	if (!tree.empty())
	{
		pSet->meshes[whole]->MeasureTree();
		pSet->meshes[whole]->m_pictures = Geometry::TreePicturesPath(path);
	}

	// Each authored level knows its group, so a draw of it finds the level its group is drawn at
	// without the set: every member's mesh is drawn by its node alone (Geometry::FindLevelGroups).
	const std::span<const Geometry::NodeLevelGroup> groups = file.LevelGroups();
	for (std::size_t group = 0; group < groups.size(); ++group)
	{
		std::vector<ModelLod> lods;
		lods.reserve(groups[group].errors.size());
		for (const float error : groups[group].errors)
			lods.push_back({0, 0, error});
		for (std::size_t level = 0; level < groups[group].nodes.size(); ++level)
		{
			const auto &mesh = asset.nodes[groups[group].nodes[level]].meshIndex;
			Model *pModel = mesh ? pSet->meshes[*mesh].get() : nullptr;
			if (pModel == nullptr)
				continue;
			pModel->m_levelGroup = static_cast<std::uint32_t>(group);
			pModel->m_groupLevel = static_cast<std::uint32_t>(level);
			pModel->m_groupLods = lods;
		}
	}
	if (file.CookKey().empty())
		Core::Log(
		    Core::Severity::Warning, kRender,
		    "model {} was not cooked, so it draws as one level of detail, with its own base-colour "
		    "images rather than library materials; cook it with jettison_cook",
		    path);
	return pSet;
}


void Model::MeasureTree()
{
	std::vector<glm::vec3> corners;
	const ModelLod &finest = m_lods.front();
	for (std::uint32_t index = 0; index < finest.primitiveCount; ++index)
	{
		const ModelPrimitive &primitive = m_primitives.at(finest.firstPrimitive + index);
		for (const std::uint32_t vertex :
		     std::span{m_indices}.subspan(primitive.firstIndex, primitive.indexCount))
			corners.push_back(m_vertices[vertex].pos);
	}
	m_canopy = MeasureCanopy(corners);
	if (!corners.empty())
		m_grain = std::sqrt(2.0f * m_canopy.area / (static_cast<float>(corners.size()) / 3.0f));
}


void Model::ReadGltf(const Geometry::GltfFile &file, std::size_t meshIndex, std::size_t skinJoints)
{
	const fastgltf::Asset &asset = file.Asset();
	const std::string &path = file.Name();

	struct ReadPrimitive
	{
		std::size_t vertexOffset{};
		std::size_t vertexCount{};
	};

	// Whether each vertex's normal is made here, its file having none.
	std::vector<bool> madeNormals;

	// Each set's values for every vertex, as the vertices are read; a primitive without one has zeros
	// for a texture coordinate and white for a colour, as glTF reads a missing COLOR_0.
	const auto &mesh = asset.meshes[meshIndex];
	const Geometry::Garment *pGarment = file.GarmentOf(meshIndex);
	std::optional<Geometry::GarmentSurface> followed;
	if (const auto other = file.Follows(meshIndex))
		followed.emplace(*file.GarmentOf(*other));
	const Geometry::MeshSets &sets = file.Sets(meshIndex);
	m_texCoordSets = SetStreams(asset, mesh, sets.texCoords.size(), "TEXCOORD_", kTexCoordComponents);
	m_colorSets = SetStreams(asset, mesh, sets.colors.size(), "COLOR_", kRgbComponents);

	// A set some primitive lacks is taken back to its range here, as floats, since its zeros would
	// otherwise be read through the range's offset as the set's least value; a cooked file's other sets
	// keep their 16 bits and are taken back in the vertex stage.
	const glm::vec4 identity = VertexSetStream{}.dequant;
	std::vector<glm::vec4> readDequant(sets.texCoords.size(), identity);
	for (std::size_t set = 0; set < sets.texCoords.size(); ++set)
	{
		const Geometry::TexCoordSet &texCoords = sets.texCoords[set];
		m_texCoordRoles.push_back(texCoords.role);
		const glm::vec4 dequant{
		    texCoords.offset[0], texCoords.offset[1], texCoords.scale[0], texCoords.scale[1]};
		if (SomePrimitiveLacks(mesh, std::format("TEXCOORD_{}", set)))
		{
			readDequant[set] = dequant;
			m_texCoordSets[set].type = VertexSetStream::Type::Float;
		}
		else
			m_texCoordSets[set].dequant = dequant;
	}
	m_colorRoles = sets.colors;
	m_morph.targets =
	    mesh.primitives.empty() ? 0 : static_cast<std::uint32_t>(mesh.primitives[0].targets.size());

	// Every level has the finest's materials, which the material cache makes from its primitives.
	const auto levels = file.Levels(meshIndex);
	const std::vector<std::size_t> sharing = Geometry::FirstSharing(mesh);
	std::vector<ReadPrimitive> read(mesh.primitives.size());
	for (std::size_t at = 0; at < mesh.primitives.size(); ++at)
	{
		const fastgltf::Primitive &primitive = mesh.primitives[at];
		if (primitive.type != fastgltf::PrimitiveType::Triangles)
			throw std::runtime_error("Only triangle glTF primitives are supported: " + path);
		ModelPrimitive modelPrimitive;
		modelPrimitive.firstIndex = static_cast<uint32_t>(m_indices.size());

		// A cooked file's material binds a library material, and its own values are not read.
		if (m_primitives.size() < levels.front().primitiveCount)
		{
			const std::string library = primitive.materialIndex
			                                ? file.LibraryMaterial(*primitive.materialIndex)
			                                : std::string{};
			if (library.empty())
				ReadBaseColorImageData(asset, primitive, path, modelPrimitive);
			else if (!Vfs::FileSystem::IsValidPath(library))
				throw std::runtime_error(
				    std::format(
				        "glTF model's library material '{}' is not a virtual path: {}", library, path));
			else
				modelPrimitive.material = library;
		}

		// Primitives that share their vertices, as a cooked file's levels do, read them once.
		if (sharing[at] == at)
		{
			std::vector<Vertex> vertices = ReadVertices(asset, primitive, skinJoints);

			// What hangs free of a garment is posed by a joint of its own (Animation::StepGarments).
			if (pGarment != nullptr)
				for (Vertex &vertex : vertices)
					if (const auto joint = pGarment->JointAt(vertex.pos))
					{
						vertex.joints = glm::uvec4{*joint, 0, 0, 0};
						vertex.weights = glm::vec4{1.0f, 0.0f, 0.0f, 0.0f};
						vertex.joints1 = glm::uvec4{0};
						vertex.weights1 = glm::vec4{0.0f};
					}

			// A finished mesh goes with the cloth's surface where that hangs free, by its vertices'
			// joints.
			if (followed)
				for (Vertex &vertex : vertices)
					if (const Geometry::GarmentHold hold = followed->At(vertex.pos); hold.free)
					{
						vertex.joints = glm::uvec4{hold.joints[0], hold.joints[1], hold.joints[2], 0};
						vertex.weights =
						    glm::vec4{hold.shares[0], hold.shares[1], hold.shares[2], 0.0f};
						vertex.joints1 = glm::uvec4{0};
						vertex.weights1 = glm::vec4{0.0f};
					}
			for (std::size_t set = 0; set < m_texCoordSets.size(); ++set)
				ReadSet(
				    asset, primitive, std::format("TEXCOORD_{}", set), vertices.size(), 0.0f,
				    readDequant[set], m_texCoordSets[set]);
			for (std::size_t set = 0; set < m_colorSets.size(); ++set)
				ReadSet(
				    asset, primitive, std::format("COLOR_{}", set), vertices.size(), 1.0f, identity,
				    m_colorSets[set]);
			if (m_morph.targets != 0)
				ReadTargets(asset, primitive, vertices.size(), m_morph);
			read[at] = {m_vertices.size(), vertices.size()};
			m_vertices.insert(m_vertices.end(), vertices.begin(), vertices.end());
			madeNormals.resize(
			    m_vertices.size(), primitive.findAttribute("NORMAL") == primitive.attributes.end());
		}
		const auto [vertexOffset, vertexCount] = read[sharing[at]];

		if (primitive.indicesAccessor)
		{
			const auto &indicesAccessor = asset.accessors[*primitive.indicesAccessor];
			fastgltf::iterateAccessor<std::uint32_t>(
			    asset, indicesAccessor,
			    [&](std::uint32_t index)
			    {
				    if (index >= vertexCount)
					    throw std::runtime_error("glTF mesh index is out of range");
				    m_indices.push_back(static_cast<std::uint32_t>(vertexOffset + index));
			    });
		}
		else
		{
			for (std::size_t index = 0; index < vertexCount; ++index)
				m_indices.push_back(static_cast<std::uint32_t>(vertexOffset + index));
		}
		modelPrimitive.indexCount = static_cast<uint32_t>(m_indices.size()) - modelPrimitive.firstIndex;
		m_primitives.push_back(std::move(modelPrimitive));
	}

	// Each made normal is its vertex's triangles' face normals summed, as the cook makes them
	// (geometry's Cook.cpp), so a cooked and an uncooked file shade alike.
	for (std::size_t index = 0; index + 2 < m_indices.size(); index += 3)
	{
		const std::array corners{m_indices[index], m_indices[index + 1], m_indices[index + 2]};
		const glm::vec3 faceNormal = glm::cross(
		    m_vertices[corners[1]].pos - m_vertices[corners[0]].pos,
		    m_vertices[corners[2]].pos - m_vertices[corners[0]].pos);
		for (const std::uint32_t corner : corners)
			if (madeNormals[corner])
				m_vertices[corner].normal += faceNormal;
	}
	for (Vertex &vertex : m_vertices)
	{
		if (glm::dot(vertex.normal, vertex.normal) == 0.0f)
			vertex.normal = {0.0f, 0.0f, 1.0f};
		else
			vertex.normal = glm::normalize(vertex.normal);
	}

	for (const Geometry::MeshLevel &level : levels)
		m_lods.push_back({level.firstPrimitive, level.primitiveCount, level.error, level.stray});
	m_rayLod = file.RayTracingLevel(meshIndex);
	Finish();
}
} // namespace Jettison::Render
