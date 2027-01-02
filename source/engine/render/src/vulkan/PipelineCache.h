#pragma once

#include <vulkan/vulkan.h>

#include <compare>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <filesystem>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <stop_token>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

#include "vulkan/Owned.h"
#include "vulkan/ProgramFiles.h"

namespace Jettison::Render
{
class DeviceContext;

// The vertex stream a program reads.
enum class VertexLayout
{
	None,    // generated from the vertex index: the fullscreen triangle
	Mesh,    // Render::Vertex
	Plant,   // The position and normal of one alone, seen from either side
	Line,    // Render::LineVertex
	Overlay, // Render::OverlayVertex

	// None: the meshlet stages fetch their own (meshlets.glsl). The program's task stage is every
	// meshlet program's (kMeshletTaskProgram) and its mesh stage its own, in the vertex stage's place.
	Meshlets,
};

// The specialisation constant a program's stages read their variants from: constant_id 0, a uint.
inline constexpr std::uint32_t kVariantsConstant = 0;

// The specialisation constant a fragment stage reads whether the depth prepass laid its depth from:
// constant_id 1, a bool (mesh.frag's kDepthLaid). A stage that takes it skips its fade's discard, which
// the prepass made already, so the depth test runs before it and its stencil write does not wait on it.
inline constexpr std::uint32_t kDepthLaidConstant = 1;

// The specialisation constant a masked program's fragment stage declares its masked variant's bit by
// (mesh.frag's kAlphaTestVariant): constant_id 2, a uint, whose default the material cache reads from
// the SPIR-V (UintConstant) and no pipeline sets.
inline constexpr std::uint32_t kAlphaTestVariantConstant = 2;

// The specialisation constant a ray variant's fragment stage reads whether its material may mirror the
// scene from (Geometry::MayMirror): constant_id 3, a bool (lighting.glsl's kMirrors).
inline constexpr std::uint32_t kMirrorsConstant = 3;

// The specialisation constant a stage that lights reads what there is besides plain lights from
// (PipelineCache::FitLights): constant_id 5, a uint (fits.glsl's kFitsLights), with a bit for
// lights with a shape or a picture, one for probes, one for decals, one for the scene's haze, one
// for a body's air over what stands in it, one for the haze's grid of light, one for fog placed by
// hand, one for panes that tint a light's rays, one for such panes that read a texture for it and one
// for water a camera may be in.
inline constexpr std::uint32_t kFitsLightsConstant = 5;
inline constexpr std::uint32_t kFitsShapes = 1u << 0u;
inline constexpr std::uint32_t kFitsProbes = 1u << 1u;
inline constexpr std::uint32_t kFitsDecals = 1u << 2u;
inline constexpr std::uint32_t kFitsHaze = 1u << 3u;
inline constexpr std::uint32_t kFitsAir = 1u << 4u;
inline constexpr std::uint32_t kFitsShafts = 1u << 5u;
inline constexpr std::uint32_t kFitsHazeBox = 1u << 6u;
inline constexpr std::uint32_t kFitsFogs = 1u << 7u;
inline constexpr std::uint32_t kFitsPanes = 1u << 8u;
inline constexpr std::uint32_t kFitsPanePictures = 1u << 9u;
inline constexpr std::uint32_t kFitsWater = 1u << 10u;

// The specialisation constant a fragment stage reads what it may take of its vertices from:
// constant_id 4, a uint (vertex_reads.glsl's kVertexReads).
inline constexpr std::uint32_t kVertexReadsConstant = 4;

// A lit program's variant that takes shadows by rays (lighting.glsl's RAY_QUERY) is a program
// of its own, under its name with this.
inline constexpr const char *kRayVariantSuffix = "_rays";

// Its variant that leaves a rough surface's reflection to the passes after besides (lighting.glsl's
// GLOSSY).
inline constexpr const char *kGlossyVariantSuffix = "_glossy";

// Its variant that leaves depth of field a transparent draw's own depth (lens_layer.glsl).
inline constexpr const char *kLensVariantSuffix = "_lens";

// Its two variants that share a refractive surface's work where shadows are by rays: one traces, at
// half the size, and one draws the surface with what that met (Renderer::RecordLaidRays).
inline constexpr const char *kTracedVariantSuffix = "_traced";
inline constexpr const char *kLaidVariantSuffix = "_laid";

// Its variant that gives what it made of a surface in place of its light, for a view to show
// (surface_view.glsl).
inline constexpr const char *kViewVariantSuffix = "_view";

// The depth prepass's program, which lays down each surface's motion too.
inline constexpr const char *kPrepassProgram = "depth_prepass";

// What the name of the prepass of a program that lays its own depth adds to the program's
// (Geometry::ProgramDefinition::laysDepth).
inline constexpr const char *kPrepassSuffix = "_prepass";

// The program whose task stage every meshlet program has: shaders/meshlet.task.spv.
inline constexpr const char *kMeshletTaskProgram = "meshlet";

// What the programs that choose what is drawn are named with as built with HELD
// (PipelineCache::HoldCulling).
inline constexpr std::string_view kHeldVariantSuffix = "_held";

enum class BlendMode
{
	Opaque,
	// Straight alpha, composited "over": source alpha, one minus source alpha.
	Alpha,
	// Alpha premultiplied into the colour, composited "over": one, one minus source alpha.
	Premultiplied,
	// Added to what is there: one, one.
	Additive,
	// Dual-source: the first output is the light added, the second what is let through of what is
	// behind, by colour (one, the second source's colour), so tinted glass tints what it is over.
	// The device's dualSrcBlend, which the renderer requires.
	Transmissive,
	// Colour added, and of the two alphas the lesser: a reflection over the surface it is on, whose
	// alpha says how far behind it that stands (view.glsl).
	Reflected,
};

// Everything about a graphics pipeline other than its shaders and layout: the vertex stream, the
// rasteriser, the depth test, blending, and the attachments dynamic rendering will give it.
// Viewport and scissor are dynamic state, so no pipeline depends on the window's size and a
// resize rebuilds none of them. A state with no colour format is depth only, and its program is a
// vertex stage alone unless it has a fragment stage, as an alpha-tested cascade's has.
struct RenderState
{
	VertexLayout vertices{VertexLayout::Mesh};
	VkPrimitiveTopology topology{VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST};
	VkCullModeFlags cullMode{VK_CULL_MODE_BACK_BIT};
	bool depthTest{true};
	bool depthWrite{true};
	VkCompareOp depthCompare{VK_COMPARE_OP_LESS};

