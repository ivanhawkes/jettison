#include "vulkan/OverlayRenderer.h"

#include <algorithm>
#include <cstddef>
#include <cstring>
#include <format>
#include <limits>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <utility>

#include "vulkan/PipelineCache.h"
#include "vulkan/TextureUpload.h"

namespace Jettison::Render
{
namespace
{
// The overlay program's push constants: overlay.glsl's OverlayDraw, for both stages.
struct OverlayPushConstants
{
	glm::mat4 transform{1.0f};
	glm::vec2 translation{0.0f};
	std::uint32_t decodeSrgb{0};
	std::uint32_t gradientShape{0};
	glm::vec2 gradientPoint{0.0f};
	glm::vec2 gradientVector{0.0f};
	std::uint32_t firstStop{0};
	std::uint32_t stopCount{0};
	std::uint32_t repeating{0};
	std::uint32_t savedLayer{0};
};
static_assert(sizeof(OverlayPushConstants) == 112);
static_assert(offsetof(OverlayPushConstants, translation) == 64);
static_assert(offsetof(OverlayPushConstants, decodeSrgb) == 72);
static_assert(offsetof(OverlayPushConstants, gradientShape) == 76);
static_assert(offsetof(OverlayPushConstants, gradientPoint) == 80);
static_assert(offsetof(OverlayPushConstants, gradientVector) == 88);
static_assert(offsetof(OverlayPushConstants, firstStop) == 96);
static_assert(offsetof(OverlayPushConstants, stopCount) == 100);
static_assert(offsetof(OverlayPushConstants, repeating) == 104);
static_assert(offsetof(OverlayPushConstants, savedLayer) == 108);

// A gradient's stop: overlay.frag's GradientStop, std430.
struct GpuGradientStop
{
	glm::vec4 color{0.0f};
	glm::vec4 position{0.0f};
};
static_assert(sizeof(GpuGradientStop) == 32);
static_assert(offsetof(GpuGradientStop, position) == 16);

// What one step of a composite does: overlay_filter.frag's steps.
enum class FilterStep : std::uint32_t
{
	Copy,
	Opacity,
	ColourMatrix,
	Blur,
	Shadow,
	Mask,
};

// overlay_filter.frag's FilterStep.
struct FilterPushConstants
{
	glm::mat4 matrix{1.0f};
	glm::vec4 color{0.0f};
	glm::vec4 region{0.0f};
	glm::vec2 offset{0.0f};
	float amount{0.0f};
	FilterStep step{FilterStep::Copy};
	std::uint32_t decodeSrgb{0};
};
static_assert(sizeof(FilterPushConstants) == 116);
static_assert(offsetof(FilterPushConstants, color) == 64);
static_assert(offsetof(FilterPushConstants, region) == 80);
static_assert(offsetof(FilterPushConstants, offset) == 96);
static_assert(offsetof(FilterPushConstants, amount) == 104);
static_assert(offsetof(FilterPushConstants, step) == 108);
static_assert(offsetof(FilterPushConstants, decodeSrgb) == 112);

// Every bit of the clip mask's stencil, which the mask's draws write.
constexpr std::uint8_t kAllStencilBits = 0xff;

// Textures the overlay holds at once: a font's atlas per face and size, the images its documents
// show, and the layers they save, a box shadow each. The market screen holds three.
constexpr std::uint32_t kMaxTextures = 512;

// The targets of a frame drawn apart that are textures, beside its layers: the base, a composite's
// three and the mask.
constexpr std::uint32_t kFixedTargets = 5;

// What every target of one sample is: drawn into, read by a filter step, and copied both ways.
constexpr VkImageUsageFlags kTargetUsage =
    VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT |
    VK_IMAGE_USAGE_TRANSFER_DST_BIT;

// Everything a frame drawn apart does to its targets and the stencil, each rendering and copy waiting
// on those before: drawing, clearing, testing, sampling, resolving and copying.
constexpr VkPipelineStageFlags2 kLayerStages =
    VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT | VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT |
    VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT |
    VK_PIPELINE_STAGE_2_COPY_BIT | VK_PIPELINE_STAGE_2_RESOLVE_BIT;
constexpr VkAccessFlags2 kLayerWrites = VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT |
                                        VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT |
                                        VK_ACCESS_2_TRANSFER_WRITE_BIT;
constexpr VkAccessFlags2 kLayerAccesses =
    kLayerWrites | VK_ACCESS_2_SHADER_SAMPLED_READ_BIT | VK_ACCESS_2_COLOR_ATTACHMENT_READ_BIT |
    VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_READ_BIT | VK_ACCESS_2_TRANSFER_READ_BIT;

// The byte a colour channel is full at.
constexpr float kFullChannel = std::numeric_limits<std::uint8_t>::max();


// From the frame's pixels, y down, to Vulkan's clip space, which is y down too. Depth is RmlUi's
// range for a transformed element (+-10,000 pixels) into zero to one; nothing tests it.
glm::mat4 PixelProjection(VkExtent2D extent)
{
	glm::mat4 projection{1.0f};
	projection[0][0] = 2.0f / static_cast<float>(extent.width);
	projection[1][1] = 2.0f / static_cast<float>(extent.height);
	projection[2][2] = 1.0f / 20000.0f;
	projection[3] = {-1.0f, -1.0f, 0.5f, 1.0f};
	return projection;
}


// The scissor clamped to the frame, which Vulkan's scissor and copies must lie within; the whole
// frame for none.
VkRect2D Clamped(const std::optional<OverlayRect> &scissor, VkExtent2D extent)
{
	if (!scissor)
		return {{0, 0}, extent};
	const std::int32_t left = std::clamp(scissor->x, 0, static_cast<std::int32_t>(extent.width));
	const std::int32_t top = std::clamp(scissor->y, 0, static_cast<std::int32_t>(extent.height));
	const std::int32_t right =
	    std::clamp(scissor->x + scissor->width, left, static_cast<std::int32_t>(extent.width));
	const std::int32_t bottom =
	    std::clamp(scissor->y + scissor->height, top, static_cast<std::int32_t>(extent.height));
	return {
	    {left, top},
	    {static_cast<std::uint32_t>(right - left), static_cast<std::uint32_t>(bottom - top)}};
}


bool Empty(const VkRect2D &rect)
{
	return rect.extent.width == 0 || rect.extent.height == 0;
}


glm::vec4 ToColour(const std::array<std::uint8_t, 4> &bytes)
{
	return glm::vec4{bytes[0], bytes[1], bytes[2], bytes[3]} / kFullChannel;
}


void LayerBarrier(VkCommandBuffer commandBuffer)
{
	VkMemoryBarrier2 barrier{};
	barrier.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER_2;
	barrier.srcStageMask = kLayerStages;
	barrier.srcAccessMask = kLayerWrites;
	barrier.dstStageMask = kLayerStages;
	barrier.dstAccessMask = kLayerAccesses;
	VkDependencyInfo dependency{};
	dependency.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO;
	dependency.memoryBarrierCount = 1;
	dependency.pMemoryBarriers = &barrier;
	vkCmdPipelineBarrier2(commandBuffer, &dependency);
}


// An image's first use, in the layout it then keeps: what it held does not matter.
VkImageMemoryBarrier2 FirstBarrier(VkImage image, VkImageAspectFlags aspect, VkImageLayout layout)
{
	VkImageMemoryBarrier2 barrier{};
	barrier.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2;
	barrier.dstStageMask = kLayerStages;
	barrier.dstAccessMask = kLayerAccesses;
	barrier.oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
	barrier.newLayout = layout;
	barrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
	barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
	barrier.image = image;
	barrier.subresourceRange = {aspect, 0, 1, 0, 1};
	return barrier;
}


// A rendering of one colour target, with the UI's stencil where one is given. As it ends, the mean of
// each pixel's samples goes to resolved, where that is given, a colour attachment of one sample.
void BeginRendering(
    VkCommandBuffer commandBuffer, VkImageView color, VkImageLayout colorLayout, VkImageView stencil,
    VkExtent2D extent, VkAttachmentLoadOp colorLoad, VkAttachmentLoadOp stencilLoad,
    VkAttachmentStoreOp stencilStore, VkImageView resolved = VK_NULL_HANDLE,
    VkAttachmentStoreOp colorStore = VK_ATTACHMENT_STORE_OP_STORE)
{
	VkRenderingAttachmentInfo colorAttachment{};
	colorAttachment.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO;
	colorAttachment.imageView = color;
	colorAttachment.imageLayout = colorLayout;
	colorAttachment.loadOp = colorLoad;
	colorAttachment.storeOp = colorStore;
	if (resolved != VK_NULL_HANDLE)
	{
		colorAttachment.resolveMode = VK_RESOLVE_MODE_AVERAGE_BIT;
		colorAttachment.resolveImageView = resolved;
		colorAttachment.resolveImageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
	}
	VkRenderingAttachmentInfo stencilAttachment{};
	stencilAttachment.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO;
	stencilAttachment.imageView = stencil;
	stencilAttachment.imageLayout = VK_IMAGE_LAYOUT_STENCIL_ATTACHMENT_OPTIMAL;
	stencilAttachment.loadOp = stencilLoad;
	stencilAttachment.storeOp = stencilStore;
	stencilAttachment.clearValue.depthStencil = {0.0f, 0};
	VkRenderingInfo rendering{};
	rendering.sType = VK_STRUCTURE_TYPE_RENDERING_INFO;
	rendering.renderArea = {{0, 0}, extent};
	rendering.layerCount = 1;
	rendering.colorAttachmentCount = 1;
	rendering.pColorAttachments = &colorAttachment;
	rendering.pStencilAttachment = stencil != VK_NULL_HANDLE ? &stencilAttachment : nullptr;
	vkCmdBeginRendering(commandBuffer, &rendering);
}


void CopyRegion(
    VkCommandBuffer commandBuffer, VkImage source, VkImage destination, const VkRect2D &region,
    VkOffset2D to)
{
	VkImageCopy copy{};
	copy.srcSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
	copy.srcOffset = {region.offset.x, region.offset.y, 0};
	copy.dstSubresource = copy.srcSubresource;
	copy.dstOffset = {to.x, to.y, 0};
	copy.extent = {region.extent.width, region.extent.height, 1};
	vkCmdCopyImage(
	    commandBuffer, source, VK_IMAGE_LAYOUT_GENERAL, destination, VK_IMAGE_LAYOUT_GENERAL, 1, &copy);
}


// As CopyRegion, from a source of several samples: the mean of each pixel's.
void ResolveRegion(
    VkCommandBuffer commandBuffer, VkImage source, VkImage destination, const VkRect2D &region,
    VkOffset2D to)
{
	VkImageResolve resolve{};
	resolve.srcSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
	resolve.srcOffset = {region.offset.x, region.offset.y, 0};
	resolve.dstSubresource = resolve.srcSubresource;
	resolve.dstOffset = {to.x, to.y, 0};
	resolve.extent = {region.extent.width, region.extent.height, 1};
	vkCmdResolveImage(
	    commandBuffer, source, VK_IMAGE_LAYOUT_GENERAL, destination, VK_IMAGE_LAYOUT_GENERAL, 1,
	    &resolve);
}
} // namespace


OverlayPrograms::OverlayPrograms(
    DeviceContext &deviceContext, PipelineCache &pipelines, VkFormat color, VkFormat stencil,
    VkSampleCountFlagBits samplesAPixel)
    : stencilFormat{stencil}, samples{samplesAPixel}
{
	const VkDevice device = deviceContext.GetLogicalDevice();
	const auto makeSetLayout = [&](VkDescriptorType type, const char *name)
	{
		const VkDescriptorSetLayoutBinding binding{0, type, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr};
		VkDescriptorSetLayoutCreateInfo setInfo{};
		setInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
		setInfo.bindingCount = 1;
		setInfo.pBindings = &binding;
		VkDescriptorSetLayout made = VK_NULL_HANDLE;
		if (vkCreateDescriptorSetLayout(device, &setInfo, nullptr, &made) != VK_SUCCESS)
			throw std::runtime_error(std::format("failed to create the overlay's {}", name));
		Owned<VkDescriptorSetLayout> owned{device, made};
		deviceContext.SetDebugName(owned, name);
		return owned;
	};
	setLayout = makeSetLayout(VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, "overlay-set-layout");
	stopsLayout = makeSetLayout(VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, "overlay-stops-layout");

	const auto makeLayout =
	    [&](std::span<const VkDescriptorSetLayout> sets, VkPushConstantRange range, const char *name)
	{
		VkPipelineLayoutCreateInfo layoutInfo{};
		layoutInfo.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
		layoutInfo.setLayoutCount = static_cast<std::uint32_t>(sets.size());
		layoutInfo.pSetLayouts = sets.data();
		layoutInfo.pushConstantRangeCount = 1;
		layoutInfo.pPushConstantRanges = &range;
		VkPipelineLayout made = VK_NULL_HANDLE;
		if (vkCreatePipelineLayout(device, &layoutInfo, nullptr, &made) != VK_SUCCESS)
			throw std::runtime_error(std::format("failed to create the overlay's {}", name));
		Owned<VkPipelineLayout> owned{device, made};
		deviceContext.SetDebugName(owned, name);
		return owned;
	};
	layout = makeLayout(
	    std::array<VkDescriptorSetLayout, 2>{setLayout, stopsLayout},
	    {VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(OverlayPushConstants)},
	    "overlay-pipeline-layout");

	// A filter step reads its source, and a mask step the mask too.
	filterLayout = makeLayout(
	    std::array<VkDescriptorSetLayout, 2>{setLayout, setLayout},
	    {VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(FilterPushConstants)}, "overlay-filter-layout");

	// Linear, so a texture drawn at a fractional offset or scaled by a transform is filtered as a
	// browser filters it; clamped, so a glyph at the edge of the atlas reads none of its neighbour.
	VkSamplerCreateInfo samplerInfo{};
	samplerInfo.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO;
	samplerInfo.magFilter = VK_FILTER_LINEAR;
	samplerInfo.minFilter = VK_FILTER_LINEAR;
	samplerInfo.mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST;
	samplerInfo.addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
	samplerInfo.addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
	samplerInfo.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
	samplerInfo.maxLod = 0.0f;
	VkSampler made = VK_NULL_HANDLE;
	if (vkCreateSampler(device, &samplerInfo, nullptr, &made) != VK_SUCCESS)
		throw std::runtime_error("failed to create the overlay's sampler");
	sampler = {device, made};
	deviceContext.SetDebugName(sampler, "overlay-sampler");
	SetColorFormat(pipelines, color);
}


void OverlayPrograms::SetColorFormat(PipelineCache &pipelines, VkFormat color)
{
	colorFormat = color;
	RenderState state;
	state.vertices = VertexLayout::Overlay;
	state.cullMode = VK_CULL_MODE_NONE;
	state.depthTest = false;
	state.depthWrite = false;
	state.blend = BlendMode::Premultiplied;
	state.colorFormat = colorFormat;
	state.stencilFormat = stencilFormat;
	state.samples = samples;
	pipeline = pipelines.Ask({"overlay", state, layout});
	gradientPipeline = pipelines.Ask({"overlay_gradient", state, layout});

	RenderState clipped = state;
	clipped.stencilTest = true;
	clipped.stencilCompare = VK_COMPARE_OP_EQUAL;
	clippedPipeline = pipelines.Ask({"overlay", clipped, layout});
	clippedGradientPipeline = pipelines.Ask({"overlay_gradient", clipped, layout});

	RenderState mask = state;
	mask.colorWrite = false;
	mask.stencilTest = true;
	mask.stencilCompare = VK_COMPARE_OP_ALWAYS;
	mask.stencilPass = VK_STENCIL_OP_REPLACE;
	mask.stencilWriteMask = kAllStencilBits;
	maskSetPipeline = pipelines.Ask({"overlay", mask, layout});

	// Only what holds the reference is raised, so triangles of one mask that overlap raise a pixel
	// once; clamped, so an Intersect past 255 deep leaves the deepest where it was.
	mask.stencilCompare = VK_COMPARE_OP_EQUAL;
	mask.stencilPass = VK_STENCIL_OP_INCREMENT_AND_CLAMP;
	maskIntersectPipeline = pipelines.Ask({"overlay", mask, layout});

	RenderState filter = state;
	filter.vertices = VertexLayout::None;
	filter.blend = BlendMode::Opaque;
	filter.stencilFormat = VK_FORMAT_UNDEFINED;
	filter.samples = VK_SAMPLE_COUNT_1_BIT;
	filterPipeline = pipelines.Ask({"overlay_filter", filter, filterLayout});
	filter.blend = BlendMode::Premultiplied;
	filterOverPipeline = pipelines.Ask({"overlay_filter", filter, filterLayout});
	filter.stencilFormat = stencilFormat;
	filter.samples = samples;
	for (const bool blended : {false, true})
		for (const bool clip : {false, true})
		{
			filter.blend = blended ? BlendMode::Premultiplied : BlendMode::Opaque;
			filter.stencilTest = clip;
			filter.stencilCompare = clip ? VK_COMPARE_OP_EQUAL : VK_COMPARE_OP_ALWAYS;
			compositePipelines[blended][clip] = pipelines.Ask({"overlay_filter", filter, filterLayout});
		}
}


OverlayRenderer::OverlayRenderer(
    std::shared_ptr<DeviceContext> pDeviceContext, std::shared_ptr<const OverlayPrograms> pPrograms,
    bool encodesSrgb, std::uint32_t framesInFlight)
    : m_pDeviceContext{std::move(pDeviceContext)}, m_pPrograms{std::move(pPrograms)},
      m_encodesSrgb{encodesSrgb}, m_framesInFlight{framesInFlight}
{
}


void OverlayRenderer::Init()
{
	const VkDevice device = m_pDeviceContext->GetLogicalDevice();

	// One set a texture, freed with it; one a layered frame's target; one a slot's gradient stops.
	const std::uint32_t imageSets = kMaxTextures + kMaxOverlayLayers + kFixedTargets;
	const std::array<VkDescriptorPoolSize, 2> poolSizes{{
	    {VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, imageSets},
	    {VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, m_framesInFlight},
	}};
	VkDescriptorPoolCreateInfo poolInfo{};
	poolInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
	poolInfo.flags = VK_DESCRIPTOR_POOL_CREATE_FREE_DESCRIPTOR_SET_BIT;
	poolInfo.maxSets = imageSets + m_framesInFlight;
	poolInfo.poolSizeCount = static_cast<std::uint32_t>(poolSizes.size());
	poolInfo.pPoolSizes = poolSizes.data();
	VkDescriptorPool pool = VK_NULL_HANDLE;
	if (vkCreateDescriptorPool(device, &poolInfo, nullptr, &pool) != VK_SUCCESS)
		throw std::runtime_error("failed to create the overlay's descriptor pool");
	m_pool = {device, pool};
	m_pDeviceContext->SetDebugName(m_pool, "overlay-descriptor-pool");

	m_white = Upload({1, 1, std::vector<std::byte>(4, std::byte{255})}, "overlay-white");
	m_slots.resize(m_framesInFlight);
	for (std::uint32_t index = 0; index < m_framesInFlight; ++index)
	{
		VkDescriptorSetAllocateInfo allocInfo{};
		allocInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
		allocInfo.descriptorPool = m_pool;
		allocInfo.descriptorSetCount = 1;
		allocInfo.pSetLayouts = m_pPrograms->stopsLayout.Address();
		VkDescriptorSet set = VK_NULL_HANDLE;
		if (vkAllocateDescriptorSets(device, &allocInfo, &set) != VK_SUCCESS)
			throw std::runtime_error("failed to allocate the overlay's gradient stops' set");
		m_slots[index].stopsSet = {{device, m_pool}, set};
		m_pDeviceContext->SetDebugName(
		    m_slots[index].stopsSet, "overlay-gradient-stops-" + std::to_string(index));
	}
}


void OverlayRenderer::Prepare(
    std::uint32_t slotIndex, const Overlay &overlay, VkExtent2D extent, const ScreenViews &screens)
{
	const auto viewOf = [&](const OverlayTexture &texture)
	{
		return screens && !texture.screen.IsNull() ? screens(texture.screen)
		                                           : VkImageView{VK_NULL_HANDLE};
	};

	// The slot's fence has been waited on: a texture retired that many frames ago is read by
	// nothing in flight.
	std::erase_if(m_retired, [](Retired &retired) { return retired.frames-- == 0; });
	for (auto it = m_textures.begin(); it != m_textures.end();)
	{
		// A screen's image goes as the screen does, and comes back another.
		const OverlayTexture *pHeld = overlay.FindTexture(it->first);
		if (pHeld != nullptr && it->second.shown == viewOf(*pHeld))
		{
			++it;
			continue;
		}
		m_retired.push_back({std::move(it->second), m_framesInFlight});
		it = m_textures.erase(it);
	}

	Slot &slot = m_slots.at(slotIndex);
	slot.draws.clear();
	slot.transforms = overlay.Transforms();
	slot.filters = overlay.Filters();
	slot.gradients = overlay.Gradients();
	slot.layered = false;
	std::vector<GpuGradientStop> stops;
	std::uint32_t layers = 0;
	std::uint32_t deepest = 0;
	for (const OverlayDraw &draw : overlay.Draws())
	{
		PreparedDraw prepared{draw, m_white.set};
		if (draw.operation == OverlayOperation::Draw && draw.gradient)
		{
			prepared.firstStop = static_cast<std::uint32_t>(stops.size());
			for (const OverlayGradientStop &stop : slot.gradients.at(*draw.gradient).stops)
				stops.push_back({ToColour(stop.color), glm::vec4{stop.position, 0.0f, 0.0f, 0.0f}});
		}
		else if (draw.operation == OverlayOperation::Draw && draw.texture != kNoOverlayTexture)
		{
			// A draw naming a texture the overlay does not hold draws nothing, as RmlUi draws an
			// image that failed to load; so does one naming a layer not saved yet.
			const OverlayTexture *texture = overlay.FindTexture(draw.texture);
			auto found = m_textures.find(draw.texture);
			if (found == m_textures.end())
			{
				const VkImageView shown =
				    texture != nullptr ? viewOf(*texture) : VkImageView{VK_NULL_HANDLE};
				if (shown != VK_NULL_HANDLE)
				{
					DeviceTexture screen;
					screen.shown = shown;
					screen.set = AllocateSet(
					    shown, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
					    "overlay-screen-" + std::to_string(draw.texture));
					found = m_textures.emplace(draw.texture, std::move(screen)).first;
				}
				else if (texture == nullptr || texture->texels.empty())
					continue;
				else
					found = m_textures
					            .emplace(
					                draw.texture,
					                Upload(*texture, "overlay-texture-" + std::to_string(draw.texture)))
					            .first;
			}
			prepared.set = found->second.set;
			prepared.screen = found->second.shown != VK_NULL_HANDLE;
			prepared.savedLayer = !prepared.screen && texture->texels.empty();
		}
		else if (draw.operation == OverlayOperation::PushLayer)
			deepest = std::max(deepest, ++layers);
		else if (draw.operation == OverlayOperation::PopLayer)
			layers -= layers > 0 ? 1 : 0;
		else if (draw.operation == OverlayOperation::SaveTexture)
		{
			auto found = m_textures.find(draw.texture);
			if (found == m_textures.end())
			{
				const OverlayTexture *texture = overlay.FindTexture(draw.texture);
				if (texture == nullptr)
					continue;
				found = m_textures
				            .emplace(
				                draw.texture,
				                MakeTarget(
				                    {texture->width, texture->height}, m_pPrograms->colorFormat,
				                    VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT,
				                    "overlay-layer-texture-" + std::to_string(draw.texture)))
				            .first;
			}
			prepared.saved = found->second.image.handle;
		}
		slot.layered = slot.layered || draw.operation != OverlayOperation::Draw;
		slot.draws.push_back(prepared);
	}
	slot.apart = slot.layered || (m_pPrograms->samples != VK_SAMPLE_COUNT_1_BIT && !slot.draws.empty());
	if (slot.apart)
		EnsureTargets(extent, slot.layered, deepest);
	if (slot.draws.empty())
		return;

	const VkDeviceSize vertexBytes = overlay.Vertices().size() * sizeof(OverlayVertex);
	const VkDeviceSize indexBytes = overlay.Indices().size() * sizeof(std::uint32_t);
	EnsureCapacity(slot.vertices, vertexBytes, VK_BUFFER_USAGE_VERTEX_BUFFER_BIT, "overlay-vertices");
	EnsureCapacity(slot.indices, indexBytes, VK_BUFFER_USAGE_INDEX_BUFFER_BIT, "overlay-indices");
	m_pDeviceContext->WriteBuffer(slot.vertices, overlay.Vertices().data(), vertexBytes);
	m_pDeviceContext->WriteBuffer(slot.indices, overlay.Indices().data(), indexBytes);
	if (stops.empty())
		return;

	// The slot's fence has been waited on, so nothing in flight reads its set.
	const VkDeviceSize stopBytes = stops.size() * sizeof(GpuGradientStop);
	EnsureCapacity(slot.stops, stopBytes, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, "overlay-gradient-stops");
	m_pDeviceContext->WriteBuffer(slot.stops, stops.data(), stopBytes);
	const VkDescriptorBufferInfo bufferInfo{slot.stops.handle, 0, VK_WHOLE_SIZE};
	VkWriteDescriptorSet write{};
	write.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
	write.dstSet = slot.stopsSet;
	write.descriptorCount = 1;
	write.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
	write.pBufferInfo = &bufferInfo;
	vkUpdateDescriptorSets(m_pDeviceContext->GetLogicalDevice(), 1, &write, 0, nullptr);
}


void OverlayRenderer::BeginBase(VkCommandBuffer commandBuffer, VkImageView stencil, VkExtent2D extent)
{
	// The memory barrier orders the targets' use here after the frames before, which may still be
	// running; an image made since the last frame drawn apart is moved into its layout.
	VkMemoryBarrier2 before{};
	before.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER_2;
	before.srcStageMask = kLayerStages;
	before.srcAccessMask = kLayerWrites;
	before.dstStageMask = kLayerStages;
	before.dstAccessMask = kLayerAccesses;
	VkDependencyInfo dependency{};
	dependency.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO;
	dependency.memoryBarrierCount = 1;
	dependency.pMemoryBarriers = &before;
	dependency.imageMemoryBarrierCount = static_cast<std::uint32_t>(m_fresh.size());
	dependency.pImageMemoryBarriers = m_fresh.data();
	vkCmdPipelineBarrier2(commandBuffer, &dependency);
	m_fresh.clear();

	// The scene's triangle covers every pixel, so what was there before does not matter.
	BeginRendering(
	    commandBuffer, m_targets.base.view, VK_IMAGE_LAYOUT_GENERAL, stencil, extent,
	    VK_ATTACHMENT_LOAD_OP_DONT_CARE, VK_ATTACHMENT_LOAD_OP_CLEAR, VK_ATTACHMENT_STORE_OP_STORE);
}


// The draw list of a frame drawn apart, recorded from inside the base's rendering: each draw into the
// top layer, each operation between renderings.
class OverlayRenderer::LayeredRecording
{
  public:
	LayeredRecording(
	    const OverlayRenderer &renderer, VkCommandBuffer commandBuffer, const Slot &slot,
	    VkExtent2D extent, VkImageView output, VkImageView stencil)
	    : m_renderer{renderer}, m_commandBuffer{commandBuffer}, m_slot{slot}, m_extent{extent},
	      m_output{output}, m_stencil{stencil},
	      m_smooth{renderer.m_pPrograms->samples != VK_SAMPLE_COUNT_1_BIT}
	{
	}

