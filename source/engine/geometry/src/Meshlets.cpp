#include <jettison/geometry/Meshlets.h>

#include "LevelError.h"

#include <fastgltf/core.hpp>
#include <fastgltf/glm_element_traits.hpp>
#include <fastgltf/tools.hpp>
#include <meshoptimizer.h>

// clusterlod.h uses assert without including it.
#include <cassert>
#define CLUSTERLOD_IMPLEMENTATION
#include <clusterlod.h>
#undef CLUSTERLOD_IMPLEMENTATION

#include <algorithm>
#include <array>
#include <bit>
#include <cfloat>
#include <cmath>
#include <cstring>
#include <format>
#include <iterator>
#include <stdexcept>
#include <string>
#include <utility>

#include <jettison/core/Bytes.h>
#include <jettison/geometry/GltfFile.h>
#include <jettison/math/Integer.h>
#include <jettison/math/Vector.h>

namespace Jettison::Geometry
{
namespace
{
constexpr std::array<char, 4> kMagic{'J', 'M', 'L', 'T'};

static_assert(kMagic.size() + sizeof(std::uint64_t) == kMeshletPrefixBytes);

// The file's words, and the pages' blocks, are 4-byte aligned: the vertex codec takes a stride of
// whole words, and a GPU reads the tables as words.
constexpr std::size_t kAlignment = 4;

// The children of a node of a depth's tree: a shallow tree, each node's children culled together. A
// setting once the traversal (J40) is measured.
constexpr std::size_t kNodeChildren = 8;

// The vertex codec's largest vertex, and so a stream's largest stride.
constexpr std::uint32_t kMaxStride = 256;

constexpr std::uint32_t kTriangleBytes = 3;

constexpr std::uint32_t kLeastMaxVertices = 3;

// What meshopt_decodeMeshlet writes a vertex reference as, though the pages store none.
constexpr std::size_t kVertexReferenceBytes = 4;

constexpr std::size_t kWord = 4;

// The words of each record, which the reader bounds a count by before it allocates: a part's 14
// words; a stream's 4 and its name's length; a node's and a group's 8; a meshlet's 16; a page's 6.
constexpr std::size_t kPartBytes = 14 * kWord;
constexpr std::size_t kLeastStreamBytes = 5 * kWord;
constexpr std::size_t kNodeBytes = 8 * kWord;
constexpr std::size_t kGroupBytes = 8 * kWord;
constexpr std::size_t kMeshletBytes = 16 * kWord;
constexpr std::size_t kPageBytes = 6 * kWord;


std::runtime_error Error(std::string_view name, std::string_view what)
{
	return std::runtime_error(std::format("Meshlet file {}: {}", name, what));
}


std::uint32_t ComponentBytes(std::uint32_t componentType)
{
	switch (static_cast<fastgltf::ComponentType>(componentType))
	{
		case fastgltf::ComponentType::Byte:
		case fastgltf::ComponentType::UnsignedByte: return 1;
		case fastgltf::ComponentType::Short:
		case fastgltf::ComponentType::UnsignedShort: return 2;
		case fastgltf::ComponentType::UnsignedInt:
		case fastgltf::ComponentType::Float: return 4;
		default: return 0;
	}
}


bool ValidComponents(std::uint32_t components)
{
	constexpr std::array kCounts{1u, 2u, 3u, 4u, 9u, 16u};
	return std::ranges::find(kCounts, components) != kCounts.end();
}


// The bytes a page decodes to, as DecodeMeshletPage lays them out.
std::uint64_t DecodedBytes(
    std::span<const MeshletStream> streams, std::uint64_t vertices, std::uint64_t triangles)
{
	std::uint64_t bytes = Math::AlignUp(triangles * kTriangleBytes, kAlignment);
	for (const MeshletStream &stream : streams)
		bytes += stream.stride * vertices;
	return bytes;
}


bool ValidBounds(const MeshletBounds &bounds)
{
	const bool centred = Math::IsFinite(bounds.centre);

	// Written so a NaN fails; an error of FLT_MAX is a group simplified no further.
	return centred && bounds.radius >= 0.0f && bounds.radius <= FLT_MAX && bounds.error >= 0.0f &&
	       bounds.error <= FLT_MAX;
}


// A cone as meshopt_computeMeshletBounds makes one: an axis of unit length or none, a cutoff in [0, 1].
bool ValidCone(const glm::vec3 &axis, float cutoff)
{
	const auto unit = [](float value) { return value >= -1.0f && value <= 1.0f; };
	return unit(axis.x) && unit(axis.y) && unit(axis.z) && cutoff >= 0.0f && cutoff <= 1.0f;
}


bool Within(
    std::uint64_t first, std::uint64_t count, std::uint64_t rangeFirst, std::uint64_t rangeCount)
{
	return first >= rangeFirst && count <= rangeCount && first - rangeFirst <= rangeCount - count;
}


// Every rule of the format past its bytes, which the writer holds itself to as the reader does, for a
// file whose page data is pageDataBytes long, held or not.
void Check(const MeshletFile &file, std::uint64_t pageDataBytes, std::string_view name)
{
	if (!IsValid(file.settings))
		throw Error(name, "its meshlet settings are out of range");
	std::uint64_t streams = 0;
	std::uint64_t nodes = 0;
	std::uint64_t groups = 0;
	std::uint64_t meshlets = 0;
	std::uint64_t pages = 0;
	for (std::size_t index = 0; index < file.parts.size(); ++index)
	{
		const MeshletPart &part = file.parts[index];
		const auto refuse = [&](std::string_view what)
		{ return Error(name, std::format("part {} {}", index, what)); };
		if (part.firstStream != streams || part.firstNode != nodes || part.firstGroup != groups ||
		    part.firstMeshlet != meshlets || part.firstPage != pages)
			throw refuse("does not follow the part before it in every table");
		if (part.streamCount == 0 || part.nodeCount == 0 || part.groupCount == 0 ||
		    part.meshletCount == 0 || part.pageCount == 0)
			throw refuse("is missing streams, nodes, groups, meshlets or pages");
		if (part.depthCount == 0 || part.depthCount > part.nodeCount)
			throw refuse(std::format("has {} depths for {} nodes", part.depthCount, part.nodeCount));
		streams += part.streamCount;
		nodes += part.nodeCount;
		groups += part.groupCount;
		meshlets += part.meshletCount;
		pages += part.pageCount;
		if (streams > file.streams.size() || nodes > file.nodes.size() || groups > file.groups.size() ||
		    meshlets > file.meshlets.size() || pages > file.pages.size())
			throw refuse("reaches past a table");
		const std::span partStreams{file.streams.data() + part.firstStream, part.streamCount};
		for (const MeshletStream &stream : partStreams)
		{
			const std::uint32_t size = ComponentBytes(stream.componentType) * stream.components;
			if (size == 0 || !ValidComponents(stream.components) || stream.stride < size ||
			    stream.stride % kAlignment != 0 || stream.stride > kMaxStride)
				throw refuse(
				    std::format("has a stream, {}, of a type or stride it cannot hold", stream.name));
		}

		// The depths' trees, each node a child of one other but the roots, every node reached from
		// them, so a traversal ends.
		std::vector<std::uint8_t> parents(part.nodeCount);
		std::vector<std::uint32_t> pending;
		for (std::uint32_t node = part.firstNode; node < part.firstNode + part.nodeCount; ++node)
		{
			const MeshletNode &read = file.nodes[node];
			if (!ValidBounds(read.bounds))
				throw refuse(std::format("has a node, {}, of bounds out of range", node));
			if (read.group >= 0)
			{
				if (!Within(
				        static_cast<std::uint32_t>(read.group), 1, part.firstGroup, part.groupCount) ||
				    read.childCount != 0 || read.firstChild != 0)
					throw refuse(
					    std::format("has a leaf, {}, of another part's group or with children", node));
				continue;
			}
			if (read.group != -1 || read.childCount == 0 ||
			    !Within(read.firstChild, read.childCount, part.firstNode, part.nodeCount))
				throw refuse(std::format("has a node, {}, whose children are not its part's", node));
			for (std::uint32_t child = read.firstChild; child < read.firstChild + read.childCount;
			     ++child)
				if (child < part.firstNode + part.depthCount || ++parents[child - part.firstNode] > 1)
					throw refuse(std::format("has a node, {}, that is a root or a child twice", child));
		}
		std::vector<bool> reached(part.nodeCount);
		pending.reserve(part.nodeCount);
		for (std::uint32_t root = 0; root < part.depthCount; ++root)
			pending.push_back(part.firstNode + root);
		while (!pending.empty())
		{
			const MeshletNode &node = file.nodes[pending.back()];
			reached[pending.back() - part.firstNode] = true;
			pending.pop_back();
			for (std::uint32_t child = 0; child < node.childCount; ++child)
				pending.push_back(node.firstChild + child);
		}
		if (std::ranges::find(reached, false) != reached.end())
			throw refuse("has a node no root reaches");

		std::uint32_t nextMeshlet = part.firstMeshlet;
		for (std::uint32_t group = part.firstGroup; group < part.firstGroup + part.groupCount; ++group)
		{
			const MeshletGroup &read = file.groups[group];
			if (!ValidBounds(read.bounds) || read.depth >= part.depthCount ||
			    read.firstMeshlet != nextMeshlet || read.meshletCount == 0 ||
			    !Within(read.firstMeshlet, read.meshletCount, part.firstMeshlet, part.meshletCount))
				throw refuse(std::format("has a group, {}, out of range or out of turn", group));
			for (std::uint32_t meshlet = read.firstMeshlet;
			     meshlet < read.firstMeshlet + read.meshletCount; ++meshlet)
				if (file.meshlets[meshlet].group != group)
					throw refuse(
					    std::format("has a meshlet, {}, of another group than its own", meshlet));
			nextMeshlet += read.meshletCount;
		}
		if (nextMeshlet != part.firstMeshlet + part.meshletCount)
			throw refuse("has meshlets in no group");

		nextMeshlet = part.firstMeshlet;
		for (std::uint32_t page = part.firstPage; page < part.firstPage + part.pageCount; ++page)
		{
			const MeshletPage &read = file.pages[page];
			if (read.firstMeshlet != nextMeshlet || read.meshletCount == 0 ||
			    !Within(read.firstMeshlet, read.meshletCount, part.firstMeshlet, part.meshletCount) ||
			    !Within(read.offset, read.size, 0, pageDataBytes))
				throw refuse(std::format("has a page, {}, out of range or out of turn", page));
			std::uint32_t vertices = 0;
			std::uint32_t triangles = 0;
			for (std::uint32_t inPage = read.firstMeshlet;
			     inPage < read.firstMeshlet + read.meshletCount; ++inPage)
			{
				const Meshlet &meshlet = file.meshlets[inPage];
				const bool refinedWithin =
				    meshlet.refined == -1 ||
				    (meshlet.refined >= 0 && Within(
				                                 static_cast<std::uint32_t>(meshlet.refined), 1,
				                                 part.firstGroup, part.groupCount));
				// Simplified from a finer group, one of a lower depth whose error is no more than its
				// own group's: a link to itself, or to a coarser group, makes a cut with nothing in it.
				const bool refinedFiner =
				    meshlet.refined == -1 ||
				    (refinedWithin &&
				     file.groups[static_cast<std::uint32_t>(meshlet.refined)].depth <
				         file.groups[meshlet.group].depth &&
				     file.groups[static_cast<std::uint32_t>(meshlet.refined)].bounds.error <=
				         file.groups[meshlet.group].bounds.error);
				if (!ValidBounds(meshlet.bounds) || !ValidCone(meshlet.coneAxis, meshlet.coneCutoff) ||
				    !refinedFiner || meshlet.page != page || meshlet.firstVertex != vertices ||
				    meshlet.firstTriangle != triangles || meshlet.vertexCount == 0 ||
				    meshlet.vertexCount > file.settings.maxVertices || meshlet.triangleCount == 0 ||
				    meshlet.triangleCount > file.settings.maxTriangles)
					throw refuse(std::format("has a meshlet, {}, out of range or out of turn", inPage));
				vertices += meshlet.vertexCount;
				triangles += meshlet.triangleCount;
			}
			if (vertices != read.vertexCount ||
			    DecodedBytes(partStreams, vertices, triangles) > kMeshletPageBytes)
				throw refuse(std::format("has a page, {}, whose meshlets do not fit it", page));
			nextMeshlet += read.meshletCount;
		}
		if (nextMeshlet != part.firstMeshlet + part.meshletCount)
			throw refuse("has meshlets on no page");
	}
	if (streams != file.streams.size() || nodes != file.nodes.size() || groups != file.groups.size() ||
	    meshlets != file.meshlets.size() || pages != file.pages.size())
		throw Error(name, "has records no part holds");
}


class Writer
{
  public:
	void Word(std::uint32_t value)
	{
		Bytes(&value, sizeof value);
	}


