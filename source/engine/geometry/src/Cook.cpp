#include <jettison/geometry/Cook.h>

#include "Extras.h"
#include "LevelError.h"

#include <fastgltf/core.hpp>
#include <fastgltf/glm_element_traits.hpp>
#include <fastgltf/tools.hpp>
#include <glm/glm.hpp>
#include <meshoptimizer.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <format>
#include <limits>
#include <map>
#include <numeric>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <type_traits>
#include <utility>
#include <variant>

#include <jettison/core/Log.h>
#include <jettison/geometry/GltfFile.h>
#include <jettison/geometry/MaterialValues.h>
#include <jettison/geometry/Thickness.h>
#include <jettison/math/Tangents.h>

namespace Jettison::Geometry
{
namespace
{
// glTF aligns an accessor to its component's size; 4 bytes is the largest the cook stores.
constexpr std::size_t kAlignment = 4;

// The binary chunk, which holds every view's stored bytes, compressed or not.
constexpr std::size_t kBinBuffer = 0;

// The fallback buffer that compressed views decode into: it has a length and no bytes.
constexpr std::size_t kFallbackBuffer = 1;

// EXT_meshopt_compression's vertex codec is version 0; version 1 is KHR_meshopt_compression's, which
// fastgltf 1.0.1 cannot write. Version 0 has one compression level, so the level passed is unused.
constexpr int kVertexCodecVersion = 0;

constexpr int kVertexCodecLevel = 2;

// A level that keeps more than this share of the last level's triangles costs its memory and saves
// little drawing, so it ends the levels.
constexpr double kLeastReduction = 0.9;

// The most vertices 16-bit indices are written for: glTF forbids an index of 65535, its type's largest
// value, which some APIs read as a primitive restart, so the largest index is then 65534.
constexpr std::size_t kMaxShortIndexVertices = std::numeric_limits<std::uint16_t>::max();

constexpr float kSnorm16 = 32767.0f;

constexpr float kUnorm16 = 65535.0f;

constexpr float kMaxByteJoint = 255.0f;

// A morph target's POSITION, NORMAL and TANGENT are each three: a tangent's sign does not morph.
constexpr std::uint32_t kTargetComponents = 3;

constexpr Core::Category kGeometry{"geometry"};

constexpr std::string_view kGenerator = "Jettison's cook (jettison_cook)";

constexpr std::array kCookExtensions{
    std::string_view{"EXT_meshopt_compression"}, std::string_view{"KHR_mesh_quantization"}};

// fastgltf writes a texture's KHR_texture_basisu source but lists the extension only as the asset's
// extensionsUsed says, so the cook adds it.
constexpr std::array kKtxExtensions{std::string_view{"KHR_texture_basisu"}};


std::runtime_error Error(const GltfFile &source, std::string_view what)
{
	return std::runtime_error(std::format("Cannot cook {}: {}", source.Name(), what));
}


std::size_t AlignUp(std::size_t value)
{
	return (value + kAlignment - 1) / kAlignment * kAlignment;
}


// A vertex attribute as float components, whatever its stored type: the unit the cook works in. A
// joint index is a float exactly, as glTF's are at most 16 bits.
struct Stream
{
	std::string name;
	std::uint32_t components{};
	std::vector<float> values;
};

struct Primitive
{
	const fastgltf::Primitive *pSource{};

	// POSITION first, which the simplifier reads, then the source's others in its order.
	std::vector<Stream> streams;

