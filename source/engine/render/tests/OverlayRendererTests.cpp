#include "vulkan/OverlayRenderer.h"

#include <doctest/doctest.h>

#include <array>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <memory>
#include <numbers>
#include <utility>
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


using Pixel = std::array<std::uint8_t, 4>;

constexpr std::uint32_t kSide = 64;
constexpr glm::vec2 kMiddle{32.3f, 31.6f};

constexpr Pixel kBlack{0, 0, 0, 255};
constexpr Pixel kWhite{255, 255, 255, 255};
constexpr Pixel kRed{255, 0, 0, 255};
constexpr Pixel kGreen{0, 255, 0, 255};
constexpr Pixel kBlue{0, 0, 255, 255};


// An overlay drawn as a frame's is, over a ground of one colour; at as many samples a pixel as the
// device's path has, or at one. On the card JETTISON_PROBE_GPU names, for a run by hand, the image
// encodes sRGB itself as the swapchain's does. On lavapipe, where the path is off, it does not, and has
// 4 samples.
class Stage
{
  public:
	explicit Stage(bool smooth = true)
	{
		if (!m_device.context)
		{
			MESSAGE("no Vulkan device, not run: " << m_device.why);
			return;
		}
		DeviceContext &context = *m_device.context;
		m_assets.AddMount({"base", JETTISON_ENGINE_ASSET_DIR, false});
		m_pPipelines = std::make_unique<PipelineCache>(m_device.context, m_assets);
		const VkFormat stencilFormat = context.Paths().uiStencil;
		const bool path = context.Paths().smoothUi.enabled;
		if (path)
			m_format = VK_FORMAT_R8G8B8A8_SRGB;
		const VkSampleCountFlagBits samples = !smooth ? VK_SAMPLE_COUNT_1_BIT
		                                      : path  ? context.Paths().uiSamples
		                                              : VK_SAMPLE_COUNT_4_BIT;
		m_pRenderer = std::make_unique<OverlayRenderer>(
		    m_device.context,
		    std::make_shared<OverlayPrograms>(context, *m_pPipelines, m_format, stencilFormat, samples),
		    path, 1);
		m_color = context.CreateImage(
		    kSide, kSide, 1, m_format, VK_IMAGE_TILING_OPTIMAL,
		    VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT, "stage-color");
		m_colorView = context.CreateImageView(m_color.handle, m_format, VK_IMAGE_ASPECT_COLOR_BIT, 1);
		m_stencil = context.CreateImage(
		    kSide, kSide, 1, stencilFormat, VK_IMAGE_TILING_OPTIMAL,
		    VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT, "stage-stencil");
		m_stencilView = context.CreateImageView(
		    m_stencil.handle, stencilFormat,
		    stencilFormat == VK_FORMAT_S8_UINT
		        ? VK_IMAGE_ASPECT_STENCIL_BIT
		        : VK_IMAGE_ASPECT_DEPTH_BIT | VK_IMAGE_ASPECT_STENCIL_BIT,
		    1);
		m_readback = context.CreateBuffer(
		    VkDeviceSize{kSide} * kSide * sizeof(Pixel), VK_BUFFER_USAGE_TRANSFER_DST_BIT,
		    MemoryUse::Readback, "stage-readback");
		m_pRenderer->Init();
		m_pPipelines->Require();
	}

	explicit operator bool() const
	{
		return m_pRenderer != nullptr;
	}

	// Whether the device lights what is partly covered as it should. Mesa 26.2.5's lavapipe does not,
	// nor draws to an sRGB image of several samples (docs/faults-of-others.md): what is held of an edge
	// is held on a card, by the gate's try of the views on it.
	bool Edges() const
	{
		if (!*this || m_format == VK_FORMAT_R8G8B8A8_SRGB)
			return m_pRenderer != nullptr;
		MESSAGE("not run: lavapipe's edges are not as they should be");
		return false;
	}

	// A part of a pixel's colour as light, 0 to 1, or where the image does not encode, as what is
	// blended.
	float Light(std::uint8_t encoded) const
	{
		const float value = static_cast<float>(encoded) / 255.0f;
		return m_format == VK_FORMAT_R8G8B8A8_UNORM ? value
		       : value <= 0.04045f                  ? value / 12.92f
		                                            : std::pow((value + 0.055f) / 1.055f, 2.4f);
	}

