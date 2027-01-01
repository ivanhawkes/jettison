#pragma once

#include <vulkan/vulkan.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <limits>
#include <memory>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

#include "GradeBlend.h"
#include "vulkan/DeviceContext.h"
#include "vulkan/Environment.h"
#include "vulkan/FrameMean.h"
#include "vulkan/GpuProfiler.h"
#include "vulkan/Owned.h"
#include "vulkan/PassBarriers.h"
#include "vulkan/PipelineCache.h"
#include "vulkan/PlantRenderer.h"
#include "vulkan/RayScene.h"
#include "vulkan/SceneDraws.h"
#include "vulkan/StillRenderer.h"
#include "vulkan/Swapchain.h"
#include "vulkan/ViewState.h"
#include "vulkan/Window.h"
#include <jettison/jobs/WorkerPool.h>
#include <jettison/render/Camera.h>
#include <jettison/render/Canopy.h>
#include <jettison/render/Clusters.h>
#include <jettison/render/ColourGrade.h>
#include <jettison/render/Culling.h>
#include <jettison/render/Debris.h>
#include <jettison/render/DebugDraw.h>
#include <jettison/render/Decals.h>
#include <jettison/render/DepthPyramid.h>
#include <jettison/render/DrawBatches.h>
#include <jettison/render/FarHills.h>
#include <jettison/render/FrameData.h>
#include <jettison/render/FrameStats.h>
#include <jettison/render/GeometryBudget.h>
#include <jettison/render/IRenderer.h>
#include <jettison/render/MeshletCull.h>
#include <jettison/render/Particles.h>
#include <jettison/render/PassList.h>
#include <jettison/render/Plants.h>
#include <jettison/render/PostProcess.h>
#include <jettison/render/SceneView.h>
#include <jettison/render/Screenshot.h>
#include <jettison/render/Shadows.h>
#include <jettison/render/Temporal.h>
#include <jettison/render/Texture.h>
#include <jettison/resource/ResourceManager.h>
#include <jettison/scene/Components.h>

namespace Jettison::Resource
{
class ResourceManager;
}
namespace Jettison::Scene
{
class Scene;
}
namespace Jettison::Vfs
{
class FileSystem;
}

namespace Jettison::Render
{
class MaterialCache;
struct MaterialBinding;
class ModelCache;
class Overlay;
class OverlayRenderer;
struct OverlayPrograms;
class ProbeField;
class ShaftPrograms;
class WaterTiles;
class ScreenRenderer;
struct ScreenSource;
struct ShownScreen;

// The frame's meshlet counts (meshlets.glsl's MeshletCounts): two words a view, its triangles drawn
// and then its meshlets, and one for the camera's meshlets left out as hidden.
inline constexpr std::uint32_t kMeshletCountWords = 2 * kMeshletViews + 1;

// The least samples of a recorded frame whose mean is smooth with none of the frames' histories.
inline constexpr std::uint32_t kSamplesWithoutHistory = 8;

// The share of its distance nearer, or further into the view, that a mesh is asked for by in a
// recording: what is wanted two or three frames on is then in. At 50 m/s that is what is 6 m off or
// more, with half a picture's step between two frames; and what a camera turning 6 degrees between them
// brings in.
inline constexpr float kRecordedPagesAhead = 0.1f;

// A piece of debris to draw: its model, its emitter and the place of its emitter's frame.
struct DebrisPiece
{
	const DebrisChip *chip{nullptr};
	const Model *model{nullptr};
	entt::entity entity{entt::null};
	std::size_t frame{0};
};

// The frame, as the declared pass list docs/rendering.md describes ("The frame"): the sun's
// shadow cascades, each a depth-only rendering of every draw into one layer of the shadow map; the
// cluster passes (the index list's allocator zeroed, then the clusters' bounds and the lights
// assigned to them, both in compute); the particles stepped, in compute; an opaque pass into an
// HDR target, which draws the sky over what no surface covered, then the transparent draws back to
// front (in a frame with a refractive draw, they are a pass of their own after a copy of what it
// drew); the temporal resolve, which makes the frame's image of that and the last frame's; the post
// chain over it (docs/rendering-effects.md, "Post-processing": ambient occlusion before the opaque
// pass, from the depth prepass, and bloom and the outlines after it); an output pass that tonemaps into
// the swapchain, with the UI drawn over the result; and the cluster check's copy.
//
// The shadow map and the cluster grid's buffers are one set each, shared by the frames in flight as
// the render targets are.
// The bounds are kept between frames and rebuilt only in a frame whose projection, viewport or
// cluster range differs from the one they were built for.
//
// The scene's sky is also its environment (vulkan/Environment.h): it is baked when a scene
// loads and whenever the sky changes, before the frame that first draws it.
//
// What the CPU writes each frame lives once per frame in flight: the frame constants, the skin
// palette, the light list, the material parameters, and the command buffer that reads them; and
// what the cluster check copies out. A frame slot's fence is waited on before any of them is
// touched, so nothing a submission in flight reads is ever rewritten. The render targets are one
// set, shared by the frames in flight, because the pass list's barriers order each frame's first
// use of a target after the last frame's last use.
class Renderer : private GradeTables
{
  public:
	static constexpr uint32_t kFramesInFlight = 2;

	// The ambient access the ambient occlusion passes leave, and the jump flood's nearest seeds.
	static constexpr VkFormat kAccessFormat = VK_FORMAT_R8_UNORM;
	static constexpr VkFormat kHalfAccessFormat = VK_FORMAT_R32_UINT;
	static constexpr VkFormat kSeedFormat = VK_FORMAT_R16G16_UINT;

	// Canopy's texels.
	static constexpr VkFormat kCanopyFormat = VK_FORMAT_R16G16B16A16_SFLOAT;

	// FarHills' texels: every device filters it, as not every one need R16G16_UNORM.
	static constexpr VkFormat kFarHillsFormat = VK_FORMAT_R16G16_SFLOAT;

	// The soft shadows' (soft_shadows.glsl): each pixel's ray, its light and its shadow's width, and
	// the history it is held against; the tiles that say what has changed; and the history, a mean, its
	// frames and what it is of. And the depth prepass's normals where its alpha holds how far off the
	// surface those rays start, a length (depth_prepass.frag).
	static constexpr VkFormat kShadowRayFormat = VK_FORMAT_R8G8B8A8_UNORM;
	static constexpr VkFormat kShadowTileFormat = VK_FORMAT_R16G16B16A16_SFLOAT;
	static constexpr VkFormat kShadowHistoryFormat = VK_FORMAT_R16G16_UINT;
	static constexpr VkFormat kLiftedNormalFormat = VK_FORMAT_R16G16B16A16_SFLOAT;

	// The object IDs where what a ray to a lamp starts by is beside them (ray_start.glsl's PackLeave),
	// and the lamp each pixel's mask is of (soft_shadows.glsl's PackLamp).
	static constexpr VkFormat kLeavingIdFormat = VK_FORMAT_R32G32_SFLOAT;
	static constexpr VkFormat kLampFormat = VK_FORMAT_R8G8B8A8_UNORM;

	// The glossy reflections' (glossy.glsl): what the opaque pass leaves to trace each pixel's ray by,
	// and the weight its surface gives it; what the ray met; the tiles that say what has changed; and
	// the history, a mean, and what it is of.
	static constexpr VkFormat kGlossyPixelFormat = VK_FORMAT_R32G32_UINT;
	static constexpr VkFormat kGlossyRayFormat = VK_FORMAT_R32G32_UINT;
	static constexpr VkFormat kGlossyWeightFormat = VK_FORMAT_A2B10G10R10_UNORM_PACK32;
	static constexpr VkFormat kGlossyTileFormat = VK_FORMAT_R16G16B16A16_SFLOAT;
	static constexpr VkFormat kGlossyLightFormat = VK_FORMAT_R16G16B16A16_SFLOAT;
	static constexpr VkFormat kGlossySurfaceFormat = VK_FORMAT_R32_UINT;

	// Ambient occlusion's reach in metres, how dark its corners go, and the view depth past which it
	// occludes nothing (docs/rendering-effects.md, "Ambient occlusion").
	static constexpr float kAoRadius = 2.0f;
	static constexpr float kAoIntensity = 1.0f;
	static constexpr float kAoDistance = 1000.0f;

	// The share of the frame's light bloom spreads (post.glsl's ApplyBloom).
	static constexpr float kDefaultBloom = 0.04f;

	// The light index list's budget (render/IRenderer.h), which the shell reports against.
	static constexpr std::uint32_t kLightIndicesPerCluster = kRendererLightIndicesPerCluster;
	static constexpr std::uint32_t kLightIndexCapacity = kRendererLightIndexCapacity;

	// The view depth past which no local light is assigned (docs/rendering.md, "Clustered
	// lights"): a platform's lights from further off are its emissive panels. Chosen
	// with the light budget, and tuned in 5e.
	static constexpr float kDefaultClusterRange = 2000.0f;

	// The sun's shadow distance (render/Shadows.h): the view depth past which the sun casts no
	// shadow. It covers a platform seen whole, from its own docks to a few hundred metres out.
	static constexpr float kDefaultShadowDistance = 400.0f;

	// Each cascade's map, texels on a side.
	static constexpr std::uint32_t kShadowMapSize = 2048;

	// The pixels a draw has to be across to be drawn (TooSmallToSee). Measured in 9d against a
	// platform's dressing from 1.5 km: on lavapipe at 640 x 480 it leaves out 529 of 925 meshes, the
	// berths' paint, poles and lamps, and takes the opaque pass from 31 ms to 22 ms, every tiny
	// triangle having shaded a block of the lit program.
	static constexpr double kDetailPixels = 1.0;

	// The particle pool's slots, shared by every emitter (render/Particles.h): 4 MiB of the device's.
	static constexpr std::uint32_t kParticleSlots = 1u << 17;

	// The bloom chain's levels and the jump flood's steps, as post.glsl has them.
	static constexpr std::uint32_t kBloomLevelCount = kBloomLevels;
	static constexpr std::uint32_t kFloodStepCount = kFloodSteps;

	// The resource manager loads the models, materials and textures, and outlives the renderer, which
	// releases everything it loaded through it as it goes.
	Renderer(
	    std::shared_ptr<DeviceContext> pDeviceContext, std::shared_ptr<Window> pWindow,
	    std::shared_ptr<Swapchain> pSwapchain, const Vfs::FileSystem &assets,
	    Resource::ResourceManager &resources, Jobs::WorkerPool &workers);

	// Waits for the device, every frame's fence and every present, before any member goes; then the
	// members free themselves, the frames' and the targets' first and the pipelines last.
	~Renderer() override;

	Renderer(const Renderer &) = delete;

	Renderer &operator=(const Renderer &) = delete;

	// Builds the layouts, the pass list's plan, the targets, the frames in flight and every
	// pipeline the passes use, and registers the model, texture and material loaders. A program missing
	// from the asset tree throws here, naming it; a material's program is built when the material
	// first draws, and one that is missing fails that material alone.
	void Init();

	// IRenderer::Finish; may be followed by more frames.
	void Finish();

	// IRenderer::WaitForFrame.
	void WaitForFrame();

	// Records and submits the scene as it stands: the presentation phase has already animated it
	// and computed its world transforms (SceneUpdateSystem), so this frame only reads it. The
	// presentation time, in seconds, drives the materials' time-driven parameters. True when this
	// frame recreated the swapchain.
	// The overlay is drawn over the tonemapped scene and under the dev tools, and the screens on the
	// meshes that show them.
	bool Render(
	    const Scene::Scene &scene, const DebugDraw &debugDraw, const Overlay &overlay,
	    std::span<const ScreenSource> screens, double presentationTime);