	// Each morph target's deltas, of the attributes the readers take (POSITION, NORMAL, TANGENT), a
	// delta a vertex, remapped with the vertices wherever they are.
	std::vector<std::vector<Stream>> targets;
	std::vector<std::uint32_t> indices;
	std::size_t vertexCount{};
};

// One level's indices per primitive, into the finest level's vertices, and its error.
struct Level
{
	std::vector<std::vector<std::uint32_t>> indices;
	float error{};
};


Stream *FindStream(std::vector<Stream> &streams, std::string_view name)
{
	const auto found = std::ranges::find(streams, name, &Stream::name);
	return found == streams.end() ? nullptr : &*found;
}


// Every stream of the primitive, its targets' with its own, which a reorder of its vertices moves
// alike.
template <typename Function> void ForEachStream(Primitive &primitive, Function function)
{
	for (Stream &stream : primitive.streams)
		function(stream);
	for (std::vector<Stream> &target : primitive.targets)
		for (Stream &stream : target)
			function(stream);
}


std::uint32_t Components(const GltfFile &source, fastgltf::AccessorType type)
{
	const auto components = static_cast<std::uint32_t>(fastgltf::getNumComponents(type));
	const bool matrix = type == fastgltf::AccessorType::Mat2 || type == fastgltf::AccessorType::Mat3;
	if (matrix)
		throw Error(source, "an accessor is a 2x2 or 3x3 matrix, which the cook does not copy");
	return components;
}


template <typename Element>
void ReadElements(
    const fastgltf::Asset &asset, const fastgltf::Accessor &accessor, std::vector<float> &values)
{
	fastgltf::iterateAccessorWithIndex<Element>(
	    asset, accessor,
	    [&](const Element &element, std::size_t index)
	    {
		    std::memcpy(
		        values.data() + (index * sizeof(Element) / sizeof(float)), &element, sizeof(Element));
	    });
}


std::vector<float> ReadFloats(const GltfFile &source, const fastgltf::Accessor &accessor)
{
	const auto &asset = source.Asset();
	const std::uint32_t components = Components(source, accessor.type);
	std::vector<float> values(accessor.count * components);
	switch (components)
	{
		case 1: ReadElements<float>(asset, accessor, values); break;
		case 2: ReadElements<glm::vec2>(asset, accessor, values); break;
		case 3: ReadElements<glm::vec3>(asset, accessor, values); break;
		case 4: ReadElements<glm::vec4>(asset, accessor, values); break;
		default: ReadElements<glm::mat4>(asset, accessor, values); break;
	}
	return values;
}


Primitive ReadPrimitive(const GltfFile &source, const fastgltf::Primitive &primitive)
{
	const auto &asset = source.Asset();
	if (primitive.type != fastgltf::PrimitiveType::Triangles)
		throw Error(source, "a primitive is not triangles");
	const auto position = primitive.findAttribute("POSITION");
	if (position == primitive.attributes.end())
		throw Error(source, "a primitive has no POSITION");

	Primitive read;
	read.pSource = &primitive;
	read.vertexCount = asset.accessors.at(position->accessorIndex).count;
	std::vector<const fastgltf::Attribute *> attributes{&*position};
	for (const auto &attribute : primitive.attributes)
		if (&attribute != &*position)
			attributes.push_back(&attribute);
	for (const fastgltf::Attribute *pAttribute : attributes)
	{
		const auto &accessor = asset.accessors.at(pAttribute->accessorIndex);
		if (accessor.count != read.vertexCount)
			throw Error(
			    source, std::format(
			                "attribute {} has {} values for {} vertices", pAttribute->name,
			                accessor.count, read.vertexCount));
		const std::uint32_t components = Components(source, accessor.type);
		if (components > 4)
			throw Error(source, std::format("attribute {} is a matrix", pAttribute->name));
		read.streams.push_back({pAttribute->name, components, ReadFloats(source, accessor)});
	}

	// A target's sparse accessors are read whole, a delta a vertex; CookModel has held their counts
	// to the reader's limit.
	for (const auto &target : primitive.targets)
	{
		auto &streams = read.targets.emplace_back();
		for (const std::string_view name : {"POSITION", "NORMAL", "TANGENT"})
			if (const auto attribute = std::ranges::find(target, name, &fastgltf::Attribute::name);
			    attribute != target.end())
				streams.push_back(
				    {std::string{name}, kTargetComponents,
				     ReadFloats(source, asset.accessors.at(attribute->accessorIndex))});
	}

	if (primitive.indicesAccessor)
	{
		const auto &accessor = asset.accessors.at(*primitive.indicesAccessor);
		read.indices.reserve(accessor.count);
		fastgltf::iterateAccessor<std::uint32_t>(
		    asset, accessor, [&](std::uint32_t index) { read.indices.push_back(index); });
		if (std::ranges::any_of(
		        read.indices, [&](std::uint32_t index) { return index >= read.vertexCount; }))
			throw Error(source, "an index is out of its primitive's vertices");
	}
	else
	{
		read.indices.resize(read.vertexCount);
		std::iota(read.indices.begin(), read.indices.end(), 0u);
	}
	if (read.indices.size() % 3 != 0)
		throw Error(source, "a primitive's indices are not whole triangles");
	return read;
}


glm::vec3 Vec3At(const Stream &stream, std::size_t vertex)
{
	return {
	    stream.values[vertex * 3], stream.values[(vertex * 3) + 1], stream.values[(vertex * 3) + 2]};
}


// shortcut: a target of a primitive given normals here has no normal deltas; make them from its shape
// as these are once an asset morphs without its own (Blender exports them).
// The renderer's normals for primitives with none (render's ModelGltf.cpp): each vertex's triangles'
// face normals summed, over the mesh's primitives that share its vertices (sharing, FirstSharing's) in
// their order, so a cooked and an uncooked file shade alike. Summed once for each set of sharing
// primitives, each given a copy, and before any primitive's vertices are reordered, so the sharing
// primitives' indices are into the same vertices.
void AddNormals(std::vector<Primitive> &primitives, std::span<const std::size_t> sharing)
{
	std::map<std::size_t, std::vector<glm::vec3>> sums;
	for (std::size_t index = 0; index < primitives.size(); ++index)
	{
		const Primitive &primitive = primitives[index];
		if (FindStream(primitives[index].streams, "NORMAL"))
			continue;
		const Stream &positions = primitive.streams.front();
		auto &normals =
		    sums.try_emplace(sharing[index], primitive.vertexCount, glm::vec3{0.0f}).first->second;
		for (std::size_t corner = 0; corner + 2 < primitive.indices.size(); corner += 3)
		{
			const std::uint32_t a = primitive.indices[corner];
			const std::uint32_t b = primitive.indices[corner + 1];
			const std::uint32_t c = primitive.indices[corner + 2];
			const glm::vec3 face = glm::cross(
			    Vec3At(positions, b) - Vec3At(positions, a),
			    Vec3At(positions, c) - Vec3At(positions, a));
			normals[a] += face;
			normals[b] += face;
			normals[c] += face;
		}
	}
	for (auto &[first, normals] : sums)
		for (glm::vec3 &normal : normals)
			normal = glm::dot(normal, normal) > 0.0f ? glm::normalize(normal) : glm::vec3{0, 0, 1};
	for (std::size_t index = 0; index < primitives.size(); ++index)
		if (const auto found = sums.find(sharing[index]); found != sums.end())
		{
			const std::vector<glm::vec3> &normals = found->second;
			Stream stream{"NORMAL", 3, std::vector<float>(normals.size() * 3)};
			std::memcpy(stream.values.data(), normals.data(), stream.values.size() * sizeof(float));
			primitives[index].streams.push_back(std::move(stream));
		}
}


// The thickness behind each vertex of every primitive (J105), against the triangles of all of them,
// as a colour set of its own, the thickness in metres in red: before any primitive's vertices are
// reordered, which moves it with the rest.
void AddThickness(std::vector<Primitive> &primitives, std::size_t set)
{
	std::vector<glm::vec3> triangles;
	std::size_t corners = 0;
	for (const Primitive &primitive : primitives)
		corners += primitive.indices.size();
	triangles.reserve(corners);
	for (const Primitive &primitive : primitives)
		for (const std::uint32_t index : primitive.indices)
			triangles.push_back(Vec3At(primitive.streams.front(), index));
	for (Primitive &primitive : primitives)
	{
		std::vector<glm::vec3> points(primitive.vertexCount);
		std::vector<glm::vec3> normals(primitive.vertexCount);
		const Stream &normalStream = *FindStream(primitive.streams, "NORMAL");
		for (std::size_t vertex = 0; vertex < primitive.vertexCount; ++vertex)
		{
			points[vertex] = Vec3At(primitive.streams.front(), vertex);
			normals[vertex] = Vec3At(normalStream, vertex);
		}
		const std::vector<float> thickness = BakeThickness(points, normals, triangles);
		Stream stream{std::format("COLOR_{}", set), 3, std::vector<float>(primitive.vertexCount * 3)};
		for (std::size_t vertex = 0; vertex < primitive.vertexCount; ++vertex)
			stream.values[vertex * 3] = thickness[vertex];
		primitive.streams.push_back(std::move(stream));
	}
}


// MikkTSpace's tangents on the set the primitive's normal map reads (TangentSet), for a primitive with
// none of its own.
void AddTangents(const GltfFile &source, Primitive &primitive, std::size_t set)
{
	Stream *pNormals = FindStream(primitive.streams, "NORMAL");
	Stream *pTexCoords = FindStream(primitive.streams, std::format("TEXCOORD_{}", set));
	if (FindStream(primitive.streams, "TANGENT") || !pNormals || !pTexCoords ||
	    pTexCoords->components != 2)
		return;

	const auto asVectors = []<typename Vector>(const Stream &stream, std::type_identity<Vector>)
	{
		std::vector<Vector> vectors(stream.values.size() / stream.components);
		std::memcpy(vectors.data(), stream.values.data(), stream.values.size() * sizeof(float));
		return vectors;
	};
	const auto positions = asVectors(primitive.streams.front(), std::type_identity<glm::vec3>{});
	const auto normals = asVectors(*pNormals, std::type_identity<glm::vec3>{});
	const auto texCoords = asVectors(*pTexCoords, std::type_identity<glm::vec2>{});
	Math::TangentMesh tangents;
	try
	{
		tangents = Math::GenerateTangents(positions, normals, texCoords, primitive.indices);
	}
	catch (const std::invalid_argument &error)
	{
		throw Error(source, error.what());
	}

	ForEachStream(
	    primitive,
	    [&](Stream &stream)
	    {
		    std::vector<float> values(tangents.sourceVertices.size() * stream.components);
		    for (std::size_t vertex = 0; vertex < tangents.sourceVertices.size(); ++vertex)
			    std::memcpy(
			        values.data() + (vertex * stream.components),
			        stream.values.data() +
			            (std::size_t{tangents.sourceVertices[vertex]} * stream.components),
			        stream.components * sizeof(float));
		    stream.values = std::move(values);
	    });

	// glTF's V runs down the image and its normal maps' green up it, so its bitangent follows
	// decreasing V, as Blender's exporter's does, where MikkTSpace's follows increasing V: the sign
	// turns over, which is what flipping V before the tangents are made does and leaves the rest.
	for (glm::vec4 &tangent : tangents.tangents)
		tangent.w = -tangent.w;
	Stream stream{"TANGENT", 4, std::vector<float>(tangents.tangents.size() * 4)};
	std::memcpy(stream.values.data(), tangents.tangents.data(), stream.values.size() * sizeof(float));
	primitive.streams.push_back(std::move(stream));
	primitive.indices = std::move(tangents.indices);
	primitive.vertexCount = tangents.sourceVertices.size();
}


// The tangent deltas of the targets that have none, as Blender exports by default
// (export_morph_tangent off): MikkTSpace's tangents of the target's shape less the base's, both made
// over the primitive's vertices as they are, so a target's tangent moves only as its shape does,
// whatever tangents the base was given. A vertex MikkTSpace would split on a shape takes the first of
// its tangents: the targets' vertices are the base's. Made on the set the base's tangents are; none
// for a primitive without tangents, normals or that set.
void AddTargetTangents(const GltfFile &source, Primitive &primitive, std::size_t set)
{
	const Stream *pNormals = FindStream(primitive.streams, "NORMAL");
	const Stream *pTexCoords = FindStream(primitive.streams, std::format("TEXCOORD_{}", set));
	if (!FindStream(primitive.streams, "TANGENT") || !pNormals || !pTexCoords ||
	    pTexCoords->components != 2)
		return;
	const auto vectors = []<typename Vector>(const Stream &stream, std::type_identity<Vector>)
	{
		std::vector<Vector> read(stream.values.size() / stream.components);
		std::memcpy(read.data(), stream.values.data(), stream.values.size() * sizeof(float));
		return read;
	};
	const auto positions = vectors(primitive.streams.front(), std::type_identity<glm::vec3>{});
	const auto normals = vectors(*pNormals, std::type_identity<glm::vec3>{});
	const auto texCoords = vectors(*pTexCoords, std::type_identity<glm::vec2>{});
	const auto tangents = [&](std::span<const glm::vec3> shape, std::span<const glm::vec3> shading)
	{
		Math::TangentMesh made;
		try
		{
			made = Math::GenerateTangents(shape, shading, texCoords, primitive.indices);
		}
		catch (const std::invalid_argument &error)
		{
			throw Error(source, error.what());
		}
		std::vector<glm::vec3> byVertex(primitive.vertexCount, glm::vec3{0.0f});
		std::vector<bool> taken(primitive.vertexCount, false);
		for (std::size_t vertex = 0; vertex < made.sourceVertices.size(); ++vertex)
			if (const std::uint32_t at = made.sourceVertices[vertex]; !taken[at])
			{
				byVertex[at] = glm::vec3{made.tangents[vertex]};
				taken[at] = true;
			}
		return byVertex;
	};

	std::optional<std::vector<glm::vec3>> base;
	for (std::vector<Stream> &target : primitive.targets)
	{
		if (target.empty() || FindStream(target, "TANGENT"))
			continue;
		if (!base)
			base = tangents(positions, normals);
		std::vector<glm::vec3> shape = positions;
		std::vector<glm::vec3> shading = normals;
		if (const Stream *pDeltas = FindStream(target, "POSITION"))
			for (std::size_t vertex = 0; vertex < shape.size(); ++vertex)
				shape[vertex] += Vec3At(*pDeltas, vertex);
		if (const Stream *pDeltas = FindStream(target, "NORMAL"))
			for (std::size_t vertex = 0; vertex < shading.size(); ++vertex)
			{
				const glm::vec3 moved = shading[vertex] + Vec3At(*pDeltas, vertex);
				if (glm::dot(moved, moved) > 0.0f)
					shading[vertex] = glm::normalize(moved);
			}
		const std::vector<glm::vec3> shaped = tangents(shape, shading);
		Stream stream{"TANGENT", kTargetComponents, std::vector<float>(shaped.size() * 3)};
		for (std::size_t vertex = 0; vertex < shaped.size(); ++vertex)
		{
			const glm::vec3 delta = shaped[vertex] - (*base)[vertex];
			std::memcpy(stream.values.data() + (vertex * 3), &delta, sizeof delta);
		}
		target.push_back(std::move(stream));
	}
}


// The texture coordinate set a primitive's normal map reads, which glTF makes its missing tangents
// on: its library material's normal map's role, when a library is given, or else its glTF material's
// normal texture's set; set 0 where it has no normal map, or its role names no set.
std::size_t TangentSet(
    const GltfFile &source, const fastgltf::Primitive &primitive,
    std::span<const LibraryMaterial> library, std::span<const std::string> texCoordRoles)
{
	if (!primitive.materialIndex)
		return 0;
	if (library.empty())
	{
		const auto &normal = source.Asset().materials.at(*primitive.materialIndex).normalTexture;
		return normal ? normal->texCoordIndex : 0;
	}
	const std::optional<std::string> &role = library[*primitive.materialIndex].normalRole;
	if (!role)
		return 0;
	const auto found =
	    std::ranges::find(texCoordRoles, role->empty() ? std::string{kDefaultTexCoordRole} : *role);
	return found == texCoordRoles.end() ? 0 : static_cast<std::size_t>(found - texCoordRoles.begin());
}


// Triangles in vertex-cache order and vertices in the order they are first fetched, unused ones
// dropped.
void Optimise(Primitive &primitive)
{
	std::vector<std::uint32_t> ordered(primitive.indices.size());
	meshopt_optimizeVertexCache(
	    ordered.data(), primitive.indices.data(), primitive.indices.size(), primitive.vertexCount);
	std::vector<std::uint32_t> remap(primitive.vertexCount);
	const std::size_t used = meshopt_optimizeVertexFetchRemap(
	    remap.data(), ordered.data(), ordered.size(), primitive.vertexCount);
	meshopt_remapIndexBuffer(primitive.indices.data(), ordered.data(), ordered.size(), remap.data());
	ForEachStream(
	    primitive,
	    [&](Stream &stream)
	    {
		    std::vector<float> values(used * stream.components);
		    for (std::size_t vertex = 0; vertex < primitive.vertexCount; ++vertex)
			    if (remap[vertex] != ~0u)
				    std::memcpy(
				        values.data() + (std::size_t{remap[vertex]} * stream.components),
				        stream.values.data() + (vertex * stream.components),
				        stream.components * sizeof(float));
		    stream.values = std::move(values);
	    });
	primitive.vertexCount = used;
}


// Each level simplified from the finest, so its error is measured against the finest, with every
// primitive's border locked, so primitives that meet stay joined at every level.
std::vector<Level> BuildLevels(const std::vector<Primitive> &primitives, const LodSettings &settings)
{
	std::vector<float> positions;
	for (const Primitive &primitive : primitives)
		positions.insert(
		    positions.end(), primitive.streams.front().values.begin(),
		    primitive.streams.front().values.end());
	const float scale =
	    meshopt_simplifyScale(positions.data(), positions.size() / 3, sizeof(float) * 3);
	const float targetError = settings.maxError * scale;

	const auto triangles = [](const Level &level)
	{
		std::size_t count = 0;
		for (const auto &indices : level.indices)
			count += indices.size() / 3;
		return count;
	};
	std::vector<Level> levels(1);
	for (const Primitive &primitive : primitives)
		levels.front().indices.push_back(primitive.indices);

	for (std::uint32_t levelIndex = 1; levelIndex < settings.maxLevels; ++levelIndex)
	{
		const Level &previous = levels.back();
		Level level{{}, previous.error};
		const double share = std::pow(double{settings.reduction}, static_cast<double>(levelIndex));
		for (std::size_t index = 0; index < primitives.size(); ++index)
		{
			const Primitive &primitive = primitives[index];
			const std::size_t finestTriangles = primitive.indices.size() / 3;
			const auto target =
			    static_cast<std::size_t>(static_cast<double>(finestTriangles) * share) * 3;
			std::vector<std::uint32_t> simplified(primitive.indices.size());
			float error = 0.0f;
			simplified.resize(meshopt_simplify(
			    simplified.data(), primitive.indices.data(), primitive.indices.size(),
			    primitive.streams.front().values.data(), primitive.vertexCount, sizeof(float) * 3,
			    target, targetError, meshopt_SimplifyLockBorder | meshopt_SimplifyErrorAbsolute,
			    &error));

			// A primitive simplified away would leave its material with no triangles, so it keeps the
			// last level's.
			if (simplified.empty())
			{
				level.indices.push_back(previous.indices[index]);
				continue;
			}
			std::vector<std::uint32_t> ordered(simplified.size());
			meshopt_optimizeVertexCache(
			    ordered.data(), simplified.data(), simplified.size(), primitive.vertexCount);
			level.indices.push_back(std::move(ordered));
			level.error = std::max(level.error, error);
		}
		if (static_cast<double>(triangles(level)) >
		    kLeastReduction * static_cast<double>(triangles(previous)))
			break;
		levels.push_back(std::move(level));
	}
	return levels;
}


std::string JsonString(std::string_view text)
{
	std::string quoted{"\""};
	for (const char character : text)
	{
		if (character == '"' || character == '\\')
			quoted += std::format("\\{}", character);
		else if (static_cast<unsigned char>(character) < 0x20)
			quoted += std::format("\\u{:04x}", static_cast<unsigned>(character));
		else
			quoted += character;
	}
	return quoted + '"';
}


// What fastgltf's exporter asks for as it writes each object's extras.
struct WrittenExtras
{
	std::vector<std::string> meshes;
	std::vector<std::string> materials;
	std::vector<std::string> animations;
	std::size_t scene{};
	std::string sceneExtras;
};


std::optional<std::string> WriteExtras(std::size_t index, fastgltf::Category category, void *pUser)
{
	const auto &extras = *static_cast<const WrittenExtras *>(pUser);
	if (category == fastgltf::Category::Meshes && index < extras.meshes.size())
		return extras.meshes[index];
	if (category == fastgltf::Category::Materials && index < extras.materials.size())
		return extras.materials[index];
	if (category == fastgltf::Category::Animations && index < extras.animations.size() &&
	    !extras.animations[index].empty())
		return extras.animations[index];
	if (category == fastgltf::Category::Scenes && index == extras.scene)
		return extras.sceneExtras;
	return std::nullopt;
}


// The output asset's buffers as the cook fills them.
class Writer
{
  public:
	explicit Writer(fastgltf::Asset &asset) : m_asset{asset}
	{
	}


