#pragma once

#include <glm/glm.hpp>
#include <vulkan/vulkan.h>

#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

#include <jettison/render/FrameStats.h>
#include <jettison/render/RayTracing.h>

#include "vulkan/AccelerationStructures.h"
#include "vulkan/DeviceContext.h"
#include "vulkan/Owned.h"
#include "vulkan/PipelineCache.h"
#include "vulkan/SceneDraws.h"

namespace Jettison::Render
{
class MaterialCache;
class ModelCache;
struct MaterialBinding;

// A draw as a hit finds it, by its index: rays.glsl's RayInstance, std430.
struct GpuRayInstance
{
	VkDeviceAddress vertices{0};
	VkDeviceAddress indices{0};
	VkDeviceAddress streams{0};
	VkDeviceAddress deformed{0};
	std::uint32_t firstGeometry{0};
	std::uint32_t flags{0};
	glm::vec2 lift{0.0f};
	glm::vec4 emissiveScale{1.0f};
};
static_assert(sizeof(GpuRayInstance) == 64);
static_assert(offsetof(GpuRayInstance, indices) == 8);
static_assert(offsetof(GpuRayInstance, streams) == 16);
static_assert(offsetof(GpuRayInstance, deformed) == 24);
static_assert(offsetof(GpuRayInstance, firstGeometry) == 32);
static_assert(offsetof(GpuRayInstance, flags) == 36);
static_assert(offsetof(GpuRayInstance, lift) == 40);
static_assert(offsetof(GpuRayInstance, emissiveScale) == 48);

// GpuRayInstance::flags: rays.glsl's kRayTraced, kRayExact and kRayPassedBy.
inline constexpr std::uint32_t kRayTraced = 1;
inline constexpr std::uint32_t kRayExact = 2;
inline constexpr std::uint32_t kRayPassedBy = 4;

// What the instances of a source share (StructureSource): their records' fields, the level it is
// traced at, and of its surface whether every triangle is drawn and by none of its own rules
// (kRayExact), and whether its back faces are. A surface of more than one part is a source for each,
// one after another, as their geometries are.
struct RaySource
{
	GpuRayInstance record;
	std::uint32_t lod{0};
	bool whole{false};
	bool bothFaces{false};
	RayPart part{RayPart::Whole};

	// Where the next part's geometries start among the surface's, which is the next source; 0 for the
	// last.
	std::uint32_t nextFrom{0};
};

inline constexpr std::uint32_t kNotTraced = ~std::uint32_t{0};

// Where a draw's instance goes among the frame's, or kNotTraced, and its source among the sources; the
// other parts of one that has more are at the next of each (RaySource::nextFrom).
struct PlannedInstance
{
	std::uint32_t place{kNotTraced};
	std::uint32_t source{0};
};

// What the frame's instances are written from, by draw but for the sources (RayScene::Write).
struct RayInstancePlan
{
	std::span<const SceneDrawCommand> draws;
	std::span<const PlannedInstance> planned;
	std::span<const RaySource> sources;
	std::span<const std::uint32_t> drawnWhole;
	std::span<const glm::vec2> lifts;
	std::span<const DeformRange> ranges;
	VkDeviceAddress deformed{0};