	void Run()
	{
		if (m_smooth)
			LayBase();

		const VkDeviceSize offset = 0;
		vkCmdBindVertexBuffers(m_commandBuffer, 0, 1, &m_slot.vertices.handle, &offset);
		vkCmdBindIndexBuffer(m_commandBuffer, m_slot.indices.handle, 0, VK_INDEX_TYPE_UINT32);
		for (const PreparedDraw &prepared : m_slot.draws)
		{
			const OverlayDraw &draw = prepared.draw;
			switch (draw.operation)
			{
				case OverlayOperation::Draw:
					Open(m_stack.back());
					m_renderer.RecordDraw(m_commandBuffer, m_slot, prepared, m_extent, m_bound);
					break;
				case OverlayOperation::PushLayer: Push(draw); break;
				case OverlayOperation::PopLayer:
					if (m_stack.size() > 1)
						m_stack.pop_back();
					break;
				case OverlayOperation::Composite: Composite(draw); break;
				case OverlayOperation::SaveTexture:
				{
					const VkRect2D region = Clamped(draw.scissor, m_extent);
					if (Empty(region) || prepared.saved == VK_NULL_HANDLE)
						break;
					Close();
					CopyLayer(
					    m_stack.back(), prepared.saved, region,
					    {region.offset.x - draw.scissor->x, region.offset.y - draw.scissor->y});
					LayerBarrier(m_commandBuffer);
					break;
				}
				case OverlayOperation::SaveMask:
					Close();
					CopyLayer(
					    m_stack.back(), m_renderer.m_targets.mask.image.handle, {{0, 0}, m_extent},
					    {0, 0});
					LayerBarrier(m_commandBuffer);
					break;
			}
		}
	}