	void Signed(std::int32_t value)
	{
		Bytes(&value, sizeof value);
	}


	void Float(float value)
	{
		Bytes(&value, sizeof value);
	}


	void Long(std::uint64_t value)
	{
		Bytes(&value, sizeof value);
	}


	void Text(std::string_view text)
	{
		Word(static_cast<std::uint32_t>(text.size()));
		Bytes(text.data(), text.size());
		AlignToWord();
	}


	void Bounds(const MeshletBounds &bounds)
	{
		Float(bounds.centre.x);
		Float(bounds.centre.y);
		Float(bounds.centre.z);
		Float(bounds.radius);
		Float(bounds.error);
	}


	void Bytes(const void *pData, std::size_t size)
	{
		const auto *pBytes = static_cast<const std::byte *>(pData);
		m_bytes.insert(m_bytes.end(), pBytes, pBytes + size);
	}


	void AlignToWord()
	{
		m_bytes.resize(Math::AlignUp(m_bytes.size(), kAlignment));
	}


	std::vector<std::byte> &Data()
	{
		return m_bytes;
	}

  private:
	// The format is little-endian, as the machines the engine runs on are.
	static_assert(std::endian::native == std::endian::little);

	std::vector<std::byte> m_bytes;
};


class Reader
{
  public:
	Reader(std::span<const std::byte> bytes, std::string_view name) : m_bytes{bytes}, m_name{name}
	{
	}