	// The record of a draw that is not traced.
	GpuRayInstance untraced;
};

// The records of the draws in [begin, end), and their instances: a worker's chunk, which writes no
// other draw's.
void WriteRayInstances(
    const RayInstancePlan &plan, std::size_t begin, std::size_t end,
    std::span<TracedInstance> instances, std::span<GpuRayInstance> records);

// Still things of a model the GPU chooses (StillRenderer), each to be an instance it places itself: how
// many there are, and how far off the nearest may be.
struct StillInstances
{
	const Model *model{nullptr};
	std::uint32_t things{0};
	double distance{0.0};
};

// A geometry of a structure as a hit finds it: rays.glsl's RayGeometry, std430.
struct GpuRayGeometry
{
	std::uint32_t firstIndex{0};
	std::uint32_t materialOffset{0};
	std::uint32_t triangles{0};
	float density{0.0f};
};
static_assert(sizeof(GpuRayGeometry) == 16);
static_assert(offsetof(GpuRayGeometry, materialOffset) == 4);
static_assert(offsetof(GpuRayGeometry, triangles) == 8);
static_assert(offsetof(GpuRayGeometry, density) == 12);

// What the ray check wrote: ray_check.comp's RayCheckResult, std430.
struct GpuRayCheck
{
	std::uint32_t pixels{0};
	std::uint32_t hits{0};
	std::uint32_t agreed{0};
	std::uint32_t failures{0};
	glm::uvec2 pixel{0};
	std::uint32_t drawn{0};
	std::uint32_t traced{0};
	float drawnDepth{0.0f};
	float tracedDepth{0.0f};
	std::uint32_t rule{0};
	std::uint32_t unused{0};
};
static_assert(sizeof(GpuRayCheck) == 48);
static_assert(offsetof(GpuRayCheck, failures) == 12);
static_assert(offsetof(GpuRayCheck, pixel) == 16);
static_assert(offsetof(GpuRayCheck, drawn) == 24);
static_assert(offsetof(GpuRayCheck, traced) == 28);
static_assert(offsetof(GpuRayCheck, drawnDepth) == 32);
static_assert(offsetof(GpuRayCheck, tracedDepth) == 36);
static_assert(offsetof(GpuRayCheck, rule) == 40);

// What a pane leaves of a light, for GpuRayGeometry::materialOffset (panes.glsl's PackPane), by its
// material's block in the frame's; none where it is read from a texture, the vertices' colours or an
// alpha test, which a ray does itself.
std::optional<std::uint32_t> PlainPane(std::span<const glm::vec4> block);

// The scene as rays are traced against it (docs/rendering.md, "Ray tracing"), on a device whose
// ray-tracing path is on, and only in a frame that something traces in: which of the frame's draws are
// in the structures and at which level, within the ray-tracing range and the geometry budget; the
// records a hit's surface and material are fetched through; the bodies a ray towards the sun may meet;
// and the debug view's program and the ray check's. The lit programs' ray variants trace through its
// set too. The renderer runs it: Gather once the frame's materials are resolved, PlanLevels before the
// deformed draws are planned, Write once the frame's draws are, and the Records in their passes.
class RayScene
{
  public:
	RayScene(
	    std::shared_ptr<DeviceContext> pDeviceContext, PipelineCache &pipelines,
	    MaterialCache &materials, ModelCache &models, VkDescriptorSetLayout frameLayout,
	    VkDescriptorSetLayout textureLayout, std::uint32_t framesInFlight, Jobs::WorkerPool &workers);

	RayScene(const RayScene &) = delete;

	RayScene &operator=(const RayScene &) = delete;

	// The frame's start, after its fence.
	void BeginFrame(std::uint64_t frameNumber);

	// Set 2 of a program that traces (rays.glsl), and a slot's, written by Write.
	VkDescriptorSetLayout SetLayout() const
	{
		return m_setLayout;
	}

	VkDescriptorSet Set(std::uint32_t slot) const
	{
		return m_slots.at(slot).set;
	}

	// The frame's draws that could be traced, with the material each is drawn with (null for its
	// model's own): not a stand-in that is giving way (StandIn), whose place what it stands for has;
	// and its still things that could, their models drawn with their own. Without plantsOcclude every
	// other ray of ambient occlusion's passes by the draws with a leaf's material, but not such still
	// things. With panesTint what tints a light is in the structures too, for the lights' rays alone.
	void Gather(
	    std::span<const SceneDrawCommand> draws, std::span<const MaterialBinding *const> materials,
	    std::span<const StillInstances> stills, bool plantsOcclude, bool panesTint);

	// Whether a frame so far had a pane a light's ray may meet (PipelineCache.h's kFitsPanes).
	bool HasPanes() const
	{
		return m_hasPanes;
	}

	// And one that reads a texture, or its vertices' colours, for what it lets by (kFitsPanePictures).
	bool HasPanePictures() const
	{
		return m_hasPanePictures;
	}

	// The level each model gathered is traced at, for the structures and the deformed vertices to take
	// at most room bytes together, the models' giving way first; the levels are asked of the model
	// cache. The draws' levels are those each is drawn at. Returns the most vertices the deform pass
	// may write then.
	std::uint32_t PlanLevels(std::span<const std::uint32_t> lods, std::uint64_t room);

