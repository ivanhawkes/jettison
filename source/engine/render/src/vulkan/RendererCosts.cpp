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
static_assert(Glsl::kCostOverdraw == static_cast<std::uint32_t>(DebugView::Overdraw));
static_assert(Glsl::kCostShadows == static_cast<std::uint32_t>(DebugView::ShadowCost));
static_assert(Glsl::kCostAlbedo == static_cast<std::uint32_t>(DebugView::Albedo));
static_assert(Glsl::kCostRoughness == static_cast<std::uint32_t>(DebugView::Roughness));
static_assert(Glsl::kCostMetal == static_cast<std::uint32_t>(DebugView::Metal));
static_assert(Glsl::kCostChecker == static_cast<std::uint32_t>(DebugView::Checker));
static_assert(Glsl::kShadowStill == static_cast<std::uint32_t>(ShadowDrawn::Still));
static_assert(Glsl::kShadowMoved == static_cast<std::uint32_t>(ShadowDrawn::Moved));
static_assert(Glsl::kShadowSunMoved == static_cast<std::uint32_t>(ShadowDrawn::SunMoved));
static_assert(Glsl::kShadowMapsUnknown > kShadowMaps);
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
	std::uint32_t things{0};
	VkDeviceAddress draws{0};
	VkDeviceAddress more{0};
	std::uint32_t lampRays{0};
	std::array<std::uint32_t, 3> unused{};
	glm::vec4 oneLevel{0.0f};
};
static_assert(sizeof(GpuCosts) == 192);
static_assert(offsetof(GpuCosts, unmeasured) == 80);
static_assert(offsetof(GpuCosts, mark) == 96);
static_assert(offsetof(GpuCosts, words) == 112);
static_assert(offsetof(GpuCosts, under) == 120);
static_assert(offsetof(GpuCosts, pointer) == 128);
static_assert(offsetof(GpuCosts, view) == 136);
static_assert(offsetof(GpuCosts, things) == 140);
static_assert(offsetof(GpuCosts, draws) == 144);
static_assert(offsetof(GpuCosts, more) == 152);
static_assert(offsetof(GpuCosts, lampRays) == 160);
static_assert(offsetof(GpuCosts, oneLevel) == 176);

// cost.glsl's OverdrawPixel, std430.
constexpr VkDeviceSize kOverdrawPixelBytes = 8;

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
	std::uint32_t kind{Glsl::kCostSolid};
	std::uint32_t sways{0};
};
static_assert(sizeof(GpuCostDraw) == 24);
static_assert(offsetof(GpuCostDraw, flags) == 4);
static_assert(offsetof(GpuCostDraw, level) == 8);
static_assert(offsetof(GpuCostDraw, levels) == 12);
static_assert(offsetof(GpuCostDraw, kind) == 16);
static_assert(offsetof(GpuCostDraw, sways) == 20);

// How much nearer than they are the triangles that a geometry stage handed on are taken to be: a device
// may set one up from another of its corners than the prepass did, which moves its depths by a few of
// their last bits.
constexpr float kCostDepthBias = 16.0f;
constexpr float kCostSlopeBias = 0.01f;

constexpr const char *kCostProgram = "cost";
constexpr const char *kOverdrawProgram = "overdraw";
constexpr const char *kOverdrawSuffix = "_overdraw";

// Of what overdraw.frag says is at the pointer, the part that is not the depth it is the nearest by.
constexpr std::uint32_t kNearestNumber = 0xffff;

// How far a thing may seem to have moved that has not, by what a float's steps are worth: so much at
// the camera, in metres, and so much more a metre away from it.
constexpr double kStillWithin = 1.0e-4;
constexpr double kStillWithinAMetre = 1.0e-6;

// And how far the sun, as a sine.
constexpr double kSunStillWithin = 1.0e-7;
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


// Of those of cost, whether the lit programs' own variants draw what is lit (surface_view.glsl), and
// whether nothing else is drawn.
bool ShowsSurfaceAlone(DebugView view)
{
	return view == DebugView::Albedo || view == DebugView::Roughness || view == DebugView::Metal ||
	       view == DebugView::Checker;
}