	// Asks for every model file the scene's meshes name, and the library materials they bind; true once
	// each has loaded or failed (IRenderer::PrefetchScene).
	bool PrefetchScene(const Scene::Scene &scene);

	// IRenderer::FillProbes.
	void FillProbes();

	// IRenderer::Streaming.
	bool Streaming() const;

	// IRenderer::DrawnLevel.
	std::optional<std::uint32_t> DrawnLevel(entt::entity entity) const;

	// IRenderer::DrawnBounds.
	std::vector<Math::DSphere> DrawnBounds(entt::entity entity) const;

	// IRenderer::SeenScreens.
	std::vector<Scene::ScreenHandle> SeenScreens() const;

	// RendererOptions::meshletPoolSlots and geometryBudget, before Init, and textureBudget, before it
	// or between frames.
	void SetMeshletPoolSlots(std::uint32_t slots)
	{
		m_meshletPoolSlots = slots;
	}

	void SetGeometryBudget(std::uint64_t bytes)
	{
		m_geometryBudget = bytes;
	}

	void SetTextureBudget(std::uint64_t bytes);

	// RendererOptions::pipelineDirectory.
	void SetPipelineDirectory(std::filesystem::path directory)
	{
		m_pipelineDirectory = std::move(directory);
	}

	// The budgets in use, the defaults where none was given.
	std::uint64_t GeometryBudget() const
	{
		return m_geometryBudget != 0 ? m_geometryBudget : kDefaultGeometryBudget;
	}

	std::uint64_t TextureBudget() const
	{
		return m_textureBudget != 0 ? m_textureBudget : kDefaultTextureBudget;
	}

	// IRenderer::SetPaths, with what the device context makes of the settings, and Paths.
	void SetPaths(const RenderPaths &wanted);

	const RenderPaths &Paths() const
	{
		return m_paths;
	}

	// IRenderer::ReloadChangedPrograms.
	std::size_t ReloadChangedPrograms();

	// What the UI is drawn into: the swapchain's format, single-sampled.
	VkFormat GetOutputFormat() const
	{
		return m_pSwapchain->GetImageFormat();
	}

	// Called when a swapchain made again has another format, with the device idle, perhaps with a frame
	// begun: what draws the dev tools is to draw that frame's into the new one.
	void SetOutputFormatChanged(std::function<void(VkFormat)> changed)
	{
		m_outputFormatChanged = std::move(changed);
	}

	// The game UI's stencil, which the output pass's rendering holds while the dev tools draw too.
	VkFormat GetUiStencilFormat() const
	{
		return m_uiStencilFormat;
	}

	// IRenderer::SetExposure.
	void SetExposure(float value, float share);

	void SetFade(const glm::vec3 &color, float amount)
	{
		m_fadeColor = color;
		m_fade = amount;
	}

	// Black bars over the top and the bottom of the frame, each this share of its height, under the
	// UI: a cinematic's (scene/Sequence.h).
	void SetLetterbox(float share)
	{
		m_letterbox = std::clamp(share, 0.0f, 0.5f);
	}

	// A cinematic's own colour grade over the scene's (IRenderer::SetSequenceGrade).
	void SetSequenceGrade(std::string_view lut, float strength, float weight)
	{
		m_sequenceGradeWanted = lut;
		m_sequenceGradeStrength = std::clamp(strength, 0.0f, 1.0f);
		m_sequenceGradeWeight = std::clamp(weight, 0.0f, 1.0f);
	}

	// A cinematic's depth of field (IRenderer::SetDepthOfField); a lens with no focus or f-number
	// shows none.
	void SetDepthOfField(float focus, float fNumber, float amount)
	{
		m_focus = focus;
		m_fNumber = fNumber;
		m_depthOfField = focus > 0.0f && fNumber > 0.0f ? std::clamp(amount, 0.0f, 1.0f) : 0.0f;
	}

	void SetDebugView(DebugView view)
	{
		m_debugView = view;
	}

	void SetCosts(const CostMarks &marks, std::optional<glm::vec2> pointer)
	{
		m_costMarks = marks;
		m_costPointer = pointer;
	}

	const std::optional<CostAtPointer> &CostUnderPointer() const
	{
		return m_costAtPointer;
	}

	std::vector<TextureUse> TextureUses() const;

	SceneCosts MeasureScene(const Scene::Scene &scene) const;

	DebugView GetDebugView() const
	{
		return m_debugView;
	}

	// The pixels a level of detail's error may cover where it is drawn (render/Culling.h). Throws
	// std::invalid_argument for a value that is not positive and finite.
	void SetLodThreshold(float pixels)
	{
		if (!(pixels > 0.0f) || !std::isfinite(pixels))
			throw std::invalid_argument{"The level-of-detail threshold is a positive number of pixels"};
		m_lodThreshold = pixels;
	}

	float GetLodThreshold() const
	{
		return m_lodThreshold;
	}

	// Whether the camera's meshlets hidden behind what the view draws are left out (docs/rendering.md,
	// "Occlusion culling"). The frame is the same either way.
	void SetOcclusionCulling(bool enabled)
	{
		m_occlusionCulling = enabled;
	}

	bool GetOcclusionCulling() const
	{
		return m_occlusionCulling;
	}

	// Whether what the window's view draws stays chosen from where its camera is now, as
	// IRenderer::HoldCulling has it; and where that is, none until it is held.
	void HoldCulling(bool held)
	{
		m_holdsCulling = held;
	}

	std::optional<HeldCulling> CullingHeldFrom() const
	{
		return m_view.held ? std::optional{m_view.held->from} : std::nullopt;
	}

	// Whether the still things that can be are chosen by the GPU for the view (docs/rendering.md,
	// "Still things chosen by the GPU"), or the CPU draws them all.
	void SetStillsByGpu(bool enabled)
	{
		m_stillsByGpu = enabled;
	}

	bool GetStillsByGpu() const
	{
		return m_stillsByGpu;
	}

	// How long a draw first drawn after its scene is shown takes to fade in, in seconds, 0 for none
	// (docs/rendering.md, "Fading in what loads late"). A draw fading in keeps how far it has come and
	// takes the new length for the rest. Throws std::invalid_argument for a value that is negative or
	// not finite.
	void SetFadeInSeconds(float seconds);

	float GetFadeInSeconds() const
	{
		return m_fadeInSeconds;
	}

	// Ambient occlusion over the opaque surfaces' image-based light, from the depth prepass's depth and
	// normals (docs/rendering-effects.md, "Ambient occlusion").
	void SetAmbientOcclusion(bool enabled)
	{
		m_ambientOcclusion = enabled;
	}

	bool GetAmbientOcclusion() const
	{
		return m_ambientOcclusion;
	}

	// IRenderer::SetFineOcclusion.
	void SetFineOcclusion(bool enabled)
	{
		m_fineOcclusion = enabled;
	}

	bool GetFineOcclusion() const
	{
		return m_fineOcclusion;
	}

	// IRenderer::SetCinematicHair.
	void SetCinematicHair(bool enabled)
	{
		m_cinematicHair = enabled;
	}

	bool GetCinematicHair() const
	{
		return m_cinematicHair;
	}

	// IRenderer::SetFineWater.
	void SetFineWater(bool enabled)
	{
		m_fineWater = enabled;
	}

	bool GetFineWater() const
	{
		return m_fineWater;
	}

	// IRenderer::SetFineSmoke.
	void SetFineSmoke(bool enabled)
	{
		m_fineSmoke = enabled;
	}

	bool GetFineSmoke() const
	{
		return m_fineSmoke;
	}

	// IRenderer::SetMotionBlur.
	void SetMotionBlur(bool enabled)
	{
		m_motionBlur = enabled;
	}

	bool GetMotionBlur() const
	{
		return m_motionBlur;
	}

	// IRenderer::SetPlants.
	void SetProbeUpdates(ProbeUpdates level)
	{
		m_probeUpdates = level;
	}

	ProbeUpdates GetProbeUpdates() const
	{
		return m_probeUpdates;
	}

	// RendererOptions::oneStepProbes. Before Init.
	void SetOneStepProbes(bool enabled)
	{
		m_oneStepProbes = enabled;
	}

	void SetPlants(PlantDetail detail)
	{
		m_plantDetail = detail;
	}

	PlantDetail GetPlants() const
	{
		return m_plantDetail;
	}

	// IRenderer::SetLightShafts.
	void SetLightShafts(LightShafts level)
	{
		m_lightShafts = level;
	}

	LightShafts GetLightShafts() const
	{
		return m_lightShafts;
	}

	// IRenderer::SetReduceFlashing.
	void SetReduceFlashing(bool enabled)
	{
		m_reduceFlashing = enabled;
	}

	bool GetReduceFlashing() const
	{
		return m_reduceFlashing;
	}

	// The share of the frame's light bloom spreads, 0 for none (docs/rendering-effects.md, "Bloom").
	void SetBloom(float strength)
	{
		m_bloom = std::max(strength, 0.0f);
	}

	float GetBloom() const
	{
		return m_bloom;
	}

	// IRenderer::SetRipples.
	void SetRipples(const Ripples &ripples);

	Ripples GetRipples() const;

	// IRenderer::SetSwell.
	void SetSwell(const SwellScale &swell);

	SwellScale GetSwell() const;

	// The last frame's counts, and the GPU's time in each pass (vulkan/GpuProfiler.h).
	const FrameStats &GetFrameStats() const
	{
		return m_frameStats;
	}

	const std::vector<PassTiming> &GetPassTimings() const;

	std::uint64_t GetMeasuredFrames() const;

	void ResetPassTimings();

	// Each frame's light assignment copied out and compared with the CPU's (CheckClusterAssignment),
	// once the frame's fence says it is done. The smoke test turns it on; it costs a copy of the grid
	// and the index list a frame.
	void SetClusterCheck(bool enabled)
	{
		m_checkClusters = enabled;
	}

	// RendererOptions::drawEveryFrame.
	void SetDrawEveryFrame(bool enabled)
	{
		m_drawEveryFrame = enabled;
	}

	const ClusterCheckTotals &GetClusterChecks() const
	{
		return m_clusterChecks;
	}

	// What the task stage keeps of each meshlet draw's meshlets, read back and compared with the CPU's
	// (CheckKeptMeshlets), once the frame's fence says it is done. The smoke test turns it on.
	void SetMeshletCheck(bool enabled)
	{
		m_checkMeshlets = enabled;
	}

	const MeshletCheckTotals &GetMeshletChecks() const
	{
		return m_meshletChecks;
	}

	// Rays traced against the acceleration structures and compared with the depth prepass
	// (RendererOptions::rayCheck), where the ray-tracing path is on. Before Init.
	void SetRayCheck(bool enabled)
	{
		m_checkRays = enabled;
	}

	const RayCheckTotals &GetRayChecks() const
	{
		return m_pRays ? m_pRays->Checks() : m_noRayChecks;
	}

	// The next frame drawn, as the output pass leaves it, written to a PNG once the GPU has drawn it
	// (render/Screenshot.h): kFramesInFlight frames later, or as the renderer is destroyed, so the run
	// may end on the frame after it asks. Every file asked for before that frame is written of it.
	// Refused, having logged why, on a swapchain that cannot be copied from or is not of 8-bit
	// channels.
	void RequestScreenshot(ScreenshotRequest request);

	bool ScreenshotRequested() const
	{
		return !m_screenshotRequests.empty();
	}

	std::size_t ScreenshotsFailed() const
	{
		return m_screenshotsFailed;
	}

	// IRenderer's of the same names (RendererRecording.cpp).
	void SetSample(const FrameSample &sample)
	{
		m_sample = sample;
	}