	// How far what rays hit of a draw may stray from the draw at a level, or by a cut of its meshlets
	// for none, in metres (RayStray), after PlanLevels: the level it is posed at, where the deform pass
	// poses it, or none.
	float Stray(
	    std::uint32_t draw, std::optional<std::uint32_t> drawnLod,
	    std::optional<std::uint32_t> posedLod, float largestScale) const;

	// The same of any draw at rest by its model's meshlets and its own materials, for a scale of 1: 0
	// where none is traced.
	float StrayOf(const Model &model, std::optional<std::uint32_t> drawnLod = std::nullopt) const;

	// How the view draws a draw (Write): whole, on the indexed path at a level, or kNotDrawnWhole.
	static constexpr std::uint32_t kNotDrawnWhole = ~std::uint32_t{0};

	// The frame's instances, those room bytes hold, planned (AccelerationStructures::Plan) and their
	// records written, after PlanLevels and the deforms' plan: their ranges, their vertices' buffer,
	// the levels the draws are drawn at, how the view draws each, and how far off each an
	// ambient-occlusion ray starts (GpuRayInstance::lift); the materials' blocks, by which panes are
	// tinted; and the bodies that may stand before the
	// sun, in this direction (MayShade), or any way, where local lights cast shadows or reflections are
	// traced (lightsCast). The still things' lift is the most of any's.
	void Write(
	    std::uint32_t slot, std::span<const SceneDrawCommand> draws,
	    std::span<const std::uint32_t> lods, std::span<const std::uint32_t> drawnWhole,
	    std::span<const glm::vec2> lifts, const glm::vec2 &stillLift,
	    std::span<const DeformRange> ranges, const Buffer &deformed, std::span<const glm::vec4> blocks,
	    const glm::dvec3 &towardsSun, bool lightsCast, std::uint64_t room);

	// What the device is to write of each of the still things gathered, after Write: a count of none
	// for those not traced.
	std::span<const PlacedInstances> Stills() const
	{
		return m_placed;
	}

	// Nothing traces this frame: the structures are given up, if there are any.
	void Rest();