	// Depth clamped to the viewport's range rather than clipped by it, so a caster nearer the sun
	// than a shadow map reaches is still drawn (the device is required to have depthClamp).
	bool depthClamp{false};

	// The rasteriser's depth bias, constant and by slope; none when both are zero.
	float depthBiasConstant{0.0f};
	float depthBiasSlope{0.0f};

	// The stencil test, with the reference set per draw as dynamic state when it is on: what a
	// fragment's stencil is compared with, under the compare mask, and what is written, under the
	// write mask, where it passes both tests.
	bool stencilTest{false};
	VkCompareOp stencilCompare{VK_COMPARE_OP_ALWAYS};
	VkStencilOp stencilPass{VK_STENCIL_OP_KEEP};
	std::uint8_t stencilCompareMask{0xff};
	std::uint8_t stencilWriteMask{0};
	BlendMode blend{BlendMode::Opaque};

	// Off for a draw into the stencil alone that still has the rendering's colour attachment, such as
	// the UI's clip mask.
	bool colorWrite{true};
	VkFormat colorFormat{VK_FORMAT_UNDEFINED};

	// A second colour target, written as it is, never blended: the depth prepass's object IDs.
	VkFormat secondColorFormat{VK_FORMAT_UNDEFINED};

	// And a third: its motion. The opaque pass has both too for what it leaves the glossy reflections'.
	VkFormat thirdColorFormat{VK_FORMAT_UNDEFINED};
	VkFormat depthFormat{VK_FORMAT_UNDEFINED};

	// The rendering's stencil attachment, which is the depth target's own aspect where both are
	// attached.
	VkFormat stencilFormat{VK_FORMAT_UNDEFINED};

	// The attachments' samples a pixel.
	VkSampleCountFlagBits samples{VK_SAMPLE_COUNT_1_BIT};

	// What the fragment stage reads of the vertices' outputs, given as specialisation constant
	// kVertexReadsConstant: all there is, or less where what is drawn is known to need less.
	std::uint32_t reads{~0u};

	friend auto operator<=>(const RenderState &, const RenderState &) = default;
};

// A program is a name: "mesh" is shaders/mesh.vert.spv and shaders/mesh.frag.spv, found through
// the asset tree's mounts, so a mod can supply a program over the base one; a depth-only program,
// such as "shadow_depth", is its vertex stage alone. The layout is the renderer's, made once for
// its lifetime, so keying on its handle cannot outlive it.
struct PipelineKey
{
	std::string program;
	RenderState state;
	VkPipelineLayout layout{VK_NULL_HANDLE};

	// The program's variants (Geometry::ProgramVariant), given to every stage as specialisation
	// constant kVariantsConstant, so each set of them is a pipeline of its own.
	std::uint32_t variants{0};

	// Its depth is the prepass's, given as specialisation constant kDepthLaidConstant.
	bool depthLaid{false};