	std::vector<std::string_view> SampleWants(bool wait);

	void KeepSample();

	std::optional<TakenSample> TakeSample(bool all);

	void SkipFrame(const Scene::Scene &scene, double presentationTime);

  private:
	struct CostDrawn
	{
		std::string model;
		entt::entity entity{entt::null};
	};

	// What the views of cost read and write in a frame: their constants, a word beside each slot of
	// each material's block (cost.glsl), what is at the pointer, and a number for each draw; and whose
	// the draws were, until that is read: the model of each batch's primitive, and the view's draws'
	// entities.
	struct CostSlot
	{
		Buffer constants{};
		Buffer words{};
		Buffer under{};
		Buffer draws{};

		// Overdraw's count at each pixel, and what the view of shadows' cost is told of each thing.
		Buffer layers{};
		Buffer things{};
		std::vector<CostDrawn> models;
		std::vector<entt::entity> entities;
		DebugView view{DebugView::Shaded};
		bool pending{false};
	};

	// What the CPU writes for a frame that every view reads, and the commands that draw them all.
	struct FrameData
	{
		Owned<VkCommandBuffer> commandBuffer;
		DeviceContext::AheadCommands ahead;
		Owned<VkFence> inFlight;
		Owned<VkSemaphore> imageAvailable;
		Buffer joints{};

		// The deformed vertices, which the deform pass writes and the passes after it read: one buffer
		// a frame in flight, grown as the instance buffer is, after the slot's fence, so no growth
		// rewrites a set a frame in flight reads (GpuDeformedVertex).
		Buffer deformed{};
		Buffer lines{};
		Buffer materials{};

		// The fields that reach the particle emitters (Scene::GpuField).
		Buffer fields{};

		// The debris's slots as this slot's frame left them, one emitter's after another's, and whose
		// they are, until they are read; none of a frame that was not drawn.
		Buffer debrisReadback{};
		std::optional<std::vector<DebrisRead>> debrisReads;

		// The views of cost's (RendererCosts.cpp), once one has been on.
		CostSlot costs;

		// The canopy, once there has been a tree, and which drawing of it that is (m_canopyVersion).
		Buffer canopy{};
		std::uint64_t canopyVersion{0};

		// The far hills' shadows on their way to the image, once there has been a terrain.
		Buffer farHills{};

		// A screenshot: the swapchain image as this slot's frame left it, copied out to be written
		// to its files once the slot's fence is next waited on (or as the renderer is destroyed).
		Buffer screenshotReadback{};
		std::vector<ScreenshotRequest> screenshotRequests;

		// Copied out, for those files or for a recording.
		bool reads{false};
		VkExtent2D screenshotExtent{0, 0};
		VkFormat screenshotFormat{VK_FORMAT_UNDEFINED};
		bool screenshotPending{false};

		// A recording's frame kept and not taken yet (TakeSample).
		std::optional<FrameSample> kept;
	};

	void CreateLayouts();

	// What a scene draw pushes at most, the one range of the mesh layouts.
	std::uint32_t DrawPushBytes() const;

	void CreatePassList();

	// The orders the passes run in, which leave out those the run or the debug view has no use for.
	void CompilePlans();

	// The image the frame of a slot leaves its antialiased colour in.
	const Target &Hdr(std::uint32_t slot) const
	{
		return m_pView->targets.hdr.at(slot);
	}

	// Temporal anti-aliasing's share of the frame's constants: whether the frame has a history, and how
	// far off its pixels' middles it is drawn, which goes into the projection. seconds is how far the
	// presentation clock moved: a fixed-step run holds it while anything loads, however many frames
	// that takes, and what those leave is no history, so the frames after are the same in every run.
	void PlanHistory(FrameUBO &constants, const CameraView &camera, double seconds);

	// The frame's exposure, or what the GPU is to make it of. After PlanHistory, which knows whether
	// the clock runs.
	void PlanExposure(FrameUBO &constants, const entt::registry &sceneRegistry, double seconds);

	// The view's opaque instances as the last frame had them, into the slot's motion buffer, once the
	// frame's instances and screens are planned; and this frame's draws kept for the next.
	void WriteMotions(ViewFrame &frame, const std::vector<SceneDrawCommand> &draws);

	// Where on its screen the last frame drew what this one does not draw at all (GpuMotions::gone):
	// hidden, removed, or another model in its place.
	std::array<glm::vec4, kMostGone> GoneBounds();

	// Which emitters in view are drawn over the frame temporal anti-aliasing has resolved: those that
	// add light and neither hide nor scatter any, with nothing transparent before them that would tint
	// or cover it.
	void TakeOutParticleLight(const std::vector<SceneDrawCommand> &draws);

	// Has the passes after the resolve read the image the scene was drawn into, which the particles'
	// light is over a copy of the frame in, or the frame itself. Of this frame's sets, which no frame
	// in flight reads.
	void PresentFrom(bool sceneColour);

	// Made for the view's extent, after what was there is freed.
	void CreateTargets();

	void CreateUiStencil();

	void CreateClusterBuffers();

	void CreateShadowMap();

	void CreateCanopy();

	void CreateFarHills();

	void CreateFrames();

	// The pool the view's frame sets and post sets are from, and the latter.
	void CreateViewSets();

	// The view's own, once the frames they share are there.
	void CreateViewFrames();

	// Its still things and its plants, once the pipelines are asked for.
	void CreateViewRenderers();

	// The other views: the window's second half, and those that draw onto screens
	// (Scene::ScreenCameraComponent): those whose camera or screen is
	// gone, or whose scene was replaced, let go, and those that are due a picture this frame, on a
	// screen that the last frame showed, listed in m_drawnViews, and made with their first. Of those
	// that are not drawn every frame, only the one that has waited the longest past its time, so that
	// several do not all fall in one frame. After the screens follow the frame's sources.
	void PlanViews(
	    const entt::registry &registry, std::span<const ScreenSource> screens, bool sceneReplaced);

	std::unique_ptr<ViewState> MakeView(entt::entity camera, VkExtent2D extent);

	// What the window's first or second half covers, while it is in halves
	// (Scene::HalfCameraComponent).
	VkExtent2D HalfExtent(bool second) const;

	// The window's view's targets made for the window as it is, or for its first half, with the device
	// idle.
	void RemakeWindowTargets();

	bool IsWindowView() const
	{
		return m_pView == &m_view;
	}

	// Works on another view until it goes.
	class ViewScope
	{
	  public:
		ViewScope(Renderer &renderer, ViewState &view)
		    : m_renderer{renderer}, m_pLast{std::exchange(renderer.m_pView, &view)}
		{
		}

		ViewScope(const ViewScope &) = delete;

		ViewScope &operator=(const ViewScope &) = delete;

		~ViewScope()
		{
			m_renderer.m_pView = m_pLast;
		}

	  private:
		Renderer &m_renderer;
		ViewState *m_pLast;
	};

	// The same work on each of the other views drawn this frame.
	template <typename Work> void ForOtherViews(const Work &work)
	{
		for (ViewState *pView : m_drawnViews)
		{
			const ViewScope scope{*this, *pView};
			work(*pView);
		}
	}

	// The view's draws and their levels of detail among the authored ones, by its camera.
	void CollectView(const entt::registry &registry);

	// Debris (RendererDebris.cpp): which of the frame's emitters are to be read back, and how thick
	// what each throws is; their slots copied out; the slot's last frame's read, once its fence is
	// waited on; and each piece, as it was then, among the view's draws.
	void PlanDebris(FrameData &frame);

	void RecordDebrisReadback(const FrameData &frame, VkCommandBuffer commandBuffer) const;

	void ReadDebris(FrameData &frame);

	// The views of cost (RendererCosts.cpp; docs/rendering.md, "The views of cost"). Before the frame
	// begins: their pass is in the plans, and their programs are made, only for a view that needs them.
	void PlanCosts();

	// The buffer the frame's block names, before that is written; and what is in it, once the view's
	// batches are made.
	void MakeCosts(FrameData &frame);
	void WriteCosts(FrameData &frame, const std::vector<SceneDrawCommand> &draws);

	// The slot's last frame's, once its fence is waited on.
	void ReadCosts(FrameData &frame);

	// The window's view painted over, and the debug lines again over what paints the whole of it.
	void RecordCosts(const ViewFrame &frame, VkCommandBuffer commandBuffer);

	// What a primitive of the batch's model is drawn with.
	MaterialBinding CostMaterial(const DrawBatch &batch, std::uint32_t primitive) const;

	// Which of the view's draws, and for what: all of them as the view paints them; or, to count
	// overdraw's layers, the solid things, and what may be before those.
	enum class CostLayers
	{
		Painted,
		Solid,
		Over
	};
	void RecordCostLayers(VkCommandBuffer commandBuffer, CostLayers layers);

	// A batch, which is over the opaque ones or not, each of its primitives a draw more.
	void RecordCostBatch(
	    VkCommandBuffer commandBuffer, const DrawBatch &batch, bool over, CostLayers layers,
	    std::uint32_t &nextDraw);

	// Null for what those leave out.
	VkPipeline CostPipeline(
	    const DrawBatch &batch, const MaterialBinding &material, bool over, CostLayers layers) const;

	void AskOverdraw();

	// Into how many of the sun's maps each draw goes, and why, while the view of that is on: before
	// WriteMotions, which forgets where they were.
	void WeighShadows(const std::vector<SceneDrawCommand> &draws);

	// Within a rendering to the frame with its depth and stencil.
	void RecordLines(const ViewFrame &frame, VkCommandBuffer commandBuffer) const;

	// The debris that is out, to be drawn in the view: until the next call.
	DrawsAfter DebrisDraws(const entt::registry &registry);

	void WriteFrameSet(ViewFrame &frame);

	// Makes the copy of the opaque surfaces if there is none, for a frame with a refractive draw, and
	// points the frame's set at it, after the slot's fence: the other slot's set is pointed at it when
	// its own frame next has one.
	void EnsureOpaqueCopy(ViewFrame &frame);

	void WritePostSets();

	void CreatePipelines();

	// One a swapchain image, made again for its images, the old ones freed.
	void CreateRenderFinishedSemaphores();

	// The scene's sky, baked into the environment if it is not the one there already, or if the scene
	// was replaced; every frame set then names the new environment.
	void UpdateEnvironment(
	    const entt::registry &sceneRegistry, bool sceneReplaced, const CameraView &camera,
	    const std::vector<SceneDrawCommand> &draws);

	// The colour grade this frame: the scene's table and the sequence's loaded as they are named, and
	// what of them the output pass shows (GradeBlend). seconds is the frame's time.
	void UpdateGrade(const entt::registry &sceneRegistry, double seconds);

	// The output pass's grade tables: a table staged, which the next frame recorded copies in, and the
	// one it replaces retired until no frame in flight reads it. Nothing waits for the queue.
	void Replace(const ColourLut &lut, std::string_view name, bool keepAsFrom) override;

	void ReplaceSequence(const ColourLut &lut, std::string_view name) override;

	struct GradeTable;

	GradeTable StageGradeTable(const ColourLut &lut, std::string_view name);

	void RetireGradeTable(GradeTable table);

	// The grade tables named in the output set of the view's turn, after its fence, where one was
	// replaced since the turn was last drawn: every view shows them, the window's or not.
	void RefreshGradeSet();

	// False when the window was asked to close while minimized, the swapchain and targets left as
	// they were for the frame loop to leave (Swapchain::Recreate).
	bool RecreateSwapchain();

	// Asks the swapchain for the image the current slot's frame draws to (m_presentImageIndex), and
	// waits for the frame that last drew to it.
	VkResult AcquireImage();

