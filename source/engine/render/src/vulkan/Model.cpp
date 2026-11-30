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
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include <jettison/core/Assert.h>
#include <jettison/core/Log.h>
#include <jettison/geometry/GltfFile.h>

#include "vulkan/MeshletStreamer.h"

namespace Jettison::Render
{
namespace
{
constexpr Core::Category kRender{"render"};

// A stream's values and the table's entries are read a 32-bit word at a time (mesh_vertex.glsl), so
// every offset and stride is whole words; a stream starts on kStreamTableAlignment, a vec4's.
constexpr std::size_t kStreamWord = 4;

constexpr float kUnorm16 = 65535.0f;


std::size_t AlignUp(std::size_t value, std::size_t alignment)
{
	return (value + alignment - 1) / alignment * alignment;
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
		const std::size_t stride =
		    AlignUp((unorm16 ? sizeof(std::uint16_t) : sizeof(float)) * set.components, kStreamWord);
		const std::size_t offset = AlignUp(bytes.size(), kStreamTableAlignment);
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
					const auto stored = static_cast<std::uint16_t>(
					    std::lround(std::clamp(value, 0.0f, 1.0f) * kUnorm16));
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
	    {1, 0, VK_FORMAT_R32G32B32_SFLOAT, offsetof(Vertex, normal)}};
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
	pModel->m_skinJoints = skinJoints;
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
		model.m_lods.push_back({static_cast<uint32_t>(model.m_primitives.size()), 1, level.error});
		model.m_primitives.push_back({firstIndex, static_cast<uint32_t>(level.indices.size()), {}});
	}
	model.Finish();
	return pModel;
}


void Model::Upload(DeviceContext &deviceContext, const std::string &name, MeshletStreamer *pStreamer)
{
	m_vertexBuffer = deviceContext.CreateDeviceBuffer(
	    m_vertices.data(), static_cast<VkDeviceSize>(sizeof(m_vertices[0])) * m_vertices.size(),
	    VK_BUFFER_USAGE_VERTEX_BUFFER_BIT | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT,
	    name + "-vertex");
	m_vertexAddress = deviceContext.GetBufferAddress(m_vertexBuffer);
	m_indexBuffer = deviceContext.CreateDeviceBuffer(
	    m_indices.data(), static_cast<VkDeviceSize>(sizeof(m_indices[0])) * m_indices.size(),
	    VK_BUFFER_USAGE_INDEX_BUFFER_BIT, name + "-index");
	const std::vector<std::byte> streams =
	    PackStreams(m_texCoordSets, m_colorSets, m_vertices.size(), name);
	m_streamBuffer = deviceContext.CreateDeviceBuffer(
	    streams.data(), streams.size(), VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT, name + "-streams",
	    kStreamTableAlignment);
	m_streamAddress = deviceContext.GetBufferAddress(m_streamBuffer);
	JETTISON_VERIFY(IsStreamTableAligned(m_streamAddress));
	if (!m_meshletBytes.empty())
	{
		// The meshlets are a second way to draw what the buffers above already draw: one that does
		// not fit on the device leaves the model drawing indexed.
		try
		{
			if (pStreamer == nullptr)
				throw std::runtime_error("no streamer to place its pages");
			const std::size_t pinned =
			    static_cast<std::size_t>(std::ranges::count(m_meshletMap.pinned, true));
			std::optional<MeshletStreamer::Added> added =
			    pStreamer->Add(*this, std::move(m_meshletMap), m_meshletPages, m_meshletSource);
			if (!added)
				throw std::runtime_error(
				    std::format(
				        "the page pool has {} of its {} slots free or evictable, not the {} its "
				        "pinned pages take",
				        pStreamer->SlotCount() - pStreamer->UsedSlots(), pStreamer->SlotCount(),
				        pinned));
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
			deviceContext.DestroyBuffer(m_meshletBuffer);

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
	}

	// The device has its copy; the primitives keep their index counts, and the bounds are made.
	std::vector<Vertex>{}.swap(m_vertices);
	std::vector<uint32_t>{}.swap(m_indices);
	std::vector<VertexSetStream>{}.swap(m_texCoordSets);
	std::vector<VertexSetStream>{}.swap(m_colorSets);
	std::vector<std::byte>{}.swap(m_meshletBytes);
	std::vector<std::vector<std::byte>>{}.swap(m_meshletPages);
	m_meshletMap = {};
	m_meshletSource.reset();
}


void Model::SetMeshlets(MeshletGeometry geometry)
{
	m_meshletBytes = std::move(geometry.bytes);
	m_meshletPages = std::move(geometry.pages);
	m_meshletRanges = std::move(geometry.primitives);
	m_meshletTables = geometry.map.tables;
	m_meshletMap = std::move(geometry.map);
	m_meshletSource = std::move(geometry.source);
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
	m_meshletAddress = 0;
}


void Model::Finish()
{
	if (m_vertices.size() > std::numeric_limits<std::uint32_t>::max())
		throw std::runtime_error("A model has more vertices than a 32-bit index reaches: " + m_name);
	m_vertexCount = static_cast<std::uint32_t>(m_vertices.size());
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
	float radiusSquared = 0.0f;
	for (const Vertex &vertex : m_vertices)
	{
		const glm::vec3 offset = vertex.pos - m_bounds.center;
		radiusSquared = std::max(radiusSquared, glm::dot(offset, offset));
	}
	m_bounds.radius = std::sqrt(radiusSquared);
}
} // namespace Jettison::Render