	// Its material may mirror the scene by a ray, given as specialisation constant kMirrorsConstant.
	bool mirrors{true};

	friend auto operator<=>(const PipelineKey &, const PipelineKey &) = default;
};

// A pipeline being made on a worker (PipelineCache.cpp).
struct PipelineBuild;

// Where a pipeline of the cache's is, written on the main thread alone: empty while it is first made,
// under build, and for good, with why, where that failed, until its program reloads.
struct PipelineSlot
{
	Owned<VkPipeline> pipeline;
	std::shared_ptr<PipelineBuild> pBuild;
	std::optional<std::string> failure;
};

// A pipeline of the cache's, read through the cache's slot each time it is bound, so the one a
// program's reload builds (PipelineCache::ReloadChanged) is what every holder binds from then on.
// Valid while the cache is.
class PipelineRef
{
  public:
	PipelineRef() = default;

	// Empty, as a holder's VK_NULL_HANDLE is.
	PipelineRef(std::nullptr_t)
	{
	}

	explicit PipelineRef(const PipelineSlot &slot) : m_pSlot{&slot}
	{
	}

	operator VkPipeline() const
	{
		return m_pSlot != nullptr ? static_cast<VkPipeline>(m_pSlot->pipeline) : VK_NULL_HANDLE;
	}

	// Whether there is nothing to wait for: made, or an empty one. Throws std::runtime_error, saying
	// why, for one that could not be made.
	bool Made() const;

  private:
	const PipelineSlot *m_pSlot{nullptr};
};

// Pipelines by program and render state, made on workers the first time each is asked for, several at
// once, and kept while the cache is; it goes once no frame in flight draws with them. A driver takes up
// to seconds over one, so a frame never waits for it: what needs one is not drawn until it is made
// (docs/rendering.md, "Pipelines made off the frame"). The renderer waits for its passes' pipelines at
// start-up, so a missing or broken program is a start-up error naming its file, not a frame that
// throws. Main thread only but for its own workers.
class PipelineCache
{
  public:
	struct Options
	{
		// What asks for a material's pipelines waits for them, for a run whose frames must be the same
		// every time.
		bool settled{true};

		// Where what the driver made is kept between runs (PipelineCacheFile.h); empty for nowhere.
		std::filesystem::path directory;
	};

	// A file that is not this driver's, or is damaged, is thrown away, and one that cannot be read or
	// written costs a run nothing but the time to make its pipelines.
	PipelineCache(
	    std::shared_ptr<DeviceContext> pDeviceContext, const Vfs::FileSystem &assets,
	    const Options &options);

	// Settled, and nothing kept.
	PipelineCache(std::shared_ptr<DeviceContext> pDeviceContext, const Vfs::FileSystem &assets);

	// Stop, and keeps what is new.
	~PipelineCache();

	// Finishes the pipelines being made and drops those only asked for: before a layout one is made
	// with is destroyed, and nothing is asked for after.
	void Stop();

	PipelineCache(const PipelineCache &) = delete;

	PipelineCache &operator=(const PipelineCache &) = delete;

	// The pipeline, asked for if it was not before and perhaps not yet made (PipelineRef::Made). Its
	// SPIR-V is read here: throws naming the file where there is none or it is not SPIR-V.
	PipelineRef Ask(const PipelineKey &key);

	// A compute program is one stage, shaders/<program>.comp.spv, with nothing else to vary.
	PipelineRef AskCompute(const std::string &program, VkPipelineLayout layout);

	// The same, waited for; throws where it cannot be made.
	PipelineRef Get(const PipelineKey &key);

	PipelineRef GetCompute(const std::string &program, VkPipelineLayout layout);

	// The pipelines made since the last call put in their slots, once a frame and before anything reads
	// one, so a draw's are the same in every pass.
	void Take();

	// Take, once every pipeline asked for is made or has failed.
	void Wait();

	// Wait, and throws for the first asked for of those that could not be made.
	void Require();

	bool Settled() const
	{
		return m_settled;
	}

	// Whether a pipeline asked for is still to be taken. Never where settled: what draws with one waits
	// for it there, and how long one takes that nothing draws with must not move a frame.
	bool Making() const
	{
		return !m_settled && !(m_making.empty() && m_reloads.empty());
	}

	// Whether a program has a meshlet variant: a mesh stage (VertexLayout::Meshlets).
	bool HasMeshStage(const std::string &program) const
	{
		return m_files.Has(program, ShaderStage::Mesh);
	}

	// Has every program that lights know of those kinds (kFitsLightsConstant), from the first call on:
	// called each frame for a scene that has any. Those there are already are built again on the
	// workers and replaced as ReloadChanged's are, and until then light a light with a shape as a plain
	// one, and nothing by probes, lay no decal and show no haze. Between frames only.
	void FitLights(std::uint32_t kinds);