	// Where the ray check reads the prepass's object IDs, before Write's set is.
	void SetObjects(VkSampler sampler, VkImageView view)
	{
		m_objects = {sampler, view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
	}

	void RecordStructures(VkCommandBuffer commandBuffer) const;

	// sampleAt: where in a pixel, on the unjittered screen, the prepass has its first sample.
	void RecordCheck(
	    std::uint32_t slot, VkCommandBuffer commandBuffer, VkDescriptorSet frameSet, VkExtent2D extent,
	    const glm::vec2 &sampleAt);

	void RecordView(
	    std::uint32_t slot, VkCommandBuffer commandBuffer, VkDescriptorSet frameSet, VkImageView target,
	    VkExtent2D extent) const;

	// What the slot's last check found, once its fence says it is done, into the totals.
	void ReadCheck(std::uint32_t slot);

	// The last Write's structures, into the frame's stats.
	void Report(FrameStats &stats) const;

	// AccelerationStructures::BytesOf.
	std::uint64_t BytesOf(const Model &model) const
	{
		return m_structures.BytesOf(model);
	}

	const RayCheckTotals &Checks() const
	{
		return m_checks;
	}

  private:
	// What rays hit of a model drawn with a material, or its own: the primitives that are not
	// transparent, or that tint a light, by their places in a level, and each one's material's block.
	struct Surface
	{
		const Model *model{nullptr};
		std::vector<std::uint32_t> places;
		std::vector<std::uint32_t> materials;
		bool bothFaces{false};

		// Every primitive of it is drawn, by its triangles alone: none is transparent or alpha-tested,
		// or double-sided beside one that is not.
		bool whole{true};

		// How many of the places are cut out, which come first, and how many are panes, which come
		// last: each a structure of its own.
		std::uint32_t cutOut{0};
		std::uint32_t panes{0};

		// What cuts each of those out (MaterialBinding::cutOut); empty where the budget has no room for
		// micromaps.
		std::vector<std::uint64_t> cutOutBy;

		// The instances a draw of it is traced as.
		std::uint32_t Instances() const
		{
			return (cutOut != 0 ? 1 : 0) + (cutOut + panes != places.size() ? 1 : 0) +
			       (panes != 0 ? 1 : 0);
		}

		// The level it is traced at where nothing deforms it.
		std::uint32_t lod{0};

		// It is an everyday plant's, which every other ray of ambient occlusion's passes by.
		bool passedBy{false};
	};
	static constexpr std::uint32_t kNoSurface = ~std::uint32_t{0};

	struct Candidate
	{
		std::uint32_t draw{0};
		std::uint32_t surface{0};
		double distance{0.0};
		bool deformed{false};
	};

	// A draw as Gather's workers leave it, so that the passes on one thread read this and not the
	// draw, whose cache lines the workers hold: its model, null where nothing traces it.
	struct Reached
	{
		const Model *model{nullptr};
		double distance{0.0};
		bool deformed{false};
		bool body{false};
	};
	struct Slot
	{
		Buffer instances;
		Buffer geometries;
		Buffer bodies;
		VkDeviceSize bodyBytes{0};
		Buffer check;
		VkDescriptorSet set{VK_NULL_HANDLE};
		bool checkPending{false};
	};

	Surface MakeSurface(const Model &model, const MaterialBinding *pMaterial) const;

	// The surface's structures at a level: of what is cut out, of what is whole, and of its panes.
	static std::vector<StructureSource> SourcesOf(const Surface &surface, std::uint32_t lod);

	// All of them together, by AccelerationStructures::Measure, kept: by level, those of a surface
	// found once for all its levels.
	using Measured = std::vector<std::optional<StructureBytes>>;
	Measured &MeasuredOf(const Surface &surface, bool deformed);

	const StructureBytes &Measure(
	    Measured &measured, const Surface &surface, std::uint32_t lod, bool deformed) const;

	// Logs each model newly traced at a coarser level than its cook's, or with other instances left
	// out, for the budget, and each that no longer is.
	void ReportGivenWay(std::map<std::string, std::string> now);

	void WriteSet(Slot &slot);

	void Ensure(Buffer &buffer, VkDeviceSize bytes, MemoryUse use, const char *name);

	std::shared_ptr<DeviceContext> m_pDeviceContext;
	MaterialCache &m_materials;
	ModelCache &m_models;
	Jobs::WorkerPool &m_workers;
	AccelerationStructures m_structures;
	Owned<VkDescriptorSetLayout> m_setLayout;
	Owned<VkDescriptorPool> m_pool;
	Owned<VkPipelineLayout> m_viewLayout;
	Owned<VkPipelineLayout> m_checkLayout;
	PipelineRef m_viewPipeline;
	PipelineRef m_checkPipeline;
	std::vector<Slot> m_slots;
	VkDescriptorImageInfo m_objects{};
	std::uint64_t m_frame{0};
	std::vector<Surface> m_surfaces;
	bool m_plantsOcclude{true};
	bool m_panesTint{false};
	bool m_hasPanes{false};
	bool m_hasPanePictures{false};
	std::map<std::pair<const Model *, const MaterialBinding *>, std::uint32_t> m_known;
	std::vector<Candidate> m_candidates;
	std::vector<Reached> m_reached;

	// The still things gathered, by their places there, those of no surface left out.
	struct StillCandidate
	{
		std::uint32_t still{0};
		std::uint32_t surface{0};
		std::uint32_t things{0};
		double distance{0.0};
	};
	std::vector<StillCandidate> m_stills;
	std::vector<PlacedInstances> m_placed;

	// The draws that are bodies.
	std::vector<std::uint32_t> m_bodies;

	// By draw: a candidate's surface, or kNoSurface.
	std::vector<std::uint32_t> m_surfaceOf;

	// The last Write's, resized and not filled, so the workers alone write them.
	std::vector<TracedInstance> m_instances;
	std::vector<GpuRayInstance> m_records;
	std::map<
	    std::tuple<
	        std::uint64_t, bool, std::vector<std::uint32_t>, std::uint32_t, std::uint32_t,
	        std::vector<std::uint64_t>>,
	    Measured, std::less<>>
	    m_measured;

	// What gave way to the budget, by the model's name: the last frame's, and this one's levels until
	// its instances are planned.
	std::map<std::string, std::string> m_givenWay;
	std::map<std::string, std::string> m_coarser;
	std::uint32_t m_leftOut{0};
	RayCheckTotals m_checks;
};
} // namespace Jettison::Render
