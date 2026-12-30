#include "vulkan/WaterTiles.h"

#include <algorithm>
#include <array>
#include <stdexcept>
#include <utility>

#include "vulkan/PassBarriers.h"

namespace Jettison::Render
{
namespace
{
// Every device can store to it, blit it and filter it.
constexpr VkFormat kFormat = VK_FORMAT_R16G16B16A16_SFLOAT;

constexpr std::uint32_t kSide = kWaterTileTexels;

// Down to where two of the longest of a tile's waves go across a texel, and nothing of any is left.
constexpr std::uint32_t kLevels = 6;

// How many times as long as it is wide a pixel's share of a tile may be read everyday, water being seen
// edge on far off: at 16, as at its best, the reads cost 0.02 ms more in 1440p on an RTX 5070 Ti, for
// far waves a little clearer.
constexpr float kEverydayAnisotropy = 4.0f;
constexpr std::uint32_t kLayers = kWaterTiles * WaterTiles::kLengths;
constexpr VkImageSubresourceRange kWhole{VK_IMAGE_ASPECT_COLOR_BIT, 0, kLevels, 0, kLayers};

// Texels a side of water_waves.comp's groups.
constexpr std::uint32_t kGroup = 8;
} // namespace


WaterTiles::WaterTiles(std::shared_ptr<DeviceContext> pDeviceContext, PipelineCache &pipelines)
    : m_pDeviceContext{std::move(pDeviceContext)}, m_waves{WaterWaves()}
{
	const VkDevice device = m_pDeviceContext->GetLogicalDevice();
	m_buffer = m_pDeviceContext->CreateBuffer(
	    kLengths * m_waves.size() * sizeof(glm::vec4),
	    VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT, MemoryUse::Device,
	    "water-waves");
	m_image = m_pDeviceContext->CreateArrayImage(
	    kSide, kSide, kLayers, kFormat,
	    VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT |
	        VK_IMAGE_USAGE_TRANSFER_DST_BIT,
	    "water-tiles", kLevels);
	m_view =
	    m_pDeviceContext->CreateImageView(m_image.handle, kFormat, VK_IMAGE_VIEW_TYPE_2D_ARRAY, kWhole);
	m_pDeviceContext->SetDebugName(m_view, "water-tiles-view");
	m_firstLevel = m_pDeviceContext->CreateImageView(
	    m_image.handle, kFormat, VK_IMAGE_VIEW_TYPE_2D_ARRAY,
	    {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, kLayers});
	m_pDeviceContext->SetDebugName(m_firstLevel, "water-tiles-first-level-view");

	VkSamplerCreateInfo samplerInfo{};
	samplerInfo.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO;
	samplerInfo.magFilter = VK_FILTER_LINEAR;
	samplerInfo.minFilter = VK_FILTER_LINEAR;
	samplerInfo.mipmapMode = VK_SAMPLER_MIPMAP_MODE_LINEAR;
	samplerInfo.addressModeU = VK_SAMPLER_ADDRESS_MODE_REPEAT;
	samplerInfo.addressModeV = VK_SAMPLER_ADDRESS_MODE_REPEAT;
	samplerInfo.addressModeW = VK_SAMPLER_ADDRESS_MODE_REPEAT;
	samplerInfo.anisotropyEnable = m_pDeviceContext->IsCpu() ? VK_FALSE : VK_TRUE;
	samplerInfo.maxLod = VK_LOD_CLAMP_NONE;
	const auto makeSampler = [&](float anisotropy, const char *name)
	{
		samplerInfo.maxAnisotropy = anisotropy;
		VkSampler sampler = VK_NULL_HANDLE;
		if (vkCreateSampler(device, &samplerInfo, nullptr, &sampler) != VK_SUCCESS)
			throw std::runtime_error("failed to create the water tiles' sampler");
		m_pDeviceContext->SetDebugName(sampler, name);
		return Owned<VkSampler>{device, sampler};
	};
	const float most = m_pDeviceContext->MaterialAnisotropy();
	m_sampler = makeSampler(std::min(kEverydayAnisotropy, most), "water-tiles-sampler");
	m_fineSampler = makeSampler(most, "water-tiles-fine-sampler");

	constexpr std::array kBindings{
	    VkDescriptorSetLayoutBinding{
	        0, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr},
	    VkDescriptorSetLayoutBinding{
	        1, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr}};
	VkDescriptorSetLayoutCreateInfo setInfo{};
	setInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
	setInfo.bindingCount = static_cast<std::uint32_t>(kBindings.size());
	setInfo.pBindings = kBindings.data();
	VkDescriptorSetLayout setLayout = VK_NULL_HANDLE;
	if (vkCreateDescriptorSetLayout(device, &setInfo, nullptr, &setLayout) != VK_SUCCESS)
		throw std::runtime_error("failed to create the water tiles' descriptor set layout");
	m_setLayout = {device, setLayout};
	m_pDeviceContext->SetDebugName(m_setLayout, "water-tiles-set-layout");
	VkPipelineLayoutCreateInfo layoutInfo{};
	layoutInfo.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
	layoutInfo.setLayoutCount = 1;
	layoutInfo.pSetLayouts = m_setLayout.Address();
	VkPipelineLayout layout = VK_NULL_HANDLE;
	if (vkCreatePipelineLayout(device, &layoutInfo, nullptr, &layout) != VK_SUCCESS)
		throw std::runtime_error("failed to create the water tiles' pipeline layout");
	m_layout = {device, layout};
	m_pDeviceContext->SetDebugName(m_layout, "water-tiles-pipeline-layout");

	constexpr std::array kSizes{
	    VkDescriptorPoolSize{VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1},
	    VkDescriptorPoolSize{VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1}};
	VkDescriptorPoolCreateInfo poolInfo{};
	poolInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
	poolInfo.maxSets = 1;
	poolInfo.poolSizeCount = static_cast<std::uint32_t>(kSizes.size());
	poolInfo.pPoolSizes = kSizes.data();
	VkDescriptorPool pool = VK_NULL_HANDLE;
	if (vkCreateDescriptorPool(device, &poolInfo, nullptr, &pool) != VK_SUCCESS)
		throw std::runtime_error("failed to create the water tiles' descriptor pool");
	m_pool = {device, pool};
	m_pDeviceContext->SetDebugName(m_pool, "water-tiles-descriptor-pool");
	VkDescriptorSetAllocateInfo allocate{};
	allocate.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
	allocate.descriptorPool = m_pool;
	allocate.descriptorSetCount = 1;
	allocate.pSetLayouts = m_setLayout.Address();
	if (vkAllocateDescriptorSets(device, &allocate, &m_set) != VK_SUCCESS)
		throw std::runtime_error("failed to allocate the water tiles' descriptor set");
	m_pDeviceContext->SetDebugName(m_set, "water-tiles-set");
	const VkDescriptorImageInfo tiles{VK_NULL_HANDLE, m_firstLevel, VK_IMAGE_LAYOUT_GENERAL};
	const VkDescriptorBufferInfo waves{m_buffer.handle, 0, m_buffer.size};
	std::array<VkWriteDescriptorSet, kBindings.size()> writes{};
	for (std::uint32_t binding = 0; binding < writes.size(); ++binding)
	{
		writes.at(binding).sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
		writes.at(binding).dstSet = m_set;
		writes.at(binding).dstBinding = binding;
		writes.at(binding).descriptorCount = 1;
		writes.at(binding).descriptorType = kBindings.at(binding).descriptorType;
	}
	writes[0].pImageInfo = &tiles;
	writes[1].pBufferInfo = &waves;
	vkUpdateDescriptorSets(
	    device, static_cast<std::uint32_t>(writes.size()), writes.data(), 0, nullptr);

	m_pipeline = pipelines.AskCompute("water_waves", m_layout);
	if (pipelines.Settled())
		pipelines.Wait();
}


void WaterTiles::Record(VkCommandBuffer commandBuffer, std::span<const float> lengths, double seconds)
{
	const auto order = [&](const VkImageSubresourceRange &range, VkImageLayout from, VkImageLayout to,
	                       VkPipelineStageFlags2 written, VkAccessFlags2 writes,
	                       VkPipelineStageFlags2 used, VkAccessFlags2 uses)
	{
		RecordImageBarrier(commandBuffer, m_image.handle, range, from, to, written, writes, used, uses);
	};
	constexpr VkPipelineStageFlags2 kTransfer = VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT;
	constexpr VkPipelineStageFlags2 kCompute = VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT;
	constexpr VkPipelineStageFlags2 kRead = VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT;
	if (!m_pipeline.Made())
	{
		if (!std::exchange(m_new, false))
			return;
		order(
		    kWhole, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
		    VK_PIPELINE_STAGE_2_NONE, VK_ACCESS_2_NONE, kTransfer, VK_ACCESS_2_TRANSFER_WRITE_BIT);
		constexpr VkClearColorValue kFlat{};
		vkCmdClearColorImage(
		    commandBuffer, m_image.handle, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &kFlat, 1, &kWhole);
		order(
		    kWhole, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
		    kTransfer, VK_ACCESS_2_TRANSFER_WRITE_BIT, kRead, VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);
		return;
	}
	m_new = false;

	m_gpuWaves.clear();
	for (const float longest : lengths)
		for (const WaterWave &wave : m_waves)
			m_gpuWaves.push_back(GpuWaterWave(wave, longest, seconds));
	const auto orderWaves = [&](VkPipelineStageFlags2 from, VkAccessFlags2 written,
	                            VkPipelineStageFlags2 to, VkAccessFlags2 read)
	{
		VkMemoryBarrier2 barrier{};
		barrier.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER_2;
		barrier.srcStageMask = from;
		barrier.srcAccessMask = written;
		barrier.dstStageMask = to;
		barrier.dstAccessMask = read;
		VkDependencyInfo dependency{};
		dependency.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO;
		dependency.memoryBarrierCount = 1;
		dependency.pMemoryBarriers = &barrier;
		vkCmdPipelineBarrier2(commandBuffer, &dependency);
	};
	orderWaves(kCompute, VK_ACCESS_2_NONE, kTransfer, VK_ACCESS_2_TRANSFER_WRITE_BIT);
	vkCmdUpdateBuffer(
	    commandBuffer, m_buffer.handle, 0, m_gpuWaves.size() * sizeof(glm::vec4), m_gpuWaves.data());
	orderWaves(
	    kTransfer, VK_ACCESS_2_TRANSFER_WRITE_BIT, kCompute, VK_ACCESS_2_SHADER_STORAGE_READ_BIT);

	// The first level is summed and each smaller one is the mean of the last. All of it is written, so
	// the last frame's goes.
	const auto level = [](std::uint32_t first, std::uint32_t count)
	{ return VkImageSubresourceRange{VK_IMAGE_ASPECT_COLOR_BIT, first, count, 0, kLayers}; };
	order(
	    level(0, 1), VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_GENERAL, kRead, VK_ACCESS_2_NONE,
	    kCompute, VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT);
	order(
	    level(1, kLevels - 1), VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, kRead,
	    VK_ACCESS_2_NONE, kTransfer, VK_ACCESS_2_TRANSFER_WRITE_BIT);
	vkCmdBindPipeline(commandBuffer, VK_PIPELINE_BIND_POINT_COMPUTE, m_pipeline);
	vkCmdBindDescriptorSets(
	    commandBuffer, VK_PIPELINE_BIND_POINT_COMPUTE, m_layout, 0, 1, &m_set, 0, nullptr);
	const auto layers = static_cast<std::uint32_t>(lengths.size()) * kWaterTiles;
	vkCmdDispatch(commandBuffer, kSide / kGroup, kSide / kGroup, layers);
	order(
	    level(0, 1), VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, kCompute,
	    VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT, kTransfer, VK_ACCESS_2_TRANSFER_READ_BIT);
	for (std::uint32_t to = 1; to < kLevels; ++to)
	{
		const auto from = static_cast<std::int32_t>(kSide >> (to - 1));
		VkImageBlit half{};
		half.srcSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, to - 1, 0, layers};
		half.srcOffsets[1] = {from, from, 1};
		half.dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, to, 0, layers};
		half.dstOffsets[1] = {from / 2, from / 2, 1};
		vkCmdBlitImage(
		    commandBuffer, m_image.handle, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, m_image.handle,
		    VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &half, VK_FILTER_LINEAR);
		order(
		    level(to, 1), VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
		    kTransfer, VK_ACCESS_2_TRANSFER_WRITE_BIT, kTransfer, VK_ACCESS_2_TRANSFER_READ_BIT);
	}
	order(
	    kWhole, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
	    kTransfer, VK_ACCESS_2_TRANSFER_WRITE_BIT, kRead, VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);
}
} // namespace Jettison::Render
