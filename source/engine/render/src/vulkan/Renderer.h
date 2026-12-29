#pragma once

#include <vulkan/vulkan.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <filesystem>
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
#include "vulkan/PipelineCache.h"
#include "vulkan/PlantRenderer.h"
#include "vulkan/RayScene.h"
#include "vulkan/SceneDraws.h"
#include "vulkan/StillRenderer.h"
#include "vulkan/Swapchain.h"
#include "vulkan/Window.h"
#include <jettison/jobs/WorkerPool.h>
#include <jettison/render/Camera.h>
#include <jettison/render/Canopy.h>
#include <jettison/render/Clusters.h>
#include <jettison/render/ColourGrade.h>
#include <jettison/render/Culling.h>
#include <jettison/render/DebugDraw.h>
#include <jettison/render/Decals.h>
#include <jettison/render/DepthPyramid.h>
#include <jettison/render/DrawBatches.h>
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
class ProbeField;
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
	static constexpr VkFormat kSeedFormat = VK_FORMAT_R16G16_UINT;

	// Canopy's texels.
	static constexpr VkFormat kCanopyFormat = VK_FORMAT_R16G16B16A16_SFLOAT;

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

	// IRenderer::SetCinematicHair.
	void SetCinematicHair(bool enabled)
	{
		m_cinematicHair = enabled;
	}

	bool GetCinematicHair() const
	{
		return m_cinematicHair;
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

	// IRenderer::SetPlants.
	void SetPlants(PlantDetail detail)
	{
		m_plantDetail = detail;
	}

	PlantDetail GetPlants() const
	{
		return m_plantDetail;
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
	void RequestScreenshot(std::filesystem::path path);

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
	struct FrameData
	{
		Owned<VkCommandBuffer> commandBuffer;
		Owned<VkFence> inFlight;
		Owned<VkSemaphore> imageAvailable;
		Buffer constants{};
		Buffer joints{};

		// The deformed vertices, which the deform pass writes and the passes after it read: one buffer
		// a frame in flight, grown as the instance buffer is, after the slot's fence, so no growth
		// rewrites a set a frame in flight reads (GpuDeformedVertex).
		Buffer deformed{};

		// Each of the view's opaque instances as the last frame had it (GpuMotions); and the other
		// slot's deformed vertices as the set names them, the last frame's, which that slot's frame
		// grows (WriteMotions).
		Buffer motions{};

		// A still thing's the GPU chose, how far ambient occlusion's rays start off it (ssao.frag).
		Buffer stillLifts{};
		VkBuffer lastDeformed{VK_NULL_HANDLE};
		Buffer lights{};

		// The decals, a GpuDecalHead first, and the slabs of those a mirror's rays may meet, a
		// GpuDecalSlabs first.
		Buffer decals{};
		Buffer decalSlabs{};
		Buffer lines{};
		Buffer materials{};
		Buffer instances{};

		// The bodies with an atmosphere or rings (GpuBody).
		Buffer bodies{};

		// The particle emitters (GpuEmitter), and the fields that reach them (GpuField).
		Buffer emitters{};
		Buffer fields{};

		// The outlines drawn this frame (GpuOutline).
		Buffer outlines{};

		// The canopy, once there has been a tree, and which drawing of it that is (m_canopyVersion).
		Buffer canopy{};
		std::uint64_t canopyVersion{0};
		VkDescriptorSet frameSet{VK_NULL_HANDLE};

		// The view the set names for the opaque copy: the copy's, or the split sum's table in its place
		// while there is no copy, which no draw of a frame without one reads.
		VkImageView opaqueCopyView{VK_NULL_HANDLE};

		// The cluster check: the grid and the index list as this slot's frame left them, and what
		// the CPU needs to assign the same lights. Pending from the frame that copied them out until
		// the slot's fence is next waited on.
		Buffer gridReadback{};
		Buffer indexReadback{};

		// The exposure this slot's frame had, for the frame's stats alone.
		Buffer exposureReadback{};
		bool exposurePending{false};
		bool checkPending{false};
		ClusterView checkView{};
		glm::mat3 checkViewMatrix{1.0f};
		std::vector<GpuLight> checkLights;

		// The meshlet check: a bit for each meshlet of each instance drawn by them, which the task
		// stage sets for one it keeps, and what the CPU needs to cull the same ones, each instance in
		// the view its batch drew it in. Pending from the frame that drew them until the slot's fence
		// is next waited on.
		struct MeshletCheckInstance
		{
			std::shared_ptr<const MeshletCullTables> tables;
			MeshletInstance instance;
			std::uint32_t view{0};
			std::uint32_t firstBit{0};
		};
		Buffer meshletKept{};
		bool meshletCheckPending{false};

		std::array<GpuMeshletView, kMeshletViews> meshletCheckViews{};
		std::vector<MeshletCheckInstance> meshletCheckInstances;
		std::uint32_t meshletCheckWords{0};

		// The meshlets the task stage kept and their triangles, by view (MeshletCounts), counted on
		// the device for the frame's stats and read once the slot's fence is next waited on.
		Buffer meshletCounts{};
		bool meshletCountsPending{false};

		// The depth pyramid this slot's frame builds, which the next frame's reads as the last's. Made
		// with the targets, where the meshlet path is on.
		Buffer pyramid{};

		// A screenshot: the swapchain image as this slot's frame left it, copied out to be written
		// to its files once the slot's fence is next waited on (or as the renderer is destroyed).
		Buffer screenshotReadback{};
		std::vector<std::filesystem::path> screenshotPaths;

		// Copied out, for those files or for a recording.
		bool reads{false};
		VkExtent2D screenshotExtent{0, 0};
		bool screenshotPending{false};

		// A recording's frame kept and not taken yet (TakeSample).
		std::optional<FrameSample> kept;
	};

	struct Target
	{
		Image image{};
		Owned<VkImageView> view;
	};

	// The post passes, each with its own set of the images it reads for each frame in flight
	// (WritePostSets): a grade table replaced is named in a frame's own set while the frame before
	// still reads the old one from its set, and the frames in turn draw
	// into one image and read the other.
	enum PostSet : std::uint32_t
	{
		kPostSsao,
		kPostSsaoBlur,
		kPostBloomDown,
		kPostBloomUp = kPostBloomDown + kBloomLevelCount,
		kPostOutlineSeed = kPostBloomUp + kBloomLevelCount - 1,
		// The flood's two targets, each read by the step after the one that wrote it.
		kPostFloodFromFirst,
		kPostFloodFromSecond,
		kPostOutlines,
		kPostTemporal,
		kPostShadowRays,
		kPostShadowChange,
		kPostShadowHistory,
		kPostShadowBlurAcross,
		kPostShadowBlur,
		kPostLampRays,
		kPostLampHistory,
		kPostLampBlurAcross,
		kPostLampBlur,
		kPostGlossyRays,
		kPostGlossyChange,
		kPostGlossyHistory,
		kPostGlossyBlurAcross,
		kPostGlossyBlur,
		kPostDepthOfField,
		kPostOutput,
		kPostSetCount
	};

	struct Targets
	{
		VkExtent2D extent{0, 0};

		// What the scene is drawn into, which the temporal resolve reads.
		Image sceneColour{};
		Owned<VkImageView> sceneColourView;

		// Depth and stencil: a view of both aspects to render with, and of the depth
		// alone for ambient occlusion to read.
		Image depth{};
		Owned<VkImageView> depthView;
		Owned<VkImageView> depthSampleView;

		// The frame's antialiased colour, which the post chain reads, one for each frame in flight: the
		// temporal resolve writes one and reads the other, the last frame's (Renderer::Hdr).
		std::array<Target, kFramesInFlight> hdr{};

		// The opaque surfaces with their mips, which the refractive draws read: made the first
		// time a frame has one (EnsureOpaqueCopy), so a scene that never refracts does not hold it, and
		// freed with the other targets.
		Image opaqueCopy{};
		Owned<VkImageView> opaqueCopyView;
		std::uint32_t opaqueCopyLevels{0};

		// The depth prepass's normals and object IDs.
		Target normals;
		Target objectIds;

		// The prepass's motion, and where the frame's surfaces were last
		// frame, a reversed depth a pixel (temporal_depths.comp).
		Target motion;
		Buffer lastDepths{};

		// The depth and stencil copied once the opaque pass ends, for the post passes to test against,
		// and a view of the stencil alone for them to read.
		Image depthCopy{};
		Owned<VkImageView> depthCopyView;
		Owned<VkImageView> stencilCopyView;

		// Its depth alone, which depth of field and the soft particles read.
		Owned<VkImageView> depthCopySampleView;

		// Ambient access, before and after its blur.
		Target access;
		Target accessBlurred;

		// The soft shadows': the frame's rays, the tiles about them, what each frame in flight leaves
		// for the next, as hdr does, and the mask the lit programs read, blurred across and then down.
		// The sun's passes are done with the first two and the mask blurred across before a lamp's take
		// them.
		Target shadowRays;
		Target shadowTiles;
		VkExtent2D shadowTilesExtent{0, 0};
		std::array<Target, kFramesInFlight> shadowHistory{};
		Target maskAcross;
		Target sunMask;

		// The same of a lamp's shadows, and which lamp each pixel's is.
		std::array<Target, kFramesInFlight> lamps{};
		std::array<Target, kFramesInFlight> lampHistory{};
		Target lampMask;

		// The glossy reflections': what is traced from each pixel and its weight; the frame's rays, in
		// as many of its image's texels as there are; and what each frame in flight leaves for the
		// next. What their blur leaves across, the image the resolve is about to write holds (Hdr).
		Target glossyPixels;
		Target glossyWeights;
		Target glossyRays;
		VkExtent2D glossyTilesExtent{0, 0};
		std::array<Target, kFramesInFlight> glossyTiles{};
		std::array<Target, kFramesInFlight> glossyLight{};
		std::array<Target, kFramesInFlight> glossySurfaces{};
		std::array<Target, kBloomLevelCount> bloom{};
		std::array<VkExtent2D, kBloomLevelCount> bloomExtents{};
		std::array<Target, 2> flood{};

		// Depth of field's blur, at half the frame's size.
		Target depthOfField;
		VkExtent2D depthOfFieldExtent{0, 0};
		// The UI's clip mask, at the swapchain's size: cleared as the output pass
		// begins and never stored.
		Image uiStencil{};
		Owned<VkImageView> uiStencilView;
	};

	void CreateLayouts();

	// What a scene draw pushes at most, the one range of the mesh layouts.
	std::uint32_t DrawPushBytes() const;

	void CreatePassList();

	// The image the frame of a slot leaves its antialiased colour in.
	const Target &Hdr(std::uint32_t slot) const
	{
		return m_targets.hdr.at(slot);
	}

	// Temporal anti-aliasing's share of the frame's constants: whether the frame has a history, and how
	// far off its pixels' middles it is drawn, which goes into the projection. seconds is how far the
	// presentation clock moved: a fixed-step run holds it while anything loads, however many frames
	// that takes, and what those leave is no history, so the frames after are the same in every run.
	void PlanHistory(
	    FrameUBO &constants, const entt::registry &sceneRegistry, const CameraView &camera,
	    double seconds);

	// The frame's exposure, or what the GPU is to make it of. After PlanHistory, which knows whether
	// the clock runs.
	void PlanExposure(FrameUBO &constants, const entt::registry &sceneRegistry, double seconds);

	// The view's opaque instances as the last frame had them, into the slot's motion buffer, once the
	// frame's instances and screens are planned; and this frame's draws kept for the next.
	void WriteMotions(FrameData &frame, const std::vector<SceneDrawCommand> &draws);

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

	// Made for the swapchain's size, after what was there is freed.
	void CreateTargets();

	void CreateClusterBuffers();

	void CreateShadowMap();

	void CreateCanopy();

	void CreateFrames();

	void WriteFrameSet(FrameData &frame);

	// Makes the copy of the opaque surfaces if there is none, for a frame with a refractive draw, and
	// points the frame's set at it, after the slot's fence: the other slot's set is pointed at it when
	// its own frame next has one.
	void EnsureOpaqueCopy(FrameData &frame);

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

	// The grade tables named in the output set of a frame slot, after the slot's fence.
	void WriteGradeSet(std::uint32_t slot);

	// False when the window was asked to close while minimized, the swapchain and targets left as
	// they were for the frame loop to leave (Swapchain::Recreate).
	bool RecreateSwapchain();

	// Grows a buffer of a frame slot to hold the bytes asked for, after the slot's fence: an upload
	// buffer, or one in the device's memory. It grows by doubling, to no more than most unless the
	// bytes are more, and is made again, smaller, where it is past most.
	void EnsureCapacity(
	    FrameData &frame, Buffer &buffer, VkDeviceSize bytes, VkBufferUsageFlags usage,
	    const char *name, MemoryUse use = MemoryUse::Upload,
	    VkDeviceSize most = std::numeric_limits<VkDeviceSize>::max());

	// Each draw's level of detail, and the planets that hide what is behind them, from this frame's
	// view.
	void SelectLods(const std::vector<SceneDrawCommand> &draws);

	// Whether the draw's material, or each of its finest level's primitives' materials, leaves out the
	// faded pixels (ProgramDefinition::fades).
	bool DrawFades(const std::vector<SceneDrawCommand> &draws, std::size_t drawIndex);

	// The frame's local lights into the slot's light list: camera-relative, and only those whose
	// range reaches into the cluster range, the view's frustum, and out from behind every planet.
	void WriteLights(FrameData &frame, const entt::registry &sceneRegistry, const CameraView &camera);

	// The bodies drawn with an atmosphere or rings into the slot's body list, whether or
	// not they are in view (the air over a planet behind the camera can still be), and each draw's
	// entry in it, one more than its index, 0 for none.
	void WriteBodies(FrameData &frame, const std::vector<SceneDrawCommand> &draws);

	// The view's draws and each cascade's casters, culled and batched, the transparent draws and the
	// emitters in view sorted back to front, and every batch's instances into the slot's instance
	// buffer.
	void WriteInstances(FrameData &frame, const std::vector<SceneDrawCommand> &draws);

	// Whether the GPU chooses a holder's things of a model for the view: at rest, and drawn by meshlets
	// as byMeshlets in WriteInstances has it.
	bool StillByGpu(const DrawCollection::Drawn &item);

	// How a model's still things are drawn, its materials placed.
	StillRenderer::Look StillLook(const Model &model);

	// The frame's still things' share of its instances, and their batches among the view's.
	void PlanStills(FrameData &frame);

	// The most instances a frame's buffer holds: what the device takes in one storage binding.
	std::size_t MostFrameInstances() const;

	// What a tree's draw is drawn by once it is not drawn by its parts (docs/trees.md); null for any
	// other draw, and for one drawn by its own triangles.
	const MaterialBinding *PicturesOf(const SceneDrawCommand &draw, std::size_t drawIndex) const;

	// How far what rays hit of a draw may stray from what the view draws of it, in metres, by its level
	// or, outgoing, by the one it is changing from (RayScene::Stray).
	float DrawStray(const SceneDrawCommand &draw, std::uint32_t drawIndex, bool outgoing) const;

	// The skinned draws' joint matrices into the slot's skin palette, each one's share of the deform
	// pass (m_deformRanges), and room for their deformed vertices.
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
	    FrameData &frame, const entt::registry &sceneRegistry, const CameraView &camera,
	    double seconds);

	// What the slot's last frame left for the CPU, now that its fence has been waited on: its passes'
	// times, what the cluster and meshlet checks compare, its meshlet counts and its screenshot. Each
	// is taken once.
	void ReadSlot(std::uint32_t slot);

	// The slot's last frame's assignment against the CPU's, now that its fence has been waited on.
	void CheckClusters(FrameData &frame);

	// The meshlet check's plan for the frame (Renderer::SetMeshletCheck): each instance of a meshlet
	// batch its first bit, in its GpuInstance and the frame's list, and the bits' buffer cleared; and
	// its comparison once the slot's fence is waited on.
	void PlanMeshletCheck(FrameData &frame);

	// The frame's meshlet counts zeroed, and their address set, where the meshlet path is on.
	void ClearMeshletCounts(FrameData &frame);
	void CheckMeshlets(FrameData &frame);

	// The frame's debug lines into the slot's vertex buffer; how many are depth-tested.
	uint32_t WriteLines(FrameData &frame, const DebugDraw &debugDraw, const glm::dvec3 &camera);

	// The frame's constants, lights, bodies, emitters and instances; the seconds since the last frame
	// step the particles.
	void WriteFrame(
	    FrameData &frame, const entt::registry &sceneRegistry, const CameraView &camera,
	    const std::vector<SceneDrawCommand> &draws, double seconds);

	// The frame's cascades (m_frameCascades), where the scene has a sun (m_frameShadows).
	void FitShadows(const entt::registry &sceneRegistry, const CameraView &camera);

	// Whether shadows are traced this frame (m_frameRayShadows), the sun's and then by no cascade, but
	// by the close map on skin and hair, and the local lights' that cast, once its draws' materials are
	// resolved; whether ambient occlusion (m_frameRayOcclusion) and reflections (m_frameRayReflections)
	// are; and whether anything is (m_frameRays). What each is by is logged as it changes.
	void ChooseRays(const std::vector<SceneDrawCommand> &draws, const CameraView &camera);

	// Whether skin or hair is near enough for the close map to shadow (MaterialBinding::closeShadowed).
	bool CloseMapReaches(const std::vector<SceneDrawCommand> &draws, const CameraView &camera) const;

	// Each draw's named material, or null for the model's own, and the frame's parameters into the
	// slot's material buffer. A draw whose named material is still on the way is taken out of draws.
	void WriteMaterials(
	    FrameData &frame, const entt::registry &registry, std::vector<SceneDrawCommand> &draws,
	    const CameraView &camera, double time);

	void Record(FrameData &frame, uint32_t imageIndex);

	void RecordShadows(const FrameData &frame, VkCommandBuffer commandBuffer) const;

	// The prepass whole with no occlusion culling; with it, its early or its late phase, the late one
	// loading what the early one left; or the plants over it, which load that too.
	void RecordDepthPrepass(
	    const FrameData &frame, VkCommandBuffer commandBuffer, MeshletOcclusion occlusion,
	    bool plants = false) const;

	void RecordDepthPyramid(const FrameData &frame, VkCommandBuffer commandBuffer) const;

	// The scene's depth and stencil copied where the passes after the opaque one read them.
	void RecordDepthCopy(VkCommandBuffer commandBuffer) const;

	void RecordTemporalDepths(const FrameData &frame, VkCommandBuffer commandBuffer) const;

	// The exposure made for the frame (docs/rendering.md, "Exposure"), copied out for the stats, and
	// the finished frame metered for the next one's.
	void RecordExposure(const FrameData &frame, VkCommandBuffer commandBuffer) const;

	void RecordExposureReadback(FrameData &frame, VkCommandBuffer commandBuffer) const;

	void RecordMeter(const FrameData &frame, VkCommandBuffer commandBuffer) const;

	// The movement of what lays no depth, over that of the surfaces behind it
	// (MaterialBinding::overlaidMotionPipeline).
	void RecordOverlaidMotion(const FrameData &frame, VkCommandBuffer commandBuffer) const;

	void RecordTemporalResolve(const FrameData &frame, VkCommandBuffer commandBuffer) const;

	void RecordFrameCopy(VkCommandBuffer commandBuffer) const;

	void RecordParticleLight(const FrameData &frame, VkCommandBuffer commandBuffer);

	// The batches' depth: the shadow cascades and the depth prepass, an indexed batch with the indexed
	// pipeline and a meshlet batch with the meshlet one, but a primitive whose material has its own
	// (MaterialBinding's prepassPipeline, meshletPrepassPipeline and shadowPipeline); culled against
	// the view given (frame.glsl's meshletViews), view 0 the camera's. The late phase draws the meshlet
	// batches alone.
	void RecordDepthBatches(
	    VkCommandBuffer commandBuffer, std::span<const DrawBatch> batches, std::uint32_t cascade,
	    VkPipeline indexed, VkPipeline meshlets, std::uint32_t view, MeshletOcclusion occlusion) const;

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

	void RecordClusterBounds(const FrameData &frame, VkCommandBuffer commandBuffer);

	void RecordClusterLights(const FrameData &frame, VkCommandBuffer commandBuffer) const;

	// RendererDecals.cpp: the materials of the scene's decals placed in the frame's; the decals in
	// view, in the order they are laid, and those a mirror's rays may meet, into the slot's list; and
	// the first of these assigned to the clusters.
	void ResolveDecals(const entt::registry &registry, double time);

	void WriteDecals(FrameData &frame, const entt::registry &registry, const CameraView &camera);

	void RecordClusterDecals(const FrameData &frame, VkCommandBuffer commandBuffer) const;

	void RecordClusterReadback(FrameData &frame, VkCommandBuffer commandBuffer) const;
	void RecordMeshletReadback(FrameData &frame, VkCommandBuffer commandBuffer) const;

	void RecordParticles(const FrameData &frame, VkCommandBuffer commandBuffer) const;

	void RecordDeform(const FrameData &frame, VkCommandBuffer commandBuffer) const;

	// The screens the frame's view has (docs/rendering.md, "A screen in the world"), once its batches
	// are built: those whose overlay changed are drawn again by the screens pass.
	void PrepareScreens();

	// A batch of the view's, its material's pipeline and set bound when they differ from what is; an
	// opaque one with its stencil bits as the reference, which only the opaque pipelines take. In a
	// frame of glossy reflections, an opaque batch's materials that leave one are drawn alone, or the
	// rest are.
	void RecordMeshBatch(
	    VkCommandBuffer commandBuffer, const DrawBatch &batch, VkPipeline &boundPipeline,
	    const Model *&boundModel, bool opaque, bool glossy = false);

	// Whether the view draws something that leaves a glossy reflection.
	bool DrawsGlossy();

	// The transparent draws and the emitters, back to front, in the opaque pass's rendering or the
	// transparent pass's, the emitters by the particle pipeline given: particle_soft reads the copied
	// depth, which only a pass after the opaque one can.
	// The rays' set after the scene's two, for the lit programs of a frame that traces the sun's
	// shadows.
	void BindRays(VkCommandBuffer commandBuffer) const;

	void RecordTransparent(VkCommandBuffer commandBuffer, VkPipeline particlePipeline, bool lightAlone);

	// What is drawn over the opaque surfaces and the sky: the transparent draws, then the lines.
	void RecordOverOpaque(
	    const FrameData &frame, VkCommandBuffer commandBuffer, VkPipeline particlePipeline);

	// The opaque surfaces' colour copied into the opaque copy, and its mips made, in a frame that
	// refracts.
	void RecordOpaqueCopy(VkCommandBuffer commandBuffer) const;

	// The transparent draws and the lines as a rendering of their own, in a frame that refracts or
	// has a soft emitter in view.
	void RecordTransparentPass(const FrameData &frame, VkCommandBuffer commandBuffer);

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

	void RecordOpaque(const FrameData &frame, VkCommandBuffer commandBuffer);

	void RecordOutput(const FrameData &frame, VkCommandBuffer commandBuffer, uint32_t imageIndex);

	// Whether the frame is one of several whose mean is shown.
	bool MeansSamples() const
	{
		return m_sample && m_sample->count > 1;
	}

	// How far beyond its view the frame asks for the meshlets' pages (FrameUBO::meshletAhead): 0 but
	// for a recording's, none of which may be drawn without what its view wants.
	float PagesAhead() const
	{
		return m_sample ? kRecordedPagesAhead : 0.0f;
	}

	// Whether so many are summed that each is drawn by itself: temporal anti-aliasing and the histories
	// of soft shadows and glossy reflections smooth a frame by those before it, which is softer than
	// the mean, and slower to follow what moves (docs/recording.md, "Many drawn for each written").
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
	    const FrameData &frame, VkCommandBuffer commandBuffer, const FullscreenPass &pass) const;

	// Whether each mesh, still thing and particles' material of a scene has loaded or failed, asked for
	// where it had not been (PrefetchScene).
	bool ModelsIn(const entt::registry &registry);

	// The frame's trees as they dim the light (Render::Canopy).
	void WriteCanopy(
	    FrameData &frame, FrameUBO &constants, const std::vector<SceneDrawCommand> &draws,
	    const CameraView &camera);

	void RecordCanopy(const FrameData &frame, VkCommandBuffer commandBuffer) const;

	void RecordAmbientOcclusion(const FrameData &frame, VkCommandBuffer commandBuffer, bool blur) const;

	// One of the soft shadows' five passes for the sun, or for a lamp, in a frame that has them.
	void RecordSoftShadows(
	    const FrameData &frame, VkCommandBuffer commandBuffer, uint32_t passIndex, bool lamp) const;

	// One of the glossy reflections' five passes, in a frame that has them.
	void RecordGlossy(const FrameData &frame, VkCommandBuffer commandBuffer, uint32_t passIndex) const;

	void RecordBloom(
	    const FrameData &frame, VkCommandBuffer commandBuffer, bool down, std::uint32_t level) const;

	void RecordOutlineSeeds(const FrameData &frame, VkCommandBuffer commandBuffer) const;

	void RecordFlood(const FrameData &frame, VkCommandBuffer commandBuffer, std::uint32_t step) const;

	// Over the frame; or their shapes' movement over the motion.
	void RecordOutlines(const FrameData &frame, VkCommandBuffer commandBuffer, bool motion) const;

	void RecordDepthOfField(const FrameData &frame, VkCommandBuffer commandBuffer) const;

	// The outlines of the draws the view keeps, each draw's index among them, and their list into the
	// slot's outline buffer.
	void WriteOutlines(FrameData &frame);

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

	// The rooms' probes, and whether this frame does a part of filling them.
	std::unique_ptr<ProbeField> m_pProbes;
	bool m_frameFillsProbes{false};
	std::unique_ptr<PlantRenderer> m_pPlants;
	std::unique_ptr<StillRenderer> m_pStills;

	// Which models' still things can be chosen by the GPU, asked once a frame each.
	std::unordered_map<const ModelSet *, bool> m_stillModels;

	// How the frame's are tested, by the camera's view and each shadow map's that may have any; and the
	// instances they have, the CPU's first, then the camera's, then the maps'.
	std::vector<StillRenderer::View> m_stillViews;
	std::uint32_t m_stillInstances{0};
	std::uint32_t m_stillCasters{0};
	bool m_stillsByGpu{true};

	// By run, the pixels its textures are wanted by.
	std::vector<double> m_stillPixels;

	// The threads the frame's work a draw at a time is shared out to, and the frame's draws, whose
	// lists are kept from frame to frame.
	Jobs::WorkerPool &m_workers;
	DrawCollection m_drawCollection;
	std::unique_ptr<Environment> m_pEnvironment;
	std::unique_ptr<GpuProfiler> m_pProfiler;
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

	// A slot's output set names tables replaced since its frame last ran.
	std::array<bool, kFramesInFlight> m_gradeSetStale{};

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

	// The frame sets and the post sets are freed with it.
	Owned<VkDescriptorPool> m_descriptorPool;
	std::array<std::array<VkDescriptorSet, kPostSetCount>, kFramesInFlight> m_postSets{};

	// Texel for texel, and filtered (the bloom chain).
	Owned<VkSampler> m_outputSampler;
	Owned<VkSampler> m_linearSampler;

	// Filtered between levels too, and with every level: the opaque copy.
	Owned<VkSampler> m_opaqueCopySampler;
	PipelineRef m_outputPipeline;
	RenderState m_outputState;
	PipelineRef m_ssaoPipeline;
	PipelineRef m_ssaoBlurPipeline;

	// Where ambient occlusion may be traced.
	PipelineRef m_raySsaoPipeline;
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
	PipelineRef m_temporalDepthsPipeline;
	PipelineRef m_exposurePipeline;
	PipelineRef m_meterPipeline;
	PipelineRef m_depthOfFieldPipeline;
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

	// Whether this frame's cascades have anything to draw: a scene with no sun clears them only. And
	// the first of them drawn, the close map alone in a frame that traces.
	bool m_frameShadows{false};
	std::uint32_t m_frameFirstMap{0};
	SunShadows m_frameCascades{};

	// The way to the sun, zero for none; whether a local light near enough casts shadows; whether the
	// frame's shadows are traced, which its lit programs that trace are drawn for even with none to
	// cast, where they trace reflections; whether those are, and its ambient occlusion; and what each
	// was by last, as it was logged.
	glm::dvec3 m_frameTowardsSun{0.0};
	bool m_frameLightsCast{false};
	bool m_frameRayShadows{false};
	bool m_frameRayOcclusion{false};
	bool m_frameRayReflections{false};

	// Whether the sun's traced shadows are soft in this frame, which has to have a history: one that
	// has not is hard; and whether the last frame left theirs.
	bool m_frameSoftShadows{false};
	bool m_lastSoftShadows{false};

	// The same of the local lights', and whether one that lights the view casts and has a size.
	bool m_frameLampsSized{false};
	bool m_frameSoftLamps{false};
	bool m_lastSoftLamps{false};

	// The same of the glossy reflections, which a frame that draws nothing with one has not either.
	bool m_frameGlossy{false};
	bool m_lastGlossy{false};

	std::string m_sunShadowsBy;
	std::string m_lightShadowsBy;
	std::string m_occlusionBy;
	std::string m_reflectionsBy;

	// This frame's view, each draw's level of detail and the planets that hide what is behind them;
	// the batches the view and each cascade draw, whose instances are runs of the frame's instance
	// buffer.
	Frustum m_frameFrustum{};
	LodSelection m_frameLods{};
	std::vector<std::uint32_t> m_drawLods;

	// How many of its model's coarsest levels each draw wants: those down to the level it would take
	// were every level loaded, which it is drawn at the finest loaded of (Model::FinestLoaded).
	std::vector<std::uint32_t> m_drawWants;

	// Whether each draw is drawn by meshlets this frame (WriteInstances).
	std::vector<bool> m_drawMeshlets;

	// Each draw by meshlets with a double-sided material, which culls none of its meshlets by their
	// cones; and each just out of the view, which only asks for its pages (PagesAhead).
	std::vector<bool> m_drawBothFaces;
	std::vector<bool> m_drawAhead;

	// Each draw's key (its entity and part, DrawKey), the level it wanted and when it was first drawn,
	// this frame and last, by the draw's place, kNoLevel for a draw that is not drawn, so a draw keeps
	// its level inside the hysteresis band (SelectLod) and fades in from its first frame (FadeIn); the
	// level it drew, and the one it is cross-fading from and since when, so a change of level fades
	// too; and last frame's sorted by key, made only when the draws moved. Cleared with a replaced
	// scene, whose entities are others.
	static constexpr double kNotShown = std::numeric_limits<double>::quiet_NaN();
	struct EntityLod
	{
		std::uint64_t key{};

		// The model drawn, by its Model::m_serial, so a part whose place now draws another model (a
		// mesh node added or reordered, the entity given another model) starts afresh; 0 for a level
		// group's draw, whose model is its level's.
		std::uint64_t model{};
		std::uint32_t level{kNoLevel};
		double shown{kShownWhole};

		// The level drawn, the one cross-faded from, and the model whose levels they are, by its
		// serial, which a level group's draw changes as its level does.
		LevelChange change{};
		std::uint64_t drawnModel{};

		// Its place in the frame's draws.
		std::uint32_t place{};
	};
	std::vector<EntityLod> m_entityLods;
	std::vector<EntityLod> m_lastEntityLods;
	std::vector<EntityLod> m_sortedLastLods;

	// The level each entity's level group wanted, this frame and last, sorted by key, so a group keeps
	// its level inside the hysteresis band (SelectAuthoredLevels). Cleared with a replaced scene.
	std::vector<GroupLevel> m_groupLevels;
	std::vector<GroupLevel> m_lastGroupLevels;

	// The finest level each entity's level groups were drawn at this frame (FinestDrawnLevels).
	std::vector<EntityLevel> m_drawnLevels;

	// Each draw's entry last frame, its level kNoLevel and when it was first drawn NaN where it was not
	// drawn or is found by key, and whether it is found by key: SelectLods' own, kept so the workers
	// rather than the caller first write them.
	std::vector<EntityLod> m_previousLods;
	std::vector<std::uint8_t> m_lodsMoved;

	// Temporal anti-aliasing: what the last frame was
	// seen by, its scene's camera and the projection without its jitter, none where there is nothing to
	// follow on from (a new scene, new targets); each of its draws' transforms, bounds and deformed
	// vertices, by EntityLod::place; whether this frame has a history, and the last one's clock was
	// held; the frame's place in the jitter's sequence, and the jitter.
	struct LastView
	{
		CameraView camera;
		entt::entity entity{entt::null};
		glm::mat4 projection{1.0f};
	};
	std::optional<LastView> m_lastView;
	LastView m_frameView;
	std::vector<glm::mat4> m_lastTransforms;
	std::vector<Math::DSphere> m_lastBounds;
	std::vector<std::uint8_t> m_goneScratch;

	// Whether each emitter is drawn over the frame the resolve made (TakeOutParticleLight), whether any
	// is, and whether each frame in flight's sets have the passes after read what they are drawn over
	// (PresentFrom).
	std::vector<std::uint8_t> m_lightAlone;
	std::vector<glm::vec4> m_nearerScratch;
	bool m_frameParticleLight{false};
	std::array<bool, kFramesInFlight> m_slotFromSceneColour{};
	std::vector<DeformRange> m_lastDeforms;
	std::vector<GpuInstanceMotion> m_motionScratch;
	bool m_frameHistory{false};
	bool m_lastHeld{true};

	// Whether it ran into both this frame and the last.
	bool m_clockRuns{false};
	std::uint32_t m_jitterIndex{0};
	glm::vec2 m_jitter{0.0f};

	// The targets were made this frame, undefined, and its commands put the history in the layout the
	// resolve reads it in.
	bool m_historyFresh{false};

	// How far each draw has faded in this frame (FadeIn), in draw order; whether a draw first drawn
	// this frame is whole (Render); and the screen fade of the frame before.
	std::vector<float> m_drawFades;

	// The level each draw drawn indexed is cross-fading from, kNoLevel for none, and how far its new
	// level has faded in over it (FadeIn): the new level draws that share of the dither's values, and
	// the old one the rest (LevelRange).
	std::vector<std::uint32_t> m_drawFromLods;
	std::vector<float> m_drawLevelFades;

	// How far each draw by meshlets has cross-faded its model's cut (Model::m_meshletFade): 1 for one
	// whose materials do not leave out the faded pixels, and for a draw drawn indexed.
	std::vector<float> m_drawCutFades;
	bool m_frameShowsWhole{false};
	float m_lastFade{0.0f};

	// Each draw's share of the deform pass this frame, in draw order.
	std::vector<DeformRange> m_deformRanges;
	std::vector<HorizonOccluder> m_occluders;
	std::vector<DrawBatch> m_viewBatches;
	std::array<std::vector<DrawBatch>, kShadowMaps> m_shadowBatches;
	// The view's and each cascade's batch inputs and instances, made at once and joined after.
	static constexpr std::size_t kBatchLists = 1 + kShadowMaps;
	std::array<std::vector<BatchInput>, kBatchLists> m_listInputs;
	std::array<std::vector<std::uint32_t>, kBatchLists> m_listInstances;
	std::vector<std::uint32_t> m_instanceDraws;

	// How many of them are the view's, its transparent draws' among them, which are the first; and
	// whether any of those is an opaque material's fringe (MaterialBinding::fringePipeline).
	std::size_t m_viewInstances{0};
	bool m_frameFringes{false};

	// The transparent draws and the emitters in view, back to front.
	std::vector<SortedInput> m_sortedScratch;
	std::vector<SortedBatch> m_transparentBatches;
	std::vector<GpuInstance> m_instanceScratch;
	float m_lodThreshold{kDefaultLodThreshold};
	float m_fadeInSeconds{kDefaultFadeInSeconds};
	bool m_drawEveryFrame{false};
	std::filesystem::path m_pipelineDirectory;
	std::uint32_t m_meshletPoolSlots{0};
	std::uint64_t m_geometryBudget{0};
	std::uint64_t m_textureBudget{0};
	bool m_ambientOcclusion{true};
	bool m_cinematicHair{false};
	bool m_fineSmoke{false};
	PlantDetail m_plantDetail{PlantDetail::On};
	bool m_reduceFlashing{false};

	// Occlusion culling: whether it is asked for; whether this frame does it, having meshlets in its
	// view; the pyramids' layout, for the targets' size; and the camera and projection that drew the
	// last frame's pyramid, none where it built none.
	struct PyramidCamera
	{
		CameraView camera;
		glm::mat4 projection{1.0f};
	};
	bool m_occlusionCulling{true};
	bool m_frameOcclusion{false};
	PyramidLayout m_pyramidLevels{};
	std::optional<PyramidCamera> m_lastPyramid;
	float m_bloom{kDefaultBloom};

	// What this frame runs: the prepass (asked for, or for ambient occlusion or an outline), ambient
	// occlusion, and the outlines and the glows among them.
	bool m_frameAmbientOcclusion{false};
	bool m_frameGlows{false};

	// The outlines of the draws the view keeps, by the entity that has each, and each draw's index
	// among them, or kMaxOutlines for none.
	std::vector<GpuOutline> m_outlineScratch;
	std::vector<entt::entity> m_outlineOwners;
	std::vector<std::uint32_t> m_drawOutlines;
	FrameStats m_frameStats{};

	// The particle pool, device-local and shared by the frames in flight, stepped in place each frame;
	// each emitter's share of it and its births; this frame's emitters, and the presentation time of
	// the last frame, which the particles are stepped from.
	Buffer m_particles{};
	ParticlePool m_particlePool{kParticleSlots};

	// The sorted emitters' slots in their order (particles_sort.comp), shared by the frames in flight
	// as the pool is, and this frame's sorted emitters in view, by index into m_emitterDraws.
	Buffer m_particleOrder{};
	std::vector<std::uint32_t> m_sortedEmitters;
	std::vector<EmitterInput> m_emitterInputs;
	std::vector<FieldInput> m_fieldInputs;
	std::vector<EmitterDraw> m_emitterDraws;
	std::vector<GpuEmitter> m_emitterScratch;
	std::optional<double> m_lastPresentationTime;

	// This frame's presentation time, which the lights' animations are evaluated at.
	double m_presentationTime{0.0};
	bool m_particlesRefused{false};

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

	// The cluster grid: each cluster's view-space bounds, its offset and count into the index list,
	// and the list, its allocator first. Device-local, shared by the frames in flight.
	Buffer m_clusterBounds{};
	Buffer m_clusterGrid{};

	// The exposure and its metering (GpuExposure), which every frame hands on to the next.
	Buffer m_exposure{};
	Buffer m_lightIndices{};

	// What the bounds were built for, empty until they are; and this frame's grid.
	std::optional<ClusterView> m_clusterBoundsView;
	ClusterView m_frameClusterView{};
	std::vector<GpuLight> m_lightScratch;

	// Each cluster's decals (decals.glsl's DecalClusters), shared as the lights' are; this frame's of
	// the scene, where the block of each one's material is, by its path, nothing for one still on the
	// way or refused; and how many are in view.
	struct DecalSeen
	{
		std::tuple<std::int32_t, std::uint64_t, std::uint32_t> order;
		GpuDecal gpu;
		DecalReach reach;
		bool inView{false};
		bool mirrored{false};
	};
	Buffer m_decalClusters{};
	std::vector<DecalSeen> m_decalsSeen;
	std::vector<GpuDecal> m_decalScratch;
	std::vector<DecalReach> m_decalReaches;
	std::vector<std::uint32_t> m_decalSlabBits;
	std::unordered_map<std::string_view, std::optional<std::uint32_t>> m_decalMaterials;
	std::uint32_t m_frameDecals{0};

	// The lights a reflection's hits are lit by, in view or not, which follow the view's in the light
	// list.
	std::vector<GpuLight> m_mirroredLights;

	// How much each of the scene's lights gave last frame and gives now, in the order they are walked,
	// and whether one in view has come on, gone out or changed as sharply since, so that no pixel holds
	// what it lit (temporal.frag).
	std::vector<std::pair<entt::entity, float>> m_lastLightGives;
	std::vector<std::pair<entt::entity, float>> m_lightGives;
	bool m_frameLightJumped{false};
	std::vector<GpuBody> m_bodyScratch;
	std::vector<std::uint32_t> m_drawBodies;
	float m_clusterRange{kDefaultClusterRange};
	DebugView m_debugView{DebugView::Shaded};
	bool m_checkClusters{false};
	bool m_checkMeshlets{false};
	MeshletCheckTotals m_meshletChecks;
	bool m_checkRays{false};
	RayCheckTotals m_noRayChecks;

	// The frame's meshlet check bits' address, which each meshlet draw pushes; 0 when it is off.
	VkDeviceAddress m_meshletKeptAddress{0};

	// The depth prepass's run of them, after the other passes', a second run of meshletCheckWords, so
	// a meshlet one pass dropped and the other kept is not hidden by the other's bit.
	VkDeviceAddress m_meshletPrepassKeptAddress{0};

	// Whether a frame has had more instances than its buffer holds (MostFrameInstances), and more
	// things than object IDs (kMaxObjectIds), each said once.
	bool m_instancesCapped{false};
	bool m_objectsCapped{false};
	std::vector<std::uint32_t> m_meshletKeptScratch;

	// The frame's meshlet counts' address, which the opaque and shadow passes' meshlet draws push, and
	// the counts as the last slot waited on left them: each view's triangles, then its meshlets; and
	// last the camera's left out as hidden.
	VkDeviceAddress m_meshletCountsAddress{0};
	std::array<std::uint32_t, kMeshletCountWords> m_meshletCounts{};
	ClusterCheckTotals m_clusterChecks;

	// This frame's line vertices: the depth-tested ones, then the overlay.
	uint32_t m_lineVertices{0};
	uint32_t m_testedLineVertices{0};
	std::vector<LineVertex> m_lineScratch;

	// This frame's material parameters, and each draw's named material (null for the model's own).
	std::vector<glm::vec4> m_materialParameters;
	std::vector<const MaterialBinding *> m_drawMaterials;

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
	// which a frame with a soft emitter in view runs (m_frameSoft); and the frame with the copy and
	// the transparent pass, which a frame with a refractive draw runs (m_frameRefraction). Each again
	// with the passes that build and trace the acceleration structures, for a frame that something
	// traces in (m_frameRays); and each of all those, the second, with the particles' step waiting for
	// the prepass, which a frame with one that lands on what it drew runs (m_frameLandings).
	struct Plans
	{
		PassPlan plain;
		PassPlan soft;
		PassPlan refraction;
	};
	std::array<Plans, 2> m_plans;
	std::array<Plans, 2> m_rayPlans;
	bool m_frameRays{false};
	bool m_frameLandings{false};

	// What the geometry budget leaves the acceleration structures this frame (WriteDeforms).
	std::uint64_t m_rayRoom{0};
	bool m_frameRefraction{false};
	bool m_frameSoft{false};

	// The opaque copy was made this frame, undefined, and its first frame's commands put it in the
	// layout its readers sample (EnsureOpaqueCopy).
	bool m_opaqueCopyFresh{false};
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
	PassResource m_accessBlurredResource;
	std::array<PassResource, kBloomLevelCount> m_bloomResources{};
	std::array<PassResource, 2> m_floodResources{};
	PassResource m_depthOfFieldResource;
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
	uint32_t m_shadowPass{0};
	uint32_t m_prepassPass{0};
	uint32_t m_clusterResetPass{0};
	uint32_t m_clusterBoundsPass{0};
	uint32_t m_clusterLightsPass{0};
	uint32_t m_particlePass{0};
	uint32_t m_landingParticlePass{0};
	uint32_t m_opaquePass{0};
	uint32_t m_opaqueCopyPass{0};
	uint32_t m_transparentPass{0};
	uint32_t m_softTransparentPass{0};
	uint32_t m_ssaoPass{0};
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
	uint32_t m_probesPass{kNoPass};
	uint32_t m_exposurePass{kNoPass};
	uint32_t m_exposureReadbackPass{kNoPass};
	uint32_t m_meterPass{kNoPass};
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
	uint32_t m_depthOfFieldPass{0};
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

	// The files the next frame is to be written to.
	std::vector<std::filesystem::path> m_screenshotRequests;
	std::size_t m_screenshotsFailed{0};

	// What the frame is to a recording, from the first told of on, and the last kept that was read
	// back.
	std::optional<FrameSample> m_sample;
	std::unique_ptr<FrameMean> m_pMean;
	Screenshot m_recorded;

	VkFormat m_depthFormat{VK_FORMAT_UNDEFINED};
	VkFormat m_uiStencilFormat{VK_FORMAT_UNDEFINED};
	Targets m_targets;

	// The exposure value held over the scene's, and by how much; the scene's own, as the last frame had
	// it; whether this frame's light is metered for the next's; and the value the GPU last said it
	// showed.
	float m_heldExposure{0.0f};
	float m_exposureShare{0.0f};
	std::optional<Scene::ExposureComponent> m_sceneExposure;
	bool m_frameMeters{false};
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
