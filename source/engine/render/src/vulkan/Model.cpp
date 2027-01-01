#include "vulkan/Model.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <exception>
#include <format>
#include <limits>
#include <optional>
#include <ranges>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <jettison/core/Assert.h>
#include <jettison/core/Log.h>
#include <jettison/geometry/Cook.h>
#include <jettison/geometry/GltfFile.h>
#include <jettison/math/Integer.h>
#include <jettison/profile/FrameEvents.h>

#include "RenderLog.h"
#include "vulkan/MeshletStreamer.h"

namespace Jettison::Render
{
namespace
{
// A stream's values and the table's entries are read a 32-bit word at a time (mesh_vertex.glsl), so
// every offset and stride is whole words; a stream starts on kStreamTableAlignment, a vec4's.
constexpr std::size_t kStreamWord = 4;

constexpr std::string_view kModelEvents{"models"};


// A triangle's area against its edges' squared lengths below which it is a sliver of no width, whose
// texture coordinates say nothing of how they spread over a surface.
constexpr float kSliverArea = 1e-6f;


// The square units of the triangles together.
float Surface(std::span<const Vertex> vertices, std::span<const std::uint32_t> indices)
{
	double twice = 0.0;
	for (std::size_t first = 0; first + 2 < indices.size(); first += 3)
	{
		const glm::vec3 p0 = vertices[indices[first]].pos;
		twice += glm::length(
		    glm::cross(vertices[indices[first + 1]].pos - p0, vertices[indices[first + 2]].pos - p0));
	}
	return static_cast<float>(twice * 0.5);
}


// How many texture coordinates of the set a unit of length spans over the triangles as a whole.
float MeanCoordinatesPerUnit(
    std::span<const Vertex> vertices, std::span<const std::uint32_t> indices,
    const VertexSetStream &set)
{
	if (set.components < 2)
		return 0.0f;
	const auto coordinate = [&set](std::uint32_t vertex)
	{
		const std::size_t at = std::size_t{vertex} * set.components;
		return glm::vec2{set.dequant.z, set.dequant.w} * glm::vec2{set.values[at], set.values[at + 1]};
	};
	double surface = 0.0;
	double spanned = 0.0;
	for (std::size_t first = 0; first + 2 < indices.size(); first += 3)
	{
		const glm::vec3 p0 = vertices[indices[first]].pos;
		surface += glm::length(
		    glm::cross(vertices[indices[first + 1]].pos - p0, vertices[indices[first + 2]].pos - p0));
		const glm::vec2 uv0 = coordinate(indices[first]);
		const glm::vec2 du1 = coordinate(indices[first + 1]) - uv0;
		const glm::vec2 du2 = coordinate(indices[first + 2]) - uv0;
		spanned += std::abs(du1.x * du2.y - du1.y * du2.x);
	}
	return surface > 0.0 ? static_cast<float>(std::sqrt(spanned / surface)) : 0.0f;
}


// The fewest texture coordinates of the set a unit of length spans as a device's level of detail reads
// them, over the triangles: on each, along the map from its plane to its coordinates' shorter axis,
// or its longer one over the most anisotropy a pixel is filtered with (kMaterialAnisotropy), whichever
// is more, which a draw that covers a unit with at most so many pixels samples no finer than. A
// triangle whose coordinates meet at a point is sampled at the finest level, and gives 0.
float FewestCoordinatesPerUnit(
    const std::vector<Vertex> &vertices, const std::vector<uint32_t> &indices,
    const VertexSetStream &set)
{
	if (set.components < 2)
		return 0.0f;
	const auto coordinate = [&set](std::uint32_t vertex)
	{
		const std::size_t at = std::size_t{vertex} * set.components;
		return glm::vec2{set.dequant.x, set.dequant.y} +
		       glm::vec2{set.dequant.z, set.dequant.w} *
		           glm::vec2{set.values.at(at), set.values.at(at + 1)};
	};

	// A pixel's footprint along any two square screen axes is at least the longer axis over the root
	// of two.
	const float longest = std::sqrt(2.0f) * kMaterialAnisotropy;
	float fewest = std::numeric_limits<float>::infinity();
	for (std::size_t first = 0; first + 2 < indices.size(); first += 3)
	{
		const glm::vec3 p0 = vertices.at(indices[first]).pos;
		const glm::vec3 edge1 = vertices.at(indices[first + 1]).pos - p0;
		const glm::vec3 edge2 = vertices.at(indices[first + 2]).pos - p0;
		const float length1 = glm::length(edge1);
		const float area = glm::length(glm::cross(edge1, edge2));
		if (!(area > kSliverArea * (glm::dot(edge1, edge1) + glm::dot(edge2, edge2))))
			continue;

		// The edges in the plane's own axes, the first along x, and the map from the plane to the
		// coordinates that takes them to the coordinates' edges, by its singular values.
		const float along = glm::dot(edge2, edge1) / length1;
		const float across = area / length1;
		const glm::vec2 uv0 = coordinate(indices[first]);
		const glm::vec2 du1 = coordinate(indices[first + 1]) - uv0;
		const glm::vec2 du2 = coordinate(indices[first + 2]) - uv0;
		const glm::vec2 column1 = du1 / length1;
		const glm::vec2 column2 = (du2 - du1 * (along / length1)) / across;
		const float frobenius = glm::dot(column1, column1) + glm::dot(column2, column2);
		const float determinant = column1.x * column2.y - column1.y * column2.x;
		const float spread =
		    std::sqrt(std::max(frobenius * frobenius - 4.0f * determinant * determinant, 0.0f));
		const float longer = std::sqrt(0.5f * (frobenius + spread));
		const float shorter = std::sqrt(std::max(0.5f * (frobenius - spread), 0.0f));
		const float read = std::max(shorter, longer / longest);
		if (std::isfinite(read))
			fewest = std::min(fewest, read);
	}
	return std::isfinite(fewest) ? fewest : 0.0f;
}


// The stream table, then each set's values as its entry says, in set order.
std::vector<std::byte> PackStreams(
    const std::vector<VertexSetStream> &texCoords, const std::vector<VertexSetStream> &colors,
    std::size_t vertexCount, const std::string &name)
{
	std::array<GpuVertexStream, kStreamTableEntries> table{};
	std::vector<std::byte> bytes(sizeof table);
	const auto add = [&](const VertexSetStream &set, GpuVertexStream &entry)
	{
		const bool unorm16 = set.type == VertexSetStream::Type::Unorm16;
		const std::size_t stride = Math::AlignUp(
		    (unorm16 ? sizeof(std::uint16_t) : sizeof(float)) * set.components, kStreamWord);
		const std::size_t offset = Math::AlignUp(bytes.size(), kStreamTableAlignment);
		if (stride * vertexCount > std::numeric_limits<std::uint32_t>::max() - offset)
			throw std::runtime_error(
			    "A model's texture coordinate and colour sets are past 4 GiB together: " + name);
		entry = {
		    static_cast<std::uint32_t>(offset), static_cast<std::uint32_t>(stride), set.components,
		    set.type, set.dequant};
		bytes.resize(offset + (stride * vertexCount));
		for (std::size_t vertex = 0; vertex < vertexCount; ++vertex)
			for (std::uint32_t component = 0; component < set.components; ++component)
			{
				const float value = set.values[(vertex * set.components) + component];
				std::byte *pAt = bytes.data() + offset + (vertex * stride);
				if (unorm16)
				{
					const std::uint16_t stored = Math::ToUnorm16(value);
					std::memcpy(pAt + (component * sizeof stored), &stored, sizeof stored);
				}
				else
					std::memcpy(pAt + (component * sizeof value), &value, sizeof value);
			}
	};
	for (std::size_t set = 0; set < texCoords.size(); ++set)
		add(texCoords[set], table.at(set));
	for (std::size_t set = 0; set < colors.size(); ++set)
		add(colors[set], table.at(Geometry::kMaxVertexSets + set));
	std::memcpy(bytes.data(), table.data(), sizeof table);
	return bytes;
}


// The bytes PackStreams makes of the sets for so many vertices.
std::uint64_t StreamBytes(
    const std::vector<VertexSetStream> &texCoords, const std::vector<VertexSetStream> &colors,
    std::size_t vertexCount)
{
	std::uint64_t bytes = sizeof(std::array<GpuVertexStream, kStreamTableEntries>);
	for (const auto *pSets : {&texCoords, &colors})
		for (const VertexSetStream &set : *pSets)
		{
			const bool unorm16 = set.type == VertexSetStream::Type::Unorm16;
			const std::size_t stride = Math::AlignUp(
			    (unorm16 ? sizeof(std::uint16_t) : sizeof(float)) * set.components, kStreamWord);
			bytes = Math::AlignUp(bytes, kStreamTableAlignment) + (stride * vertexCount);
		}
	return bytes;
}


// The morph targets' words for the first vertexCount vertices as the deform pass reads them, by target
// (deform.comp's Morph), so a draw reads only the deltas of the shapes it weighs: where the deltas
// start, in words from the first; each target's run's start, and one past the last; then the deltas,
// each target's rising by vertex, the vertex in the place MorphTargets gives the target.
std::vector<std::byte> PackMorph(const MorphTargets &morph, std::size_t vertexCount)
{
	const auto start = static_cast<std::uint32_t>(1 + morph.targets + 1);
	const std::size_t deltas = morph.first.at(vertexCount);
	std::vector<std::uint32_t> first(std::size_t{morph.targets} + 1, 0);
	for (std::size_t delta = 0; delta < deltas; ++delta)
		++first[morph.deltas[delta].target + 1];
	for (std::size_t target = 0; target < morph.targets; ++target)
		first[target + 1] += first[target];
	std::vector<MorphDelta> byTarget(deltas);
	std::vector<std::uint32_t> next(first.begin(), first.end() - 1);
	for (std::uint32_t vertex = 0; vertex < vertexCount; ++vertex)
		for (std::uint32_t delta = morph.first[vertex]; delta < morph.first[vertex + 1]; ++delta)
		{
			MorphDelta &placed = byTarget[next[morph.deltas[delta].target]++];
			placed = morph.deltas[delta];
			placed.target = vertex;
		}
	std::vector<std::byte> bytes((std::size_t{start} * sizeof start) + (deltas * sizeof(MorphDelta)));
	std::memcpy(bytes.data(), &start, sizeof start);
	std::memcpy(bytes.data() + sizeof start, first.data(), first.size() * sizeof start);
	std::memcpy(
	    bytes.data() + (std::size_t{start} * sizeof start), byTarget.data(),
	    deltas * sizeof(MorphDelta));
	return bytes;
}


// Where PackMorph's words start in the stream buffer, after the sets, and the bytes they add to it.
std::uint64_t MorphOffset(
    const std::vector<VertexSetStream> &texCoords, const std::vector<VertexSetStream> &colors,
    std::size_t vertexCount)
{
	return Math::AlignUp(StreamBytes(texCoords, colors, vertexCount), kStreamTableAlignment);
}


std::uint64_t MorphBytes(const MorphTargets &morph, std::size_t vertexCount)
{
	if (morph.targets == 0)
		return 0;
	return ((std::uint64_t{morph.targets} + 2) * sizeof(std::uint32_t)) +
	       (std::uint64_t{morph.first.at(vertexCount)} * sizeof(MorphDelta));
}


// Each of the values' vertices, components a vertex, in the order given: the new vertex's old one.
void Reorder(
    std::vector<float> &values, std::uint32_t components, const std::vector<std::uint32_t> &order)
{
	std::vector<float> reordered;
	reordered.reserve(values.size());
	for (const std::uint32_t vertex : order)
		reordered.insert(
		    reordered.end(), values.begin() + (std::ptrdiff_t{vertex} * components),
		    values.begin() + (std::ptrdiff_t{vertex + 1} * components));
	values = std::move(reordered);
}
} // namespace


VkVertexInputBindingDescription VertexBindingDescription()
{
	VkVertexInputBindingDescription bindingDescription{};
	bindingDescription.binding = 0;
	bindingDescription.stride = sizeof(Vertex);
	bindingDescription.inputRate = VK_VERTEX_INPUT_RATE_VERTEX;
	return bindingDescription;
}


std::vector<VkVertexInputAttributeDescription> VertexAttributeDescriptions()
{
	return {
	    {0, 0, VK_FORMAT_R32G32B32_SFLOAT, offsetof(Vertex, pos)},
	    {1, 0, VK_FORMAT_R32G32B32_SFLOAT, offsetof(Vertex, normal)},
	    {2, 0, VK_FORMAT_R32G32B32A32_SFLOAT, offsetof(Vertex, tangent)}};
}


TextureData ModelPrimitive::DecodeBaseColor(TranscodeTarget target, std::string_view name) const
{
	return baseColorKtx2 ? DecodeKtx2(baseColorImageData, target, name)
	                     : DecodeImage(baseColorImageData, true, name);
}


std::unique_ptr<Model> Model::FromGltf(
    const Geometry::GltfFile &file, std::size_t meshIndex, std::size_t skinJoints,
    std::string_view name)
{
	auto pModel = std::make_unique<Model>();
	pModel->m_name = name;
	const Geometry::Garment *pGarment = file.GarmentOf(file.Follows(meshIndex).value_or(meshIndex));
	if (pGarment != nullptr)
	{
		pModel->m_clothJoints = pGarment->vertices.size();
		pModel->m_clothReach = pGarment->mark.reach;
	}
	pModel->m_skinJoints = skinJoints + pModel->m_clothJoints;
	pModel->ReadGltf(file, meshIndex, skinJoints);
	return pModel;
}


std::unique_ptr<Model> Model::FromMeshes(
    std::vector<MeshLevel> levels, const glm::vec3 &color, std::string_view name)
{
	if (levels.empty())
		throw std::runtime_error("A procedural model needs a level of detail: " + std::string{name});
	auto pModel = std::make_unique<Model>();
	Model &model = *pModel;
	model.m_name = name;
	model.m_texCoordRoles = {std::string{Geometry::kDefaultTexCoordRole}};
	model.m_colorRoles = {std::string{Geometry::kDefaultColorRole}};
	VertexSetStream &texCoords = model.m_texCoordSets.emplace_back();
	texCoords.components = 2;
	VertexSetStream &colors = model.m_colorSets.emplace_back();
	colors.components = 3;
	for (MeshLevel &level : levels)
	{
		if (level.vertices.empty() || level.indices.empty() ||
		    level.texCoords.size() != level.vertices.size())
			throw std::runtime_error(
			    "A procedural model needs vertices, a texture coordinate each, and indices: " +
			    std::string{name});
		for (const glm::vec2 &texCoord : level.texCoords)
			texCoords.values.insert(texCoords.values.end(), {texCoord.x, texCoord.y});
		for (std::size_t vertex = 0; vertex < level.vertices.size(); ++vertex)
			colors.values.insert(colors.values.end(), {color.r, color.g, color.b});

		// One vertex and index buffer for every level, so a level is a run of indices into it.
		const auto base = static_cast<uint32_t>(model.m_vertices.size());
		const auto firstIndex = static_cast<uint32_t>(model.m_indices.size());
		model.m_vertices.insert(model.m_vertices.end(), level.vertices.begin(), level.vertices.end());
		for (const uint32_t index : level.indices)
			model.m_indices.push_back(base + index);
		model.m_lods.push_back(
		    {static_cast<uint32_t>(model.m_primitives.size()), 1, level.error, level.error});
		model.m_primitives.push_back({firstIndex, static_cast<uint32_t>(level.indices.size()), {}});
	}
	model.Finish();

	// As the cook chooses a file's, of the model's breadth.
	model.m_rayLod = Geometry::CoarsestWithin(
	    model.m_lods, Geometry::LodSettings::kDefaultRayTracingError * 2.0f * model.m_bounds.radius);
	return pModel;
}


void Model::MakeLevelBuffers(DeviceContext &deviceContext, std::uint32_t levels)
{
	const Profile::ScopedEvent event{kModelEvents, m_bufferName};
	const LevelExtent &extent = m_levelExtents.at(levels - 1);
	std::vector<std::byte> streams =
	    PackStreams(m_texCoordSets, m_colorSets, extent.vertices, m_bufferName);
	const std::uint64_t morphOffset = MorphOffset(m_texCoordSets, m_colorSets, extent.vertices);
	if (m_morph.targets != 0)
	{
		const std::vector<std::byte> morph = PackMorph(m_morph, extent.vertices);
		streams.resize(morphOffset);
		streams.insert(streams.end(), morph.begin(), morph.end());
	}
	const std::array<DeviceContext::DeviceBufferData, 3> data{{
	    {m_vertices.data(), VkDeviceSize{sizeof(Vertex)} * extent.vertices,
	     VK_BUFFER_USAGE_VERTEX_BUFFER_BIT | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT |
	         deviceContext.StructureInputUsage(),
	     m_bufferName + "-vertex"},
	    {m_indices.data(), VkDeviceSize{sizeof(std::uint32_t)} * extent.indices,
	     VK_BUFFER_USAGE_INDEX_BUFFER_BIT | deviceContext.StructureInputUsage(),
	     m_bufferName + "-index"},
	    {streams.data(), streams.size(), VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT,
	     m_bufferName + "-streams", kStreamTableAlignment},
	}};
	std::vector<Buffer> made = deviceContext.CreateDeviceBuffers(data);
	m_vertexBuffer = std::move(made[0]);
	m_indexBuffer = std::move(made[1]);
	m_streamBuffer = std::move(made[2]);
	m_vertexAddress = deviceContext.GetBufferAddress(m_vertexBuffer);
	m_vertexCount = extent.vertices;
	m_streamAddress = deviceContext.GetBufferAddress(m_streamBuffer);
	JETTISON_VERIFY(IsStreamTableAligned(m_streamAddress));
	m_morphAddress = m_morph.targets != 0 ? m_streamAddress + morphOffset : 0;
	m_levelsLoaded = levels;
}


void Model::LoadLevels(
    DeviceContext &deviceContext, std::uint32_t levels, Buffer &vertexBuffer, Buffer &indexBuffer,
    Buffer &streamBuffer)
{
	if (levels == 0 || levels > m_levelExtents.size() ||
	    m_vertices.size() < m_levelExtents[levels - 1].vertices)
		throw std::logic_error(
		    std::format("model {} has no CPU copy of its coarsest {} levels", m_name, levels));
	Buffer vertex = std::exchange(m_vertexBuffer, {});
	Buffer index = std::exchange(m_indexBuffer, {});
	Buffer stream = std::exchange(m_streamBuffer, {});
	const std::uint32_t loaded = m_levelsLoaded;
	const auto restore = [&]
	{
		m_vertexBuffer = std::move(vertex);
		m_indexBuffer = std::move(index);
		m_streamBuffer = std::move(stream);
		m_vertexAddress = deviceContext.GetBufferAddress(m_vertexBuffer);
		m_streamAddress = deviceContext.GetBufferAddress(m_streamBuffer);
		m_vertexCount = m_levelExtents[loaded - 1].vertices;
		m_morphAddress = m_morph.targets != 0
		                     ? m_streamAddress + MorphOffset(m_texCoordSets, m_colorSets, m_vertexCount)
		                     : 0;
		m_levelsLoaded = loaded;
	};
	try
	{
		MakeLevelBuffers(deviceContext, levels);
	}
	catch (...)
	{
		restore();
		throw;
	}
	vertexBuffer = std::move(vertex);
	indexBuffer = std::move(index);
	streamBuffer = std::move(stream);
}


void Model::Upload(DeviceContext &deviceContext, const std::string &name, MeshletStreamer *pStreamer)
{
	m_bufferName = name;
	MakeLevelBuffers(deviceContext, 1);
	if (!m_meshletBytes.empty())
		m_meshletsWaiting = !PlaceMeshlets(deviceContext, pStreamer);

	// The device has its copy; the primitives keep their index counts, and the bounds are made. A
	// model of finer levels keeps the vertices and sets for them.
	// shortcut: the CPU holds every level of such a model as long as it is drawn; read the finer ones
	// again from its file, by range, when a scene's models show in the process's memory.
	if (m_levelExtents.size() <= 1)
	{
		std::vector<Vertex>{}.swap(m_vertices);
		std::vector<uint32_t>{}.swap(m_indices);
		std::vector<VertexSetStream>{}.swap(m_texCoordSets);
		std::vector<VertexSetStream>{}.swap(m_colorSets);
		std::vector<std::uint32_t>{}.swap(m_morph.first);
		std::vector<MorphDelta>{}.swap(m_morph.deltas);
	}
}


bool Model::PlaceMeshlets(DeviceContext &deviceContext, MeshletStreamer *pStreamer)
{
	const std::string &name = m_bufferName;
	const Profile::ScopedEvent event{kModelEvents, name};

	// The meshlets are a second way to draw what the buffers above already draw: one that does
	// not fit on the device leaves the model drawing indexed.
	try
	{
		if (pStreamer == nullptr)
			throw std::runtime_error("no streamer to place its pages");
		const std::size_t pinned =
		    static_cast<std::size_t>(std::ranges::count(m_meshletMap.pinned, true));

		// The map is copied, as one the pool has no room for yet is kept to place later.
		std::optional<MeshletStreamer::Added> added =
		    pStreamer->Add(*this, m_meshletMap, m_meshletPages, m_meshletSource);
		if (!added && pinned <= pStreamer->SlotCount())
			return false;
		if (!added)
			throw std::runtime_error(
			    std::format(
			        "the page pool's {} slots cannot hold the {} its pinned pages take",
			        pStreamer->SlotCount(), pinned));
		m_meshletStream = added->id;
		m_meshletTables = std::move(added->tables);
		// Its pinned pages' places, and its groups resident as those alone make them: the pages
		// that are not have no place for the stages to read.
		GpuMeshletHeader header;
		std::memcpy(&header, m_meshletBytes.data(), sizeof header);
		std::memcpy(
		    m_meshletBytes.data() + header.pageOffset, added->addresses.data(),
		    added->addresses.size() * sizeof(GpuMeshletPage));
		std::memcpy(
		    m_meshletBytes.data() + header.groupOffset, m_meshletTables->groups.data(),
		    m_meshletTables->groups.size() * sizeof(GpuMeshletGroup));

		// The streamer copies pages' entries and group tables in, and the feedback out.
		m_meshletBuffer = deviceContext.CreateDeviceBuffer(
		    m_meshletBytes.data(), m_meshletBytes.size(),
		    VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT | VK_BUFFER_USAGE_TRANSFER_SRC_BIT |
		        VK_BUFFER_USAGE_TRANSFER_DST_BIT,
		    name + "-meshlets", kStreamTableAlignment);
		m_meshletAddress = deviceContext.GetBufferAddress(m_meshletBuffer);
		JETTISON_VERIFY(IsStreamTableAligned(m_meshletAddress));
		pStreamer->Attach(m_meshletStream, m_meshletBuffer.handle, header);
	}
	catch (const std::exception &error)
	{
		if (m_meshletBuffer.handle != VK_NULL_HANDLE)
			deviceContext.Finish();
		m_meshletBuffer = {};

		// No frame has drawn from its slots.
		if (m_meshletStream != 0)
			pStreamer->Free(pStreamer->Remove(m_meshletStream));
		m_meshletStream = 0;
		m_meshletAddress = 0;
		m_meshletRanges.clear();
		m_meshletTables.reset();
		Core::Log(
		    Core::Severity::Warning, kRender, "model {} draws on the indexed path: {}", name,
		    error.what());
	}
	m_meshletsWaiting = false;
	std::vector<std::byte>{}.swap(m_meshletBytes);
	std::vector<std::vector<std::byte>>{}.swap(m_meshletPages);
	m_meshletMap = {};
	m_meshletSource.reset();
	return true;
}


void Model::SetMeshlets(MeshletGeometry geometry)
{
	m_meshletBytes = std::move(geometry.bytes);
	m_meshletPages = std::move(geometry.pages);
	m_meshletRanges = std::move(geometry.primitives);
	m_meshletTables = geometry.map.tables;
	m_meshletMap = std::move(geometry.map);
	m_meshletSource = std::move(geometry.source);
	if (m_places.empty() || m_meshletBytes.empty())
		return;

	// A tree's part's places after the rest.
	GpuMeshletHeader header;
	std::memcpy(&header, m_meshletBytes.data(), sizeof header);
	const std::size_t offset = Math::AlignUp(m_meshletBytes.size(), kStreamTableAlignment);
	header.placeOffset = static_cast<std::uint32_t>(offset);
	m_meshletBytes.resize(offset + (m_places.size() * sizeof(GpuTreePlace)));
	std::memcpy(m_meshletBytes.data(), &header, sizeof header);
	std::memcpy(
	    m_meshletBytes.data() + offset, m_places.data(), m_places.size() * sizeof(GpuTreePlace));
}


void Model::TakeBuffers(
    Buffer &vertexBuffer, Buffer &indexBuffer, Buffer &streamBuffer, Buffer &meshletBuffer,
    std::uint64_t &meshletStream)
{
	meshletStream = std::exchange(m_meshletStream, 0);
	vertexBuffer = std::exchange(m_vertexBuffer, {});
	indexBuffer = std::exchange(m_indexBuffer, {});
	streamBuffer = std::exchange(m_streamBuffer, {});
	meshletBuffer = std::exchange(m_meshletBuffer, {});
	m_streamAddress = 0;
	m_vertexAddress = 0;
	m_morphAddress = 0;
	m_meshletAddress = 0;
}


void Model::MeasureLevels()
{
	m_levelBytes.clear();
	for (const LevelExtent &extent : m_levelExtents)
		m_levelBytes.push_back(
		    (std::uint64_t{sizeof(Vertex)} * extent.vertices) +
		    (std::uint64_t{sizeof(std::uint32_t)} * extent.indices) +
		    (m_morph.targets != 0 ? MorphOffset(m_texCoordSets, m_colorSets, extent.vertices)
		                          : StreamBytes(m_texCoordSets, m_colorSets, extent.vertices)) +
		    MorphBytes(m_morph, extent.vertices));
	m_targetCount = m_morph.targets;
	m_targetReach.assign(m_morph.targets, 0.0f);
	for (const MorphDelta &delta : m_morph.deltas)
		m_targetReach[delta.target] =
		    std::max(m_targetReach[delta.target], glm::length(delta.position));
}


void Model::SetMorphTargets(MorphTargets targets)
{
	const auto rising = [&](std::size_t vertex)
	{
		for (std::uint32_t at = targets.first[vertex]; at < targets.first[vertex + 1]; ++at)
			if (targets.deltas[at].target >= targets.targets ||
			    (at > targets.first[vertex] &&
			     targets.deltas[at].target <= targets.deltas[at - 1].target))
				return false;
		return true;
	};
	bool valid = targets.first.size() == std::size_t{m_vertexCount} + 1 && targets.first.front() == 0 &&
	             targets.first.back() == targets.deltas.size() && std::ranges::is_sorted(targets.first);
	for (std::size_t vertex = 0; valid && vertex < m_vertexCount; ++vertex)
		valid = rising(vertex);
	if (!valid)
		throw std::invalid_argument("A model's morph targets do not fit its vertices: " + m_name);
	m_morph = std::move(targets);
	MeasureLevels();
}


void Model::Finish()
{
	if (m_vertices.size() > std::numeric_limits<std::uint32_t>::max())
		throw std::runtime_error("A model has more vertices than a 32-bit index reaches: " + m_name);
	m_vertexCount = static_cast<std::uint32_t>(m_vertices.size());

	// The levels' indices coarsest first, and the vertices in the order they first name them, so the
	// coarsest n levels are the first of each; a vertex no level names, and a primitive in none, last.
	// A cooked file's levels share their vertices, which the coarser name fewer of.
	constexpr std::uint32_t kUnplaced = std::numeric_limits<std::uint32_t>::max();
	std::vector<std::uint32_t> placed(m_vertices.size(), kUnplaced);
	std::vector<std::uint32_t> order;
	order.reserve(m_vertices.size());
	std::vector<std::uint32_t> indices;
	indices.reserve(m_indices.size());
	std::vector<bool> moved(m_primitives.size());
	const auto move = [&](std::uint32_t primitive)
	{
		ModelPrimitive &moving = m_primitives.at(primitive);
		if (moved[primitive])
			return;
		moved[primitive] = true;
		const auto first = static_cast<std::uint32_t>(indices.size());
		for (std::uint32_t index = 0; index < moving.indexCount; ++index)
		{
			const std::uint32_t vertex = m_indices.at(std::size_t{moving.firstIndex} + index);
			if (placed.at(vertex) == kUnplaced)
			{
				placed[vertex] = static_cast<std::uint32_t>(order.size());
				order.push_back(vertex);
			}
			indices.push_back(placed[vertex]);
		}
		moving.firstIndex = first;
	};
	m_levelExtents.clear();
	for (const ModelLod &lod : std::views::reverse(m_lods))
	{
		for (std::uint32_t primitive = 0; primitive < lod.primitiveCount; ++primitive)
			move(lod.firstPrimitive + primitive);
		m_levelExtents.push_back(
		    {static_cast<std::uint32_t>(indices.size()), static_cast<std::uint32_t>(order.size())});
	}
	for (std::uint32_t primitive = 0; primitive < m_primitives.size(); ++primitive)
		move(primitive);
	for (std::uint32_t vertex = 0; vertex < m_vertices.size(); ++vertex)
		if (placed[vertex] == kUnplaced)
			order.push_back(vertex);
	if (m_levelExtents.empty())
		m_levelExtents.emplace_back();
	m_levelExtents.back() = {
	    static_cast<std::uint32_t>(indices.size()), static_cast<std::uint32_t>(order.size())};
	m_indices = std::move(indices);
	std::vector<Vertex> vertices;
	vertices.reserve(order.size());
	for (const std::uint32_t vertex : order)
		vertices.push_back(m_vertices[vertex]);
	m_vertices = std::move(vertices);
	for (auto *pSets : {&m_texCoordSets, &m_colorSets})
		for (VertexSetStream &set : *pSets)
			Reorder(set.values, set.components, order);
	if (m_morph.targets != 0)
	{
		MorphTargets reordered{m_morph.targets, {0}, {}};
		reordered.deltas.reserve(m_morph.deltas.size());
		for (const std::uint32_t vertex : order)
		{
			reordered.deltas.insert(
			    reordered.deltas.end(), m_morph.deltas.begin() + m_morph.first.at(vertex),
			    m_morph.deltas.begin() + m_morph.first.at(vertex + 1));
			reordered.first.push_back(static_cast<std::uint32_t>(reordered.deltas.size()));
		}
		m_morph = std::move(reordered);
	}
	MeasureLevels();
	for (ModelPrimitive &primitive : m_primitives)
	{
		const auto indices = std::span{m_indices}.subspan(primitive.firstIndex, primitive.indexCount);
		primitive.surface = Surface(m_vertices, indices);
		if (primitive.baseColorTexCoord < m_texCoordSets.size())
			primitive.texCoordDensity = MeanCoordinatesPerUnit(
			    m_vertices, indices, m_texCoordSets[primitive.baseColorTexCoord]);
	}
	m_texCoordDensity.clear();
	for (const VertexSetStream &set : m_texCoordSets)
		m_texCoordDensity.push_back(FewestCoordinatesPerUnit(m_vertices, m_indices, set));
	if (m_vertices.empty())
	{
		m_bounds = {};
		return;
	}
	glm::vec3 minimum = m_vertices.front().pos;
	glm::vec3 maximum = minimum;
	for (const Vertex &vertex : m_vertices)
	{
		minimum = glm::min(minimum, vertex.pos);
		maximum = glm::max(maximum, vertex.pos);
	}

	// Around the box's centre, out to the furthest vertex: tighter than the box's own corners.
	m_bounds.center = (minimum + maximum) * 0.5f;
	m_top = maximum.y;
	m_halfSize = (maximum - minimum) * 0.5f;
	float radiusSquared = 0.0f;
	for (const Vertex &vertex : m_vertices)
	{
		const glm::vec3 offset = vertex.pos - m_bounds.center;
		radiusSquared = std::max(radiusSquared, glm::dot(offset, offset));
	}
	m_bounds.radius = std::sqrt(radiusSquared);
}
} // namespace Jettison::Render