	std::vector<Pixel> Draw(const Overlay &overlay, const Pixel &ground)
	{
		DeviceContext &context = *m_device.context;
		const VkExtent2D extent{kSide, kSide};
		m_pRenderer->Prepare(0, overlay, extent);
		Owned<VkCommandBuffer> commands = context.BeginSingleTimeCommands();
		constexpr VkPipelineStageFlags2 kTests =
		    VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT;
		Transition(
		    commands, m_color.handle, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_UNDEFINED,
		    VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_PIPELINE_STAGE_2_NONE, VK_ACCESS_2_NONE,
		    VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT, VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT);
		Transition(
		    commands, m_stencil.handle, VK_IMAGE_ASPECT_STENCIL_BIT, VK_IMAGE_LAYOUT_UNDEFINED,
		    VK_IMAGE_LAYOUT_STENCIL_ATTACHMENT_OPTIMAL, VK_PIPELINE_STAGE_2_NONE, VK_ACCESS_2_NONE,
		    kTests, VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT);
		if (m_pRenderer->DrawnApart(0))
			m_pRenderer->BeginBase(commands, m_stencilView, extent);
		else
		{
			VkRenderingAttachmentInfo color{};
			color.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO;
			color.imageView = m_colorView;
			color.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
			color.loadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
			color.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
			VkRenderingAttachmentInfo stencil = color;
			stencil.imageView = m_stencilView;
			stencil.imageLayout = VK_IMAGE_LAYOUT_STENCIL_ATTACHMENT_OPTIMAL;
			stencil.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
			VkRenderingInfo rendering{};
			rendering.sType = VK_STRUCTURE_TYPE_RENDERING_INFO;
			rendering.renderArea = {{0, 0}, extent};
			rendering.layerCount = 1;
			rendering.colorAttachmentCount = 1;
			rendering.pColorAttachments = &color;
			rendering.pStencilAttachment = &stencil;
			vkCmdBeginRendering(commands, &rendering);
		}
		const VkViewport viewport{0.0f, 0.0f, static_cast<float>(kSide), static_cast<float>(kSide),
		                          0.0f, 1.0f};
		vkCmdSetViewport(commands, 0, 1, &viewport);

		// In linear light, and each of a ground's parts is none or all of it, the same encoded.
		VkClearAttachment clear{};
		clear.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
		for (std::size_t part = 0; part < ground.size(); ++part)
			clear.clearValue.color.float32[part] = static_cast<float>(ground[part]) / 255.0f;
		const VkClearRect rect{{{0, 0}, extent}, 0, 1};
		vkCmdClearAttachments(commands, 1, &clear, 1, &rect);
		m_pRenderer->Record(commands, 0, extent, m_colorView, m_stencilView);
		vkCmdEndRendering(commands);

		Transition(
		    commands, m_color.handle, VK_IMAGE_ASPECT_COLOR_BIT,
		    VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
		    VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT, VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT,
		    VK_PIPELINE_STAGE_2_COPY_BIT, VK_ACCESS_2_TRANSFER_READ_BIT);
		VkBufferImageCopy copy{};
		copy.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
		copy.imageExtent = {kSide, kSide, 1};
		vkCmdCopyImageToBuffer(
		    commands, m_color.handle, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, m_readback.handle, 1,
		    &copy);
		context.EndSingleTimeCommands(std::move(commands));
		std::vector<Pixel> pixels(std::size_t{kSide} * kSide);
		context.ReadBuffer(m_readback, pixels.data(), pixels.size() * sizeof(Pixel));
		return pixels;
	}

  private:
	TestDevice m_device{std::getenv(kProbeCard) != nullptr ? std::getenv(kProbeCard) : kTestDevice};
	VkFormat m_format{VK_FORMAT_R8G8B8A8_UNORM};
	Vfs::FileSystem m_assets;
	std::unique_ptr<PipelineCache> m_pPipelines;
	std::unique_ptr<OverlayRenderer> m_pRenderer;
	Image m_color{};
	Owned<VkImageView> m_colorView;
	Image m_stencil{};
	Owned<VkImageView> m_stencilView;
	Buffer m_readback{};
};