	// The kinds they know of, or are being built for.
	std::uint32_t FittedLights() const
	{
		return m_fitsLights;
	}

	// Has each stage that there is a held variant of (kHeldVariantSuffix) built from that, or from its
	// own again, as the culling is held still or let go (docs/rendering.md, "The culling held still");
	// called each frame. What there is is built again as FitLights' is, and whether all of it is in
	// place is returned. Between frames only.
	bool HoldCulling(bool held);

	// Has every pipeline of each program whose SPIR-V changed on the disk built again, on the workers,
	// and returns the programs whose are by now, which a later call may say of this one's (this one,
	// where settled), a program with no pipeline built yet among them. A program's pipelines are
	// replaced together once all of them build, and the old ones destroyed after the device is idle;
	// one that does not build keeps those it had, logged once, naming the file, and is tried again when
	// a file of it changes again. Between frames only: no command buffer may be being recorded.
	std::vector<std::string> ReloadChanged();

	// Whether a pipeline's build has read the file, so ReloadChanged says when it is taken up again.
	bool Reads(const std::string &path) const
	{
		return m_files.Recorded(path).has_value();
	}

	std::size_t Size() const
	{
		return m_pipelines.size() + m_computePipelines.size();
	}

  private:
	// A changed program's pipelines being built again, each for its slot.
	struct Reload
	{
		std::string program;
		std::vector<std::string> paths;
		std::vector<std::pair<PipelineSlot *, std::shared_ptr<PipelineBuild>>> builds;
	};

	// The pipeline's build, its SPIR-V read, put in the queue; or null, where only one that lights is
	// asked for and no stage of it does.
	std::shared_ptr<PipelineBuild> Start(const PipelineKey &key, bool lightingAlone = false);

	std::shared_ptr<PipelineBuild> StartCompute(const std::string &program, VkPipelineLayout layout);

	std::shared_ptr<PipelineBuild> Enqueue(PipelineBuild build);

	void AddStage(PipelineBuild &build, const std::string &program, ShaderStage stage);

	// The slot's pipeline waited for alone.
	PipelineRef Finish(const PipelineSlot &slot);

	// Those of the reloads that are done, in their programs' place, and the programs.
	std::vector<std::string> TakeReloads();

	// The reload done, in the order asked for, whether it replaced its program's pipelines: what it
	// replaced goes into replaced.
	bool Replace(Reload &reload, std::vector<Owned<VkPipeline>> &replaced);

	// A worker's loop.
	void Serve(const std::stop_token &stop);

	// The pipeline of the build, and whether the driver had it in m_cache. On a worker.
	std::pair<Owned<VkPipeline>, bool> Create(const PipelineBuild &build) const;

	std::pair<Owned<VkPipeline>, bool> CreateCompute(const PipelineBuild &build) const;

	// The driver's cache, from the file in the directory where there is a good one.
	void Open(const std::filesystem::path &directory);

	// The driver's cache written to its file: false where it grew meanwhile, to be tried again. One
	// that cannot be written is said once and not tried again.
	bool Save();

	std::shared_ptr<DeviceContext> m_pDeviceContext;
	ProgramFiles m_files;
	const bool m_settled;
	std::uint32_t m_fitsLights{0};
	bool m_held{false};

	// A map's elements stay where they are as others are added, so a PipelineRef can hold one.
	std::map<PipelineKey, PipelineSlot> m_pipelines;
	std::map<std::pair<std::string, VkPipelineLayout>, PipelineSlot> m_computePipelines;

	// The slots whose first pipeline is being made, and the programs built again, in the order asked
	// for.
	std::vector<PipelineSlot *> m_making;
	std::deque<Reload> m_reloads;

	// The programs FitLights replaced for ReloadChanged, which has not said so yet.
	std::vector<std::string> m_reloaded;

	// The driver's own, which synchronises itself; null, and so unused, where nothing is kept. Its file
	// is Save's, one worker's at a time.
	Owned<VkPipelineCache> m_cache;
	std::filesystem::path m_file;

	// What the workers share, under the mutex, a build's results included.
	std::mutex m_mutex;
	std::condition_variable_any m_asked;
	std::condition_variable_any m_finished;
	std::deque<std::shared_ptr<PipelineBuild>> m_queue;
	std::size_t m_busy{0};
	std::size_t m_made{0};
	std::size_t m_kept{0};

	// Something was made that the file does not have; and one worker is writing it.
	bool m_unsaved{false};
	bool m_saving{false};

	// Last, so they are joined before anything they use goes.
	std::vector<std::jthread> m_workers;
};
} // namespace Jettison::Render