	std::size_t AddView(
	    std::span<const std::byte> bytes, std::optional<std::size_t> stride = {},
	    std::optional<fastgltf::BufferTarget> target = {})
	{
		m_bin.resize(AlignUp(m_bin.size()));
		fastgltf::BufferView view{};
		view.bufferIndex = kBinBuffer;
		view.byteOffset = m_bin.size();
		view.byteLength = bytes.size();
		if (stride)
			view.byteStride = *stride;
		if (target)
			view.target = *target;
		m_bin.insert(m_bin.end(), bytes.begin(), bytes.end());
		m_asset.bufferViews.push_back(std::move(view));
		return m_asset.bufferViews.size() - 1;
	}


	// encoded is the codec's output, which decodes into count elements of stride bytes.
	std::size_t AddCompressedView(
	    std::span<const unsigned char> encoded, std::size_t count, std::size_t stride,
	    fastgltf::MeshoptCompressionMode mode, fastgltf::BufferTarget target)
	{
		m_bin.resize(AlignUp(m_bin.size()));
		m_fallbackLength = AlignUp(m_fallbackLength);
		fastgltf::BufferView view{};
		view.bufferIndex = kFallbackBuffer;
		view.byteOffset = m_fallbackLength;
		view.byteLength = count * stride;
		if (mode == fastgltf::MeshoptCompressionMode::Attributes)
			view.byteStride = stride;
		view.target = target;
		view.meshoptCompression = fastgltf::CompressedBufferView{
		    kBinBuffer, m_bin.size(), encoded.size(),
		    count,      mode,         fastgltf::MeshoptCompressionFilter::None,
		    stride};
		const auto *pEncoded = reinterpret_cast<const std::byte *>(encoded.data());
		m_bin.insert(m_bin.end(), pEncoded, pEncoded + encoded.size());
		m_fallbackLength += view.byteLength;
		m_asset.bufferViews.push_back(std::move(view));
		return m_asset.bufferViews.size() - 1;
	}


