#include "vulkan/ScreenRenderer.h"

#include <algorithm>
#include <bit>
#include <exception>
#include <format>
#include <string>
#include <utility>

#include <jettison/core/Log.h>
#include <jettison/render/Overlay.h>

#include "RenderLog.h"
#include "vulkan/MaterialCache.h"
#include "vulkan/OverlayRenderer.h"
#include "vulkan/PassBarriers.h"

namespace Jettison::Render
{
namespace
{
// Encoded, so a document's colours keep the steps they were chosen in and a sample reads light. The
// specification requires every device to draw and blend into it, sample it linearly and blit it
// linearly ("Required Format Support", its table of 4-byte formats, read 2026-12-13).
constexpr VkFormat kScreenFormat = VK_FORMAT_R8G8B8A8_SRGB;
constexpr std::uint64_t kScreenTexelBytes = 4;
constexpr VkImageAspectFlags kDepthStencil = VK_IMAGE_ASPECT_DEPTH_BIT | VK_IMAGE_ASPECT_STENCIL_BIT;


std::uint32_t Levels(const ScreenSource &source)
{
	return static_cast<std::uint32_t>(std::bit_width(std::max(source.width, source.height)));
}


// A layer saved as a texture is in the one list alone, and the lists after it draw the texture.
bool SavesLayer(const Overlay &overlay)
{
	return std::ranges::any_of(
	    overlay.Draws(),
	    [](const OverlayDraw &draw) { return draw.operation == OverlayOperation::SaveTexture; });
}


// Each level below the first filtered from the one above it, and all of them left for the fragment
// stage to sample. The first is an attachment just drawn, and the rest are ready to be written.
void RecordLevels(VkCommandBuffer commandBuffer, VkImage image, VkExtent2D extent, std::uint32_t levels)
{
	RecordImageBarrier(
	    commandBuffer, image, {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1},
	    VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
	    VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT, VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT,
	    VK_PIPELINE_STAGE_2_BLIT_BIT, VK_ACCESS_2_TRANSFER_READ_BIT);
	VkOffset3D size{
	    static_cast<std::int32_t>(extent.width), static_cast<std::int32_t>(extent.height), 1};
	for (std::uint32_t level = 1; level < levels; ++level)
	{
		VkImageBlit half{};
		half.srcSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, level - 1, 0, 1};
		half.srcOffsets[1] = size;
		size = {std::max(size.x / 2, 1), std::max(size.y / 2, 1), 1};
		half.dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, level, 0, 1};
		half.dstOffsets[1] = size;
		vkCmdBlitImage(
		    commandBuffer, image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, image,
		    VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &half, VK_FILTER_LINEAR);
		RecordImageBarrier(
		    commandBuffer, image, {VK_IMAGE_ASPECT_COLOR_BIT, level, 1, 0, 1},
		    VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
		    VK_PIPELINE_STAGE_2_BLIT_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT, VK_PIPELINE_STAGE_2_BLIT_BIT,
		    VK_ACCESS_2_TRANSFER_READ_BIT);
	}
	RecordImageBarrier(
	    commandBuffer, image, {VK_IMAGE_ASPECT_COLOR_BIT, 0, levels, 0, 1},
	    VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
	    VK_PIPELINE_STAGE_2_BLIT_BIT, VK_ACCESS_2_NONE, VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
	    VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);
}
} // namespace

struct ScreenRenderer::Target
{
	ScreenSource source;
	Image image{};
	Owned<VkImageView> view;
	std::uint32_t texture{kNoTexture};

	// What it is drawn with: the first level as an attachment, and the clip mask's stencil.
	Owned<VkImageView> firstLevel;
	Image stencil{};
	Owned<VkImageView> stencilView;
	std::unique_ptr<OverlayRenderer> pOverlay;

	// The revision the image shows.
	std::optional<std::uint64_t> drawn;
};

struct ScreenRenderer::Retired
{
	// The frame it was last in the list before.
	std::uint64_t frame{0};
	Target target;
};


ScreenRenderer::ScreenRenderer(
    std::shared_ptr<DeviceContext> pDeviceContext, PipelineCache &pipelines, MaterialCache &materials,
    std::uint32_t framesInFlight)
    : m_pDeviceContext{std::move(pDeviceContext)}, m_pipelines{pipelines}, m_materials{materials},
      m_framesInFlight{framesInFlight}
{
}