bool ShowsSurfaces(DebugView view)
{
	return view == DebugView::ShadowCost || ShowsSurfaceAlone(view);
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
		m_shadowSun = glm::dvec3{0.0};
		return;
	}
	if (m_debugView == DebugView::Overdraw)
		AskOverdraw();
	if (ShowsSurfaces(m_debugView))
		m_pMaterials->ShowSurfaces();
	if (m_debugView != DebugView::ShadowCost)
		m_shadowSun = glm::dvec3{0.0};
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


void Renderer::AskOverdraw()
{
	if (VkPipeline{m_overdraw.shown} != VK_NULL_HANDLE)
		return;

	// What is counted whatever is before it, and what is laid over the frame by the frame's own test.
	RenderState every;
	every.depthCompare = VK_COMPARE_OP_ALWAYS;
	every.depthWrite = false;
	every.depthFormat = m_depthFormat;
	every.stencilFormat = m_depthFormat;
	RenderState over = every;
	over.depthCompare = VK_COMPARE_OP_GREATER_OR_EQUAL;
	RenderState meshlets = every;
	meshlets.vertices = VertexLayout::Meshlets;
	for (const bool both : {false, true})
	{
		for (RenderState *pState : {&every, &over, &meshlets})
			pState->cullMode = both ? VK_CULL_MODE_NONE : VK_CULL_MODE_BACK_BIT;
		const std::size_t faces = both ? 1 : 0;
		m_overdraw.every[faces] = m_pPipelines->Ask({kOverdrawProgram, every, m_meshLayout});
		m_overdraw.over[faces] = m_pPipelines->Ask({kOverdrawProgram, over, m_meshLayout});
		if (m_meshlets)
			m_overdraw.meshlets[faces] = m_pPipelines->Ask({kOverdrawProgram, meshlets, m_meshLayout});
	}
	const auto ask =
	    [&](const char *program, RenderState state, VertexLayout vertices, bool swell = false)
	{
		state.vertices = vertices;
		return m_pPipelines->Ask(
		    {std::string{program} + kOverdrawSuffix, state, m_meshLayout, swell ? 1u : 0u});
	};
	m_overdraw.picture = ask("picture", every, VertexLayout::Mesh);
	m_overdraw.water[0] = ask("water", over, VertexLayout::Mesh);
	m_overdraw.water[1] = ask("water", over, VertexLayout::Mesh, true);
	m_overdraw.particle = ask("particle", over, VertexLayout::None);
	m_overdraw.particlePicture = ask("particle_picture", over, VertexLayout::None);
	m_overdraw.particleVolume = ask("particle_volume", over, VertexLayout::None);
	m_overdraw.ribbon = ask("particle_ribbon", over, VertexLayout::None);

	RenderState shown = over;
	shown.vertices = VertexLayout::None;
	shown.cullMode = VK_CULL_MODE_NONE;
	shown.depthTest = false;
	shown.colorFormat = kHdrFormat;
	m_overdraw.shown = m_pPipelines->Ask({"overdraw_shown", shown, m_meshLayout});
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
	slot.view = m_debugView;
	slot.entities.resize(draws.size());
	std::ranges::transform(draws, slot.entities.begin(), &SceneDrawCommand::entity);

	// As RecordCosts goes through them.
	slot.models.clear();
	std::vector<GpuCostDraw> numbers;
	const auto number = [&](const DrawBatch &batch, bool over)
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
			slot.models.push_back({model.Name()});
			numbers.push_back(
			    {finest.surface > 0.0f ? static_cast<float>(finest.indexCount / 3) / finest.surface
			                           : 0.0f,
			     (masked ? Glsl::kCostMasked : 0u) | (batch.key.meshlets ? Glsl::kCostByMeshlets : 0u),
			     of.level, of.levels,
			     over                                                  ? Glsl::kCostBlended
			     : masked || batch.key.model == m_pPictureSquare.get() ? Glsl::kCostCutOut
			                                                           : Glsl::kCostSolid,
			     // A tree's part: there is always a wind (kBreeze).
			     model.m_places.empty() ? 0u : 1u});
		}
	};
	for (const DrawBatch &batch : m_pView->viewBatches)
		number(batch, false);
	for (const SortedBatch &sorted : m_pView->transparentBatches)
		if (!sorted.particles)
			number(sorted.batch, true);
		else
		{
			const EmitterDraw &emitter = m_pView->emitterDraws[sorted.emitter];
			slot.models.push_back(
			    {emitter.emitter->material.empty() ? "particles" : emitter.emitter->material,
			     entt::entity{static_cast<std::uint32_t>(emitter.key)}});
			numbers.push_back({.kind = Glsl::kCostParticles});
		}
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
	else if (const RealSurfaces &real = m_costMarks.surfaces; ShowsSurfaceAlone(m_debugView))
		costs.mark = {real.coal, real.snow, real.halfMetalFrom, real.halfMetalTo};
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
	if (m_debugView == DebugView::Overdraw)
	{
		EnsureCapacity(
		    slot.layers, VkDeviceSize{extent.width} * extent.height * kOverdrawPixelBytes,
		    kByAddress | VK_BUFFER_USAGE_TRANSFER_DST_BIT, "overdraw", MemoryUse::Device);
		costs.more = m_pDeviceContext->GetBufferAddress(slot.layers);
	}
	if (m_debugView == DebugView::ShadowCost)
	{
		const VkDeviceSize size = m_shadowThings.size() * sizeof(std::uint32_t);
		EnsureCapacity(slot.things, size, kByAddress, "shadow-things");
		m_pDeviceContext->WriteBuffer(slot.things, m_shadowThings.data(), size);
		costs.more = m_pDeviceContext->GetBufferAddress(slot.things);
		costs.things = static_cast<std::uint32_t>(m_shadowThings.size() - 1);
		costs.lampRays = m_pView->frameRayShadows && m_pView->frameLightsCast ? 1 : 0;
	}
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
	if (slot.view == DebugView::Overdraw)
	{
		under.draw &= kNearestNumber;
		under.object &= kNearestNumber;
	}
	if (slot.view != m_debugView || under.draw == 0 || under.draw > slot.models.size())
		return;
	CostAtPointer &at = m_costAtPointer.emplace();
	at.model = slot.models[under.draw - 1].model;
	at.entity = slot.models[under.draw - 1].entity;

	// What the GPU chose has the numbers after the view's own draws' (ObjectId).
	if (under.object != 0 && under.object <= slot.entities.size())
		at.entity = slot.entities[under.object - 1];
	at.amount = under.amount;
	if (slot.view == DebugView::Overdraw)
	{
		constexpr std::uint32_t kCutOuts = (1u << Glsl::kOverdrawCutOutBits) - 1;
		constexpr std::uint32_t kBlended = (1u << Glsl::kOverdrawBlendedBits) - 1;
		at.layers = {
		    under.element & kCutOuts, (under.element >> Glsl::kOverdrawCutOutBits) & kBlended,
		    under.element >> (Glsl::kOverdrawCutOutBits + Glsl::kOverdrawBlendedBits)};
		return;
	}
	if (slot.view == DebugView::ShadowCost)
	{
		ShadowCost &shadow = at.shadow.emplace();
		if (const std::uint32_t maps = under.element & Glsl::kShadowMapsMask;
		    maps != Glsl::kShadowMapsUnknown)
			shadow.maps = maps;
		shadow.why = static_cast<ShadowDrawn>(
		    (under.element & ((1u << Glsl::kShadowRaysShift) - 1)) >> Glsl::kShadowWhyShift);
		shadow.lampRays = under.element >> Glsl::kShadowRaysShift;
		return;
	}
	if (slot.view == DebugView::Levels)
	{
		at.levels = under.element;
		return;
	}
	if (slot.view == DebugView::Checker)
		return;
	if (ShowsSurfaceAlone(slot.view))
	{
		SurfaceValues &surface = at.surface.emplace();
		const glm::vec4 packed = glm::unpackUnorm4x8(under.element);
		surface.colour = glm::vec3{packed};
		surface.roughness = packed.a;
		const auto faults = static_cast<std::uint32_t>(under.amount / 2.0f);
		surface.metal = under.amount - (2.0f * static_cast<float>(faults));
		surface.blackerThanCoal = (faults & Glsl::kFaultDark) != 0;
		surface.whiterThanSnow = (faults & Glsl::kFaultBright) != 0;
		surface.halfMetal = (faults & Glsl::kFaultHalfMetal) != 0;
		return;
	}
	if (under.amount >= 0.0f)
		at.texture = m_pMaterials->TexturePath(under.element);
}


