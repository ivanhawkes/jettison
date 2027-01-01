#pragma once

#include <vulkan/vulkan.h>

#include <glm/glm.hpp>

#include <array>
#include <cstdint>
#include <functional>
#include <limits>
#include <memory>
#include <optional>
#include <span>
#include <unordered_map>
#include <vector>

#include <jettison/render/Camera.h>
#include <jettison/render/Canopy.h>
#include <jettison/render/Culling.h>
#include <jettison/render/DrawBatches.h>
#include <jettison/render/MeshletCull.h>

#include "vulkan/DeviceContext.h"
#include "vulkan/Owned.h"
#include "vulkan/PipelineCache.h"
#include "vulkan/RayScene.h"
#include "vulkan/SceneDraws.h"

namespace Jettison::Render
{
class Model;
struct MaterialBinding;

// The still things the GPU chooses for the view and the shadow maps (docs/rendering.md, "Still things
// chosen by the GPU"): a holder's of one model whole, or none of them (Takes). Their arrays are on the
// device once, and each frame a compute pass tests each thing as Renderer::WriteInstances does a draw,
// and writes the instances, their motions and the indirect draws of those it keeps, the nearest first.
// The CPU's cost goes by the holders and models, and by groups of kGroupThings things.
//
// Destroyed once no frame in flight reads what it holds.
class StillRenderer
{
  public:
	// still_things.comp's workgroup.
	static constexpr std::uint32_t kGroupThings = 64;

	// How the view draws a model's things, by its materials.
	struct Look
	{
		// It has meshlets to draw by; and its tree's parts have, near.
		bool drawable{false};
		bool parts{false};

		// Its materials leave out the faded pixels, and one of them draws back faces.
		bool fades{false};
		bool bothFaces{false};

		// The close map shadows one of them (MaterialBinding::closeShadowed).
		bool closeShadowed{false};

		// What it is drawn by as pictures, null for its own meshlets.
		const MaterialBinding *pPictures{nullptr};
		const Model *pPictureSquare{nullptr};
	};

	// The view the things are tested against, in render space, and what their instances say of it. How
	// far off a thing is, and what hides it, is from where the levels' distances are.
	struct View
	{
		// The camera's, or one more than the shadow map's into which each casts whole (frame.glsl's
		// meshletViews): only what reaches it is laid out.
		std::size_t which{0};
		Frustum frustum;
		std::span<const HorizonOccluder> occluders;
		LodSelection lods;

		// By what share of its distance a thing may be out of the view and still be kept, to ask for
		// its meshlets' pages (Renderer::PagesAhead).
		float ahead{0.0f};

		// The pixels under which a thing is not seen (TooSmallToSee).
		float detailPixels{1.0f};

		// How far a stand-in that gives way strays, a metre off, and whether instances say how far they
		// do.
		float standInStray{0.0f};
		bool strays{false};

		// How far what rays hit of a model may stray from its meshlets, for a scale of 1.
		std::function<float(const Model &)> strayOf;
	};

	// What the pass writes to, by address: the frame's instances, their motions and a lift a thing, no
	// shadow map's things having the last two; the first of its object IDs, less one; and whether the
	// frame has a history.
	struct Target
	{
		VkDeviceAddress instances{0};
		VkDeviceAddress motions{0};
		VkDeviceAddress lifts{0};
		std::uint32_t firstObject{0};
		bool history{false};
	};

	// A mesh node of a holder's things of one model.
	struct Run
	{
		const Model *model{nullptr};
		glm::mat4 node{1.0f};

		// Its holder's things, in m_held.
		std::size_t held{0};
		Look look;
		float fade{1.0f};

		// The model's (Model::m_serial): another may come to stand at its address.
		std::uint64_t serial{0};

		// Its groups as the camera has them, in m_reaches.
		std::size_t firstReach{0};
		std::size_t reaches{0};
	};