	// What was drawn on in the output, in a rendering left open for the dev tools.
	void Finish()
	{
		Close();
		if (m_smooth && m_slot.layered)
		{
			// Nothing is drawn in it: it resolves as it ends.
			BeginRendering(
			    m_commandBuffer, Layer(0).view, VK_IMAGE_LAYOUT_GENERAL, VK_NULL_HANDLE, m_extent,
			    VK_ATTACHMENT_LOAD_OP_LOAD, VK_ATTACHMENT_LOAD_OP_DONT_CARE,
			    VK_ATTACHMENT_STORE_OP_DONT_CARE, m_output, VK_ATTACHMENT_STORE_OP_DONT_CARE);
			vkCmdEndRendering(m_commandBuffer);
			LayerBarrier(m_commandBuffer);
		}
		BeginRendering(
		    m_commandBuffer, m_output, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, m_stencil, m_extent,
		    m_smooth ? VK_ATTACHMENT_LOAD_OP_LOAD : VK_ATTACHMENT_LOAD_OP_DONT_CARE,
		    VK_ATTACHMENT_LOAD_OP_DONT_CARE, VK_ATTACHMENT_STORE_OP_DONT_CARE);
		if (!m_smooth)
			CopyBase();
	}

  private:
	const DeviceTexture &Layer(std::uint32_t layer) const
	{
		const Targets &targets = m_renderer.m_targets;
		return layer != 0 ? targets.layers.at(layer - 1) : m_smooth ? targets.smooth : targets.base;
	}