void Renderer::RecordCosts(const ViewFrame &frame, VkCommandBuffer commandBuffer)
{
	const bool costs = IsCostView(m_debugView);
	const bool overdraw = m_debugView == DebugView::Overdraw;
	if (!costs && (m_lineVertices == 0 || !HidesLines(m_debugView)))
		return;
	CostSlot &slot = m_frames[m_currentFrame].costs;
	if (costs)
	{
		vkCmdFillBuffer(commandBuffer, slot.under.handle, 0, sizeof(GpuCostUnder), 0);
		if (overdraw)
			vkCmdFillBuffer(commandBuffer, slot.layers.handle, 0, VK_WHOLE_SIZE, 0);
		OrderMemory(
		    commandBuffer, VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT,
		    VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
		    VK_ACCESS_2_SHADER_STORAGE_READ_BIT | VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT);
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
	if (costs)
	{
		const std::array<VkDescriptorSet, 2> sets{frame.frameSet, m_pMaterials->GetTextureSet()};
		vkCmdBindDescriptorSets(
		    commandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS, m_meshLayout, 0,
		    static_cast<std::uint32_t>(sets.size()), sets.data(), 0, nullptr);
	}
	if (overdraw)
	{
		// What is cut out is counted before the nearest solid thing, which all of those have to have
		// laid, and is shown once all is counted.
		VkRenderingInfo counting = rendering;
		counting.colorAttachmentCount = 0;
		for (const CostLayers layers : {CostLayers::Solid, CostLayers::Over})
		{
			vkCmdBeginRendering(commandBuffer, &counting);
			SetViewport(commandBuffer);
			RecordCostLayers(commandBuffer, layers);
			vkCmdEndRendering(commandBuffer);
			OrderMemory(
			    commandBuffer, VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
			    VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT, VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
			    VK_ACCESS_2_SHADER_STORAGE_READ_BIT | VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT);
		}
	}
	vkCmdBeginRendering(commandBuffer, &rendering);
	SetViewport(commandBuffer);
	if (overdraw && VkPipeline{m_overdraw.shown} != VK_NULL_HANDLE)
	{
		vkCmdBindPipeline(commandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS, m_overdraw.shown);
		vkCmdDraw(commandBuffer, 3, 1, 0, 0);
	}
	else if (costs)
		RecordCostLayers(commandBuffer, CostLayers::Painted);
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


void Renderer::WeighShadows(const std::vector<SceneDrawCommand> &draws)
{
	if (m_debugView != DebugView::ShadowCost)
		return;
	std::vector<std::uint32_t> maps(draws.size(), 0);
	for (const std::vector<DrawBatch> &cascade : m_pView->shadowBatches)
		for (const DrawBatch &batch : cascade)
			if (batch.indirect == 0)
				for (std::uint32_t index = 0; index < batch.instanceCount; ++index)
					++maps[m_pView->instanceDraws[batch.firstInstance + index] & ~kOutgoingLevel];

	const glm::dvec3 sun = m_pView->frameTowardsSun;
	const bool sunMoved =
	    m_shadowSun != glm::dvec3{0.0} && glm::length(glm::cross(sun, m_shadowSun)) > kSunStillWithin;
	m_shadowSun = sun;
	const auto word = [](std::uint32_t count, ShadowDrawn why)
	{ return count | (static_cast<std::uint32_t>(why) << Glsl::kShadowWhyShift); };
	const ShadowDrawn still = sunMoved ? ShadowDrawn::SunMoved : ShadowDrawn::Still;

	// Each place is from its own frame's camera, and a thing that had none is as one that came.
	const auto moved = [&](std::size_t index)
	{
		const SceneDrawCommand &draw = draws[index];
		const ViewState::EntityLod &last = m_pView->previousLods[index];
		if (draw.Deformed() || last.level == kNoLevel || !m_pView->lastView)
			return true;
		const glm::mat4 &now = draw.renderTransform;
		const glm::mat4 &then = m_pView->lastTransforms[last.place];
		if (glm::mat3{now} != glm::mat3{then})
			return true;
		const glm::dvec3 from = glm::dvec3{then[3]} + m_pView->lastView->camera.position;
		const glm::dvec3 to = glm::dvec3{now[3]} + m_pView->frameView.camera.position;
		const double away = std::max(glm::length(glm::dvec3{now[3]}), glm::length(glm::dvec3{then[3]}));
		return glm::distance(from, to) > kStillWithin + (away * kStillWithinAMetre);
	};
	m_shadowThings.clear();
	for (std::size_t index = 0; index < draws.size(); ++index)
		m_shadowThings.push_back(
		    word(maps[index], maps[index] != 0 && moved(index) ? ShadowDrawn::Moved : still));
	m_shadowThings.push_back(word(Glsl::kShadowMapsUnknown, still));
}


void Renderer::RecordCostLayers(VkCommandBuffer commandBuffer, CostLayers layers)
{
	std::uint32_t draw = 0;
	for (const DrawBatch &batch : m_pView->viewBatches)
		RecordCostBatch(commandBuffer, batch, false, layers, draw);
	for (const SortedBatch &sorted : m_pView->transparentBatches)
		if (!sorted.particles)
			RecordCostBatch(commandBuffer, sorted.batch, true, layers, draw);
		else if (const std::uint32_t number = draw++; layers == CostLayers::Over)
		{
			const GpuEmitter &emitter = m_pView->emitterDraws[sorted.emitter].gpu;
			const VkPipeline pipeline = emitter.picture.z == kParticleVolume ? m_overdraw.particleVolume
			                            : emitter.picture.z == kParticlePicture
			                                ? m_overdraw.particlePicture
			                            : emitter.picture.z == kParticleRibbon ? m_overdraw.ribbon
			                                                                   : m_overdraw.particle;
			if (pipeline == VK_NULL_HANDLE)
				continue;
			vkCmdBindPipeline(commandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline);
			const DrawPushConstants pushConstants{sorted.emitter, number};
			vkCmdPushConstants(
			    commandBuffer, m_meshLayout, m_drawStages, 0, sizeof(DrawPushConstants),
			    &pushConstants);
			vkCmdDraw(commandBuffer, 6, emitter.slots.y, 0, emitter.slots.x);
		}
}


VkPipeline Renderer::CostPipeline(
    const DrawBatch &batch, const MaterialBinding &material, bool over, CostLayers layers) const
{
	const bool picture = batch.key.model == m_pPictureSquare.get();
	if (layers == CostLayers::Painted)
	{
		if (const VkPipeline view =
		        batch.key.meshlets ? material.viewMeshletPipeline : material.viewPipeline;
		    ShowsSurfaces(m_debugView) && view != VK_NULL_HANDLE)
			return view;
		if (ShowsSurfaceAlone(m_debugView))
			return VK_NULL_HANDLE;

		// Water's vertices are by programs of its own.
		if (material.waves || (material.transparent && batch.key.meshlets))
			return VK_NULL_HANDLE;
		return batch.key.meshlets                              ? m_costMeshletPipeline
		       : material.transparent && !material.doubleSided ? m_costFrontsPipeline
		                                                       : m_costPipeline;
	}

	// Solid things first, and then all that is before them.
	const bool cutOut = picture || VkPipeline{material.shadowPipeline} != VK_NULL_HANDLE;
	if ((layers == CostLayers::Over) != (over || cutOut))
		return VK_NULL_HANDLE;
	const std::size_t faces = material.doubleSided ? 1 : 0;
	if (material.waves)
		return m_overdraw.water[material.swell ? 1 : 0];
	return picture              ? m_overdraw.picture
	       : over               ? m_overdraw.over[faces]
	       : batch.key.meshlets ? m_overdraw.meshlets[faces]
	                            : m_overdraw.every[faces];
}


void Renderer::RecordCostBatch(
    VkCommandBuffer commandBuffer, const DrawBatch &batch, bool over, CostLayers layers,
    std::uint32_t &nextDraw)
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

		// A fringe is a layer over the rest of what it is of, and paints nothing of its own.
		if (batch.key.primitives != BatchPrimitives::All &&
		    !(layers == CostLayers::Painted
		          ? material.transparent == (batch.key.primitives == BatchPrimitives::Transparent)
		          : material.DrawnIn(over)))
			continue;
		const VkPipeline pipeline = CostPipeline(batch, material, over, layers);
		if (pipeline == VK_NULL_HANDLE)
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
		if (material.waves && RecordSwell(commandBuffer, batch, material, draw))
			continue;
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
