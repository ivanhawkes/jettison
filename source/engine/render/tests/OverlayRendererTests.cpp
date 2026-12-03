#include "vulkan/OverlayRenderer.h"

#include <doctest/doctest.h>

#include <array>
#include <cstdint>
#include <functional>
#include <vector>

#include <jettison/render/Overlay.h>
#include <jettison/vfs/FileSystem.h>

#include "DeviceFixture.h"
#include "vulkan/PipelineCache.h"

using namespace Jettison;
using namespace Jettison::Render;

namespace
{
constexpr VkExtent2D kExtent{4, 4};
constexpr VkFormat kColorFormat = VK_FORMAT_R8G8B8A8_UNORM;


// Runs its work as it goes out of scope, so a failed REQUIRE leaves nothing live on the device, which
// its teardown would report.
class Cleanup
{
  public:
	explicit Cleanup(std::function<void()> work) : m_work{std::move(work)}
	{
	}

	~Cleanup()
	{
		m_work();
	}

	Cleanup(const Cleanup &) = delete;

	Cleanup &operator=(const Cleanup &) = delete;

  private:
	std::function<void()> m_work;
};


void Transition(
    VkCommandBuffer commands, VkImage image, VkImageAspectFlags aspect, VkImageLayout from,
    VkImageLayout to, VkPipelineStageFlags2 fromStage, VkAccessFlags2 fromAccess,
    VkPipelineStageFlags2 toStage, VkAccessFlags2 toAccess)
{
	VkImageMemoryBarrier2 barrier{};
	barrier.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2;
	barrier.srcStageMask = fromStage;
	barrier.srcAccessMask = fromAccess;
	barrier.dstStageMask = toStage;
	barrier.dstAccessMask = toAccess;
	barrier.oldLayout = from;
	barrier.newLayout = to;
	barrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
	barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
	barrier.image = image;
	barrier.subresourceRange = {aspect, 0, 1, 0, 1};
	VkDependencyInfo dependency{};
	dependency.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO;
	dependency.imageMemoryBarrierCount = 1;
	dependency.pImageMemoryBarriers = &barrier;
	vkCmdPipelineBarrier2(commands, &dependency);
}
} // namespace