	void CopyLayer(
	    std::uint32_t layer, VkImage destination, const VkRect2D &region, VkOffset2D to) const
	{
		(m_smooth ? ResolveRegion
		          : CopyRegion)(m_commandBuffer, Layer(layer).image.handle, destination, region, to);
	}

	// The base over the whole of what is drawn on, inside a rendering of it.
	void CopyBase() const
	{
		Step(
		    m_renderer.m_pPrograms->compositePipelines[0][0], m_renderer.m_targets.base,
		    {{0, 0}, m_extent}, {});
	}

	// Ends the base's rendering, and begins that of the target of several samples with the base in each
	// of them. With no layers that is the only one there is, and it resolves as it ends.
	void LayBase()
	{
		vkCmdEndRendering(m_commandBuffer);
		LayerBarrier(m_commandBuffer);
		BeginRendering(
		    m_commandBuffer, Layer(0).view, VK_IMAGE_LAYOUT_GENERAL, m_renderer.m_targets.stencilView,
		    m_extent, VK_ATTACHMENT_LOAD_OP_DONT_CARE, VK_ATTACHMENT_LOAD_OP_CLEAR,
		    m_slot.layered ? VK_ATTACHMENT_STORE_OP_STORE : VK_ATTACHMENT_STORE_OP_DONT_CARE,
		    m_slot.layered ? VkImageView{VK_NULL_HANDLE} : m_output,
		    m_slot.layered ? VK_ATTACHMENT_STORE_OP_STORE : VK_ATTACHMENT_STORE_OP_DONT_CARE);
		CopyBase();
	}

