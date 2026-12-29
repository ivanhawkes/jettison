// A fragment shader that looks up a table of 4,096 in the program itself, which hung an RTX 5070 Ti
// (docs/faults-of-others.md). On lavapipe, or on the card JETTISON_PROBE_GPU names, which only
// scripts/driver-probe.sh sets, since it may hang it.

#include <doctest/doctest.h>

#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <utility>
#include <vector>

#include <glm/glm.hpp>

#include <jettison/vfs/FileSystem.h>

#include "DeviceFixture.h"
#include "vulkan/PipelineCache.h"

using namespace Jettison;
using namespace Jettison::Render;

namespace
{
constexpr std::uint32_t kSide = 64;
constexpr VkFormat kFormat = VK_FORMAT_R32G32B32A32_SFLOAT;


glm::vec4 Entry(std::uint32_t x, std::uint32_t y)
{
	const float at = static_cast<float>(std::min(y, kSide - 1) * kSide + std::min(x, kSide - 1));
	return {at, at * 0.5f, 1.0f, 1.0f / (at + 1.0f)};
}
} // namespace


TEST_CASE("Constant table: one of 4,096 in a fragment shader is read as it is written")
{
	const char *asked = std::getenv("JETTISON_PROBE_GPU");
	const TestDevice device{asked != nullptr ? asked : "llvmpipe"};
	if (!device.context)
	{
		REQUIRE(asked == nullptr);
		MESSAGE("no Vulkan device, not run: " << device.why);
		return;
	}
	DeviceContext &context = *device.context;
	Vfs::FileSystem files;
	files.AddMount({"tests", JETTISON_RENDER_TEST_SHADER_DIR, false});
	VkPipelineLayoutCreateInfo layoutInfo{};
	layoutInfo.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
	VkPipelineLayout madeLayout = VK_NULL_HANDLE;
	REQUIRE(
	    vkCreatePipelineLayout(context.GetLogicalDevice(), &layoutInfo, nullptr, &madeLayout) ==
	    VK_SUCCESS);
	const Owned<VkPipelineLayout> layout{context.GetLogicalDevice(), madeLayout};
	PipelineCache pipelines{device.context, files};
	RenderState state;
	state.vertices = VertexLayout::None;
	state.cullMode = VK_CULL_MODE_NONE;
	state.depthTest = false;
	state.depthWrite = false;
	state.colorFormat = kFormat;
	const PipelineRef pipeline = pipelines.Get({"constant_table", state, layout});

	const Image image = context.CreateImage(
	    kSide, kSide, 1, kFormat, VK_IMAGE_TILING_OPTIMAL,
	    VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT, "constant-table");
	const Owned<VkImageView> view =
	    context.CreateImageView(image.handle, kFormat, VK_IMAGE_ASPECT_COLOR_BIT, 1);
	const Buffer readback = context.CreateBuffer(
	    VkDeviceSize{kSide} * kSide * sizeof(glm::vec4), VK_BUFFER_USAGE_TRANSFER_DST_BIT,
	    MemoryUse::Readback, "constant-table-readback");

	// In the general layout throughout, drawn and then copied.
	Owned<VkCommandBuffer> commands = context.BeginSingleTimeCommands();
	const auto barrier = [&](VkImageLayout from, VkPipelineStageFlags2 stage, VkAccessFlags2 access,
	                         VkPipelineStageFlags2 nextStage, VkAccessFlags2 nextAccess)
	{
		VkImageMemoryBarrier2 made{};
		made.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2;
		made.srcStageMask = stage;
		made.srcAccessMask = access;
		made.dstStageMask = nextStage;
		made.dstAccessMask = nextAccess;
		made.oldLayout = from;
		made.newLayout = VK_IMAGE_LAYOUT_GENERAL;
		made.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
		made.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
		made.image = image.handle;
		made.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
		VkDependencyInfo dependency{};
		dependency.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO;
		dependency.imageMemoryBarrierCount = 1;
		dependency.pImageMemoryBarriers = &made;
		vkCmdPipelineBarrier2(commands, &dependency);
	};
	barrier(
	    VK_IMAGE_LAYOUT_UNDEFINED, VK_PIPELINE_STAGE_2_NONE, VK_ACCESS_2_NONE,
	    VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT, VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT);
	VkRenderingAttachmentInfo color{};
	color.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO;
	color.imageView = view;
	color.imageLayout = VK_IMAGE_LAYOUT_GENERAL;
	color.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
	color.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
	VkRenderingInfo rendering{};
	rendering.sType = VK_STRUCTURE_TYPE_RENDERING_INFO;
	rendering.renderArea = {{0, 0}, {kSide, kSide}};
	rendering.layerCount = 1;
	rendering.colorAttachmentCount = 1;
	rendering.pColorAttachments = &color;
	vkCmdBeginRendering(commands, &rendering);
	const VkViewport viewport{0.0f, 0.0f, float{kSide}, float{kSide}, 0.0f, 1.0f};
	vkCmdSetViewport(commands, 0, 1, &viewport);
	vkCmdSetScissor(commands, 0, 1, &rendering.renderArea);
	vkCmdBindPipeline(commands, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline);
	vkCmdDraw(commands, 3, 1, 0, 0);
	vkCmdEndRendering(commands);
	barrier(
	    VK_IMAGE_LAYOUT_GENERAL, VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
	    VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT, VK_PIPELINE_STAGE_2_COPY_BIT,
	    VK_ACCESS_2_TRANSFER_READ_BIT);
	VkBufferImageCopy copy{};
	copy.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
	copy.imageExtent = {kSide, kSide, 1};
	vkCmdCopyImageToBuffer(commands, image.handle, VK_IMAGE_LAYOUT_GENERAL, readback.handle, 1, &copy);
	context.EndSingleTimeCommands(std::move(commands));

	std::vector<glm::vec4> read(std::size_t{kSide} * kSide);
	context.ReadBuffer(readback, read.data(), read.size() * sizeof(glm::vec4));
	int wrong = 0;
	for (std::uint32_t y = 0; y < kSide; ++y)
		for (std::uint32_t x = 0; x < kSide; ++x)
		{
			const glm::vec4 wanted =
			    Entry(x, y) + Entry(x + 1, y) + Entry(x, y + 1) + Entry(x + 1, y + 1);
			if (glm::any(glm::greaterThan(glm::abs(read[y * kSide + x] - wanted), wanted * 1e-5f)))
				++wrong;
		}
	CHECK(wrong == 0);
}