const Pixel &At(const std::vector<Pixel> &pixels, std::uint32_t x, std::uint32_t y)
{
	return pixels.at(std::size_t{y} * kSide + x);
}


// How far a pixel's middle is from the shapes' middle.
float Away(std::uint32_t x, std::uint32_t y)
{
	return glm::length(glm::vec2{x, y} + 0.5f - kMiddle);
}


struct Shape
{
	std::vector<OverlayVertex> vertices;
	std::vector<std::uint32_t> indices;
};


// A ring about the middle, or with no inner radius a disc; of one size, all have their points at the
// same angles, as a border and the clip of what is inside it have.
Shape Ring(float outer, float inner, const Pixel &color)
{
	constexpr std::uint32_t kPoints = 64;
	Shape shape;
	for (std::uint32_t point = 0; point < kPoints; ++point)
	{
		const float angle = 2.0f * std::numbers::pi_v<float> * static_cast<float>(point) / kPoints;
		const glm::vec2 way{std::cos(angle), std::sin(angle)};
		shape.vertices.push_back({kMiddle + outer * way, color, {}});
		shape.vertices.push_back({kMiddle + inner * way, color, {}});
		const std::uint32_t at = 2 * point;
		const std::uint32_t next = 2 * ((point + 1) % kPoints);
		shape.indices.insert(shape.indices.end(), {at, next, at + 1, at + 1, next, next + 1});
	}
	return shape;
}


// Its texture coordinates are pixels from the frame's top left, as a gradient's are from its box's.
Shape Box(glm::vec2 from, glm::vec2 to, const Pixel &color)
{
	return {
	    {{from, color, from},
	     {{to.x, from.y}, color, {to.x, from.y}},
	     {to, color, to},
	     {{from.x, to.y}, color, {from.x, to.y}}},
	    {0, 1, 2, 0, 2, 3}};
}


void Put(Overlay &overlay, const Shape &shape)
{
	overlay.Draw(shape.vertices, shape.indices, {0.0f, 0.0f}, kNoOverlayTexture);
}


