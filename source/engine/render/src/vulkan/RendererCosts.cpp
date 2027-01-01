#include "vulkan/Renderer.h"

#include "vulkan/MaterialCache.h"
#include "vulkan/Model.h"
#include "vulkan/ModelCache.h"
#include "vulkan/RayScene.h"

#include <glm/common.hpp>
#include <glm/packing.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <map>
#include <memory>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>

#include <jettison/animation/Components.h>
#include <jettison/scene/Components.h>
#include <jettison/scene/Scene.h>

// The renderer's views of cost (docs/rendering.md, "The views of cost").
namespace Jettison::Render
{
namespace
{
namespace Glsl
{
using namespace glm;
#include "cost.glsl"
} // namespace Glsl

static_assert(Glsl::kCostTexels == static_cast<std::uint32_t>(DebugView::Texels));
static_assert(Glsl::kCostTexelsAMetre == static_cast<std::uint32_t>(DebugView::TexelsAMetre));
static_assert(Glsl::kCostTexelsEver == static_cast<std::uint32_t>(DebugView::TexelsEver));
static_assert(Glsl::kCostTriangles == static_cast<std::uint32_t>(DebugView::Triangles));
static_assert(Glsl::kCostTrianglesAMetre == static_cast<std::uint32_t>(DebugView::TrianglesAMetre));
static_assert(Glsl::kCostLevels == static_cast<std::uint32_t>(DebugView::Levels));
static_assert(Glsl::kCostSteps == kCostSteps);

// cost.glsl's Costs, std430.
struct GpuCosts
{
	std::array<glm::vec4, kCostSteps> ramp{};
	glm::vec4 unmeasured{0.0f};
	glm::vec4 mark{0.0f};
	VkDeviceAddress words{0};
	VkDeviceAddress under{0};
	glm::uvec2 pointer{0u};
	std::uint32_t view{0};
	std::uint32_t unused{0};
	VkDeviceAddress draws{0};
	glm::uvec2 unusedToo{0u};
	glm::vec4 oneLevel{0.0f};
};
static_assert(sizeof(GpuCosts) == 176);
static_assert(offsetof(GpuCosts, unmeasured) == 80);
static_assert(offsetof(GpuCosts, mark) == 96);
static_assert(offsetof(GpuCosts, words) == 112);
static_assert(offsetof(GpuCosts, under) == 120);
static_assert(offsetof(GpuCosts, pointer) == 128);
static_assert(offsetof(GpuCosts, view) == 136);
static_assert(offsetof(GpuCosts, draws) == 144);
static_assert(offsetof(GpuCosts, oneLevel) == 160);

// cost.glsl's CostUnder, std430.
struct GpuCostUnder
{
	std::uint32_t draw{0};
	std::uint32_t object{0};
	std::uint32_t element{0};
	float amount{0.0f};
};
static_assert(sizeof(GpuCostUnder) == 16);
static_assert(offsetof(GpuCostUnder, amount) == 12);

// cost.glsl's CostDraw, std430.
struct GpuCostDraw
{
	float triangles{0.0f};
	std::uint32_t flags{0};
	std::uint32_t level{0};
	std::uint32_t levels{1};
};
static_assert(sizeof(GpuCostDraw) == 16);
static_assert(offsetof(GpuCostDraw, flags) == 4);
static_assert(offsetof(GpuCostDraw, level) == 8);
static_assert(offsetof(GpuCostDraw, levels) == 12);

// How much nearer than they are the triangles that a geometry stage handed on are taken to be: a device
// may set one up from another of its corners than the prepass did, which moves its depths by a few of
// their last bits.
constexpr float kCostDepthBias = 16.0f;
constexpr float kCostSlopeBias = 0.01f;

constexpr const char *kCostProgram = "cost";
constexpr VkBufferUsageFlags kByAddress =
    VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT;
constexpr glm::uvec2 kNowhere{~0u};


void OrderMemory(
    VkCommandBuffer commandBuffer, VkPipelineStageFlags2 from, VkAccessFlags2 wrote,
    VkPipelineStageFlags2 to, VkAccessFlags2 uses)
{
	VkMemoryBarrier2 barrier{};
	barrier.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER_2;
	barrier.srcStageMask = from;
	barrier.srcAccessMask = wrote;
	barrier.dstStageMask = to;
	barrier.dstAccessMask = uses;
	VkDependencyInfo dependency{};
	dependency.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO;
	dependency.memoryBarrierCount = 1;
	dependency.pMemoryBarriers = &barrier;
	vkCmdPipelineBarrier2(commandBuffer, &dependency);
}


// Of a tree, its parts' where they stand in it; and none of a level of detail an artist made but the
// finest.
std::uint64_t FinestTriangles(const Model *pModel)
{
	if (pModel == nullptr || pModel->m_groupLevel != 0)
		return 0;
	std::uint64_t triangles = 0;
	for (const Model *pPart : pModel->m_parts)
		triangles += FinestTriangles(pPart) * std::max<std::size_t>(pPart->m_places.size(), 1);
	if (pModel->m_parts.empty() && !pModel->m_lods.empty())
		for (std::uint32_t index = 0; index < pModel->m_lods.front().primitiveCount; ++index)
			triangles += pModel->m_primitives[index].indexCount / 3;
	return triangles;
}


// How deep the hierarchy of a model's meshlets is: each of them is at a level of its own.
std::uint32_t MeshletLevels(const Model &model)
{
	float deepest = 0.0f;
	if (model.m_meshletTables)
		for (const GpuMeshletGroup &group : model.m_meshletTables->groups)
			deepest = std::max(deepest, group.error.w);
	return static_cast<std::uint32_t>(deepest) + 1;
}


// The level of detail a batch is drawn at, the finest 0, and of how many (GpuCostDraw).
struct LevelOf
{
	std::uint32_t level{0};
	std::uint32_t levels{1};
};
LevelOf LevelOfBatch(const BatchKey &key)
{
	const Model &model = *key.model;
	if (!model.m_groupLods.empty())
		return {model.m_groupLevel, static_cast<std::uint32_t>(model.m_groupLods.size())};
	if (!key.meshlets)
		return {key.lod, static_cast<std::uint32_t>(model.m_lods.size())};

	// A tree's own meshlets are what its parts are changed for, and go on from theirs.
	LevelOf of{0, MeshletLevels(model)};
	for (const Model *pPart : model.m_parts)
		of.level = std::max(of.level, MeshletLevels(*pPart));
	of.levels += of.level + (model.m_places.empty() ? 0 : 1);
	return of;
}


// Of the views whose pass paints the whole frame after the debug lines were drawn into it.
bool HidesLines(DebugView view)
{
	return PaintsOver(view) || view == DebugView::Motion;
}
} // namespace


std::vector<TextureUse> Renderer::TextureUses() const
{
	return m_pMaterials->TextureUses();
}


SceneCosts Renderer::MeasureScene(const Scene::Scene &scene) const
{
	SceneCosts measured;
	MaterialCache::NamedBytes everyTexture;
	std::map<std::pair<const ModelSet *, std::string>, std::size_t> places;
	std::unordered_map<const Model *, const ModelSet *> owners;
	const auto add = [&](entt::entity entity, const Scene::MeshComponent &mesh,
	                     const Animation::SkeletonComponent *pPose, std::uint64_t count)
	{
		const ModelSet *pSet = m_pModels->Loaded(mesh);
		if (pSet == nullptr || count == 0 || (!mesh.shape && pPose == nullptr))
			return;
		const auto [place, isNew] = places.try_emplace({pSet, mesh.material}, measured.things.size());
		if (isNew)
		{
			ThingCost &thing = measured.things.emplace_back();
			thing.model = mesh.shape ? pSet->Mesh(0)->Name() : mesh.model;
			thing.material = mesh.material;
			MaterialCache::NamedBytes textures;
			if (!mesh.material.empty())
				m_pMaterials->AddTextures(mesh.material, textures);
			for (const std::unique_ptr<Model> &pModel : pSet->meshes)
			{
				if (!pModel)
					continue;
				owners.emplace(pModel.get(), pSet);
				if (m_pRays)
					thing.costs.structureBytes += m_pRays->BytesOf(*pModel);
				if (!mesh.material.empty())
					continue;
				m_pMaterials->AddTextures(*pModel, textures);
				m_pMaterials->AddTextures(pModel->m_pictures, textures);
				for (const ModelPrimitive &primitive : pModel->m_primitives)
					m_pMaterials->AddTextures(primitive.material, textures);
			}
			for (const auto &[name, bytes] : textures)
				thing.costs.textureBytes += bytes;
			everyTexture.merge(textures);
		}
		ThingCost &thing = measured.things[place->second];
		thing.count += count;
		if (thing.entities.empty() || thing.entities.back() != entity)
			thing.entities.push_back(entity);
		std::uint64_t triangles = 0;
		if (mesh.shape)
			triangles = FinestTriangles(pSet->Mesh(0));
		else
			for (const Animation::MeshPose &node : pPose->meshes)
				triangles += FinestTriangles(pSet->Mesh(node.mesh));
		thing.costs.triangles += triangles * count;
	};
	const entt::registry &registry = scene.Registry();
	for (const auto [entity, mesh] :
	     registry.view<const Scene::MeshComponent>(entt::exclude<Scene::HiddenComponent>).each())
		add(entity, mesh, registry.try_get<Animation::SkeletonComponent>(entity), 1);
	for (const auto [entity, still] :
	     registry.view<const Scene::StillThingsComponent>(entt::exclude<Scene::HiddenComponent>).each())
		for (const Scene::StillModel &model : still.models)
		{
			Scene::MeshComponent mesh;
			mesh.model = model.model;
			add(entity, mesh, &model.pose,
			    static_cast<std::uint64_t>(std::ranges::count_if(
			        *model.places,
			        [](const Scene::StillPlace &place) { return place != Scene::kTakenOut; })));
		}

	// Whose the last frame's draws were. A model or a material let go since is known by its address
	// alone, and by none of these.
	const auto count = [&](const DrawBatch &batch)
	{
		const auto owner = owners.find(batch.key.model);
		const auto *pNamed = static_cast<const MaterialBinding *>(batch.key.material);
		const std::string material{
		    pNamed != nullptr ? m_pMaterials->MaterialOf(pNamed) : std::string_view{}};
		if (owner == owners.end() || material.empty() != (pNamed == nullptr))
		{
			++measured.all.draws;
			return;
		}
		std::uint64_t draws = 0;
		const ModelLod &lod = batch.key.model->m_lods[batch.key.lod];
		for (std::uint32_t index = 0; index < lod.primitiveCount; ++index)
			if (batch.key.primitives == BatchPrimitives::All ||
			    CostMaterial(batch, lod.firstPrimitive + index).transparent ==
			        (batch.key.primitives == BatchPrimitives::Transparent))
				++draws;
		measured.all.draws += draws;
		if (const auto place = places.find({owner->second, material}); place != places.end())
			measured.things[place->second].costs.draws += draws;
	};
	for (const DrawBatch &batch : m_view.viewBatches)
		count(batch);
	for (const SortedBatch &sorted : m_view.transparentBatches)
		if (sorted.particles)
			++measured.all.draws;
		else
			count(sorted.batch);
	for (const auto &[name, bytes] : everyTexture)
		measured.all.textureBytes += bytes;
	for (const ThingCost &thing : measured.things)
		measured.all.triangles += thing.costs.triangles;
	measured.all.structureBytes =
	    m_frameStats.rayModelBytes + m_frameStats.rayDeformedBytes + m_frameStats.rayTopBytes;
	return measured;
}


void Renderer::PlanCosts()
{
	if (const bool planned = HidesLines(m_debugView); planned != std::exchange(m_costsPlanned, planned))
		CompilePlans();
	if (!IsCostView(m_debugView))
	{
		m_costAtPointer.reset();
		return;
	}
	if (VkPipeline{m_costPipeline} != VK_NULL_HANDLE)
		return;

	// Where the frame laid its depth; and both faces, since a pixel whose depth a back face laid shows
	// that.
	RenderState state;
	state.cullMode = VK_CULL_MODE_NONE;
	state.depthCompare = VK_COMPARE_OP_GREATER_OR_EQUAL;
	state.depthBiasConstant = kCostDepthBias;
	state.depthBiasSlope = kCostSlopeBias;
	state.depthWrite = false;
	state.colorFormat = kHdrFormat;
	state.depthFormat = m_depthFormat;
	state.stencilFormat = m_depthFormat;
	m_costPipeline = m_pPipelines->Ask({kCostProgram, state, m_meshLayout});
	if (m_meshlets)
	{
		RenderState meshlets = state;
		meshlets.vertices = VertexLayout::Meshlets;
		meshlets.depthCompare = VK_COMPARE_OP_EQUAL;
		meshlets.depthBiasConstant = meshlets.depthBiasSlope = 0.0f;
		m_costMeshletPipeline = m_pPipelines->Ask({kCostProgram, meshlets, m_meshLayout});
	}
	state.cullMode = VK_CULL_MODE_BACK_BIT;
	m_costFrontsPipeline = m_pPipelines->Ask({kCostProgram, state, m_meshLayout});
	if (m_pPipelines->Settled())
		m_pPipelines->Wait();
}


void Renderer::MakeCosts(FrameData &frame)
{
	if (IsCostView(m_debugView))
		EnsureCapacity(frame.costs.constants, sizeof(GpuCosts), kByAddress, "costs");
}


void Renderer::WriteCosts(FrameData &frame, const std::vector<SceneDrawCommand> &draws)
{
	if (!IsCostView(m_debugView))
		return;
	CostSlot &slot = frame.costs;
	slot.entities.resize(draws.size());
	std::ranges::transform(draws, slot.entities.begin(), &SceneDrawCommand::entity);

	// As RecordCosts goes through them.
	slot.models.clear();
	std::vector<GpuCostDraw> numbers;
	const auto number = [&](const DrawBatch &batch)
	{
		const Model &model = *batch.key.model;
		const ModelLod &lod = model.m_lods[batch.key.lod];
		const LevelOf of = m_debugView == DebugView::Levels ? LevelOfBatch(batch.key) : LevelOf{};
		for (std::uint32_t index = 0; index < lod.primitiveCount; ++index)
		{
			// A level's primitives are in the order of the finest's.
			const ModelPrimitive &finest = model.m_primitives[index];
			const bool masked =
			    VkPipeline{CostMaterial(batch, lod.firstPrimitive + index).shadowPipeline} !=
			    VK_NULL_HANDLE;
			slot.models.push_back(model.Name());
			numbers.push_back(
			    {finest.surface > 0.0f ? static_cast<float>(finest.indexCount / 3) / finest.surface
			                           : 0.0f,
			     (masked ? Glsl::kCostMasked : 0u) | (batch.key.meshlets ? Glsl::kCostByMeshlets : 0u),
			     of.level, of.levels});
		}
	};
	for (const DrawBatch &batch : m_pView->viewBatches)
		number(batch);
	for (const SortedBatch &sorted : m_pView->transparentBatches)
		if (!sorted.particles)
			number(sorted.batch);
	EnsureCapacity(
	    slot.draws, std::max<std::size_t>(numbers.size(), 1) * sizeof(GpuCostDraw), kByAddress,
	    "cost-draws");
	if (!numbers.empty())
		m_pDeviceContext->WriteBuffer(slot.draws, numbers.data(), numbers.size() * sizeof(GpuCostDraw));

	const std::vector<glm::uvec4> &words = m_pMaterials->CostWords();
	const VkDeviceSize bytes = std::max<std::size_t>(words.size(), 1) * sizeof(glm::uvec4);
	EnsureCapacity(slot.words, bytes, kByAddress, "cost-words");
	if (!words.empty())
		m_pDeviceContext->WriteBuffer(slot.words, words.data(), words.size() * sizeof(glm::uvec4));
	EnsureCapacity(
	    slot.under, sizeof(GpuCostUnder), kByAddress | VK_BUFFER_USAGE_TRANSFER_DST_BIT,
	    "cost-at-pointer", MemoryUse::Readback);

	GpuCosts costs;
	std::ranges::transform(
	    kCostColours, costs.ramp.begin(),
	    [](const glm::vec3 &colour) { return glm::vec4{colour, 1.0f}; });
	costs.unmeasured = glm::vec4{kUnmeasuredColour, 1.0f};
	costs.oneLevel = glm::vec4{kOneLevelColour, 1.0f};
	if (const DebugViewInfo &info = InfoOf(m_debugView); info.pMark != nullptr)
	{
		const CostMark &mark = m_costMarks.*info.pMark;
		costs.mark = {
		    std::log2(mark.right), std::log2(mark.span), info.lessCostsMore ? -1.0f : 1.0f, 0.0f};
	}
	costs.words = m_pDeviceContext->GetBufferAddress(slot.words);
	costs.under = m_pDeviceContext->GetBufferAddress(slot.under);
	const VkExtent2D extent = m_pView->targets.extent;
	costs.pointer = m_costPointer
	                    ? glm::uvec2{*m_costPointer * glm::vec2{
	                                                      static_cast<float>(extent.width),
	                                                      static_cast<float>(extent.height)}}
	                    : kNowhere;
	costs.view = static_cast<std::uint32_t>(m_debugView);
	costs.draws = m_pDeviceContext->GetBufferAddress(slot.draws);
	m_pDeviceContext->WriteBuffer(slot.constants, &costs, sizeof(costs));
}


void Renderer::ReadCosts(FrameData &frame)
{
	CostSlot &slot = frame.costs;
	if (!std::exchange(slot.pending, false))
		return;
	GpuCostUnder under;
	m_pDeviceContext->ReadBuffer(slot.under, &under, sizeof(under));
	m_costAtPointer.reset();
	if (under.draw == 0 || under.draw > slot.models.size())
		return;
	CostAtPointer &at = m_costAtPointer.emplace();
	at.model = slot.models[under.draw - 1];

	// What the GPU chose has the numbers after the view's own draws' (ObjectId).
	if (under.object != 0 && under.object <= slot.entities.size())
		at.entity = slot.entities[under.object - 1];
	at.amount = under.amount;
	if (slot.levels)
		at.levels = under.element;
	else if (under.amount >= 0.0f)
		at.texture = m_pMaterials->TexturePath(under.element);
}


void Renderer::RecordCosts(const ViewFrame &frame, VkCommandBuffer commandBuffer)
{
	const bool costs = IsCostView(m_debugView);
	if (!costs && (m_lineVertices == 0 || !HidesLines(m_debugView)))
		return;
	CostSlot &slot = m_frames[m_currentFrame].costs;
	if (costs)
	{
		vkCmdFillBuffer(commandBuffer, slot.under.handle, 0, sizeof(GpuCostUnder), 0);
		OrderMemory(
		    commandBuffer, VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT,
		    VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT);
	}
	VkRenderingAttachmentInfo color{};
	color.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO;
	color.imageView = Hdr(m_pView->turn).view;
	color.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
	color.loadOp = costs ? VK_ATTACHMENT_LOAD_OP_CLEAR : VK_ATTACHMENT_LOAD_OP_LOAD;
	color.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
	color.clearValue.color = {{kUnmeasuredColour.r, kUnmeasuredColour.g, kUnmeasuredColour.b, 1.0f}};
	VkRenderingAttachmentInfo depth{};
	depth.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO;
	depth.imageView = m_pView->targets.depthView;
	depth.imageLayout = VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL;
	depth.loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
	depth.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
	VkRenderingAttachmentInfo stencil = depth;
	stencil.imageLayout = VK_IMAGE_LAYOUT_STENCIL_ATTACHMENT_OPTIMAL;
	VkRenderingInfo rendering{};
	rendering.sType = VK_STRUCTURE_TYPE_RENDERING_INFO;
	rendering.renderArea = {{0, 0}, m_pView->targets.extent};
	rendering.layerCount = 1;
	rendering.colorAttachmentCount = 1;
	rendering.pColorAttachments = &color;
	rendering.pDepthAttachment = &depth;
	rendering.pStencilAttachment = &stencil;
	vkCmdBeginRendering(commandBuffer, &rendering);
	SetViewport(commandBuffer);
	if (costs)
	{
		const std::array<VkDescriptorSet, 2> sets{frame.frameSet, m_pMaterials->GetTextureSet()};
		vkCmdBindDescriptorSets(
		    commandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS, m_meshLayout, 0,
		    static_cast<std::uint32_t>(sets.size()), sets.data(), 0, nullptr);
		std::uint32_t draw = 0;
		for (const DrawBatch &batch : m_pView->viewBatches)
			RecordCostBatch(commandBuffer, batch, draw);
		for (const SortedBatch &sorted : m_pView->transparentBatches)
			if (!sorted.particles)
				RecordCostBatch(commandBuffer, sorted.batch, draw);
	}
	RecordLines(frame, commandBuffer);
	vkCmdEndRendering(commandBuffer);
	if (!costs)
		return;
	OrderMemory(
	    commandBuffer, VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT,
	    VK_PIPELINE_STAGE_2_HOST_BIT, VK_ACCESS_2_HOST_READ_BIT);
	slot.pending = true;
	slot.levels = m_debugView == DebugView::Levels;
}


MaterialBinding Renderer::CostMaterial(const DrawBatch &batch, std::uint32_t primitive) const
{
	const Model &model = *batch.key.model;
	const auto *pNamed = static_cast<const MaterialBinding *>(batch.key.material);
	return pNamed != nullptr ? *pNamed
	                         : m_pMaterials->Ensure(model, model.MaterialPrimitive(primitive));
}


void Renderer::RecordCostBatch(
    VkCommandBuffer commandBuffer, const DrawBatch &batch, std::uint32_t &nextDraw)
{
	const Model &model = *batch.key.model;
	if (!batch.key.meshlets)
	{
		const VkDeviceSize offset = 0;
		vkCmdBindVertexBuffers(commandBuffer, 0, 1, &model.m_vertexBuffer.handle, &offset);
		vkCmdBindIndexBuffer(commandBuffer, model.m_indexBuffer.handle, 0, VK_INDEX_TYPE_UINT32);
	}
	vkCmdSetFrontFace(commandBuffer, FrontFace(batch.key));
	const ModelLod &lod = model.m_lods[batch.key.lod];
	for (std::uint32_t index = 0; index < lod.primitiveCount; ++index)
	{
		const std::uint32_t draw = nextDraw++;
		const std::uint32_t primitiveIndex = lod.firstPrimitive + index;
		const MaterialBinding material = CostMaterial(batch, primitiveIndex);
		if (batch.key.primitives != BatchPrimitives::All &&
		    material.transparent != (batch.key.primitives == BatchPrimitives::Transparent))
			continue;

		// Water's vertices are by programs of its own.
		const PipelineRef &pipeline = batch.key.meshlets ? m_costMeshletPipeline
		                              : material.transparent && !material.doubleSided
		                                  ? m_costFrontsPipeline
		                                  : m_costPipeline;
		if (material.waves || (material.transparent && batch.key.meshlets) ||
		    VkPipeline{pipeline} == VK_NULL_HANDLE)
			continue;
		vkCmdBindPipeline(commandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline);

		// Its place among the frame's draws goes where a shadow's cascade does.
		if (batch.key.meshlets)
		{
			RecordMeshlets(
			    commandBuffer, batch, primitiveIndex, material.parameterOffset, draw, 0, false,
			    MeshletOcclusion::Off);
			continue;
		}
		const DrawPushConstants pushConstants{material.parameterOffset, draw, model.m_streamAddress};
		vkCmdPushConstants(
		    commandBuffer, m_meshLayout, m_drawStages, 0, sizeof(DrawPushConstants), &pushConstants);
		const ModelPrimitive &primitive = model.m_primitives[primitiveIndex];
		if (batch.indirect != 0)
			m_pView->pStills->DrawIndirect(commandBuffer, batch, index, 0);
		else
			vkCmdDrawIndexed(
			    commandBuffer, primitive.indexCount, batch.instanceCount, primitive.firstIndex, 0,
			    batch.firstInstance);
	}
}
} // namespace Jettison::Render