	// Another view's has the first's pipeline, and its layout while that lives.
	StillRenderer(
	    std::shared_ptr<DeviceContext> pDeviceContext, PipelineCache &pipelines,
	    std::uint32_t framesInFlight, const StillRenderer *pFirst = nullptr);

	// The slot's last frame is done.
	void BeginFrame(std::uint64_t frame, std::uint32_t slot);

	// Another scene's things are to come.
	void Clear();

	// Whether the holder's things of the model can be the GPU's: none of them mirrors, and the frame
	// has room.
	bool Takes(const DrawCollection::Drawn &item);

	// The frame's still things that are drawn, in order, whichever way (DrawCollection::things). One
	// not drawn last frame fades in from newlyShown.
	void Collect(
	    std::span<const DrawCollection::Drawn> things, const glm::dvec3 &camera, double now,
	    double newlyShown, float fadeSeconds);

	// When a thing of a holder's, by its draw's part, was first drawn, whichever way; none for one that
	// is not drawn.
	std::optional<double> Shown(entt::entity holder, std::uint32_t part) const;

	void RetimeFades(double now, float from, float to);

	// By model, each model's together, in the order the models are met.
	std::span<const Run *const> Runs() const
	{
		return m_byModel;
	}

	// Whether the GPU draws the things of a holder that a draw of the CPU's last frame may have been
	// of.
	bool Holds(entt::entity holder) const;

	// The most pixels a unit of texture covers on any of the run's things in the view (TexelPixelsOf),
	// or atLeast, by which it need not look at the things that cannot cover more.
	double TexelPixels(const Run &run, const TexelView &view, double atLeast = 0.0) const;

	// How each model's things look, once its materials are placed.
	void Dress(const std::function<Look(const Model &)> &look);

	// The trees among them, in render space, for the canopy: none where they are what they were when
	// they were last asked for, unless all are asked for.
	std::optional<std::span<const CanopyTree>> Trees(bool all);

	// Where last frame drew the things it did that nothing draws now, in its render space.
	std::vector<Math::DSphere> Gone() const;

	// Lays out the frame's instances from the first, and adds a batch for each model and way that may
	// have any in the view (DrawBatch::indirect). Returns how many instances they take, and lays
	// nothing out where that is more than most.
	std::uint32_t Plan(
	    const View &view, std::uint32_t firstInstance, std::vector<DrawBatch> &batches,
	    std::uint32_t most = std::numeric_limits<std::uint32_t>::max());

	// The most instances Plan may take this frame for the camera's view, by what was taken (Takes).
	std::uint32_t MostInstances() const
	{
		return m_taken * 2 * kGroupThings;
	}

	// The things there are, each of which may have a lift.
	std::uint32_t Things() const
	{
		return m_things;
	}

	void Write(const View &view, const Target &target);

	// Each run's things as rays are to have them (RayScene::Gather), and the most any of them is scaled
	// by; none of a stand-in's that gives way, which rays meet what it stands for of.
	std::vector<StillInstances> Traced() const;
	double LargestScale(const Run &run) const;

	// Has the pass write each run's things into the structure's instances, after Plan and before Write;
	// for none, or a run of no count, it writes none.
	void Trace(std::span<const PlacedInstances> placed);

	// Outside a rendering, before the first pass that draws them or builds the structure of them.
	void Record(VkCommandBuffer commandBuffer) const;

	// Of an indirect batch: the most things it draws; and a draw of a primitive's, by its place among
	// the MeshletDispatches of so many.
	std::uint32_t Most(const DrawBatch &batch) const
	{
		return m_ways.at(batch.indirect - 1).most;
	}

	void DrawIndirect(
	    VkCommandBuffer commandBuffer, const DrawBatch &batch, std::uint32_t primitive,
	    std::uint32_t dispatch) const;

	// The slot's last frame's things left out, as the device counted them: outside the view, behind a
	// horizon, too small.
	const std::array<std::uint32_t, 3> &LeftOut() const
	{
		return m_plans.front().leftOut;
	}