	void Open(std::uint32_t layer)
	{
		if (m_open == layer)
			return;
		Close();
		BeginRendering(
		    m_commandBuffer, Layer(layer).view, VK_IMAGE_LAYOUT_GENERAL,
		    m_smooth ? VkImageView{m_renderer.m_targets.stencilView} : m_stencil, m_extent,
		    VK_ATTACHMENT_LOAD_OP_LOAD, VK_ATTACHMENT_LOAD_OP_LOAD, VK_ATTACHMENT_STORE_OP_STORE);
		m_open = layer;
	}

	void Close()
	{
		if (!m_open)
			return;
		vkCmdEndRendering(m_commandBuffer);
		LayerBarrier(m_commandBuffer);
		m_open.reset();
		m_bound = VK_NULL_HANDLE;
	}

	void Push(const OverlayDraw &draw)
	{
		m_stack.push_back(static_cast<std::uint32_t>(m_stack.size()));
		Open(m_stack.back());
		const VkRect2D region = Clamped(draw.scissor, m_extent);
		if (Empty(region))
			return;
		VkClearAttachment clear{};
		clear.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
		const VkClearRect rect{region, 0, 1};
		vkCmdClearAttachments(m_commandBuffer, 1, &clear, 1, &rect);
	}

	// The source within the scissor into the first of the composite's targets, through each filter,
	// and onto the destination: each step reads one target and writes another, so a source that is
	// its destination is read whole before it is written.
	void Composite(const OverlayDraw &draw)
	{
		const VkRect2D region = Clamped(draw.scissor, m_extent);
		if (Empty(region))
			return;
		Close();
		const auto &post = m_renderer.m_targets.post;
		CopyLayer(draw.source, post[0].image.handle, region, region.offset);
		LayerBarrier(m_commandBuffer);
		std::size_t primary = 0;
		std::size_t secondary = 1;
		const std::size_t tertiary = 2;
		const auto filtered =
		    [&](std::size_t from, std::size_t to, FilterPushConstants step, bool over = false)
		{
			BeginRendering(
			    m_commandBuffer, post[to].view, VK_IMAGE_LAYOUT_GENERAL, VK_NULL_HANDLE, m_extent,
			    VK_ATTACHMENT_LOAD_OP_LOAD, VK_ATTACHMENT_LOAD_OP_DONT_CARE,
			    VK_ATTACHMENT_STORE_OP_DONT_CARE);
			Step(
			    over ? m_renderer.m_pPrograms->filterOverPipeline
			         : m_renderer.m_pPrograms->filterPipeline,
			    post[from], region, step);
			vkCmdEndRendering(m_commandBuffer);
			LayerBarrier(m_commandBuffer);
		};
		for (std::uint32_t index = 0; index < draw.filterCount; ++index)
		{
			const OverlayFilter &filter = m_slot.filters.at(draw.firstFilter + index);
			switch (filter.kind)
			{
				case OverlayFilterKind::Opacity:
					filtered(
					    primary, secondary, {.amount = filter.amount, .step = FilterStep::Opacity});
					std::swap(primary, secondary);
					break;
				case OverlayFilterKind::ColourMatrix:
					filtered(
					    primary, secondary,
					    {.matrix = filter.matrix, .step = FilterStep::ColourMatrix});
					std::swap(primary, secondary);
					break;
				case OverlayFilterKind::Blur:
					// Separable: across, then down, back where it began.
					filtered(
					    primary, secondary,
					    {.offset = {1.0f, 0.0f}, .amount = filter.amount, .step = FilterStep::Blur});
					filtered(
					    secondary, primary,
					    {.offset = {0.0f, 1.0f}, .amount = filter.amount, .step = FilterStep::Blur});
					break;
				case OverlayFilterKind::DropShadow:
					filtered(
					    primary, secondary,
					    {.color = ToColour(filter.color),
					     .offset = filter.offset,
					     .step = FilterStep::Shadow});
					if (filter.amount > 0.0f)
					{
						filtered(
						    secondary, tertiary,
						    {.offset = {1.0f, 0.0f},
						     .amount = filter.amount,
						     .step = FilterStep::Blur});
						filtered(
						    tertiary, secondary,
						    {.offset = {0.0f, 1.0f},
						     .amount = filter.amount,
						     .step = FilterStep::Blur});
					}
					filtered(primary, secondary, {.step = FilterStep::Copy}, true);
					std::swap(primary, secondary);
					break;
				case OverlayFilterKind::MaskImage:
					filtered(primary, secondary, {.step = FilterStep::Mask});
					std::swap(primary, secondary);
					break;
			}
		}
		Open(draw.destination);
		const bool clipped = draw.mask == OverlayMask::Clipped;
		if (clipped)
			vkCmdSetStencilReference(
			    m_commandBuffer, VK_STENCIL_FACE_FRONT_AND_BACK, draw.maskReference);
		Step(
		    m_renderer.m_pPrograms->compositePipelines[draw.replace ? 0 : 1][clipped ? 1 : 0],
		    post[primary], region, {});
		m_bound = VK_NULL_HANDLE;
	}