	// Grows a buffer of a frame slot to hold the bytes asked for, after the slot's fence: an upload
	// buffer, or one in the device's memory. It grows by doubling, to no more than most unless the
	// bytes are more, and is made again, smaller, where it is past most.
	void EnsureCapacity(
	    Buffer &buffer, VkDeviceSize bytes, VkBufferUsageFlags usage, const char *name,
	    MemoryUse use = MemoryUse::Upload,
	    VkDeviceSize most = std::numeric_limits<VkDeviceSize>::max());

	// Each draw's level of detail, and the planets that hide what is behind them, from this frame's
	// view.
	void SelectLods(const std::vector<SceneDrawCommand> &draws);

	// Whether the draw's material, or each of its finest level's primitives' materials, leaves out the
	// faded pixels (ProgramDefinition::fades).
	bool DrawFades(const std::vector<SceneDrawCommand> &draws, std::size_t drawIndex);

	// The frame's local lights into the slot's light list: camera-relative, and only those whose
	// range reaches into the cluster range, the view's frustum, and out from behind every planet.
	void WriteLights(ViewFrame &frame, const entt::registry &sceneRegistry, const CameraView &camera);

	// The bodies drawn with an atmosphere or rings into the slot's body list, whether or
	// not they are in view (the air over a planet behind the camera can still be), and each draw's
	// entry in it, one more than its index, 0 for none.
	void WriteBodies(ViewFrame &frame, const std::vector<SceneDrawCommand> &draws);

	// The view's draws and each cascade's casters, culled and batched, the transparent draws and the
	// emitters in view sorted back to front, and every batch's instances into the slot's instance
	// buffer.
	void WriteInstances(ViewFrame &frame, const std::vector<SceneDrawCommand> &draws);

	// Whether the GPU chooses a holder's things of a model for the view: at rest, and drawn by meshlets
	// as byMeshlets in WriteInstances has it.
	bool StillByGpu(const DrawCollection::Drawn &item);

	// How a model's still things are drawn, its materials placed.
	StillRenderer::Look StillLook(const Model &model);

	// The frame's still things' share of its instances, and their batches among the view's.
	void PlanStills(ViewFrame &frame);

	// The most instances a frame's buffer holds: what the device takes in one storage binding.
	std::size_t MostFrameInstances() const;

	// What a tree's draw is drawn by once it is not drawn by its parts (docs/trees.md); null for any
	// other draw, and for one drawn by its own triangles.
	const MaterialBinding *PicturesOf(const SceneDrawCommand &draw, std::size_t drawIndex) const;

	// How far what rays hit of a draw may stray from what the view draws of it, in metres, by its level
	// or, outgoing, by the one it is changing from (RayScene::Stray).
	float DrawStray(const SceneDrawCommand &draw, std::uint32_t drawIndex, bool outgoing) const;

	// The skinned draws' joint matrices into the slot's skin palette, each one's share of the deform
	// pass (ViewState::deformRanges), and room for their deformed vertices.
	void WriteDeforms(FrameData &frame, const std::vector<SceneDrawCommand> &draws);

	// The acceleration structures the frame's rays are traced against, once its draws and their
	// deforms are planned; none, and any there are given up, where nothing traces.
	void WriteRays(
	    const FrameData &frame, const std::vector<SceneDrawCommand> &draws, float pixelAngle);

	// Each model's skinned draws that gave way to the geometry budget this frame (PlanDeforms), into
	// the frame's stats, logged where they differ from the last frame's.
	void ReportGivenWay(const std::vector<SceneDrawCommand> &draws);

	// The scene's emitters, into m_emitterInputs.
	void CollectEmitters(const entt::registry &sceneRegistry);

	// The scene's emitters, given their share of the particle pool, into the slot's emitter list, with
	// the seconds since the last frame.
	void WriteEmitters(
	    ViewFrame &frame, const entt::registry &sceneRegistry, const CameraView &camera,
	    double seconds);

	// What the slot's last frame left for the CPU, now that its fence has been waited on: its passes'
	// times, what the cluster and meshlet checks compare, its meshlet counts and its screenshot. Each
	// is taken once.
	void ReadSlot(std::uint32_t slot);

	// The slot's last frame's assignment against the CPU's, now that its fence has been waited on.
	void CheckClusters(ViewFrame &frame);

	// The meshlet check's plan for the frame (Renderer::SetMeshletCheck): each instance of a meshlet
	// batch its first bit, in its GpuInstance and the frame's list, and the bits' buffer cleared; and
	// its comparison once the slot's fence is waited on.
	void PlanMeshletCheck(ViewFrame &frame);

	// The frame's meshlet counts zeroed, and their address set, where the meshlet path is on.
	void ClearMeshletCounts(ViewFrame &frame);
	void CheckMeshlets(ViewFrame &frame);

	// The frame's debug lines into the slot's vertex buffer; how many are depth-tested.
	uint32_t WriteLines(FrameData &frame, const DebugDraw &debugDraw, const glm::dvec3 &camera);

	// The view's constants, lights, bodies, emitters and instances for the frame, once its levels are
	// chosen; and for the window's view, what they all share: the canopy, the probes, the deformed
	// vertices, the particles' step, by the seconds since the last frame, and what rays meet.
	void WriteFrame(
	    ViewFrame &frame, const entt::registry &sceneRegistry, const CameraView &camera,
	    const std::vector<SceneDrawCommand> &draws, double seconds);

	// What another view deforms, after the window's draws: a draw that the window's view has at a level
	// as fine or finer is that one's, and the rest are its own, into what is left of `most` vertices.
	void ShareDeforms(
	    ViewState &view, std::uint32_t most, std::vector<glm::mat4> &palette,
	    std::uint32_t &vertices) const;

	// The frame's cascades (ViewState::frameCascades), where the scene has a sun
	// (ViewState::frameShadows).
	void FitShadows(const entt::registry &sceneRegistry, const CameraView &camera);

	// Whether shadows are traced this frame (ViewState::frameRayShadows), the sun's and then by no
	// cascade, but by the close map on skin and hair, and the local lights' that cast, once its draws'
	// materials are resolved; whether ambient occlusion (ViewState::frameRayOcclusion) and reflections
	// (ViewState::frameRayReflections) are; and whether anything is (ViewState::frameRays). What each
	// is by is logged as it changes.
	void ChooseRays(const std::vector<SceneDrawCommand> &draws, const CameraView &camera);

	// Whether skin or hair is near enough for the close map to shadow (MaterialBinding::closeShadowed).
	bool CloseMapReaches(const std::vector<SceneDrawCommand> &draws, const CameraView &camera) const;

	// Each draw's named material, or null for the model's own, and how large the textures of the rest
	// are seen, the most over the views (m_modelPixels). A draw whose named material is still on the
	// way is taken out of the view's.
	void ResolveMaterials(double time);

	// The models' own materials, for the view's draws that have no other, once every view's are
	// resolved.
	void PlaceMaterials(double time);

	// What the views share of the materials, and the frame's parameters into the slot's material
	// buffer.
	void WriteMaterials(FrameData &frame, const entt::registry &registry, double time);

	void Record(FrameData &frame, uint32_t imageIndex);

	// The view's images and buffers, in the pass list's resource order.
	std::vector<BoundResource> BoundResources(uint32_t imageIndex) const;

	// The view's passes of the frame, with their barriers.
	void RecordPasses(
	    FrameData &frame, VkCommandBuffer commandBuffer, const PassPlan &plan,
	    std::span<const BoundResource> bound, uint32_t imageIndex);

	// The other views, each whole, after what the window's shares with them and before its output.
	void RecordViews(FrameData &frame, VkCommandBuffer commandBuffer);

	// A view's finished picture onto its screen.
	void RecordViewOutput(const ViewFrame &frame, VkCommandBuffer commandBuffer) const;

	void RecordShadows(const ViewFrame &frame, VkCommandBuffer commandBuffer) const;

	// The prepass whole with no occlusion culling; with it, its early or its late phase, the late one
	// loading what the early one left; or what goes over it, which loads that too.
	enum class PrepassOver
	{
		None,
		Plants,

		// The batches that wait for the particles to land (BatchKey::late).
		Debris,
	};
	void RecordDepthPrepass(
	    const ViewFrame &frame, VkCommandBuffer commandBuffer, MeshletOcclusion occlusion,
	    PrepassOver over = PrepassOver::None) const;

	void RecordDepthPyramid(const ViewFrame &frame, VkCommandBuffer commandBuffer) const;

	// The scene's depth and stencil copied where the passes after the opaque one read them.
	void RecordDepthCopy(VkCommandBuffer commandBuffer) const;

	void RecordTemporalDepths(const ViewFrame &frame, VkCommandBuffer commandBuffer) const;

	// The exposure made for the frame (docs/rendering.md, "Exposure"), copied out for the stats, and
	// the finished frame metered for the next one's.
	void RecordExposure(
	    const ViewFrame &frame, VkCommandBuffer commandBuffer, VkPipeline pipeline) const;

	void RecordExposureReadback(ViewFrame &frame, VkCommandBuffer commandBuffer) const;

	void RecordMeter(const ViewFrame &frame, VkCommandBuffer commandBuffer) const;

	// The movement of what lays no depth, over that of the surfaces behind it
	// (MaterialBinding::overlaidMotionPipeline).
	void RecordOverlaidMotion(const ViewFrame &frame, VkCommandBuffer commandBuffer) const;

	// What the rays of refractive surfaces that have programs for it meet, at half the size, for their
	// draws in the transparent pass to read (MaterialBinding::tracedPipeline). It is laid in two images
	// that the frame has no other use for until it is drawn, bloom's and depth of field's.
	void RecordLaidRays(const ViewFrame &frame, VkCommandBuffer commandBuffer) const;

	// Their mean about each pixel, by a pass across, into the lens's circles and the sweeps, which are
	// as free, and one down, back where they were.
	void RecordLaidTent(const ViewFrame &frame, VkCommandBuffer commandBuffer, bool down) const;

	// The transparent batches' meshes, furthest first, each by the pipeline of its material's named,
	// and none of one that has it empty.
	void RecordOverlaid(VkCommandBuffer commandBuffer, PipelineRef MaterialBinding::*pipeline) const;

	// Gives a batch of water its sheet's bounds and, where it has a swell, draws it by the swell's
	// rings: false where it is flat, for its own mesh to be drawn. The material's pipeline is bound,
	// and the batch's own buffers are when it is done.
	bool RecordSwell(
	    VkCommandBuffer commandBuffer, const DrawBatch &batch, const MaterialBinding &material,
	    std::uint32_t draw = 0) const;

	// What water with a swell is drawn by, for the first frame with any.
	void MakeSwellRings();

	void RecordTemporalResolve(const ViewFrame &frame, VkCommandBuffer commandBuffer) const;

	void RecordFrameCopy(VkCommandBuffer commandBuffer) const;

	void RecordParticleLight(const ViewFrame &frame, VkCommandBuffer commandBuffer);

	// The batches' depth: the shadow cascades and the depth prepass, an indexed batch with the indexed
	// pipeline and a meshlet batch with the meshlet one, but a primitive whose material has its own
	// (MaterialBinding's prepassPipeline, meshletPrepassPipeline and shadowPipeline); culled against
	// the view given (frame.glsl's meshletViews), view 0 the camera's. The late phase draws the meshlet
	// batches alone.
	void RecordDepthBatches(
	    VkCommandBuffer commandBuffer, std::span<const DrawBatch> batches, std::uint32_t cascade,
	    VkPipeline indexed, VkPipeline meshlets, std::uint32_t view, MeshletOcclusion occlusion,
	    bool late = false) const;

