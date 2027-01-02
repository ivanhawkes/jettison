#include "vulkan/ScreenRenderer.h"

#include <algorithm>
#include <bit>
#include <cstring>
#include <exception>
#include <format>
#include <stdexcept>
#include <string>
#include <utility>

#include <jettison/core/Assert.h>
#include <jettison/core/Log.h>
#include <jettison/render/Overlay.h>

#include "RenderLog.h"
#include "vulkan/MaterialCache.h"
#include "vulkan/OverlayRenderer.h"
#include "vulkan/PassBarriers.h"
#include "vulkan/PipelineCache.h"

namespace Jettison::Render
{
namespace
{
// Encoded, so a document's colours keep the steps they were chosen in and a sample reads light. The
// specification requires every device to draw and blend into it, sample it linearly and blit it
// linearly ("Required Format Support", its table of 4-byte formats, read 2026-12-13).
constexpr VkFormat kScreenFormat = ScreenRenderer::kFormat;
constexpr std::uint64_t kScreenTexelBytes = 4;
constexpr VkImageAspectFlags kDepthStencil = VK_IMAGE_ASPECT_DEPTH_BIT | VK_IMAGE_ASPECT_STENCIL_BIT;

// A picture's luma and two colour differences, each an image of its own, which the specification
// requires every device to copy into, sample and filter linearly in this format.
constexpr std::uint32_t kPlanes = 3;
constexpr VkFormat kPlaneFormat = VK_FORMAT_R8_UNORM;

// The luma's weights of red and blue, by which the colour differences were made: ITU-R BT.709's and
// BT.601's (Recommendations BT.709-6, item 3.2, and BT.601-7, item 2.5.1).
constexpr float kBt709Red = 0.2126f;
constexpr float kBt709Blue = 0.0722f;
constexpr float kBt601Red = 0.299f;
constexpr float kBt601Blue = 0.114f;

// 8-bit studio range: luma from 16 over 219 steps, colour differences about 128 over 224.
constexpr float kByteSteps = 255.0f;
constexpr float kStudioBlack = 16.0f;
constexpr float kStudioLumaSteps = 219.0f;
constexpr float kStudioColourSteps = 224.0f;
constexpr float kColourZero = 128.0f;


VkExtent2D PlaneExtent(std::uint32_t width, std::uint32_t height, std::uint32_t plane)
{
	return plane == 0 ? VkExtent2D{width, height} : VkExtent2D{(width + 1) / 2, (height + 1) / 2};
}


VkDeviceSize PlaneBytes(VkExtent2D extent)
{
	return VkDeviceSize{extent.width} * extent.height;
}


std::uint32_t Levels(const ScreenSource &source)
{
	return static_cast<std::uint32_t>(std::bit_width(std::max(source.width, source.height)));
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


glm::mat4 PictureToRgb(ColourMatrix matrix, bool fullRange)
{
	const float red = matrix == ColourMatrix::Bt709 ? kBt709Red : kBt601Red;
	const float blue = matrix == ColourMatrix::Bt709 ? kBt709Blue : kBt601Blue;
	const float green = 1.0f - red - blue;

	// Y' = lumaScale * y + lumaOffset; each difference = colourScale * sampled + colourOffset.
	const float lumaScale = fullRange ? 1.0f : kByteSteps / kStudioLumaSteps;
	const float lumaOffset = fullRange ? 0.0f : -kStudioBlack / kStudioLumaSteps;
	const float colourScale = fullRange ? 1.0f : kByteSteps / kStudioColourSteps;
	const float colourOffset = -kColourZero / (fullRange ? kByteSteps : kStudioColourSteps);

	// R = Y' + redFromCr Pr, B = Y' + blueFromCb Pb, and G what keeps the luma.
	const float redFromCr = 2.0f * (1.0f - red);
	const float blueFromCb = 2.0f * (1.0f - blue);
	const float greenFromCb = blueFromCb * blue / green;
	const float greenFromCr = redFromCr * red / green;

	glm::mat4 toRgb{0.0f};
	toRgb[0] = {lumaScale, lumaScale, lumaScale, 0.0f};
	toRgb[1] = {0.0f, -greenFromCb * colourScale, blueFromCb * colourScale, 0.0f};
	toRgb[2] = {redFromCr * colourScale, -greenFromCr * colourScale, 0.0f, 0.0f};
	toRgb[3] = {
	    lumaOffset + redFromCr * colourOffset, lumaOffset - (greenFromCb + greenFromCr) * colourOffset,
	    lumaOffset + blueFromCb * colourOffset, 1.0f};
	return toRgb;
}


glm::vec4 FitPicture(VkExtent2D screen, std::uint32_t width, std::uint32_t height)
{
	const glm::vec2 size{screen.width, screen.height};
	const glm::vec2 picture{width, height};
	const glm::vec2 fitted = picture * std::min(size.x / picture.x, size.y / picture.y);
	const glm::vec2 corner = (size - fitted) * 0.5f;
	return {corner, fitted};
}

struct ScreenRenderer::PicturePrograms
{
	Owned<VkDescriptorSetLayout> setLayout;
	Owned<VkPipelineLayout> layout;

	// Linear, so a picture scaled to its screen is filtered; clamped, so an edge reads none of the
	// opposite one.
	Owned<VkSampler> sampler;
	PipelineRef pipeline;
};

struct ScreenRenderer::Planes
{
	std::uint32_t width{0};
	std::uint32_t height{0};
	std::array<Image, kPlanes> images{};
	std::array<Owned<VkImageView>, kPlanes> views;
	Owned<VkDescriptorPool> pool;
	VkDescriptorSet set{VK_NULL_HANDLE};

	// Each frame slot's copy of its picture, the planes one after another with no gaps between rows,
	// written as Prepare finds it and copied into the images as the slot's commands run.
	std::vector<Buffer> staging;
};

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

	// Made with its first picture, and again when one is another size.
	std::unique_ptr<Planes> pPlanes;

	// Whether the frame drawing it again has its picture in the slot's staging.
	bool pictureCopied{false};

	// Whether a view of the scene draws onto it, and the frame one last did.
	bool viewed{false};
	std::optional<std::uint64_t> viewDrawn;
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
      m_framesInFlight{framesInFlight},
      m_pPrograms{std::make_shared<OverlayPrograms>(
          *m_pDeviceContext, m_pipelines, kScreenFormat, m_pDeviceContext->Paths().uiStencil,
          m_pDeviceContext->Paths().uiSamples)}
{
	MakePicturePrograms();
}


void ScreenRenderer::MakePicturePrograms()
{
	const VkDevice device = m_pDeviceContext->GetLogicalDevice();
	auto pPrograms = std::make_unique<PicturePrograms>();
	const VkDescriptorSetLayoutBinding binding{
	    0, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, kPlanes, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr};
	VkDescriptorSetLayoutCreateInfo setInfo{};
	setInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
	setInfo.bindingCount = 1;
	setInfo.pBindings = &binding;
	VkDescriptorSetLayout setLayout = VK_NULL_HANDLE;
	if (vkCreateDescriptorSetLayout(device, &setInfo, nullptr, &setLayout) != VK_SUCCESS)
		throw std::runtime_error("failed to create the pictures' set layout");
	pPrograms->setLayout = {device, setLayout};

	const VkPushConstantRange range{VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(glm::mat4)};
	VkPipelineLayoutCreateInfo layoutInfo{};
	layoutInfo.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
	layoutInfo.setLayoutCount = 1;
	layoutInfo.pSetLayouts = pPrograms->setLayout.Address();
	layoutInfo.pushConstantRangeCount = 1;
	layoutInfo.pPushConstantRanges = &range;
	VkPipelineLayout layout = VK_NULL_HANDLE;
	if (vkCreatePipelineLayout(device, &layoutInfo, nullptr, &layout) != VK_SUCCESS)
		throw std::runtime_error("failed to create the pictures' pipeline layout");
	pPrograms->layout = {device, layout};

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
		throw std::runtime_error("failed to create the pictures' sampler");
	pPrograms->sampler = {device, sampler};
	m_pDeviceContext->SetDebugName(pPrograms->sampler, "screen-picture-sampler");

	RenderState state;
	state.vertices = VertexLayout::None;
	state.cullMode = VK_CULL_MODE_NONE;
	state.depthTest = false;
	state.depthWrite = false;
	state.colorFormat = kScreenFormat;
	state.stencilFormat = m_pDeviceContext->Paths().uiStencil;
	pPrograms->pipeline = m_pipelines.Ask({"screen_picture", state, pPrograms->layout});
	m_pPictures = std::move(pPrograms);
}


ScreenRenderer::~ScreenRenderer() = default;


void ScreenRenderer::Follow(std::span<const ScreenSource> sources, std::uint64_t frameNumber)
{
	m_drawing.clear();
	m_frameNumber = frameNumber;
	std::erase_if(
	    m_retired,
	    [&](const Retired &retired) { return retired.frame + m_framesInFlight <= frameNumber; });
	std::erase_if(
	    m_retiredPlanes,
	    [&](const auto &retired) { return retired.first + m_framesInFlight <= frameNumber; });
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
		const std::uint32_t levels = Levels(source);
		target.image = m_pDeviceContext->CreateImage(
		    source.width, source.height, levels, kScreenFormat, VK_IMAGE_TILING_OPTIMAL,
		    VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT |
		        VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT,
		    name);
		target.view = m_pDeviceContext->CreateImageView(
		    target.image.handle, kScreenFormat, VK_IMAGE_ASPECT_COLOR_BIT, levels);
		target.firstLevel = m_pDeviceContext->CreateImageView(
		    target.image.handle, kScreenFormat, VK_IMAGE_ASPECT_COLOR_BIT, 1);
		target.stencil = m_pDeviceContext->CreateImage(
		    source.width, source.height, 1, stencilFormat, VK_IMAGE_TILING_OPTIMAL,
		    VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT, name + "-stencil");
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


VkImageView ScreenRenderer::View(Scene::ScreenHandle screen) const
{
	const auto found =
	    std::ranges::find(m_targets, screen, [](const Target &target) { return target.source.screen; });
	return found != m_targets.end() && found->texture != kNoTexture ? VkImageView{found->view}
	                                                                : VkImageView{VK_NULL_HANDLE};
}


void ScreenRenderer::SetViews(std::span<const Scene::ScreenHandle> screens)
{
	for (Target &target : m_targets)
		if (const bool viewed = std::ranges::find(screens, target.source.screen) != screens.end();
		    std::exchange(target.viewed, viewed) && !viewed)
			target.drawn.reset();
}


void ScreenRenderer::PrepareView(std::uint32_t slot, Scene::ScreenHandle screen)
{
	Target &target =
	    *std::ranges::find(m_targets, screen, [](const Target &each) { return each.source.screen; });
	static const Overlay kNoOverlay;
	target.pOverlay->Prepare(
	    slot, target.source.overlay != nullptr ? *target.source.overlay : kNoOverlay,
	    {target.source.width, target.source.height});
	target.drawn = target.source.revision;
	target.viewDrawn = m_frameNumber;
}


std::uint32_t ScreenRenderer::Prepare(std::uint32_t slot, std::span<const std::uint32_t> seen)
{
	m_seen.clear();
	for (std::size_t index = 0; index < m_targets.size(); ++index)
	{
		Target &target = m_targets[index];
		const bool inView =
		    target.texture != kNoTexture && std::ranges::find(seen, target.texture) != seen.end();
		if (inView)
			m_seen.push_back(target.source.screen);
		if (target.texture == kNoTexture || target.drawn == target.source.revision ||
		    (target.viewed && target.drawn))
			continue;
		// A screen with only a picture is drawn over no overlay, which draws nothing.
		static const Overlay kNoOverlay;
		const Overlay &overlay = target.source.overlay != nullptr ? *target.source.overlay : kNoOverlay;
		if (!inView && !SavesLayer(overlay))
			continue;
		target.pictureCopied = false;
		if (target.source.picture != nullptr)
		{
			try
			{
				PreparePicture(slot, target);
			}
			catch (const std::exception &error)
			{
				Core::Log(
				    Core::Severity::Warning, kRender, "screen {} shows no picture: {}",
				    target.source.screen.index, error.what());
			}
		}
		target.pOverlay->Prepare(slot, overlay, {target.source.width, target.source.height});
		target.drawn = target.source.revision;
		m_drawing.push_back(index);
	}
	return static_cast<std::uint32_t>(m_drawing.size());
}


bool ScreenRenderer::Draws(std::uint32_t element) const
{
	// A view's picture is drawn after what samples it, so it shows from the next frame.
	return std::ranges::any_of(
	           m_drawing, [&](std::size_t index) { return m_targets[index].texture == element; }) ||
	       std::ranges::any_of(
	           m_targets,
	           [&](const Target &target)
	           {
		           return target.texture == element && target.viewDrawn &&
		                  *target.viewDrawn + 1 == m_frameNumber;
	           });
}


void ScreenRenderer::PreparePicture(std::uint32_t slot, Target &target)
{
	const Picture &picture = *target.source.picture;
	if (picture.width == 0 || picture.height == 0 || picture.width > kMaxScreenSize ||
	    picture.height > kMaxScreenSize)
		throw std::runtime_error(
		    std::format(
		        "a picture of {} x {} pixels is not within 1 to {} a side", picture.width,
		        picture.height, kMaxScreenSize));
	if (!target.pPlanes || target.pPlanes->width != picture.width ||
	    target.pPlanes->height != picture.height)
	{
		if (target.pPlanes)
			m_retiredPlanes.emplace_back(m_frameNumber, std::move(target.pPlanes));
		target.pPlanes = MakePlanes(
		    picture.width, picture.height, std::format("screen-{}", target.source.screen.index));
	}

	m_rows.clear();
	for (std::uint32_t plane = 0; plane < kPlanes; ++plane)
	{
		const VkExtent2D extent = PlaneExtent(picture.width, picture.height, plane);
		JETTISON_ASSERT(picture.planes[plane] != nullptr && picture.strides[plane] >= extent.width);
		for (std::uint32_t row = 0; row < extent.height; ++row)
		{
			const auto *pRow = reinterpret_cast<const std::byte *>(
			    picture.planes[plane] + std::size_t{row} * picture.strides[plane]);
			m_rows.insert(m_rows.end(), pRow, pRow + extent.width);
		}
	}
	m_pDeviceContext->WriteBuffer(target.pPlanes->staging[slot], m_rows.data(), m_rows.size());
	target.pictureCopied = true;
}


std::unique_ptr<ScreenRenderer::Planes> ScreenRenderer::MakePlanes(
    std::uint32_t width, std::uint32_t height, const std::string &name)
{
	const VkDevice device = m_pDeviceContext->GetLogicalDevice();
	auto pPlanes = std::make_unique<Planes>();
	pPlanes->width = width;
	pPlanes->height = height;
	VkDeviceSize bytes = 0;
	std::array<VkDescriptorImageInfo, kPlanes> infos{};
	for (std::uint32_t plane = 0; plane < kPlanes; ++plane)
	{
		const VkExtent2D extent = PlaneExtent(width, height, plane);
		pPlanes->images[plane] = m_pDeviceContext->CreateImage(
		    extent.width, extent.height, 1, kPlaneFormat, VK_IMAGE_TILING_OPTIMAL,
		    VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT,
		    std::format("{}-plane-{}", name, plane));
		pPlanes->views[plane] = m_pDeviceContext->CreateImageView(
		    pPlanes->images[plane].handle, kPlaneFormat, VK_IMAGE_ASPECT_COLOR_BIT, 1);
		infos[plane] = {
		    m_pPictures->sampler, pPlanes->views[plane], VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
		bytes += PlaneBytes(extent);
	}

	const VkDescriptorPoolSize poolSize{VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, kPlanes};
	VkDescriptorPoolCreateInfo poolInfo{};
	poolInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
	poolInfo.maxSets = 1;
	poolInfo.poolSizeCount = 1;
	poolInfo.pPoolSizes = &poolSize;
	VkDescriptorPool pool = VK_NULL_HANDLE;
	if (vkCreateDescriptorPool(device, &poolInfo, nullptr, &pool) != VK_SUCCESS)
		throw std::runtime_error("failed to create a picture's descriptor pool");
	pPlanes->pool = {device, pool};
	VkDescriptorSetAllocateInfo allocInfo{};
	allocInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
	allocInfo.descriptorPool = pPlanes->pool;
	allocInfo.descriptorSetCount = 1;
	allocInfo.pSetLayouts = m_pPictures->setLayout.Address();
	if (vkAllocateDescriptorSets(device, &allocInfo, &pPlanes->set) != VK_SUCCESS)
		throw std::runtime_error("failed to allocate a picture's set");
	VkWriteDescriptorSet write{};
	write.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
	write.dstSet = pPlanes->set;
	write.descriptorCount = kPlanes;
	write.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
	write.pImageInfo = infos.data();
	vkUpdateDescriptorSets(device, 1, &write, 0, nullptr);

	for (std::uint32_t slot = 0; slot < m_framesInFlight; ++slot)
		pPlanes->staging.push_back(m_pDeviceContext->CreateBuffer(
		    bytes, VK_BUFFER_USAGE_TRANSFER_SRC_BIT, MemoryUse::Upload,
		    std::format("{}-picture-{}", name, slot)));
	return pPlanes;
}


void ScreenRenderer::DrawAgain()
{
	for (Target &target : m_targets)
		target.drawn.reset();
}


void ScreenRenderer::Record(VkCommandBuffer commandBuffer, std::uint32_t slot) const
{
	for (const std::size_t index : m_drawing)
		RecordOne(commandBuffer, slot, m_targets[index]);
}


void ScreenRenderer::RecordView(
    VkCommandBuffer commandBuffer, std::uint32_t slot, Scene::ScreenHandle screen,
    const std::function<void()> &under) const
{
	RecordOne(
	    commandBuffer, slot,
	    *std::ranges::find(
	        m_targets, screen, [](const Target &target) { return target.source.screen; }),
	    under);
}


void ScreenRenderer::RecordOne(
    VkCommandBuffer commandBuffer, std::uint32_t slot, const Target &target,
    const std::function<void()> &under) const
{
	const VkExtent2D extent{target.source.width, target.source.height};
	const std::uint32_t levels = Levels(target.source);
	const VkImage image = target.image.handle;
	if (!under && target.pictureCopied)
		RecordUpload(commandBuffer, slot, *target.pPlanes);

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

	if (target.pOverlay->DrawnApart(slot))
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
	if (under)
		under();
	else if (target.pictureCopied)
	{
		RecordPicture(commandBuffer, target, extent);
		vkCmdSetViewport(commandBuffer, 0, 1, &viewport);
	}
	target.pOverlay->Record(commandBuffer, slot, extent, target.firstLevel, target.stencilView);
	vkCmdEndRendering(commandBuffer);
	RecordLevels(commandBuffer, image, extent, levels);
}


void ScreenRenderer::RecordUpload(
    VkCommandBuffer commandBuffer, std::uint32_t slot, const Planes &planes) const
{
	// The frames before may still be sampling the planes; they were submitted to this queue first, so
	// waiting on the fragment stage waits on them, as the screen's image does.
	for (const Image &image : planes.images)
		RecordImageBarrier(
		    commandBuffer, image.handle, {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1},
		    VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
		    VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, VK_ACCESS_2_NONE, VK_PIPELINE_STAGE_2_COPY_BIT,
		    VK_ACCESS_2_TRANSFER_WRITE_BIT);
	VkDeviceSize offset = 0;
	for (std::uint32_t plane = 0; plane < kPlanes; ++plane)
	{
		const VkExtent2D extent = PlaneExtent(planes.width, planes.height, plane);
		VkBufferImageCopy region{};
		region.bufferOffset = offset;
		region.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
		region.imageExtent = {extent.width, extent.height, 1};
		vkCmdCopyBufferToImage(
		    commandBuffer, planes.staging[slot].handle, planes.images[plane].handle,
		    VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region);
		offset += PlaneBytes(extent);
	}
	for (const Image &image : planes.images)
		RecordImageBarrier(
		    commandBuffer, image.handle, {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1},
		    VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
		    VK_PIPELINE_STAGE_2_COPY_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT,
		    VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);
}


void ScreenRenderer::RecordPicture(
    VkCommandBuffer commandBuffer, const Target &target, VkExtent2D extent) const
{
	const Picture &picture = *target.source.picture;
	const glm::vec4 fitted = FitPicture(extent, picture.width, picture.height);
	const VkViewport viewport{fitted.x, fitted.y, fitted.z, fitted.w, 0.0f, 1.0f};
	vkCmdSetViewport(commandBuffer, 0, 1, &viewport);
	vkCmdBindPipeline(commandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS, m_pPictures->pipeline);
	vkCmdBindDescriptorSets(
	    commandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS, m_pPictures->layout, 0, 1, &target.pPlanes->set,
	    0, nullptr);
	const glm::mat4 toRgb = PictureToRgb(picture.matrix, picture.fullRange);
	vkCmdPushConstants(
	    commandBuffer, m_pPictures->layout, VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(toRgb), &toRgb);
	vkCmdDraw(commandBuffer, 3, 1, 0, 0);
}
} // namespace Jettison::Render
