#pragma once

#include <vulkan/vulkan.h>

#include <array>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include <jettison/render/Overlay.h>

#include "vulkan/DeviceContext.h"
#include "vulkan/Owned.h"
#include "vulkan/PipelineCache.h"

namespace Jettison::Render
{
// What every overlay drawn into targets of one colour and one stencil format draws with: the layouts,
// the sampler and the pipelines. Kept as long as the pipeline cache, which keys pipelines on its
// layouts, so a screen in the world that goes takes none of it with it.
struct OverlayPrograms
{
	// For an overlay drawn at so many samples a pixel. A missing program throws here, naming it. The
	// pipelines are asked for, not waited for (PipelineCache::Require).
	OverlayPrograms(
	    DeviceContext &deviceContext, PipelineCache &pipelines, VkFormat color, VkFormat stencil,
	    VkSampleCountFlagBits samples);

	// Has the pipelines be those for targets of another colour format, with the device idle.
	void SetColorFormat(PipelineCache &pipelines, VkFormat color);

	VkFormat colorFormat{VK_FORMAT_UNDEFINED};
	VkFormat stencilFormat{VK_FORMAT_UNDEFINED};
	VkSampleCountFlagBits samples{VK_SAMPLE_COUNT_1_BIT};
	Owned<VkDescriptorSetLayout> setLayout;
	Owned<VkDescriptorSetLayout> stopsLayout;
	Owned<VkPipelineLayout> layout;
	Owned<VkPipelineLayout> filterLayout;
	Owned<VkSampler> sampler;
	PipelineRef pipeline;

	// A draw under the clip mask, and the mask's draws: a Set or SetInverse writing its reference,
	// an Intersect raising what holds its reference.
	PipelineRef clippedPipeline;
	PipelineRef maskSetPipeline;
	PipelineRef maskIntersectPipeline;

	// A gradient's draw, and one under the clip mask.
	PipelineRef gradientPipeline;
	PipelineRef clippedGradientPipeline;

	// A composite's filter steps between its targets, one written over and one blended onto, which have
	// one sample; and its last step onto a layer, by [blended][clipped].
	PipelineRef filterPipeline;
	PipelineRef filterOverPipeline;
	std::array<std::array<PipelineRef, 2>, 2> compositePipelines;
};

// Draws a Render::Overlay into the output pass, after the scene is tonemapped and before the dev
// tools: the overlay program, its vertices and indices copied into the frame slot's buffers, and a
// device copy of each texture it names, made the first time a draw names it. A texture the overlay
// no longer holds is released once the frames in flight that may read it are done.
//
// A frame with any draw is drawn apart where the programs have several samples a pixel, and with one
// where its overlay has layers (OverlayOperation): the output pass draws the scene into a base target
// of the overlay's own (BeginBase), its layers are targets the frame's size, and each composite runs
// its filters through three more. With several samples the base is laid under the draws in a target of
// so many, as every layer and the clip mask are, which resolves into the swapchain image; with one the
// base is drawn on, and copied there at the end. The pass list orders the output pass as a whole, so
// the overlay orders its own targets inside it, with a barrier between each rendering and the next;
// those of colour stay in the general layout.
//
// Destroyed once no frame in flight reads what it holds: its owner (Renderer) waits for the device
// first.
class OverlayRenderer
{
  public:
	// The pass draws into one single-sampled attachment of the programs' colour format, which encodes
	// sRGB itself when encodesSrgb is set, with a stencil of their stencil format for the clip mask,
	// cleared to 0 as the pass begins.
	OverlayRenderer(
	    std::shared_ptr<DeviceContext> pDeviceContext, std::shared_ptr<const OverlayPrograms> pPrograms,
	    bool encodesSrgb, std::uint32_t framesInFlight);

	OverlayRenderer(const OverlayRenderer &) = delete;

	OverlayRenderer &operator=(const OverlayRenderer &) = delete;

	// The descriptor pool, the white texture an untextured draw reads, and the slots.
	void Init();

	// A screen's image, null for a screen that has none.
	using ScreenViews = std::function<VkImageView(Scene::ScreenHandle)>;

	// Once a frame, after the slot's fence and before its commands are recorded, for a frame of that
	// extent: textures the overlay gained are uploaded, ones it lost are retired, the targets of one
	// drawn apart are made, and the draws' vertices, indices and gradients are written to the slot's
	// buffers. The screens' images the overlay shows are to be left for the fragment stage to sample
	// before Record; with none given it shows none.
	void Prepare(
	    std::uint32_t slot, const Overlay &overlay, VkExtent2D extent, const ScreenViews &screens = {});

	// Whether the slot's frame is drawn apart, so the output pass begins with BeginBase.
	bool DrawnApart(std::uint32_t slot) const
	{
		return m_slots.at(slot).apart;
	}

