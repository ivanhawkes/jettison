#include "vulkan/PlantRenderer.h"

#include <algorithm>
#include <array>
#include <bit>
#include <bitset>
#include <cmath>
#include <cstddef>
#include <format>
#include <span>
#include <stdexcept>
#include <string>
#include <tuple>
#include <utility>

#include <entt/entt.hpp>

#include <jettison/core/Log.h>
#include <jettison/jobs/WorkerPool.h>
#include <jettison/scene/Components.h>
#include <jettison/scene/Terrain.h>

#include "RenderLog.h"
#include "vulkan/MaterialCache.h"
#include "vulkan/Model.h"
#include "vulkan/ModelCache.h"

namespace Jettison::Render
{
namespace
{
// The draw's push constants, as Renderer's DrawPushConstants.
struct PlantPushConstants
{
	std::uint32_t materialOffset{0};
	std::uint32_t model{0};
	VkDeviceAddress plants{0};
};
static_assert(sizeof(PlantPushConstants) == 16);
static_assert(offsetof(PlantPushConstants, plants) == 8);

// As plant_data.glsl's PlantFrame.
struct GpuPlantFrame
{
	glm::vec4 moved{0.0f};
	VkDeviceAddress models{0};
	VkDeviceAddress tiles{0};
	VkDeviceAddress patches{0};
	VkDeviceAddress instances{0};
	VkDeviceAddress commands{0};
	VkDeviceAddress unused{0};
};
static_assert(sizeof(GpuPlantFrame) == 64);
static_assert(offsetof(GpuPlantFrame, models) == 16);

// As its PlantInstance and PlantCommand, which the GPU alone writes.
constexpr VkDeviceSize kInstanceBytes = 32;
constexpr VkDeviceSize kPatchCommandBytes = kPlantParts * sizeof(VkDrawIndexedIndirectCommand);

// The most patches a frame places, the nearest: 32 MB of plants a frame in flight.
constexpr std::size_t kMostPatches = 16'384;

// What the frame's lists start at, in patches, so that a walk does not make them again each few steps.
constexpr std::size_t kLeastPatches = 1'024;

// As plant_data.glsl's.
constexpr std::uint32_t kPlantByBiome = 0xFFFFFFFF;
constexpr std::uint32_t kBiomesAWord = 8;
constexpr std::uint32_t kChannelBits = 4;

// A kind's channel in each biome, four bits each, every bit for none.
using BiomeChannels = std::array<std::uint32_t, Geometry::kMostTerrainBiomes / kBiomesAWord>;
constexpr BiomeChannels kNowhere{0xFFFFFFFF, 0xFFFFFFFF};

using PlantKinds = std::bitset<Geometry::kMostPlantsByBiome>;


// The kinds that grow on a tile, by its ground's material.
PlantKinds KindsOf(std::span<const glm::vec4> parameters, std::size_t material)
{
	const std::size_t first = material + MaterialCache::kBlockParameters;
	if (first + kGroundKindsParameter >= parameters.size())
		return {};
	PlantKinds kinds{static_cast<std::uint32_t>(parameters[first + kGroundPlantsParameter].x)};
	const glm::vec4 &more = parameters[first + kGroundKindsParameter];
	for (int part = 0; part < glm::vec4::length(); ++part)
		kinds |= PlantKinds{static_cast<std::uint32_t>(more[part])}
		         << (Geometry::kPlantsAFloat * (static_cast<std::size_t>(part) + 1));
	return kinds;
}


// By the index's kinds. A list that names none of them, or is longer than there are channels for, is
// a file's fault and is passed over.
std::vector<BiomeChannels> ChannelsOf(const Geometry::TerrainIndex &index)
{
	std::vector<BiomeChannels> channels(index.plants.size(), kNowhere);
	const std::size_t biomes =
	    std::min(index.biomes ? index.biomes->size() : 0, Geometry::kMostTerrainBiomes);
	for (std::size_t biome = 0; biome < biomes; ++biome)
	{
		const std::vector<std::uint32_t> &plants = (*index.biomes)[biome].plants;
		for (std::size_t at = 0; at < std::min(plants.size(), Geometry::kMostBiomePlants); ++at)
			if (plants[at] < channels.size())
			{
				const auto shift = static_cast<std::uint32_t>(biome % kBiomesAWord * kChannelBits);
				std::uint32_t &word = channels[plants[at]][biome / kBiomesAWord];
				word &= ~(0xFu << shift);
				word |= static_cast<std::uint32_t>(at + Geometry::kBiomeChannels) << shift;
			}
	}
	return channels;
}


// The biomes a kind has a channel in, a bit each.
std::uint32_t BiomesOf(const BiomeChannels &channels)
{
	std::uint32_t biomes = 0;
	for (std::uint32_t biome = 0; biome < Geometry::kMostTerrainBiomes; ++biome)
		if (((channels[biome / kBiomesAWord] >> (biome % kBiomesAWord * kChannelBits)) & 0xFu) != 0xFu)
			biomes |= 1u << biome;
	return biomes;
}

constexpr VkBufferUsageFlags kAddressed =
    VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT;

// The structs an address is taken to are aligned to 16.
constexpr VkDeviceSize kAlignment = 16;
} // namespace


std::array<const Model *, kPlantLevels> PlantModelLevels(const ModelSet &set)
{
	const Model *pModel = set.Mesh(0);
	std::array<const Model *, kPlantLevels> levels{pModel};
	if (pModel == nullptr)
		return levels;
	if (!pModel->m_groupLods.empty())
		for (const std::unique_ptr<Model> &pMesh : set.meshes)
			if (pMesh != nullptr && !pMesh->m_groupLods.empty() &&
			    pMesh->m_levelGroup == pModel->m_levelGroup && pMesh->m_groupLevel < kPlantLevels)
				levels[pMesh->m_groupLevel] = pMesh.get();
	for (std::size_t level = 1; level < levels.size(); ++level)
		levels[level] = levels[level] != nullptr ? levels[level] : levels[level - 1];
	return levels;
}


PlantRenderer::PlantRenderer(
    std::shared_ptr<DeviceContext> pDeviceContext, PipelineCache &pipelines, ModelCache &models,
    MaterialCache &materials, std::uint32_t framesInFlight)
    : m_pDeviceContext{std::move(pDeviceContext)}, m_pipelines{pipelines}, m_models{models},
      m_materials{materials}, m_slots(framesInFlight)
{
	static_assert(sizeof(GpuPatch) == 16);
	static_assert(sizeof(GpuTile) == 32);
	static_assert(sizeof(GpuModel) == 112 + (16 * kPlantLevels * kPlantParts));
}


void PlantRenderer::Init(const Layouts &layouts, const RenderState &prepass, const RenderState &opaque)
{
	m_layouts = layouts;
	const std::array<VkDescriptorSetLayout, 2> sets{layouts.frame, layouts.textures};
	const VkPushConstantRange range{VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(VkDeviceAddress)};
	VkPipelineLayoutCreateInfo info{};
	info.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
	info.setLayoutCount = static_cast<std::uint32_t>(sets.size());
	info.pSetLayouts = sets.data();
	info.pushConstantRangeCount = 1;
	info.pPushConstantRanges = &range;
	VkPipelineLayout layout = VK_NULL_HANDLE;
	const VkDevice device = m_pDeviceContext->GetLogicalDevice();
	if (vkCreatePipelineLayout(device, &info, nullptr, &layout) != VK_SUCCESS)
		throw std::runtime_error("failed to create the plant placement's pipeline layout");
	m_pDeviceContext->SetDebugName(layout, "plant-placement-layout");
	m_ownPlaceLayout = Owned<VkPipelineLayout>{device, layout};
	m_placeLayout = m_ownPlaceLayout;
	m_placePipeline = m_pipelines.AskCompute("plant_place", m_placeLayout);

	const auto of = [&](const char *program, RenderState state, VkPipelineLayout used)
	{
		state.vertices = VertexLayout::Plant;
		state.cullMode = VK_CULL_MODE_NONE;
		return m_pipelines.Ask({.program = program, .state = state, .layout = used, .depthLaid = true});
	};
	m_prepassPipeline = of("plant_prepass", prepass, layouts.mesh);
	m_opaquePipeline = of("plant", opaque, layouts.mesh);
	if (layouts.rayMesh != VK_NULL_HANDLE)
		m_rayPipeline = of("plant_rays", opaque, layouts.rayMesh);
}


void PlantRenderer::Init(const PlantRenderer &first)
{
	m_layouts = first.m_layouts;
	m_placeLayout = first.m_placeLayout;
	m_placePipeline = first.m_placePipeline;
	m_prepassPipeline = first.m_prepassPipeline;
	m_opaquePipeline = first.m_opaquePipeline;
	m_rayPipeline = first.m_rayPipeline;
}


void PlantRenderer::Collect(
    std::uint32_t slot, PlantDetail detail, const entt::registry &registry, const CameraView &camera,
    const HeldCulling &from, double seconds, std::vector<glm::vec4> &parameters,
    Jobs::WorkerPool &workers)
{
	m_slot = slot;
	m_detail = detail;
	m_gpuModels.clear();
	m_tiles.clear();
	m_patches.clear();
	m_runs.clear();
	const PlantReach reach = ReachOf(m_detail);
	if (reach.distance <= 0.0f)
	{
		m_lastCamera.reset();
		return;
	}
	const Frustum frustum = ViewFrustum(from.camera, from.aspect);
	const glm::dvec3 moved = from.camera.position - camera.position;
	for (const auto [entity, terrain, transform] :
	     registry.view<const Scene::TerrainComponent, const Scene::TransformComponent>().each())
	{
		const Geometry::TerrainIndex &index = terrain.index;
		if (index.plants.empty())
			continue;
		const double side = double{index.spacing} * index.squares;
		float furthest = 0.0f;
		for (const Geometry::TerrainPlant &plant : index.plants)
			furthest = std::max(furthest, plant.distance * reach.distance);

		// The tiles near enough, whose ground is in, with the kinds each has any of, each corner from
		// where they are chosen.
		struct Near
		{
			std::uint32_t tile;
			PlantKinds kinds;
			glm::dvec3 corner;
			const Geometry::TerrainCluster *pCluster;
			std::vector<std::uint16_t> blocks;
		};
		std::vector<Near> near;
		for (const Geometry::TerrainCluster &cluster : index.clusters)
			for (const Geometry::TerrainTile &tile : cluster.tiles)
			{
				const glm::dvec3 corner =
				    transform.translation + Geometry::PlaceOf(index, tile) - from.camera.position;
				const double x = std::max({corner.x, -(corner.x + side), 0.0});
				const double z = std::max({corner.z, -(corner.z + side), 0.0});
				if ((x * x) + (z * z) > double{furthest} * double{furthest})
					continue;
				Scene::MeshComponent mesh;
				mesh.model = tile.model;
				const ModelSet *pSet = m_models.Resolve(mesh);
				const Model *pGround = pSet != nullptr ? pSet->Mesh(0) : nullptr;
				const auto *pBinding = pGround == nullptr || pGround->m_primitives.empty()
				                           ? nullptr
				                           : m_materials.Resolve(
				                                 pGround->m_primitives.front().material, *pGround,
				                                 seconds, parameters, 0.0);
				if (pBinding == nullptr)
					continue;
				const std::uint32_t material = pBinding->parameterOffset;
				const PlantKinds kinds = KindsOf(parameters, material);
				if (kinds.none())
					continue;
				near.push_back(
				    {static_cast<std::uint32_t>(m_tiles.size()), kinds, corner, &cluster,
				     Geometry::BiomeBlocksOf(tile, index.squares)});
				m_tiles.push_back(
				    {glm::vec4{glm::vec3{corner + moved}, static_cast<float>(side)},
				     {tile.row, tile.column, static_cast<std::int32_t>(material),
				      static_cast<std::int32_t>(index.squares)}});
			}

		// What is to be drawn of each kind's models, and then what of it is seen, on every core.
		struct Drawn
		{
			std::size_t kind;
			std::size_t which;
			std::array<const Model *, kPlantLevels> levels;
			PlantGrid grid;
			PlantStand stand;
			float across;
		};
		std::vector<Drawn> all;
		const std::vector<BiomeChannels> channels = ChannelsOf(index);
		for (std::size_t kind = 0; kind < std::min(index.plants.size(), Geometry::kMostPlantsByBiome);
		     ++kind)
		{
			const Geometry::TerrainPlant &plant = index.plants[kind];
			const PlantGrid grid =
			    PlantGridOf(plant.density, plant.models.size(), plant.clumps.x, side);
			for (std::size_t which = 0; which < plant.models.size(); ++which)
			{
				Scene::MeshComponent mesh;
				mesh.model = plant.models[which];
				const ModelSet *pSet = m_models.Resolve(mesh);
				const Model *pModel = pSet != nullptr ? pSet->Mesh(0) : nullptr;
				if (pModel == nullptr)
					continue;
				const std::array<const Model *, kPlantLevels> levels = PlantModelLevels(*pSet);
				// None of it until it and its materials are in, rather than white meanwhile.
				bool in = true;
				for (const Model *pLevel : levels)
				{
					in = pLevel->LevelsLoaded() != 0 && in;
					for (const ModelPrimitive &primitive : pLevel->m_primitives)
						in = (primitive.material.empty() || m_materials.Prefetch(primitive.material)) &&
						     in;
				}
				if (!in)
					continue;

				const float largest = PlantTallest(plant.scale.y, plant.vary.y);
				const float tall = pModel->m_top * largest;
				const float across =
				    (glm::length(glm::vec2{pModel->m_bounds.center.x, pModel->m_bounds.center.z}) +
				     pModel->m_bounds.radius);
				PlantStand stand;
				stand.side = side;
				stand.tall = double{tall};
				stand.reach = double{std::max(across * largest * kPlantBroadest, tall)};
				stand.distance = double{plant.distance * reach.distance};
				stand.levels = plant.levels;
				all.push_back({kind, which, levels, grid, stand, across});
			}
		}

		m_seen.resize(std::max(m_seen.size(), all.size()));
		workers.ParallelFor(
		    all.size(), 1,
		    [&](std::size_t begin, std::size_t end)
		    {
			    std::vector<SeenPatch> patches;
			    for (std::size_t at = begin; at < end; ++at)
			    {
				    std::vector<Seen> &seen = m_seen[at];
				    seen.clear();
				    PlantStand stand = all[at].stand;
				    const std::uint32_t biomes = BiomesOf(channels[all[at].kind]);
				    for (const Near &tile : near)
				    {
					    if (!tile.kinds.test(all[at].kind))
						    continue;
					    stand.corner = tile.corner;
					    stand.lowest = double{tile.pCluster->lowest};
					    stand.highest = double{tile.pCluster->highest};
					    patches.clear();
					    SeePatches(all[at].grid, stand, frustum, patches);
					    for (const SeenPatch &patch : patches)
						    if (tile.blocks.empty() ||
						        PatchHas(all[at].grid, patch, tile.blocks, index.squares, biomes))
							    seen.push_back({patch, tile.tile});
				    }
				    std::ranges::sort(
				        seen,
				        [](const Seen &a, const Seen &b)
				        {
					        return std::tuple{a.patch.away, a.tile, a.patch.cells} <
					               std::tuple{b.patch.away, b.tile, b.patch.cells};
				        });
			    }
		    });

		for (std::size_t at = 0; at < all.size(); ++at)
		{
			const auto &[kind, which, levels, grid, stand, across] = all[at];
			const Geometry::TerrainPlant &plant = index.plants[kind];
			std::vector<Seen> &seen = m_seen[at];
			if (seen.empty())
				continue;
			const std::size_t left = kMostPatches - m_patches.size();
			if (seen.size() > left)
			{
				if (!std::exchange(m_tooMany, true))
					Core::Log(
					    Core::Severity::Warning, kRender,
					    "over {} patches of plants are in view: the furthest of '{}' are left out",
					    kMostPatches, plant.name);
				seen.resize(left);
				if (left == 0)
					continue;
			}

			const auto modelIndex = static_cast<std::uint32_t>(m_gpuModels.size());
			GpuModel &model = m_gpuModels.emplace_back();
			model.size = {plant.scale, std::tan(glm::radians(plant.lean)), plant.clumps.y};
			model.look = {plant.tint, plant.through, plant.sway, levels[0]->m_top};
			model.reach = {plant.distance * reach.distance, reach.density, across, 0.0f};
			model.grid = {
			    PlantSeed(plant.name, which), grid.cells, grid.clumps,
			    index.biomes ? kPlantByBiome : static_cast<std::uint32_t>(kind)};
			model.dry = plant.dry;
			model.vary = {plant.vary.y, plant.grouped ? 1.0f : 0.0f, plant.young, 0.0f};
			model.field = {
			    PlantSeed(plant.name, kMostPlantModels),
			    static_cast<std::uint32_t>(std::max(std::lround(side / double{plant.vary.x}), 1L)),
			    channels[kind][0], channels[kind][1]};

			// The nearest first, and so by level: a run of the patches at each, its buffers its own.
			for (std::uint32_t level = 0; level < kPlantLevels; ++level)
			{
				const Model &drawn = *levels[level];
				const auto first = static_cast<std::uint32_t>(m_patches.size());
				for (const Seen &one : seen)
					if (one.patch.level == level)
						m_patches.push_back({one.tile, modelIndex, one.patch.cells, level});
				const auto patches = static_cast<std::uint32_t>(m_patches.size()) - first;
				if (patches == 0)
					continue;
				m_materials.EnsureModel(drawn, seconds, parameters, 0.0);
				m_models.WantLevels(drawn, static_cast<std::uint32_t>(drawn.m_lods.size()));
				const ModelLod &lod = drawn.m_lods[drawn.FinestLoaded()];
				Run run{&drawn, first, patches, modelIndex};
				run.parts = std::min<std::uint32_t>(lod.primitiveCount, std::uint32_t{kPlantParts});
				for (std::uint32_t part = 0; part < run.parts; ++part)
				{
					const std::uint32_t primitive = lod.firstPrimitive + part;
					run.materials[part] =
					    m_materials.Ensure(drawn, drawn.MaterialPrimitive(primitive)).parameterOffset;
					model.parts[(level * kPlantParts) + part] = {
					    drawn.m_primitives[primitive].indexCount,
					    drawn.m_primitives[primitive].firstIndex, 0, 0};
				}
				m_runs.push_back(run);
			}
		}
	}
	if (!m_runs.empty())
		Upload(m_slots[slot], camera);
	m_lastCamera = camera.position;
}


void PlantRenderer::Fit(
    Buffer &buffer, VkDeviceSize bytes, VkBufferUsageFlags usage, MemoryUse use, const char *name)
{
	if (buffer.size >= bytes)
		return;

	// The slot's fence has been waited on, so no frame reads the one it had.
	buffer = {};
	buffer = m_pDeviceContext->CreateBuffer(
	    bytes, usage, use, std::format("{}-{}", name, m_slot), kAlignment);
}


void PlantRenderer::Upload(Slot &slot, const CameraView &camera)
{
	const VkDeviceSize patches = std::bit_ceil(std::max(m_patches.size(), kLeastPatches));
	const VkDeviceSize models = sizeof(GpuPlantFrame);
	const VkDeviceSize tiles = models + (m_gpuModels.size() * sizeof(GpuModel));
	const VkDeviceSize first = tiles + (m_tiles.size() * sizeof(GpuTile));
	Fit(slot.frame, std::bit_ceil(first + (patches * sizeof(GpuPatch))), kAddressed, MemoryUse::Upload,
	    "plants");
	Fit(slot.instances, patches * kPlantPatchPlants * kInstanceBytes, kAddressed, MemoryUse::Device,
	    "plant-instances");
	Fit(slot.commands, patches * kPatchCommandBytes, kAddressed | VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT,
	    MemoryUse::Device, "plant-commands");

	const VkDeviceAddress start = m_pDeviceContext->GetBufferAddress(slot.frame);
	GpuPlantFrame frame;
	frame.moved = glm::vec4{glm::vec3{camera.position - m_lastCamera.value_or(camera.position)}, 0.0f};
	frame.models = start + models;
	frame.tiles = start + tiles;
	frame.patches = start + first;
	frame.instances = m_pDeviceContext->GetBufferAddress(slot.instances);
	frame.commands = m_pDeviceContext->GetBufferAddress(slot.commands);
	m_pDeviceContext->WriteBuffer(slot.frame, &frame, sizeof frame);
	m_pDeviceContext->WriteBuffer(
	    slot.frame, m_gpuModels.data(), m_gpuModels.size() * sizeof(GpuModel), models);
	m_pDeviceContext->WriteBuffer(slot.frame, m_tiles.data(), m_tiles.size() * sizeof(GpuTile), tiles);
	m_pDeviceContext->WriteBuffer(
	    slot.frame, m_patches.data(), m_patches.size() * sizeof(GpuPatch), first);
}


void PlantRenderer::RecordPlacement(
    VkCommandBuffer commandBuffer, VkDescriptorSet frame, VkDescriptorSet textures) const
{
	if (m_runs.empty())
		return;
	const std::array<VkDescriptorSet, 2> sets{frame, textures};
	vkCmdBindPipeline(commandBuffer, VK_PIPELINE_BIND_POINT_COMPUTE, m_placePipeline);
	vkCmdBindDescriptorSets(
	    commandBuffer, VK_PIPELINE_BIND_POINT_COMPUTE, m_placeLayout, 0,
	    static_cast<std::uint32_t>(sets.size()), sets.data(), 0, nullptr);
	const VkDeviceAddress plants = m_pDeviceContext->GetBufferAddress(m_slots[m_slot].frame);
	vkCmdPushConstants(
	    commandBuffer, m_placeLayout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof plants, &plants);
	vkCmdDispatch(commandBuffer, static_cast<std::uint32_t>(m_patches.size()), 1, 1);

	VkMemoryBarrier2 placed{};
	placed.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER_2;
	placed.srcStageMask = VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT;
	placed.srcAccessMask = VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT;
	placed.dstStageMask = VK_PIPELINE_STAGE_2_DRAW_INDIRECT_BIT | VK_PIPELINE_STAGE_2_VERTEX_SHADER_BIT;
	placed.dstAccessMask = VK_ACCESS_2_INDIRECT_COMMAND_READ_BIT | VK_ACCESS_2_SHADER_STORAGE_READ_BIT;
	VkDependencyInfo dependency{};
	dependency.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO;
	dependency.memoryBarrierCount = 1;
	dependency.pMemoryBarriers = &placed;
	vkCmdPipelineBarrier2(commandBuffer, &dependency);
}


void PlantRenderer::RecordPrepass(VkCommandBuffer commandBuffer) const
{
	RecordRuns(commandBuffer, m_prepassPipeline, m_layouts.mesh);
}


void PlantRenderer::RecordOpaque(VkCommandBuffer commandBuffer, bool rays) const
{
	RecordRuns(
	    commandBuffer, rays ? m_rayPipeline : m_opaquePipeline,
	    rays ? m_layouts.rayMesh : m_layouts.mesh);
}


void PlantRenderer::RecordRuns(
    VkCommandBuffer commandBuffer, VkPipeline pipeline, VkPipelineLayout layout) const
{
	if (m_runs.empty())
		return;
	const Slot &slot = m_slots[m_slot];
	const VkDeviceAddress plants = m_pDeviceContext->GetBufferAddress(slot.frame);
	vkCmdBindPipeline(commandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline);
	for (const Run &run : m_runs)
	{
		const VkDeviceSize offset = 0;
		vkCmdBindVertexBuffers(commandBuffer, 0, 1, &run.pModel->m_vertexBuffer.handle, &offset);
		vkCmdBindIndexBuffer(commandBuffer, run.pModel->m_indexBuffer.handle, 0, VK_INDEX_TYPE_UINT32);
		for (std::uint32_t part = 0; part < run.parts; ++part)
		{
			const PlantPushConstants push{run.materials[part], run.model, plants};
			vkCmdPushConstants(commandBuffer, layout, m_layouts.pushStages, 0, sizeof push, &push);
			vkCmdDrawIndexedIndirect(
			    commandBuffer, slot.commands.handle,
			    (run.firstPatch * kPatchCommandBytes) + (part * sizeof(VkDrawIndexedIndirectCommand)),
			    run.patches, static_cast<std::uint32_t>(kPatchCommandBytes));
		}
	}
}
} // namespace Jettison::Render