	// How many things the slot's last frame drew in a view.
	std::uint32_t Drawn(std::size_t which) const
	{
		return m_plans.at(which).drawn;
	}

	// What the pass wrote for the slot, for a test: the draws, kDrawBytes each.
	static constexpr VkDeviceSize kDrawBytes = 5 * sizeof(std::uint32_t);
	const Buffer &Draws() const
	{
		return m_plans.front().slots[m_slot].draws;
	}

  private:
	// As still_things.comp's StillRun, StillGroup, StillDraw and StillFrame.
	struct GpuRun
	{
		std::array<glm::vec4, 3> node{};
		std::array<glm::vec4, 3> holder{};
		std::array<glm::vec4, 3> last{};
		glm::vec4 low{0.0f};
		glm::vec4 lastLow{0.0f};
		glm::vec4 bounds{0.0f};
		glm::vec4 look{0.0f};
		glm::vec4 fade{0.0f};
		VkDeviceAddress places{0};
		std::uint32_t firstParts{0};
		std::uint32_t firstWhole{0};
		std::uint32_t firstGroup{0};
		std::uint32_t groups{0};
		std::uint32_t flags{0};

		// Its place among Runs, which the pass has no use for.
		std::uint32_t run{0};

		// What its things' instances have in common, and where the first goes; 0 for none.
		glm::uvec4 traced{0};
		VkDeviceAddress tracedAt{0};
		VkDeviceAddress unused{0};
	};
	struct GpuGroup
	{
		std::uint32_t run{0};
		std::uint32_t first{0};
		std::uint32_t count{0};
		std::uint32_t unused{0};
	};
	struct GpuDraw
	{
		std::uint32_t firstGroup{0};
		std::uint32_t endGroup{0};
		std::uint32_t way{0};
		std::uint32_t places{0};
		std::uint32_t firstRow{0};
		std::uint32_t rows{0};
		std::uint32_t taskGroups{0};
		std::uint32_t indices{0};
		std::uint32_t firstIndex{0};
		std::uint32_t firstInstance{0};
		std::array<std::uint32_t, 2> unused{};
	};
	static constexpr std::size_t kMostOccluders = 8;
	struct GpuFrame
	{
		std::array<glm::vec4, 5> planes{};
		std::array<glm::vec4, 2 * kMostOccluders> occluders{};
		glm::vec4 view{0.0f};
		glm::vec4 margin{0.0f};
		glm::vec4 trees{0.0f};
		std::uint32_t occluderCount{0};
		std::uint32_t groupCount{0};
		std::uint32_t drawCount{0};
		std::uint32_t firstObject{0};
		VkDeviceAddress runs{0};
		VkDeviceAddress groups{0};
		VkDeviceAddress draws{0};
		VkDeviceAddress marks{0};
		VkDeviceAddress sums{0};
		VkDeviceAddress blocks{0};
		VkDeviceAddress tops{0};
		VkDeviceAddress commands{0};
		VkDeviceAddress instances{0};
		VkDeviceAddress motions{0};
		VkDeviceAddress lifts{0};
		VkDeviceAddress leftOut{0};
	};

	// An array on the device, known by the scene's, which it holds: where each group's things stand
	// from their holder, and the most any of them is scaled by.
	struct Group
	{
		glm::dvec3 middle{0.0};
		double radius{0.0};
		double scale{0.0};
	};
	struct Array
	{
		std::shared_ptr<const std::vector<Scene::StillPlace>> places;

		// The same but those taken out, those near one another together: what is on the device, and
		// what groups are of.
		std::vector<Scene::StillPlace> gathered;
		Buffer buffer;
		VkDeviceAddress address{0};
		std::vector<Group> groups;
		bool mirrors{false};

		// Every thing is turned and scaled evenly, so none of it is sheared.
		bool even{true};
		std::uint64_t frame{0};
	};