	// A meshlet batch's primitive: the task stage over its meshlets, a row of the dispatch for each of
	// the batch's instances, in as many dispatches as every device takes, with the draw's material
	// block and cascade (draw.glsl). A counted draw adds what it keeps to the frame's meshlet counts:
	// the camera's view is drawn by the prepass and the opaque pass alike, and counted once.
	void RecordMeshlets(
	    VkCommandBuffer commandBuffer, const DrawBatch &batch, std::uint32_t primitive,
	    std::uint32_t materialOffset, std::uint32_t cascade, std::uint32_t view, bool counted,
	    MeshletOcclusion occlusion) const;

	// Whether a batch records a primitive of its level (BatchPrimitives): by the pass of the model's
	// own material for it, which the material cache placed this frame, when the batch is of one pass.
	bool Records(const BatchKey &key, std::uint32_t primitiveIndex) const;

	void RecordClusterBounds(const ViewFrame &frame, VkCommandBuffer commandBuffer);

	void RecordClusterLights(const ViewFrame &frame, VkCommandBuffer commandBuffer) const;

	// RendererDecals.cpp: the materials of the scene's decals placed in the frame's; the decals in
	// view, in the order they are laid, and those a mirror's rays may meet, into the slot's list; and
	// the first of these assigned to the clusters.
	void ResolveDecals(const entt::registry &registry, double time);

	void WriteDecals(ViewFrame &frame, const entt::registry &registry, const CameraView &camera);

	// RendererProbes.cpp: whether the frame traces for the probes, and for which of the two; and what
	// their rays meet and are lit by looked over, for whether any of it has changed.
	void PlanProbes(
	    const entt::registry &registry, const std::vector<SceneDrawCommand> &draws,
	    const CameraView &camera);

	void WatchProbes(
	    const entt::registry &registry, const std::vector<SceneDrawCommand> &draws,
	    const CameraView &camera);

	void RecordClusterDecals(const ViewFrame &frame, VkCommandBuffer commandBuffer) const;

	// RendererHaze.cpp: the scene's haze and whether anything stands in a body's air, once the bodies
	// are written and the sun is known; and the pass that lays both over the opaque surfaces.
	void PlanHaze(
	    FrameUBO &constants, const entt::registry &registry, const CameraView &camera,
	    const std::vector<SceneDrawCommand> &draws);

	// The fogs placed in the scene, those the view sees first, and the nearest where there are too
	// many.
	void PlanFogs(FrameUBO &constants, const entt::registry &registry, const CameraView &camera) const;

	// The water the camera is in, if it is in any, which is a haze to it.
	void PlanUnderwater(FrameUBO &constants, const std::vector<SceneDrawCommand> &draws);

	void RecordHaze(const ViewFrame &frame, VkCommandBuffer commandBuffer) const;

	// RendererShafts.cpp: whether the scene has a haze or a fog to light, and the player has it lit;
	// the view's grid made, or let go, as that says, which waits for the device; how it goes on from
	// the last frame's, once the haze is planned and the rays chosen; and its pass.
	bool WantsShafts(const entt::registry &registry) const;

	void PlaceShafts(const entt::registry &registry);

	void PlanShafts(FrameUBO &constants, const entt::registry &registry);

	void RecordShafts(const ViewFrame &frame, VkCommandBuffer commandBuffer);

	// Whether a draw's program lays its body's air over it (ProgramDefinition::ownAir).
	bool LaysOwnAir(std::size_t draw) const;

	void RecordClusterReadback(ViewFrame &frame, VkCommandBuffer commandBuffer) const;
	void RecordMeshletReadback(ViewFrame &frame, VkCommandBuffer commandBuffer) const;

	void RecordParticles(const ViewFrame &frame, VkCommandBuffer commandBuffer) const;

	void RecordDeform(const ViewFrame &frame, VkCommandBuffer commandBuffer) const;

	// The screens the frame's view has (docs/rendering.md, "A screen in the world"), once its batches
	// are built: those whose overlay changed are drawn again by the screens pass.
	void PrepareScreens(const Overlay &overlay);

	// A batch of the view's, its material's pipeline and set bound when they differ from what is; an
	// opaque one with its stencil bits as the reference, which only the opaque pipelines take. In a
	// frame of glossy reflections, an opaque batch's materials that leave one are drawn alone, or the
	// rest are.
	void RecordMeshBatch(
	    VkCommandBuffer commandBuffer, const DrawBatch &batch, VkPipeline &boundPipeline,
	    const Model *&boundModel, bool opaque, bool glossy = false, bool lens = false);

	// Whether the view draws something that leaves a glossy reflection.
	bool DrawsGlossy();

	// The transparent draws and the emitters, back to front, in the opaque pass's rendering or the
	// transparent pass's, the emitters by the particle pipeline given: particle_soft reads the copied
	// depth, which only a pass after the opaque one can.
	// The rays' set after the scene's two, for the lit programs of a frame that traces the sun's
	// shadows.
	void BindRays(VkCommandBuffer commandBuffer) const;

	// Which of them, and for what: all but the particles that are light alone, those, or all again for
	// the depths depth of field counts them by.
	enum class Transparents
	{
		Frame,
		LightAlone,
		LensLayers
	};
	void RecordTransparent(
	    VkCommandBuffer commandBuffer, VkPipeline particlePipeline, Transparents which);

	// What is drawn over the opaque surfaces and the sky: the transparent draws, then the lines.
	void RecordOverOpaque(
	    const ViewFrame &frame, VkCommandBuffer commandBuffer, VkPipeline particlePipeline);

	// The opaque surfaces' colour copied into the opaque copy, as much as is read of it, and its mips
	// made where they are, in a frame that refracts.
	void RecordOpaqueCopy(VkCommandBuffer commandBuffer) const;

	// The transparent draws and the lines as a rendering of their own, in a frame that refracts or
	// has a soft emitter in view.
	void RecordTransparentPass(const ViewFrame &frame, VkCommandBuffer commandBuffer);

	void RecordScreenshot(FrameData &frame, VkCommandBuffer commandBuffer, uint32_t imageIndex) const;

	// The slot's screenshot from its readback into its file, now that its fence has been waited on.
	void SaveScreenshot(FrameData &frame);

	// Waits for a recording's frame, the slot's last, and reads its feedback: whether it wanted pages
	// of meshes, false where it was read before.
	bool WaitForSample(std::uint32_t slot);

	// The copy RecordScreenshot made in the slot's frame, once its fence has been waited on.
	void ReadScreenshot(const FrameData &frame, Screenshot &shot) const;

	bool ReadsBack() const
	{
		return !m_screenshotRequests.empty() || (m_sample && m_sample->written);
	}

	std::uint32_t LastSlot() const
	{
		return (m_currentFrame + kFramesInFlight - 1) % kFramesInFlight;
	}

	void RecordOpaque(const ViewFrame &frame, VkCommandBuffer commandBuffer);

	void RecordOutput(const ViewFrame &frame, VkCommandBuffer commandBuffer, uint32_t imageIndex);

	// Whether the frame is one of several whose mean is shown.
	bool MeansSamples() const
	{
		return m_sample && m_sample->count > 1;
	}

	// How far beyond its view the frame asks for the meshlets' pages (FrameUBO::meshletAhead): 0 but
	// for a recording's, none of which may be drawn without what its view wants.
	float PagesAhead() const
	{
		return m_sample && !m_pView->held ? kRecordedPagesAhead : 0.0f;
	}

	// Holds the window's view's culling as it is asked to, once the programs that choose from elsewhere
	// than the camera are in place.
	void PlanHeld(const CameraView &camera);

	// Whether the view draws by a pyramid an earlier frame built, which is to stay.
	bool HoldsPyramid() const
	{
		return m_pView->held && !m_pView->held->begins;
	}

	// Whether so many are summed that each is drawn by itself: temporal anti-aliasing and the history
	// of soft shadows smooth a frame by those before it, which is softer than the mean, and slower to
	// follow what moves (docs/recording.md, "Many drawn for each written"). That of glossy reflections
	// is kept.
	bool MeansWithoutHistory() const
	{
		return m_sample && m_sample->count >= kSamplesWithoutHistory;
	}

	// The mean the frame is a sample of, made ready: begun again at its first, and where the camera was
	// cut to another view within it, so that no picture is of two.
	void PlanMean(const CameraView &camera, double seconds);

	// A full-screen post pass: one triangle into a target, its images in its post set
	// and its values as push constants; tested against the copied stencil, read-only, when one is
	// given; loading what is there when it blends over it.
	struct FullscreenPass
	{
		VkImageView target{VK_NULL_HANDLE};
		VkImageView secondTarget{VK_NULL_HANDLE};
		VkOffset2D offset{0, 0};
		VkExtent2D extent{0, 0};
		VkPipeline pipeline{VK_NULL_HANDLE};
		PostSet set{kPostSsao};
		glm::vec4 first{0.0f};
		glm::vec4 second{0.0f};
		bool load{false};
		bool stencil{false};

		// Its program traces: the rays' set is bound after its own.
		bool rays{false};
	};

	void RecordFullscreen(
	    const ViewFrame &frame, VkCommandBuffer commandBuffer, const FullscreenPass &pass) const;

	// Whether each mesh, still thing and particles' material of a scene has loaded or failed, asked for
	// where it had not been (PrefetchScene).
	bool ModelsIn(const entt::registry &registry);

	// The frame's trees as they dim the light (Render::Canopy).
	void WriteCanopy(
	    FrameData &frame, const std::vector<SceneDrawCommand> &draws, const CameraView &camera);

	void RecordCanopy(const FrameData &frame, VkCommandBuffer commandBuffer) const;

	// The shadows of far hills (Render::FarHills), once how the sun shadows the frame is chosen: the
	// window's view has them made on.
	void PlaceFarHills(
	    FrameUBO &constants, const entt::registry &sceneRegistry, const CameraView &camera);

	void RecordFarHills(const FrameData &frame, VkCommandBuffer commandBuffer);

	// One of ambient occlusion's passes, in a frame that has it at the level that pass is of.
	void RecordAmbientOcclusion(
	    const ViewFrame &frame, VkCommandBuffer commandBuffer, uint32_t passIndex) const;

	void RecordProbeLight(const ViewFrame &frame, VkCommandBuffer commandBuffer) const;

	// One of the soft shadows' five passes for the sun, or for a lamp, in a frame that has them.
	void RecordSoftShadows(
	    const ViewFrame &frame, VkCommandBuffer commandBuffer, uint32_t passIndex, bool lamp) const;

	// One of the glossy reflections' five passes, in a frame that has them.
	void RecordGlossy(const ViewFrame &frame, VkCommandBuffer commandBuffer, uint32_t passIndex) const;

	void RecordBloom(
	    const ViewFrame &frame, VkCommandBuffer commandBuffer, bool down, std::uint32_t level) const;

	void RecordOutlineSeeds(const ViewFrame &frame, VkCommandBuffer commandBuffer) const;

	void RecordFlood(const ViewFrame &frame, VkCommandBuffer commandBuffer, std::uint32_t step) const;

	// Over the frame; or their shapes' movement over the motion.
	void RecordOutlines(const ViewFrame &frame, VkCommandBuffer commandBuffer, bool motion) const;

	// Whether the view's frame has depth of field, which the window's alone may.
	bool HasLens() const
	{
		return m_depthOfFieldShown > 0.0f && IsWindowView();
	}

	// The depths of what is transparent, by how much each counts, over the image the frame's motion was
	// in, which nothing reads after the resolve.
	void RecordLensLayers(const ViewFrame &frame, VkCommandBuffer commandBuffer);

