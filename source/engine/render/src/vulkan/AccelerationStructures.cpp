#include "vulkan/AccelerationStructures.h"

#include <algorithm>
#include <format>
#include <set>
#include <stdexcept>
#include <string>
#include <utility>

#include <jettison/profile/FrameEvents.h>
#include <jettison/render/FrameData.h>
#include <jettison/render/Mesh.h>

#include "vulkan/Model.h"
#include "vulkan/ModelCache.h"
#include "vulkan/SceneDraws.h"

namespace Jettison::Render
{
namespace
{
// Built once for every frame that traces it; a deformed draw's, a frame at a time.
constexpr VkBuildAccelerationStructureFlagsKHR kSharedFlags =
    VK_BUILD_ACCELERATION_STRUCTURE_PREFER_FAST_TRACE_BIT_KHR |
    VK_BUILD_ACCELERATION_STRUCTURE_ALLOW_COMPACTION_BIT_KHR;
constexpr VkBuildAccelerationStructureFlagsKHR kDeformedFlags =
    VK_BUILD_ACCELERATION_STRUCTURE_PREFER_FAST_BUILD_BIT_KHR |
    VK_BUILD_ACCELERATION_STRUCTURE_ALLOW_UPDATE_BIT_KHR;
constexpr VkBuildAccelerationStructureFlagsKHR kTopFlags =
    VK_BUILD_ACCELERATION_STRUCTURE_PREFER_FAST_TRACE_BIT_KHR;

// What the specification has the array of instances aligned to.
constexpr VkDeviceSize kInstanceAlignment = 16;

// An instance's mask, and the lowest bits of its record's offset, by which a hit is known to be cut out
// or a pane's (rays.glsl): a ray that only what is whole stops cannot tell by its flags, since a
// micromap has the most of a cut-out opaque.
constexpr std::uint32_t kWholeInstance = 1;
constexpr std::uint32_t kCutOutInstance = 2;
constexpr std::uint32_t kPassedByInstance = 4;
constexpr std::uint32_t kPaneInstance = 8;
constexpr std::uint32_t kCutOutRecord = 1;
constexpr std::uint32_t kPaneRecord = 2;
constexpr std::uint32_t kRecordGeometryShift = 2;

constexpr std::size_t kTriangle = 3;


// Every write of the first scope made visible to the second.
void Wait(
    VkCommandBuffer commandBuffer, VkPipelineStageFlags2 fromStage, VkAccessFlags2 from,
    VkPipelineStageFlags2 toStage, VkAccessFlags2 to)
{
	VkMemoryBarrier2 memory{};
	memory.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER_2;
	memory.srcStageMask = fromStage;
	memory.srcAccessMask = from;
	memory.dstStageMask = toStage;
	memory.dstAccessMask = to;
	VkDependencyInfo dependency{};
	dependency.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO;
	dependency.memoryBarrierCount = 1;
	dependency.pMemoryBarriers = &memory;
	vkCmdPipelineBarrier2(commandBuffer, &dependency);
}


// The models' own buffers, copied in on the queue, made visible to a build.
void WaitForUploads(VkCommandBuffer commandBuffer)
{
	Wait(
	    commandBuffer, VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT,
	    VK_PIPELINE_STAGE_2_ACCELERATION_STRUCTURE_BUILD_BIT_KHR, VK_ACCESS_2_SHADER_READ_BIT);
}


// Structures built made visible to a build, a query or a copy that reads them, and their scratch free
// to use again.
void WaitForBuilds(VkCommandBuffer commandBuffer)
{
	Wait(
	    commandBuffer, VK_PIPELINE_STAGE_2_ACCELERATION_STRUCTURE_BUILD_BIT_KHR,
	    VK_ACCESS_2_ACCELERATION_STRUCTURE_WRITE_BIT_KHR,
	    VK_PIPELINE_STAGE_2_ACCELERATION_STRUCTURE_BUILD_BIT_KHR,
	    VK_ACCESS_2_ACCELERATION_STRUCTURE_READ_BIT_KHR |
	        VK_ACCESS_2_ACCELERATION_STRUCTURE_WRITE_BIT_KHR);
}


// Structures built or copied made visible to the frames' top-level builds, and to the rays that go
// through those into them.
void WaitForTracing(VkCommandBuffer commandBuffer)
{
	Wait(
	    commandBuffer, VK_PIPELINE_STAGE_2_ACCELERATION_STRUCTURE_BUILD_BIT_KHR,
	    VK_ACCESS_2_ACCELERATION_STRUCTURE_WRITE_BIT_KHR,
	    VK_PIPELINE_STAGE_2_ACCELERATION_STRUCTURE_BUILD_BIT_KHR |
	        VK_PIPELINE_STAGE_2_VERTEX_SHADER_BIT | VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT |
	        VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
	    VK_ACCESS_2_ACCELERATION_STRUCTURE_READ_BIT_KHR);
}


VkAccelerationStructureBuildGeometryInfoKHR BuildInfo(
    VkAccelerationStructureTypeKHR type, VkBuildAccelerationStructureFlagsKHR flags,
    std::span<const VkAccelerationStructureGeometryKHR> geometries)
{
	VkAccelerationStructureBuildGeometryInfoKHR info{};
	info.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_BUILD_GEOMETRY_INFO_KHR;
	info.type = type;
	info.flags = flags;
	info.mode = VK_BUILD_ACCELERATION_STRUCTURE_MODE_BUILD_KHR;
	info.geometryCount = static_cast<std::uint32_t>(geometries.size());
	info.pGeometries = geometries.data();
	return info;
}


VkAccelerationStructureGeometryKHR InstanceGeometry(VkDeviceAddress instances)
{
	VkAccelerationStructureGeometryKHR geometry{};
	geometry.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_KHR;
	geometry.geometryType = VK_GEOMETRY_TYPE_INSTANCES_KHR;
	geometry.flags = VK_GEOMETRY_OPAQUE_BIT_KHR;
	geometry.geometry.instances.sType =
	    VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_INSTANCES_DATA_KHR;
	geometry.geometry.instances.data.deviceAddress = instances;
	return geometry;
}


// A place's primitive in its model.
std::uint32_t PrimitiveOf(const StructureSource &source, std::size_t place)
{
	return source.model->m_lods.at(source.lod).firstPrimitive + source.places.at(place);
}

std::uint32_t MaskOf(const TracedInstance &instance)
{
	switch (instance.part)
	{
		case RayPart::CutOut: return kCutOutInstance;
		case RayPart::Pane: return kPaneInstance;
		case RayPart::Whole: break;
	}
	return instance.passedBy ? kPassedByInstance : kWholeInstance;
}


std::uint32_t RecordOf(RayPart part)
{
	switch (part)
	{
		case RayPart::CutOut: return kCutOutRecord;
		case RayPart::Pane: return kPaneRecord;
		case RayPart::Whole: break;
	}
	return 0;
}


// A pane is counted by how often it is met, so the device is to say so once.
VkGeometryFlagsKHR GeometryFlags(RayPart part)
{
	switch (part)
	{
		case RayPart::CutOut: return 0;
		case RayPart::Pane: return VK_GEOMETRY_NO_DUPLICATE_ANY_HIT_INVOCATION_BIT_KHR;
		case RayPart::Whole: break;
	}
	return VK_GEOMETRY_OPAQUE_BIT_KHR;
}
} // namespace


void WriteStructureInstances(
    std::span<const TracedInstance> instances, std::span<const VkDeviceAddress> structures,
    std::span<VkAccelerationStructureInstanceKHR> written)
{
	for (std::size_t index = 0; index < instances.size(); ++index)
	{
		const TracedInstance &instance = instances[index];
		VkAccelerationStructureInstanceKHR &traced = written[index];
		traced = {};

		// Vulkan's three rows of four, from GLM's columns.
		for (glm::length_t row = 0; row < 3; ++row)
			for (glm::length_t column = 0; column < 4; ++column)
				traced.transform.matrix[row][column] = instance.transform[column][row];
		traced.instanceCustomIndex = instance.draw & (kMaxTracedDraws - 1);
		traced.mask = MaskOf(instance);
		traced.instanceShaderBindingTableRecordOffset =
		    (instance.firstGeometry << kRecordGeometryShift) | RecordOf(instance.part);
		if (instance.bothFaces)
			traced.flags = VK_GEOMETRY_INSTANCE_TRIANGLE_FACING_CULL_DISABLE_BIT_KHR;
		traced.accelerationStructureReference = structures[instance.source];
	}
}


AccelerationStructures::AccelerationStructures(
    std::shared_ptr<DeviceContext> pDeviceContext, std::uint32_t framesInFlight)
    : m_pDeviceContext{std::move(pDeviceContext)}, m_framesInFlight{framesInFlight},
      m_instances(framesInFlight)
{
}


void AccelerationStructures::BeginFrame(std::uint64_t frameNumber)
{
	m_frame = frameNumber;
	std::erase_if(
	    m_retired,
	    [&](const Retired &retired) { return retired.frame + m_framesInFlight <= frameNumber; });
}


AccelerationStructures::SourceKey AccelerationStructures::KeyOf(const StructureSource &source)
{
	return {source.model->m_serial, source.lod, source.places, source.part, source.micromaps};
}


AccelerationStructures::Geometries AccelerationStructures::Describe(
    const StructureSource &source, const Micromaps &micromaps, VkDeviceAddress vertices,
    VkDeviceSize stride, std::uint32_t vertexCount) const
{
	const Model &model = *source.model;
	const VkDeviceAddress indices = m_pDeviceContext->GetBufferAddress(model.m_indexBuffer);
	Geometries described;
	for (std::size_t index = 0; index < source.places.size(); ++index)
	{
		const ModelPrimitive &primitive = model.m_primitives.at(PrimitiveOf(source, index));
		VkAccelerationStructureGeometryKHR geometry{};
		geometry.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_KHR;
		geometry.geometryType = VK_GEOMETRY_TYPE_TRIANGLES_KHR;
		geometry.flags = GeometryFlags(source.part);
		VkAccelerationStructureGeometryTrianglesDataKHR &triangles = geometry.geometry.triangles;
		triangles.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_TRIANGLES_DATA_KHR;

		if (index < micromaps.size() && micromaps[index])
			triangles.pNext = &micromaps[index]->attached;

		// Both kinds of vertex have their position first.
		static_assert(offsetof(Vertex, pos) == 0 && offsetof(GpuDeformedVertex, position) == 0);
		triangles.vertexFormat = VK_FORMAT_R32G32B32_SFLOAT;
		triangles.vertexData.deviceAddress = vertices;
		triangles.vertexStride = stride;
		triangles.maxVertex = std::max(vertexCount, 1u) - 1;
		triangles.indexType = VK_INDEX_TYPE_UINT32;
		triangles.indexData.deviceAddress = indices;
		described.geometries.push_back(geometry);
		VkAccelerationStructureBuildRangeInfoKHR range{};
		range.primitiveCount = static_cast<std::uint32_t>(primitive.indexCount / kTriangle);
		range.primitiveOffset =
		    static_cast<std::uint32_t>(primitive.firstIndex * sizeof(std::uint32_t));
		described.ranges.push_back(range);
		described.counts.push_back(range.primitiveCount);
	}
	return described;
}


VkAccelerationStructureBuildSizesInfoKHR AccelerationStructures::Sizes(
    const VkAccelerationStructureBuildGeometryInfoKHR &info,
    std::span<const std::uint32_t> counts) const
{
	VkAccelerationStructureBuildSizesInfoKHR sizes{};
	sizes.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_BUILD_SIZES_INFO_KHR;
	m_pDeviceContext->Structures().buildSizes(
	    m_pDeviceContext->GetLogicalDevice(), VK_ACCELERATION_STRUCTURE_BUILD_TYPE_DEVICE_KHR, &info,
	    counts.data(), &sizes);
	return sizes;
}


StructureBytes AccelerationStructures::Measure(const StructureSource &source, bool deformed) const
{
	Micromaps micromaps(source.micromaps.size());
	std::uint64_t micromapBytes = 0;
	for (std::size_t place = 0; place < source.micromaps.size(); ++place)
		if (source.micromaps[place])
		{
			const Geometry::OpacityPart &part = source.model->m_opacity.at(PrimitiveOf(source, place));
			micromaps[place] = DescribeMicromap(part);
			micromapBytes += MicromapBytes(*m_pDeviceContext, part);
		}
	const Geometries described = Describe(
	    source, micromaps, 0, deformed ? sizeof(GpuDeformedVertex) : sizeof(Vertex),
	    source.model->DrawnVertices(source.lod));
	const VkAccelerationStructureBuildSizesInfoKHR sizes = Sizes(
	    BuildInfo(
	        VK_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL_KHR, deformed ? kDeformedFlags : kSharedFlags,
	        described.geometries),
	    described.counts);
	return {sizes.accelerationStructureSize, AlignScratch(sizes.buildScratchSize), micromapBytes};
}


std::uint64_t AccelerationStructures::MeasureTop(std::uint32_t instances) const
{
	const VkAccelerationStructureGeometryKHR geometry = InstanceGeometry(0);
	const VkAccelerationStructureBuildSizesInfoKHR sizes = Sizes(
	    BuildInfo(VK_ACCELERATION_STRUCTURE_TYPE_TOP_LEVEL_KHR, kTopFlags, {&geometry, 1}),
	    {&instances, 1});
	return sizes.accelerationStructureSize + AlignScratch(sizes.buildScratchSize) +
	       (std::uint64_t{m_framesInFlight} * instances * sizeof(VkAccelerationStructureInstanceKHR));
}


VkDeviceSize AccelerationStructures::AlignScratch(VkDeviceSize bytes) const
{
	// A power of two, as the specification has it.
	const VkDeviceSize alignment =
	    std::max<VkDeviceSize>(m_pDeviceContext->Capabilities().minScratchAlignment, 1);
	return (bytes + alignment - 1) & ~(alignment - 1);
}


AccelerationStructures::Structure AccelerationStructures::Create(
    VkDeviceSize bytes, VkAccelerationStructureTypeKHR type, const std::string &name)
{
	const StructureCommands &commands = m_pDeviceContext->Structures();
	const VkDevice device = m_pDeviceContext->GetLogicalDevice();
	Structure made;
	made.buffer = m_pDeviceContext->CreateBuffer(
	    std::max<VkDeviceSize>(bytes, 1),
	    VK_BUFFER_USAGE_ACCELERATION_STRUCTURE_STORAGE_BIT_KHR |
	        VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT,
	    MemoryUse::Device, name);
	VkAccelerationStructureCreateInfoKHR info{};
	info.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_CREATE_INFO_KHR;
	info.buffer = made.buffer.handle;
	info.size = bytes;
	info.type = type;
	VkAccelerationStructureKHR handle = VK_NULL_HANDLE;
	if (commands.create(device, &info, nullptr, &handle) != VK_SUCCESS)
		throw std::runtime_error("failed to create acceleration structure '" + name + "'");
	made.handle = {{device, commands.destroy}, handle};
	m_pDeviceContext->SetDebugName(made.handle, name);
	VkAccelerationStructureDeviceAddressInfoKHR addressInfo{};
	addressInfo.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_DEVICE_ADDRESS_INFO_KHR;
	addressInfo.accelerationStructure = made.handle;
	made.address = commands.address(device, &addressInfo);
	return made;
}


std::vector<AccelerationStructures::Micromaps> AccelerationStructures::FindMicromaps(
    std::span<const StructureSource> sources)
{
	std::vector<Micromaps> found(sources.size());
	std::erase_if(m_micromaps, [](const auto &entry) { return entry.second.expired(); });
	std::vector<NamedOpacity> parts;
	std::map<std::pair<std::uint64_t, std::uint32_t>, std::size_t> queued;
	std::vector<std::shared_ptr<const Micromap>> built;
	const auto each = [&](const auto &body)
	{
		for (std::size_t index = 0; index < sources.size(); ++index)
			for (std::size_t place = 0; place < sources[index].micromaps.size(); ++place)
				if (sources[index].micromaps[place])
					body(index, place, PrimitiveOf(sources[index], place));
	};
	each(
	    [&](std::size_t index, std::size_t place, std::uint32_t primitive)
	    {
		    const Model &model = *sources[index].model;
		    const std::pair key{model.m_serial, primitive};
		    found[index].resize(sources[index].places.size());
		    if (const auto held = m_micromaps.find(key); held != m_micromaps.end())
			    found[index][place] = held->second.lock();
		    else if (queued.try_emplace(key, parts.size()).second)
			    parts.push_back({&model.m_opacity.at(primitive), model.Name()});
	    });
	if (parts.empty())
		return found;
	built = BuildMicromaps(*m_pDeviceContext, parts);
	for (const auto &[key, at] : queued)
		m_micromaps[key] = built[at];
	each(
	    [&](std::size_t index, std::size_t place, std::uint32_t primitive)
	    {
		    if (!found[index][place])
			    found[index][place] = built[queued.at({sources[index].model->m_serial, primitive})];
	    });
	return found;
}


void AccelerationStructures::BuildShared(std::span<const Unbuilt> sources)
{
	if (sources.empty())
		return;
	std::string name = sources.front().source->model->Name();
	if (sources.size() > 1)
		name += std::format(" and {} more", sources.size() - 1);
	const Profile::ScopedEvent event{"ray structures", name};
	const StructureCommands &commands = m_pDeviceContext->Structures();
	const VkDevice device = m_pDeviceContext->GetLogicalDevice();
	const auto count = static_cast<std::uint32_t>(sources.size());

	// Built whole, each beside the others in one scratch buffer.
	std::vector<Geometries> described;
	std::vector<Structure> whole;
	std::vector<std::string> names;
	std::vector<VkDeviceSize> scratchAt;
	VkDeviceSize scratchBytes = 0;
	for (const auto &[pSource, pMicromaps] : sources)
	{
		described.push_back(Describe(
		    *pSource, *pMicromaps, pSource->model->m_vertexAddress, sizeof(Vertex),
		    pSource->model->DrawnVertices(pSource->lod)));
		const VkAccelerationStructureBuildSizesInfoKHR sizes = Sizes(
		    BuildInfo(
		        VK_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL_KHR, kSharedFlags,
		        described.back().geometries),
		    described.back().counts);
		whole.push_back(Create(
		    sizes.accelerationStructureSize, VK_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL_KHR,
		    names.emplace_back(std::format("structure-{}-{}", pSource->model->Name(), pSource->lod))));
		scratchAt.push_back(scratchBytes);
		scratchBytes += AlignScratch(sizes.buildScratchSize);
	}
	Buffer scratch = m_pDeviceContext->CreateBuffer(
	    std::max<VkDeviceSize>(scratchBytes, 1),
	    VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT,
	    MemoryUse::Device, "structure-build-scratch",
	    m_pDeviceContext->Capabilities().minScratchAlignment);
	std::vector<VkAccelerationStructureBuildGeometryInfoKHR> infos;
	std::vector<const VkAccelerationStructureBuildRangeInfoKHR *> ranges;
	std::vector<VkAccelerationStructureKHR> handles;
	for (std::size_t index = 0; index < sources.size(); ++index)
	{
		VkAccelerationStructureBuildGeometryInfoKHR &info = infos.emplace_back(BuildInfo(
		    VK_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL_KHR, kSharedFlags,
		    described[index].geometries));
		info.dstAccelerationStructure = whole[index].handle;
		info.scratchData.deviceAddress = m_pDeviceContext->GetBufferAddress(scratch) + scratchAt[index];
		ranges.push_back(described[index].ranges.data());
		handles.push_back(whole[index].handle);
	}

	VkQueryPoolCreateInfo queryInfo{};
	queryInfo.sType = VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO;
	queryInfo.queryType = VK_QUERY_TYPE_ACCELERATION_STRUCTURE_COMPACTED_SIZE_KHR;
	queryInfo.queryCount = count;
	VkQueryPool madePool = VK_NULL_HANDLE;
	RequireSuccess(
	    vkCreateQueryPool(device, &queryInfo, nullptr, &madePool),
	    "making the compacted structures' query pool");
	Owned<VkQueryPool> pool{device, madePool};
	const VkCommandBuffer build = m_pDeviceContext->Ahead(std::move(scratch));
	vkCmdResetQueryPool(build, pool, 0, count);
	WaitForUploads(build);
	commands.build(build, count, infos.data(), ranges.data());
	WaitForBuilds(build);
	commands.writeProperties(
	    build, count, handles.data(), VK_QUERY_TYPE_ACCELERATION_STRUCTURE_COMPACTED_SIZE_KHR, pool, 0);
	WaitForTracing(build);

	Compacting &waiting = m_compacting.emplace_back();
	waiting.frame = m_frame;
	waiting.sizes = std::move(pool);
	for (std::size_t index = 0; index < sources.size(); ++index)
	{
		waiting.built.push_back(
		    {KeyOf(*sources[index].source), whole[index].address, std::move(names[index])});
		whole[index].micromaps = *sources[index].micromaps;
		m_shared[waiting.built.back().key].structure = std::move(whole[index]);
	}
}


void AccelerationStructures::Compact()
{
	const StructureCommands &commands = m_pDeviceContext->Structures();
	while (!m_compacting.empty() && m_compacting.front().frame + m_framesInFlight <= m_frame)
	{
		const Compacting built = std::move(m_compacting.front());
		m_compacting.pop_front();
		const auto count = static_cast<std::uint32_t>(built.built.size());
		std::vector<VkDeviceSize> sizes(count);
		RequireSuccess(
		    vkGetQueryPoolResults(
		        m_pDeviceContext->GetLogicalDevice(), built.sizes, 0, count,
		        sizes.size() * sizeof(VkDeviceSize), sizes.data(), sizeof(VkDeviceSize),
		        VK_QUERY_RESULT_64_BIT | VK_QUERY_RESULT_WAIT_BIT),
		    "reading the compacted structures' sizes");
		const VkCommandBuffer compact = m_pDeviceContext->Ahead();
		for (std::uint32_t index = 0; index < count; ++index)
		{
			// Let go since, or built again.
			const auto &[key, address, name] = built.built[index];
			const auto found = m_shared.find(key);
			if (found == m_shared.end() || found->second.structure.address != address)
				continue;
			Structure &whole = found->second.structure;
			Structure made =
			    Create(sizes[index], VK_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL_KHR, name);
			made.micromaps = whole.micromaps;
			VkCopyAccelerationStructureInfoKHR copy{};
			copy.sType = VK_STRUCTURE_TYPE_COPY_ACCELERATION_STRUCTURE_INFO_KHR;
			copy.src = whole.handle;
			copy.dst = made.handle;
			copy.mode = VK_COPY_ACCELERATION_STRUCTURE_MODE_COMPACT_KHR;
			commands.copy(compact, &copy);
			Retire(std::exchange(whole, std::move(made)));
		}
		WaitForTracing(compact);
	}
}


VkDeviceAddress AccelerationStructures::PlanDeformed(
    const TracedInstance &instance, const StructureSource &source, const Micromaps &micromaps,
    VkDeviceSize &scratch)
{
	Deformed &deformed = m_deformed[{instance.key, source.part}];
	SourceKey key = KeyOf(source);
	PlannedBuild &planned = m_builds.emplace_back();
	planned.refit = deformed.structure.address != 0 && deformed.source == key &&
	                deformed.vertexCount == instance.vertexCount;
	planned.geometries =
	    Describe(source, micromaps, instance.vertices, sizeof(GpuDeformedVertex), instance.vertexCount);
	const VkAccelerationStructureBuildSizesInfoKHR sizes = Sizes(
	    BuildInfo(
	        VK_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL_KHR, kDeformedFlags,
	        planned.geometries.geometries),
	    planned.geometries.counts);
	if (!planned.refit)
	{
		Retire(std::exchange(deformed.structure, {}));
		deformed.structure = Create(
		    sizes.accelerationStructureSize, VK_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL_KHR,
		    "structure-deformed-" + source.model->Name() + "-" + std::to_string(source.lod));
		deformed.structure.micromaps = micromaps;
		deformed.source = std::move(key);
		deformed.vertexCount = instance.vertexCount;
	}
	planned.structure = deformed.structure.handle;
	planned.scratch = scratch;
	scratch += AlignScratch(planned.refit ? sizes.updateScratchSize : sizes.buildScratchSize);
	deformed.lastFrame = m_frame;
	++(planned.refit ? m_stats.refits : m_stats.builds);
	return deformed.structure.address;
}


void AccelerationStructures::PlanTop(std::uint32_t count, std::uint64_t room, VkDeviceSize &scratch)
{
	const VkAccelerationStructureGeometryKHR geometry = InstanceGeometry(0);
	const auto sizesOf = [&](std::uint32_t capacity)
	{
		return Sizes(
		    BuildInfo(VK_ACCELERATION_STRUCTURE_TYPE_TOP_LEVEL_KHR, kTopFlags, {&geometry, 1}),
		    {&capacity, 1});
	};
	// Made with room to grow, or for its instances alone where one made for more passes the room.
	const bool tight = m_top.buffer.size > room;
	if (m_top.address == 0 || count > m_topCapacity || (tight && count < m_topCapacity))
	{
		Retire(std::exchange(m_top, {}));
		m_topCapacity = tight ? count : static_cast<std::uint32_t>(GrownCapacity(m_topCapacity, count));
		m_top = Create(
		    sizesOf(m_topCapacity).accelerationStructureSize,
		    VK_ACCELERATION_STRUCTURE_TYPE_TOP_LEVEL_KHR, "structure-top");
	}

	// It is built once the deformed draws' are, so it takes their scratch.
	scratch = std::max(scratch, AlignScratch(sizesOf(count).buildScratchSize));
}


void AccelerationStructures::Plan(
    std::uint32_t slot, std::span<const StructureSource> sources,
    std::span<const TracedInstance> instances, std::uint64_t room, Jobs::WorkerPool &workers,
    std::span<PlacedInstances> placed)
{
	m_stats = {};
	m_builds.clear();

	// The structures shared, those not built yet built together.
	std::vector<bool> needed(sources.size());
	std::vector<std::size_t> deforming;
	for (std::size_t index = 0; index < instances.size(); ++index)
		if (instances[index].vertices == 0)
			needed.at(instances[index].source) = true;
		else
			deforming.push_back(index);
	std::size_t count = instances.size();
	for (const PlacedInstances &like : placed)
		if (like.count != 0)
		{
			needed.at(like.like.source) = true;
			count += like.count;
		}
	Compact();
	const std::vector<Micromaps> micromaps = FindMicromaps(sources);
	std::vector<Unbuilt> unbuilt;
	std::set<SourceKey> queued;
	for (std::size_t index = 0; index < sources.size(); ++index)
		if (SourceKey key = KeyOf(sources[index]);
		    needed[index] && !m_shared.contains(key) && queued.insert(std::move(key)).second)
			unbuilt.push_back({&sources[index], &micromaps[index]});
	BuildShared(unbuilt);
	std::vector<VkDeviceAddress> shared(sources.size());
	for (std::size_t index = 0; index < sources.size(); ++index)
		if (needed[index])
		{
			Shared &found = m_shared.at(KeyOf(sources[index]));
			found.lastFrame = m_frame;
			shared[index] = found.structure.address;
		}

	Buffer &upload = m_instances.at(slot);
	Ensure(
	    upload, std::max<std::size_t>(count, 1) * sizeof(VkAccelerationStructureInstanceKHR),
	    m_pDeviceContext->StructureInputUsage(), MemoryUse::Upload, "structure-instances",
	    kInstanceAlignment);
	m_instanceAddress = m_pDeviceContext->GetBufferAddress(upload);
	VkDeviceAddress next =
	    m_instanceAddress + (instances.size() * sizeof(VkAccelerationStructureInstanceKHR));
	for (PlacedInstances &like : placed)
	{
		if (like.count == 0)
			continue;
		WriteStructureInstances({&like.like, 1}, shared, {&like.written, 1});
		like.first = next;
		next += like.count * sizeof(VkAccelerationStructureInstanceKHR);
	}
	m_instanceScratch.resize(instances.size());
	const auto write = [&](std::size_t begin, std::size_t count)
	{
		m_pDeviceContext->WriteBuffer(
		    upload, &m_instanceScratch[begin], count * sizeof(VkAccelerationStructureInstanceKHR),
		    begin * sizeof(VkAccelerationStructureInstanceKHR));
	};
	workers.ParallelFor(
	    instances.size(), kDrawsAChunk,
	    [&](std::size_t begin, std::size_t end)
	    {
		    const std::size_t count = end - begin;
		    WriteStructureInstances(
		        instances.subspan(begin, count), shared,
		        std::span{m_instanceScratch}.subspan(begin, count));
		    write(begin, count);
	    });
	VkDeviceSize scratch = 0;
	for (const std::size_t index : deforming)
	{
		const std::uint32_t source = instances[index].source;
		m_instanceScratch[index].accelerationStructureReference =
		    PlanDeformed(instances[index], sources[source], micromaps[source], scratch);
		write(index, 1);
	}
	m_stats.instances = static_cast<std::uint32_t>(count);
	PlanTop(m_stats.instances, room, scratch);

	// A deformed draw no longer traced so has no use for its own again.
	std::erase_if(
	    m_deformed,
	    [&](auto &entry)
	    {
		    if (entry.second.lastFrame == m_frame)
			    return false;
		    Retire(std::move(entry.second.structure));
		    return true;
	    });
	for (const auto &[key, deformed] : m_deformed)
		m_stats.deformedBytes += deformed.structure.buffer.size;
	m_stats.topBytes = m_top.buffer.size;
	for (const Buffer &buffer : m_instances)
		m_stats.topBytes += buffer.size;
	for (const auto &[key, held] : m_micromaps)
		if (const std::shared_ptr<const Micromap> micromap = held.lock())
			m_stats.modelBytes += micromap->buffer.size + micromap->indices.size;
	std::uint64_t unused = 0;
	for (const auto &[key, held] : m_shared)
	{
		m_stats.modelBytes += held.structure.buffer.size;
		unused += held.lastFrame == m_frame ? 0 : held.structure.buffer.size;
	}

	// The scratch takes what the frame's builds need, and more, to grow into or left of a frame that
	// built more, only where the room has it.
	const std::uint64_t others = m_stats.Bytes() - unused;
	const std::uint64_t most = std::max(scratch, room > others ? room - others : 0);
	if (m_scratch.size < scratch || m_scratch.size > most)
	{
		const VkDeviceSize size =
		    m_scratch.size > most ? scratch : std::min(GrownCapacity(m_scratch.size, scratch), most);
		m_retired.push_back({m_frame, {}, std::exchange(m_scratch, {})});
		m_scratch = m_pDeviceContext->CreateBuffer(
		    size, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT,
		    MemoryUse::Device, "structure-scratch",
		    m_pDeviceContext->Capabilities().minScratchAlignment);
	}
	m_stats.topBytes += m_scratch.size;

	// A shared one nothing names stays for as long as its model would, room allowing, but not where its
	// model is traced at another level now.
	std::set<std::uint64_t> traced;
	for (const auto &[key, held] : m_shared)
		if (held.lastFrame == m_frame)
			traced.insert(key.serial);
	std::erase_if(
	    m_shared,
	    [&](auto &entry)
	    {
		    Shared &held = entry.second;
		    if (held.lastFrame == m_frame ||
		        (held.lastFrame + ModelCache::kModelIdleFrames > m_frame && m_stats.Bytes() <= room &&
		         !traced.contains(entry.first.serial)))
			    return false;
		    m_stats.modelBytes -= held.structure.buffer.size;
		    Retire(std::move(held.structure));
		    return true;
	    });
}


void AccelerationStructures::Record(VkCommandBuffer commandBuffer) const
{
	const StructureCommands &commands = m_pDeviceContext->Structures();
	const VkDeviceAddress scratch = m_pDeviceContext->GetBufferAddress(m_scratch);
	if (!m_builds.empty())
	{
		std::vector<VkAccelerationStructureBuildGeometryInfoKHR> infos;
		std::vector<const VkAccelerationStructureBuildRangeInfoKHR *> ranges;
		for (const PlannedBuild &planned : m_builds)
		{
			VkAccelerationStructureBuildGeometryInfoKHR &info = infos.emplace_back(BuildInfo(
			    VK_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL_KHR, kDeformedFlags,
			    planned.geometries.geometries));
			info.dstAccelerationStructure = planned.structure;
			info.scratchData.deviceAddress = scratch + planned.scratch;
			if (planned.refit)
			{
				info.mode = VK_BUILD_ACCELERATION_STRUCTURE_MODE_UPDATE_KHR;
				info.srcAccelerationStructure = planned.structure;
			}
			ranges.push_back(planned.geometries.ranges.data());
		}
		WaitForUploads(commandBuffer);
		commands.build(
		    commandBuffer, static_cast<std::uint32_t>(infos.size()), infos.data(), ranges.data());
		WaitForBuilds(commandBuffer);
	}

	const VkAccelerationStructureGeometryKHR geometry = InstanceGeometry(m_instanceAddress);
	VkAccelerationStructureBuildGeometryInfoKHR info =
	    BuildInfo(VK_ACCELERATION_STRUCTURE_TYPE_TOP_LEVEL_KHR, kTopFlags, {&geometry, 1});
	info.dstAccelerationStructure = m_top.handle;
	info.scratchData.deviceAddress = scratch;
	VkAccelerationStructureBuildRangeInfoKHR range{};
	range.primitiveCount = m_stats.instances;
	const VkAccelerationStructureBuildRangeInfoKHR *pRange = &range;
	commands.build(commandBuffer, 1, &info, &pRange);
}


std::uint64_t AccelerationStructures::BytesOf(const Model &model) const
{
	std::uint64_t bytes = 0;
	for (const auto &[key, shared] : m_shared)
		if (key.serial == model.m_serial)
			bytes += shared.structure.buffer.size;
	for (const auto &[key, deformed] : m_deformed)
		if (deformed.source.serial == model.m_serial)
			bytes += deformed.structure.buffer.size;
	return bytes;
}


void AccelerationStructures::Release()
{
	for (auto &[key, held] : m_shared)
		Retire(std::move(held.structure));
	m_shared.clear();
	for (auto &[key, deformed] : m_deformed)
		Retire(std::move(deformed.structure));
	m_deformed.clear();
	Retire(std::exchange(m_top, {}));
	m_topCapacity = 0;
	m_retired.push_back({m_frame, {}, std::exchange(m_scratch, {})});
	for (Buffer &buffer : m_instances)
		m_retired.push_back({m_frame, {}, std::exchange(buffer, {})});
	m_builds.clear();
	m_stats = {};
}


void AccelerationStructures::Retire(Structure structure)
{
	if (structure.address != 0)
		m_retired.push_back({m_frame, std::move(structure), {}});
}


void AccelerationStructures::Ensure(
    Buffer &buffer, VkDeviceSize bytes, VkBufferUsageFlags usage, MemoryUse use, const char *name,
    VkDeviceSize alignment)
{
	if (bytes <= buffer.size)
		return;
	const VkDeviceSize size = GrownCapacity(buffer.size, bytes);
	m_retired.push_back({m_frame, {}, std::exchange(buffer, {})});
	buffer = m_pDeviceContext->CreateBuffer(size, usage, use, name, alignment);
}
} // namespace Jettison::Render