	// The output pass of a frame drawn apart begins here, outside any rendering: a rendering of the
	// base, with the stencil cleared, for the scene to be drawn into in the swapchain image's place.
	void BeginBase(VkCommandBuffer commandBuffer, VkImageView stencil, VkExtent2D extent);

	// Inside the output pass's rendering, over a frame of that extent. One drawn apart ends in a
	// rendering of output, the swapchain image, with the stencil, all of it there, for the dev tools to
	// draw over.
	void Record(
	    VkCommandBuffer commandBuffer, std::uint32_t slot, VkExtent2D extent, VkImageView output,
	    VkImageView stencil) const;

	// Lets the targets of frames drawn apart go, with the device idle, as the swapchain is made again,
	// whose format may be another.
	void ReleaseTargets(bool encodesSrgb)
	{
		m_targets = {};
		m_encodesSrgb = encodesSrgb;
	}

	// The device textures held, for the tests of a run.
	std::size_t TextureCount() const
	{
		return m_textures.size();
	}

  private:
	struct DeviceTexture
	{
		Image image{};
		Owned<VkImageView> view;
		Owned<VkDescriptorSet> set;

		// The screen's image that the set reads in place of one here.
		VkImageView shown{VK_NULL_HANDLE};
	};
	struct Retired
	{
		DeviceTexture texture;

		// Frames still to go before nothing in flight reads it.
		std::uint32_t frames{0};
	};

	// A draw as Prepare found it: its texture's set resolved, the image a SaveTexture writes, and a
	// gradient's stops placed in the slot's buffer.
	struct PreparedDraw
	{
		OverlayDraw draw;
		VkDescriptorSet set{VK_NULL_HANDLE};
		VkImage saved{VK_NULL_HANDLE};
		std::uint32_t firstStop{0};

		// Its texture is a layer saved, or a screen, not a document's.
		bool savedLayer{false};
		bool screen{false};
	};
	struct Slot
	{
		Buffer vertices{};
		Buffer indices{};
		Buffer stops{};
		Owned<VkDescriptorSet> stopsSet;
		std::vector<PreparedDraw> draws;
		std::vector<glm::mat4> transforms;
		std::vector<OverlayFilter> filters;
		std::vector<OverlayGradient> gradients;
		bool apart{false};
		bool layered{false};
	};

	// The targets of a frame drawn apart, the frame's size: the base the scene is drawn into; where the
	// programs have several samples, the one of so many that is drawn on, and its stencil; and for one
	// with layers, those, of as many samples, a composite's three, and the mask a MaskImage filter
	// reads.
	struct Targets
	{
		VkExtent2D extent{0, 0};
		DeviceTexture base;
		DeviceTexture smooth;
		Image stencil{};
		Owned<VkImageView> stencilView;
		std::vector<DeviceTexture> layers;
		std::array<DeviceTexture, 3> post;
		DeviceTexture mask;
	};

	class LayeredRecording;

	DeviceTexture Upload(const OverlayTexture &texture, const std::string &name);

	// A target the frame's size or a saved layer's texture, in the general layout once BeginBase has
	// moved it there.
	DeviceTexture MakeTarget(
	    VkExtent2D extent, VkFormat format, VkImageUsageFlags usage, const std::string &name);

	// One that is drawn on, of the programs' samples: with several it is no texture.
	DeviceTexture MakeDrawnTarget(VkExtent2D extent, const std::string &name);

	// A set of the overlay's layout reading the view, in that layout.
	Owned<VkDescriptorSet> AllocateSet(VkImageView view, VkImageLayout layout, const std::string &name);

	void EnsureTargets(VkExtent2D extent, bool layered, std::uint32_t layers);

	void EnsureCapacity(Buffer &buffer, VkDeviceSize bytes, VkBufferUsageFlags usage, const char *name);

	// One draw of the list, inside a rendering.
	void RecordDraw(
	    VkCommandBuffer commandBuffer, const Slot &slot, const PreparedDraw &prepared,
	    VkExtent2D extent, VkPipeline &bound) const;

	std::shared_ptr<DeviceContext> m_pDeviceContext;
	std::shared_ptr<const OverlayPrograms> m_pPrograms;
	bool m_encodesSrgb{false};
	std::uint32_t m_framesInFlight{0};

	Owned<VkDescriptorPool> m_pool;
	DeviceTexture m_white;
	std::map<OverlayTextureId, DeviceTexture> m_textures;
	std::vector<Retired> m_retired;
	std::vector<Slot> m_slots;
	Targets m_targets;

	// Images made since the last frame drawn apart began, still in the undefined layout.
	std::vector<VkImageMemoryBarrier2> m_fresh;
};
} // namespace Jettison::Render