	// A full-screen triangle of the filter program within the region, reading source, inside a
	// rendering.
	void Step(
	    VkPipeline pipeline, const DeviceTexture &source, const VkRect2D &region,
	    FilterPushConstants step) const
	{
		vkCmdSetScissor(m_commandBuffer, 0, 1, &region);
		vkCmdBindPipeline(m_commandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline);

		// A frame with no layer has no mask, which no step of one reads: a set must be bound all the
		// same.
		const VkDescriptorSet mask = m_renderer.m_targets.mask.set;
		const std::array<VkDescriptorSet, 2> sets{
		    source.set, mask != VK_NULL_HANDLE ? mask : source.set};
		vkCmdBindDescriptorSets(
		    m_commandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS, m_renderer.m_pPrograms->filterLayout, 0,
		    static_cast<std::uint32_t>(sets.size()), sets.data(), 0, nullptr);
		step.region = {
		    region.offset.x, region.offset.y,
		    region.offset.x + static_cast<std::int32_t>(region.extent.width),
		    region.offset.y + static_cast<std::int32_t>(region.extent.height)};
		step.decodeSrgb = m_renderer.m_encodesSrgb ? 1u : 0u;
		vkCmdPushConstants(
		    m_commandBuffer, m_renderer.m_pPrograms->filterLayout, VK_SHADER_STAGE_FRAGMENT_BIT, 0,
		    sizeof(step), &step);
		vkCmdDraw(m_commandBuffer, 3, 1, 0, 0);
	}