	std::uint32_t Word()
	{
		return Read<std::uint32_t>();
	}


	std::int32_t Signed()
	{
		return Read<std::int32_t>();
	}


	float Float()
	{
		return Read<float>();
	}


	std::uint64_t Long()
	{
		return Read<std::uint64_t>();
	}


	std::string Text()
	{
		const std::uint32_t size = Word();
		const std::span<const std::byte> text =
		    Take(Math::AlignUp(std::size_t{size}, kAlignment)).first(size);
		return std::string{Core::AsText(text)};
	}


	MeshletBounds Bounds()
	{
		MeshletBounds bounds;
		bounds.centre.x = Float();
		bounds.centre.y = Float();
		bounds.centre.z = Float();
		bounds.radius = Float();
		bounds.error = Float();
		return bounds;
	}


	std::span<const std::byte> Take(std::size_t size)
	{
		if (size > m_bytes.size())
			throw Error(m_name, "is cut short");
		const std::span<const std::byte> taken = m_bytes.first(size);
		m_bytes = m_bytes.subspan(size);
		return taken;
	}


	// A count of records of at least recordBytes each, refused before anything is allocated for it
	// when the bytes left cannot hold them.
	std::uint32_t Count(std::size_t recordBytes)
	{
		const std::uint32_t count = Word();
		if (count > m_bytes.size() / recordBytes)
			throw Error(m_name, std::format("claims {} records that its bytes cannot hold", count));
		return count;
	}


	std::size_t Remaining() const
	{
		return m_bytes.size();
	}

  private:
	template <typename T> T Read()
	{
		T value;
		std::memcpy(&value, Take(sizeof value).data(), sizeof value);
		return value;
	}

	std::span<const std::byte> m_bytes;
	std::string_view m_name;
};


struct CutMeshlet
{
	clodBounds bounds;
	meshopt_Bounds cone{};
	int refined{};
	std::uint32_t group{};
	std::vector<std::uint32_t> vertices;
	std::vector<std::uint8_t> triangles;

	// Where its vertices are, for leaves', which a coarser meshlet has moved out; else as the primitive
	// has them.
	std::vector<glm::vec3> positions;
};


// A vertex position as its bits, for finding where primitives meet: alike for either sign of zero,
// which a mirrored half's seam has the other of.
using PositionBits = std::array<std::uint32_t, 3>;


PositionBits BitsOf(const glm::vec3 &position)
{
	const auto bits = [](float value)
	{ return std::bit_cast<std::uint32_t>(value == 0.0f ? 0.0f : value); };
	return {bits(position.x), bits(position.y), bits(position.z)};
}


std::vector<PositionBits> UsedPositions(
    std::span<const glm::vec3> positions, std::span<const std::uint32_t> indices)
{
	std::vector<PositionBits> used;
	used.reserve(indices.size());
	for (const std::uint32_t index : indices)
		used.push_back(BitsOf(positions[index]));
	std::ranges::sort(used);
	const auto [first, last] = std::ranges::unique(used);
	used.erase(first, last);
	return used;
}


struct ReadPrimitive
{
	std::vector<glm::vec3> positions;