ScreenRenderer::~ScreenRenderer() = default;


void ScreenRenderer::Follow(std::span<const ScreenSource> sources, std::uint64_t frameNumber)
{
	m_drawing.clear();
	std::erase_if(
	    m_retired,
	    [&](const Retired &retired) { return retired.frame + m_framesInFlight <= frameNumber; });
	const auto gone = std::stable_partition(
	    m_targets.begin(), m_targets.end(),
	    [&](const Target &target)
	    {
		    return std::ranges::find(sources, target.source.screen, &ScreenSource::screen) !=
		           sources.end();
	    });
	for (auto target = gone; target != m_targets.end(); ++target)
	{
		if (target->texture != kNoTexture)
			m_materials.ReleaseImage(
			    std::move(target->image), std::move(target->view), target->texture);
		m_retired.push_back({frameNumber, std::move(*target)});
	}
	m_targets.erase(gone, m_targets.end());

	for (const ScreenSource &source : sources)
	{
		const auto found = std::ranges::find(
		    m_targets, source.screen, [](const Target &target) { return target.source.screen; });
		if (found != m_targets.end())
			found->source = source;
		else
			m_targets.push_back(Make(source));
	}
}


ScreenRenderer::Target ScreenRenderer::Make(const ScreenSource &source)
{
	Target target;
	target.source = source;
	const std::string name = std::format("screen-{}", source.screen.index);
	try
	{
		const VkFormat stencilFormat = m_pDeviceContext->Paths().uiStencil;
		if (!m_pPrograms)
			m_pPrograms = std::make_shared<OverlayPrograms>(
			    *m_pDeviceContext, m_pipelines, kScreenFormat, stencilFormat);
		const std::uint32_t levels = Levels(source);
		target.image = m_pDeviceContext->CreateImage(
		    source.width, source.height, levels, VK_SAMPLE_COUNT_1_BIT, kScreenFormat,
		    VK_IMAGE_TILING_OPTIMAL,
		    VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT |
		        VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT,
		    name);
		target.view = m_pDeviceContext->CreateImageView(
		    target.image.handle, kScreenFormat, VK_IMAGE_ASPECT_COLOR_BIT, levels);
		target.firstLevel = m_pDeviceContext->CreateImageView(
		    target.image.handle, kScreenFormat, VK_IMAGE_ASPECT_COLOR_BIT, 1);
		target.stencil = m_pDeviceContext->CreateImage(
		    source.width, source.height, 1, VK_SAMPLE_COUNT_1_BIT, stencilFormat,
		    VK_IMAGE_TILING_OPTIMAL, VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT, name + "-stencil");
		target.stencilView = m_pDeviceContext->CreateImageView(
		    target.stencil.handle, stencilFormat,
		    stencilFormat == VK_FORMAT_S8_UINT ? VK_IMAGE_ASPECT_STENCIL_BIT : kDepthStencil, 1);
		target.pOverlay =
		    std::make_unique<OverlayRenderer>(m_pDeviceContext, m_pPrograms, true, m_framesInFlight);
		target.pOverlay->Init();
		std::uint64_t texels = 0;
		for (std::uint32_t level = 0; level < levels; ++level)
			texels += std::uint64_t{std::max(source.width >> level, 1u)} *
			          std::max(source.height >> level, 1u);
		target.texture = m_materials.PlaceImage(target.view, texels * kScreenTexelBytes, name);
	}
	catch (const std::exception &error)
	{
		Core::Log(
		    Core::Severity::Warning, kRender, "a screen of {} x {} pixels is off: {}", source.width,
		    source.height, error.what());
		Target off;
		off.source = source;
		return off;
	}
	return target;
}


std::uint32_t ScreenRenderer::Element(Scene::ScreenHandle screen) const
{
	const auto found =
	    std::ranges::find(m_targets, screen, [](const Target &target) { return target.source.screen; });
	return found != m_targets.end() ? found->texture : kNoTexture;
}


