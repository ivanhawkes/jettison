#pragma once

#include <vulkan/vulkan.h>

#include <cstdint>
#include <memory>
#include <optional>
#include <vector>

#include <entt/entt.hpp>
#include <glm/glm.hpp>

#include <jettison/render/Probes.h>

#include "vulkan/DeviceContext.h"
#include "vulkan/Owned.h"
#include "vulkan/PipelineCache.h"

namespace Jettison::Render
{
// The scene's probes on the device (docs/rendering.md, "Rooms lit by probes"): their two atlases, which
// the frame's set names whether or not there are any, and the program that fills them by rays, where
// there are rays: a part a frame, from when the scene's models are in. A scene with no volume, and a
// device with no rays, reads none.
class ProbeField
{
  public:
	ProbeField(std::shared_ptr<DeviceContext> pDeviceContext, std::uint32_t framesInFlight);

	ProbeField(const ProbeField &) = delete;

	ProbeField &operator=(const ProbeField &) = delete;

	// The programs that fill them, on a device that traces rays: against the frame's set, the texture
	// table's and the rays'; two, or the one of RendererOptions::oneStepProbes.
	void AskFill(
	    PipelineCache &pipelines, VkDescriptorSetLayout frame, VkDescriptorSetLayout textures,
	    VkDescriptorSetLayout rays, bool oneStep);

	// The frame's volumes, those within the rays' range of the camera; and whether they are to be
	// filled, as they are when one is new or another size, and when the scene is another. True where
	// the atlases were made again, which waits for the device: every frame's set is to be written
	// again.
	bool Place(const entt::registry &registry, const glm::dvec3 &camera, std::uint64_t scene);

	// Fills them again.
	void Ask()
	{
		m_asked = true;
	}

	// Whether they are to be filled, for all that is left of it.
	bool Wanting() const
	{
		return m_fill.Filling();
	}

	// The scene's volumes, as Place found them.
	const std::vector<ProbeVolume> &Placed() const
	{
		return m_placed;
	}

	// Something their rays meet, or are lit by, has changed: those filled follow it, for as long as
	// Keeping says, where the frames after give them rounds to.
	void Stir()
	{
		m_stirred = true;
		m_keep.Stir();
	}

	bool Keeping() const
	{
		return !m_fill.Filling() && !m_keep.Resting();
	}

	// Whether the scene's volumes are placed and none of them waits to be filled.
	bool Settled(const entt::registry &registry, std::uint64_t scene) const;

	// The frame's part of the filling, where it is to do one (fills), or the rounds of keeping up those
	// filled; and its volumes into the slot's buffer. Returns what frame.glsl's probes has but for the
	// lights: how many volumes are read, and their layer.
	glm::uvec2 Write(
	    std::uint32_t slot, const glm::dvec3 &camera, bool fills, const ProbeUpkeep &upkeep);

	// The probes given rays by what Write planned.
	std::uint32_t Traced() const;

	// At the head of a frame's commands: the atlases readied, where they are new.
	void RecordNew(VkCommandBuffer commandBuffer);

	// What Write planned, if anything.
	void Record(
	    VkCommandBuffer commandBuffer, VkDescriptorSet frame, VkDescriptorSet textures,
	    VkDescriptorSet rays) const;

	VkDescriptorImageInfo Light() const
	{
		return {m_sampler, m_light.view, VK_IMAGE_LAYOUT_GENERAL};
	}

	VkDescriptorImageInfo Distances() const
	{
		return {m_sampler, m_distances.view, VK_IMAGE_LAYOUT_GENERAL};
	}

	VkDescriptorBufferInfo Volumes(std::uint32_t slot) const
	{
		return {m_volumes.at(slot).handle, 0, m_volumes.at(slot).size};
	}

  private:
	struct Atlas
	{
		Image image{};
		Owned<VkImageView> view;
	};

	// The atlases for so many probes, whose texels are nothing yet.
	void Make(std::uint32_t probes);

	void WriteSet() const;

	// Probes given rays by what one layer holds, into another.
	struct Run
	{
		ProbeFillPush push;
		std::uint32_t probes{0};
	};

	// Runs of probes, none of which reads what another writes.
	void RecordRays(VkCommandBuffer commandBuffer, std::vector<Run> runs) const;

	bool Made() const
	{
		return m_pipeline.Made() && (!m_gather || m_gather->Made());
	}

	// A round's probes, copied from the layer they were worked out in to the one that is read.
	void RecordCopies(VkCommandBuffer commandBuffer, const std::vector<ProbeKeep::Part> &round) const;

	std::shared_ptr<DeviceContext> m_pDeviceContext;
	Owned<VkSampler> m_sampler;
	Owned<VkDescriptorSetLayout> m_setLayout;
	Owned<VkDescriptorPool> m_pool;
	Owned<VkPipelineLayout> m_layout;

	// What fills them whole, or their rays alone, whose light the second works out.
	PipelineRef m_pipeline;
	std::optional<PipelineRef> m_gather;

	// The light the rays brought, between the two.
	Buffer m_brought;
	VkDescriptorSet m_set{VK_NULL_HANDLE};
	Atlas m_light;
	Atlas m_distances;
	std::uint32_t m_rows{0};
	bool m_new{false};

	// By frame in flight: the volumes read, then those being filled.
	std::vector<Buffer> m_volumes;

	std::vector<ProbeVolume> m_placed;
	std::vector<ProbeVolume> m_near;

	// Those whose probes the layer shown holds, and those the layer being filled will.
	std::vector<ProbeVolume> m_shown;
	std::vector<ProbeVolume> m_coming;
	ProbeFill m_fill;
	std::optional<ProbeFill::Part> m_part;
	ProbeKeep m_keep;
	std::vector<std::vector<ProbeKeep::Part>> m_rounds;

	// Something changed since the filling under way began.
	bool m_stirred{false};
	std::optional<std::uint64_t> m_scene;
	bool m_asked{false};
	std::uint32_t m_leftOut{0};
	std::uint32_t m_frames{0};
};
} // namespace Jettison::Render