	void Finish()
	{
		m_bin.resize(AlignUp(m_bin.size()));
		fastgltf::Buffer bin{};
		bin.byteLength = m_bin.size();
		bin.data = fastgltf::sources::Vector{std::move(m_bin)};
		m_asset.buffers.push_back(std::move(bin));
		if (m_fallbackLength == 0)
			return;
		fastgltf::Buffer fallback{};
		fallback.byteLength = m_fallbackLength;
		fallback.data = fastgltf::sources::Fallback{};
		m_asset.buffers.push_back(std::move(fallback));
	}

  private:
	fastgltf::Asset &m_asset;
	std::vector<std::byte> m_bin;
	std::size_t m_fallbackLength{};
};


fastgltf::AccessorType VectorType(std::uint32_t components)
{
	switch (components)
	{
		case 1: return fastgltf::AccessorType::Scalar;
		case 2: return fastgltf::AccessorType::Vec2;
		case 3: return fastgltf::AccessorType::Vec3;
		case 4: return fastgltf::AccessorType::Vec4;
		default: return fastgltf::AccessorType::Mat4;
	}
}


std::size_t AddAccessor(
    fastgltf::Asset &asset, std::size_t view, std::size_t count, fastgltf::AccessorType type,
    fastgltf::ComponentType componentType, bool normalized)
{
	fastgltf::Accessor accessor{};
	accessor.bufferViewIndex = view;
	accessor.count = count;
	accessor.type = type;
	accessor.componentType = componentType;
	accessor.normalized = normalized;
	asset.accessors.push_back(std::move(accessor));
	return asset.accessors.size() - 1;
}


void SetBounds(fastgltf::Accessor &accessor, std::span<const float> values, std::uint32_t components)
{
	auto min = fastgltf::AccessorBoundsArray::ForType<double>(components);
	auto max = fastgltf::AccessorBoundsArray::ForType<double>(components);
	for (std::uint32_t component = 0; component < components; ++component)
	{
		double low = std::numeric_limits<double>::infinity();
		double high = -low;
		for (std::size_t index = component; index < values.size(); index += components)
		{
			low = std::min(low, double{values[index]});
			high = std::max(high, double{values[index]});
		}
		min.data<double>()[component] = low;
		max.data<double>()[component] = high;
	}
	accessor.min = std::move(min);
	accessor.max = std::move(max);
}


// An accessor that is not a vertex's (a skin's matrices, a clip's times and values) as plain floats.
std::size_t CopyAccessor(
    const GltfFile &source, fastgltf::Asset &out, Writer &writer, std::size_t index)
{
	const auto &accessor = source.Asset().accessors.at(index);
	const std::vector<float> values = ReadFloats(source, accessor);
	const std::uint32_t components = Components(source, accessor.type);
	const std::size_t view = writer.AddView(std::as_bytes(std::span{values}));
	const std::size_t copied =
	    AddAccessor(out, view, accessor.count, accessor.type, fastgltf::ComponentType::Float, false);
	SetBounds(out.accessors[copied], values, components);
	out.accessors[copied].name = accessor.name;
	return copied;
}


// A vertex stream as it is stored: its layout, padded to whole 4-byte words as glTF and the vertex
// codec both want, and its quantised bytes.
struct StoredStream
{
	fastgltf::ComponentType componentType{fastgltf::ComponentType::Float};
	bool normalized{false};
	std::size_t stride{};
	std::vector<unsigned char> bytes;
};


template <typename Component>
StoredStream Quantise(
    const Stream &stream, std::size_t vertexCount, fastgltf::ComponentType componentType,
    bool normalized, auto convert)
{
	StoredStream stored{componentType, normalized, AlignUp(sizeof(Component) * stream.components), {}};
	stored.bytes.resize(stored.stride * vertexCount);
	for (std::size_t vertex = 0; vertex < vertexCount; ++vertex)
		for (std::uint32_t component = 0; component < stream.components; ++component)
		{
			const Component value = convert(stream.values[(vertex * stream.components) + component]);
			std::memcpy(
			    stored.bytes.data() + (vertex * stored.stride) + (component * sizeof(Component)),
			    &value, sizeof value);
		}
	return stored;
}


bool Within(const Stream &stream, float low, float high)
{
	return std::ranges::all_of(
	    stream.values, [&](float value) { return value >= low && value <= high; });
}


// A texture coordinate set in 16 bits normalised over its range across the mesh, which set gives:
// what a set needs of its precision whatever its range, a tiling one's or a trim sheet's.
StoredStream StoreTexCoords(const Stream &stream, std::size_t vertexCount, const TexCoordSet &set)
{
	StoredStream stored{
	    fastgltf::ComponentType::UnsignedShort,
	    true,
	    AlignUp(sizeof(std::uint16_t) * stream.components),
	    {}};
	stored.bytes.resize(stored.stride * vertexCount);
	for (std::size_t vertex = 0; vertex < vertexCount; ++vertex)
		for (std::uint32_t component = 0; component < stream.components; ++component)
		{
			const float value = stream.values[(vertex * stream.components) + component];
			const float scale = set.scale.at(component);
			const float at = scale == 0.0f ? 0.0f : (value - set.offset.at(component)) / scale;
			const auto stored16 =
			    static_cast<std::uint16_t>(std::lround(std::clamp(at, 0.0f, 1.0f) * kUnorm16));
			std::memcpy(
			    stored.bytes.data() + (vertex * stored.stride) + (component * sizeof(std::uint16_t)),
			    &stored16, sizeof stored16);
		}
	return stored;
}


// KHR_mesh_quantization's types by attribute: unit vectors and weights in 16 bits normalised, weights
// clamped to [0, 1] as glTF requires them to be (CookMesh warns of it); texture coordinates in 16 bits
// over their set's range (StoreTexCoords); colours in 16 bits normalised where every value lies within
// [0, 1], float otherwise, so an HDR colour is kept exactly; joints in 8 bits where they fit;
// positions, and any attribute the cook does not know, stay float.
std::int16_t Snorm16(float value)
{
	return static_cast<std::int16_t>(std::lround(std::clamp(value, -1.0f, 1.0f) * kSnorm16));
}


StoredStream Store(const Stream &stream, std::size_t vertexCount, const TexCoordSet *pSet)
{
	if (pSet != nullptr)
		return StoreTexCoords(stream, vertexCount, *pSet);
	const auto within = [&](float low, float high) { return Within(stream, low, high); };
	const auto unorm16 = [](float value)
	{ return static_cast<std::uint16_t>(std::lround(std::clamp(value, 0.0f, 1.0f) * kUnorm16)); };
	const std::string_view name = stream.name;

	if (name == "NORMAL" || name == "TANGENT")
		return Quantise<std::int16_t>(
		    stream, vertexCount, fastgltf::ComponentType::Short, true, Snorm16);
	if (name.starts_with("WEIGHTS_") || (name.starts_with("COLOR_") && within(0.0f, 1.0f)))
		return Quantise<std::uint16_t>(
		    stream, vertexCount, fastgltf::ComponentType::UnsignedShort, true, unorm16);
	if (name.starts_with("JOINTS_"))
	{
		if (within(0.0f, kMaxByteJoint))
			return Quantise<std::uint8_t>(
			    stream, vertexCount, fastgltf::ComponentType::UnsignedByte, false,
			    [](float value) { return static_cast<std::uint8_t>(value); });
		return Quantise<std::uint16_t>(
		    stream, vertexCount, fastgltf::ComponentType::UnsignedShort, false,
		    [](float value) { return static_cast<std::uint16_t>(value); });
	}
	return Quantise<float>(
	    stream, vertexCount, fastgltf::ComponentType::Float, false, [](float value) { return value; });
}


// A stream's quantised bytes as a compressed view and its accessor, a POSITION's with the bounds glTF
// requires of it, a target's included.
std::size_t AddStored(
    fastgltf::Asset &out, Writer &writer, const Stream &stream, const StoredStream &stored,
    std::size_t vertexCount)
{
	std::vector<unsigned char> encoded(meshopt_encodeVertexBufferBound(vertexCount, stored.stride));
	encoded.resize(meshopt_encodeVertexBufferLevel(
	    encoded.data(), encoded.size(), stored.bytes.data(), vertexCount, stored.stride,
	    kVertexCodecLevel, kVertexCodecVersion));
	const std::size_t view = writer.AddCompressedView(
	    encoded, vertexCount, stored.stride, fastgltf::MeshoptCompressionMode::Attributes,
	    fastgltf::BufferTarget::ArrayBuffer);
	const std::size_t accessor = AddAccessor(
	    out, view, vertexCount, VectorType(stream.components), stored.componentType, stored.normalized);
	if (stream.name == "POSITION")
		SetBounds(out.accessors[accessor], stream.values, stream.components);
	return accessor;
}


std::size_t AddVertexStream(
    fastgltf::Asset &out, Writer &writer, const Stream &stream, std::size_t vertexCount,
    const TexCoordSet *pSet)
{
	return AddStored(out, writer, stream, Store(stream, vertexCount, pSet), vertexCount);
}


// A morph target's deltas as KHR_mesh_quantization allows them: a normal's or a tangent's in 16 bits
// normalised where every value lies within [-1, 1] (a difference of unit vectors reaches 2), float
// otherwise, kept exactly; a position's float, since 16 bits would need a scale that only a node's
// transform can carry, which a skinned mesh's glTF ignores. Written sparse, the vertices it moves and
// their deltas packed, where that is less for a reader to hold than a delta a vertex, and with no view
// where it moves none: a MetaHuman's head moves an eighth of its 24,408 vertices a shape, on average,
// over 737 shapes, 2.2 million deltas where a delta a vertex would be 18 million (J76).
std::size_t AddTargetStream(
    fastgltf::Asset &out, Writer &writer, const Stream &stream, std::size_t vertexCount)
{
	const bool unit = stream.name != "POSITION" && Within(stream, -1.0f, 1.0f);
	const StoredStream stored =
	    unit
	        ? Quantise<std::int16_t>(stream, vertexCount, fastgltf::ComponentType::Short, true, Snorm16)
	        : Quantise<float>(
	              stream, vertexCount, fastgltf::ComponentType::Float, false,
	              [](float value) { return value; });
	const std::size_t element = (unit ? sizeof(std::int16_t) : sizeof(float)) * stream.components;
	std::vector<std::uint32_t> moved;
	for (std::uint32_t vertex = 0; vertex < vertexCount; ++vertex)
		if (std::ranges::any_of(
		        std::span{stored.bytes}.subspan(vertex * stored.stride, element),
		        [](unsigned char byte) { return byte != 0; }))
			moved.push_back(vertex);
	if (moved.size() * (sizeof(std::uint32_t) + element) >= vertexCount * stored.stride)
		return AddStored(out, writer, stream, stored, vertexCount);

	// shortcut: the sparse views are not compressed, as meshopt's attribute codec takes only strides of
	// whole words and a 16-bit delta's is six bytes; compress them if a cooked file's size asks.
	std::vector<unsigned char> values(moved.size() * element);
	for (std::size_t index = 0; index < moved.size(); ++index)
		std::memcpy(
		    values.data() + (index * element), stored.bytes.data() + (moved[index] * stored.stride),
		    element);
	fastgltf::Accessor accessor{};
	accessor.count = vertexCount;
	accessor.type = VectorType(stream.components);
	accessor.componentType = stored.componentType;
	accessor.normalized = stored.normalized;
	if (!moved.empty())
		accessor.sparse = fastgltf::SparseAccessor{
		    moved.size(),
		    writer.AddView(std::as_bytes(std::span{moved})),
		    0,
		    writer.AddView(std::as_bytes(std::span{values})),
		    0,
		    fastgltf::ComponentType::UnsignedInt};
	if (stream.name == "POSITION")
		SetBounds(accessor, stream.values, stream.components);
	out.accessors.push_back(std::move(accessor));
	return out.accessors.size() - 1;
}


std::size_t AddIndices(
    fastgltf::Asset &out, Writer &writer, std::span<const std::uint32_t> indices,
    std::size_t vertexCount)
{
	const bool shortIndices = vertexCount <= kMaxShortIndexVertices;
	std::vector<unsigned char> encoded(meshopt_encodeIndexBufferBound(indices.size(), vertexCount));
	encoded.resize(
	    meshopt_encodeIndexBuffer(encoded.data(), encoded.size(), indices.data(), indices.size()));
	const std::size_t view = writer.AddCompressedView(
	    encoded, indices.size(), shortIndices ? sizeof(std::uint16_t) : sizeof(std::uint32_t),
	    fastgltf::MeshoptCompressionMode::Triangles, fastgltf::BufferTarget::ElementArrayBuffer);
	return AddAccessor(
	    out, view, indices.size(), fastgltf::AccessorType::Scalar,
	    shortIndices ? fastgltf::ComponentType::UnsignedShort : fastgltf::ComponentType::UnsignedInt,
	    false);
}


// A target with no deltas, a wrinkle region's own channel: glTF needs it an attribute, and a POSITION
// with no view is zeros, which take no bytes. Its bounds are zero, which glTF requires of a POSITION.
std::size_t AddZeroTarget(fastgltf::Asset &out, std::size_t vertexCount)
{
	fastgltf::Accessor zeros{};
	zeros.count = vertexCount;
	zeros.type = fastgltf::AccessorType::Vec3;
	zeros.componentType = fastgltf::ComponentType::Float;
	SetBounds(zeros, std::vector<float>(kTargetComponents, 0.0f), kTargetComponents);
	out.accessors.push_back(std::move(zeros));
	return out.accessors.size() - 1;
}


// The mesh's levels and its sets, and its target names and wrinkle regions (Extras.h).
std::string MeshExtras(
    const std::vector<Level> &levels, const std::vector<TexCoordSet> &texCoords,
    const std::vector<std::string> &colors, const std::vector<std::string> &targetNames,
    const std::vector<WrinkleRegion> &regions)
{
	std::string json = std::format("{{\"{}\":{{\"{}\":[", kExtrasObject, kLevelsName);
	for (std::size_t index = 0; index < levels.size(); ++index)
		json += std::format(
		    "{}{{\"{}\":{},\"{}\":{}}}", index == 0 ? "" : ",", kPrimitivesName,
		    levels[index].indices.size(), kErrorName, levels[index].error);
	json += std::format("],\"{}\":[", kTexCoordSetsName);
	for (std::size_t index = 0; index < texCoords.size(); ++index)
	{
		const TexCoordSet &set = texCoords[index];
		json += std::format(
		    "{}{{\"{}\":{},\"{}\":[{},{}],\"{}\":[{},{}]}}", index == 0 ? "" : ",", kRoleName,
		    JsonString(set.role), kOffsetName, set.offset[0], set.offset[1], kScaleName, set.scale[0],
		    set.scale[1]);
	}
	json += std::format("],\"{}\":[", kColorSetsName);
	for (std::size_t index = 0; index < colors.size(); ++index)
		json += std::format("{}{}", index == 0 ? "" : ",", JsonString(colors[index]));
	json += "]}";
	if (!targetNames.empty())
	{
		json += std::format(",\"{}\":[", kTargetNamesName);
		for (std::size_t index = 0; index < targetNames.size(); ++index)
			json += std::format("{}{}", index == 0 ? "" : ",", JsonString(targetNames[index]));
		json += "]";
	}
	if (!regions.empty())
	{
		json += std::format(",\"{}\":[", kWrinkleRegionsName);
		for (std::size_t index = 0; index < regions.size(); ++index)
		{
			json += std::format(
			    "{}{{\"{}\":{},\"{}\":{{", index == 0 ? "" : ",", kRegionName,
			    JsonString(regions[index].name), kDriversName);
			for (std::size_t driver = 0; driver < regions[index].drivers.size(); ++driver)
				json += std::format(
				    "{}{}:{}", driver == 0 ? "" : ",", JsonString(regions[index].drivers[driver].shape),
				    regions[index].drivers[driver].gain);
			json += "}}";
		}
		json += "]";
	}
	return json + "}";
}


// The default scene's extras: the cook key and the level groups (Extras.h), the key left out when
// there are none.
std::string SceneExtras(std::string_view cookKey, const std::vector<NodeLevelGroup> &groups)
{
	std::string json =
	    std::format("{{\"{}\":{{\"{}\":{}", kExtrasObject, kCookKeyName, JsonString(cookKey));
	if (!groups.empty())
	{
		json += std::format(",\"{}\":[", kLevelGroupsName);
		for (std::size_t index = 0; index < groups.size(); ++index)
		{
			const NodeLevelGroup &group = groups[index];
			json += std::format(
			    "{}{{\"{}\":{},\"{}\":[", index == 0 ? "" : ",", kGroupNameName, JsonString(group.name),
			    kGroupNodesName);
			for (std::size_t node = 0; node < group.nodes.size(); ++node)
				json += std::format("{}{}", node == 0 ? "" : ",", group.nodes[node]);
			json += std::format("],\"{}\":[", kGroupErrorsName);
			for (std::size_t error = 0; error < group.errors.size(); ++error)
				json += std::format("{}{}", error == 0 ? "" : ",", group.errors[error]);
			json += "]}";
		}
		json += "]";
	}
	return json + "}}";
}


// A clip's events and velocity (Extras.h), each event's times in a list under its name; empty for
// none.
std::string ClipExtras(const ClipMarks &marks)
{
	std::map<std::string_view, std::vector<float>> events;
	for (const ClipMark &mark : marks.events)
		events[mark.name].push_back(mark.time);
	std::string json;
	if (!events.empty())
	{
		json = std::format("\"{}\":{{", kEventsName);
		for (const auto &[name, times] : events)
		{
			json += std::format("{}{}:[", json.back() == '{' ? "" : ",", JsonString(name));
			for (std::size_t index = 0; index < times.size(); ++index)
				json += std::format("{}{}", index == 0 ? "" : ",", times[index]);
			json += "]";
		}
		json += "}";
	}
	if (marks.velocity)
		json += std::format(
		    "{}\"{}\":[{},{},{}]", json.empty() ? "" : ",", kVelocityName, (*marks.velocity)[0],
		    (*marks.velocity)[1], (*marks.velocity)[2]);
	return json.empty() ? json : "{" + json + "}";
}


// The roles a mesh's sets of a kind play, as many as it has: its settings' first ones, or the default
// role for its only set when they name none.
std::vector<std::string> MeshRoles(
    const GltfFile &source, const fastgltf::Mesh &mesh, std::string_view prefix, std::string_view kind,
    std::string_view key, std::span<const std::string> named, std::string_view defaultRole,
    std::string_view settings)
{
	const std::size_t count = SetCount(mesh, prefix);
	if (count > kMaxVertexSets)
		throw Error(
		    source, std::format(
		                "mesh '{}' has {} {} sets, more than the {} a mesh may have (named in {})",
		                mesh.name, count, kind, kMaxVertexSets, settings));
	if (count == 1 && named.empty())
		return {std::string{defaultRole}};
	if (named.size() < count)
		throw Error(
		    source,
		    std::format(
		        "mesh '{}' has {} {} sets, and {} names {} of them with {}: a mesh with more than one "
		        "names each by its role",
		        mesh.name, count, kind, settings, named.size(), key));
	return {named.begin(), named.begin() + static_cast<std::ptrdiff_t>(count)};
}


// What a primitive's materials read that the primitive lacks, checked per primitive, as glTF
// requires the primitive to have a set its material reads, whatever the mesh's other primitives have.
// Its glTF material's textures: a primitive with no set at all may read set 0, the one a texture reads
// by default, which the renderer gives zeros. Its library material's roles, when library is given: a
// role the mesh does not name, or whose set the primitive lacks; a default role either lacks is read
// as nothing, zeros or white, as Render::ResolveSets reads it.
void CheckMaterialSets(
    const GltfFile &source, const fastgltf::Mesh &mesh, std::span<const LibraryMaterial> library,
    std::span<const std::string> texCoordRoles, std::span<const std::string> colorRoles,
    std::string_view settings)
{
	const auto &asset = source.Asset();
	for (std::size_t index = 0; index < mesh.primitives.size(); ++index)
	{
		const fastgltf::Primitive &primitive = mesh.primitives[index];
		if (!primitive.materialIndex)
			continue;
		const auto lacks = [&](const std::string &name)
		{ return primitive.findAttribute(name) == primitive.attributes.end(); };
		const fastgltf::Material &material = asset.materials.at(*primitive.materialIndex);
		const bool hasSets = !lacks("TEXCOORD_0");
		const auto checkSet = [&](std::size_t texCoord, std::string_view slot)
		{
			if (texCoord == 0 && !hasSets)
				return;
			const std::string name = std::format("TEXCOORD_{}", texCoord);
			if (lacks(name))
				throw Error(
				    source, std::format(
				                "material '{}' reads texture coordinate set {} for its {} texture, "
				                "and mesh '{}' primitive {} has no {} (uvSets in {})",
				                material.name, texCoord, slot, mesh.name, index, name, settings));
		};
		const auto check = [&](const auto &texture, std::string_view slot)
		{
			if (texture)
				checkSet(texture->texCoordIndex, slot);
		};
		check(material.pbrData.baseColorTexture, "base colour");
		check(material.pbrData.metallicRoughnessTexture, "metallic-roughness");
		check(material.occlusionTexture, "occlusion");
		check(material.emissiveTexture, "emissive");

		// The normal map's and the extensions', which a library material takes (MaterialValues.h).
		for (const MaterialTextureUse &use : MaterialTextures(material))
			checkSet(use.texCoord, use.slot);
		if (library.empty())
			continue;
		const LibraryMaterial &bound = library[*primitive.materialIndex];
		const auto checkRole = [&](std::span<const std::string> roles, const std::string &role,
		                           std::string_view prefix, std::string_view kind)
		{
			if (role.empty())
				return;
			const auto found = std::ranges::find(roles, role);
			if (found == roles.end() || lacks(std::format("{}{}", prefix, found - roles.begin())))
				throw Error(
				    source,
				    std::format(
				        "library material {} reads the {} set '{}', which mesh '{}' primitive {} "
				        "lacks (its sets' roles in {})",
				        bound.path, kind, role, mesh.name, index, settings));
		};
		for (const std::string &role : bound.texCoordRoles)
			checkRole(texCoordRoles, role, "TEXCOORD_", "texture coordinate");
		checkRole(colorRoles, bound.colorRole, "COLOR_", "colour");
	}
}


// Each texture coordinate set's range across the mesh's primitives, with its role, as the offset and
// scale that take its 16 bits back to it. A set no primitive has values for maps as it is.
std::vector<TexCoordSet> TexCoordRanges(
    const GltfFile &source, const fastgltf::Mesh &mesh, const std::vector<Primitive> &primitives,
    std::span<const std::string> roles)
{
	std::vector<TexCoordSet> sets(roles.size());
	for (std::size_t set = 0; set < sets.size(); ++set)
	{
		sets[set].role = roles[set];
		const std::string name = std::format("TEXCOORD_{}", set);
		std::array<float, 2> low{
		    std::numeric_limits<float>::infinity(), std::numeric_limits<float>::infinity()};
		std::array<float, 2> high{-low[0], -low[1]};
		for (const Primitive &primitive : primitives)
		{
			const auto stream = std::ranges::find(primitive.streams, name, &Stream::name);
			if (stream == primitive.streams.end())
				continue;
			for (std::size_t index = 0; index < stream->values.size(); ++index)
			{
				const float value = stream->values[index];
				if (!std::isfinite(value))
					throw Error(
					    source,
					    std::format("mesh '{}': {} has a value that is not finite", mesh.name, name));
				const std::size_t component = index % low.size();
				low.at(component) = std::min(low.at(component), value);
				high.at(component) = std::max(high.at(component), value);
			}
		}
		for (std::size_t component = 0; component < low.size(); ++component)
		{
			if (low.at(component) > high.at(component))
				continue;
			sets[set].offset.at(component) = low.at(component);
			sets[set].scale.at(component) = high.at(component) - low.at(component);
			if (!std::isfinite(sets[set].scale.at(component)))
				throw Error(
				    source,
				    std::format("mesh '{}': {} spans more than a float holds", mesh.name, name));
		}
	}
	return sets;
}


fastgltf::Mesh CookMesh(
    const GltfFile &source, std::size_t meshIndex, const LodSettings &settings, const SetRoles &roles,
    std::span<const LibraryMaterial> library, fastgltf::Asset &out, Writer &writer, std::string &extras)
{
	const fastgltf::Mesh &mesh = source.Asset().meshes[meshIndex];
	const std::string settingsName =
	    roles.settingsName.empty() ? std::string{"its cook settings"} : roles.settingsName;
	const std::vector<std::string> texCoordRoles = MeshRoles(
	    source, mesh, "TEXCOORD_", "texture coordinate", "uvSets", roles.texCoords,
	    kDefaultTexCoordRole, settingsName);
	std::vector<std::string> colorRoles = MeshRoles(
	    source, mesh, "COLOR_", "colour", "colorSets", roles.colors, kDefaultColorRole, settingsName);
	CheckMaterialSets(source, mesh, library, texCoordRoles, colorRoles, settingsName);
	// Skin that lets light through reads the thickness behind it (J105): a mesh any of whose
	// primitives' library material is such skin has it baked for every primitive, so its sets are
	// alike.
	const bool thickness = std::ranges::any_of(
	    mesh.primitives,
	    [&](const fastgltf::Primitive &primitive)
	    {
		    return primitive.materialIndex && *primitive.materialIndex < library.size() &&
		           library[*primitive.materialIndex].thickness;
	    });
	if (thickness && colorRoles.size() >= kMaxVertexSets)
		throw Error(
		    source, std::format(
		                "mesh '{}' has {} colour sets, and its skin's thickness would be one more than "
		                "the {} a mesh may have",
		                mesh.name, colorRoles.size(), kMaxVertexSets));

	std::vector<Primitive> primitives;
	for (const auto &primitive : mesh.primitives)
	{
		Primitive read = ReadPrimitive(source, primitive);
		for (const Stream &stream : read.streams)
			if (stream.name.starts_with("WEIGHTS_") && !Within(stream, 0.0f, 1.0f))
				Core::Log(
				    Core::Severity::Warning, kGeometry,
				    "{}: mesh '{}', primitive {}: {} has weights outside [0, 1], clamped to it",
				    source.Name(), mesh.name, primitives.size(), stream.name);
		primitives.push_back(std::move(read));
	}

	// A wrinkle region's own channel and a control rig's control move no vertex: each target keeps its
	// place, for the weights the mesh and its clips give it, and none of its deltas.
	const std::vector<std::string> &targetNames = source.TargetNames(meshIndex);
	for (Primitive &read : primitives)
		for (std::size_t target = 0; target < read.targets.size(); ++target)
			if (targetNames[target].starts_with(kWrinkleShapePrefix) ||
			    targetNames[target].starts_with(kControlShapePrefix))
				read.targets[target].clear();
	AddNormals(primitives, FirstSharing(mesh));
	if (thickness)
	{
		AddThickness(primitives, colorRoles.size());
		colorRoles.emplace_back(kThicknessRole);
	}
	for (Primitive &read : primitives)
	{
		const std::size_t set = TangentSet(source, *read.pSource, library, texCoordRoles);
		AddTangents(source, read, set);
		AddTargetTangents(source, read, set);
		Optimise(read);
	}
	const std::vector<Level> levels = BuildLevels(primitives, settings);
	const std::vector<TexCoordSet> texCoords = TexCoordRanges(source, mesh, primitives, texCoordRoles);

	std::vector<std::vector<fastgltf::Attribute>> attributes;
	std::vector<std::vector<std::vector<fastgltf::Attribute>>> targets;
	for (const Primitive &primitive : primitives)
	{
		auto &writtenTargets = targets.emplace_back();
		for (const std::vector<Stream> &target : primitive.targets)
		{
			auto &written = writtenTargets.emplace_back();
			for (const Stream &stream : target)
				written.push_back(
				    {stream.name, AddTargetStream(out, writer, stream, primitive.vertexCount)});
			if (target.empty())
				written.push_back({"POSITION", AddZeroTarget(out, primitive.vertexCount)});
		}
		auto &written = attributes.emplace_back();
		for (const Stream &stream : primitive.streams)
		{
			const TexCoordSet *pSet = nullptr;
			for (std::size_t set = 0; set < texCoords.size(); ++set)
				if (stream.name == std::format("TEXCOORD_{}", set))
					pSet = &texCoords[set];
			written.push_back(
			    {stream.name, AddVertexStream(out, writer, stream, primitive.vertexCount, pSet)});
		}
	}

	fastgltf::Mesh cooked{};
	cooked.name = mesh.name;
	cooked.weights = mesh.weights;
	for (const Level &level : levels)
		for (std::size_t index = 0; index < primitives.size(); ++index)
		{
			fastgltf::Primitive primitive{};
			primitive.type = fastgltf::PrimitiveType::Triangles;
			primitive.attributes = attributes[index];
			primitive.targets = targets[index];
			primitive.materialIndex = primitives[index].pSource->materialIndex;
			primitive.mappings = primitives[index].pSource->mappings;
			primitive.indicesAccessor =
			    AddIndices(out, writer, level.indices[index], primitives[index].vertexCount);
			cooked.primitives.push_back(std::move(primitive));
		}
	extras = MeshExtras(levels, texCoords, colorRoles, targetNames, source.WrinkleRegions(meshIndex));
	return cooked;
}


fastgltf::sources::BufferView CopyImage(
    const GltfFile &source, const fastgltf::Image &image, Writer &writer)
{
	const auto &asset = source.Asset();
	return std::visit(
	    [&](const auto &data) -> fastgltf::sources::BufferView
	    {
		    using Data = std::decay_t<decltype(data)>;
		    if constexpr (std::is_same_v<Data, fastgltf::sources::BufferView>)
			    return {
			        writer.AddView(fastgltf::DefaultBufferDataAdapter{}(asset, data.bufferViewIndex)),
			        data.mimeType};
		    else if constexpr (std::is_same_v<Data, fastgltf::sources::Array>)
			    return {writer.AddView({data.bytes.data(), data.bytes.size_bytes()}), data.mimeType};
		    else if constexpr (std::is_same_v<Data, fastgltf::sources::Vector>)
			    return {writer.AddView(data.bytes), data.mimeType};
		    else
			    throw Error(source, std::format("image '{}' is not embedded", image.name));
	    },
	    image.data);
}


void AddExtensions(std::vector<std::string> &extensions, std::span<const std::string_view> added)
{
	for (const std::string_view extension : added)
		if (std::ranges::find(extensions, extension) == extensions.end())
			extensions.emplace_back(extension);
}
} // namespace


bool IsValid(const LodSettings &settings)
{
	// Written so a NaN is out of range too.
	const bool reductionInRange = settings.reduction > 0.0f && settings.reduction < 1.0f;
	const bool errorInRange = settings.maxError >= 0.0f;
	return settings.maxLevels >= 1 && reductionInRange && errorInRange;
}


std::vector<std::byte> CookModel(
    const GltfFile &source, const LodSettings &settings, std::string_view cookKey,
    std::span<const std::vector<std::byte>> ktxImages, const SetRoles &roles,
    std::span<const LibraryMaterial> library, std::span<const ClipMarks> clips)
{
	if (!IsValid(settings))
		throw Error(source, "its level-of-detail settings are out of range");
	const fastgltf::Asset &asset = source.Asset();
	if (asset.scenes.empty())
		throw Error(source, "it has no scene, whose extras carry the cook key");
	if (!ktxImages.empty() && ktxImages.size() != asset.images.size())
		throw Error(
		    source, std::format(
		                "it has {} images and was given {} to replace them", asset.images.size(),
		                ktxImages.size()));
	if (!library.empty() && library.size() != asset.materials.size())
		throw Error(
		    source, std::format(
		                "it has {} materials and was given {} library materials for them",
		                asset.materials.size(), library.size()));
	if (!clips.empty() && clips.size() != asset.animations.size())
		throw Error(
		    source,
		    std::format(
		        "it has {} clips and was given events for {}", asset.animations.size(), clips.size()));

	// Primitives that share their vertices are read apart here, each cooked on its own, and their
	// targets read whole, a delta a vertex, sparse or not, where the reader counts a sparse target by
	// its values; so the source is held to the reader's limit counted so before any is read.
	std::size_t vertices = 0;
	for (const fastgltf::Mesh &mesh : asset.meshes)
		for (const fastgltf::Primitive &primitive : mesh.primitives)
			if (const auto position = primitive.findAttribute("POSITION");
			    position != primitive.attributes.end())
			{
				const std::size_t count = asset.accessors[position->accessorIndex].count;
				std::size_t read = 1;
				for (const auto &target : primitive.targets)
					read += static_cast<std::size_t>(std::ranges::count_if(
					    target,
					    [](const fastgltf::Attribute &attribute)
					    {
						    return attribute.name == "POSITION" || attribute.name == "NORMAL" ||
						           attribute.name == "TANGENT";
					    }));
				if (count > (kMaxReadVertices - vertices) / read)
					throw Error(
					    source,
					    std::format(
					        "its primitives' vertices and their targets' deltas are more than {} read "
					        "apart and whole, as the cook reads them",
					        kMaxReadVertices));
				vertices += count * read;
			}

	fastgltf::Asset out;
	out.assetInfo = asset.assetInfo;
	out.assetInfo.generator = kGenerator;
	out.extensionsUsed = asset.extensionsUsed;
	out.extensionsRequired = asset.extensionsRequired;
	AddExtensions(out.extensionsUsed, kCookExtensions);
	AddExtensions(out.extensionsRequired, kCookExtensions);
	out.defaultScene = asset.defaultScene;
	out.cameras = asset.cameras;
	out.lights = asset.lights;
	out.materials = asset.materials;

	// An authored level's mesh is cooked as the one level the artist made, not simplified further.
	std::vector<NodeLevelGroup> groups = FindLevelGroups(asset, source.Name());
	std::vector<bool> authored(asset.meshes.size(), false);
	for (const NodeLevelGroup &group : groups)
		for (const std::uint32_t node : group.nodes)
			authored.at(*asset.nodes[node].meshIndex) = true;
	LodSettings authoredSettings = settings;
	authoredSettings.maxLevels = 1;

	// A collision- node's mesh is baked from the source into the collision file, so the cooked file
	// draws none: the node is kept, empty, and a mesh only such nodes name is left out. A mesh no node
	// names is cooked still.
	std::vector<bool> named(asset.meshes.size(), false);
	std::vector<bool> drawn(asset.meshes.size(), false);
	for (const fastgltf::Node &node : asset.nodes)
		if (node.meshIndex)
		{
			named.at(*node.meshIndex) = true;
			if (!std::string_view{node.name}.starts_with(kCollisionNodePrefix))
				drawn.at(*node.meshIndex) = true;
		}
	std::vector<std::optional<std::size_t>> cookedMesh(asset.meshes.size());
	std::size_t cookedMeshes = 0;
	for (std::size_t mesh = 0; mesh < asset.meshes.size(); ++mesh)
		if (drawn[mesh] || !named[mesh])
			cookedMesh[mesh] = cookedMeshes++;
	out.nodes = asset.nodes;
	for (fastgltf::Node &node : out.nodes)
	{
		if (!node.meshIndex)
			continue;
		if (std::string_view{node.name}.starts_with(kCollisionNodePrefix))
		{
			node.meshIndex.reset();
			node.skinIndex.reset();
		}
		else
			node.meshIndex = *cookedMesh[*node.meshIndex];
	}
	out.samplers = asset.samplers;
	out.scenes = asset.scenes;
	out.textures = asset.textures;
	if (!ktxImages.empty())
	{
		AddExtensions(out.extensionsUsed, kKtxExtensions);
		AddExtensions(out.extensionsRequired, kKtxExtensions);
		for (auto &texture : out.textures)
			if (texture.imageIndex)
			{
				texture.basisuImageIndex = *texture.imageIndex;
				texture.imageIndex.reset();
			}
	}
	out.materialVariants = asset.materialVariants;
	Writer writer{out};

	WrittenExtras extras;
	extras.scene = asset.defaultScene.value_or(0);
	for (const LibraryMaterial &material : library)
		extras.materials.push_back(
		    std::format(
		        "{{\"{}\":{{\"{}\":{}}}}}", kExtrasObject, kMaterialName, JsonString(material.path)));
	extras.meshes.resize(cookedMeshes);
	for (std::size_t index = 0; index < asset.meshes.size(); ++index)
		if (cookedMesh[index])
			out.meshes.push_back(CookMesh(
			    source, index, authored[index] ? authoredSettings : settings, roles, library, out,
			    writer, extras.meshes[*cookedMesh[index]]));

	// Each authored level's error against the finest, never less than the finer level's, since a level
	// that lies nearer the finest than the one before it is still the coarser to draw.
	for (NodeLevelGroup &group : groups)
		for (std::size_t level = 1; level < group.nodes.size(); ++level)
			group.errors[level] = std::max(
			    group.errors[level - 1], MeshDistance(
			                                 source, *asset.nodes[group.nodes.front()].meshIndex,
			                                 *asset.nodes[group.nodes[level]].meshIndex));
	extras.sceneExtras = SceneExtras(cookKey, groups);

	// A clip's times are often shared by its samplers, so each accessor is copied once.
	std::map<std::size_t, std::size_t> copied;
	const auto copy = [&](std::size_t index)
	{
		const auto [found, inserted] = copied.try_emplace(index);
		if (inserted)
			found->second = CopyAccessor(source, out, writer, index);
		return found->second;
	};
	out.skins = asset.skins;
	for (auto &skin : out.skins)
		if (skin.inverseBindMatrices)
			skin.inverseBindMatrices = copy(*skin.inverseBindMatrices);
	out.animations = asset.animations;
	for (std::size_t index = 0; index < asset.animations.size(); ++index)
		extras.animations.push_back(ClipExtras(clips.empty() ? source.Marks(index) : clips[index]));
	for (auto &animation : out.animations)
		for (auto &sampler : animation.samplers)
		{
			sampler.inputAccessor = copy(sampler.inputAccessor);
			sampler.outputAccessor = copy(sampler.outputAccessor);
		}
	for (std::size_t index = 0; index < asset.images.size(); ++index)
	{
		const auto &image = asset.images[index];
		if (ktxImages.empty())
			out.images.push_back({CopyImage(source, image, writer), image.name});
		else
			out.images.push_back(
			    {fastgltf::sources::BufferView{
			         writer.AddView(ktxImages[index]), fastgltf::MimeType::KTX2},
			     image.name});
	}
	writer.Finish();

	fastgltf::Exporter exporter;
	exporter.setExtrasWriteCallback(&WriteExtras);
	exporter.setUserPointer(&extras);
	auto written = exporter.writeGltfBinary(out);
	if (written.error() != fastgltf::Error::None)
		throw Error(
		    source,
		    std::format(
		        "fastgltf could not write it ({})", fastgltf::getErrorMessage(written.error())));

	// What it writes is held to what the reader takes, whose limits a source within them can cook past:
	// every level's indices are read, and tangents split vertices on seams.
	try
	{
		GltfFile::Parse(written.get().output, source.Name());
	}
	catch (const std::runtime_error &error)
	{
		throw Error(source, std::format("the reader would refuse what it cooks to: {}", error.what()));
	}
	return std::move(written.get().output);
}
} // namespace Jettison::Geometry
