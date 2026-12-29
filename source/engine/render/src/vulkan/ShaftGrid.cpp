#include "vulkan/ShaftGrid.h"

#include <span>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include <jettison/core/Log.h>
#include <jettison/math/Integer.h>

#include "RenderLog.h"
#include "vulkan/PassBarriers.h"

namespace Jettison::Render
{
// The shaders' own source, as C++.
namespace Glsl
{
using namespace glm;
#include "shafts.glsl"
} // namespace Glsl

namespace
{
// Every device can store to it and filter it.
constexpr VkFormat kFormat = VK_FORMAT_R16G16B16A16_SFLOAT;
constexpr VkDeviceSize kTexelBytes = 8;

constexpr VkImageSubresourceRange kWhole{VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};

// shafts_cells.glsl's bindings; all but the last frame's are written or read as they are.
constexpr std::uint32_t kLastReachBinding = 3;
constexpr std::array kBindings{
    VkDescriptorSetLayoutBinding{
        0, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr},
    VkDescriptorSetLayoutBinding{
        1, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr},
    VkDescriptorSetLayoutBinding{
        2, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr},
    VkDescriptorSetLayoutBinding{
        kLastReachBinding, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_COMPUTE_BIT,
        nullptr},
    VkDescriptorSetLayoutBinding{
        4, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr}};

// Where a grid is read: by all that is seen through the haze, and by the grid's own programs.
constexpr VkPipelineStageFlags2 kReadBy = VK_PIPELINE_STAGE_2_VERTEX_SHADER_BIT |
                                          VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT |
                                          VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT;


void Order(VkCommandBuffer commandBuffer, VkPipelineStageFlags2 from, VkPipelineStageFlags2 to)
{
	VkMemoryBarrier2 barrier{};
	barrier.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER_2;
	barrier.srcStageMask = from;
	barrier.srcAccessMask = VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT;
	barrier.dstStageMask = to;
	barrier.dstAccessMask = VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT | VK_ACCESS_2_SHADER_STORAGE_READ_BIT |
	                        VK_ACCESS_2_SHADER_SAMPLED_READ_BIT;
	VkDependencyInfo dependency{};
	dependency.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO;
	dependency.memoryBarrierCount = 1;
	dependency.pMemoryBarriers = &barrier;
	vkCmdPipelineBarrier2(commandBuffer, &dependency);
}


void RecordFirst(VkCommandBuffer commandBuffer, VkImage image)
{
	RecordImageBarrier(
	    commandBuffer, image, kWhole, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_GENERAL,
	    VK_PIPELINE_STAGE_2_NONE, VK_ACCESS_2_NONE, kReadBy,
	    VK_ACCESS_2_SHADER_SAMPLED_READ_BIT | VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT);
}
} // namespace


ShaftPrograms::ShaftPrograms(std::shared_ptr<DeviceContext> pDeviceContext)
    : m_pDeviceContext{std::move(pDeviceContext)}
{
	const VkDevice device = m_pDeviceContext->GetLogicalDevice();
	VkSamplerCreateInfo samplerInfo{};
	samplerInfo.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO;
	samplerInfo.magFilter = VK_FILTER_LINEAR;
	samplerInfo.minFilter = VK_FILTER_LINEAR;
	samplerInfo.mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST;
	samplerInfo.addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
	samplerInfo.addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
	samplerInfo.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
	VkSampler sampler = VK_NULL_HANDLE;
	if (vkCreateSampler(device, &samplerInfo, nullptr, &sampler) != VK_SUCCESS)
		throw std::runtime_error("failed to create the light shafts' sampler");
	m_sampler = {device, sampler};
	m_pDeviceContext->SetDebugName(m_sampler, "shaft-sampler");

	VkDescriptorSetLayoutCreateInfo setInfo{};
	setInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
	setInfo.bindingCount = static_cast<std::uint32_t>(kBindings.size());
	setInfo.pBindings = kBindings.data();
	VkDescriptorSetLayout setLayout = VK_NULL_HANDLE;
	if (vkCreateDescriptorSetLayout(device, &setInfo, nullptr, &setLayout) != VK_SUCCESS)
		throw std::runtime_error("failed to create the light shafts' descriptor set layout");
	m_setLayout = {device, setLayout};
	m_pDeviceContext->SetDebugName(m_setLayout, "shaft-set-layout");

	m_nothing = m_pDeviceContext->CreateVolumeImage(
	    {1, 1, 1}, kFormat, VK_IMAGE_USAGE_SAMPLED_BIT, "no-shafts");
	m_nothingView =
	    m_pDeviceContext->CreateImageView(m_nothing.handle, kFormat, VK_IMAGE_VIEW_TYPE_3D, kWhole);
	m_pDeviceContext->SetDebugName(m_nothingView, "no-shafts-view");
}


void ShaftPrograms::Ask(
    PipelineCache &pipelines, VkDescriptorSetLayout frame, VkDescriptorSetLayout textures,
    VkDescriptorSetLayout rays)
{
	if (m_layout != VK_NULL_HANDLE)
		return;
	const VkDevice device = m_pDeviceContext->GetLogicalDevice();
	const VkDescriptorSetLayout own = m_setLayout;
	const VkPushConstantRange range{VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(ShaftsPush)};
	const auto makeLayout = [&](std::span<const VkDescriptorSetLayout> sets, const char *name)
	{
		VkPipelineLayoutCreateInfo layoutInfo{};
		layoutInfo.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
		layoutInfo.setLayoutCount = static_cast<std::uint32_t>(sets.size());
		layoutInfo.pSetLayouts = sets.data();
		layoutInfo.pushConstantRangeCount = 1;
		layoutInfo.pPushConstantRanges = &range;
		VkPipelineLayout layout = VK_NULL_HANDLE;
		if (vkCreatePipelineLayout(device, &layoutInfo, nullptr, &layout) != VK_SUCCESS)
			throw std::runtime_error("failed to create the light shafts' pipeline layout");
		m_pDeviceContext->SetDebugName(layout, name);
		return Owned<VkPipelineLayout>{device, layout};
	};
	m_layout = makeLayout(std::array{frame, textures, own}, "shaft-pipeline-layout");
	if (rays != VK_NULL_HANDLE)
		m_rayLayout = makeLayout(std::array{frame, textures, rays, own}, "shaft-ray-pipeline-layout");
	m_light = pipelines.AskCompute("shafts_light", m_layout);
	if (m_rayLayout != VK_NULL_HANDLE)
		m_rayLight = pipelines.AskCompute(std::string{"shafts_light"} + kRayVariantSuffix, m_rayLayout);
	m_steady = pipelines.AskCompute("shafts_steady", m_layout);
	m_sum = pipelines.AskCompute("shafts_sum", m_layout);
	if (pipelines.Settled())
		pipelines.Wait();
}


bool ShaftPrograms::Made() const
{
	return m_layout != VK_NULL_HANDLE && m_light.Made() && m_rayLight.Made() && m_steady.Made() &&
	       m_sum.Made();
}


void ShaftPrograms::RecordNew(VkCommandBuffer commandBuffer)
{
	if (std::exchange(m_new, false))
		RecordFirst(commandBuffer, m_nothing.handle);
}


ShaftGrid::ShaftGrid(const ShaftPrograms &programs, const glm::uvec3 &cells)
    : m_programs{programs}, m_cells{cells}
{
	DeviceContext &deviceContext = *programs.m_pDeviceContext;
	const VkDevice device = deviceContext.GetLogicalDevice();
	const auto make = [&](const std::string &name)
	{
		Cells3D made;
		made.image = deviceContext.CreateVolumeImage(
		    {cells.x, cells.y, cells.z}, kFormat,
		    VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_STORAGE_BIT, name);
		made.view =
		    deviceContext.CreateImageView(made.image.handle, kFormat, VK_IMAGE_VIEW_TYPE_3D, kWhole);
		deviceContext.SetDebugName(made.view, name + "-view");
		return made;
	};
	m_light = make("shaft-light");
	m_sample = make("shaft-sample");
	for (std::uint32_t turn = 0; turn < kTurns; ++turn)
		m_reach.at(turn) = make("shaft-reach-" + std::to_string(turn));
	m_before = make("shaft-before");

	constexpr std::array<VkDescriptorPoolSize, 2> kSizes{{
	    {VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, (static_cast<std::uint32_t>(kBindings.size()) - 1) * kTurns},
	    {VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, kTurns},
	}};
	VkDescriptorPoolCreateInfo poolInfo{};
	poolInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
	poolInfo.maxSets = kTurns;
	poolInfo.poolSizeCount = static_cast<std::uint32_t>(kSizes.size());
	poolInfo.pPoolSizes = kSizes.data();
	VkDescriptorPool pool = VK_NULL_HANDLE;
	if (vkCreateDescriptorPool(device, &poolInfo, nullptr, &pool) != VK_SUCCESS)
		throw std::runtime_error("failed to create the light shafts' descriptor pool");
	m_pool = {device, pool};
	deviceContext.SetDebugName(m_pool, "shaft-descriptor-pool");
	for (std::uint32_t turn = 0; turn < kTurns; ++turn)
	{
		VkDescriptorSetAllocateInfo allocate{};
		allocate.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
		allocate.descriptorPool = m_pool;
		allocate.descriptorSetCount = 1;
		allocate.pSetLayouts = programs.m_setLayout.Address();
		if (vkAllocateDescriptorSets(device, &allocate, &m_sets.at(turn)) != VK_SUCCESS)
			throw std::runtime_error("failed to allocate the light shafts' descriptor set");
		deviceContext.SetDebugName(m_sets.at(turn), "shaft-set-" + std::to_string(turn));

		std::array<VkDescriptorImageInfo, kBindings.size()> images{};
		const std::array<VkImageView, kBindings.size()> views{
		    m_light.view, m_sample.view, m_reach.at(turn).view, m_reach.at((turn + 1) % kTurns).view,
		    m_before.view};
		std::array<VkWriteDescriptorSet, kBindings.size()> writes{};
		for (std::uint32_t binding = 0; binding < writes.size(); ++binding)
		{
			images.at(binding) = {programs.m_sampler, views.at(binding), VK_IMAGE_LAYOUT_GENERAL};
			writes.at(binding).sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
			writes.at(binding).dstSet = m_sets.at(turn);
			writes.at(binding).dstBinding = binding;
			writes.at(binding).descriptorCount = 1;
			writes.at(binding).descriptorType = kBindings.at(binding).descriptorType;
			writes.at(binding).pImageInfo = &images.at(binding);
		}
		vkUpdateDescriptorSets(
		    device, static_cast<std::uint32_t>(writes.size()), writes.data(), 0, nullptr);
	}
	Core::Log(
	    Core::Severity::Info, kRender, "the haze's light: a grid of {} x {} x {} cells, in {:.1f} MiB",
	    cells.x, cells.y, cells.z,
	    static_cast<double>(
	        VkDeviceSize{cells.x} * cells.y * cells.z * kTexelBytes * (kBindings.size())) /
	        (1024.0 * 1024.0));
}


void ShaftGrid::Record(
    VkCommandBuffer commandBuffer, VkDescriptorSet frame, VkDescriptorSet textures,
    VkDescriptorSet rays, std::uint32_t turn, const ShaftsPush &push)
{
	if (std::exchange(m_new, false))
		for (const VkImage image :
		     {m_light.image.handle, m_sample.image.handle, m_reach[0].image.handle,
		      m_reach[1].image.handle, m_before.image.handle})
			RecordFirst(commandBuffer, image);

	const auto run = [&](VkPipeline pipeline, VkPipelineLayout layout,
	                     std::span<const VkDescriptorSet> sets, const glm::uvec3 &groups)
	{
		vkCmdBindPipeline(commandBuffer, VK_PIPELINE_BIND_POINT_COMPUTE, pipeline);
		vkCmdBindDescriptorSets(
		    commandBuffer, VK_PIPELINE_BIND_POINT_COMPUTE, layout, 0,
		    static_cast<std::uint32_t>(sets.size()), sets.data(), 0, nullptr);
		vkCmdPushConstants(commandBuffer, layout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(push), &push);
		vkCmdDispatch(commandBuffer, groups.x, groups.y, groups.z);
	};
	const auto over = [](std::uint32_t cells, std::uint32_t group)
	{ return Math::DivideUp(cells, group); };
	const glm::uvec3 blocks{
	    over(m_cells.x, Glsl::kShaftsGroup), over(m_cells.y, Glsl::kShaftsGroup),
	    over(m_cells.z, Glsl::kShaftsGroup)};
	const glm::uvec3 columns{
	    over(m_cells.x, Glsl::kShaftsColumnGroup), over(m_cells.y, Glsl::kShaftsColumnGroup), 1};
	const VkDescriptorSet own = m_sets.at(turn);
	const std::array sets{frame, textures, own};

	// The last frame's reads are done before this one's writes.
	Order(commandBuffer, kReadBy, VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT);
	if (rays != VK_NULL_HANDLE)
		run(m_programs.m_rayLight, m_programs.m_rayLayout, std::array{frame, textures, rays, own},
		    blocks);
	else
		run(m_programs.m_light, m_programs.m_layout, sets, blocks);
	Order(
	    commandBuffer, VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT);
	run(m_programs.m_steady, m_programs.m_layout, sets, blocks);
	Order(
	    commandBuffer, VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT);
	run(m_programs.m_sum, m_programs.m_layout, sets, columns);
	Order(commandBuffer, VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT, kReadBy);
}
} // namespace Jettison::Render