std::uint32_t ScreenRenderer::Prepare(std::uint32_t slot, std::span<const std::uint32_t> seen)
{
	for (std::size_t index = 0; index < m_targets.size(); ++index)
	{
		Target &target = m_targets[index];
		if (target.texture == kNoTexture || target.drawn == target.source.revision)
			continue;
		if (std::ranges::find(seen, target.texture) == seen.end() &&
		    !SavesLayer(*target.source.overlay))
			continue;
		target.pOverlay->Prepare(
		    slot, *target.source.overlay, {target.source.width, target.source.height});
		target.drawn = target.source.revision;
		m_drawing.push_back(index);
	}
	return static_cast<std::uint32_t>(m_drawing.size());
}


void ScreenRenderer::Record(VkCommandBuffer commandBuffer, std::uint32_t slot) const
{
	for (const std::size_t index : m_drawing)
		RecordOne(commandBuffer, slot, m_targets[index]);
}


void ScreenRenderer::RecordOne(
    VkCommandBuffer commandBuffer, std::uint32_t slot, const Target &target) const
{
	const VkExtent2D extent{target.source.width, target.source.height};
	const std::uint32_t levels = Levels(target.source);
	const VkImage image = target.image.handle;

	// The frames before this one may still be sampling the image: they were submitted to this same
	// queue first, so waiting here on the fragment stage waits on their reads as well as on this
	// command buffer's, and one image is enough however many frames are in flight. What it held is let
	// go.
	RecordImageBarrier(
	    commandBuffer, image, {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1}, VK_IMAGE_LAYOUT_UNDEFINED,
	    VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
	    VK_ACCESS_2_NONE, VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
	    VK_ACCESS_2_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT);
	if (levels > 1)
		RecordImageBarrier(
		    commandBuffer, image, {VK_IMAGE_ASPECT_COLOR_BIT, 1, levels - 1, 0, 1},
		    VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
		    VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, VK_ACCESS_2_NONE, VK_PIPELINE_STAGE_2_BLIT_BIT,
		    VK_ACCESS_2_TRANSFER_WRITE_BIT);
	constexpr VkPipelineStageFlags2 kStencilStages =
	    VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT;
	RecordImageBarrier(
	    commandBuffer, target.stencil.handle, {VK_IMAGE_ASPECT_STENCIL_BIT, 0, 1, 0, 1},
	    VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_STENCIL_ATTACHMENT_OPTIMAL, kStencilStages,
	    VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT, kStencilStages,
	    VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_READ_BIT | VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT);

	if (target.pOverlay->Layered(slot))
		target.pOverlay->BeginBase(commandBuffer, target.stencilView, extent);
	else
	{
		VkRenderingAttachmentInfo color{};
		color.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO;
		color.imageView = target.firstLevel;
		color.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
		color.loadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
		color.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
		VkRenderingAttachmentInfo stencil{};
		stencil.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO;
		stencil.imageView = target.stencilView;
		stencil.imageLayout = VK_IMAGE_LAYOUT_STENCIL_ATTACHMENT_OPTIMAL;
		stencil.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
		stencil.storeOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
		VkRenderingInfo rendering{};
		rendering.sType = VK_STRUCTURE_TYPE_RENDERING_INFO;
		rendering.renderArea = {{0, 0}, extent};
		rendering.layerCount = 1;
		rendering.colorAttachmentCount = 1;
		rendering.pColorAttachments = &color;
		rendering.pStencilAttachment = &stencil;
		vkCmdBeginRendering(commandBuffer, &rendering);
	}
	const VkViewport viewport{
	    0.0f, 0.0f, static_cast<float>(extent.width), static_cast<float>(extent.height), 0.0f, 1.0f};
	const VkRect2D whole{{0, 0}, extent};
	vkCmdSetViewport(commandBuffer, 0, 1, &viewport);
	vkCmdSetScissor(commandBuffer, 0, 1, &whole);

	// Black under what the overlay draws, into its base where it has layers, which begins undefined.
	const VkClearAttachment black{
	    VK_IMAGE_ASPECT_COLOR_BIT, 0, {.color = {.float32 = {0.0f, 0.0f, 0.0f, 1.0f}}}};
	const VkClearRect everywhere{whole, 0, 1};
	vkCmdClearAttachments(commandBuffer, 1, &black, 1, &everywhere);
	target.pOverlay->Record(commandBuffer, slot, extent, target.firstLevel, target.stencilView);
	vkCmdEndRendering(commandBuffer);
	RecordLevels(commandBuffer, image, extent, levels);
}
} // namespace Jettison::Render
