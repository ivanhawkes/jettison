#include "vulkan/Renderer.h"

#include "vulkan/MaterialCache.h"
#include "vulkan/Model.h"

#include <glm/common.hpp>
#include <glm/packing.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <utility>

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
};
static_assert(sizeof(GpuCosts) == 160);
static_assert(offsetof(GpuCosts, unmeasured) == 80);
static_assert(offsetof(GpuCosts, mark) == 96);
static_assert(offsetof(GpuCosts, words) == 112);
static_assert(offsetof(GpuCosts, under) == 120);
static_assert(offsetof(GpuCosts, pointer) == 128);
static_assert(offsetof(GpuCosts, view) == 136);
static_assert(offsetof(GpuCosts, draws) == 144);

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
	std::uint32_t masked{0};
};
static_assert(sizeof(GpuCostDraw) == 8);
static_assert(offsetof(GpuCostDraw, masked) == 4);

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
		for (std::uint32_t index = 0; index < lod.primitiveCount; ++index)
		{
			// A level's primitives are in the order of the finest's.
			const ModelPrimitive &finest = model.m_primitives[index];
			slot.models.push_back(model.Name());
			numbers.push_back(
			    {finest.surface > 0.0f ? static_cast<float>(finest.indexCount / 3) / finest.surface
			                           : 0.0f,
			     VkPipeline{CostMaterial(batch, lod.firstPrimitive + index).shadowPipeline} !=
			             VK_NULL_HANDLE
			         ? 1u
			         : 0u});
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
	if (under.amount >= 0.0f)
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