	// One of its four passes: the last mixes the blur over the frame's copy, which bloom and what
	// follows read in the frame's place.
	void RecordDepthOfField(
	    const ViewFrame &frame, VkCommandBuffer commandBuffer, uint32_t passIndex) const;

	// What of motion blur and of lens flares the view's frame has (ViewState::shutter, flares).
	void PlanLens(const CameraView &camera);

	// Has a view say whether it was cut to where it is from where it was last frame: to another camera,
	// by PictureCut, or by a leap from how it was going (CameraLeapt).
	static void NoteCut(ViewState &view);

	// Has each fade under way as far in as it is, over so many seconds (SetFadeInSeconds): over none,
	// done.
	void RetimeFades(float seconds);

	// One of motion blur's four passes: the last mixes it over the frame's copy, as depth of field's
	// does.
	void RecordMotionBlur(
	    const ViewFrame &frame, VkCommandBuffer commandBuffer, uint32_t passIndex) const;

	// One of the lens flares' four passes: the last adds them to what bloom has spread.
	void RecordFlares(const ViewFrame &frame, VkCommandBuffer commandBuffer, uint32_t passIndex) const;

	// The outlines of the draws the view keeps, each draw's index among them, and their list into the
	// slot's outline buffer.
	void WriteOutlines(ViewFrame &frame);

	void SetViewport(VkCommandBuffer commandBuffer) const;

	bool Present();

	std::shared_ptr<DeviceContext> m_pDeviceContext;
	std::shared_ptr<Window> m_pWindow;
	std::shared_ptr<Swapchain> m_pSwapchain;
	const Vfs::FileSystem &m_assets;

	Resource::ResourceManager &m_resources;

	std::unique_ptr<PipelineCache> m_pPipelines;
	std::unique_ptr<MaterialCache> m_pMaterials;
	std::unique_ptr<ModelCache> m_pModels;

	// Null where the ray-tracing path is off.
	std::unique_ptr<RayScene> m_pRays;

	// The rooms' probes; whether this frame is one of filling them, which a capture waits for, and
	// whether it traces for them, for that or to keep them up. A filling begins once what its rays meet
	// is as it is to be: after so many frames in a row that traced for it with nothing streaming in.
	std::unique_ptr<ProbeField> m_pProbes;
	std::unique_ptr<ShaftPrograms> m_pShaftPrograms;

	// Made for the first frame with water (EnsureOpaqueCopy).
	std::unique_ptr<WaterTiles> m_pWaterTiles;

	// Every swell's vertices (MakeSwellRings).
	std::unique_ptr<Model> m_pSwellRings;
	bool m_frameFillsProbes{false};
	bool m_frameTracesProbes{false};
	bool m_probesReady{false};
	std::uint32_t m_probesStill{0};
	std::uint32_t m_probesWaited{0};
	ProbeUpdates m_probeUpdates{ProbeUpdates::On};
	bool m_oneStepProbes{false};
	ProbeWatch m_probeWatch;

	// Which models' still things can be chosen by the GPU, asked once a frame each.
	std::unordered_map<const ModelSet *, bool> m_stillModels;

	// Whether the GPU chooses the still things that it can.
	bool m_stillsByGpu{true};

	// By run, the pixels its textures are wanted by.
	std::vector<double> m_stillPixels;

	// The threads the frame's work a draw at a time is shared out to.
	Jobs::WorkerPool &m_workers;
	std::unique_ptr<Environment> m_pEnvironment;
	std::unique_ptr<GpuProfiler> m_pProfiler;
	std::shared_ptr<OverlayPrograms> m_pOverlayPrograms;
	std::unique_ptr<OverlayRenderer> m_pOverlay;

	// After the material cache, whose texture table its images are in.
	std::unique_ptr<ScreenRenderer> m_pScreens;

	// The sky the environment was baked from, or empty for the black one.
	std::optional<Scene::SkyComponent> m_bakedSky;

	// What lit the last bake besides the sky, and the frame it was made on.
	CaptureLight m_bakedLight;
	std::uint64_t m_bakedFrame{0};

	// A program the cubes are baked with was built again, so the next frame bakes them whatever moved.
	bool m_environmentStale{false};

	// One of the output pass's grade tables, a 3D image of a table's entries: the identity's until a
	// grade has loaded, and then the last such, since a frame not graded reads none of it.
	struct GradeTable
	{
		Image image;
		Owned<VkImageView> view;
	};

	// The output pass shows mix(grade of "from", grade of "to", the mix), each graded by its strength,
	// as m_grade has them: "to" is the scene's grade, "from" what it blends from, which a strength of 0
	// leaves out. The sequence's own grade is mixed over that by the sequence's weight.
	GradeTable m_gradeFrom;
	GradeTable m_gradeTo;
	GradeTable m_gradeSequence;
	GradeBlend m_grade;

	// The tables staged since the last frame was recorded, which the next one copies in.
	struct StagedGrade
	{
		VkImage image{VK_NULL_HANDLE};
		std::uint32_t size{0};
		Buffer staging;
	};

	std::vector<StagedGrade> m_stagedGrades;

	// A table replaced, a staging buffer copied from, or deformed vertices outgrown that the next frame
	// reads as the last's, on the frame it was let go: a frame in flight may still read it, so it is
	// freed once that frame is done.
	struct Retired
	{
		std::uint64_t frame{0};
		GradeTable table;
		Buffer buffer;
	};

	std::vector<Retired> m_retired;

	// The table the scene names.
	std::string m_gradePath;
	Resource::Held<ColourLut> m_gradeHandle;
	bool m_gradeReported{false};

	// The sequence's grade: the table it is given and the one loaded, its strength and weight this
	// frame.
	std::string m_sequenceGradeWanted;
	std::string m_sequenceGradePath;
	Resource::Held<ColourLut> m_sequenceGradeHandle;
	float m_sequenceGradeStrength{0.0f};
	float m_sequenceGradeWeight{0.0f};
	bool m_sequenceGradeReported{false};

	// Set 0 of the scene and cluster programs (constants, skin palette, lights, material
	// parameters, the environment, the cluster grid, the shadow map), set 1 of the scene programs
	// (a material's textures), and set 0 of the output program (the HDR target).
	Owned<VkDescriptorSetLayout> m_frameSetLayout;
	Owned<VkDescriptorSetLayout> m_textureSetLayout;

	// Set 1 of the post programs: the images a post pass reads, by binding.
	Owned<VkDescriptorSetLayout> m_postSetLayout;
	Owned<VkPipelineLayout> m_meshLayout;

	// The lit programs' ray variants': the mesh layout, and set 2 of what rays are traced against.
	Owned<VkPipelineLayout> m_rayMeshLayout;

	// The stages a scene program's push constants reach, one range for both paths, so a meshlet
	// pipeline and an indexed one take the sets bound with either: the vertex and fragment stages,
	// and the task and mesh stages where the meshlet path is on (m_meshlets).
	VkShaderStageFlags m_drawStages{0};
	bool m_meshlets{false};

	// The paths a frame may take: the device context's, less those SetPaths has turned off.
	RenderPaths m_paths;

	// Whether shadows, ambient occlusion and reflections have the passes and pipelines to be traced:
	// the device context's paths, whatever m_paths has since.
	bool m_rayShadows{false};
	bool m_rayOcclusion{false};
	bool m_rayReflections{false};
	bool m_softShadows{false};
	bool m_glossyReflections{false};

	// The post programs and the output: the frame set, a post set, and four vec4s of push constants.
	Owned<VkPipelineLayout> m_postLayout;

	// The same and the rays' set, for the post programs that trace.
	Owned<VkPipelineLayout> m_rayPostLayout;
	Owned<VkPipelineLayout> m_lineLayout;
	Owned<VkPipelineLayout> m_clusterLayout;

	// The particles' step: the frame set, and the emitter's index as a push constant.
	Owned<VkPipelineLayout> m_particleLayout;

	// The deform pass: the frame set, and a draw's vertices and ranges as push constants.
	Owned<VkPipelineLayout> m_deformLayout;

	// The depth pyramid: the frame set, and the level a dispatch makes as a push constant.
	Owned<VkPipelineLayout> m_pyramidPipelineLayout;

	// The storage buffers and the images one frame set names.
	std::uint32_t m_frameSetBuffers{0};
	std::uint32_t m_frameSetImages{0};

	// Texel for texel, and filtered (the bloom chain).
	Owned<VkSampler> m_outputSampler;
	Owned<VkSampler> m_linearSampler;

	// Filtered between levels too, and with every level: the opaque copy.
	Owned<VkSampler> m_opaqueCopySampler;
	PipelineRef m_outputPipeline;
	RenderState m_outputState;
	std::function<void(VkFormat)> m_outputFormatChanged;

	// The same onto a screen, for a view that is not the window's; and the states its plants are drawn
	// by.
	PipelineRef m_viewOutputPipeline;
	RenderState m_plantPrepassState;
	RenderState m_plantState;
	PipelineRef m_ssaoPipeline;
	PipelineRef m_ssaoBlurPipeline;
	PipelineRef m_halfSsaoPipeline;
	PipelineRef m_halfSsaoBlurPipeline;
	PipelineRef m_ssaoSpreadPipeline;
	PipelineRef m_probeLightPipeline;

	// Where ambient occlusion may be traced.
	PipelineRef m_raySsaoPipeline;
	PipelineRef m_halfRaySsaoPipeline;
	PipelineRef m_bloomDownPipeline;
	PipelineRef m_bloomUpPipeline;
	PipelineRef m_outlineSeedPipeline;
	PipelineRef m_outlineFloodPipeline;
	PipelineRef m_outlinesPipeline;
	PipelineRef m_outlineMotionPipeline;
	PipelineRef m_temporalPipeline;
	PipelineRef m_shadowRaysPipeline;
	PipelineRef m_shadowChangePipeline;
	PipelineRef m_shadowHistoryPipeline;
	PipelineRef m_shadowBlurPipeline;
	PipelineRef m_lampRaysPipeline;
	PipelineRef m_lampHistoryPipeline;
	PipelineRef m_lampBlurPipeline;
	PipelineRef m_glossyRaysPipeline;
	PipelineRef m_glossyChangePipeline;
	PipelineRef m_glossyHistoryPipeline;
	PipelineRef m_glossyBlurAcrossPipeline;
	PipelineRef m_glossyBlurPipeline;
	PipelineRef m_glossyBlurBetweenPipeline;
	PipelineRef m_hazePipeline;
	PipelineRef m_laidTentPipeline;
	PipelineRef m_temporalDepthsPipeline;
	PipelineRef m_exposurePipeline;
	PipelineRef m_exposureCutPipeline;
	PipelineRef m_meterPipeline;
	PipelineRef m_depthOfFieldCirclesPipeline;
	PipelineRef m_depthOfFieldTilesPipeline;
	PipelineRef m_depthOfFieldPipeline;
	PipelineRef m_depthOfFieldMixPipeline;
	PipelineRef m_sweepsPipeline;
	PipelineRef m_sweepTilesPipeline;
	PipelineRef m_motionBlurPipeline;
	PipelineRef m_motionBlurMixPipeline;
	PipelineRef m_flareBrightPipeline;
	PipelineRef m_flareDiscsPipeline;
	PipelineRef m_lensFlaresPipeline;
	PipelineRef m_skyPipeline;

	// The bodies' air and rings over the sky, after it (atmosphere.frag).
	PipelineRef m_atmospherePipeline;
	PipelineRef m_linePipeline;
	PipelineRef m_lineOverlayPipeline;
	PipelineRef m_clusterBoundsPipeline;
	PipelineRef m_clusterLightsPipeline;
	PipelineRef m_clusterDecalsPipeline;
	PipelineRef m_shadowPipeline;
	PipelineRef m_prepassPipeline;

