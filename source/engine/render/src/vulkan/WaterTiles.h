#pragma once

#include <vulkan/vulkan.h>

#include <cstdint>
#include <memory>
#include <span>
#include <vector>

#include <jettison/render/WaterWaves.h>

#include "vulkan/DeviceContext.h"
#include "vulkan/Owned.h"
#include "vulkan/PipelineCache.h"

namespace Jettison::Render
{
// The tiles water's waves are summed into each frame (water_waves.comp; docs/rendering.md, "Water"): a
// set of them, a layer each, for each longest wave the frame's waters have, since a wave's speed goes
// by its length. Made for the first frame with water.
class WaterTiles
{
  public:
	// The most lengths of longest wave a frame's waters can have: a sea, a lake, a river and a pool.
	static constexpr std::uint32_t kLengths = 4;

	WaterTiles(std::shared_ptr<DeviceContext> pDeviceContext, PipelineCache &pipelines);

	WaterTiles(const WaterTiles &) = delete;

	WaterTiles &operator=(const WaterTiles &) = delete;

	// The tiles of each longest wave, at a time in seconds: level by the frame's first program that is
	// made, before which they are flat.
	void Record(VkCommandBuffer commandBuffer, std::span<const float> lengths, double seconds);

	// As the water's level reads them.
	VkDescriptorImageInfo Tiles(bool fine) const
	{
		return {fine ? m_fineSampler : m_sampler, m_view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
	}

  private:
	std::shared_ptr<DeviceContext> m_pDeviceContext;
	std::vector<WaterWave> m_waves;
	std::vector<glm::vec4> m_gpuWaves;
	Buffer m_buffer{};
	Image m_image{};
	Owned<VkImageView> m_view;
	Owned<VkImageView> m_firstLevel;
	Owned<VkSampler> m_sampler;
	Owned<VkSampler> m_fineSampler;
	Owned<VkDescriptorSetLayout> m_setLayout;
	Owned<VkPipelineLayout> m_layout;
	Owned<VkDescriptorPool> m_pool;
	VkDescriptorSet m_set{VK_NULL_HANDLE};
	PipelineRef m_pipeline;
	bool m_new{true};
};
} // namespace Jettison::Render
