#pragma once

#include <vulkan/vulkan.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>

#include <glm/glm.hpp>

#include "vulkan/DeviceContext.h"
#include "vulkan/Owned.h"
#include "vulkan/PipelineCache.h"

namespace Jettison::Render
{
// shafts_cells.glsl's Shafts.
struct ShaftsPush
{
	glm::mat4 toLast{1.0f};
	glm::vec4 history{0.0f};
};
static_assert(sizeof(ShaftsPush) == 80);
static_assert(offsetof(ShaftsPush, history) == 64);

// The programs that light the haze (docs/rendering.md, "Light shafts"), and what every view's grid is
// made by; and the image a frame's set names in a view with no grid.
class ShaftPrograms
{
  public:
	explicit ShaftPrograms(std::shared_ptr<DeviceContext> pDeviceContext);

	ShaftPrograms(const ShaftPrograms &) = delete;

	ShaftPrograms &operator=(const ShaftPrograms &) = delete;

	// Asks for the programs, once, and waits for them where the cache is settled: in the first frame
	// that has a haze to light, so that a run with none makes none of them. Between frames only. The
	// rays' set is null on a device that traces none.
	void Ask(
	    PipelineCache &pipelines, VkDescriptorSetLayout frame, VkDescriptorSetLayout textures,
	    VkDescriptorSetLayout rays);

	bool Made() const;

	// At the head of a frame's commands: the image that stands for none readied, where it is new.
	void RecordNew(VkCommandBuffer commandBuffer);

	VkDescriptorImageInfo Nothing() const
	{
		return {m_sampler, m_nothingView, VK_IMAGE_LAYOUT_GENERAL};
	}

  private:
	friend class ShaftGrid;

	std::shared_ptr<DeviceContext> m_pDeviceContext;
	Owned<VkSampler> m_sampler;
	Owned<VkDescriptorSetLayout> m_setLayout;
	Owned<VkPipelineLayout> m_layout;

	// With the rays' set before the grid's own.
	Owned<VkPipelineLayout> m_rayLayout;
	PipelineRef m_light;
	PipelineRef m_rayLight;
	PipelineRef m_steady;
	PipelineRef m_sum;
	Image m_nothing{};
	Owned<VkImageView> m_nothingView;
	bool m_new{true};
};

// A view's grid of the light its haze sends (shafts_cells.glsl). Replaced only with the device idle.
class ShaftGrid
{
  public:
	ShaftGrid(const ShaftPrograms &programs, const glm::uvec3 &cells);

	ShaftGrid(const ShaftGrid &) = delete;

	ShaftGrid &operator=(const ShaftGrid &) = delete;

	const glm::uvec3 &Cells() const
	{
		return m_cells;
	}

	// Lit, steadied and added up for a view's turn: with the rays' set, by rays, and without, by the
	// sun's shadow maps.
	void Record(
	    VkCommandBuffer commandBuffer, VkDescriptorSet frame, VkDescriptorSet textures,
	    VkDescriptorSet rays, std::uint32_t turn, const ShaftsPush &push);

	VkDescriptorImageInfo Before() const
	{
		return {m_programs.m_sampler, m_before.view, VK_IMAGE_LAYOUT_GENERAL};
	}

	VkDescriptorImageInfo Light() const
	{
		return {m_programs.m_sampler, m_light.view, VK_IMAGE_LAYOUT_GENERAL};
	}

  private:
	static constexpr std::uint32_t kTurns = 2;

	struct Cells3D
	{
		Image image{};
		Owned<VkImageView> view;
	};

	const ShaftPrograms &m_programs;
	const glm::uvec3 m_cells;
	Cells3D m_light;
	Cells3D m_sample;
	std::array<Cells3D, kTurns> m_reach;
	Cells3D m_before;
	Owned<VkDescriptorPool> m_pool;
	std::array<VkDescriptorSet, kTurns> m_sets{};
	bool m_new{true};
};
} // namespace Jettison::Render