	// A holder's things of one model, this frame or last.
	struct Held
	{
		entt::entity holder{entt::null};
		std::size_t firstThing{0};
		std::size_t things{0};
		bool byGpu{false};
		std::shared_ptr<const std::vector<Scene::StillPlace>> places;
		glm::dmat4 world{1.0};
		glm::vec2 dither{0.0f, 1.0f};
		double shown{0.0};

		// The holder last frame, where it was drawn then.
		std::optional<glm::dmat4> last;

		// Where the GPU's stand.
		const Array *pArray{nullptr};

		// The bounds its nodes' meshes have in a thing, for what is gone.
		std::vector<Math::DSphere> bounds;
	};

	// The things of one model drawn one way: a part each of a tree's, its pictures, or its meshlets.
	struct Way
	{
		std::size_t plan{0};
		std::uint32_t most{0};
		std::vector<std::uint32_t> firstDraws;
	};

	struct Slot
	{
		Buffer frame;
		Buffer work;
		Buffer draws;
		Buffer leftOut;

		// How many things the pass is to look at, until what it left out is read.
		std::uint32_t things{0};
	};

	// What Plan laid out for a view this frame; and of the slot's last, what it left out and drew.
	struct Laid
	{
		std::vector<GpuRun> runs;
		std::vector<GpuGroup> groups;
		std::vector<GpuDraw> draws;
		std::vector<Slot> slots;
		std::array<std::uint32_t, 3> leftOut{};
		std::uint32_t drawn{0};

		void Clear();
	};

	// A group of a run's as the camera has it: its sphere, and the most a thing of it is scaled by.
	struct Reach
	{
		Math::DSphere sphere;

		// Its middle in the world.
		glm::dvec3 middle{0.0};
		double scale{0.0};

		// How far from where it stands a thing of it reaches.
		double thing{0.0};
	};
	std::span<const Reach> Reaches(const Run &run) const
	{
		return std::span{m_reaches}.subspan(run.firstReach, run.reaches);
	}

	void AddReaches(Run &run, const Held &held);

	// How many of a holder's things the GPU chooses among: those not taken out.
	static std::uint32_t Standing(const Held &held);

	// Whether these are the things of the last frame, whole then and where they were, so that its runs
	// and what goes with them are this one's.
	bool Stays(std::span<const DrawCollection::Drawn> things) const;

	// A thing's mesh from the camera.
	glm::dmat4 Relative(const Run &run, const Scene::StillPlace &place) const;

	void Fit(
	    Buffer &buffer, VkDeviceSize bytes, VkBufferUsageFlags usage, MemoryUse use, const char *name);

	std::shared_ptr<DeviceContext> m_pDeviceContext;
	Owned<VkPipelineLayout> m_ownLayout;
	VkPipelineLayout m_layout{VK_NULL_HANDLE};
	PipelineRef m_pipeline;
	std::array<Laid, kMeshletViews> m_plans;
	std::uint32_t m_slot{0};
	std::uint64_t m_frame{0};
	std::unordered_map<const void *, Array> m_arrays;

	std::vector<Held> m_held;
	std::vector<Held> m_lastHeld;
	std::vector<Run> m_runs;
	std::vector<Reach> m_reaches;

	// The runs by model, each model's in their order, in the order the models are met.
	std::vector<const Run *> m_byModel;

	// Whether this frame has the last one's runs; and whether an array has come since they were made.
	bool m_stays{false};
	bool m_arrived{false};
	bool m_traced{false};
	glm::dvec3 m_camera{0.0};
	glm::dvec3 m_lastCamera{0.0};
	std::uint32_t m_things{0};

	// The groups Takes has given out this frame.
	std::uint32_t m_taken{0};

	// This frame's, of every view.
	std::vector<Way> m_ways;

	// What Trees gave last, and what it was of.
	struct Stood
	{
		const void *places{nullptr};
		std::uint64_t model{0};
		glm::dmat4 world{1.0};
		float fade{0.0f};
		friend bool operator==(const Stood &, const Stood &) = default;
	};
	std::vector<Stood> m_stood;
	std::vector<CanopyTree> m_trees;
};
} // namespace Jettison::Render
