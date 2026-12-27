#include "vulkan/FrameMean.h"

#include <stdexcept>
#include <string>
#include <utility>

#include "vulkan/PassBarriers.h"

namespace Jettison::Render
{
namespace
{
// Whole floats: at half of one, the sum of many bright samples is rounded by more than they differ.
constexpr VkFormat kSumFormat = VK_FORMAT_R32G32B32A32_SFLOAT;

// The set the output pass's programs find a sum in, after the frame's and their own (output.frag).
constexpr std::uint32_t kSumSet = 2;


void MakeReadable(
    VkCommandBuffer commandBuffer, VkImage image, VkImageLayout from, VkPipelineStageFlags2 stage,
    VkAccessFlags2 access)
{
	RecordImageBarrier(
	    commandBuffer, image, {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1}, from,
	    VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, stage, access, VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
	    VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);
}
} // namespace


FrameMean::FrameMean(
    std::shared_ptr<DeviceContext> pDeviceContext, PipelineCache &pipelines, VkExtent2D extent,
    const Output &output)
    : m_pDeviceContext{std::move(pDeviceContext)}, m_extent{extent}, m_pushBytes{output.pushBytes}
{
	const VkDevice device = m_pDeviceContext->GetLogicalDevice();
	const VkDescriptorSetLayoutBinding binding{
	    0, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr};
	VkDescriptorSetLayoutCreateInfo setInfo{};
	setInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
	setInfo.bindingCount = 1;
	setInfo.pBindings = &binding;
	VkDescriptorSetLayout setLayout = VK_NULL_HANDLE;
	if (vkCreateDescriptorSetLayout(device, &setInfo, nullptr, &setLayout) != VK_SUCCESS)
		throw std::runtime_error("failed to create the frame mean's set layout");
	m_setLayout = {device, setLayout};
	m_pDeviceContext->SetDebugName(m_setLayout, "frame-mean-set-layout");

	const std::array<VkDescriptorSetLayout, 3> sets{output.sets[0], output.sets[1], m_setLayout};
	const VkPushConstantRange range{VK_SHADER_STAGE_FRAGMENT_BIT, 0, output.pushBytes};
	VkPipelineLayoutCreateInfo layoutInfo{};
	layoutInfo.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
	layoutInfo.setLayoutCount = static_cast<std::uint32_t>(sets.size());
	layoutInfo.pSetLayouts = sets.data();
	layoutInfo.pushConstantRangeCount = 1;
	layoutInfo.pPushConstantRanges = &range;
	VkPipelineLayout layout = VK_NULL_HANDLE;
	if (vkCreatePipelineLayout(device, &layoutInfo, nullptr, &layout) != VK_SUCCESS)
		throw std::runtime_error("failed to create the frame mean's pipeline layout");
	m_layout = {device, layout};
	m_pDeviceContext->SetDebugName(m_layout, "frame-mean-pipeline-layout");

	const VkDescriptorPoolSize size{
	    VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, static_cast<std::uint32_t>(m_sums.size())};
	VkDescriptorPoolCreateInfo poolInfo{};
	poolInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
	poolInfo.poolSizeCount = 1;
	poolInfo.pPoolSizes = &size;
	poolInfo.maxSets = size.descriptorCount;
	VkDescriptorPool pool = VK_NULL_HANDLE;
	if (vkCreateDescriptorPool(device, &poolInfo, nullptr, &pool) != VK_SUCCESS)
		throw std::runtime_error("failed to create the frame mean's descriptor pool");
	m_pool = {device, pool};
	m_pDeviceContext->SetDebugName(m_pool, "frame-mean-descriptor-pool");

	for (std::size_t index = 0; index < m_sums.size(); ++index)
	{
		Sum &sum = m_sums[index];
		const std::string name = "frame-mean-" + std::to_string(index);
		sum.image = m_pDeviceContext->CreateImage(
		    extent.width, extent.height, 1, kSumFormat, VK_IMAGE_TILING_OPTIMAL,
		    VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT, name);
		sum.view = m_pDeviceContext->CreateImageView(
		    sum.image.handle, kSumFormat, VK_IMAGE_ASPECT_COLOR_BIT, 1);
		m_pDeviceContext->SetDebugName(sum.view, name + "-view");

		VkDescriptorSetAllocateInfo allocation{};
		allocation.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
		allocation.descriptorPool = m_pool;
		allocation.descriptorSetCount = 1;
		allocation.pSetLayouts = m_setLayout.Address();
		if (vkAllocateDescriptorSets(device, &allocation, &sum.set) != VK_SUCCESS)
			throw std::runtime_error("failed to allocate the frame mean's descriptor sets");
		const VkDescriptorImageInfo image{
		    output.sampler, sum.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
		VkWriteDescriptorSet write{};
		write.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
		write.dstSet = sum.set;
		write.descriptorCount = 1;
		write.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
		write.pImageInfo = &image;
		vkUpdateDescriptorSets(device, 1, &write, 0, nullptr);
	}

	m_show = pipelines.Get({"output_mean", output.state, m_layout});
	RenderState add = output.state;
	add.colorFormat = kSumFormat;
	add.stencilFormat = VK_FORMAT_UNDEFINED;
	m_add = pipelines.Get({"frame_mean", add, m_layout});
}


void FrameMean::Keep()
{
	m_kept = 1 - m_kept;
	m_restarts = false;
}


void FrameMean::Record(
    VkCommandBuffer commandBuffer, const std::array<VkDescriptorSet, 2> &sets, const void *pPush)
{
	const Sum &from = m_sums[m_kept];
	const Sum &to = m_sums[1 - m_kept];
	if (std::exchange(m_fresh, false))
		MakeReadable(
		    commandBuffer, from.image.handle, VK_IMAGE_LAYOUT_UNDEFINED, VK_PIPELINE_STAGE_2_NONE,
		    VK_ACCESS_2_NONE);

	// What it held is not wanted, but the frame before may still be reading it.
	RecordImageBarrier(
	    commandBuffer, to.image.handle, {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1},
	    VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
	    VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, VK_ACCESS_2_NONE,
	    VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT, VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT);

	VkRenderingAttachmentInfo color{};
	color.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO;
	color.imageView = to.view;
	color.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
	color.loadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
	color.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
	VkRenderingInfo rendering{};
	rendering.sType = VK_STRUCTURE_TYPE_RENDERING_INFO;
	rendering.renderArea = {{0, 0}, m_extent};
	rendering.layerCount = 1;
	rendering.colorAttachmentCount = 1;
	rendering.pColorAttachments = &color;
	vkCmdBeginRendering(commandBuffer, &rendering);
	vkCmdBindPipeline(commandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS, m_add);
	const std::array<VkDescriptorSet, 3> read{sets[0], sets[1], from.set};
	vkCmdBindDescriptorSets(
	    commandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS, m_layout, 0,
	    static_cast<std::uint32_t>(read.size()), read.data(), 0, nullptr);
	vkCmdPushConstants(
	    commandBuffer, m_layout, VK_SHADER_STAGE_FRAGMENT_BIT, 0, m_pushBytes, pPush);
	vkCmdDraw(commandBuffer, 3, 1, 0, 0);
	vkCmdEndRendering(commandBuffer);

	MakeReadable(
	    commandBuffer, to.image.handle, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
	    VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT, VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT);
}


void FrameMean::BindOutput(VkCommandBuffer commandBuffer) const
{
	vkCmdBindPipeline(commandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS, m_show);
	vkCmdBindDescriptorSets(
	    commandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS, m_layout, kSumSet, 1, &m_sums[1 - m_kept].set, 0,
	    nullptr);
}
} // namespace Jettison::Render