	const OverlayRenderer &m_renderer;
	VkCommandBuffer m_commandBuffer;
	const Slot &m_slot;
	VkExtent2D m_extent;
	VkImageView m_output;
	VkImageView m_stencil;
	bool m_smooth;

	// The layers pushed, the base first; the one open in a rendering, which BeginBase began.
	std::vector<std::uint32_t> m_stack{0};
	std::optional<std::uint32_t> m_open{0};
	VkPipeline m_bound{VK_NULL_HANDLE};
};


void OverlayRenderer::Record(
    VkCommandBuffer commandBuffer, std::uint32_t slotIndex, VkExtent2D extent, VkImageView output,
    VkImageView stencil) const
{
	const Slot &slot = m_slots.at(slotIndex);

	// Its own and not what the scene's last draw left, which in halves covers one of them.
	const VkViewport viewport{
	    0.0f, 0.0f, static_cast<float>(extent.width), static_cast<float>(extent.height), 0.0f, 1.0f};
	vkCmdSetViewport(commandBuffer, 0, 1, &viewport);
	if (slot.apart)
	{
		LayeredRecording recording{*this, commandBuffer, slot, extent, output, stencil};
		recording.Run();
		recording.Finish();
	}
	else if (!slot.draws.empty())
	{
		const VkDeviceSize offset = 0;
		vkCmdBindVertexBuffers(commandBuffer, 0, 1, &slot.vertices.handle, &offset);
		vkCmdBindIndexBuffer(commandBuffer, slot.indices.handle, 0, VK_INDEX_TYPE_UINT32);
		VkPipeline bound = VK_NULL_HANDLE;
		for (const PreparedDraw &prepared : slot.draws)
			RecordDraw(commandBuffer, slot, prepared, extent, bound);
	}
	const VkRect2D whole{{0, 0}, extent};
	vkCmdSetScissor(commandBuffer, 0, 1, &whole);
}


void OverlayRenderer::RecordDraw(
    VkCommandBuffer commandBuffer, const Slot &slot, const PreparedDraw &prepared, VkExtent2D extent,
    VkPipeline &bound) const
{
	const OverlayDraw &draw = prepared.draw;
	const VkRect2D whole{{0, 0}, extent};

	// A mask set afresh clears the whole frame's stencil, not its scissor's alone, so nothing of an
	// earlier mask is left for a draw under a later, larger scissor.
	if (draw.mask == OverlayMask::Set || draw.mask == OverlayMask::SetInverse)
	{
		VkClearAttachment clear{};
		clear.aspectMask = VK_IMAGE_ASPECT_STENCIL_BIT;
		clear.clearValue.depthStencil.stencil =
		    draw.mask == OverlayMask::Set ? 0u : std::uint32_t{kOverlayMaskInside};
		const VkClearRect rect{whole, 0, 1};
		vkCmdClearAttachments(commandBuffer, 1, &clear, 1, &rect);
	}
	const VkRect2D scissor = Clamped(draw.scissor, extent);
	if (Empty(scissor))
		return;
	vkCmdSetScissor(commandBuffer, 0, 1, &scissor);
	VkPipeline pipeline = draw.gradient ? m_pPrograms->gradientPipeline : m_pPrograms->pipeline;
	if (draw.mask == OverlayMask::Clipped)
		pipeline = draw.gradient ? m_pPrograms->clippedGradientPipeline : m_pPrograms->clippedPipeline;
	else if (draw.mask == OverlayMask::Set || draw.mask == OverlayMask::SetInverse)
		pipeline = m_pPrograms->maskSetPipeline;
	else if (draw.mask == OverlayMask::Intersect)
		pipeline = m_pPrograms->maskIntersectPipeline;
	if (pipeline != bound)
	{
		vkCmdBindPipeline(commandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline);
		bound = pipeline;
	}
	if (draw.mask != OverlayMask::None)
		vkCmdSetStencilReference(commandBuffer, VK_STENCIL_FACE_FRONT_AND_BACK, draw.maskReference);
	vkCmdBindDescriptorSets(
	    commandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS, m_pPrograms->layout, 0, 1, &prepared.set, 0,
	    nullptr);
	OverlayPushConstants constants;
	const glm::mat4 projection = PixelProjection(extent);
	constants.transform =
	    draw.transform ? projection * slot.transforms.at(*draw.transform) : projection;
	constants.translation = draw.translation;
	constants.decodeSrgb = m_encodesSrgb ? 1u : 0u;
	constants.savedLayer = prepared.screen ? 2u : prepared.savedLayer ? 1u : 0u;
	if (draw.gradient)
	{
		const OverlayGradient &gradient = slot.gradients.at(*draw.gradient);
		vkCmdBindDescriptorSets(
		    commandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS, m_pPrograms->layout, 1, 1,
		    slot.stopsSet.Address(), 0, nullptr);
		constants.gradientShape = static_cast<std::uint32_t>(gradient.shape);
		constants.gradientPoint = gradient.point;
		constants.gradientVector = gradient.vector;
		constants.firstStop = prepared.firstStop;
		constants.stopCount = static_cast<std::uint32_t>(gradient.stops.size());
		constants.repeating = gradient.repeating ? 1u : 0u;
	}
	vkCmdPushConstants(
	    commandBuffer, m_pPrograms->layout, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT,
	    0, sizeof(constants), &constants);
	vkCmdDrawIndexed(commandBuffer, draw.indexCount, 1, draw.firstIndex, draw.vertexOffset, 0);
}


Owned<VkDescriptorSet> OverlayRenderer::AllocateSet(
    VkImageView view, VkImageLayout layout, const std::string &name)
{
	VkDescriptorSetAllocateInfo allocInfo{};
	allocInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
	allocInfo.descriptorPool = m_pool;
	allocInfo.descriptorSetCount = 1;
	allocInfo.pSetLayouts = m_pPrograms->setLayout.Address();
	const VkDevice device = m_pDeviceContext->GetLogicalDevice();
	VkDescriptorSet set = VK_NULL_HANDLE;
	if (vkAllocateDescriptorSets(device, &allocInfo, &set) != VK_SUCCESS)
		throw std::runtime_error(
		    std::format(
		        "the overlay holds more than {} textures; '{}' was not added", kMaxTextures, name));
	Owned<VkDescriptorSet> owned{{device, m_pool}, set};
	m_pDeviceContext->SetDebugName(owned, name + "-set");
	const VkDescriptorImageInfo imageInfo{m_pPrograms->sampler, view, layout};
	VkWriteDescriptorSet write{};
	write.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
	write.dstSet = owned;
	write.descriptorCount = 1;
	write.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
	write.pImageInfo = &imageInfo;
	vkUpdateDescriptorSets(device, 1, &write, 0, nullptr);
	return owned;
}


OverlayRenderer::DeviceTexture OverlayRenderer::Upload(
    const OverlayTexture &texture, const std::string &name)
{
	// Encoded sRGB, but uploaded UNORM: the shader multiplies and the sampler filters the encoded
	// values, as a browser does, and the shader decodes once at the end (overlay.frag).
	TextureData data;
	data.format = TextureFormat::Rgba8Unorm;
	data.width = texture.width;
	data.height = texture.height;
	data.levels = {{texture.width, texture.height, 0, texture.texels.size()}};
	data.bytes = texture.texels;

	DeviceTexture uploaded;
	UploadTexture(*m_pDeviceContext, data, name, uploaded.image, uploaded.view);
	uploaded.set = AllocateSet(uploaded.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, name);
	return uploaded;
}


OverlayRenderer::DeviceTexture OverlayRenderer::MakeTarget(
    VkExtent2D extent, VkFormat format, VkImageUsageFlags usage, const std::string &name)
{
	DeviceTexture target;
	target.image = m_pDeviceContext->CreateImage(
	    extent.width, extent.height, 1, format, VK_IMAGE_TILING_OPTIMAL, usage, name);
	target.view =
	    m_pDeviceContext->CreateImageView(target.image.handle, format, VK_IMAGE_ASPECT_COLOR_BIT, 1);
	m_pDeviceContext->SetDebugName(target.view, name + "-view");
	target.set = AllocateSet(target.view, VK_IMAGE_LAYOUT_GENERAL, name);
	m_fresh.push_back(
	    FirstBarrier(target.image.handle, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_GENERAL));
	return target;
}


OverlayRenderer::DeviceTexture OverlayRenderer::MakeDrawnTarget(
    VkExtent2D extent, const std::string &name)
{
	if (m_pPrograms->samples == VK_SAMPLE_COUNT_1_BIT)
		return MakeTarget(extent, m_pPrograms->colorFormat, kTargetUsage, name);
	DeviceTexture target;
	target.image = m_pDeviceContext->CreateImage(
	    extent.width, extent.height, 1, m_pPrograms->colorFormat, VK_IMAGE_TILING_OPTIMAL,
	    VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT, name,
	    m_pPrograms->samples);
	target.view = m_pDeviceContext->CreateImageView(
	    target.image.handle, m_pPrograms->colorFormat, VK_IMAGE_ASPECT_COLOR_BIT, 1);
	m_pDeviceContext->SetDebugName(target.view, name + "-view");
	m_fresh.push_back(
	    FirstBarrier(target.image.handle, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_GENERAL));
	return target;
}


void OverlayRenderer::EnsureTargets(VkExtent2D extent, bool layered, std::uint32_t layers)
{
	// The extent changes only as the swapchain is made again, which lets the targets go first
	// (ReleaseTargets), with the device idle.
	if (m_targets.extent.width != extent.width || m_targets.extent.height != extent.height)
	{
		m_targets = {};
		m_targets.extent = extent;
		m_targets.base = MakeTarget(extent, m_pPrograms->colorFormat, kTargetUsage, "ui-base");
		if (m_pPrograms->samples != VK_SAMPLE_COUNT_1_BIT)
		{
			m_targets.smooth = MakeDrawnTarget(extent, "ui-smooth");
			const VkFormat format = m_pPrograms->stencilFormat;
			m_targets.stencil = m_pDeviceContext->CreateImage(
			    extent.width, extent.height, 1, format, VK_IMAGE_TILING_OPTIMAL,
			    VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT, "ui-smooth-stencil", m_pPrograms->samples);
			m_targets.stencilView = m_pDeviceContext->CreateImageView(
			    m_targets.stencil.handle, format,
			    format == VK_FORMAT_S8_UINT ? VK_IMAGE_ASPECT_STENCIL_BIT
			                                : VK_IMAGE_ASPECT_DEPTH_BIT | VK_IMAGE_ASPECT_STENCIL_BIT,
			    1);
			m_pDeviceContext->SetDebugName(m_targets.stencilView, "ui-smooth-stencil-view");
			m_fresh.push_back(FirstBarrier(
			    m_targets.stencil.handle, VK_IMAGE_ASPECT_STENCIL_BIT,
			    VK_IMAGE_LAYOUT_STENCIL_ATTACHMENT_OPTIMAL));
		}
	}
	if (layered && m_targets.mask.image.handle == VK_NULL_HANDLE)
	{
		for (std::size_t index = 0; index < m_targets.post.size(); ++index)
			m_targets.post[index] = MakeTarget(
			    extent, m_pPrograms->colorFormat, kTargetUsage,
			    "ui-composite-" + std::to_string(index));
		m_targets.mask = MakeTarget(extent, m_pPrograms->colorFormat, kTargetUsage, "ui-mask");
	}
	while (m_targets.layers.size() < layers)
		m_targets.layers.push_back(
		    MakeDrawnTarget(extent, "ui-layer-" + std::to_string(m_targets.layers.size() + 1)));
}


void OverlayRenderer::EnsureCapacity(
    Buffer &buffer, VkDeviceSize bytes, VkBufferUsageFlags usage, const char *name)
{
	// Made on a slot's first frame even for no bytes: a frame whose only draws are empty mask clears
	// still binds the buffers and draws no indices from them.
	if (buffer.handle != VK_NULL_HANDLE && bytes <= buffer.size)
		return;

	// The slot's fence has been waited on, so no submission in flight reads the buffer.
	VkDeviceSize size = std::max<VkDeviceSize>(buffer.size, 4096);
	while (size < bytes)
		size *= 2;
	buffer = {};
	buffer = m_pDeviceContext->CreateBuffer(
	    size, usage, MemoryUse::Upload, std::string{name} + "-" + std::to_string(size));
}
} // namespace Jettison::Render
