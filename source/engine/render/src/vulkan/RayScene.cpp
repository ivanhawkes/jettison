#include "vulkan/RayScene.h"

#include <algorithm>
#include <array>
#include <bit>
#include <format>
#include <iterator>
#include <limits>
#include <stdexcept>
#include <string_view>

#include <jettison/core/Assert.h>
#include <jettison/core/Log.h>
#include <jettison/geometry/Material.h>
#include <jettison/math/Integer.h>
#include <jettison/render/PostProcess.h>

#include "RenderLog.h"
#include "vulkan/MaterialCache.h"
#include "vulkan/Model.h"
#include "vulkan/ModelCache.h"

namespace Jettison::Render
{
namespace
{
namespace Glsl
{
using namespace glm;
#include "panes.glsl"
} // namespace Glsl

// Set 2's bindings (rays.glsl, ray_check.comp).
constexpr std::uint32_t kStructureBinding = 0;
constexpr std::uint32_t kInstanceBinding = 1;
constexpr std::uint32_t kGeometryBinding = 2;
constexpr std::uint32_t kObjectBinding = 3;
constexpr std::uint32_t kCheckBinding = 4;
constexpr std::uint32_t kBodyBinding = 5;
constexpr std::uint32_t kRayBindings = 6;

// ray_check.comp's push constants.
struct RayCheckPush
{
	glm::uvec2 first{0};
	std::uint32_t stride{0};
	std::uint32_t unused{0};
	glm::vec2 sampleAt{0.5f};
};
static_assert(sizeof(RayCheckPush) == 24);
static_assert(offsetof(RayCheckPush, stride) == 8);
static_assert(offsetof(RayCheckPush, sampleAt) == 16);

// The check traces a pixel in each square of this many a side, the next of them each frame, so a run of
// its square's frames has traced them all.
constexpr std::uint32_t kCheckStride = 8;

// ray_check.comp's workgroup.
constexpr std::uint32_t kCheckGroupSize = 8;

// The device's sizes kept, before they are asked for again: many times the models a scene has.
constexpr std::size_t kMostMeasured = 4096;

// A surface that nothing at rest is traced of yet (Write).
constexpr std::uint32_t kNoSource = ~std::uint32_t{0};

// The full-screen triangle.
constexpr std::uint32_t kTriangleVertices = 3;


Owned<VkPipelineLayout> MakeLayout(
    const DeviceContext &context, std::span<const VkDescriptorSetLayout> sets,
    std::span<const VkPushConstantRange> ranges, const char *name)
{
	const VkDevice device = context.GetLogicalDevice();
	VkPipelineLayoutCreateInfo info{};
	info.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
	info.setLayoutCount = static_cast<std::uint32_t>(sets.size());
	info.pSetLayouts = sets.data();
	info.pushConstantRangeCount = static_cast<std::uint32_t>(ranges.size());
	info.pPushConstantRanges = ranges.data();
	VkPipelineLayout made = VK_NULL_HANDLE;
	if (vkCreatePipelineLayout(device, &info, nullptr, &made) != VK_SUCCESS)
		throw std::runtime_error(std::format("failed to create {}", name));
	Owned<VkPipelineLayout> layout{device, made};
	context.SetDebugName(layout, name);
	return layout;
}
} // namespace


std::optional<std::uint32_t> PlainPane(std::span<const glm::vec4> block)
{
	const auto textured = [&](std::uint32_t slot)
	{
		constexpr std::uint32_t kSlotsAVector = 4;
		const float word =
		    block[slot / kSlotsAVector][static_cast<glm::length_t>(slot % kSlotsAVector)];
		return std::bit_cast<std::uint32_t>(word) !=
		       static_cast<std::uint32_t>(Geometry::TextureFallback::White);
	};
	const auto parameter = [&](std::uint32_t index)
	{ return block[MaterialCache::kBlockParameters + index]; };

	// The colour set it multiplies by, and how a ray reads it (material_block.glsl's MaterialSetsOf).
	const glm::vec4 &sets = block[MaterialCache::kBlockParameters - 1];
	const auto hit = static_cast<Geometry::ProgramHit>(std::bit_cast<std::uint32_t>(sets.w));
	const glm::vec4 colour = parameter(Glsl::kPaneColour);
	if (textured(Glsl::kPaneColourTexture))
		return std::nullopt;
	if (hit == Geometry::ProgramHit::Pane)
		return Glsl::PackPane(glm::vec3{colour}, true);
	const float transmission = parameter(Glsl::kPaneTransmission).x;
	if (std::bit_cast<std::uint32_t>(sets.y) != 0 || parameter(Glsl::kPaneAlphaTest).x > 0.0f ||
	    (transmission > 0.0f && textured(Glsl::kPaneTransmissionTexture)))
		return std::nullopt;
	return Glsl::PackPane(
	    Glsl::PaneThrough(
	        glm::vec3{colour},
	        parameter(Glsl::kPaneAlphaBlend).x > 0.0f ? glm::clamp(colour.a, 0.0f, 1.0f) : 1.0f,
	        transmission, parameter(Glsl::kPaneVolume),
	        std::max(parameter(Glsl::kPaneThickness).x, 0.0f)),
	    transmission <= 0.0f && parameter(Glsl::kPaneDoubleSided).x != 0.0f);
}


void WriteRayInstances(
    const RayInstancePlan &plan, std::size_t begin, std::size_t end,
    std::span<TracedInstance> instances, std::span<GpuRayInstance> records)
{
	for (std::size_t index = begin; index < end; ++index)
	{
		GpuRayInstance &record = records[index];
		const PlannedInstance &planned = plan.planned[index];
		if (planned.place == kNotTraced)
		{
			record = plan.untraced;
			continue;
		}
		const SceneDrawCommand &draw = plan.draws[index];
		const RaySource &source = plan.sources[planned.source];
		const DeformRange &range = plan.ranges[index];
		TracedInstance &instance = instances[planned.place];
		instance = {};
		instance.source = planned.source;
		instance.transform = draw.renderTransform;
		instance.draw = static_cast<std::uint32_t>(index);
		instance.bothFaces = source.bothFaces;
		instance.part = source.part;
		instance.passedBy = (source.record.flags & kRayPassedBy) != 0;
		if (range.vertices != 0)
		{
			instance.key = DrawKey(draw);
			instance.vertices =
			    plan.deformed + (VkDeviceSize{range.firstVertex} * sizeof(GpuDeformedVertex));
			instance.vertexCount = range.vertices;
		}
		std::uint32_t firstGeometry = source.nextFrom;
		for (std::uint32_t next = 1; firstGeometry != 0; ++next)
		{
			TracedInstance &other = instances[planned.place + next];
			other = instance;
			other.source += next;
			other.part = plan.sources[other.source].part;
			other.firstGeometry = std::exchange(firstGeometry, plan.sources[other.source].nextFrom);
		}
		record = source.record;
		record.deformed = instance.vertices;
		record.lift = plan.lifts[index];
		record.emissiveScale = draw.emissiveScale;
		if (source.whole && plan.drawnWhole[index] == source.lod && index < kMaxObjectIds)
			record.flags |= kRayExact;
	}
}


RayScene::RayScene(
    std::shared_ptr<DeviceContext> pDeviceContext, PipelineCache &pipelines, MaterialCache &materials,
    ModelCache &models, VkDescriptorSetLayout frameLayout, VkDescriptorSetLayout textureLayout,
    std::uint32_t framesInFlight, Jobs::WorkerPool &workers)
    : m_pDeviceContext{std::move(pDeviceContext)}, m_materials{materials}, m_models{models},
      m_workers{workers}, m_structures{m_pDeviceContext, framesInFlight}, m_slots(framesInFlight)
{
	const VkDevice device = m_pDeviceContext->GetLogicalDevice();
	constexpr VkShaderStageFlags kTracing =
	    VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT | VK_SHADER_STAGE_COMPUTE_BIT;
	constexpr std::array<VkDescriptorSetLayoutBinding, kRayBindings> kBindings{{
	    {kStructureBinding, VK_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE_KHR, 1, kTracing, nullptr},
	    {kInstanceBinding, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, kTracing, nullptr},
	    {kGeometryBinding, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, kTracing, nullptr},
	    {kObjectBinding, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_COMPUTE_BIT,
	     nullptr},
	    {kCheckBinding, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr},
	    {kBodyBinding, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, kTracing, nullptr},
	}};
	VkDescriptorSetLayoutCreateInfo setInfo{};
	setInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
	setInfo.bindingCount = kRayBindings;
	setInfo.pBindings = kBindings.data();
	VkDescriptorSetLayout setLayout = VK_NULL_HANDLE;
	if (vkCreateDescriptorSetLayout(device, &setInfo, nullptr, &setLayout) != VK_SUCCESS)
		throw std::runtime_error("failed to create the rays' descriptor set layout");
	m_setLayout = {device, setLayout};
	m_pDeviceContext->SetDebugName(m_setLayout, "ray-set-layout");

	const std::array<VkDescriptorPoolSize, 3> sizes{{
	    {VK_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE_KHR, framesInFlight},
	    {VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 4 * framesInFlight},
	    {VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, framesInFlight},
	}};
	VkDescriptorPoolCreateInfo poolInfo{};
	poolInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
	poolInfo.maxSets = framesInFlight;
	poolInfo.poolSizeCount = static_cast<std::uint32_t>(sizes.size());
	poolInfo.pPoolSizes = sizes.data();
	VkDescriptorPool pool = VK_NULL_HANDLE;
	if (vkCreateDescriptorPool(device, &poolInfo, nullptr, &pool) != VK_SUCCESS)
		throw std::runtime_error("failed to create the rays' descriptor pool");
	m_pool = {device, pool};
	m_pDeviceContext->SetDebugName(m_pool, "ray-descriptor-pool");
	for (Slot &slot : m_slots)
	{
		VkDescriptorSetAllocateInfo info{};
		info.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
		info.descriptorPool = m_pool;
		info.descriptorSetCount = 1;
		info.pSetLayouts = m_setLayout.Address();
		if (vkAllocateDescriptorSets(device, &info, &slot.set) != VK_SUCCESS)
			throw std::runtime_error("failed to allocate a ray descriptor set");
		m_pDeviceContext->SetDebugName(slot.set, "ray-set");
	}

	const std::array<VkDescriptorSetLayout, 3> sets{frameLayout, textureLayout, m_setLayout};
	m_viewLayout = MakeLayout(*m_pDeviceContext, sets, {}, "rays-view-pipeline-layout");
	const VkPushConstantRange range{VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(RayCheckPush)};
	m_checkLayout = MakeLayout(*m_pDeviceContext, sets, {&range, 1}, "ray-check-pipeline-layout");
	RenderState view;
	view.vertices = VertexLayout::None;
	view.cullMode = VK_CULL_MODE_NONE;
	view.depthTest = false;
	view.depthWrite = false;
	view.colorFormat = kHdrFormat;
	m_viewPipeline = pipelines.Ask({"rays_view", view, m_viewLayout});
	m_checkPipeline = pipelines.AskCompute("ray_check", m_checkLayout);
}


void RayScene::BeginFrame(std::uint64_t frameNumber)
{
	m_frame = frameNumber;
	m_structures.BeginFrame(frameNumber);
}


RayScene::Surface RayScene::MakeSurface(const Model &model, const MaterialBinding *pMaterial) const
{
	Surface surface;
	surface.model = &model;
	surface.lod = std::min<std::uint32_t>(
	    std::max(model.m_rayLod, model.FinestLoaded()),
	    static_cast<std::uint32_t>(model.m_lods.size()) - 1);
	std::size_t doubleSided = 0;
	std::vector<std::uint32_t> rest;
	std::vector<std::uint32_t> restMaterials;
	std::vector<std::uint32_t> panes;
	std::vector<std::uint32_t> paneMaterials;
	const auto places = static_cast<std::uint32_t>(model.MaterialPrimitiveCount());
	for (std::uint32_t place = 0; place < places; ++place)
	{
		const MaterialBinding material =
		    pMaterial != nullptr ? *pMaterial : m_materials.Ensure(model, place);
		if (material.transparent)
		{
			surface.whole = false;
			if (m_panesTint && material.tints)
			{
				panes.push_back(place);
				paneMaterials.push_back(material.parameterOffset);
			}
			continue;
		}
		doubleSided += material.doubleSided ? 1 : 0;
		surface.passedBy = surface.passedBy || (!m_plantsOcclude && material.leaf);

		// An alpha-tested material's own shadow program is what marks it (MaterialBinding).
		const bool cutOut = VkPipeline{material.shadowPipeline} != VK_NULL_HANDLE;
		(cutOut ? surface.places : rest).push_back(place);
		(cutOut ? surface.materials : restMaterials).push_back(material.parameterOffset);
		if (cutOut)
			surface.cutOutBy.push_back(material.cutOut);
	}
	surface.cutOut = static_cast<std::uint32_t>(surface.places.size());
	surface.passedBy = surface.passedBy && surface.cutOut == 0;
	surface.places.insert(surface.places.end(), rest.begin(), rest.end());
	surface.materials.insert(surface.materials.end(), restMaterials.begin(), restMaterials.end());
	surface.bothFaces = doubleSided != 0;
	surface.whole = surface.whole && surface.cutOut == 0 &&
	                (doubleSided == 0 || doubleSided == surface.places.size());
	surface.panes = static_cast<std::uint32_t>(panes.size());
	surface.places.insert(surface.places.end(), panes.begin(), panes.end());
	surface.materials.insert(surface.materials.end(), paneMaterials.begin(), paneMaterials.end());
	return surface;
}


void RayScene::Gather(
    std::span<const SceneDrawCommand> draws, std::span<const MaterialBinding *const> materials,
    std::span<const StillInstances> stills, bool plantsOcclude, bool panesTint)
{
	m_plantsOcclude = plantsOcclude;
	m_panesTint = panesTint;
	m_surfaces.clear();
	m_candidates.clear();
	m_bodies.clear();
	m_reached.resize(draws.size());
	m_workers.ParallelFor(
	    m_reached.size(), kDrawsAChunk,
	    [&](std::size_t begin, std::size_t end)
	    {
		    for (std::size_t index = begin; index < end; ++index)
		    {
			    // A body is tested as the sphere it is, by what traces. The specification has an
			    // instance's transform be invertible.
			    const SceneDrawCommand &draw = draws[index];
			    const bool body = draw.occluderRadius != 0.0;
			    const double distance =
			        std::max(glm::length(draw.bounds.centre) - draw.bounds.radius, 0.0);
			    const bool traced = index < kMaxTracedDraws && draw.model != nullptr &&
			                        !draw.model->m_lods.empty() && !body && draw.dither.x == 0.0f &&
			                        !(distance > kRayTracingRange) &&
			                        glm::determinant(glm::mat3{draw.renderTransform}) != 0.0f;
			    m_reached[index] = {traced ? draw.model : nullptr, distance, draw.Deformed(), body};
		    }
	    });
	m_surfaceOf.assign(draws.size(), kNoSurface);
	m_known.clear();
	const auto surfaceOf = [&](const Model &model, const MaterialBinding *pMaterial)
	{
		const auto [found, added] = m_known.try_emplace(
		    std::pair{&model, pMaterial}, static_cast<std::uint32_t>(m_surfaces.size()));
		if (added)
			m_surfaces.push_back(MakeSurface(model, pMaterial));
		return found->second;
	};
	for (std::size_t index = 0; index < m_reached.size(); ++index)
	{
		const Reached &draw = m_reached[index];
		if (draw.body)
			m_bodies.push_back(static_cast<std::uint32_t>(index));
		if (draw.model == nullptr)
			continue;
		const std::uint32_t surface = surfaceOf(*draw.model, materials[index]);
		if (m_surfaces[surface].places.empty())
			continue;
		m_hasPanes = m_hasPanes || m_surfaces[surface].panes != 0;
		m_surfaceOf[index] = surface;
		m_candidates.push_back(
		    {static_cast<std::uint32_t>(index), surface, draw.distance, draw.deformed});
	}
	m_stills.clear();
	m_placed.assign(stills.size(), {});
	for (std::size_t index = 0; index < stills.size(); ++index)
	{
		const StillInstances &still = stills[index];
		if (still.things == 0 || still.distance > kRayTracingRange)
			continue;
		const std::uint32_t surface = surfaceOf(*still.model, nullptr);
		if (m_surfaces[surface].places.empty())
			continue;

		// The GPU chooses nothing cut out or transparent, so each is one instance.
		JETTISON_ASSERT(m_surfaces[surface].Instances() == 1);
		m_stills.push_back({static_cast<std::uint32_t>(index), surface, still.things, still.distance});
	}
}


float RayScene::Stray(
    std::uint32_t draw, std::optional<std::uint32_t> drawnLod, std::optional<std::uint32_t> posedLod,
    float largestScale) const
{
	if (m_surfaceOf[draw] == kNoSurface)
		return 0.0f;
	const Surface &surface = m_surfaces[m_surfaceOf[draw]];
	return RayStray(surface.model->m_lods, drawnLod, posedLod.value_or(surface.lod), largestScale);
}


float RayScene::StrayOf(const Model &model, std::optional<std::uint32_t> drawnLod) const
{
	// Of the model's own materials, or the first of another's.
	const auto found = m_known.lower_bound({&model, nullptr});
	return found != m_known.end() && found->first.first == &model
	           ? RayStray(model.m_lods, drawnLod, m_surfaces[found->second].lod, 1.0f)
	           : 0.0f;
}


std::vector<StructureSource> RayScene::SourcesOf(const Surface &surface, std::uint32_t lod)
{
	const Model &model = *surface.model;
	const auto split = surface.places.begin() + surface.cutOut;
	const auto panes = surface.places.end() - surface.panes;
	std::vector<StructureSource> sources;
	if (surface.cutOut != 0)
	{
		StructureSource &cutOut = sources.emplace_back();
		cutOut = {&model, lod, {surface.places.begin(), split}, RayPart::CutOut, {}};

		// A bake is of its own material and texture alone: a draw's own material may be another.
		std::vector<bool> micromaps;
		for (std::size_t place = 0; place < surface.cutOutBy.size(); ++place)
		{
			const std::uint32_t primitive = model.m_lods.at(lod).firstPrimitive + surface.places[place];
			micromaps.push_back(
			    primitive < model.m_opacity.size() && !model.m_opacity[primitive].indices.empty() &&
			    surface.cutOutBy[place] != 0 &&
			    model.m_opacity[primitive].cutOut == surface.cutOutBy[place]);
		}
		if (std::ranges::find(micromaps, true) != micromaps.end())
			cutOut.micromaps = std::move(micromaps);
	}
	if (split != panes)
		sources.push_back({&model, lod, {split, panes}, RayPart::Whole, {}});
	if (panes != surface.places.end())
		sources.push_back({&model, lod, {panes, surface.places.end()}, RayPart::Pane, {}});
	return sources;
}


RayScene::Measured &RayScene::MeasuredOf(const Surface &surface, bool deformed)
{
	// By reference, so that a frame that has them all copies no list.
	const auto key = std::tie(
	    surface.model->m_serial, deformed, surface.places, surface.cutOut, surface.panes,
	    surface.cutOutBy);
	if (const auto found = m_measured.find(key); found != m_measured.end())
		return found->second;
	return m_measured.try_emplace(key, surface.model->m_lods.size()).first->second;
}


const StructureBytes &RayScene::Measure(
    Measured &measured, const Surface &surface, std::uint32_t lod, bool deformed) const
{
	std::optional<StructureBytes> &level = measured.at(lod);
	if (level)
		return *level;
	StructureBytes sum;
	for (const StructureSource &source : SourcesOf(surface, lod))
	{
		const StructureBytes bytes = m_structures.Measure(source, deformed);
		sum.structure += bytes.structure;
		sum.scratch += bytes.scratch;
		sum.micromaps += bytes.micromaps;
	}
	return level.emplace(sum);
}


std::uint32_t RayScene::PlanLevels(std::span<const std::uint32_t> lods, std::uint64_t room)
{
	if (m_measured.size() > kMostMeasured)
		m_measured.clear();

	// What the draws that deform take at the levels they are drawn at: a vertex in each frame in
	// flight's buffer, and a structure each with the scratch to build it.
	std::vector<bool> shared(m_surfaces.size());
	std::uint64_t vertices = 0;
	std::uint64_t structures = 0;
	std::uint32_t traced = 0;
	std::map<std::pair<std::uint32_t, std::uint32_t>, std::uint64_t> micromapped;
	for (const Candidate &candidate : m_candidates)
	{
		traced += m_surfaces[candidate.surface].Instances();
		if (!candidate.deformed)
		{
			shared[candidate.surface] = true;
			continue;
		}
		const Surface &surface = m_surfaces[candidate.surface];
		const StructureBytes bytes =
		    Measure(MeasuredOf(surface, true), surface, lods[candidate.draw], true);
		vertices += surface.model->DrawnVertices(lods[candidate.draw]);
		structures += bytes.structure + bytes.scratch;
		micromapped[{candidate.surface, lods[candidate.draw]}] = bytes.micromaps;
	}
	for (const StillCandidate &still : m_stills)
	{
		traced += still.things;
		shared[still.surface] = true;
	}
	const std::uint64_t vertexBytes = m_slots.size() * sizeof(GpuDeformedVertex);
	const std::uint64_t top = m_structures.MeasureTop(traced);
	std::uint64_t others = (vertices * vertexBytes) + structures + top;
	std::uint64_t wanted = 0;

	// The models' levels in what those leave, a level's own buffers past the coarsest's counted with
	// its structure. The structure's size is what it takes before it is compacted, so a plan does not
	// turn on whether it is built yet.
	std::vector<std::uint32_t> planned;
	std::vector<RayModelUse> uses;
	for (std::uint32_t index = 0; index < m_surfaces.size(); ++index)
	{
		if (!shared[index])
			continue;
		const Surface &surface = m_surfaces[index];
		const auto levels = static_cast<std::uint32_t>(surface.model->m_lods.size());
		RayModelUse use;
		use.wanted = levels - std::min(surface.model->m_rayLod, levels - 1);
		const std::vector<std::uint64_t> &loaded = surface.model->LevelBytes();
		Measured &measured = MeasuredOf(surface, false);
		for (std::uint32_t level = 1; level <= use.wanted; ++level)
			use.bytes.push_back(
			    Measure(measured, surface, levels - level, false).structure + loaded.at(level - 1) -
			    loaded.front());
		wanted += use.bytes.back();
		micromapped[{index, levels - use.wanted}] =
		    Measure(measured, surface, levels - use.wanted, false).micromaps;
		planned.push_back(index);
		uses.push_back(std::move(use));
	}

	// The micromaps give way first, all of them: with none a ray is slower, and the picture is the
	// same.
	m_coarser.clear();
	std::uint64_t micromaps = 0;
	for (const auto &[use, bytes] : micromapped)
		micromaps += bytes;
	if (micromaps != 0 && others + wanted + micromaps > room)
	{
		micromaps = 0;
		for (const auto &[use, bytes] : micromapped)
			if (bytes != 0)
				m_coarser[m_surfaces[use.first].model->Name()] = "traced with no opacity micromaps";
		for (Surface &surface : m_surfaces)
			surface.cutOutBy.clear();
	}
	others += micromaps;
	const std::vector<std::uint32_t> levels = PlanRayLevels(uses, room > others ? room - others : 0);
	std::uint64_t models = 0;
	for (std::size_t index = 0; index < planned.size(); ++index)
	{
		Surface &surface = m_surfaces[planned[index]];
		const Model &model = *surface.model;
		const auto finest = static_cast<std::uint32_t>(model.m_lods.size());
		models += uses[index].bytes[levels[index] - 1];
		m_models.WantLevels(model, levels[index]);

		// Until the model cache has loaded it, the finest there is.
		surface.lod = std::max(finest - levels[index], model.FinestLoaded());
		if (levels[index] < uses[index].wanted)
		{
			std::string &way = m_coarser[model.Name()];
			way += std::format(
			    "{}traced at level {} in place of {}", way.empty() ? "" : ", ", finest - levels[index],
			    finest - uses[index].wanted);
		}
	}
	if (vertices == 0)
		return std::numeric_limits<std::uint32_t>::max();
	const std::uint64_t kept = models + top + micromaps;
	const std::uint64_t deforming = room > kept ? room - kept : 0;
	return static_cast<std::uint32_t>(std::min<std::uint64_t>(
	    deforming / (vertexBytes + Math::DivideUp(structures, vertices)),
	    std::numeric_limits<std::uint32_t>::max()));
}


void RayScene::Write(
    std::uint32_t slotIndex, std::span<const SceneDrawCommand> draws,
    std::span<const std::uint32_t> lods, std::span<const std::uint32_t> drawnWhole,
    std::span<const glm::vec2> lifts, const glm::vec2 &stillLift, std::span<const DeformRange> ranges,
    const Buffer &deformed, std::span<const glm::vec4> blocks, const glm::dvec3 &towardsSun,
    bool lightsCast, std::uint64_t room)
{
	Slot &slot = m_slots.at(slotIndex);

	// Each draw's structure and what it takes: its own where it deforms, by a number past the
	// surfaces', and its model's where it is at rest.
	std::vector<std::uint64_t> sharedBytes;
	for (const Surface &surface : m_surfaces)
	{
		const StructureBytes bytes =
		    surface.places.empty() ? StructureBytes{}
		                           : Measure(MeasuredOf(surface, false), surface, surface.lod, false);
		sharedBytes.push_back(bytes.structure + bytes.micromaps);
	}

	// The micromaps of what deforms are its draws' together, so none of them brings them.
	std::map<std::pair<std::uint32_t, std::uint32_t>, std::uint64_t> micromapped;
	std::uint32_t traced = 0;
	std::vector<RayCandidate> candidates;
	candidates.reserve(m_candidates.size() + m_stills.size());
	for (const Candidate &candidate : m_candidates)
	{
		const Surface &surface = m_surfaces[candidate.surface];
		traced += surface.Instances();
		if (ranges[candidate.draw].vertices == 0)
		{
			candidates.push_back(
			    {candidate.draw, candidate.distance, candidate.surface, sharedBytes[candidate.surface],
			     surface.Instances()});
			continue;
		}
		const StructureBytes bytes =
		    Measure(MeasuredOf(surface, true), surface, lods[candidate.draw], true);
		candidates.push_back(
		    {candidate.draw, candidate.distance,
		     static_cast<std::uint32_t>(m_surfaces.size() + candidate.draw),
		     bytes.structure + bytes.scratch, surface.Instances()});
		micromapped[{candidate.surface, lods[candidate.draw]}] = bytes.micromaps;
	}

	// The still things of a model a holder has are one, by their place after the draws.
	const auto firstStill = static_cast<std::uint32_t>(draws.size());
	for (std::uint32_t index = 0; index < m_stills.size(); ++index)
	{
		const StillCandidate &still = m_stills[index];
		traced += still.things;
		candidates.push_back(
		    {firstStill + index, still.distance, still.surface, sharedBytes[still.surface],
		     still.things});
	}

	// The top level takes what it does for one instance, and so much more for each other.
	std::uint64_t first = m_structures.MeasureTop(1);
	const std::uint32_t others = std::max<std::uint32_t>(traced, 2) - 1;
	const std::uint64_t each =
	    Math::DivideUp<std::uint64_t>(m_structures.MeasureTop(others + 1) - first, others);
	for (const auto &[use, bytes] : micromapped)
		first += bytes;
	const std::vector<RayCandidate> kept = PlanRayInstances(
	    std::move(candidates), room > first ? room - first : 0, each,
	    m_pDeviceContext->Capabilities().maxInstanceCount);

	std::map<std::string, std::string> givenWay = std::exchange(m_coarser, {});
	m_leftOut = 0;
	if (kept.size() != m_candidates.size() + m_stills.size())
	{
		std::map<std::string, std::uint32_t> leftOut;
		const auto leave = [&](std::uint32_t draw, std::uint32_t surface, std::uint32_t things)
		{
			if (std::ranges::binary_search(kept, draw, {}, &RayCandidate::draw))
				return;
			leftOut[m_surfaces[surface].model->Name()] += things;
			m_leftOut += things;
		};
		for (const Candidate &candidate : m_candidates)
			leave(candidate.draw, candidate.surface, 1);
		for (std::uint32_t index = 0; index < m_stills.size(); ++index)
			leave(firstStill + index, m_stills[index].surface, m_stills[index].things);
		for (const auto &[name, instances] : leftOut)
		{
			std::string &way = givenWay[name];
			way += std::format("{}{} of its instances not traced", way.empty() ? "" : ", ", instances);
		}
	}
	ReportGivenWay(std::move(givenWay));

	// A source for each surface at each level it is traced at, or the two of one partly cut out, its
	// geometries' records beside it.
	std::vector<StructureSource> sources;
	std::vector<RaySource> raySources;
	std::vector<GpuRayGeometry> geometries;
	std::map<std::pair<std::uint32_t, std::uint32_t>, std::uint32_t> sourceOf;
	const auto find = [&](std::uint32_t surfaceIndex, std::uint32_t lod)
	{
		const auto [found, added] =
		    sourceOf.try_emplace({surfaceIndex, lod}, static_cast<std::uint32_t>(sources.size()));
		if (!added)
			return found->second;
		const Surface &surface = m_surfaces[surfaceIndex];
		const Model &model = *surface.model;
		std::vector<StructureSource> made = SourcesOf(surface, lod);
		const RaySource like{
		    .record =
		        {.vertices = model.m_vertexAddress,
		         .indices = m_pDeviceContext->GetBufferAddress(model.m_indexBuffer),
		         .streams = model.m_streamAddress,
		         .firstGeometry = static_cast<std::uint32_t>(geometries.size()),
		         .flags = kRayTraced | (surface.passedBy ? kRayPassedBy : 0)},
		    .lod = lod,
		    .whole = surface.whole,
		    .bothFaces = surface.bothFaces};
		std::uint32_t before = 0;
		for (const StructureSource &source : made)
		{
			RaySource &part = raySources.emplace_back(like);
			part.part = source.part;
			before += static_cast<std::uint32_t>(source.places.size());
			if (&source != &made.back())
				part.nextFrom = before;
		}
		std::ranges::move(made, std::back_inserter(sources));
		for (std::size_t place = 0; place < surface.places.size(); ++place)
		{
			const ModelPrimitive &primitive =
			    model.m_primitives.at(model.m_lods.at(lod).firstPrimitive + surface.places[place]);
			std::uint32_t material = surface.materials[place];
			if (place >= surface.places.size() - surface.panes)
			{
				const std::optional<std::uint32_t> plain = PlainPane(blocks.subspan(material));
				m_hasPanePictures = m_hasPanePictures || !plain;
				material = plain.value_or(material);
			}
			geometries.push_back(
			    {static_cast<std::uint32_t>(primitive.firstIndex), material,
			     static_cast<std::uint32_t>(primitive.indexCount / kTriangleVertices),
			     primitive.texCoordDensity});
		}
		return found->second;
	};
	std::vector<PlannedInstance> planned(std::max<std::size_t>(draws.size(), 1));
	std::vector<std::uint32_t> atRest(m_surfaces.size(), kNoSource);
	std::uint32_t place = 0;

	// The records of what stands still, one for all of a surface's, after the draws'.
	std::vector<GpuRayInstance> stillRecords;
	std::vector<std::uint32_t> recordOf(m_surfaces.size(), kNoSource);
	for (const RayCandidate &candidate : kept)
	{
		const std::uint32_t draw = candidate.draw;
		if (draw >= firstStill)
		{
			const StillCandidate &still = m_stills[draw - firstStill];
			if (atRest[still.surface] == kNoSource)
				atRest[still.surface] = find(still.surface, m_surfaces[still.surface].lod);
			const std::uint32_t source = atRest[still.surface];
			if (recordOf[still.surface] == kNoSource)
			{
				recordOf[still.surface] =
				    static_cast<std::uint32_t>(planned.size() + stillRecords.size());
				stillRecords.push_back(raySources[source].record);
				stillRecords.back().flags &= ~kRayPassedBy;
			}
			m_placed[still.still] = {
			    .like =
			        {.source = source,
			         .draw = recordOf[still.surface],
			         .bothFaces = raySources[source].bothFaces},
			    .count = still.things};
			continue;
		}
		const std::uint32_t surface = m_surfaceOf[draw];
		if (ranges[draw].vertices != 0)
			planned[draw] = {place, find(surface, lods[draw])};
		else
		{
			if (atRest[surface] == kNoSource)
				atRest[surface] = find(surface, m_surfaces[surface].lod);
			planned[draw] = {place, atRest[surface]};
		}
		place += candidate.instances;
	}

	// A pixel may name a draw that is not traced and show one that is: an outlined canopy's ID lies
	// over what is behind it.
	GpuRayInstance untraced{.lift = stillLift};
	for (const glm::vec2 &lift : lifts)
		untraced.lift = glm::max(untraced.lift, lift);
	const RayInstancePlan plan{
	    .draws = draws,
	    .planned = planned,
	    .sources = raySources,
	    .drawnWhole = drawnWhole,
	    .lifts = lifts,
	    .ranges = ranges,
	    .deformed = m_pDeviceContext->GetBufferAddress(deformed),
	    .untraced = untraced};
	m_instances.resize(place);
	m_records.resize(planned.size());
	const VkDeviceSize recordBytes = m_records.size() * sizeof(GpuRayInstance);
	const VkDeviceSize stillBytes = stillRecords.size() * sizeof(GpuRayInstance);
	Ensure(slot.instances, recordBytes + stillBytes, MemoryUse::Upload, "ray-instances");
	if (stillBytes != 0)
		m_pDeviceContext->WriteBuffer(slot.instances, stillRecords.data(), stillBytes, recordBytes);
	m_workers.ParallelFor(
	    m_records.size(), kDrawsAChunk,
	    [&](std::size_t begin, std::size_t end)
	    {
		    WriteRayInstances(plan, begin, end, m_instances, m_records);
		    m_pDeviceContext->WriteBuffer(
		        slot.instances, &m_records[begin], (end - begin) * sizeof(GpuRayInstance),
		        begin * sizeof(GpuRayInstance));
	    });
	m_structures.Plan(slotIndex, sources, m_instances, room, m_workers, m_placed);
	m_checks.builds += m_structures.Stats().builds;
	m_checks.refits += m_structures.Stats().refits;

	// Before a local light, whichever way it is, casts what reaches into the range, as an instance
	// does.
	constexpr glm::dvec3 kAnyWay{0.0};
	std::vector<glm::vec4> bodies;
	for (const std::uint32_t index : m_bodies)
		if (const Math::DSphere body{
		        glm::dvec3{draws[index].renderTransform[3]}, draws[index].occluderRadius};
		    MayShade(body, towardsSun, kRayTracingRange) ||
		    (lightsCast && MayShade(body, kAnyWay, kRayTracingRange)))
			bodies.emplace_back(glm::vec3{body.centre}, static_cast<float>(body.radius));

	// Never empty, as a buffer is not: a body of no radius shadows nothing.
	if (bodies.empty())
		bodies.emplace_back(0.0f);
	slot.bodyBytes = bodies.size() * sizeof(glm::vec4);
	Ensure(slot.bodies, slot.bodyBytes, MemoryUse::Upload, "ray-bodies");
	m_pDeviceContext->WriteBuffer(slot.bodies, bodies.data(), slot.bodyBytes);
	if (geometries.empty())
		geometries.emplace_back();
	const VkDeviceSize geometryBytes = geometries.size() * sizeof(GpuRayGeometry);
	Ensure(slot.geometries, geometryBytes, MemoryUse::Upload, "ray-geometries");
	Ensure(slot.check, sizeof(GpuRayCheck), MemoryUse::Readback, "ray-check");
	m_pDeviceContext->WriteBuffer(slot.geometries, geometries.data(), geometryBytes);

	// Cleared by the host before the frame is submitted, which makes the write visible to it.
	constexpr GpuRayCheck kCleared{};
	m_pDeviceContext->WriteBuffer(slot.check, &kCleared, sizeof(kCleared));
	WriteSet(slot);
}


void RayScene::Rest()
{
	if (m_structures.Stats().Bytes() != 0)
		m_structures.Release();
	m_surfaces.clear();
	m_candidates.clear();
	m_stills.clear();
	m_placed.clear();
	m_bodies.clear();
	m_leftOut = 0;
}


void RayScene::ReportGivenWay(std::map<std::string, std::string> now)
{
	for (const auto &[name, way] : now)
		if (const auto last = m_givenWay.find(name); last == m_givenWay.end() || last->second != way)
			Core::Log(
			    Core::Severity::Info, kRender, "model {}: {}, for the geometry budget", name, way);
	for (const auto &[name, way] : m_givenWay)
		if (!now.contains(name))
			Core::Log(
			    Core::Severity::Info, kRender, "model {}: what is traced of it no longer gives way",
			    name);
	m_givenWay = std::move(now);
}


void RayScene::Ensure(Buffer &buffer, VkDeviceSize bytes, MemoryUse use, const char *name)
{
	// The slot's fence has been waited on, so nothing in flight reads the one replaced.
	if (bytes <= buffer.size)
		return;
	const VkDeviceSize size = GrownCapacity(buffer.size, bytes);
	buffer = {};
	buffer = m_pDeviceContext->CreateBuffer(size, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, use, name);
}


void RayScene::WriteSet(Slot &slot)
{
	const VkAccelerationStructureKHR top = m_structures.Top();
	VkWriteDescriptorSetAccelerationStructureKHR structure{};
	structure.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET_ACCELERATION_STRUCTURE_KHR;
	structure.accelerationStructureCount = 1;
	structure.pAccelerationStructures = &top;
	const VkDescriptorBufferInfo instances{slot.instances.handle, 0, slot.instances.size};
	const VkDescriptorBufferInfo geometries{slot.geometries.handle, 0, slot.geometries.size};
	const VkDescriptorBufferInfo check{slot.check.handle, 0, slot.check.size};

	// The bodies there are and no more, which the program counts by the range.
	const VkDescriptorBufferInfo bodies{slot.bodies.handle, 0, slot.bodyBytes};
	std::array<VkWriteDescriptorSet, kRayBindings> writes{};
	for (std::uint32_t binding = 0; binding < kRayBindings; ++binding)
	{
		writes[binding].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
		writes[binding].dstSet = slot.set;
		writes[binding].dstBinding = binding;
		writes[binding].descriptorCount = 1;
		writes[binding].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
	}
	writes[kStructureBinding].pNext = &structure;
	writes[kStructureBinding].descriptorType = VK_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE_KHR;
	writes[kInstanceBinding].pBufferInfo = &instances;
	writes[kGeometryBinding].pBufferInfo = &geometries;
	writes[kObjectBinding].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
	writes[kObjectBinding].pImageInfo = &m_objects;
	writes[kCheckBinding].pBufferInfo = &check;
	writes[kBodyBinding].pBufferInfo = &bodies;
	vkUpdateDescriptorSets(
	    m_pDeviceContext->GetLogicalDevice(), kRayBindings, writes.data(), 0, nullptr);
}


void RayScene::RecordStructures(VkCommandBuffer commandBuffer) const
{
	m_structures.Record(commandBuffer);
}


void RayScene::RecordCheck(
    std::uint32_t slotIndex, VkCommandBuffer commandBuffer, VkDescriptorSet frameSet, VkExtent2D extent,
    const glm::vec2 &sampleAt)
{
	Slot &slot = m_slots.at(slotIndex);
	vkCmdBindPipeline(commandBuffer, VK_PIPELINE_BIND_POINT_COMPUTE, m_checkPipeline);
	const std::array<VkDescriptorSet, 3> sets{frameSet, m_materials.GetTextureSet(), slot.set};
	vkCmdBindDescriptorSets(
	    commandBuffer, VK_PIPELINE_BIND_POINT_COMPUTE, m_checkLayout, 0,
	    static_cast<std::uint32_t>(sets.size()), sets.data(), 0, nullptr);
	const auto place = static_cast<std::uint32_t>(m_frame % (kCheckStride * kCheckStride));
	const RayCheckPush push{{place % kCheckStride, place / kCheckStride}, kCheckStride, 0, sampleAt};
	vkCmdPushConstants(
	    commandBuffer, m_checkLayout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(push), &push);
	constexpr std::uint32_t kGroupPixels = kCheckStride * kCheckGroupSize;
	vkCmdDispatch(
	    commandBuffer, Math::DivideUp(extent.width, kGroupPixels),
	    Math::DivideUp(extent.height, kGroupPixels), 1);

	VkMemoryBarrier2 toHost{};
	toHost.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER_2;
	toHost.srcStageMask = VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT;
	toHost.srcAccessMask = VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT;
	toHost.dstStageMask = VK_PIPELINE_STAGE_2_HOST_BIT;
	toHost.dstAccessMask = VK_ACCESS_2_HOST_READ_BIT;
	VkDependencyInfo dependency{};
	dependency.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO;
	dependency.memoryBarrierCount = 1;
	dependency.pMemoryBarriers = &toHost;
	vkCmdPipelineBarrier2(commandBuffer, &dependency);
	slot.checkPending = true;
}


void RayScene::ReadCheck(std::uint32_t slotIndex)
{
	Slot &slot = m_slots.at(slotIndex);
	if (!std::exchange(slot.checkPending, false))
		return;
	GpuRayCheck found;
	m_pDeviceContext->ReadBuffer(slot.check, &found, sizeof(found));
	++m_checks.frames;
	m_checks.pixels += found.pixels;
	m_checks.hits += found.hits;
	m_checks.agreed += found.agreed;
	if (found.failures == 0)
		return;

	// Reported once, and counted after, as the meshlet check's are.
	const bool first = m_checks.failures == 0;
	m_checks.failures += found.failures;
	if (!first)
		return;
	constexpr std::array<std::string_view, 4> kRules{
	    "", "what is drawn is not hit", "what is drawn is hit at another depth",
	    "what is hit is not drawn"};
	const auto draw = [](std::uint32_t name)
	{ return name == 0 ? std::string{"nothing"} : std::format("draw {}", name - 1); };
	m_checks.firstFailure = std::format(
	    "{} of its pixels, the first at {}, {}: {}: the prepass has {} at {} m, a ray {} at {} m",
	    found.failures, found.pixel.x, found.pixel.y,
	    kRules.at(std::min<std::size_t>(found.rule, kRules.size() - 1)), draw(found.drawn),
	    found.drawnDepth, draw(found.traced), found.tracedDepth);
	Core::Log(
	    Core::Severity::Error, kRender, "ray check, frame {}: {}", m_frame, m_checks.firstFailure);
}


void RayScene::RecordView(
    std::uint32_t slot, VkCommandBuffer commandBuffer, VkDescriptorSet frameSet, VkImageView target,
    VkExtent2D extent) const
{
	VkRenderingAttachmentInfo color{};
	color.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO;
	color.imageView = target;
	color.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
	color.loadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
	color.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
	VkRenderingInfo rendering{};
	rendering.sType = VK_STRUCTURE_TYPE_RENDERING_INFO;
	rendering.renderArea = {{0, 0}, extent};
	rendering.layerCount = 1;
	rendering.colorAttachmentCount = 1;
	rendering.pColorAttachments = &color;
	vkCmdBeginRendering(commandBuffer, &rendering);
	const VkViewport viewport{
	    0.0f, 0.0f, static_cast<float>(extent.width), static_cast<float>(extent.height), 0.0f, 1.0f};
	const VkRect2D scissor{{0, 0}, extent};
	vkCmdSetViewport(commandBuffer, 0, 1, &viewport);
	vkCmdSetScissor(commandBuffer, 0, 1, &scissor);
	vkCmdBindPipeline(commandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS, m_viewPipeline);
	const std::array<VkDescriptorSet, 3> sets{
	    frameSet, m_materials.GetTextureSet(), m_slots.at(slot).set};
	vkCmdBindDescriptorSets(
	    commandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS, m_viewLayout, 0,
	    static_cast<std::uint32_t>(sets.size()), sets.data(), 0, nullptr);
	vkCmdDraw(commandBuffer, kTriangleVertices, 1, 0, 0);
	vkCmdEndRendering(commandBuffer);
}


void RayScene::Report(FrameStats &stats) const
{
	const StructureStats &structures = m_structures.Stats();
	stats.rayInstances = structures.instances;
	stats.rayInstancesLeftOut = m_leftOut;
	stats.rayBuilds = structures.builds;
	stats.rayRefits = structures.refits;
	stats.rayModelBytes = structures.modelBytes;
	stats.rayDeformedBytes = structures.deformedBytes;
	stats.rayTopBytes = structures.topBytes;
}
} // namespace Jettison::Render