// A round button as the UI draws one: its picture under a clip mask of what is inside its border.
Overlay Button(const Pixel &border, const Pixel &picture)
{
	Overlay overlay;
	Put(overlay, Ring(20.0f, 16.0f, border));
	const Shape inside = Ring(16.0f, 0.0f, kWhite);
	overlay.DrawClipMask(OverlayMask::Set, inside.vertices, inside.indices, {0.0f, 0.0f});
	overlay.EnableClipMask(true);
	Put(overlay, Box({10.0f, 10.0f}, {55.0f, 55.0f}, picture));
	return overlay;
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
	const VkFormat stencilFormat = context.Paths().uiStencil;
	// One slot for each operation, so each is its slot's first frame.
	OverlayRenderer renderer{
	    device.context,
	    std::make_shared<OverlayPrograms>(
	        context, pipelines, kColorFormat, stencilFormat, VK_SAMPLE_COUNT_1_BIT),
	    false, 2};
	Image color = context.CreateImage(
	    kExtent.width, kExtent.height, 1, kColorFormat, VK_IMAGE_TILING_OPTIMAL,
	    VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT, "overlay-test-color");
	Image stencil = context.CreateImage(
	    kExtent.width, kExtent.height, 1, stencilFormat, VK_IMAGE_TILING_OPTIMAL,
	    VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT,
	    "overlay-test-stencil");
	const Owned<VkImageView> colorView =
	    context.CreateImageView(color.handle, kColorFormat, VK_IMAGE_ASPECT_COLOR_BIT, 1);
	const Owned<VkImageView> stencilView = context.CreateImageView(
	    stencil.handle, stencilFormat,
	    stencilFormat == VK_FORMAT_S8_UINT ? VK_IMAGE_ASPECT_STENCIL_BIT
	                                       : VK_IMAGE_ASPECT_DEPTH_BIT | VK_IMAGE_ASPECT_STENCIL_BIT,
	    1);
	Buffer readback = context.CreateBuffer(
	    VkDeviceSize{kExtent.width} * kExtent.height, VK_BUFFER_USAGE_TRANSFER_DST_BIT,
	    MemoryUse::Readback, "overlay-test-readback");
	renderer.Init();
	pipelines.Require();

	// One empty mask clear on a fresh slot, over a stencil cleared to initial as the rendering begins;
	// with no triangle the slot's first frame has no vertices or indices to upload.
	const auto stencilAfter = [&](std::uint32_t slot, OverlayMask mask, std::uint8_t initial)
	{
		Overlay overlay;
		overlay.DrawClipMask(mask, {}, {}, {0.0f, 0.0f});
		REQUIRE(overlay.Draws().size() == 1);
		REQUIRE_NOTHROW(renderer.Prepare(slot, overlay, kExtent));

		Owned<VkCommandBuffer> commands = context.BeginSingleTimeCommands();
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
		renderer.Record(commands, slot, kExtent, colorView, stencilView);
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
		context.EndSingleTimeCommands(std::move(commands));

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


TEST_CASE("OverlayRenderer: a curve's pixels are lit by as much of each as it covers")
{
	Stage stage;
	if (!stage.Edges())
		return;
	const auto check = [&](const std::vector<Pixel> &pixels)
	{
		std::uint32_t between = 0;
		double off = 0.0;
		for (std::uint32_t y = 0; y < kSide; ++y)
			for (std::uint32_t x = 0; x < kSide; ++x)
			{
				const float lit = stage.Light(At(pixels, x, y)[0]);
				const float covered = glm::clamp(20.0f - Away(x, y) + 0.5f, 0.0f, 1.0f);
				CHECK(std::abs(lit - covered) < 0.4f);
				off += lit - covered;
				between += lit > 0.1f && lit < 0.9f ? 1 : 0;
			}

		// A circle of 126 pixels round goes through more than that; on the whole it is its own size.
		CHECK(between > 80);
		CHECK(std::abs(off) < 8.0);
	};
	Overlay direct;
	Put(direct, Ring(20.0f, 0.0f, kWhite));
	check(stage.Draw(direct, kBlack));

	// The same by way of a layer, as what has a filter is drawn.
	Overlay layered;
	REQUIRE(layered.PushLayer() == 1);
	Put(layered, Ring(20.0f, 0.0f, kWhite));
	layered.CompositeLayers(1, 0, false, {});
	layered.PopLayer();
	check(stage.Draw(layered, kBlack));
}


TEST_CASE(
    "OverlayRenderer: an opaque picture never shows outside its ring, nor the ground between them")
{
	Stage stage;
	if (!stage.Edges())
		return;
	const std::vector<Pixel> pixels = stage.Draw(Button(kRed, kBlue), kGreen);
	std::uint32_t both = 0;
	for (std::uint32_t y = 0; y < kSide; ++y)
		for (std::uint32_t x = 0; x < kSide; ++x)
		{
			const Pixel &pixel = At(pixels, x, y);
			const float away = Away(x, y);
			if (away > 16.8f)
				CHECK(pixel[2] == 0);
			if (away < 19.2f)
				CHECK(pixel[1] == 0);
			both += pixel[0] != 0 && pixel[2] != 0 ? 1 : 0;
		}

	// The two are blended along where they meet.
	CHECK(both > 60);
}


TEST_CASE("OverlayRenderer: a border that is seen through shows half of light and dark ground alike")
{
	Stage stage;
	if (!stage.Edges())
		return;
	const Pixel half{0, 0, 128, 128};
	for (const Pixel &ground : {kBlack, kWhite})
	{
		const std::vector<Pixel> pixels = stage.Draw(Button(half, kRed), ground);
		for (std::uint32_t y = 0; y < kSide; ++y)
			for (std::uint32_t x = 0; x < kSide; ++x)
			{
				const float away = Away(x, y);
				const Pixel &pixel = At(pixels, x, y);
				if (away > 16.8f && away < 19.2f)
				{
					CHECK(
					    stage.Light(pixel[2]) ==
					    doctest::Approx(ground == kBlack ? 0.502f : 1.0f).epsilon(0.01));
					CHECK(
					    stage.Light(pixel[0]) ==
					    doctest::Approx(stage.Light(ground[0]) * 0.498f).epsilon(0.01));
				}
				else if (away > 20.8f)
					CHECK(pixel == ground);
			}
	}
}


TEST_CASE(
    "OverlayRenderer: what lies along the pixels is the same to the byte with smooth edges as without")
{
	Stage smooth;
	Stage plain{false};
	if (!smooth || !plain)
		return;
	Overlay overlay;
	OverlayTexture picture{8, 8};
	for (std::uint32_t texel = 0; texel < 64; ++texel)
		for (const std::uint32_t part : {texel, 2 * texel, texel, 2 * texel})
			picture.texels.push_back(static_cast<std::byte>(part));
	const OverlayTextureId texture = overlay.AddTexture(std::move(picture));
	Put(overlay, Box({3.0f, 5.0f}, {41.0f, 30.0f}, {90, 20, 10, 100}));
	Shape textured = Box({20.0f, 20.0f}, {28.0f, 28.0f}, kWhite);
	for (OverlayVertex &vertex : textured.vertices)
		vertex.uv = (vertex.position - 20.0f) / 8.0f;
	overlay.Draw(textured.vertices, textured.indices, {0.0f, 0.0f}, texture);
	const Shape wide = Box({0.0f, 40.0f}, {64.0f, 60.0f}, kWhite);
	overlay.DrawGradient(
	    wide.vertices, wide.indices, {0.0f, 0.0f},
	    {.point = {0.0f, 0.0f},
	     .vector = {64.0f, 0.0f},
	     .stops = {{0.0f, kRed}, {0.25f, kBlue}, {0.25f, kGreen}, {0.75f, kBlack}, {0.75f, kWhite}}});
	const std::vector<Pixel> drawn = smooth.Draw(overlay, kWhite);
	const std::vector<Pixel> wanted = plain.Draw(overlay, kWhite);
	for (std::size_t pixel = 0; pixel < wanted.size(); ++pixel)
	{
		INFO("pixel " << pixel % kSide << ", " << pixel / kSide);
		CHECK(drawn[pixel] == wanted[pixel]);
	}
}


TEST_CASE("OverlayRenderer: an edge partway through a pixel lights it by the part, on each side")
{
	Stage stage;
	if (!stage.Edges())
		return;
	Overlay overlay;
	Put(overlay, Box({10.5f, 20.5f}, {30.5f, 40.5f}, kWhite));
	const std::vector<Pixel> pixels = stage.Draw(overlay, kBlack);
	for (const auto &[x, y] : {std::pair{10u, 30u}, {30u, 30u}, {20u, 20u}, {20u, 40u}})
		CHECK(stage.Light(At(pixels, x, y)[0]) == doctest::Approx(0.5f).epsilon(0.02));
	CHECK(At(pixels, 9, 30) == kBlack);
	CHECK(At(pixels, 11, 30) == kWhite);
}


TEST_CASE(
    "OverlayRenderer: a gradient's hard edge is mixed across a pixel, and one gone round has none")
{
	Stage stage;
	if (!stage)
		return;
	const Shape box = Box({0.0f, 0.0f}, {64.0f, 64.0f}, kWhite);
	const auto round = [&](std::vector<OverlayGradientStop> stops)
	{
		Overlay overlay;
		overlay.DrawGradient(
		    box.vertices, box.indices, {0.0f, 0.0f},
		    {.shape = OverlayGradientShape::Conic,
		     .point = kMiddle,
		     .vector = {0.0f, 0.0f},
		     .stops = std::move(stops)});
		return stage.Draw(overlay, kBlack);
	};

	// From the top to 60 degrees past it: the slope of its end goes through pixels, as does none of a
	// whole circle, or of an empty one.
	constexpr Pixel kClear{0, 0, 0, 0};
	const std::vector<Pixel> part =
	    round({{0.0f, kWhite}, {1.0f / 6.0f, kWhite}, {1.0f / 6.0f, kClear}});
	std::uint32_t between = 0;
	for (const Pixel &pixel : part)
		between += pixel[0] > 20 && pixel[0] < 235 ? 1 : 0;
	CHECK(between > 20);
	CHECK(between < 120);
	CHECK(At(part, 40, 10) == kWhite);
	CHECK(At(part, 24, 10) == kBlack);
	for (const Pixel &pixel : round({{0.0f, kWhite}, {1.0f, kWhite}, {1.0f, kClear}}))
		CHECK(pixel == kWhite);
	for (const Pixel &pixel : round({{0.0f, kWhite}, {0.0f, kWhite}, {0.0f, kClear}}))
		CHECK(pixel == kBlack);
}
