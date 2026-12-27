#include "vulkan/Micromap.h"

#include <algorithm>
#include <array>
#include <utility>

#include <jettison/core/Log.h>
#include <jettison/geometry/Opacity.h>
#include <jettison/profile/FrameEvents.h>

#include "RenderLog.h"

namespace Jettison::Render
{
namespace
{
// What the specification has a build's inputs aligned to.
constexpr VkDeviceSize kInputAlignment = 256;


VkMicromapBuildInfoEXT BuildInfo(const Micromap &micromap)
{
	VkMicromapBuildInfoEXT info{};
	info.sType = VK_STRUCTURE_TYPE_MICROMAP_BUILD_INFO_EXT;
	info.type = VK_MICROMAP_TYPE_OPACITY_MICROMAP_EXT;
	info.flags = VK_BUILD_MICROMAP_PREFER_FAST_TRACE_BIT_EXT;
	info.mode = VK_BUILD_MICROMAP_MODE_BUILD_EXT;
	info.usageCountsCount = static_cast<std::uint32_t>(micromap.usages.size());
	info.pUsageCounts = micromap.usages.data();
	info.triangleArrayStride = sizeof(VkMicromapTriangleEXT);
	return info;
}


VkMicromapBuildSizesInfoEXT Sizes(const DeviceContext &context, const VkMicromapBuildInfoEXT &info)
{
	VkMicromapBuildSizesInfoEXT sizes{};
	sizes.sType = VK_STRUCTURE_TYPE_MICROMAP_BUILD_SIZES_INFO_EXT;
	context.Micromaps().buildSizes(
	    context.GetLogicalDevice(), VK_ACCELERATION_STRUCTURE_BUILD_TYPE_DEVICE_KHR, &info, &sizes);
	return sizes;
}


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
} // namespace


std::unique_ptr<Micromap> DescribeMicromap(const Geometry::OpacityPart &part)
{
	std::array<std::uint32_t, Geometry::kMostOpacitySubdivision + 1> counts{};
	for (const std::uint8_t subdivision : part.subdivisions)
		++counts.at(subdivision);
	auto described = std::make_unique<Micromap>();
	for (std::uint32_t subdivision = 0; subdivision < counts.size(); ++subdivision)
		if (counts[subdivision] != 0)
			described->usages.push_back(
			    {counts[subdivision], subdivision, VK_OPACITY_MICROMAP_FORMAT_4_STATE_EXT});
	VkAccelerationStructureTrianglesOpacityMicromapEXT &attached = described->attached;
	attached.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_TRIANGLES_OPACITY_MICROMAP_EXT;
	attached.indexType = VK_INDEX_TYPE_UINT32;
	attached.indexStride = sizeof(std::uint32_t);
	attached.usageCountsCount = static_cast<std::uint32_t>(described->usages.size());
	attached.pUsageCounts = described->usages.data();
	return described;
}


std::uint64_t MicromapBytes(const DeviceContext &context, const Geometry::OpacityPart &part)
{
	const std::unique_ptr<Micromap> described = DescribeMicromap(part);
	return Sizes(context, BuildInfo(*described)).micromapSize +
	       (part.indices.size() * sizeof(std::int32_t));
}


std::vector<std::shared_ptr<const Micromap>> BuildMicromaps(
    DeviceContext &context, std::span<const NamedOpacity> parts)
{
	std::vector<std::shared_ptr<const Micromap>> built;
	if (parts.empty())
		return built;
	const Profile::ScopedEvent event{"ray structures", "opacity micromaps"};
	const MicromapCommands &commands = context.Micromaps();
	const VkDevice device = context.GetLogicalDevice();
	constexpr VkBufferUsageFlags kInput = VK_BUFFER_USAGE_MICROMAP_BUILD_INPUT_READ_ONLY_BIT_EXT |
	                                      VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT;
	std::vector<Buffer> inputs;
	std::vector<VkMicromapBuildInfoEXT> infos;
	for (const auto &[pPart, model] : parts)
	{
		std::unique_ptr<Micromap> made = DescribeMicromap(*pPart);
		std::vector<VkMicromapTriangleEXT> triangles;
		std::uint32_t offset = 0;
		for (const std::uint8_t subdivision : pPart->subdivisions)
		{
			triangles.push_back({offset, subdivision, VK_OPACITY_MICROMAP_FORMAT_4_STATE_EXT});
			offset += static_cast<std::uint32_t>(Geometry::OpacityBytes(subdivision));
		}
		const std::array<DeviceContext::DeviceBufferData, 3> data{{
		    {pPart->states.data(), pPart->states.size(), kInput, "micromap-states", kInputAlignment},
		    {triangles.data(), triangles.size() * sizeof(VkMicromapTriangleEXT), kInput,
		     "micromap-triangles", kInputAlignment},
		    {pPart->indices.data(), pPart->indices.size() * sizeof(std::int32_t),
		     context.StructureInputUsage(), "micromap-indices-" + model},
		}};
		std::vector<Buffer> buffers = context.CreateDeviceBuffers(data);
		made->indices = std::move(buffers[2]);
		VkMicromapBuildInfoEXT &info = infos.emplace_back(BuildInfo(*made));
		const VkMicromapBuildSizesInfoEXT sizes = Sizes(context, info);
		made->buffer = context.CreateBuffer(
		    sizes.micromapSize,
		    VK_BUFFER_USAGE_MICROMAP_STORAGE_BIT_EXT | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT,
		    MemoryUse::Device, "micromap-" + model);
		Buffer scratch = context.CreateBuffer(
		    std::max<VkDeviceSize>(sizes.buildScratchSize, 1),
		    VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT,
		    MemoryUse::Device, "micromap-scratch", context.Capabilities().minScratchAlignment);
		VkMicromapCreateInfoEXT create{};
		create.sType = VK_STRUCTURE_TYPE_MICROMAP_CREATE_INFO_EXT;
		create.buffer = made->buffer.handle;
		create.size = sizes.micromapSize;
		create.type = VK_MICROMAP_TYPE_OPACITY_MICROMAP_EXT;
		VkMicromapEXT handle = VK_NULL_HANDLE;
		RequireSuccess(commands.create(device, &create, nullptr, &handle), "making a micromap");
		made->handle = {{device, commands.destroy}, handle};
		context.SetDebugName(made->handle, "micromap-" + model);
		made->attached.micromap = handle;
		made->attached.indexBuffer.deviceAddress = context.GetBufferAddress(made->indices);
		info.data.deviceAddress = context.GetBufferAddress(buffers[0]);
		info.triangleArray.deviceAddress = context.GetBufferAddress(buffers[1]);
		info.dstMicromap = handle;
		info.scratchData.deviceAddress = context.GetBufferAddress(scratch);
		Core::Log(
		    Core::Severity::Info, kRender,
		    "model {}: an opacity micromap of {} of its {} triangles, {} bytes on the device", model,
		    pPart->subdivisions.size(), pPart->indices.size(), made->buffer.size + made->indices.size);
		inputs.push_back(std::move(buffers[0]));
		inputs.push_back(std::move(buffers[1]));
		inputs.push_back(std::move(scratch));
		built.push_back(std::move(made));
	}

	Owned<VkCommandBuffer> build = context.BeginSingleTimeCommands();
	Wait(
	    build, VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT,
	    VK_PIPELINE_STAGE_2_MICROMAP_BUILD_BIT_EXT, VK_ACCESS_2_SHADER_READ_BIT);
	commands.build(build, static_cast<std::uint32_t>(infos.size()), infos.data());
	Wait(
	    build, VK_PIPELINE_STAGE_2_MICROMAP_BUILD_BIT_EXT, VK_ACCESS_2_MICROMAP_WRITE_BIT_EXT,
	    VK_PIPELINE_STAGE_2_ACCELERATION_STRUCTURE_BUILD_BIT_KHR, VK_ACCESS_2_MICROMAP_READ_BIT_EXT);
	context.EndSingleTimeCommands(std::move(build));
	return built;
}
} // namespace Jettison::Render
