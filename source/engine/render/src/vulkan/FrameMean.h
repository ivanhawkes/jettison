#pragma once

#include <vulkan/vulkan.h>

#include <array>
#include <cstdint>
#include <memory>

#include "vulkan/DeviceContext.h"
#include "vulkan/Owned.h"
#include "vulkan/PipelineCache.h"

namespace Jettison::Render
{
// The light of a recorded frame that is the mean of many drawn at times of their own (docs/recording.md,
// "Many drawn for each written"): linear, after the lens and the bloom and before its exposure and the tonemap. Two
// images, the sum so far and the sum with the sample drawn, so a sample that is not kept is drawn again as
// though it had not been. Made for the first such frame, and held in none of the pass list's: the output
// pass is what fills it and what reads it.
class FrameMean
{
  public:
	// The output pass's sets, push constants and state, and a sampler for a texel as it is.
	struct Output
	{
		std::array<VkDescriptorSetLayout, 2> sets{};
		std::uint32_t pushBytes{0};
		RenderState state;
		VkSampler sampler{VK_NULL_HANDLE};
	};

	FrameMean(
	    std::shared_ptr<DeviceContext> pDeviceContext, PipelineCache &pipelines, VkExtent2D extent,
	    const Output &output);

	// The next sample begins a mean of its own, whatever came before it, until one is kept.
	void Restart()
	{
		m_restarts = true;
	}

	bool Restarts() const
	{
		return m_restarts;
	}

	// The sum so far is with the sample last drawn.
	void Keep();

	// Adds what the output pass reads to a sum: recorded before that pass's rendering, by its sets and its
	// push constants, the viewport set.
	void Record(
	    VkCommandBuffer commandBuffer, const std::array<VkDescriptorSet, 2> &sets, const void *pPush);

	// Binds the output pass's program that shows the mean, and what it reads.
	void BindOutput(VkCommandBuffer commandBuffer) const;

  private:
	struct Sum
	{
		Image image;
		Owned<VkImageView> view;
		VkDescriptorSet set{VK_NULL_HANDLE};
	};

	std::shared_ptr<DeviceContext> m_pDeviceContext;
	VkExtent2D m_extent;
	std::uint32_t m_pushBytes;
	Owned<VkDescriptorSetLayout> m_setLayout;
	Owned<VkPipelineLayout> m_layout;
	std::array<Sum, 2> m_sums;
	Owned<VkDescriptorPool> m_pool;
	PipelineRef m_add;
	PipelineRef m_show;

	// The one that holds the sum so far; the sample drawn makes the other.
	std::uint32_t m_kept{0};
	bool m_restarts{true};
	bool m_fresh{true};
};
} // namespace Jettison::Render