TEST_CASE(
    "OverlayRenderer: an empty mask clear alone clears the stencil on a fresh slot, Set to 0 and "
    "SetInverse to the inside")
{
	TestDevice device;
	if (!device.context)
	{
		MESSAGE("no Vulkan device, not run: " << device.why);
		return;
	}
	DeviceContext &context = *device.context;
	Vfs::FileSystem assets;
	assets.AddMount({"base", JETTISON_ENGINE_ASSET_DIR, false});
	PipelineCache pipelines{device.context, assets};
	const VkFormat stencilFormat = context.FindStencilFormat();
	// One slot for each operation, so each is its slot's first frame.
	OverlayRenderer renderer{device.context, pipelines, kColorFormat, stencilFormat, false, 2};
	Image color = context.CreateImage(
	    kExtent.width, kExtent.height, 1, VK_SAMPLE_COUNT_1_BIT, kColorFormat, VK_IMAGE_TILING_OPTIMAL,
	    VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT, "overlay-test-color");
	Image stencil = context.CreateImage(
	    kExtent.width, kExtent.height, 1, VK_SAMPLE_COUNT_1_BIT, stencilFormat, VK_IMAGE_TILING_OPTIMAL,
	    VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT,
	    "overlay-test-stencil");
	const VkImageView colorView =
	    context.CreateImageView(color.handle, kColorFormat, VK_IMAGE_ASPECT_COLOR_BIT, 1);
	const VkImageView stencilView = context.CreateImageView(
	    stencil.handle, stencilFormat,
	    stencilFormat == VK_FORMAT_S8_UINT ? VK_IMAGE_ASPECT_STENCIL_BIT
	                                       : VK_IMAGE_ASPECT_DEPTH_BIT | VK_IMAGE_ASPECT_STENCIL_BIT,
	    1);
	Buffer readback = context.CreateBuffer(
	    VkDeviceSize{kExtent.width} * kExtent.height, VK_BUFFER_USAGE_TRANSFER_DST_BIT,
	    MemoryUse::Readback, "overlay-test-readback");
	const Cleanup cleanup{[&]
	                      {
		                      context.WaitIdle();
		                      renderer.Destroy();
		                      pipelines.Destroy();
		                      vkDestroyImageView(context.GetLogicalDevice(), stencilView, nullptr);
		                      vkDestroyImageView(context.GetLogicalDevice(), colorView, nullptr);
		                      context.DestroyImage(stencil);
		                      context.DestroyImage(color);
		                      context.DestroyBuffer(readback);
	                      }};
	renderer.Init();

	// One empty mask clear on a fresh slot, over a stencil cleared to initial as the rendering begins;
	// with no triangle the slot's first frame has no vertices or indices to upload.
	const auto stencilAfter = [&](std::uint32_t slot, OverlayMask mask, std::uint8_t initial)
	{
		Overlay overlay;
		overlay.DrawClipMask(mask, {}, {}, {0.0f, 0.0f});
		REQUIRE(overlay.Draws().size() == 1);
		REQUIRE_NOTHROW(renderer.Prepare(slot, overlay));

		const VkCommandBuffer commands = context.BeginSingleTimeCommands();
		Transition(
		    commands, color.handle, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_UNDEFINED,
		    VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_PIPELINE_STAGE_2_NONE, VK_ACCESS_2_NONE,
		    VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT, VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT);
		Transition(
		    commands, stencil.handle, VK_IMAGE_ASPECT_STENCIL_BIT, VK_IMAGE_LAYOUT_UNDEFINED,
		    VK_IMAGE_LAYOUT_STENCIL_ATTACHMENT_OPTIMAL, VK_PIPELINE_STAGE_2_NONE, VK_ACCESS_2_NONE,
		    VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT,
		    VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_READ_BIT |
		        VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT);

		VkRenderingAttachmentInfo colorAttachment{};
		colorAttachment.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO;
		colorAttachment.imageView = colorView;
		colorAttachment.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
		colorAttachment.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
		colorAttachment.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
		VkRenderingAttachmentInfo stencilAttachment{};
		stencilAttachment.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO;
		stencilAttachment.imageView = stencilView;
		stencilAttachment.imageLayout = VK_IMAGE_LAYOUT_STENCIL_ATTACHMENT_OPTIMAL;
		stencilAttachment.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
		stencilAttachment.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
		stencilAttachment.clearValue.depthStencil.stencil = initial;
		VkRenderingInfo rendering{};
		rendering.sType = VK_STRUCTURE_TYPE_RENDERING_INFO;
		rendering.renderArea = {{0, 0}, kExtent};
		rendering.layerCount = 1;
		rendering.colorAttachmentCount = 1;
		rendering.pColorAttachments = &colorAttachment;
		rendering.pStencilAttachment = &stencilAttachment;
		vkCmdBeginRendering(commands, &rendering);
		const VkViewport viewport{
		    0.0f, 0.0f, static_cast<float>(kExtent.width), static_cast<float>(kExtent.height),
		    0.0f, 1.0f};
		vkCmdSetViewport(commands, 0, 1, &viewport);
		renderer.Record(commands, slot, kExtent);
		vkCmdEndRendering(commands);

		Transition(
		    commands, stencil.handle, VK_IMAGE_ASPECT_STENCIL_BIT,
		    VK_IMAGE_LAYOUT_STENCIL_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
		    VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT, VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT,
		    VK_PIPELINE_STAGE_2_COPY_BIT, VK_ACCESS_2_TRANSFER_READ_BIT);
		VkBufferImageCopy copy{};
		copy.imageSubresource = {VK_IMAGE_ASPECT_STENCIL_BIT, 0, 0, 1};
		copy.imageExtent = {kExtent.width, kExtent.height, 1};
		vkCmdCopyImageToBuffer(
		    commands, stencil.handle, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, readback.handle, 1, &copy);
		context.EndSingleTimeCommands(commands);

		std::vector<std::uint8_t> values(std::size_t{kExtent.width} * kExtent.height);
		context.ReadBuffer(readback, values.data(), values.size());
		return values;
	};

	// Each starts from the opposite of what it should leave, so a clear skipped leaves it wrong.
	for (const std::uint8_t value : stencilAfter(0, OverlayMask::Set, kOverlayMaskInside))
		CHECK(value == 0);
	for (const std::uint8_t value : stencilAfter(1, OverlayMask::SetInverse, 0))
		CHECK(value == kOverlayMaskInside);
}