	// Each vertex's normal, which the simplifier weighs, and then its texture coordinates, for where
	// their seams are.
	std::vector<float> attributes;
	std::size_t attributeCount{};
	std::vector<std::uint32_t> indices;
	std::vector<MeshletStream> streams;

	// Each stream's values at its stride, vertex after vertex.
	std::vector<std::vector<std::byte>> values;
};


ReadPrimitive Read(const GltfFile &cooked, const fastgltf::Primitive &primitive)
{
	const fastgltf::Asset &asset = cooked.Asset();
	ReadPrimitive read;
	const auto &positions = asset.accessors.at(primitive.findAttribute("POSITION")->accessorIndex);
	read.positions.resize(positions.count);
	fastgltf::copyFromAccessor<glm::vec3>(asset, positions, read.positions.data());
	const auto isTexCoord = [](const fastgltf::Attribute &attribute)
	{ return attribute.name.starts_with("TEXCOORD_"); };
	read.attributeCount =
	    kNormalWeights.size() +
	    (2 * static_cast<std::size_t>(std::ranges::count_if(primitive.attributes, isTexCoord)));
	read.attributes.resize(positions.count * read.attributeCount);
	std::size_t first = 0;
	const auto add = [&]<typename Vector>(const fastgltf::Attribute &attribute, Vector)
	{
		fastgltf::iterateAccessorWithIndex<Vector>(
		    asset, asset.accessors.at(attribute.accessorIndex),
		    [&](const Vector &value, std::size_t vertex)
		    {
			    std::memcpy(
			        &read.attributes[(vertex * read.attributeCount) + first], &value, sizeof value);
		    });
		first += sizeof(Vector) / sizeof(float);
	};
	add(*primitive.findAttribute("NORMAL"), glm::vec3{});
	for (const fastgltf::Attribute &attribute : primitive.attributes)
		if (isTexCoord(attribute))
			add(attribute, glm::vec2{});
	if (primitive.indicesAccessor)
	{
		const auto &indices = asset.accessors.at(*primitive.indicesAccessor);
		read.indices.resize(indices.count);
		fastgltf::copyFromAccessor<std::uint32_t>(asset, indices, read.indices.data());
	}
	for (const fastgltf::Attribute &attribute : primitive.attributes)
	{
		const fastgltf::Accessor &accessor = asset.accessors.at(attribute.accessorIndex);
		const fastgltf::BufferView &view = asset.bufferViews.at(accessor.bufferViewIndex.value());
		MeshletStream stream{
		    std::string{attribute.name}, static_cast<std::uint32_t>(accessor.componentType),
		    static_cast<std::uint32_t>(fastgltf::getNumComponents(accessor.type)), accessor.normalized,
		    0};
		const std::size_t size = std::size_t{ComponentBytes(stream.componentType)} * stream.components;
		stream.stride = static_cast<std::uint32_t>(Math::AlignUp(std::size_t{size}, kAlignment));
		const std::span<const std::byte> data =
		    fastgltf::DefaultBufferDataAdapter{}(asset, *accessor.bufferViewIndex);
		const std::size_t viewStride = view.byteStride.value_or(size);
		std::vector<std::byte> values(std::size_t{stream.stride} * accessor.count);
		for (std::size_t vertex = 0; vertex < accessor.count; ++vertex)
			std::memcpy(
			    values.data() + (vertex * stream.stride),
			    data.data() + accessor.byteOffset + (vertex * viewStride), size);
		read.streams.push_back(std::move(stream));
		read.values.push_back(std::move(values));
	}
	return read;
}


// Locks the ends of each edge only one of the triangles has, by the vertices' numbers.
void LockBorder(std::span<const std::uint32_t> indices, std::vector<std::uint8_t> &locks)
{
	std::vector<std::pair<std::uint32_t, std::uint32_t>> edges;
	edges.reserve(indices.size());
	for (std::size_t corner = 0; corner < indices.size(); ++corner)
	{
		const std::size_t next = corner % kTriangleBytes == 2 ? corner - 2 : corner + 1;
		edges.emplace_back(std::minmax(indices[corner], indices[next]));
	}
	std::ranges::sort(edges);
	for (auto edge = edges.begin(); edge != edges.end();)
	{
		const auto next = std::upper_bound(edge, edges.end(), *edge);
		if (next - edge == 1)
			locks[edge->first] = locks[edge->second] = meshopt_SimplifyVertex_Lock;
		edge = next;
	}
}


// clusterlod's DAG of the primitive, each group's meshlets in turn, and the trees over its groups.
void Cut(
    const ReadPrimitive &primitive, std::span<const std::uint8_t> locks,
    const MeshletSettings &settings, std::vector<CutMeshlet> &meshlets, std::vector<clodGroup> &groups,
    std::vector<clodNode> &nodes)
{
	clodConfig config = clodDefaultConfig(settings.maxTriangles);
	config.max_vertices = settings.maxVertices;

	// Simplification that keeps the mesh's attribute seams, as the cooked levels' does; where that gets
	// stuck, the permissive kind, which gives up an edge between normals for what it does to the light
	// and still keeps the textures'. Not the sloppy kind, which never sees the light: it drew a fold's
	// out over flat ground, and plates round a drum as shards, at next to no error.
	config.simplify_permissive = false;
	config.simplify_fallback_permissive = true;
	config.simplify_fallback_sloppy = false;

	// clusterlod moves the positions it is given out from what it has just simplified.
	std::vector<glm::vec3> positions = primitive.positions;
	config.simplify_dilate_borders = settings.leaves;

	clodMesh mesh{};
	mesh.indices = primitive.indices.data();
	mesh.index_count = primitive.indices.size();
	mesh.vertex_count = primitive.positions.size();
	mesh.vertex_positions = &positions.front().x;
	mesh.vertex_positions_stride = sizeof(glm::vec3);
	mesh.vertex_lock = locks.data();
	std::vector<float> weights(primitive.attributeCount);
	std::ranges::copy(kNormalWeights, weights.begin());
	mesh.vertex_attributes = primitive.attributes.data();
	mesh.vertex_attributes_stride = primitive.attributeCount * sizeof(float);
	mesh.attribute_weights = weights.data();
	mesh.attribute_count = weights.size();
	mesh.attribute_protect_mask = (1u << weights.size()) - (1u << kNormalWeights.size());
	clodBuild(
	    config, mesh,
	    [&](clodGroup group, const clodCluster *pClusters, std::size_t count)
	    {
		    const auto index = static_cast<std::uint32_t>(groups.size());
		    groups.push_back(group);
		    for (const clodCluster &cluster : std::span{pClusters, count})
		    {
			    CutMeshlet cut{cluster.bounds, {}, cluster.refined, index, {}, {}, {}};
			    cut.vertices.resize(cluster.vertex_count);
			    cut.triangles.resize(cluster.index_count);
			    clodLocalIndices(
			        cut.vertices.data(), cut.triangles.data(), cluster.indices, cluster.index_count);
			    cut.cone = meshopt_computeMeshletBounds(
			        cut.vertices.data(), cut.triangles.data(), cluster.index_count / kTriangleBytes,
			        &positions.front().x, positions.size(), sizeof(glm::vec3));
			    if (settings.leaves)
				    for (const std::uint32_t vertex : cut.vertices)
					    cut.positions.push_back(positions[vertex]);
			    meshlets.push_back(std::move(cut));
		    }
		    return static_cast<int>(index);
	    });

	std::size_t depths = 0;
	for (const clodGroup &group : groups)
		depths = std::max(depths, static_cast<std::size_t>(group.depth) + 1);
	nodes.resize(clodBuildHierarchyBound(groups.size(), kNodeChildren, depths));
	nodes.resize(clodBuildHierarchy(nodes.data(), groups.data(), groups.size(), kNodeChildren, depths));
}


MeshletBounds Bounds(const clodBounds &bounds)
{
	return {{bounds.center[0], bounds.center[1], bounds.center[2]}, bounds.radius, bounds.error};
}


void AddPart(
    MeshletFile &file, const ReadPrimitive &primitive, std::span<const std::uint8_t> locks,
    const MeshletSettings &settings, std::uint32_t mesh, std::uint32_t primitiveIndex,
    std::string_view name)
{
	std::vector<CutMeshlet> cut;
	std::vector<clodGroup> groups;
	std::vector<clodNode> nodes;
	Cut(primitive, locks, settings, cut, groups, nodes);

	MeshletPart part;
	part.mesh = mesh;
	part.primitive = primitiveIndex;
	part.vertexCount = static_cast<std::uint32_t>(primitive.positions.size());
	part.firstStream = static_cast<std::uint32_t>(file.streams.size());
	part.streamCount = static_cast<std::uint32_t>(primitive.streams.size());
	part.firstNode = static_cast<std::uint32_t>(file.nodes.size());
	part.nodeCount = static_cast<std::uint32_t>(nodes.size());
	part.firstGroup = static_cast<std::uint32_t>(file.groups.size());
	part.groupCount = static_cast<std::uint32_t>(groups.size());
	part.firstMeshlet = static_cast<std::uint32_t>(file.meshlets.size());
	part.meshletCount = static_cast<std::uint32_t>(cut.size());
	part.firstPage = static_cast<std::uint32_t>(file.pages.size());
	file.streams.insert(file.streams.end(), primitive.streams.begin(), primitive.streams.end());
	for (const clodGroup &group : groups)
		part.depthCount = std::max(part.depthCount, static_cast<std::uint32_t>(group.depth) + 1);
	for (const clodNode &node : nodes)
	{
		const bool leaf = node.group >= 0;
		file.nodes.push_back(
		    {Bounds(node.bounds), leaf ? node.group + static_cast<std::int32_t>(part.firstGroup) : -1,
		     leaf ? 0 : node.child_offset + part.firstNode, leaf ? 0 : node.child_count});
	}
	std::vector<std::uint32_t> groupMeshlets(groups.size());
	for (const CutMeshlet &meshlet : cut)
		++groupMeshlets[meshlet.group];
	std::uint32_t nextMeshlet = part.firstMeshlet;
	for (std::size_t group = 0; group < groups.size(); ++group)
	{
		file.groups.push_back(
		    {Bounds(groups[group].simplified), static_cast<std::uint32_t>(groups[group].depth),
		     nextMeshlet, groupMeshlets[group]});
		nextMeshlet += groupMeshlets[group];
	}

	const std::span streams{file.streams.data() + part.firstStream, part.streamCount};
	std::vector<std::vector<std::byte>> pageStreams(streams.size());
	std::vector<std::byte> pageTriangles;
	MeshletPage page{file.pageData.size(), 0, 0, part.firstMeshlet, 0};
	std::uint32_t pageTriangleCount = 0;
	const auto finish = [&]
	{
		Writer encoded;
		for (std::size_t stream = 0; stream < streams.size(); ++stream)
		{
			std::vector<unsigned char> block(
			    meshopt_encodeVertexBufferBound(page.vertexCount, streams[stream].stride));
			block.resize(meshopt_encodeVertexBuffer(
			    block.data(), block.size(), pageStreams[stream].data(), page.vertexCount,
			    streams[stream].stride));
			encoded.Word(static_cast<std::uint32_t>(block.size()));
			encoded.Bytes(block.data(), block.size());
			encoded.AlignToWord();
			pageStreams[stream].clear();
		}
		for (std::uint32_t index = page.firstMeshlet; index < page.firstMeshlet + page.meshletCount;
		     ++index)
		{
			const Meshlet &meshlet = file.meshlets[index];
			const std::span triangles{
			    reinterpret_cast<const unsigned char *>(pageTriangles.data()) +
			        (std::size_t{meshlet.firstTriangle} * kTriangleBytes),
			    std::size_t{meshlet.triangleCount} * kTriangleBytes};
			std::vector<unsigned char> block(meshopt_encodeMeshletBound(0, meshlet.triangleCount));
			block.resize(meshopt_encodeMeshlet(
			    block.data(), block.size(), nullptr, 0, triangles.data(), meshlet.triangleCount));
			encoded.Word(static_cast<std::uint32_t>(block.size()));
			encoded.Bytes(block.data(), block.size());
			encoded.AlignToWord();
		}
		page.size = static_cast<std::uint32_t>(encoded.Data().size());
		file.pageData.insert(file.pageData.end(), encoded.Data().begin(), encoded.Data().end());
		file.pages.push_back(page);
		page = {file.pageData.size(), 0, 0, page.firstMeshlet + page.meshletCount, 0};
		pageTriangles.clear();
		pageTriangleCount = 0;
	};

	for (const CutMeshlet &meshlet : cut)
	{
		const auto vertexCount = static_cast<std::uint32_t>(meshlet.vertices.size());
		const auto triangleCount =
		    static_cast<std::uint32_t>(meshlet.triangles.size() / kTriangleBytes);
		if (DecodedBytes(streams, vertexCount, triangleCount) > kMeshletPageBytes)
			throw Error(
			    name, std::format(
			              "mesh {}, primitive {}: a meshlet's vertices are more than a page holds",
			              mesh, primitiveIndex));
		if (page.meshletCount > 0 &&
		    DecodedBytes(streams, page.vertexCount + vertexCount, pageTriangleCount + triangleCount) >
		        kMeshletPageBytes)
			finish();
		file.meshlets.push_back(
		    {Bounds(meshlet.bounds),
		     {meshlet.cone.cone_axis[0], meshlet.cone.cone_axis[1], meshlet.cone.cone_axis[2]},
		     meshlet.cone.cone_cutoff,
		     meshlet.refined < 0 ? -1 : meshlet.refined + static_cast<std::int32_t>(part.firstGroup),
		     meshlet.group + part.firstGroup,
		     static_cast<std::uint32_t>(file.pages.size()),
		     page.vertexCount,
		     vertexCount,
		     pageTriangleCount,
		     triangleCount});
		for (std::size_t stream = 0; stream < streams.size(); ++stream)
		{
			if (!meshlet.positions.empty() && streams[stream].name == "POSITION")
			{
				const auto moved = std::as_bytes(std::span{meshlet.positions});
				pageStreams[stream].insert(pageStreams[stream].end(), moved.begin(), moved.end());
				continue;
			}
			for (const std::uint32_t vertex : meshlet.vertices)
			{
				const auto *pValue =
				    primitive.values[stream].data() + (std::size_t{vertex} * streams[stream].stride);
				pageStreams[stream].insert(
				    pageStreams[stream].end(), pValue, pValue + streams[stream].stride);
			}
		}
		const auto *pTriangles = reinterpret_cast<const std::byte *>(meshlet.triangles.data());
		pageTriangles.insert(pageTriangles.end(), pTriangles, pTriangles + meshlet.triangles.size());
		page.vertexCount += vertexCount;
		pageTriangleCount += triangleCount;
		++page.meshletCount;
	}
	finish();
	part.pageCount = static_cast<std::uint32_t>(file.pages.size()) - part.firstPage;
	file.parts.push_back(part);
}
} // namespace


bool IsValid(const MeshletSettings &settings)
{
	return settings.maxVertices >= kLeastMaxVertices &&
	       settings.maxVertices <= MeshletSettings::kLargestMaxVertices &&
	       settings.maxTriangles >= MeshletSettings::kLeastMaxTriangles &&
	       settings.maxTriangles <= MeshletSettings::kLargestMaxTriangles;
}


MeshletFile CookMeshlets(
    const GltfFile &cooked, const MeshletSettings &settings, std::string_view cookKey, bool terrainTile)
{
	if (!IsValid(settings))
		throw Error(cooked.Name(), "its meshlet settings are out of range");
	MeshletFile file;
	file.cookKey = cookKey;
	file.settings = {settings.maxVertices, settings.maxTriangles};
	const fastgltf::Asset &asset = cooked.Asset();
	for (std::size_t mesh = 0; mesh < asset.meshes.size(); ++mesh)
	{
		const auto &primitives = asset.meshes[mesh].primitives;
		const std::uint32_t finest = cooked.Levels(mesh).front().primitiveCount;
		std::vector<ReadPrimitive> read;
		std::vector<std::vector<PositionBits>> used;
		for (std::uint32_t index = 0; index < finest; ++index)
		{
			read.push_back(Read(cooked, primitives[index]));
			used.push_back(UsedPositions(read.back().positions, read.back().indices));
		}
		for (std::uint32_t index = 0; index < finest; ++index)
		{
			if (primitives[index].findAttribute("JOINTS_0") != primitives[index].attributes.end() ||
			    read[index].indices.empty())
				continue;

			// A vertex where another primitive's triangles meet this one's stays, so the two stay
			// joined.
			std::vector<std::uint8_t> locks(read[index].positions.size());
			for (std::size_t vertex = 0; vertex < locks.size(); ++vertex)
				for (std::size_t other = 0; other < used.size(); ++other)
					if (other != index &&
					    std::ranges::binary_search(used[other], BitsOf(read[index].positions[vertex])))
						locks[vertex] = meshopt_SimplifyVertex_Lock;
			if (terrainTile)
				LockBorder(read[index].indices, locks);
			AddPart(
			    file, read[index], locks, settings, static_cast<std::uint32_t>(mesh), index,
			    cooked.Name());
		}
	}
	Check(file, file.pageData.size(), cooked.Name());
	return file;
}


std::vector<std::byte> WriteMeshletFile(const MeshletFile &file, std::string_view name)
{
	Check(file, file.pageData.size(), name);
	Writer writer;
	writer.Bytes(kMagic.data(), kMagic.size());

	// The head's length, which is known when the head ends.
	writer.Long(0);
	writer.Text(file.cookKey);
	writer.Word(file.settings.maxVertices);
	writer.Word(file.settings.maxTriangles);
	writer.Word(static_cast<std::uint32_t>(file.parts.size()));
	for (const MeshletPart &part : file.parts)
		for (const std::uint32_t word :
		     {part.mesh, part.primitive, part.vertexCount, part.firstStream, part.streamCount,
		      part.firstNode, part.nodeCount, part.depthCount, part.firstGroup, part.groupCount,
		      part.firstMeshlet, part.meshletCount, part.firstPage, part.pageCount})
			writer.Word(word);
	writer.Word(static_cast<std::uint32_t>(file.streams.size()));
	for (const MeshletStream &stream : file.streams)
	{
		writer.Text(stream.name);
		writer.Word(stream.componentType);
		writer.Word(stream.components);
		writer.Word(stream.normalized ? 1 : 0);
		writer.Word(stream.stride);
	}
	writer.Word(static_cast<std::uint32_t>(file.nodes.size()));
	for (const MeshletNode &node : file.nodes)
	{
		writer.Bounds(node.bounds);
		writer.Signed(node.group);
		writer.Word(node.firstChild);
		writer.Word(node.childCount);
	}
	writer.Word(static_cast<std::uint32_t>(file.groups.size()));
	for (const MeshletGroup &group : file.groups)
	{
		writer.Bounds(group.bounds);
		writer.Word(group.depth);
		writer.Word(group.firstMeshlet);
		writer.Word(group.meshletCount);
	}
	writer.Word(static_cast<std::uint32_t>(file.meshlets.size()));
	for (const Meshlet &meshlet : file.meshlets)
	{
		writer.Bounds(meshlet.bounds);
		writer.Float(meshlet.coneAxis.x);
		writer.Float(meshlet.coneAxis.y);
		writer.Float(meshlet.coneAxis.z);
		writer.Float(meshlet.coneCutoff);
		writer.Signed(meshlet.refined);
		for (const std::uint32_t word :
		     {meshlet.group, meshlet.page, meshlet.firstVertex, meshlet.vertexCount,
		      meshlet.firstTriangle, meshlet.triangleCount})
			writer.Word(word);
	}
	writer.Word(static_cast<std::uint32_t>(file.pages.size()));
	for (const MeshletPage &page : file.pages)
	{
		writer.Long(page.offset);
		writer.Word(page.size);
		writer.Word(page.vertexCount);
		writer.Word(page.firstMeshlet);
		writer.Word(page.meshletCount);
	}
	writer.Long(file.pageData.size());
	const std::uint64_t headBytes = writer.Data().size();
	std::memcpy(writer.Data().data() + kMagic.size(), &headBytes, sizeof headBytes);
	writer.Bytes(file.pageData.data(), file.pageData.size());
	return std::move(writer.Data());
}


std::uint64_t ReadMeshletHeadSize(
    std::span<const std::byte> prefix, std::uint64_t fileSize, std::string_view name)
{
	Reader reader{prefix, name};
	if (std::memcmp(reader.Take(kMagic.size()).data(), kMagic.data(), kMagic.size()) != 0)
		throw Error(name, "is not a meshlet file");
	const std::uint64_t headBytes = reader.Long();
	if (headBytes < kMeshletPrefixBytes || headBytes > fileSize)
		throw Error(
		    name, std::format("declares a head of {} bytes in a file of {}", headBytes, fileSize));
	return headBytes;
}


MeshletFile ReadMeshletHead(
    std::span<const std::byte> head, std::uint64_t fileSize, std::string_view name)
{
	if (ReadMeshletHeadSize(head.first(std::min(head.size(), kMeshletPrefixBytes)), fileSize, name) !=
	    head.size())
		throw Error(name, "declares a head of another length than the one read");
	Reader reader{head.subspan(kMeshletPrefixBytes), name};
	MeshletFile file;
	file.cookKey = reader.Text();
	file.settings.maxVertices = reader.Word();
	file.settings.maxTriangles = reader.Word();
	file.parts.resize(reader.Count(kPartBytes));
	for (MeshletPart &part : file.parts)
		for (std::uint32_t *pWord :
		     {&part.mesh, &part.primitive, &part.vertexCount, &part.firstStream, &part.streamCount,
		      &part.firstNode, &part.nodeCount, &part.depthCount, &part.firstGroup, &part.groupCount,
		      &part.firstMeshlet, &part.meshletCount, &part.firstPage, &part.pageCount})
			*pWord = reader.Word();
	file.streams.resize(reader.Count(kLeastStreamBytes));
	for (MeshletStream &stream : file.streams)
	{
		stream.name = reader.Text();
		stream.componentType = reader.Word();
		stream.components = reader.Word();
		const std::uint32_t normalized = reader.Word();
		if (normalized > 1)
			throw Error(name, "has a stream neither normalised nor not");
		stream.normalized = normalized == 1;
		stream.stride = reader.Word();
	}
	file.nodes.resize(reader.Count(kNodeBytes));
	for (MeshletNode &node : file.nodes)
		node = {reader.Bounds(), reader.Signed(), reader.Word(), reader.Word()};
	file.groups.resize(reader.Count(kGroupBytes));
	for (MeshletGroup &group : file.groups)
		group = {reader.Bounds(), reader.Word(), reader.Word(), reader.Word()};
	file.meshlets.resize(reader.Count(kMeshletBytes));
	for (Meshlet &meshlet : file.meshlets)
		meshlet = {reader.Bounds(), {reader.Float(), reader.Float(), reader.Float()},
		           reader.Float(),  reader.Signed(),
		           reader.Word(),   reader.Word(),
		           reader.Word(),   reader.Word(),
		           reader.Word(),   reader.Word()};
	file.pages.resize(reader.Count(kPageBytes));
	for (MeshletPage &page : file.pages)
		page = {reader.Long(), reader.Word(), reader.Word(), reader.Word(), reader.Word()};
	const std::uint64_t pageData = reader.Long();
	if (reader.Remaining() != 0)
		throw Error(name, "declares a head that ends before its records do");
	if (pageData != fileSize - head.size())
		throw Error(
		    name,
		    std::format("declares {} bytes of pages and holds {}", pageData, fileSize - head.size()));
	Check(file, pageData, name);
	return file;
}


MeshletFile ReadMeshletFile(std::span<const std::byte> bytes, std::string_view name)
{
	const std::uint64_t headBytes = ReadMeshletHeadSize(
	    bytes.first(std::min(bytes.size(), kMeshletPrefixBytes)), bytes.size(), name);
	MeshletFile file = ReadMeshletHead(bytes.first(headBytes), bytes.size(), name);
	const std::span<const std::byte> pages = bytes.subspan(headBytes);
	file.pageData.assign(pages.begin(), pages.end());
	return file;
}


std::vector<std::byte> DecodeMeshletPage(
    const MeshletFile &file, std::size_t page, std::string_view name)
{
	const MeshletPage &read = file.pages.at(page);
	if (!Within(read.offset, read.size, 0, file.pageData.size()))
		throw Error(name, std::format("page {} is past the page data held", page));
	return DecodeMeshletPage(
	    file, page, std::span{file.pageData}.subspan(read.offset, read.size), name);
}


std::vector<std::byte> DecodeMeshletPage(
    const MeshletFile &file, std::size_t page, std::span<const std::byte> encoded,
    std::string_view name)
{
	const MeshletPage &read = file.pages.at(page);
	if (encoded.size() != read.size)
		throw Error(
		    name, std::format("page {} read {} bytes, not its {}", page, encoded.size(), read.size));
	const MeshletPart &part =
	    *std::prev(std::ranges::upper_bound(file.parts, page, {}, &MeshletPart::firstPage));
	const std::span streams{file.streams.data() + part.firstStream, part.streamCount};
	const std::span meshlets{file.meshlets.data() + read.firstMeshlet, read.meshletCount};
	std::uint32_t triangles = 0;
	for (const Meshlet &meshlet : meshlets)
		triangles += meshlet.triangleCount;
	std::vector<std::byte> decoded(DecodedBytes(streams, read.vertexCount, triangles));
	const auto refuse = [&](std::string_view what)
	{ return Error(name, std::format("page {} {}", page, what)); };

	Reader reader{encoded, name};
	const auto block = [&]
	{
		const std::uint32_t size = reader.Word();
		if (size > reader.Remaining())
			throw refuse("has a block past its end");
		const std::span<const std::byte> bytes =
		    reader.Take(Math::AlignUp(std::size_t{size}, kAlignment)).first(size);
		return std::span{reinterpret_cast<const unsigned char *>(bytes.data()), bytes.size()};
	};
	std::size_t offset = 0;
	for (const MeshletStream &stream : streams)
	{
		const auto bytes = block();
		if (meshopt_decodeVertexBuffer(
		        decoded.data() + offset, read.vertexCount, stream.stride, bytes.data(), bytes.size()) !=
		    0)
			throw refuse(std::format("has a stream, {}, that does not decode", stream.name));
		offset += std::size_t{stream.stride} * read.vertexCount;
	}
	std::vector<unsigned char> scratch(
	    Math::AlignUp(std::size_t{file.settings.maxTriangles} * kTriangleBytes, kAlignment));
	for (const Meshlet &meshlet : meshlets)
	{
		const auto bytes = block();
		const std::size_t size = std::size_t{meshlet.triangleCount} * kTriangleBytes;
		if (meshopt_decodeMeshlet(
		        nullptr, 0, kVertexReferenceBytes, scratch.data(), meshlet.triangleCount,
		        kTriangleBytes, bytes.data(), bytes.size()) != 0)
			throw refuse("has a meshlet's triangles that do not decode");
		if (std::any_of(
		        scratch.begin(), scratch.begin() + static_cast<std::ptrdiff_t>(size),
		        [&](unsigned char index) { return index >= meshlet.vertexCount; }))
			throw refuse("has a triangle past its meshlet's vertices");
		std::memcpy(decoded.data() + offset, scratch.data(), size);
		offset += size;
	}
	if (reader.Remaining() != 0)
		throw refuse("has bytes left over");
	return decoded;
}
} // namespace Jettison::Geometry