	// Their meshlet variants, where the path is on.
	PipelineRef m_meshletShadowPipeline;
	PipelineRef m_meshletPrepassPipeline;

	// An outlined transparent draw's object ID in the prepass: culled as its own pass culls it, and
	// both faces for a double-sided material.
	PipelineRef m_outlinedTransparentPipeline;
	PipelineRef m_outlinedBothFacesPipeline;
	PipelineRef m_particleStepPipeline;
	PipelineRef m_landingParticleStepPipeline;
	PipelineRef m_pushedParticleStepPipeline;
	PipelineRef m_pushedLandingParticleStepPipeline;
	PipelineRef m_particleSortPipeline;
	PipelineRef m_particlePipeline;
	PipelineRef m_softParticlePipeline;
	PipelineRef m_particleLightPipeline;

	// Their ray variants, where the sun's shadows may be traced.
	PipelineRef m_rayParticlePipeline;
	PipelineRef m_raySoftParticlePipeline;

	// The particles with pictures, always after the opaque pass.
	PipelineRef m_particlePicturePipeline;
	PipelineRef m_rayParticlePicturePipeline;
	PipelineRef m_particleVolumePipeline;
	PipelineRef m_ribbonPipeline;
	PipelineRef m_rayRibbonPipeline;

	// Their kLensVariantSuffix variants.
	PipelineRef m_lensParticlePipeline;
	PipelineRef m_lensParticlePicturePipeline;
	PipelineRef m_lensParticleVolumePipeline;
	PipelineRef m_lensRibbonPipeline;
	PipelineRef m_deformPipeline;
	PipelineRef m_pyramidPipeline;

	// The leaves over each place (Render::Canopy), how often it has been drawn anew, and its image,
	// which the frames in flight share: each copies its own to it.
	Canopy m_canopy;
	std::vector<CanopyTree> m_canopyTrees;
	std::uint64_t m_canopyVersion{0};
	Image m_canopyImage{};
	Owned<VkImageView> m_canopyView;
	Owned<VkSampler> m_canopySampler;

	// The shadows of far hills, and their image, which is read with the canopy's sampler; the layer
	// this frame is to write, and whether the image holds nothing of the terrain there is.
	FarHills m_farHills;
	Image m_farHillsImage{};
	Owned<VkImageView> m_farHillsView;
	std::optional<std::uint32_t> m_farHillsLayer;
	bool m_farHillsFresh{true};

	// The sun's shadow map: one layer per cascade, a view of the whole array for the lighting
	// include, one of each layer to render into, and the comparison sampler. Shared by the frames in
	// flight; its size does not depend on the window's.
	VkFormat m_shadowFormat{VK_FORMAT_UNDEFINED};
	Image m_shadowMap{};
	Owned<VkImageView> m_shadowArrayView;
	std::array<Owned<VkImageView>, kShadowMaps> m_shadowLayerViews{};
	Owned<VkSampler> m_shadowSampler;
	Owned<VkSampler> m_shadowDepthSampler;
	ShadowSettings m_shadowSettings{.distance = kDefaultShadowDistance, .resolution = kShadowMapSize};

	std::string m_sunShadowsBy;
	std::string m_lightShadowsBy;
	std::string m_occlusionBy;
	std::string m_reflectionsBy;

	// The screen fade of the frame before.
	float m_lastFade{0.0f};

	// The view's and each cascade's batch inputs and instances, made at once and joined after.
	static constexpr std::size_t kBatchLists = 1 + kShadowMaps;
	std::array<std::vector<BatchInput>, kBatchLists> m_listInputs;
	std::array<std::vector<std::uint32_t>, kBatchLists> m_listInstances;

	// What is written of a view before it is uploaded, its lists kept for the next.
	std::vector<std::uint8_t> m_goneScratch;
	std::vector<glm::vec4> m_nearerScratch;
	std::vector<GpuInstanceMotion> m_motionScratch;
	std::vector<SortedInput> m_sortedScratch;
	std::vector<GpuInstance> m_instanceScratch;
	float m_lodThreshold{kDefaultLodThreshold};
	float m_fadeInSeconds{kDefaultFadeInSeconds};
	bool m_drawEveryFrame{false};
	std::filesystem::path m_pipelineDirectory;
	std::uint32_t m_meshletPoolSlots{0};
	std::uint64_t m_geometryBudget{0};
	std::uint64_t m_textureBudget{0};
	bool m_ambientOcclusion{true};
	bool m_fineOcclusion{false};
	bool m_cinematicHair{false};
	bool m_fineSmoke{false};
	bool m_fineWater{false};
	bool m_motionBlur{false};
	PlantDetail m_plantDetail{PlantDetail::On};
	LightShafts m_lightShafts{LightShafts::Off};
	bool m_reduceFlashing{false};

	bool m_occlusionCulling{true};

	// Whether the culling is to be held, and whether the programs it is held by are in place.
	bool m_holdsCulling{false};
	bool m_canHold{false};
	float m_bloom{kDefaultBloom};

	FrameStats m_frameStats{};

	// The particle pool, device-local and shared by the frames in flight, stepped in place each frame;
	// each emitter's share of it and its births; this frame's emitters, and the presentation time of
	// the last frame, which the particles are stepped from.
	Buffer m_particles{};
	ParticlePool m_particlePool{kParticleSlots};

	// The particles that are models, as last read back.
	DebrisChips m_debris;
	std::vector<GpuParticle> m_debrisScratch;
	std::vector<DebrisPiece> m_debrisPieces;
	std::vector<glm::dmat4> m_debrisFrames;

	// The sorted emitters' slots in their order (particles_sort.comp), shared by the frames in flight
	// as the pool is, and by the views, each of which sorts them before it draws them.
	Buffer m_particleOrder{};
	std::vector<EmitterInput> m_emitterInputs;
	std::vector<Scene::FieldInput> m_fieldInputs;
	std::vector<GpuEmitter> m_emitterScratch;
	std::optional<double> m_lastPresentationTime;

	// This frame's presentation time, which the lights' animations are evaluated at.
	double m_presentationTime{0.0};
	bool m_particlesRefused{false};

	// Whether a ribbon has been told that its material is not one it can have.
	bool m_ribbonRefused{false};

	// Whether a skinned draw left at rest by the deform plan has been logged (PlanDeforms).
	bool m_restDrawReported{false};

	// The skinned draws of each model that gave way to the geometry budget last frame, coarser and at
	// rest, in the order the draws first named them, logged as they change; and whether the fixed
	// share alone is past the budget, logged as it comes to be.
	struct GivenWay
	{
		const Model *model{};
		std::string name;
		std::uint32_t coarser{0};
		std::uint32_t rest{0};
		bool operator==(const GivenWay &) const = default;
	};
	std::vector<GivenWay> m_givenWay;
	bool m_overBudget{false};

	// The scene's decals this frame, from the view's camera, and where the block of each one's material
	// is, by its path, nothing for one still on the way or refused.
	struct DecalSeen
	{
		std::tuple<std::int32_t, std::uint64_t, std::uint32_t> order;
		GpuDecal gpu;
		DecalReach reach;
		bool inView{false};
		bool mirrored{false};
	};
	std::vector<DecalSeen> m_decalsSeen;
	std::vector<GpuDecal> m_decalScratch;
	std::vector<DecalReach> m_decalReaches;
	std::vector<std::uint32_t> m_decalSlabBits;
	std::unordered_map<std::string_view, std::optional<std::uint32_t>> m_decalMaterials;

	float m_clusterRange{kDefaultClusterRange};
	DebugView m_debugView{DebugView::Shaded};

	// The views of cost: what they are held against, where the pointer is over the frame, what was last
	// found there, whether their pass is in the plans, and what they draw with, by meshlets or not, and
	// what is transparent by whether both its faces are seen.
	CostMarks m_costMarks;
	std::optional<glm::vec2> m_costPointer;
	std::optional<CostAtPointer> m_costAtPointer;
	bool m_costsPlanned{false};
	PipelineRef m_costPipeline;
	PipelineRef m_costMeshletPipeline;
	PipelineRef m_costFrontsPipeline;

	// What counts overdraw's layers, by whether both faces are seen: whatever is before them, and where
	// the frame's depth lets them through; and what shows the count.
	struct OverdrawPipelines
	{
		std::array<PipelineRef, 2> every;
		std::array<PipelineRef, 2> meshlets;
		std::array<PipelineRef, 2> over;

		// Flat, and with a swell.
		std::array<PipelineRef, 2> water;
		PipelineRef picture;
		PipelineRef particle;
		PipelineRef particlePicture;
		PipelineRef particleVolume;
		PipelineRef ribbon;
		PipelineRef shown;
	};
	OverdrawPipelines m_overdraw;

	// Each thing's word for the view of shadows' cost (cost.glsl), all that the GPU chose the last; and
	// the way to the sun in that view's last frame, zero where it had none.
	std::vector<std::uint32_t> m_shadowThings;
	glm::dvec3 m_shadowSun{0.0};
	bool m_checkClusters{false};
	bool m_checkMeshlets{false};
	MeshletCheckTotals m_meshletChecks;
	bool m_checkRays{false};
	RayCheckTotals m_noRayChecks;

	// Whether a frame has had more instances than its buffer holds (MostFrameInstances), and more
	// things than object IDs (kMaxObjectIds), each said once.
	bool m_instancesCapped{false};
	bool m_objectsCapped{false};
	std::vector<std::uint32_t> m_meshletKeptScratch;

	// The meshlet counts as the last slot waited on left them: each view's triangles, then its
	// meshlets; and last the camera's left out as hidden.
	std::array<std::uint32_t, kMeshletCountWords> m_meshletCounts{};
	ClusterCheckTotals m_clusterChecks;

	// This frame's line vertices: the depth-tested ones, then the overlay.
	uint32_t m_lineVertices{0};
	uint32_t m_testedLineVertices{0};
	std::vector<LineVertex> m_lineScratch;

	// This frame's material parameters.
	std::vector<glm::vec4> m_materialParameters;

	// Where the block of each material the frame's emitters name is, by its path: nothing for one still
	// on the way, or failed.
	std::unordered_map<std::string_view, std::optional<ParticleMaterial>> m_particlePictures;

	// The screens one draw shows, and the elements of those the frame's view has.
	std::vector<ShownScreen> m_shownScreens;
	std::vector<std::uint32_t> m_seenScreens;

	// The most pixels a unit of each model drawn with its own materials covers in the frame's draws, as
	// the view draws it and as the cascades may.
	std::unordered_map<const Model *, TexelPixels> m_modelPixels;

	// The square a tree's picture is drawn on, none where meshlets are not drawn; and the frame's
	// binding of the pictures of each tree among its draws.
	std::unique_ptr<Model> m_pPictureSquare;
	std::unordered_map<const Model *, const MaterialBinding *> m_pictures;

	PassList m_passes;

	// The frame without the opaque copy and a transparent pass; the frame with the soft one alone,
	// which a frame with a soft emitter in view runs (ViewState::frameSoft); and the frame with the
	// copy and the transparent pass, which a frame with a refractive draw runs
	// (ViewState::frameRefraction). Each again with the passes that build and trace the acceleration
	// structures, for a frame that something traces in (ViewState::frameRays); and each of all those,
	// the second, with the particles' step waiting for the prepass, which a frame with one that lands
	// on what it drew runs (m_frameLandings).
	struct Plans
	{
		PassPlan plain;
		PassPlan soft;
		PassPlan refraction;
	};
	std::array<Plans, 2> m_plans;
	std::array<Plans, 2> m_rayPlans;
	bool m_frameLandings{false};

