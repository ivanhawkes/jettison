#pragma once

#include <vulkan/vulkan.h>

#include <entt/entity/fwd.hpp>
#include <glm/glm.hpp>

#include <array>
#include <cstdint>
#include <memory>
#include <optional>
#include <vector>

#include <jettison/render/Camera.h>
#include <jettison/render/Culling.h>
#include <jettison/render/Plants.h>

#include "vulkan/DeviceContext.h"
#include "vulkan/Owned.h"
#include "vulkan/PipelineCache.h"

namespace Jettison::Jobs
{
class WorkerPool;
}

namespace Jettison::Render
{
class MaterialCache;
class Model;
class ModelCache;
struct ModelSet;

// The model each of a plant's levels is drawn by: its file's first mesh, and the authored levels that
// is one of (docs/rendering.md, "Authored levels"), a level the file has not being the one before it.
std::array<const Model *, kPlantLevels> PlantModelLevels(const ModelSet &set);

// A terrain's plants on the device (docs/rendering.md, "Plants"): each frame the patches of their grids
// near the camera, a compute pass that stands the plants of each on the ground there, culled, and an
// indirect draw a patch in the depth prepass and in the opaque pass. It makes nothing until a terrain
// has plants and they are on.
//
// Destroyed once no frame in flight reads what it holds.
class PlantRenderer
{
  public:
	// The renderer's own, which outlive it: the frame's and the texture table's set layouts, the mesh
	// programs' pipeline layout and its push constants' stages, and that with the rays' set, null where
	// nothing traces.
	struct Layouts
	{
		VkDescriptorSetLayout frame{VK_NULL_HANDLE};
		VkDescriptorSetLayout textures{VK_NULL_HANDLE};
		VkPipelineLayout mesh{VK_NULL_HANDLE};
		VkPipelineLayout rayMesh{VK_NULL_HANDLE};
		VkShaderStageFlags pushStages{0};
	};

	PlantRenderer(
	    std::shared_ptr<DeviceContext> pDeviceContext, PipelineCache &pipelines, ModelCache &models,
	    MaterialCache &materials, std::uint32_t framesInFlight);

	// The states are the depth prepass's and the opaque pass's for a surface whose depth is laid.
	void Init(const Layouts &layouts, const RenderState &prepass, const RenderState &opaque);

	// As that of another view, whose pipelines it has, and its layout while that lives.
	void Init(const PlantRenderer &first);

	// The frame's plants, for its slot, whose last frame is done: once the frame's draws have placed
	// their materials, and before the parameters are uploaded, which the plants' own are added to. What
	// there is of them is chosen from the one view and seen by the camera, which are the same but while
	// the culling is held.
	void Collect(
	    std::uint32_t slot, PlantDetail detail, const entt::registry &registry,
	    const CameraView &camera, const HeldCulling &from, double seconds,
	    std::vector<glm::vec4> &parameters, Jobs::WorkerPool &workers);

	// How many times a kind's own distance it is drawn to in the frame, nought for none drawn: what the
	// ground under them is darkened by (ground.glsl).
	float Distance() const
	{
		return m_runs.empty() ? 0.0f : ReachOf(m_detail).distance;
	}

	std::uint32_t Patches() const
	{
		return static_cast<std::uint32_t>(m_patches.size());
	}

	// Outside a rendering, after the depth pyramid.
	void RecordPlacement(
	    VkCommandBuffer commandBuffer, VkDescriptorSet frame, VkDescriptorSet textures) const;

	// Within a rendering whose sets are bound by the mesh programs' layout.
	void RecordPrepass(VkCommandBuffer commandBuffer) const;

	void RecordOpaque(VkCommandBuffer commandBuffer, bool rays) const;

  private:
	// As plant_data.glsl's PlantPatch.
	struct GpuPatch
	{
		std::uint32_t tile{0};
		std::uint32_t model{0};
		std::uint32_t cells{0};
		std::uint32_t level{0};
	};
	struct GpuTile
	{
		glm::vec4 corner{0.0f};
		glm::ivec4 place{0};
	};
	struct GpuModel
	{
		glm::vec4 size{0.0f};
		glm::vec4 look{0.0f};
		glm::vec4 reach{0.0f};
		glm::uvec4 grid{0};
		glm::vec4 dry{0.0f};
		glm::vec4 vary{0.0f};
		glm::uvec4 field{0u};
		std::array<glm::uvec4, kPlantLevels * kPlantParts> parts{};
	};

	// The patches of one model, front to back.
	struct Run
	{
		const Model *pModel{nullptr};
		std::uint32_t firstPatch{0};
		std::uint32_t patches{0};
		std::uint32_t model{0};

		// Of each of its parts, its material's block.
		std::array<std::uint32_t, kPlantParts> materials{};
		std::uint32_t parts{0};
	};
	struct Seen
	{
		SeenPatch patch;
		std::uint32_t tile{0};
	};
	struct Slot
	{
		Buffer frame;
		Buffer instances;
		Buffer commands;
	};

	// The buffer, made again where it is smaller.
	void Fit(
	    Buffer &buffer, VkDeviceSize bytes, VkBufferUsageFlags usage, MemoryUse use, const char *name);

	void Upload(Slot &slot, const CameraView &camera);

	void RecordRuns(VkCommandBuffer commandBuffer, VkPipeline pipeline, VkPipelineLayout layout) const;

	std::shared_ptr<DeviceContext> m_pDeviceContext;
	PipelineCache &m_pipelines;
	ModelCache &m_models;
	MaterialCache &m_materials;
	Layouts m_layouts;
	Owned<VkPipelineLayout> m_ownPlaceLayout;
	VkPipelineLayout m_placeLayout{VK_NULL_HANDLE};
	PipelineRef m_placePipeline;
	PipelineRef m_prepassPipeline;
	PipelineRef m_opaquePipeline;
	PipelineRef m_rayPipeline;

	// The last frame's.
	PlantDetail m_detail{PlantDetail::Off};

	std::optional<glm::dvec3> m_lastCamera;

	std::vector<Slot> m_slots;
	std::uint32_t m_slot{0};
	std::vector<GpuModel> m_gpuModels;
	std::vector<GpuTile> m_tiles;
	std::vector<GpuPatch> m_patches;
	std::vector<Run> m_runs;
	// A model of a kind's each, kept for their room.
	std::vector<std::vector<Seen>> m_seen;
	bool m_tooMany{false};
};
} // namespace Jettison::Render