	// The frame of a view that is not the window's, whose shared passes that one's plan has run, which
	// are these.
	Plans m_viewPlans;
	std::vector<std::uint32_t> m_sharedPasses;

	// What the geometry budget leaves the acceleration structures this frame (WriteDeforms).
	std::uint64_t m_rayRoom{0};

	PassResource m_opaqueCopyResource;
	PassResource m_shadowMapResource;
	PassResource m_sceneColourResource;
	PassResource m_depthResource;
	PassResource m_stencilResource;
	PassResource m_normalsResource;
	PassResource m_objectIdsResource;

	// Temporal anti-aliasing's.
	PassResource m_motionResource;
	PassResource m_lastDepthsResource;

	// The soft shadows', likewise.
	PassResource m_shadowRaysResource;
	PassResource m_shadowTilesResource;
	PassResource m_shadowHistoryResource;
	PassResource m_maskAcrossResource;
	PassResource m_sunMaskResource;
	PassResource m_lampsResource;
	PassResource m_lampHistoryResource;
	PassResource m_lampMaskResource;

	// The glossy reflections'.
	PassResource m_glossyPixelsResource;
	PassResource m_glossyWeightsResource;
	PassResource m_glossyRaysResource;
	PassResource m_glossyTilesResource;
	PassResource m_glossyLightResource;
	PassResource m_glossySurfacesResource;
	PassResource m_depthCopyResource;
	PassResource m_stencilCopyResource;
	PassResource m_accessResource;
	PassResource m_halfAccessResource;
	PassResource m_halfAccessBlurredResource;
	PassResource m_accessBlurredResource;
	std::array<PassResource, kBloomLevelCount> m_bloomResources{};
	std::array<PassResource, 2> m_floodResources{};
	PassResource m_depthOfFieldResource;
	PassResource m_lensCirclesResource;
	PassResource m_lensTilesResource;
	PassResource m_sweepsResource;
	PassResource m_tileSweepsResource;
	PassResource m_sweepTilesResource;
	PassResource m_flareBrightResource;
	PassResource m_flareDiscsResource;
	PassResource m_flaresResource;
	PassResource m_hdrResource;
	PassResource m_swapchainResource;
	PassResource m_uiStencilResource;
	PassResource m_clusterBoundsResource;
	PassResource m_clusterGridResource;
	PassResource m_exposureResource;
	PassResource m_canopyResource;
	PassResource m_lightIndicesResource;
	PassResource m_decalClustersResource;
	PassResource m_particlesResource;
	PassResource m_particleOrderResource;
	PassResource m_deformedResource;
	PassResource m_pyramidResource;
	PassResource m_structuresResource;
	static constexpr uint32_t kNoPass = UINT32_MAX;
	uint32_t m_screensPass{0};
	uint32_t m_deformPass{0};
	uint32_t m_waterWavesPass{0};
	uint32_t m_shadowPass{0};
	uint32_t m_prepassPass{0};
	uint32_t m_clusterResetPass{0};
	uint32_t m_clusterBoundsPass{0};
	uint32_t m_clusterLightsPass{0};
	uint32_t m_particlePass{0};
	uint32_t m_landingParticlePass{0};
	uint32_t m_debrisPrepassPass{0};
	uint32_t m_debrisReadbackPass{0};
	uint32_t m_opaquePass{0};
	uint32_t m_opaqueCopyPass{0};
	uint32_t m_laidRaysPass{0};
	uint32_t m_laidAcrossPass{0};
	uint32_t m_laidDownPass{0};
	uint32_t m_transparentPass{0};
	uint32_t m_softTransparentPass{0};
	uint32_t m_ssaoPass{0};
	uint32_t m_ssaoHalfBlurPass{0};
	uint32_t m_ssaoBlurPass{0};
	std::array<uint32_t, kBloomLevelCount> m_bloomDownPasses{};

	// The way up, from the level second from the bottom: m_bloomUpPasses[level] adds level + 1 to it.
	std::array<uint32_t, kBloomLevelCount - 1> m_bloomUpPasses{};
	uint32_t m_outlineSeedPass{0};
	std::array<uint32_t, kFloodStepCount> m_floodPasses{};
	uint32_t m_outlinesPass{0};
	uint32_t m_depthCopyPass{kNoPass};
	uint32_t m_temporalClearPass{kNoPass};
	uint32_t m_temporalDepthsPass{kNoPass};
	uint32_t m_canopyPass{kNoPass};
	uint32_t m_farHillsPass{kNoPass};
	uint32_t m_probesPass{kNoPass};
	uint32_t m_probeLightPass{kNoPass};
	uint32_t m_exposurePass{kNoPass};
	uint32_t m_exposureReadbackPass{kNoPass};
	uint32_t m_meterPass{kNoPass};
	uint32_t m_exposureCutPass{kNoPass};
	uint32_t m_overlaidMotionPass{kNoPass};
	uint32_t m_outlineMotionPass{kNoPass};
	uint32_t m_temporalPass{kNoPass};
	uint32_t m_lightCopyPass{kNoPass};
	uint32_t m_particleLightPass{kNoPass};

	// The soft shadows' five, in turn, for the sun and for a lamp.
	struct SoftShadowPasses
	{
		uint32_t rays{kNoPass};
		uint32_t change{kNoPass};
		uint32_t history{kNoPass};
		uint32_t blurAcross{kNoPass};
		uint32_t blur{kNoPass};

		bool Has(uint32_t pass) const
		{
			return pass == rays || pass == change || pass == history || pass == blurAcross ||
			       pass == blur;
		}
	};
	SoftShadowPasses m_sunShadowPasses;
	SoftShadowPasses m_lampShadowPasses;
	uint32_t m_glossyRaysPass{kNoPass};
	uint32_t m_glossyChangePass{kNoPass};
	uint32_t m_glossyHistoryPass{kNoPass};
	uint32_t m_glossyBlurAcrossPass{kNoPass};
	uint32_t m_glossyBlurPass{kNoPass};
	uint32_t m_hazePass{kNoPass};
	uint32_t m_shaftsPass{kNoPass};
	uint32_t m_lensLayersPass{0};
	uint32_t m_depthOfFieldCirclesPass{0};
	uint32_t m_depthOfFieldTilesPass{0};
	uint32_t m_depthOfFieldPass{0};
	uint32_t m_depthOfFieldMixPass{0};
	uint32_t m_sweepsPass{0};
	uint32_t m_tileSweepsPass{0};
	uint32_t m_sweepTilesPass{0};
	uint32_t m_motionBlurPass{0};
	uint32_t m_motionBlurMixPass{0};
	uint32_t m_flareBrightPass{0};
	uint32_t m_flareDiscsPass{0};
	uint32_t m_lensFlaresPass{0};
	uint32_t m_flaresUpPass{0};
	uint32_t m_viewsPass{0};
	uint32_t m_viewOutputPass{0};
	uint32_t m_outputPass{0};
	uint32_t m_clusterReadbackPass{0};

	// Absent from the plan on a swapchain that cannot be copied from.
	uint32_t m_screenshotPass{kNoPass};

	// Occlusion culling's, absent where the meshlet path is off.
	uint32_t m_pyramidPass{kNoPass};
	uint32_t m_latePrepassPass{kNoPass};
	uint32_t m_plantPlacePass{0};
	uint32_t m_stillThingsPass{0};
	uint32_t m_plantPrepassPass{0};

	// What builds and traces the acceleration structures, absent where the ray-tracing path is off.
	uint32_t m_structuresPass{kNoPass};
	uint32_t m_rayCheckPass{kNoPass};
	uint32_t m_raysViewPass{kNoPass};
	uint32_t m_costPass{kNoPass};

	// The files the next frame is to be written to.
	std::vector<ScreenshotRequest> m_screenshotRequests;
	std::size_t m_screenshotsFailed{0};

	// What the frame is to a recording, from the first told of on, and the last kept that was read
	// back.
	std::optional<FrameSample> m_sample;
	std::unique_ptr<FrameMean> m_pMean;
	Screenshot m_recorded;

	VkFormat m_depthFormat{VK_FORMAT_UNDEFINED};
	VkFormat m_uiStencilFormat{VK_FORMAT_UNDEFINED};

	// The UI's clip mask, at the swapchain's size: cleared as the output pass begins and never stored.
	Image m_uiStencil{};
	Owned<VkImageView> m_uiStencilView;

	// The view the window shows; and the one that is being planned or recorded, whose state every
	// function that takes no other reads.
	ViewState m_view;
	ViewState *m_pView{&m_view};

	// The views that draw onto screens, and those of them that this frame draws; and those let go, on
	// the frame they were, which a frame in flight may still read.
	std::vector<std::unique_ptr<ViewState>> m_otherViews;
	std::vector<ViewState *> m_drawnViews;
	std::vector<std::pair<std::uint64_t, std::unique_ptr<ViewState>>> m_retiredViews;
	bool m_viewsRefused{false};

	// Whether any view has had something in a body's air, from when the pipelines have the code for it
	// (kFitsAir).
	bool m_seesAir{false};

	// The most cameras that draw onto screens at once; and how early a picture may be, in seconds, so
	// that a rate that divides the frame's is not kept a frame longer by its rounding.
	static constexpr std::size_t kMostOtherViews = 4;

	// Whether the window is in halves, the active camera's first.
	bool m_halves{false};
	static constexpr double kRateSlack = 0.0005;

	// The probe volumes the frame reads (ProbeField::Write).
	glm::uvec2 m_frameProbes{0u};

	// The exposure value held over the scene's, and by how much; and the value the GPU last said it
	// showed.
	float m_heldExposure{0.0f};
	float m_exposureShare{0.0f};
	float m_exposureShown{Scene::kDefaultExposureValue};
	glm::vec3 m_fadeColor{0.0f};
	float m_fade{0.0f};
	float m_letterbox{0.0f};

	// A cinematic's depth of field: the focus in metres, the f-number, and how much of it is shown,
	// 0 for none, when its pass records nothing.
	float m_focus{0.0f};
	float m_fNumber{0.0f};
	float m_depthOfField{0.0f};

	// How much of it the frame shows: none when its lens, with the frame's field of view, is no real
	// camera's (Post::LensSupported), which is logged as it is first refused.
	float m_depthOfFieldShown{0.0f};
	bool m_lensRefused{false};

	std::array<FrameData, kFramesInFlight> m_frames{};
	uint32_t m_currentFrame{0};

	// The frames submitted so far: the number of the frame being recorded. A frame slot's fence,
	// once waited on, says every frame up to this one less kFramesInFlight is done.
	std::uint64_t m_frameNumber{0};

	// The swapchain image the current frame slot acquired. Render's acquire writes it and Present
	// reads it, one frame at a time.
	uint32_t m_presentImageIndex{0};

	// What the acquire said that WaitForFrame made for the next Render, until that takes it: none
	// else may ask for an image meanwhile, since the slot's semaphore is signalled by this one.
	std::optional<VkResult> m_acquired;

	// Per swapchain image: the semaphore its present waits on, and the fence of the frame that last
	// rendered into it.
	std::vector<Owned<VkSemaphore>> m_renderFinished;
	std::vector<VkFence> m_imagesInFlight;

	// The generation of the scene the last frame drew (Scene::Scene::Generation): a change says its
	// contents were replaced, so the environment is rebaked and the models and materials the new
	// contents do not draw are released. Empty until the first frame.
	std::optional<std::uint64_t> m_sceneGeneration{};
};
} // namespace Jettison::Render
