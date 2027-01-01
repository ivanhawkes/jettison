#include "vulkan/Renderer.h"

#include <imgui.h>
#include <imgui_impl_vulkan.h>
#include <tracy/TracyVulkan.hpp>

#include <algorithm>
#include <bit>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <format>
#include <limits>
#include <numbers>
#include <optional>
#include <ranges>
#include <span>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include <jettison/animation/Components.h>
#include <jettison/core/Assert.h>
#include <jettison/core/Bytes.h>
#include <jettison/core/Log.h>
#include <jettison/core/Sorted.h>
#include <jettison/math/Integer.h>
#include <jettison/profile/FrameEvents.h>
#include <jettison/profile/Profile.h>
#include <jettison/render/Atmosphere.h>
#include <jettison/render/Exposure.h>
#include <jettison/render/FrameData.h>
#include <jettison/render/MeshletCull.h>
#include <jettison/render/Screenshot.h>
#include <jettison/render/Temporal.h>
#include <jettison/resource/ResourceManager.h>
#include <jettison/scene/Components.h>
#include <jettison/scene/Scene.h>

#include "RenderLog.h"
#include "vulkan/Environment.h"
#include "vulkan/GpuProfiler.h"
#include "vulkan/MaterialCache.h"
#include "vulkan/ModelCache.h"
#include "vulkan/OverlayRenderer.h"
#include "vulkan/PipelineCache.h"
#include "vulkan/ProbeField.h"
#include "vulkan/ScreenRenderer.h"
#include "vulkan/ShaftGrid.h"
#include "vulkan/TextureUpload.h"
#include "vulkan/WaterTiles.h"

#include "vulkan/PassBarriers.h"

namespace Jettison::Render
{
namespace Glsl
{
using namespace glm;
#include "debug_view.glsl"
#include "soft_shadows.glsl"
#include "vertex_reads.glsl"

#include "glossy.glsl"

// GLSL's qualifier, which C++ evaluates as written anyway.
#define precise
#include "alpha_test.glsl"
#undef precise
} // namespace Glsl

static_assert(Glsl::kDebugViewShaded == static_cast<std::uint32_t>(DebugView::Shaded));
static_assert(Glsl::kDebugViewClusterHeat == static_cast<std::uint32_t>(DebugView::ClusterHeat));
static_assert(Glsl::kDebugViewShadowCascades == static_cast<std::uint32_t>(DebugView::ShadowCascades));
static_assert(Glsl::kDebugViewAmbientAccess == static_cast<std::uint32_t>(DebugView::AmbientAccess));
static_assert(Glsl::kDebugViewNormals == static_cast<std::uint32_t>(DebugView::Normals));
static_assert(Glsl::kDebugViewWrinkles == static_cast<std::uint32_t>(DebugView::Wrinkles));
static_assert(Glsl::kDebugViewLinear == static_cast<std::uint32_t>(DebugView::Linear));
static_assert(Glsl::kDebugViewRays == static_cast<std::uint32_t>(DebugView::Rays));
static_assert(Glsl::kDebugViewShadowRays == static_cast<std::uint32_t>(DebugView::ShadowRays));
static_assert(Glsl::kDebugViewMotion == static_cast<std::uint32_t>(DebugView::Motion));
static_assert(Glsl::kDebugViewSunShadow == static_cast<std::uint32_t>(DebugView::SunShadow));

namespace
{
using EntityLod = ViewState::EntityLod;

static_assert(kViewTurns == Renderer::kFramesInFlight);

constexpr VkShaderStageFlags kDrawStages = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT;
constexpr VkShaderStageFlags kMeshletStages =
    VK_SHADER_STAGE_TASK_BIT_EXT | VK_SHADER_STAGE_MESH_BIT_EXT;

// draw.glsl with WATER: water's, whose sheet its mesh's bounds are.
struct WaterPushConstants
{
	DrawPushConstants draw;
	glm::vec4 sheet{0.0f};
	float sheetTop{0.0f};
};
static_assert(offsetof(WaterPushConstants, sheet) == 16);
static_assert(offsetof(WaterPushConstants, sheetTop) == 32);

// draw.glsl with MESHLETS: a meshlet draw's, past the draw's own, which its task and mesh stages read.
struct MeshletPushConstants
{
	DrawPushConstants draw;
	VkDeviceAddress meshlets{0};
	uint32_t firstMeshlet{0};
	uint32_t meshletCount{0};
	uint32_t firstInstance{0};
	uint32_t view{0};
	VkDeviceAddress kept{0};
	VkDeviceAddress counts{0};
	uint32_t stamp{0};
	MeshletOcclusion occlusion{MeshletOcclusion::Off};
	uint32_t places{0};
	uint32_t firstRow{0};
};
static_assert(sizeof(MeshletPushConstants) == 72);
static_assert(offsetof(MeshletPushConstants, places) == 64);
static_assert(offsetof(MeshletPushConstants, stamp) == 56);
static_assert(offsetof(MeshletPushConstants, counts) == 48);
static_assert(offsetof(MeshletPushConstants, kept) == 40);
static_assert(offsetof(MeshletPushConstants, meshlets) == 16);
static_assert(offsetof(MeshletPushConstants, view) == 36);


// The most bits the meshlet check reads back a frame, 32 MiB of them; an instance past them is not
// compared (meshlets.glsl's kMeshletUnchecked). A frame of 10,000 asteroids of 2,000 meshlets, in the
// view and a cascade, is 40 million.
constexpr uint32_t kMeshletCheckMaxBits = uint32_t{1} << 28;
constexpr uint32_t kMeshletUnchecked = 0xffff'ffffu;

constexpr uint32_t kWordBits = 32;

// What a tree far off is drawn on (picture.vert).
constexpr std::string_view kPictureSquare = "picture-square";
constexpr std::size_t kPictureCorners = 4;

// Every post program's push constants, and the output's: five vec4s, which each program reads as its
// own (ssao.frag's parameters, output.frag's fade, settings, frame and sequence grade, and so on).
struct PostPushConstants
{
	glm::vec4 first{0.0f};
	glm::vec4 second{0.0f};
	glm::vec4 third{0.0f};
	glm::vec4 fourth{0.0f};
};
static_assert(sizeof(PostPushConstants) == 64);
static_assert(offsetof(PostPushConstants, first) == 0);
static_assert(offsetof(PostPushConstants, second) == 16);
static_assert(offsetof(PostPushConstants, third) == 32);
static_assert(offsetof(PostPushConstants, fourth) == 48);
constexpr std::uint32_t kPostBindings = 7;

// The first of the three of the soft shadows' in the frame's set (lighting.glsl).
constexpr std::uint32_t kSoftShadowBinding = 28;

// The share of a light by which it changes in a frame and is taken to have come on or gone out, where a
// flame's unrest is not.
constexpr float kLightJump = 0.2f;

// Where in a pixel the raster samples it, before the frame's jitter.
constexpr glm::vec2 kPixelCentre{0.5f, 0.5f};

// The share of a frame the shutter is open for where the player has motion blur in play: half, a film
// camera's.
constexpr float kPlayShutter = 0.5f;

// The bloom's level whose size lens flares are drawn at, an eighth of the frame's.
constexpr std::uint32_t kFlareLevel = 2;

// The output pass's grade tables in its set: the scene's grade blended from, the one it blends to,
// and the sequence's own.
constexpr std::uint32_t kPostGradeFromBinding = 3;
constexpr std::uint32_t kPostGradeSequenceBinding = 5;

// temporal_depths.comp's workgroup, pixels on a side.
constexpr std::uint32_t kTemporalDepthsGroup = 8;

// meter.comp's workgroup, in the pixels it covers on a side: kMeterGroup of those it reads.
constexpr std::uint32_t kMeterGroupPixels = 8 * kMeterStride;

// What of GpuExposure is read back for the frame's stats: all but the bins.
constexpr VkDeviceSize kExposureReadBytes = offsetof(GpuExposure, metered);

// The exposure's binding in the frame set, and the finished frame's that is metered (frame.glsl).
constexpr std::uint32_t kExposureBinding = 31;
constexpr std::uint32_t kFinishedFrameBinding = 32;

// The prepass's normals' binding there, which particles.comp reads.
constexpr std::uint32_t kPrepassNormalsBinding = 33;

// And its object IDs, by which a far picture knows where it is seen (picture.frag).
constexpr std::uint32_t kPrepassObjectsBinding = 34;
constexpr std::uint32_t kCanopyBinding = 35;
constexpr std::uint32_t kFarHillsBinding = 50;
constexpr std::uint32_t kStillLiftsBinding = 36;
constexpr std::uint32_t kLightLobesBinding = 37;
constexpr std::uint32_t kFieldsBinding = 38;
constexpr std::uint32_t kProbeLightBinding = 39;
constexpr std::uint32_t kProbeDistancesBinding = 40;
constexpr std::uint32_t kProbeVolumesBinding = 41;
constexpr std::uint32_t kShaftsBeforeBinding = 48;
constexpr std::uint32_t kShaftsLightBinding = 49;
constexpr std::uint32_t kDecalsBinding = 43;
constexpr std::uint32_t kDecalClustersBinding = 44;
constexpr std::uint32_t kDecalSlabsBinding = 45;

// The room in the clusters' decals for each cluster, on the mean: what does not fit is found by every
// surface of its cluster (decals.glsl). A best guess, a decal on every surface twice over.
constexpr VkDeviceSize kDecalIndicesPerCluster = 4;

// What the probe-light pass leaves the lit programs (lighting.glsl), two images.
constexpr std::uint32_t kLaidProbesBinding = 46;

// And what the laid-rays pass leaves the refractive draws that read it (water.frag), two images.
constexpr std::uint32_t kLaidRaysBinding = 51;

// How many pixels past what water covers its copy of the opaque surfaces goes, for the jitter and for a
// lake whose mesh ends short of its shore.
constexpr int kCopiedBeside = 64;

// Water's waves (WaterTiles).
constexpr std::uint32_t kWaterTilesBinding = 53;

// The instances and their motions, which the still things' pass writes by address (StillRenderer).
constexpr VkBufferUsageFlags kInstanceUsage =
    VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT;

// The start of the still things' lifts (ssao.frag's StillLifts), before one each: the first of their
// object IDs less one, or none, and the share of it that goes by the distance.
struct GpuStillLifts
{
	std::uint32_t first{std::numeric_limits<std::uint32_t>::max()};
	float aMetre{0.0f};
};
static_assert(sizeof(GpuStillLifts) == 8);

// The widest blur of a soft shadow, in pixels, in a sample of a mean that takes no history: what is
// left of the grain of its rays once that many are summed.
constexpr float kMeanShadowBlur = 1.0f;

// How many times as rough as a sharp ray is right for the glossy reflections reach (docs/rendering.md,
// "Glossy reflections").
constexpr float kGlossyReach = 2.0f;

// What each level of them spends: the pixels on a side of the square that a ray, and a texel of the
// history, is for, 1 or 2; and the blur's taps either side of a pixel, across and then down.
struct GlossyQuality
{
	int raySide;
	int blurTaps;
};
constexpr GlossyQuality kGlossyHigh{.raySide = 1, .blurTaps = 6};
constexpr GlossyQuality kGlossyOn{.raySide = 2, .blurTaps = 3};


GlossyQuality GlossyQualityOf(GlossyReflections level)
{
	return level == GlossyReflections::High ? kGlossyHigh : kGlossyOn;
}


// The models whose own materials a frame remembers placing, by address: a frame's draws share a few.
constexpr std::size_t kPlacedModels = 64;


std::size_t PlacedSlot(const Model *pModel)
{
	return (std::bit_cast<std::uintptr_t>(pModel) / alignof(Model)) % kPlacedModels;
}

// Bytes in a MiB, for the geometry budget's messages.

// particles.comp's and particles_sort.comp's push constants: which of the frame's emitters a
// dispatch steps or sorts, and for a sort, which of its passes (Render::ParticleSortPass).
struct ParticlePushConstants
{
	uint32_t emitter{0};
	ParticleSortKind kind{ParticleSortKind::Blocks};
	uint32_t width{0};
	uint32_t stride{0};
};


// Whether a field reaches an emitter's particles, or they leave others in another's slots.
bool Pushed(const EmitterDraw &emitter)
{
	return emitter.gpu.pushed.y != 0u || emitter.gpu.pushed.z != 0u;
}


// Whether an emitter's particles do anything where they meet a surface.
bool Lands(const EmitterDraw &emitter)
{
	return emitter.gpu.layering.w != static_cast<float>(Scene::ParticleLanding::Pass);
}


// The order of a swapchain format's bytes, for one a screenshot can be written from: the 8-bit four
// channel formats, sRGB-encoded or not (the output pass encodes for a UNORM one).
std::optional<PixelOrder> ScreenshotOrder(VkFormat format)
{
	switch (format)
	{
		case VK_FORMAT_B8G8R8A8_SRGB:
		case VK_FORMAT_B8G8R8A8_UNORM: return PixelOrder::Bgra;
		case VK_FORMAT_R8G8B8A8_SRGB:
		case VK_FORMAT_R8G8B8A8_UNORM:
		case VK_FORMAT_A8B8G8R8_SRGB_PACK32:
		case VK_FORMAT_A8B8G8R8_UNORM_PACK32: return PixelOrder::Rgba;
		default: return std::nullopt;
	}
}

// Room for this many lights before the first frame that has more grows the list.
constexpr VkDeviceSize kInitialLights = 16;
constexpr VkDeviceSize kInitialDecals = 16;

// And for this many material parameters, which are vec4s.
constexpr VkDeviceSize kInitialMaterialParameters = 64;

// And for this many instances, the view's and the cascades' together.
constexpr VkDeviceSize kInitialInstances = 256;

// The still things' runs a worker takes at a time, each some half a microsecond's work.
constexpr std::size_t kRunsAChunk = 64;

// What the sky draws the sun as when the scene does not say how large it is: the Sun from 1 AU.
constexpr double kDefaultSunAngularRadius = 0.004652;

// How many times its model's radius a skinned draw may reach in a pose, as far as what the close map is
// drawn for goes: a limb held out leaves the bounds, and not by as much again.
constexpr double kPosedReach = 2.0;

// The shadow pass's slope-scaled depth bias, in the depth one texel's slope covers: negative, since
// the maps are reversed and away from the sun is towards 0. With the lighting include's normal offset
// it keeps a lit surface from shadowing itself.
constexpr float kShadowSlopeBias = -2.0f;

// How many pixels' breadth a ray towards the sun starts off the surface it is traced for, beside what
// its model's levels stray: enough for a draw traced by the very triangles it is drawn by. And, where
// draws go by meshlets, how many times the selection's threshold: a cut is out by the threshold as the
// simplifier reckons it, and the test content's levels were measured to stray two or three times that.
constexpr float kRayLiftPixels = 1.0f;
constexpr float kCutStrayPerError = 3.0f;

// How far a stand-in may be from what it stands for, in pixels where it is seen, as the two change
// places (Scene::StandInComponent): a far model's error is about one there.
constexpr double kStandInStrayPixels = 2.0;


float CutLiftPixels(float lodThreshold)
{
	return kRayLiftPixels + kCutStrayPerError * lodThreshold;
}

// What was just copied made available to the host, which reads it once the slot's fence is waited on;
// the fence alone makes device writes visible to the device, not to the host's reads.
void RecordHostRead(VkCommandBuffer commandBuffer)
{
	VkMemoryBarrier2 toHost{};
	toHost.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER_2;
	toHost.srcStageMask = VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT;
	toHost.srcAccessMask = VK_ACCESS_2_TRANSFER_WRITE_BIT;
	toHost.dstStageMask = VK_PIPELINE_STAGE_2_HOST_BIT;
	toHost.dstAccessMask = VK_ACCESS_2_HOST_READ_BIT;
	VkDependencyInfo dependency{};
	dependency.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO;
	dependency.memoryBarrierCount = 1;
	dependency.pMemoryBarriers = &toHost;
	vkCmdPipelineBarrier2(commandBuffer, &dependency);
}


// The scene's sun as the camera sees it: the direction towards it, its colour and illuminance, and its
// angular radius. The scene loader allows one sun.
struct SunView
{
	bool present{false};
	glm::dvec3 direction{0.0};
	glm::vec3 color{0.0f};
	float lux{0.0f};
	double angularRadius{0.0};
};


SunView FindSun(const entt::registry &sceneRegistry, const glm::dvec3 &camera)
{
	for (const auto [entity, sun] : sceneRegistry.view<const Scene::SunComponent>().each())
	{
		glm::dvec3 position{0.0};
		if (const auto *worldTransform = sceneRegistry.try_get<Scene::WorldTransformComponent>(entity))
			position = glm::dvec3(worldTransform->matrix[3]);

		// The direction is taken in double precision: the sun is a hundred million kilometres
		// away, and its own offset is too large for a float to subtract from.
		const glm::dvec3 towards = position - camera;
		const double distance = glm::length(towards);
		if (distance <= 0.0)
			continue;
		const auto *placement = sceneRegistry.try_get<Scene::PlacementComponent>(entity);
		const double radius = placement != nullptr && placement->radius > 0.0
		                          ? std::asin(std::min(placement->radius / distance, 1.0))
		                          : kDefaultSunAngularRadius;
		return {true, towards / distance, sun.color, sun.lux, radius};
	}
	return {};
}


const Scene::SkyComponent *FindSky(const entt::registry &sceneRegistry)
{
	// The scene loader allows one.
	const auto view = sceneRegistry.view<const Scene::SkyComponent>();
	return view.empty() ? nullptr : &view.get<const Scene::SkyComponent>(view.front());
}


} // namespace


Renderer::Renderer(
    std::shared_ptr<DeviceContext> pDeviceContext, std::shared_ptr<Window> pWindow,
    std::shared_ptr<Swapchain> pSwapchain, const Vfs::FileSystem &assets,
    Resource::ResourceManager &resources, Jobs::WorkerPool &workers)
    : m_pDeviceContext{std::move(pDeviceContext)}, m_pWindow{std::move(pWindow)},
      m_pSwapchain{std::move(pSwapchain)}, m_assets{assets}, m_resources{resources}, m_workers{workers}
{
}


// Out of line, where PipelineCache and MaterialCache are complete types.
Renderer::~Renderer()
{
	// The layouts its workers make pipelines with go before the cache does.
	if (m_pPipelines)
		m_pPipelines->Stop();
	if (m_pDeviceContext)
		check_vk_result(m_pDeviceContext->WaitIdle());
}


void Renderer::Init()
{
	m_depthFormat = m_pDeviceContext->Targets().depth;
	m_shadowFormat = m_pDeviceContext->Targets().shadow;
	m_uiStencilFormat = m_pDeviceContext->Paths().uiStencil;
	m_pPipelines = std::make_unique<PipelineCache>(
	    m_pDeviceContext, m_assets,
	    PipelineCache::Options{.settled = m_drawEveryFrame, .directory = m_pipelineDirectory});
	m_pMaterials = std::make_unique<MaterialCache>(
	    m_pDeviceContext, m_assets, m_resources, *m_pPipelines, kFramesInFlight);
	m_pModels = std::make_unique<ModelCache>(
	    m_pDeviceContext, m_assets, m_resources, *m_pMaterials, kFramesInFlight);
	RegisterColourLutLoader(m_resources);

	CreateLayouts();
	CreateViewSets();
	if (m_meshlets)
	{
		// picture.vert puts its four corners where they are seen, by their indices.
		Model::MeshLevel square{
		    std::vector<Vertex>(kPictureCorners),
		    std::vector<glm::vec2>(kPictureCorners),
		    {0, 1, 2, 2, 1, 3},
		    0.0f};
		m_pPictureSquare = Model::FromMeshes({std::move(square)}, glm::vec3{1.0f}, kPictureSquare);
		m_pPictureSquare->Upload(*m_pDeviceContext, std::string{kPictureSquare});
	}
	CreatePassList();
	std::vector<std::string> passNames;
	passNames.reserve(m_passes.PassCount());
	for (std::uint32_t pass = 0; pass < m_passes.PassCount(); ++pass)
		passNames.emplace_back(m_passes.PassName(pass));
	m_pProfiler =
	    std::make_unique<GpuProfiler>(m_pDeviceContext, kFramesInFlight, std::move(passNames));
	m_pProfiler->Init();
	m_pView->targets.extent = m_pSwapchain->GetExtents();
	CreateTargets();
	CreateUiStencil();
	CreateClusterBuffers();

	// Never cleared: an emitter empties its own share of it before its first births.
	m_particles = m_pDeviceContext->CreateBuffer(
	    VkDeviceSize{kParticleSlots} * sizeof(GpuParticle),
	    VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_SRC_BIT, MemoryUse::Device,
	    "particles");

	// Each sorted emitter's slots in their order, a (key, slot) pair each, where its slots are in the
	// pool; written whole by its sort each frame it is drawn, before anything reads it.
	m_particleOrder = m_pDeviceContext->CreateBuffer(
	    VkDeviceSize{kParticleSlots} * sizeof(glm::uvec2), VK_BUFFER_USAGE_STORAGE_BUFFER_BIT,
	    MemoryUse::Device, "particle-order");
	CreateShadowMap();
	CreateCanopy();
	CreateFarHills();

	// Before the frames: their sets name its atlases, and the environment's cubes and lookup table.
	m_pProbes = std::make_unique<ProbeField>(m_pDeviceContext, kFramesInFlight);
	m_pShaftPrograms = std::make_unique<ShaftPrograms>(m_pDeviceContext);
	m_pEnvironment = std::make_unique<Environment>(m_pDeviceContext, *m_pPipelines);
	m_pEnvironment->Init();
	CreateFrames();
	CreateViewFrames();

	// The output set's grades are the identity's until a scene or a sequence names one, so the set is
	// whole: the first goes to "to", the second moves it to "from" and puts a table of its own there.
	Replace(IdentityLut(kMinLutSize), "identity", false);
	Replace(IdentityLut(kMinLutSize), "identity", true);
	ReplaceSequence(IdentityLut(kMinLutSize), "identity");
	WritePostSets();

	// Before the pipelines: the lit programs' ray variants are built against its set.
	if (m_pDeviceContext->Paths().rayTracing.enabled)
		m_pRays = std::make_unique<RayScene>(
		    m_pDeviceContext, *m_pPipelines, *m_pMaterials, *m_pModels, m_frameSetLayout,
		    m_textureSetLayout, kFramesInFlight, m_workers);
	if (m_pRays)
		m_pProbes->AskFill(
		    *m_pPipelines, m_frameSetLayout, m_textureSetLayout, m_pRays->SetLayout(), m_oneStepProbes);
	CreatePipelines();
	m_pOverlayPrograms = std::make_shared<OverlayPrograms>(
	    *m_pDeviceContext, *m_pPipelines, m_pSwapchain->GetImageFormat(), m_uiStencilFormat);
	m_pOverlay = std::make_unique<OverlayRenderer>(
	    m_pDeviceContext, m_pOverlayPrograms, m_pSwapchain->EncodesSrgb(), kFramesInFlight);
	m_pOverlay->Init();
	m_pScreens = std::make_unique<ScreenRenderer>(
	    m_pDeviceContext, *m_pPipelines, *m_pMaterials, kFramesInFlight);
	CreateRenderFinishedSemaphores();

	// The passes' own pipelines, which every frame draws with, made side by side meanwhile.
	m_pPipelines->Require();
}


void Renderer::Finish()
{
	// Oldest first, from the slot the next frame would take, so the last timing is the last frame's.
	check_vk_result(m_pDeviceContext->WaitIdle());
	for (std::uint32_t offset = 0; offset < kFramesInFlight; ++offset)
		ReadSlot((m_currentFrame + offset) % kFramesInFlight);
	for (const ScreenshotRequest &request : std::exchange(m_screenshotRequests, {}))
	{
		Core::Log(
		    Core::Severity::Error, kRender, "screenshot {}: no frame was drawn after it was asked for",
		    request.path.string());
		++m_screenshotsFailed;
	}
}


void Renderer::ReadSlot(std::uint32_t slot)
{
	FrameData &frame = m_frames[slot];

	// The first view is drawn every frame, so its turns are the slots.
	ViewFrame &seen = m_view.frames[slot];
	m_pProfiler->Collect(slot);
	if (seen.checkPending)
		CheckClusters(seen);
	if (std::exchange(seen.exposurePending, false))
	{
		std::array<float, kExposureReadBytes / sizeof(float)> read{};
		m_pDeviceContext->ReadBuffer(seen.exposureReadback, read.data(), kExposureReadBytes);
		m_exposureShown = read[offsetof(GpuExposure, value) / sizeof(float)];
	}
	if (seen.meshletCheckPending)
		CheckMeshlets(seen);
	if (seen.meshletCountsPending)
	{
		seen.meshletCountsPending = false;
		m_pDeviceContext->ReadBuffer(
		    seen.meshletCounts, m_meshletCounts.data(), sizeof(m_meshletCounts));
		if (m_checkMeshlets)
			m_meshletChecks.hidden += m_meshletCounts.back();
	}
	if (m_pRays)
		m_pRays->ReadCheck(slot);
	ReadDebris(frame);
	ReadCosts(frame);
	if (std::exchange(frame.screenshotPending, false) && !frame.screenshotRequests.empty())
		SaveScreenshot(frame);
}


void Renderer::SetRipples(const Ripples &ripples)
{
	m_pMaterials->SetRipples(ripples);
}


Ripples Renderer::GetRipples() const
{
	return m_pMaterials->GetRipples();
}


void Renderer::SetSwell(const SwellScale &swell)
{
	m_pMaterials->SetSwell(swell);
}


SwellScale Renderer::GetSwell() const
{
	return m_pMaterials->GetSwell();
}


void Renderer::SetTextureBudget(std::uint64_t bytes)
{
	m_textureBudget = bytes;
	if (m_pMaterials)
		m_pMaterials->SetTextureBudget(bytes);
}


void Renderer::SetPaths(const RenderPaths &wanted)
{
	const RenderPaths &made = m_pDeviceContext->Paths();
	for (PathState RenderPaths::*const path :
	     {&RenderPaths::rayTracing, &RenderPaths::rayShadows, &RenderPaths::rayOcclusion,
	      &RenderPaths::rayReflections, &RenderPaths::softShadows, &RenderPaths::glossyReflections})
		if ((made.*path).enabled)
			m_paths.*path = wanted.*path;

	// The last frame's reflections are of the other level's size: they are no history of this one's.
	if (m_paths.glossyLevel != wanted.glossyLevel)
		m_pView->frameGlossy = false;
	m_paths.glossyLevel = wanted.glossyLevel;
}


std::uint32_t Renderer::DrawPushBytes() const
{
	return m_meshlets ? sizeof(MeshletPushConstants) : sizeof(WaterPushConstants);
}


void Renderer::CreateLayouts()
{
	const VkDevice device = m_pDeviceContext->GetLogicalDevice();
	const auto createSetLayout = [&](std::span<const VkDescriptorSetLayoutBinding> bindings,
	                                 const char *name, const void *pNext = nullptr,
	                                 VkDescriptorSetLayoutCreateFlags flags = 0)
	{
		VkDescriptorSetLayoutCreateInfo info{};
		info.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
		info.pNext = pNext;
		info.flags = flags;
		info.bindingCount = static_cast<uint32_t>(bindings.size());
		info.pBindings = bindings.data();
		VkDescriptorSetLayout layout = VK_NULL_HANDLE;
		if (vkCreateDescriptorSetLayout(device, &info, nullptr, &layout) != VK_SUCCESS)
			throw std::runtime_error(std::string{"failed to create descriptor set layout "} + name);
		m_pDeviceContext->SetDebugName(layout, name);
		return Owned<VkDescriptorSetLayout>{device, layout};
	};

	// assets/shaders/include/frame.glsl, the environment's bindings in lighting.glsl and
	// light_reach.glsl, the cluster grid's, which the cluster programs write and lighting.glsl reads,
	// the sun's shadow map, the instances mesh_vertex.glsl reads, and the particle pool and the frame's
	// emitters, which particles.comp steps and the particle program draws; the frame's outlines, which
	// the outline passes read, and the ambient access, which lighting.glsl reads; the copy of the
	// opaque surfaces the refractive draws read (mesh.frag); and the sorted emitters' order, which
	// particles_sort.comp writes, and the copied depth, which particle_soft fades by; and the
	// prepass's depth, which depth_pyramid.comp and particles.comp read.
	constexpr VkShaderStageFlags kFragmentCompute =
	    VK_SHADER_STAGE_FRAGMENT_BIT | VK_SHADER_STAGE_COMPUTE_BIT;
	constexpr VkShaderStageFlags kVertexCompute =
	    VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_COMPUTE_BIT;

	// What light comes by, which a puff's vertices read too (puff_light.glsl).
	constexpr VkShaderStageFlags kLit = VK_SHADER_STAGE_VERTEX_BIT | kFragmentCompute;

	// The meshlet stages read the frame, the material blocks and the instances as the vertex stage
	// does, where the path is on: a layout may not name a stage the device was made without.
	m_meshlets = m_pDeviceContext->Paths().meshlets.enabled;
	const VkShaderStageFlags meshletStages = m_meshlets ? kMeshletStages : 0;
	m_drawStages = kDrawStages | meshletStages;
	m_rayShadows = m_pDeviceContext->Paths().rayShadows.enabled;
	m_rayOcclusion = m_pDeviceContext->Paths().rayOcclusion.enabled;
	m_rayReflections = m_pDeviceContext->Paths().rayReflections.enabled;
	m_softShadows = m_pDeviceContext->Paths().softShadows.enabled;
	m_glossyReflections = m_pDeviceContext->Paths().glossyReflections.enabled;
	m_paths = m_pDeviceContext->Paths();
	std::vector<VkDescriptorSetLayoutBinding> frameBindings{
	    {0, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 1, m_drawStages | VK_SHADER_STAGE_COMPUTE_BIT, nullptr},
	    {1, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, kFragmentCompute, nullptr},
	    {2, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, kLit, nullptr},
	    {3, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, m_drawStages | VK_SHADER_STAGE_COMPUTE_BIT, nullptr},
	    {4, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, kFragmentCompute, nullptr},
	    {5, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, kLit, nullptr},
	    {6, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, kFragmentCompute, nullptr},
	    {7, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr},
	    {8, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, kLit, nullptr},
	    {9, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, kLit, nullptr},
	    {10, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, kDrawStages | VK_SHADER_STAGE_COMPUTE_BIT,
	     nullptr},
	    {11, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, m_drawStages, nullptr},
	    {12, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, kDrawStages, nullptr},
	    {13, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, kVertexCompute, nullptr},
	    {14, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, kVertexCompute | VK_SHADER_STAGE_FRAGMENT_BIT,
	     nullptr},
	    {15, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr},
	    {16, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr},
	    {17, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, kVertexCompute, nullptr},
	    {18, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr},
	    {19, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, kFragmentCompute, nullptr},
	    {20, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr},
	    {21, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, kVertexCompute, nullptr},
	    {22, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr},
	    {23, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr},
	};

	// Temporal anti-aliasing's (motion.glsl): the instances' and the vertices' last frame, where the
	// frame's surfaces were then, and the prepass's motion that says so.
	frameBindings.push_back({24, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, m_drawStages, nullptr});
	frameBindings.push_back(
	    {25, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_VERTEX_BIT, nullptr});
	frameBindings.push_back({26, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, kFragmentCompute, nullptr});
	frameBindings.push_back(
	    {27, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr});
	// The soft shadows' masks, the sun's and a lamp's, and which lamp, which every program that traces
	// declares (lighting.glsl).
	if (m_rayShadows)
		for (std::uint32_t binding = kSoftShadowBinding; binding < kSoftShadowBinding + 3; ++binding)
			frameBindings.push_back(
			    {binding, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT,
			     nullptr});
	frameBindings.push_back(
	    {kExposureBinding, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, kFragmentCompute, nullptr});
	frameBindings.push_back(
	    {kFinishedFrameBinding, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1,
	     VK_SHADER_STAGE_COMPUTE_BIT, nullptr});
	frameBindings.push_back(
	    {kPrepassNormalsBinding, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1,
	     VK_SHADER_STAGE_COMPUTE_BIT, nullptr});
	frameBindings.push_back(
	    {kPrepassObjectsBinding, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1,
	     VK_SHADER_STAGE_FRAGMENT_BIT, nullptr});
	// By the vertex stage too, for what is lit from its vertices (light_reach.glsl).
	frameBindings.push_back(
	    {kCanopyBinding, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, kLit, nullptr});
	frameBindings.push_back(
	    {kFarHillsBinding, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, kLit, nullptr});
	frameBindings.push_back(
	    {kStillLiftsBinding, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_FRAGMENT_BIT,
	     nullptr});
	frameBindings.push_back(
	    {kLightLobesBinding, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, kFragmentCompute, nullptr});
	for (const std::uint32_t binding :
	     {kProbeLightBinding, kProbeDistancesBinding, kShaftsBeforeBinding, kShaftsLightBinding})
		frameBindings.push_back({binding, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, kLit, nullptr});
	frameBindings.push_back(
	    {kProbeVolumesBinding, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, kLit, nullptr});
	for (const std::uint32_t binding : {kDecalsBinding, kDecalClustersBinding, kDecalSlabsBinding})
		frameBindings.push_back(
		    {binding, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, kFragmentCompute, nullptr});
	for (const std::uint32_t binding :
	     {kLaidProbesBinding, kLaidProbesBinding + 1, kLaidRaysBinding, kLaidRaysBinding + 1,
	      kWaterTilesBinding})
		frameBindings.push_back(
		    {binding, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT,
		     nullptr});
	frameBindings.push_back(
	    {kFieldsBinding, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr});
	m_frameSetLayout = createSetLayout(frameBindings, "frame-set-layout");

	// assets/shaders/include/material.glsl: the texture table, every material texture in one array
	// (MaterialCache), and the two samplers they are read with. Elements are written as textures
	// finish, with the set bound and a frame in flight reading others, and those no texture holds are
	// unbound.
	const std::array<VkDescriptorSetLayoutBinding, 3> textureBindings{{
	    {0, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, DeviceContext::kTextureTableSize, kLit, nullptr},
	    {1, VK_DESCRIPTOR_TYPE_SAMPLER, 1, kLit, nullptr},
	    {2, VK_DESCRIPTOR_TYPE_SAMPLER, 1, kLit, nullptr},
	}};
	const std::array<VkDescriptorBindingFlags, 3> textureFlags{
	    VK_DESCRIPTOR_BINDING_PARTIALLY_BOUND_BIT | VK_DESCRIPTOR_BINDING_UPDATE_AFTER_BIND_BIT |
	        VK_DESCRIPTOR_BINDING_UPDATE_UNUSED_WHILE_PENDING_BIT,
	    0, 0};
	VkDescriptorSetLayoutBindingFlagsCreateInfo textureFlagsInfo{};
	textureFlagsInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_BINDING_FLAGS_CREATE_INFO;
	textureFlagsInfo.bindingCount = static_cast<uint32_t>(textureFlags.size());
	textureFlagsInfo.pBindingFlags = textureFlags.data();
	m_textureSetLayout = createSetLayout(
	    textureBindings, "texture-table-layout", &textureFlagsInfo,
	    VK_DESCRIPTOR_SET_LAYOUT_CREATE_UPDATE_AFTER_BIND_POOL_BIT);

	// What a post pass reads: the frame, the depth prepass's targets, the stencil, a level of bloom.
	std::array<VkDescriptorSetLayoutBinding, kPostBindings> postBindings{};
	for (uint32_t binding = 0; binding < kPostBindings; ++binding)
		postBindings[binding] = {
		    binding, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT,
		    nullptr};
	m_postSetLayout = createSetLayout(postBindings, "post-set-layout");

	const std::array<VkDescriptorSetLayout, 2> meshSets{m_frameSetLayout, m_textureSetLayout};
	const VkPushConstantRange drawRange{m_drawStages, 0, DrawPushBytes()};
	VkPipelineLayoutCreateInfo meshInfo{};
	meshInfo.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
	meshInfo.setLayoutCount = static_cast<uint32_t>(meshSets.size());
	meshInfo.pSetLayouts = meshSets.data();
	meshInfo.pushConstantRangeCount = 1;
	meshInfo.pPushConstantRanges = &drawRange;
	VkPipelineLayout meshLayout = VK_NULL_HANDLE;
	if (vkCreatePipelineLayout(device, &meshInfo, nullptr, &meshLayout) != VK_SUCCESS)
		throw std::runtime_error("failed to create the mesh pipeline layout");
	m_meshLayout = {device, meshLayout};
	m_pDeviceContext->SetDebugName(m_meshLayout, "mesh-pipeline-layout");

	// The debug lines read the frame's view and projection, and nothing else.
	VkPipelineLayoutCreateInfo lineInfo{};
	lineInfo.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
	lineInfo.setLayoutCount = 1;
	lineInfo.pSetLayouts = m_frameSetLayout.Address();
	VkPipelineLayout lineLayout = VK_NULL_HANDLE;
	if (vkCreatePipelineLayout(device, &lineInfo, nullptr, &lineLayout) != VK_SUCCESS)
		throw std::runtime_error("failed to create the debug line pipeline layout");
	m_lineLayout = {device, lineLayout};
	m_pDeviceContext->SetDebugName(m_lineLayout, "debug-line-pipeline-layout");

	// The cluster programs read the frame set and nothing else.
	VkPipelineLayoutCreateInfo clusterInfo{};
	clusterInfo.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
	clusterInfo.setLayoutCount = 1;
	clusterInfo.pSetLayouts = m_frameSetLayout.Address();
	VkPipelineLayout clusterLayout = VK_NULL_HANDLE;
	if (vkCreatePipelineLayout(device, &clusterInfo, nullptr, &clusterLayout) != VK_SUCCESS)
		throw std::runtime_error("failed to create the cluster pipeline layout");
	m_clusterLayout = {device, clusterLayout};
	m_pDeviceContext->SetDebugName(m_clusterLayout, "cluster-pipeline-layout");

	const VkPushConstantRange particleRange{
	    VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(ParticlePushConstants)};
	VkPipelineLayoutCreateInfo particleInfo{};
	particleInfo.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
	particleInfo.setLayoutCount = 1;
	particleInfo.pSetLayouts = m_frameSetLayout.Address();
	particleInfo.pushConstantRangeCount = 1;
	particleInfo.pPushConstantRanges = &particleRange;
	VkPipelineLayout particleLayout = VK_NULL_HANDLE;
	if (vkCreatePipelineLayout(device, &particleInfo, nullptr, &particleLayout) != VK_SUCCESS)
		throw std::runtime_error("failed to create the particle pipeline layout");
	m_particleLayout = {device, particleLayout};
	m_pDeviceContext->SetDebugName(m_particleLayout, "particle-pipeline-layout");

	const VkPushConstantRange deformRange{VK_SHADER_STAGE_COMPUTE_BIT, 0, kDeformPushBytes};
	VkPipelineLayoutCreateInfo deformInfo{};
	deformInfo.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
	deformInfo.setLayoutCount = 1;
	deformInfo.pSetLayouts = m_frameSetLayout.Address();
	deformInfo.pushConstantRangeCount = 1;
	deformInfo.pPushConstantRanges = &deformRange;
	VkPipelineLayout deformLayout = VK_NULL_HANDLE;
	if (vkCreatePipelineLayout(device, &deformInfo, nullptr, &deformLayout) != VK_SUCCESS)
		throw std::runtime_error("failed to create the deform pipeline layout");
	m_deformLayout = {device, deformLayout};
	m_pDeviceContext->SetDebugName(m_deformLayout, "deform-pipeline-layout");

	const VkPushConstantRange pyramidRange{VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(std::uint32_t)};
	VkPipelineLayoutCreateInfo pyramidInfo = deformInfo;
	pyramidInfo.pPushConstantRanges = &pyramidRange;
	VkPipelineLayout pyramidLayout = VK_NULL_HANDLE;
	if (vkCreatePipelineLayout(device, &pyramidInfo, nullptr, &pyramidLayout) != VK_SUCCESS)
		throw std::runtime_error("failed to create the depth pyramid pipeline layout");
	m_pyramidPipelineLayout = {device, pyramidLayout};
	m_pDeviceContext->SetDebugName(m_pyramidPipelineLayout, "depth-pyramid-pipeline-layout");

	const std::array<VkDescriptorSetLayout, 2> postSets{m_frameSetLayout, m_postSetLayout};
	const VkPushConstantRange postRange{VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(PostPushConstants)};
	VkPipelineLayoutCreateInfo postInfo{};
	postInfo.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
	postInfo.setLayoutCount = static_cast<uint32_t>(postSets.size());
	postInfo.pSetLayouts = postSets.data();
	postInfo.pushConstantRangeCount = 1;
	postInfo.pPushConstantRanges = &postRange;
	VkPipelineLayout postLayout = VK_NULL_HANDLE;
	if (vkCreatePipelineLayout(device, &postInfo, nullptr, &postLayout) != VK_SUCCESS)
		throw std::runtime_error("failed to create the post pipeline layout");
	m_postLayout = {device, postLayout};
	m_pDeviceContext->SetDebugName(m_postLayout, "post-pipeline-layout");

	// What a view's sets take of a pool (CreateViewSets).
	const auto bindingsOf = [&](VkDescriptorType type)
	{
		return static_cast<std::uint32_t>(
		    std::ranges::count(frameBindings, type, &VkDescriptorSetLayoutBinding::descriptorType));
	};
	m_frameSetBuffers = bindingsOf(VK_DESCRIPTOR_TYPE_STORAGE_BUFFER);
	m_frameSetImages = bindingsOf(VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER);
	// The output pass reads the resolved target texel for texel.
	VkSamplerCreateInfo samplerInfo{};
	samplerInfo.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO;
	samplerInfo.magFilter = VK_FILTER_NEAREST;
	samplerInfo.minFilter = VK_FILTER_NEAREST;
	samplerInfo.addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
	samplerInfo.addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
	samplerInfo.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
	samplerInfo.mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST;
	VkSampler outputSampler = VK_NULL_HANDLE;
	if (vkCreateSampler(device, &samplerInfo, nullptr, &outputSampler) != VK_SUCCESS)
		throw std::runtime_error("failed to create the output sampler");
	m_outputSampler = {device, outputSampler};
	m_pDeviceContext->SetDebugName(m_outputSampler, "output-sampler");

	// The bloom chain's taps fall between texels, and filter four of them each.
	samplerInfo.magFilter = VK_FILTER_LINEAR;
	samplerInfo.minFilter = VK_FILTER_LINEAR;
	VkSampler linearSampler = VK_NULL_HANDLE;
	if (vkCreateSampler(device, &samplerInfo, nullptr, &linearSampler) != VK_SUCCESS)
		throw std::runtime_error("failed to create the post sampler");
	m_linearSampler = {device, linearSampler};
	m_pDeviceContext->SetDebugName(m_linearSampler, "post-linear-sampler");

	// The refractive draws read the copy of the opaque surfaces at a level by their roughness, between
	// levels as between texels.
	samplerInfo.mipmapMode = VK_SAMPLER_MIPMAP_MODE_LINEAR;
	samplerInfo.maxLod = VK_LOD_CLAMP_NONE;
	VkSampler opaqueCopySampler = VK_NULL_HANDLE;
	if (vkCreateSampler(device, &samplerInfo, nullptr, &opaqueCopySampler) != VK_SUCCESS)
		throw std::runtime_error("failed to create the opaque copy's sampler");
	m_opaqueCopySampler = {device, opaqueCopySampler};
	m_pDeviceContext->SetDebugName(m_opaqueCopySampler, "opaque-copy-sampler");
}


void Renderer::CreateViewSets()
{
	const VkDevice device = m_pDeviceContext->GetLogicalDevice();

	// One frame set for each of the view's turns, and a set for each post pass of each.
	const std::array<VkDescriptorPoolSize, 3> poolSizes{{
	    {VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, kViewTurns},
	    {VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, m_frameSetBuffers * kViewTurns},
	    {VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
	     (m_frameSetImages + kPostBindings * kPostSetCount) * kViewTurns},
	}};
	VkDescriptorPoolCreateInfo poolInfo{};
	poolInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
	poolInfo.poolSizeCount = static_cast<uint32_t>(poolSizes.size());
	poolInfo.pPoolSizes = poolSizes.data();
	poolInfo.maxSets = kViewTurns + kViewTurns * kPostSetCount;
	VkDescriptorPool descriptorPool = VK_NULL_HANDLE;
	if (vkCreateDescriptorPool(device, &poolInfo, nullptr, &descriptorPool) != VK_SUCCESS)
		throw std::runtime_error("failed to create the frame descriptor pool");
	m_pView->descriptorPool = {device, descriptorPool};
	m_pDeviceContext->SetDebugName(m_pView->descriptorPool, "frame-descriptor-pool");

	const std::array<VkDescriptorSetLayout, kPostSetCount> postLayouts = [&]
	{
		std::array<VkDescriptorSetLayout, kPostSetCount> layouts{};
		layouts.fill(m_postSetLayout);
		return layouts;
	}();
	VkDescriptorSetAllocateInfo allocInfo{};
	allocInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
	allocInfo.descriptorPool = m_pView->descriptorPool;
	allocInfo.descriptorSetCount = kPostSetCount;
	allocInfo.pSetLayouts = postLayouts.data();
	for (std::uint32_t slot = 0; slot < kViewTurns; ++slot)
	{
		if (vkAllocateDescriptorSets(device, &allocInfo, m_pView->postSets[slot].data()) != VK_SUCCESS)
			throw std::runtime_error("failed to allocate the post descriptor sets");
		for (std::uint32_t set = 0; set < kPostSetCount; ++set)
			m_pDeviceContext->SetDebugName(
			    m_pView->postSets[slot][set], std::format("post-set-{}-{}", set, slot));
	}
}


void Renderer::CreatePassList()
{
	m_shadowMapResource = m_passes.AddImage("sun-shadows");
	m_canopyResource = m_passes.AddImage("canopy");
	m_sceneColourResource = m_passes.AddImage("scene-colour");

	// The depth target's two aspects, each its own resource so each has its own layout: ambient
	// occlusion reads the depth while nothing holds the stencil, and the post passes test a
	// copy of the stencil and read one of the depth (depth-copy).
	m_depthResource = m_passes.AddImage("depth");
	m_stencilResource = m_passes.AddImage("stencil");
	m_normalsResource = m_passes.AddImage("normals");
	m_objectIdsResource = m_passes.AddImage("object-ids");
	m_motionResource = m_passes.AddImage("motion");
	m_lastDepthsResource = m_passes.AddBuffer("last-depths");
	if (m_softShadows)
	{
		m_shadowRaysResource = m_passes.AddImage("shadow-rays");
		m_shadowTilesResource = m_passes.AddImage("shadow-tiles");
		m_shadowHistoryResource = m_passes.AddImage("shadow-history");
		m_maskAcrossResource = m_passes.AddImage("shadow-mask-across");
		m_sunMaskResource = m_passes.AddImage("sun-mask");
		m_lampsResource = m_passes.AddImage("shadow-lamps");
		m_lampHistoryResource = m_passes.AddImage("lamp-shadow-history");
		m_lampMaskResource = m_passes.AddImage("lamp-mask");
	}
	if (m_glossyReflections)
	{
		m_glossyPixelsResource = m_passes.AddImage("glossy-pixels");
		m_glossyWeightsResource = m_passes.AddImage("glossy-weights");
		m_glossyRaysResource = m_passes.AddImage("glossy-rays");
		m_glossyTilesResource = m_passes.AddImage("glossy-tiles");
		m_glossyLightResource = m_passes.AddImage("glossy-light");
		m_glossySurfacesResource = m_passes.AddImage("glossy-surfaces");
	}
	m_depthCopyResource = m_passes.AddImage("depth-copy");
	m_stencilCopyResource = m_passes.AddImage("stencil-copy");
	m_accessResource = m_passes.AddImage("ambient-access");
	m_halfAccessResource = m_passes.AddImage("ambient-access-half");
	m_halfAccessBlurredResource = m_passes.AddImage("ambient-access-half-blurred");
	m_accessBlurredResource = m_passes.AddImage("ambient-access-blurred");
	m_hdrResource = m_passes.AddImage("hdr");
	m_opaqueCopyResource = m_passes.AddImage("opaque-copy");
	for (std::uint32_t level = 0; level < kBloomLevelCount; ++level)
		m_bloomResources[level] = m_passes.AddImage("bloom-" + std::to_string(level + 1));
	m_floodResources[0] = m_passes.AddImage("flood-a");
	m_floodResources[1] = m_passes.AddImage("flood-b");
	m_depthOfFieldResource = m_passes.AddImage("depth-of-field");
	m_lensCirclesResource = m_passes.AddImage("lens-circles");
	m_lensTilesResource = m_passes.AddImage("lens-tiles");
	m_sweepsResource = m_passes.AddImage("motion-sweeps");
	m_tileSweepsResource = m_passes.AddImage("motion-tile-sweeps");
	m_sweepTilesResource = m_passes.AddImage("motion-tiles");
	m_flareBrightResource = m_passes.AddImage("flare-bright");
	m_flareDiscsResource = m_passes.AddImage("flare-discs");
	m_flaresResource = m_passes.AddImage("lens-flares");
	m_swapchainResource = m_passes.AddImage("swapchain");
	m_uiStencilResource = m_passes.AddImage("ui-stencil");
	m_clusterBoundsResource = m_passes.AddBuffer("cluster-bounds");
	m_clusterGridResource = m_passes.AddBuffer("cluster-grid");
	m_exposureResource = m_passes.AddBuffer("exposure");
	m_lightIndicesResource = m_passes.AddBuffer("light-indices");
	m_decalClustersResource = m_passes.AddBuffer("decal-clusters");
	m_particlesResource = m_passes.AddBuffer("particles");
	m_particleOrderResource = m_passes.AddBuffer("particle-order");
	m_deformedResource = m_passes.AddBuffer("deformed-vertices");
	if (m_meshlets)
		m_pyramidResource = m_passes.AddBuffer("depth-pyramid");
	const bool rays = m_pDeviceContext->Paths().rayTracing.enabled;
	if (rays)
		m_structuresResource = m_passes.AddStructures("acceleration-structures");

	// The screens in the world that changed, before anything samples them. Their images come and go
	// with the screens, so the pass orders each itself (ScreenRenderer) and declares none.
	m_screensPass = m_passes.AddPass("screens", PassKind::Graphics, {});

	// The exposure the frame's light is multiplied by as it is shaded, from what the last frame's was
	// metered at (docs/rendering.md, "Exposure"), and a copy of it for the stats.
	m_exposurePass = m_passes.AddPass(
	    "exposure", PassKind::Compute, {{m_exposureResource, Usage::StorageWriteCompute}});
	m_exposureReadbackPass = m_passes.AddPass(
	    "exposure-readback", PassKind::Transfer, {{m_exposureResource, Usage::TransferRead}});

	// The leaves over each place, for what is lit under them (docs/rendering.md, "Light under trees").
	// Recorded in a frame with trees.
	m_canopyPass =
	    m_passes.AddPass("canopy", PassKind::Transfer, {{m_canopyResource, Usage::TransferWrite}});

	// The shadows of far hills (docs/rendering.md, "Shadows of far hills"), in a frame that has a new
	// map of them. The pass orders its image itself (RecordFarHills) and declares none.
	m_farHillsPass = m_passes.AddPass("far-hills", PassKind::Transfer, {});

	// Each deformed draw's vertices posed into its share of the frame's deformed vertices, before any
	// pass draws it, so every pass reads one pose.
	m_deformPass = m_passes.AddPass(
	    "deform", PassKind::Compute, {{m_deformedResource, Usage::StorageWriteCompute}});

	// Water's waves (docs/rendering.md, "Water"), in a frame that has some. The pass orders its tiles
	// itself (WaterTiles) and declares none.
	m_waterWavesPass = m_passes.AddPass("water-waves", PassKind::Compute, {});

	// The still things the GPU chooses (docs/rendering.md, "Still things chosen by the GPU"), in a
	// frame with any, before what they are traced against is built: what it writes is the frame slot's
	// own, so the pass orders it itself (StillRenderer).
	m_stillThingsPass = m_passes.AddPass("still-things", PassKind::Compute, {});

	// What rays are traced against, where the ray-tracing path is on (docs/rendering.md, "Ray
	// tracing"): the deformed draws' structures from the vertices the deform pass left, then the
	// top-level one, with a barrier of the pass's own between them. In the plan of a frame that
	// something traces in alone (m_rayPlans), so a frame that nothing does pays nothing for it.
	if (rays)
		m_structuresPass = m_passes.AddPass(
		    "acceleration-structures", PassKind::Compute,
		    {{m_deformedResource, Usage::StorageReadBuild},
		     {m_structuresResource, Usage::StructuresWrite}});

	// A part of filling the probes (docs/rendering.md, "Rooms lit by probes"), in a frame that has one,
	// before what is lit by them. Their atlases are ordered by the pass itself (ProbeField).
	if (rays)
		m_probesPass = m_passes.AddPass(
		    "probes", PassKind::Compute,
		    {{m_deformedResource, Usage::StorageReadCompute},
		     {m_canopyResource, Usage::SampledCompute},
		     {m_structuresResource, Usage::StructuresReadCompute}});

	// Every cascade, one rendering each into its own layer, cleared and then drawn into. A scene
	// without a sun only clears them, so the plan and its barriers are the same either way.
	m_shadowPass = m_passes.AddPass(
	    "sun-shadows", PassKind::Graphics,
	    {{m_shadowMapResource, Usage::DepthAttachment},
	     {m_deformedResource, Usage::StorageReadVertex}});

	// The opaque surfaces' depth, normals and object IDs, laid down every frame for the opaque pass to
	// test against for equal and for ambient occlusion and the outlines to read; and their motion, for
	// which it reads the last frame's deformed vertices: the other slot's buffer, as the last pyramid
	// below is, which the same reasoning orders.
	std::vector<PassUse> prepassUses{
	    {m_depthResource, Usage::DepthAttachment},
	    {m_normalsResource, Usage::ColorAttachment},
	    {m_objectIdsResource, Usage::ColorAttachment},
	    {m_deformedResource, Usage::StorageReadVertex},
	    {m_motionResource, Usage::ColorAttachment}};
	m_prepassPass = m_passes.AddPass("depth-prepass", PassKind::Graphics, prepassUses);

	// Occlusion culling, where the meshlet path is on (docs/rendering.md, "Occlusion culling"): the
	// farthest depths of what the prepass drew, then the prepass's late phase, which draws the meshlets
	// they do not hide and the prepass left to it. The resource is this frame's pyramid. The prepass
	// reads the last frame's too, which is another buffer and which no pass of this frame writes: the
	// barrier to the task stage after its build, a frame ago, covers every read of it since, and the
	// one before its next build waits on them (PassList's first uses).
	if (m_meshlets)
	{
		m_pyramidPass = m_passes.AddPass(
		    "depth-pyramid", PassKind::Compute,
		    {{m_depthResource, Usage::SampledCompute},
		     {m_pyramidResource, Usage::StorageWriteCompute}});
		prepassUses.push_back({m_pyramidResource, Usage::StorageReadTask});
		m_latePrepassPass =
		    m_passes.AddPass("depth-prepass-late", PassKind::Graphics, std::move(prepassUses));
	}

	// The plants on the ground (docs/rendering.md, "Plants"): the frame's stood where they are, past
	// what the pyramid hides, and then in the prepass. Each records nothing in a frame that has none.
	std::vector<PassUse> placeUses;
	if (m_meshlets)
		placeUses.push_back({m_pyramidResource, Usage::StorageReadCompute});
	m_plantPlacePass = m_passes.AddPass("plant-placement", PassKind::Compute, std::move(placeUses));
	m_plantPrepassPass = m_passes.AddPass(
	    "plant-prepass", PassKind::Graphics,
	    {{m_depthResource, Usage::DepthAttachment},
	     {m_normalsResource, Usage::ColorAttachment},
	     {m_objectIdsResource, Usage::ColorAttachment},
	     {m_motionResource, Usage::ColorAttachment}});

	// The index list's allocator is zeroed by a fill, so the assignment can reserve from it with
	// atomic adds; a fill is a transfer, and the plan orders it after the last frame's reads.
	m_clusterResetPass = m_passes.AddPass(
	    "cluster-reset", PassKind::Transfer,
	    {{m_lightIndicesResource, Usage::TransferWrite},
	     {m_decalClustersResource, Usage::TransferWrite}});

	// Recorded only when the bounds are stale; its barriers are recorded either way, and a buffer
	// keeps its contents between frames (render/PassList.h).
	m_clusterBoundsPass = m_passes.AddPass(
	    "cluster-bounds", PassKind::Compute, {{m_clusterBoundsResource, Usage::StorageWriteCompute}});
	m_clusterLightsPass = m_passes.AddPass(
	    "cluster-lights", PassKind::Compute,
	    {{m_clusterBoundsResource, Usage::StorageReadCompute},
	     {m_clusterGridResource, Usage::StorageWriteCompute},
	     {m_lightIndicesResource, Usage::StorageWriteCompute},
	     {m_decalClustersResource, Usage::StorageWriteCompute}});

	// Every emitter's slots stepped and its births made, in place: the buffer keeps its contents from
	// frame to frame, and this frame's reads wait on the last frame's draws. Then the sorted emitters
	// in view put in order, with barriers of the pass's own between its dispatches. A frame with an
	// emitter whose particles land runs the second in the first's place, which reads what the prepass
	// drew: this frame's surfaces, by this frame's camera, so nothing lands on where one was. The
	// others do not wait for it.
	std::vector<PassUse> particleUses{
	    {m_particlesResource, Usage::StorageWriteCompute},
	    {m_particleOrderResource, Usage::StorageWriteCompute}};
	m_particlePass = m_passes.AddPass("particles", PassKind::Compute, particleUses);
	particleUses.push_back({m_depthResource, Usage::SampledCompute});
	particleUses.push_back({m_normalsResource, Usage::SampledCompute});
	m_landingParticlePass =
	    m_passes.AddPass("particles-landing", PassKind::Compute, std::move(particleUses));

	// The debris over the rest of the prepass, once the particles have landed on that: before, each
	// piece would land on its own picture and not on what is beneath it. In a frame with no landing it
	// is drawn with the rest.
	m_debrisPrepassPass = m_passes.AddPass(
	    "debris-prepass", PassKind::Graphics,
	    {{m_depthResource, Usage::DepthAttachment},
	     {m_normalsResource, Usage::ColorAttachment},
	     {m_objectIdsResource, Usage::ColorAttachment},
	     {m_motionResource, Usage::ColorAttachment}});

	// The ray check, against what the prepass drew: in every ray plan of a run that has it on and in
	// none of any other's, so the object IDs' last reads are the same in each plan of one run.
	if (rays)
		m_rayCheckPass = m_passes.AddPass(
		    "ray-check", PassKind::Compute,
		    {{m_depthResource, Usage::SampledCompute},
		     {m_objectIdsResource, Usage::SampledCompute},
		     {m_structuresResource, Usage::StructuresReadCompute}});

	// The light that the scene's haze scatters (docs/rendering.md, "Light shafts"), before anything is
	// seen through it, a mirror's picture included. The grid's images are its own to order (ShaftGrid).
	std::vector<PassUse> shaftUses{
	    {m_depthResource, Usage::SampledCompute},
	    {m_shadowMapResource, Usage::SampledCompute},
	    {m_clusterGridResource, Usage::StorageReadCompute},
	    {m_lightIndicesResource, Usage::StorageReadCompute}};
	if (m_rayShadows)
		shaftUses.push_back({m_structuresResource, Usage::StructuresReadCompute});
	m_shaftsPass = m_passes.AddPass("light-shafts", PassKind::Compute, std::move(shaftUses));

	// Ambient occlusion, before the opaque pass shades: the prepass's depth and normals read, and the
	// result blurred. Recorded in a frame that has it on. By rays it reads each pixel's
	// draw too, for how far its triangles stray. Everyday it is of half the frame's size.
	std::vector<PassUse> ssaoUses{
	    {m_depthResource, Usage::SampledFragment},
	    {m_normalsResource, Usage::SampledFragment},
	    {m_canopyResource, Usage::SampledFragment},
	    {m_accessResource, Usage::ColorAttachment},
	    {m_halfAccessResource, Usage::ColorAttachment}};
	if (m_rayOcclusion)
	{
		ssaoUses.push_back({m_objectIdsResource, Usage::SampledFragment});
		ssaoUses.push_back({m_structuresResource, Usage::StructuresReadFragment});
	}
	m_ssaoPass = m_passes.AddPass("ambient-occlusion", PassKind::Graphics, std::move(ssaoUses));
	m_ssaoHalfBlurPass = m_passes.AddPass(
	    "ambient-occlusion-half-blur", PassKind::Graphics,
	    {{m_normalsResource, Usage::SampledFragment},
	     {m_halfAccessResource, Usage::SampledFragment},
	     {m_halfAccessBlurredResource, Usage::ColorAttachment}});
	m_ssaoBlurPass = m_passes.AddPass(
	    "ambient-occlusion-blur", PassKind::Graphics,
	    {{m_depthResource, Usage::SampledFragment},
	     {m_normalsResource, Usage::SampledFragment},
	     {m_accessResource, Usage::SampledFragment},
	     {m_halfAccessBlurredResource, Usage::SampledFragment},
	     {m_accessBlurredResource, Usage::ColorAttachment}});

	// The light by probes on what the opaque pass shades, at half size, into two images that the frame
	// has no use for until the opaque pass is done.
	if (rays)
		m_probeLightPass = m_passes.AddPass(
		    "probe-light", PassKind::Graphics,
		    {{m_depthResource, Usage::SampledFragment},
		     {m_normalsResource, Usage::SampledFragment},
		     {m_bloomResources[0], Usage::ColorAttachment},
		     {m_depthOfFieldResource, Usage::ColorAttachment}});

	// Soft shadows (docs/rendering.md, "Soft shadows"): the frame's rays, what has changed of them, the
	// history and its blur, the mask the opaque pass reads: the sun's, and then a lamp's, whose first
	// pass says which lamp too. The last frame's history is the other slot's, as the last frame's image
	// is (below).
	if (m_softShadows)
	{
		const auto addPasses =
		    [&](const std::string &name, PassResource history, PassResource mask, bool lamp)
		{
			// What only a lamp's passes read or write besides.
			const auto with = [lamp](std::vector<PassUse> uses, std::initializer_list<PassUse> lampUses)
			{
				if (lamp)
					uses.insert(uses.end(), lampUses);
				return uses;
			};
			const PassUse readsLamps{m_lampsResource, Usage::SampledFragment};
			SoftShadowPasses passes;
			passes.rays = m_passes.AddPass(
			    name + "-rays", PassKind::Graphics,
			    with(
			        {{m_depthResource, Usage::SampledFragment},
			         {m_normalsResource, Usage::SampledFragment},
			         {m_motionResource, Usage::SampledFragment},
			         {m_structuresResource, Usage::StructuresReadFragment},
			         {m_shadowRaysResource, Usage::ColorAttachment}},
			        {{m_objectIdsResource, Usage::SampledFragment},
			         {m_clusterGridResource, Usage::StorageReadFragment},
			         {m_lightIndicesResource, Usage::StorageReadFragment},
			         {m_lampsResource, Usage::ColorAttachment}}));
			passes.change = m_passes.AddPass(
			    name + "-change", PassKind::Graphics,
			    {{m_shadowRaysResource, Usage::SampledFragment},
			     {m_shadowTilesResource, Usage::ColorAttachment}});
			passes.history = m_passes.AddPass(
			    name + "-history", PassKind::Graphics,
			    with(
			        {{m_shadowRaysResource, Usage::SampledFragment},
			         {m_depthResource, Usage::SampledFragment},
			         {m_motionResource, Usage::SampledFragment},
			         {m_shadowTilesResource, Usage::SampledFragment},
			         {history, Usage::ColorAttachment}},
			        {readsLamps}));
			const std::vector<PassUse> blurUses = with(
			    {{history, Usage::SampledFragment},
			     {m_depthResource, Usage::SampledFragment},
			     {m_normalsResource, Usage::SampledFragment},
			     {m_shadowTilesResource, Usage::SampledFragment}},
			    {readsLamps});
			std::vector<PassUse> across = blurUses;
			across.push_back({m_maskAcrossResource, Usage::ColorAttachment});
			passes.blurAcross =
			    m_passes.AddPass(name + "-blur-across", PassKind::Graphics, std::move(across));
			std::vector<PassUse> down = blurUses;
			down.push_back({m_maskAcrossResource, Usage::SampledFragment});
			down.push_back({mask, Usage::ColorAttachment});
			passes.blur = m_passes.AddPass(name + "-blur", PassKind::Graphics, std::move(down));
			return passes;
		};
		m_sunShadowPasses = addPasses("shadow", m_shadowHistoryResource, m_sunMaskResource, false);
		m_lampShadowPasses = addPasses("lamp-shadow", m_lampHistoryResource, m_lampMaskResource, true);
	}

	// What a reflection's ray hits is shaded there, from a deformed draw's own vertices where it is
	// one's.
	const Usage deformedUse = m_rayReflections ? Usage::StorageReadGraphics : Usage::StorageReadVertex;

	// The colour is read as it is by what follows, and the depth and stencil copied after, for the
	// passes that read them with the targets themselves attached.
	std::vector<PassUse> opaqueUses{
	    {m_sceneColourResource, Usage::ColorAttachment},
	    {m_depthResource, Usage::DepthAttachment},
	    {m_stencilResource, Usage::StencilAttachment},
	    {m_objectIdsResource, Usage::SampledFragment},
	    {m_accessBlurredResource, Usage::SampledFragment},
	    {m_canopyResource, Usage::SampledFragment},
	    {m_shadowMapResource, Usage::SampledFragment},
	    {m_clusterGridResource, Usage::StorageReadFragment},
	    {m_lightIndicesResource, Usage::StorageReadFragment},
	    {m_decalClustersResource, Usage::StorageReadFragment},
	    {m_exposureResource, Usage::StorageReadFragment},
	    {m_particlesResource, Usage::StorageReadVertex},
	    {m_particleOrderResource, Usage::StorageReadVertex},
	    {m_deformedResource, deformedUse}};
	if (m_meshlets)
		opaqueUses.push_back({m_pyramidResource, Usage::StorageReadTask});
	if (m_rayShadows)
		opaqueUses.push_back({m_structuresResource, Usage::StructuresReadFragment});
	if (m_softShadows)
	{
		opaqueUses.push_back({m_sunMaskResource, Usage::SampledFragment});
		opaqueUses.push_back({m_lampMaskResource, Usage::SampledFragment});
		opaqueUses.push_back({m_lampsResource, Usage::SampledFragment});
	}
	if (m_glossyReflections)
	{
		opaqueUses.push_back({m_glossyPixelsResource, Usage::ColorAttachment});
		opaqueUses.push_back({m_glossyWeightsResource, Usage::ColorAttachment});
	}
	if (rays)
	{
		opaqueUses.push_back({m_bloomResources[0], Usage::SampledFragment});
		opaqueUses.push_back({m_depthOfFieldResource, Usage::SampledFragment});
	}
	m_opaquePass = m_passes.AddPass("opaque", PassKind::Graphics, std::move(opaqueUses));

	// Glossy reflections (docs/rendering.md, "Glossy reflections"): the rays, from what the opaque pass
	// left, what has changed of them, the history and its blur, the last of which lays them over the
	// frame, before anything else is drawn over it or reads it. The last frame's history is the other
	// slot's, as the soft shadows' is. The image the resolve writes later is lent to the blur until
	// then.
	if (m_glossyReflections)
	{
		m_glossyRaysPass = m_passes.AddPass(
		    "glossy-rays", PassKind::Graphics,
		    {{m_glossyPixelsResource, Usage::SampledFragment},
		     {m_depthResource, Usage::SampledFragment},
		     {m_structuresResource, Usage::StructuresReadFragment},
		     {m_exposureResource, Usage::StorageReadFragment},
		     {m_canopyResource, Usage::SampledFragment},
		     {m_glossyRaysResource, Usage::ColorAttachment}});
		m_glossyChangePass = m_passes.AddPass(
		    "glossy-change", PassKind::Graphics,
		    {{m_glossyRaysResource, Usage::SampledFragment},
		     {m_glossyPixelsResource, Usage::SampledFragment},
		     {m_depthResource, Usage::SampledFragment},
		     {m_motionResource, Usage::SampledFragment},
		     {m_exposureResource, Usage::StorageReadFragment},
		     {m_glossyTilesResource, Usage::ColorAttachment}});
		m_glossyHistoryPass = m_passes.AddPass(
		    "glossy-history", PassKind::Graphics,
		    {{m_glossyRaysResource, Usage::SampledFragment},
		     {m_glossyPixelsResource, Usage::SampledFragment},
		     {m_depthResource, Usage::SampledFragment},
		     {m_motionResource, Usage::SampledFragment},
		     {m_glossyTilesResource, Usage::SampledFragment},
		     {m_exposureResource, Usage::StorageReadFragment},
		     {m_glossyLightResource, Usage::ColorAttachment},
		     {m_glossySurfacesResource, Usage::ColorAttachment}});
		const std::vector<PassUse> blurUses{{m_glossyLightResource, Usage::SampledFragment},
		                                    {m_glossySurfacesResource, Usage::SampledFragment},
		                                    {m_depthResource, Usage::SampledFragment},
		                                    {m_glossyPixelsResource, Usage::SampledFragment},
		                                    {m_glossyWeightsResource, Usage::SampledFragment},
		                                    {m_glossyTilesResource, Usage::SampledFragment}};
		std::vector<PassUse> across = blurUses;
		across.push_back({m_hdrResource, Usage::ColorAttachment});
		m_glossyBlurAcrossPass =
		    m_passes.AddPass("glossy-blur-across", PassKind::Graphics, std::move(across));
		std::vector<PassUse> down = blurUses;
		down.push_back({m_hdrResource, Usage::SampledFragment});
		down.push_back({m_sceneColourResource, Usage::ColorAttachment});
		m_glossyBlurPass = m_passes.AddPass("glossy-blur", PassKind::Graphics, std::move(down));
	}
	m_depthCopyPass = m_passes.AddPass(
	    "depth-copy", PassKind::Transfer,
	    {{m_depthResource, Usage::TransferRead},
	     {m_stencilResource, Usage::TransferRead},
	     {m_depthCopyResource, Usage::TransferWrite},
	     {m_stencilCopyResource, Usage::TransferWrite}});

	// The haze over what is drawn so far (docs/rendering.md, "Haze"), before what is over it, which
	// each asks for its own.
	m_hazePass = m_passes.AddPass(
	    "haze", PassKind::Graphics,
	    {{m_depthCopyResource, Usage::SampledFragment},
	     {m_objectIdsResource, Usage::SampledFragment},
	     {m_exposureResource, Usage::StorageReadFragment},
	     {m_sceneColourResource, Usage::ColorAttachment}});

	// A frame with a refractive draw (ProgramBlend::Refractive) takes the transparent draws out of the
	// opaque pass: its colour is copied with a chain of mips for the refractive draws to read, and the
	// transparent draws are a rendering of their own over the targets it left. A frame without one
	// runs the plan these two are left out of (m_plan), so it pays nothing for them. A frame with a
	// soft emitter in view and no refractive draw runs the transparent draws' pass without the copy
	// (soft-transparent), its particles faded by the copied depth; the two are one
	// pass but for the copy, which no plan of the list may read before it is written.
	m_opaqueCopyPass = m_passes.AddPass(
	    "opaque-copy", PassKind::Transfer,
	    {{m_sceneColourResource, Usage::TransferRead}, {m_opaqueCopyResource, Usage::TransferWrite}});
	std::vector<PassUse> transparentUses{
	    {m_depthResource, Usage::DepthAttachment},
	    {m_depthCopyResource, Usage::SampledFragment},
	    {m_accessBlurredResource, Usage::SampledFragment},
	    {m_canopyResource, Usage::SampledGraphics},
	    {m_shadowMapResource, Usage::SampledGraphics},
	    {m_clusterGridResource, Usage::StorageReadGraphics},
	    {m_lightIndicesResource, Usage::StorageReadGraphics},
	    {m_decalClustersResource, Usage::StorageReadFragment},
	    {m_exposureResource, Usage::StorageReadFragment},
	    {m_particlesResource, Usage::StorageReadVertex},
	    {m_particleOrderResource, Usage::StorageReadVertex},
	    {m_deformedResource, deformedUse}};
	std::vector<PassUse> lensUses = transparentUses;
	std::vector<PassUse> laidRaysUses{transparentUses.begin() + 1, transparentUses.end()};
	lensUses.push_back({m_motionResource, Usage::ColorAttachment});
	transparentUses.push_back({m_sceneColourResource, Usage::ColorAttachment});
	transparentUses.push_back({m_stencilResource, Usage::StencilAttachment});
	if (m_rayShadows)
	{
		transparentUses.push_back({m_structuresResource, Usage::StructuresReadGraphics});
		laidRaysUses.push_back(transparentUses.back());
	}
	m_softTransparentPass = m_passes.AddPass("soft-transparent", PassKind::Graphics, transparentUses);

	// What refractive surfaces' rays meet, first, for one pixel in four, in two images that are free
	// until the frame is drawn.
	laidRaysUses.push_back({m_bloomResources[0], Usage::ColorAttachment});
	laidRaysUses.push_back({m_depthOfFieldResource, Usage::ColorAttachment});
	m_laidRaysPass = m_passes.AddPass("laid-rays", PassKind::Graphics, std::move(laidRaysUses));
	m_laidAcrossPass = m_passes.AddPass(
	    "laid-across", PassKind::Graphics,
	    {{m_bloomResources[0], Usage::SampledFragment},
	     {m_depthOfFieldResource, Usage::SampledFragment},
	     {m_lensCirclesResource, Usage::ColorAttachment},
	     {m_sweepsResource, Usage::ColorAttachment}});
	m_laidDownPass = m_passes.AddPass(
	    "laid-down", PassKind::Graphics,
	    {{m_lensCirclesResource, Usage::SampledFragment},
	     {m_sweepsResource, Usage::SampledFragment},
	     {m_bloomResources[0], Usage::ColorAttachment},
	     {m_depthOfFieldResource, Usage::ColorAttachment}});
	transparentUses.push_back({m_bloomResources[0], Usage::SampledFragment});
	transparentUses.push_back({m_depthOfFieldResource, Usage::SampledFragment});
	transparentUses.push_back({m_opaqueCopyResource, Usage::SampledFragment});
	m_transparentPass = m_passes.AddPass("transparent", PassKind::Graphics, std::move(transparentUses));

	// The outlines: the jump flood's seeds and steps, from one of its targets to the other, and then
	// the outlines over the frame, tested against the stencil. Recorded in a frame with any to draw,
	// the flood in one with a glow. Before the resolve, which smooths their edges, the IDs' one
	// sample's, with the rest.
	m_outlineSeedPass = m_passes.AddPass(
	    "outline-seeds", PassKind::Graphics,
	    {{m_objectIdsResource, Usage::SampledFragment}, {m_floodResources[0], Usage::ColorAttachment}});
	for (std::uint32_t step = 0; step < kFloodStepCount; ++step)
		m_floodPasses[step] = m_passes.AddPass(
		    "outline-flood-" + std::to_string(Post::FloodStride(static_cast<int>(step))),
		    PassKind::Graphics,
		    {{m_floodResources[step % 2], Usage::SampledFragment},
		     {m_floodResources[(step + 1) % 2], Usage::ColorAttachment}});
	m_outlinesPass = m_passes.AddPass(
	    "outlines", PassKind::Graphics,
	    {{m_floodResources[kFloodStepCount % 2], Usage::SampledFragment},
	     {m_objectIdsResource, Usage::SampledFragment},
	     {m_stencilCopyResource, Usage::StencilRead},
	     {m_sceneColourResource, Usage::ColorAttachment}});

	// Temporal anti-aliasing: where each surface was last frame, and then the frame out of this one's
	// samples and the last one's image. That image is the other slot's, which no pass of this frame
	// writes: the last frame's own barriers left it to the fragment stage, and those of the next that
	// writes it wait on every read of it since (PassList's first uses).
	m_temporalClearPass = m_passes.AddPass(
	    "temporal-clear", PassKind::Transfer, {{m_lastDepthsResource, Usage::TransferWrite}});
	m_temporalDepthsPass = m_passes.AddPass(
	    "temporal-depths", PassKind::Compute,
	    {{m_depthResource, Usage::SampledCompute},
	     {m_motionResource, Usage::SampledCompute},
	     {m_lastDepthsResource, Usage::StorageWriteCompute}});

	// What is over a surface, a strand of hair or an outline, moves as itself and not as what is
	// behind it: after the pass above, which has the surfaces' own movement by their depths.
	m_overlaidMotionPass = m_passes.AddPass(
	    "overlaid-motion", PassKind::Graphics,
	    {{m_depthResource, Usage::DepthAttachment}, {m_motionResource, Usage::ColorAttachment}});
	m_outlineMotionPass = m_passes.AddPass(
	    "outline-motion", PassKind::Graphics,
	    {{m_floodResources[kFloodStepCount % 2], Usage::SampledFragment},
	     {m_objectIdsResource, Usage::SampledFragment},
	     {m_stencilCopyResource, Usage::StencilRead},
	     {m_motionResource, Usage::ColorAttachment}});
	m_temporalPass = m_passes.AddPass(
	    "temporal-resolve", PassKind::Graphics,
	    {{m_sceneColourResource, Usage::SampledFragment},
	     {m_depthResource, Usage::SampledFragment},
	     {m_motionResource, Usage::SampledFragment},
	     {m_lastDepthsResource, Usage::StorageReadFragment},
	     {m_exposureResource, Usage::StorageReadFragment},
	     {m_hdrResource, Usage::ColorAttachment}});

	// How far each surface sweeps while a shutter is open, for motion blur, before the motion is drawn
	// over. Recorded in a frame with one.
	m_sweepsPass = m_passes.AddPass(
	    "motion-sweeps", PassKind::Graphics,
	    {{m_motionResource, Usage::SampledFragment},
	     {m_depthCopyResource, Usage::SampledFragment},
	     {m_sweepsResource, Usage::ColorAttachment}});
	m_tileSweepsPass = m_passes.AddPass(
	    "motion-tile-sweeps", PassKind::Graphics,
	    {{m_sweepsResource, Usage::SampledFragment}, {m_tileSweepsResource, Usage::ColorAttachment}});
	m_sweepTilesPass = m_passes.AddPass(
	    "motion-tiles", PassKind::Graphics,
	    {{m_tileSweepsResource, Usage::SampledFragment},
	     {m_sweepTilesResource, Usage::ColorAttachment}});

	// What depth of field counts what is transparent by, drawn over the motion, which is done with.
	// Recorded in a frame a sequence shows a lens in.
	m_lensLayersPass = m_passes.AddPass("lens-layers", PassKind::Graphics, std::move(lensUses));

	// The particles that are light alone, over a copy of the frame the resolve made: the next frame's
	// history is without them, so what they pass over keeps its own. The copy is made where the scene
	// was drawn, which nothing reads after the resolve, and the passes after read it in the frame's
	// place (PresentFrom). Recorded in a frame with any, and the copy in one with a lens, whose blur is
	// laid over it.
	m_lightCopyPass = m_passes.AddPass(
	    "particle-light-copy", PassKind::Transfer,
	    {{m_hdrResource, Usage::TransferRead}, {m_sceneColourResource, Usage::TransferWrite}});
	m_particleLightPass = m_passes.AddPass(
	    "particle-light", PassKind::Graphics,
	    {{m_sceneColourResource, Usage::ColorAttachment},
	     {m_depthResource, Usage::DepthAttachment},
	     {m_stencilResource, Usage::StencilAttachment},
	     {m_depthCopyResource, Usage::SampledFragment},
	     {m_particlesResource, Usage::StorageReadVertex},
	     {m_particleOrderResource, Usage::StorageReadVertex},
	     {m_canopyResource, Usage::SampledFragment},
	     {m_exposureResource, Usage::StorageReadFragment}});

	// The finished frame metered for the next one's exposure. Recorded where the scene's adapts.
	m_meterPass = m_passes.AddPass(
	    "exposure-meter", PassKind::Compute,
	    {{m_hdrResource, Usage::SampledCompute}, {m_exposureResource, Usage::StorageWriteCompute}});

	// And in the first frame of a shot what it is shown at, by its own light.
	m_exposureCutPass = m_passes.AddPass(
	    "exposure-cut", PassKind::Compute, {{m_exposureResource, Usage::StorageWriteCompute}});
	const auto readsFrame = [&](std::vector<PassUse> uses)
	{
		uses.push_back({m_sceneColourResource, Usage::SampledFragment});
		return uses;
	};

	// The debug view of the rays, over the frame it takes the place of. Recorded where it is shown.
	if (rays)
		m_raysViewPass = m_passes.AddPass(
		    "rays-view", PassKind::Graphics,
		    {{m_hdrResource, Usage::ColorAttachment},
		     {m_deformedResource, Usage::StorageReadFragment},
		     {m_structuresResource, Usage::StructuresReadFragment}});

	// The views of cost, drawn over the frame likewise; and the debug lines over those and the two that
	// show something of the whole frame.
	m_costPass = m_passes.AddPass(
	    "view-of-cost", PassKind::Graphics,
	    {{m_hdrResource, Usage::ColorAttachment},
	     {m_deformedResource, Usage::StorageReadVertex},
	     {m_depthResource, Usage::DepthAttachment},
	     {m_stencilResource, Usage::StencilAttachment}});

	// A cinematic's depth of field: the finished frame gathered at half its size over each pixel's
	// circle of confusion, from its depth, and laid over the copy of it before bloom is taken. The near
	// field is gathered apart, by how far it reaches into each tile, into bloom's first level, which
	// bloom has not drawn yet. Recorded in a frame a sequence shows one in.
	m_depthOfFieldCirclesPass = m_passes.AddPass(
	    "depth-of-field-circles", PassKind::Graphics,
	    readsFrame(
	        {{m_hdrResource, Usage::SampledFragment},
	         {m_depthCopyResource, Usage::SampledFragment},
	         {m_motionResource, Usage::SampledFragment},
	         {m_lensCirclesResource, Usage::ColorAttachment}}));
	m_depthOfFieldTilesPass = m_passes.AddPass(
	    "depth-of-field-tiles", PassKind::Graphics,
	    {{m_lensCirclesResource, Usage::SampledFragment},
	     {m_lensTilesResource, Usage::ColorAttachment}});
	m_depthOfFieldPass = m_passes.AddPass(
	    "depth-of-field", PassKind::Graphics,
	    {{m_lensCirclesResource, Usage::SampledFragment},
	     {m_lensTilesResource, Usage::SampledFragment},
	     {m_depthOfFieldResource, Usage::ColorAttachment},
	     {m_bloomResources[0], Usage::ColorAttachment}});
	m_depthOfFieldMixPass = m_passes.AddPass(
	    "depth-of-field-mix", PassKind::Graphics,
	    {{m_depthOfFieldResource, Usage::SampledFragment},
	     {m_bloomResources[0], Usage::SampledFragment},
	     {m_lensCirclesResource, Usage::SampledFragment},
	     {m_lensTilesResource, Usage::SampledFragment},
	     {m_depthCopyResource, Usage::SampledFragment},
	     {m_motionResource, Usage::SampledFragment},
	     {m_stencilCopyResource, Usage::StencilRead},
	     {m_sceneColourResource, Usage::ColorAttachment}});

	// Motion blur, over the frame depth of field has made, into the images that is then done with.
	m_motionBlurPass = m_passes.AddPass(
	    "motion-blur", PassKind::Graphics,
	    readsFrame(
	        {{m_hdrResource, Usage::SampledFragment},
	         {m_sweepsResource, Usage::SampledFragment},
	         {m_sweepTilesResource, Usage::SampledFragment},
	         {m_depthOfFieldResource, Usage::ColorAttachment},
	         {m_bloomResources[0], Usage::ColorAttachment}}));
	m_motionBlurMixPass = m_passes.AddPass(
	    "motion-blur-mix", PassKind::Graphics,
	    {{m_depthOfFieldResource, Usage::SampledFragment},
	     {m_bloomResources[0], Usage::SampledFragment},
	     {m_sweepsResource, Usage::SampledFragment},
	     {m_sweepTilesResource, Usage::SampledFragment},
	     {m_depthCopyResource, Usage::SampledFragment},
	     {m_stencilCopyResource, Usage::StencilRead},
	     {m_sceneColourResource, Usage::ColorAttachment}});

	// Bloom: down the chain from the frame, then back up it, each level adding the one below. Each
	// step is a pass of its own, so the plan orders a level's reads after its writes; recorded in a
	// frame with bloom on.
	for (std::uint32_t level = 0; level < kBloomLevelCount; ++level)
		m_bloomDownPasses[level] = m_passes.AddPass(
		    "bloom-down-" + std::to_string(level + 1), PassKind::Graphics,
		    level == 0 ? readsFrame(
		                     {{m_hdrResource, Usage::SampledFragment},
		                      {m_bloomResources[0], Usage::ColorAttachment}})
		               : std::vector<PassUse>{
		                     {m_bloomResources[level - 1], Usage::SampledFragment},
		                     {m_bloomResources[level], Usage::ColorAttachment}});
	for (std::uint32_t level = kBloomLevelCount - 1; level-- > 0;)
		m_bloomUpPasses[level] = m_passes.AddPass(
		    "bloom-up-" + std::to_string(level + 1), PassKind::Graphics,
		    {{m_bloomResources[level + 1], Usage::SampledFragment},
		     {m_bloomResources[level], Usage::ColorAttachment}});

	// Lens flares, from the frame, added to what bloom has spread, which the output pass lays over the
	// frame but where post-processing leaves it alone. Recorded in a frame whose lens has them.
	m_flareBrightPass = m_passes.AddPass(
	    "flare-bright", PassKind::Graphics,
	    readsFrame(
	        {{m_hdrResource, Usage::SampledFragment},
	         {m_exposureResource, Usage::StorageReadFragment},
	         {m_flareBrightResource, Usage::ColorAttachment}}));
	m_flareDiscsPass = m_passes.AddPass(
	    "flare-discs", PassKind::Graphics,
	    {{m_flareBrightResource, Usage::SampledFragment},
	     {m_flareDiscsResource, Usage::ColorAttachment}});
	m_lensFlaresPass = m_passes.AddPass(
	    "lens-flares", PassKind::Graphics,
	    {{m_flareBrightResource, Usage::SampledFragment},
	     {m_flareDiscsResource, Usage::SampledFragment},
	     {m_flaresResource, Usage::ColorAttachment}});
	m_flaresUpPass = m_passes.AddPass(
	    "lens-flares-up", PassKind::Graphics,
	    {{m_flaresResource, Usage::SampledFragment}, {m_bloomResources[0], Usage::ColorAttachment}});

	// The other views, each with a plan of its own (m_viewPlans), with every pass of this one before it
	// done and none after it begun: RecordViews orders that itself. And the last pass of theirs, their
	// finished frame onto a screen, whose image ScreenRenderer orders.
	m_viewsPass = m_passes.AddPass("views", PassKind::Graphics, {});
	m_viewOutputPass = m_passes.AddPass(
	    "view-output", PassKind::Graphics,
	    readsFrame(
	        {{m_hdrResource, Usage::SampledFragment},
	         {m_bloomResources[0], Usage::SampledFragment},
	         {m_stencilCopyResource, Usage::StencilRead},
	         {m_exposureResource, Usage::StorageReadFragment}}));
	m_outputPass = m_passes.AddPass(
	    "output", PassKind::Graphics,
	    readsFrame(
	        {{m_hdrResource, Usage::SampledFragment},
	         {m_bloomResources[0], Usage::SampledFragment},
	         {m_stencilCopyResource, Usage::StencilRead},
	         {m_exposureResource, Usage::StorageReadFragment},
	         {m_swapchainResource, Usage::ColorAttachment},
	         {m_uiStencilResource, Usage::StencilAttachment}}));

	// Where the debris is, for the CPU to draw it by once this frame is done.
	m_debrisReadbackPass = m_passes.AddPass(
	    "debris-readback", PassKind::Transfer, {{m_particlesResource, Usage::TransferRead}});

	// The cluster check's copy. It is in every frame's plan, checked or not, and records its copies
	// only when the check is on: the plan the gate's synchronization validation runs is then the
	// plan every run has, and the barriers it costs an unchecked frame wait on work that is done.
	m_clusterReadbackPass = m_passes.AddPass(
	    "cluster-readback", PassKind::Transfer,
	    {{m_clusterGridResource, Usage::TransferRead}, {m_lightIndicesResource, Usage::TransferRead}});

	// A screenshot's copy of what the output pass wrote, before the image is presented. In every
	// frame's plan, as the cluster check's is, and recorded only in a frame asked for one.
	if (m_pSwapchain->CanReadBack())
		m_screenshotPass = m_passes.AddPass(
		    "screenshot", PassKind::Transfer, {{m_swapchainResource, Usage::TransferRead}});

	// Offscreen the image is read back, if at all, and never presented.
	m_passes.Export(
	    m_swapchainResource, m_pSwapchain->IsOffscreen() ? Usage::TransferRead : Usage::Present);
	CompilePlans();
}


void Renderer::CompilePlans()
{
	const bool rays = m_pDeviceContext->Paths().rayTracing.enabled;
	const auto compile = [&](std::span<const std::uint32_t> withoutRays)
	{
		const auto plans = [&](std::vector<std::uint32_t> otherParticles)
		{
			const auto plan = [&](std::vector<std::uint32_t> without)
			{
				without.insert(without.end(), otherParticles.begin(), otherParticles.end());
				without.push_back(m_viewOutputPass);
				if (!m_costsPlanned)
					without.push_back(m_costPass);
				without.insert(without.end(), withoutRays.begin(), withoutRays.end());
				return m_passes.Compile(without);
			};
			return Plans{
			    plan(
			        {m_hazePass, m_shaftsPass, m_opaqueCopyPass, m_laidRaysPass, m_laidAcrossPass,
			         m_laidDownPass, m_softTransparentPass, m_transparentPass}),
			    plan(
			        {m_opaqueCopyPass, m_laidRaysPass, m_laidAcrossPass, m_laidDownPass,
			         m_transparentPass}),
			    plan({m_softTransparentPass})};
		};
		return std::array{plans({m_landingParticlePass, m_debrisPrepassPass}), plans({m_particlePass})};
	};
	m_sharedPasses = {
	    m_screensPass,        m_exposureReadbackPass, m_canopyPass,     m_farHillsPass,
	    m_deformPass,         m_structuresPass,       m_probesPass,     m_landingParticlePass,
	    m_rayCheckPass,       m_raysViewPass,         m_costPass,       m_viewsPass,
	    m_outputPass,         m_clusterReadbackPass,  m_screenshotPass, m_debrisPrepassPass,
	    m_debrisReadbackPass, m_waterWavesPass};
	std::erase(m_sharedPasses, kNoPass);
	const auto viewPlan = [&](std::initializer_list<std::uint32_t> without)
	{ return m_passes.Compile(std::vector<std::uint32_t>{without}, m_sharedPasses); };
	m_viewPlans = {
	    viewPlan(
	        {m_hazePass, m_shaftsPass, m_opaqueCopyPass, m_laidRaysPass, m_laidAcrossPass,
	         m_laidDownPass, m_softTransparentPass, m_transparentPass}),
	    viewPlan(
	        {m_opaqueCopyPass, m_laidRaysPass, m_laidAcrossPass, m_laidDownPass, m_transparentPass}),
	    viewPlan({m_softTransparentPass})};
	if (!rays)
	{
		m_plans = compile({});
		return;
	}
	m_rayPlans = m_checkRays ? compile({}) : compile(std::array{m_rayCheckPass});

	// Where the lit passes or ambient occlusion may trace they read the structures in every plan, so
	// each has the pass that builds them, which records nothing in a frame that nothing traces in.
	m_plans = m_rayShadows || m_rayOcclusion
	              ? m_rayPlans
	              : compile(std::array{m_structuresPass, m_probesPass, m_rayCheckPass, m_raysViewPass});
}


void Renderer::CreateTargets()
{
	const VkExtent2D extent = m_pView->targets.extent;
	const auto target =
	    [&](VkExtent2D size, VkFormat format, VkImageUsageFlags usage, const std::string &name)
	{
		Target made;
		made.image = m_pDeviceContext->CreateImage(
		    size.width, size.height, 1, format, VK_IMAGE_TILING_OPTIMAL, usage, name);
		made.view =
		    m_pDeviceContext->CreateImageView(made.image.handle, format, VK_IMAGE_ASPECT_COLOR_BIT, 1);
		m_pDeviceContext->SetDebugName(made.view, name + "-view");
		return made;
	};
	constexpr VkImageUsageFlags kRenderedAndRead =
	    VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;

	// Each frame in flight's depth pyramid. What the last frame's held is gone with it, so the next
	// frame's early phase draws every meshlet.
	m_pView->lastPyramid.reset();
	m_pView->held.reset();
	if (m_meshlets)
	{
		m_pView->pyramidLevels = MakePyramidLayout({extent.width, extent.height});
		for (ViewFrame &frame : m_pView->frames)
		{
			frame.pyramid = {};
			frame.pyramid = m_pDeviceContext->CreateBuffer(
			    VkDeviceSize{m_pView->pyramidLevels.texels} * sizeof(float),
			    VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT,
			    MemoryUse::Device, "depth-pyramid");
		}
	}

	// Read as it is, by the opaque copy and the resolve, and written with the frame the particles that
	// are light alone are drawn over.
	m_pView->targets.sceneColour = m_pDeviceContext->CreateImage(
	    extent.width, extent.height, 1, kHdrFormat, VK_IMAGE_TILING_OPTIMAL,
	    kRenderedAndRead | VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT,
	    "scene-colour");
	m_pView->targets.sceneColourView = m_pDeviceContext->CreateImageView(
	    m_pView->targets.sceneColour.handle, kHdrFormat, VK_IMAGE_ASPECT_COLOR_BIT, 1);
	m_pDeviceContext->SetDebugName(m_pView->targets.sceneColourView, "scene-colour-view");

	// The depth is stored by the prepass, read by ambient occlusion and loaded by the
	// opaque pass, so it is not transient.
	constexpr VkImageAspectFlags kDepthStencil =
	    VK_IMAGE_ASPECT_DEPTH_BIT | VK_IMAGE_ASPECT_STENCIL_BIT;
	m_pView->targets.depth = m_pDeviceContext->CreateImage(
	    extent.width, extent.height, 1, m_depthFormat, VK_IMAGE_TILING_OPTIMAL,
	    VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT |
	        VK_IMAGE_USAGE_TRANSFER_SRC_BIT,
	    "depth");
	m_pView->targets.depthView = m_pDeviceContext->CreateImageView(
	    m_pView->targets.depth.handle, m_depthFormat, kDepthStencil, 1);
	m_pDeviceContext->SetDebugName(m_pView->targets.depthView, "depth-view");
	m_pView->targets.depthSampleView = m_pDeviceContext->CreateImageView(
	    m_pView->targets.depth.handle, m_depthFormat, VK_IMAGE_ASPECT_DEPTH_BIT, 1);
	m_pDeviceContext->SetDebugName(m_pView->targets.depthSampleView, "depth-sample-view");
	m_pView->targets.normals = target(
	    extent, m_softShadows ? kLiftedNormalFormat : kNormalFormat, kRenderedAndRead, "normals");
	m_pView->targets.objectIds = target(
	    extent, m_softShadows ? kLeavingIdFormat : kObjectIdFormat, kRenderedAndRead, "object-ids");

	for (std::uint32_t slot = 0; slot < kFramesInFlight; ++slot)
		m_pView->targets.hdr[slot] = target(
		    extent, kHdrFormat, kRenderedAndRead | VK_IMAGE_USAGE_TRANSFER_SRC_BIT,
		    "hdr-" + std::to_string(slot));

	// What the last frame left is gone with its targets.
	m_pView->lastView.reset();
	m_pView->targets.motion = target(extent, kMotionFormat, kRenderedAndRead, "motion");
	m_pView->targets.lastDepths = m_pDeviceContext->CreateBuffer(
	    VkDeviceSize{extent.width} * extent.height * sizeof(float),
	    VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT, MemoryUse::Device,
	    "last-depths");
	m_pView->historyFresh = true;

	m_pView->targets.depthCopy = m_pDeviceContext->CreateImage(
	    extent.width, extent.height, 1, m_depthFormat, VK_IMAGE_TILING_OPTIMAL,
	    VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT |
	        VK_IMAGE_USAGE_TRANSFER_DST_BIT,
	    "depth-copy");
	m_pView->targets.depthCopyView = m_pDeviceContext->CreateImageView(
	    m_pView->targets.depthCopy.handle, m_depthFormat, kDepthStencil, 1);
	m_pDeviceContext->SetDebugName(m_pView->targets.depthCopyView, "depth-copy-view");
	m_pView->targets.stencilCopyView = m_pDeviceContext->CreateImageView(
	    m_pView->targets.depthCopy.handle, m_depthFormat, VK_IMAGE_ASPECT_STENCIL_BIT, 1);
	m_pDeviceContext->SetDebugName(m_pView->targets.stencilCopyView, "stencil-copy-view");
	m_pView->targets.depthCopySampleView = m_pDeviceContext->CreateImageView(
	    m_pView->targets.depthCopy.handle, m_depthFormat, VK_IMAGE_ASPECT_DEPTH_BIT, 1);
	m_pDeviceContext->SetDebugName(m_pView->targets.depthCopySampleView, "depth-copy-sample-view");

	m_pView->targets.access = target(extent, kAccessFormat, kRenderedAndRead, "ambient-access");
	m_pView->targets.accessBlurred =
	    target(extent, kAccessFormat, kRenderedAndRead, "ambient-access-blurred");
	if (m_softShadows)
	{
		m_pView->targets.shadowTilesExtent = {
		    Math::DivideUp(extent.width, static_cast<std::uint32_t>(Glsl::kShadowTile)),
		    Math::DivideUp(extent.height, static_cast<std::uint32_t>(Glsl::kShadowTile))};
		m_pView->targets.shadowRays = target(extent, kShadowRayFormat, kRenderedAndRead, "shadow-rays");
		m_pView->targets.shadowTiles = target(
		    m_pView->targets.shadowTilesExtent, kShadowTileFormat, kRenderedAndRead, "shadow-tiles");
		for (std::uint32_t slot = 0; slot < kFramesInFlight; ++slot)
		{
			const std::string suffix = "-" + std::to_string(slot);
			m_pView->targets.shadowHistory[slot] =
			    target(extent, kShadowHistoryFormat, kRenderedAndRead, "shadow-history" + suffix);
			m_pView->targets.lampHistory[slot] =
			    target(extent, kShadowHistoryFormat, kRenderedAndRead, "lamp-shadow-history" + suffix);
			m_pView->targets.lamps[slot] =
			    target(extent, kLampFormat, kRenderedAndRead, "shadow-lamps" + suffix);
		}
		m_pView->targets.maskAcross =
		    target(extent, kAccessFormat, kRenderedAndRead, "shadow-mask-across");
		m_pView->targets.sunMask = target(extent, kAccessFormat, kRenderedAndRead, "sun-mask");
		m_pView->targets.lampMask = target(extent, kAccessFormat, kRenderedAndRead, "lamp-mask");
	}
	if (m_glossyReflections)
	{
		m_pView->targets.glossyTilesExtent = {
		    Math::DivideUp(extent.width, static_cast<std::uint32_t>(Glsl::kGlossyTile)),
		    Math::DivideUp(extent.height, static_cast<std::uint32_t>(Glsl::kGlossyTile))};
		m_pView->targets.glossyPixels =
		    target(extent, kGlossyPixelFormat, kRenderedAndRead, "glossy-pixels");
		m_pView->targets.glossyRays = target(extent, kGlossyRayFormat, kRenderedAndRead, "glossy-rays");
		m_pView->targets.glossyWeights =
		    target(extent, kGlossyWeightFormat, kRenderedAndRead, "glossy-weights");
		for (std::uint32_t slot = 0; slot < kFramesInFlight; ++slot)
		{
			const std::string suffix = "-" + std::to_string(slot);
			m_pView->targets.glossyTiles[slot] = target(
			    m_pView->targets.glossyTilesExtent, kGlossyTileFormat, kRenderedAndRead,
			    "glossy-tiles" + suffix);
			m_pView->targets.glossyLight[slot] =
			    target(extent, kGlossyLightFormat, kRenderedAndRead, "glossy-light" + suffix);
			m_pView->targets.glossySurfaces[slot] =
			    target(extent, kGlossySurfaceFormat, kRenderedAndRead, "glossy-surfaces" + suffix);
		}
	}
	const auto bloomExtents = BloomExtents({extent.width, extent.height});
	for (std::uint32_t level = 0; level < kBloomLevelCount; ++level)
	{
		m_pView->targets.bloomExtents[level] = {bloomExtents[level].x, bloomExtents[level].y};
		m_pView->targets.bloom[level] = target(
		    m_pView->targets.bloomExtents[level], kHdrFormat, kRenderedAndRead,
		    "bloom-" + std::to_string(level + 1));
	}
	m_pView->targets.halfAccess = target(
	    m_pView->targets.bloomExtents[0], kHalfAccessFormat, kRenderedAndRead, "ambient-access-half");
	m_pView->targets.halfAccessBlurred = target(
	    m_pView->targets.bloomExtents[0], kHalfAccessFormat, kRenderedAndRead,
	    "ambient-access-half-blurred");
	for (std::uint32_t index = 0; index < 2; ++index)
		m_pView->targets.flood[index] =
		    target(extent, kSeedFormat, kRenderedAndRead, index == 0 ? "flood-a" : "flood-b");
	m_pView->targets.depthOfFieldExtent = {
	    std::max(extent.width / 2, 1u), std::max(extent.height / 2, 1u)};
	m_pView->targets.depthOfField =
	    target(m_pView->targets.depthOfFieldExtent, kHdrFormat, kRenderedAndRead, "depth-of-field");
	m_pView->targets.lensCircles =
	    target(m_pView->targets.depthOfFieldExtent, kHdrFormat, kRenderedAndRead, "lens-circles");
	m_pView->targets.lensTilesExtent = {
	    Math::DivideUp(extent.width, kLensTile), Math::DivideUp(extent.height, kLensTile)};
	m_pView->targets.lensTiles =
	    target(m_pView->targets.lensTilesExtent, kHdrFormat, kRenderedAndRead, "lens-tiles");
	m_pView->targets.sweeps =
	    target(m_pView->targets.depthOfFieldExtent, kMotionFormat, kRenderedAndRead, "motion-sweeps");
	const std::uint32_t sweepTile = 2 * SweepTile(extent.height);
	m_pView->targets.sweepTilesExtent = {
	    Math::DivideUp(extent.width, sweepTile), Math::DivideUp(extent.height, sweepTile)};
	m_pView->targets.tileSweeps = target(
	    m_pView->targets.sweepTilesExtent, kMotionFormat, kRenderedAndRead, "motion-tile-sweeps");
	m_pView->targets.sweepTiles =
	    target(m_pView->targets.sweepTilesExtent, kMotionFormat, kRenderedAndRead, "motion-tiles");
	const VkExtent2D flares = m_pView->targets.bloomExtents[kFlareLevel];
	m_pView->targets.flareBright = target(flares, kHdrFormat, kRenderedAndRead, "flare-bright");
	m_pView->targets.flareDiscs = target(flares, kHdrFormat, kRenderedAndRead, "flare-discs");
	m_pView->targets.flares = target(flares, kHdrFormat, kRenderedAndRead, "lens-flares");
}


void Renderer::CreateUiStencil()
{
	const VkExtent2D extent = m_pSwapchain->GetExtents();

	// A view of every aspect the format has, as the depth target's: a depth beside the stencil where
	// the device has no stencil alone, which nothing reads.
	m_uiStencil = m_pDeviceContext->CreateImage(
	    extent.width, extent.height, 1, m_uiStencilFormat, VK_IMAGE_TILING_OPTIMAL,
	    VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT, "ui-stencil");
	m_uiStencilView = m_pDeviceContext->CreateImageView(
	    m_uiStencil.handle, m_uiStencilFormat,
	    m_uiStencilFormat == VK_FORMAT_S8_UINT
	        ? VK_IMAGE_ASPECT_STENCIL_BIT
	        : VK_IMAGE_ASPECT_DEPTH_BIT | VK_IMAGE_ASPECT_STENCIL_BIT,
	    1);
	m_pDeviceContext->SetDebugName(m_uiStencilView, "ui-stencil-view");
}


void Renderer::EnsureOpaqueCopy(ViewFrame &frame)
{
	if (m_pView->targets.opaqueCopy.handle == VK_NULL_HANDLE)
	{
		// A level for each halving down to a texel. The opaque pass's draws sample it through the frame
		// set before the copy pass writes it, so it starts in the layout the transparent pass leaves it
		// in, by a barrier in this frame's own commands (RecordCommandBuffer), not a submission waited
		// on.
		const VkExtent2D extent = m_pView->targets.extent;
		m_pView->targets.opaqueCopyLevels =
		    static_cast<std::uint32_t>(std::bit_width(std::max(extent.width, extent.height)));
		m_pView->targets.opaqueCopy = m_pDeviceContext->CreateImage(
		    extent.width, extent.height, m_pView->targets.opaqueCopyLevels, kHdrFormat,
		    VK_IMAGE_TILING_OPTIMAL,
		    VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT |
		        VK_IMAGE_USAGE_SAMPLED_BIT,
		    "opaque-copy");
		m_pView->targets.opaqueCopyView = m_pDeviceContext->CreateImageView(
		    m_pView->targets.opaqueCopy.handle, kHdrFormat, VK_IMAGE_ASPECT_COLOR_BIT,
		    m_pView->targets.opaqueCopyLevels);
		m_pDeviceContext->SetDebugName(m_pView->targets.opaqueCopyView, "opaque-copy-view");
		m_pView->opaqueCopyFresh = true;
		Core::Log(
		    Core::Severity::Info, kRender, "the opaque copy is made at frame {}, {}x{} in {} levels",
		    m_frameNumber, extent.width, extent.height, m_pView->targets.opaqueCopyLevels);
	}

	if (!m_pWaterTiles && !m_pMaterials->WaterLengths().empty())
		m_pWaterTiles = std::make_unique<WaterTiles>(m_pDeviceContext, *m_pPipelines);

	// The slot's fence has been waited on, so no submission in flight reads its set.
	if (frame.opaqueCopyView != m_pView->targets.opaqueCopyView ||
	    (m_pWaterTiles && frame.waterTilesSampler != m_pWaterTiles->Tiles(m_fineWater).sampler))
		WriteFrameSet(frame);
}


void Renderer::MakeSwellRings()
{
	SwellSheet sheet = SwellRings();
	Model::MeshLevel level;
	for (const glm::vec3 &corner : sheet.corners)
		level.vertices.push_back({.pos = corner, .normal = {0.0f, 1.0f, 0.0f}});
	level.texCoords.resize(level.vertices.size());
	level.indices = std::move(sheet.indices);
	std::vector<Model::MeshLevel> levels;
	levels.push_back(std::move(level));
	m_pSwellRings = Model::FromMeshes(std::move(levels), glm::vec3{1.0f}, "swell-rings");
	m_pSwellRings->Upload(*m_pDeviceContext, "swell-rings");
}


void Renderer::CreateClusterBuffers()
{
	// The grid's size does not depend on the resolution, so a resize keeps these; only the bounds
	// in them go stale.
	m_pView->clusterBounds = m_pDeviceContext->CreateBuffer(
	    VkDeviceSize{kClusterCount} * 2 * sizeof(glm::vec4), VK_BUFFER_USAGE_STORAGE_BUFFER_BIT,
	    MemoryUse::Device, "cluster-bounds");
	m_pView->clusterGrid = m_pDeviceContext->CreateBuffer(
	    VkDeviceSize{kClusterCount} * sizeof(glm::uvec2),
	    VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_SRC_BIT, MemoryUse::Device,
	    "cluster-grid");
	m_pView->lightIndices = m_pDeviceContext->CreateBuffer(
	    (VkDeviceSize{kLightIndexCapacity} + 1) * sizeof(uint32_t),
	    VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_SRC_BIT |
	        VK_BUFFER_USAGE_TRANSFER_DST_BIT,
	    MemoryUse::Device, "light-indices");
	m_pView->decalClusters = m_pDeviceContext->CreateBuffer(
	    sizeof(glm::uvec2) + VkDeviceSize{kClusterCount} *
	                             (sizeof(glm::uvec2) + kDecalIndicesPerCluster * sizeof(uint32_t)),
	    VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT, MemoryUse::Device,
	    "decal-clusters");
	m_pView->clusterBoundsView.reset();
	m_pView->exposure = m_pDeviceContext->CreateBuffer(
	    sizeof(GpuExposure), VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
	    MemoryUse::Device, "exposure");
}


void Renderer::CreateShadowMap()
{
	const VkDevice device = m_pDeviceContext->GetLogicalDevice();
	m_shadowMap = m_pDeviceContext->CreateArrayImage(
	    kShadowMapSize, kShadowMapSize, kShadowMaps, m_shadowFormat,
	    VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT, "sun-shadows");
	m_shadowArrayView = m_pDeviceContext->CreateImageView(
	    m_shadowMap.handle, m_shadowFormat, VK_IMAGE_VIEW_TYPE_2D_ARRAY,
	    {VK_IMAGE_ASPECT_DEPTH_BIT, 0, 1, 0, kShadowMaps});
	m_pDeviceContext->SetDebugName(m_shadowArrayView, "sun-shadows-view");
	for (std::uint32_t cascade = 0; cascade < kShadowMaps; ++cascade)
	{
		m_shadowLayerViews[cascade] = m_pDeviceContext->CreateImageView(
		    m_shadowMap.handle, m_shadowFormat, VK_IMAGE_VIEW_TYPE_2D,
		    {VK_IMAGE_ASPECT_DEPTH_BIT, 0, 1, cascade, 1});
		m_pDeviceContext->SetDebugName(
		    m_shadowLayerViews[cascade], "sun-shadows-cascade-" + std::to_string(cascade));
	}

	// A filtered comparison: each tap is the share of its four texels that the receiver is at least as
	// near the sun as, which is what the reversed maps hold the nearest of. Outside a map the border
	// is depth 0, the far side, so nothing there shadows; the fit keeps every lookup inside anyway.
	VkSamplerCreateInfo samplerInfo{};
	samplerInfo.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO;
	samplerInfo.magFilter = VK_FILTER_LINEAR;
	samplerInfo.minFilter = VK_FILTER_LINEAR;
	samplerInfo.mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST;
	samplerInfo.addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_BORDER;
	samplerInfo.addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_BORDER;
	samplerInfo.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
	samplerInfo.borderColor = VK_BORDER_COLOR_FLOAT_TRANSPARENT_BLACK;
	samplerInfo.compareEnable = VK_TRUE;
	samplerInfo.compareOp = VK_COMPARE_OP_GREATER_OR_EQUAL;
	samplerInfo.maxLod = 0.0f;
	VkSampler shadowSampler = VK_NULL_HANDLE;
	if (vkCreateSampler(device, &samplerInfo, nullptr, &shadowSampler) != VK_SUCCESS)
		throw std::runtime_error("failed to create the shadow sampler");
	m_shadowSampler = {device, shadowSampler};
	m_pDeviceContext->SetDebugName(m_shadowSampler, "sun-shadows-sampler");

	// The depths themselves, gathered unfiltered: how far behind its casters a point lies.
	samplerInfo.magFilter = VK_FILTER_NEAREST;
	samplerInfo.minFilter = VK_FILTER_NEAREST;
	samplerInfo.compareEnable = VK_FALSE;
	VkSampler shadowDepthSampler = VK_NULL_HANDLE;
	if (vkCreateSampler(device, &samplerInfo, nullptr, &shadowDepthSampler) != VK_SUCCESS)
		throw std::runtime_error("failed to create the shadow depth sampler");
	m_shadowDepthSampler = {device, shadowDepthSampler};
	m_pDeviceContext->SetDebugName(m_shadowDepthSampler, "sun-shadow-depths-sampler");
}


void Renderer::CreateCanopy()
{
	const VkDevice device = m_pDeviceContext->GetLogicalDevice();
	m_canopyImage = m_pDeviceContext->CreateArrayImage(
	    kCanopySide, kCanopySide, kCanopyLevels, kCanopyFormat,
	    VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT, "canopy");
	m_canopyView = m_pDeviceContext->CreateImageView(
	    m_canopyImage.handle, kCanopyFormat, VK_IMAGE_VIEW_TYPE_2D_ARRAY,
	    {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, kCanopyLevels});
	m_pDeviceContext->SetDebugName(m_canopyView, "canopy-view");

	// No leaves past its edge.
	VkSamplerCreateInfo samplerInfo{};
	samplerInfo.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO;
	samplerInfo.magFilter = VK_FILTER_LINEAR;
	samplerInfo.minFilter = VK_FILTER_LINEAR;
	samplerInfo.mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST;
	samplerInfo.addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_BORDER;
	samplerInfo.addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_BORDER;
	samplerInfo.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
	samplerInfo.borderColor = VK_BORDER_COLOR_FLOAT_TRANSPARENT_BLACK;
	VkSampler sampler = VK_NULL_HANDLE;
	if (vkCreateSampler(device, &samplerInfo, nullptr, &sampler) != VK_SUCCESS)
		throw std::runtime_error("failed to create the canopy's sampler");
	m_canopySampler = {device, sampler};
	m_pDeviceContext->SetDebugName(m_canopySampler, "canopy-sampler");
}


void Renderer::CreateFrames()
{
	const VkDevice device = m_pDeviceContext->GetLogicalDevice();
	for (uint32_t index = 0; index < kFramesInFlight; ++index)
	{
		FrameData &frame = m_frames[index];
		const std::string slot = std::to_string(index);

		VkCommandBufferAllocateInfo commandInfo{};
		commandInfo.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
		commandInfo.commandPool = m_pDeviceContext->GetCommandPool();
		commandInfo.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
		commandInfo.commandBufferCount = 1;
		VkCommandBuffer commandBuffer = VK_NULL_HANDLE;
		if (vkAllocateCommandBuffers(device, &commandInfo, &commandBuffer) != VK_SUCCESS)
			throw std::runtime_error("failed to allocate a frame's command buffer");
		frame.commandBuffer = {{device, m_pDeviceContext->GetCommandPool()}, commandBuffer};
		m_pDeviceContext->SetDebugName(frame.commandBuffer, "command-buffer-" + slot);

		VkSemaphoreCreateInfo semaphoreInfo{};
		semaphoreInfo.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO;
		VkFenceCreateInfo fenceInfo{};
		fenceInfo.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO;
		fenceInfo.flags = VK_FENCE_CREATE_SIGNALED_BIT;
		VkSemaphore imageAvailable = VK_NULL_HANDLE;
		if (vkCreateSemaphore(device, &semaphoreInfo, nullptr, &imageAvailable) != VK_SUCCESS)
			throw std::runtime_error("failed to create a frame's semaphore");
		frame.imageAvailable = {device, imageAvailable};
		VkFence inFlight = VK_NULL_HANDLE;
		if (vkCreateFence(device, &fenceInfo, nullptr, &inFlight) != VK_SUCCESS)
			throw std::runtime_error("failed to create a frame's fence");
		frame.inFlight = {device, inFlight};

		// The two frame-loop waits in Render read differently, one per frame and one per image,
		// and a message that names the fence is how a reader tells which one fired.
		m_pDeviceContext->SetDebugName(frame.imageAvailable, "image-available-" + slot);
		m_pDeviceContext->SetDebugName(frame.inFlight, "in-flight-" + slot);

		frame.joints = m_pDeviceContext->CreateBuffer(
		    sizeof(glm::mat4), VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, MemoryUse::Upload,
		    "joint-palette-" + slot);
		frame.deformed = m_pDeviceContext->CreateBuffer(
		    sizeof(GpuDeformedVertex),
		    VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | m_pDeviceContext->StructureInputUsage(),
		    MemoryUse::Device, "deformed-vertices-" + slot);
		frame.lines = m_pDeviceContext->CreateBuffer(
		    1024 * sizeof(LineVertex), VK_BUFFER_USAGE_VERTEX_BUFFER_BIT, MemoryUse::Upload,
		    "debug-lines-" + slot);
		frame.materials = m_pDeviceContext->CreateBuffer(
		    kInitialMaterialParameters * sizeof(glm::vec4), VK_BUFFER_USAGE_STORAGE_BUFFER_BIT,
		    MemoryUse::Upload, "material-parameters-" + slot);
		frame.fields = m_pDeviceContext->CreateBuffer(
		    sizeof(Scene::GpuField), VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, MemoryUse::Upload,
		    "fields-" + slot);
	}
}


void Renderer::CreateViewFrames()
{
	const VkDevice device = m_pDeviceContext->GetLogicalDevice();
	for (std::uint32_t turn = 0; turn < kViewTurns; ++turn)
	{
		ViewFrame &frame = m_pView->frames[turn];
		const std::string slot = std::to_string(turn);
		frame.constants = m_pDeviceContext->CreateBuffer(
		    sizeof(FrameUBO), VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT, MemoryUse::Upload,
		    "frame-constants-" + slot);
		frame.lights = m_pDeviceContext->CreateBuffer(
		    kInitialLights * sizeof(GpuLight), VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, MemoryUse::Upload,
		    "light-list-" + slot);
		frame.decals = m_pDeviceContext->CreateBuffer(
		    sizeof(GpuDecalHead) + kInitialDecals * sizeof(GpuDecal),
		    VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, MemoryUse::Upload, "decals-" + slot);
		frame.decalSlabs = m_pDeviceContext->CreateBuffer(
		    sizeof(GpuDecalSlabs) + sizeof(uint32_t), VK_BUFFER_USAGE_STORAGE_BUFFER_BIT,
		    MemoryUse::Upload, "decal-slabs-" + slot);
		frame.instances = m_pDeviceContext->CreateBuffer(
		    kInitialInstances * sizeof(GpuInstance), kInstanceUsage, MemoryUse::Upload,
		    "instances-" + slot);
		frame.motions = m_pDeviceContext->CreateBuffer(
		    sizeof(GpuMotions) + kInitialInstances * sizeof(GpuInstanceMotion), kInstanceUsage,
		    MemoryUse::Upload, "motions-" + slot);
		frame.stillLifts = m_pDeviceContext->CreateBuffer(
		    sizeof(GpuStillLifts) + sizeof(float), kInstanceUsage, MemoryUse::Upload,
		    "still-lifts-" + slot);
		frame.bodies = m_pDeviceContext->CreateBuffer(
		    sizeof(GpuBody), VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, MemoryUse::Upload, "bodies-" + slot);
		frame.emitters = m_pDeviceContext->CreateBuffer(
		    sizeof(GpuEmitter), VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, MemoryUse::Upload,
		    "emitters-" + slot);
		frame.outlines = m_pDeviceContext->CreateBuffer(
		    sizeof(GpuOutline), VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, MemoryUse::Upload,
		    "outlines-" + slot);

		VkDescriptorSetAllocateInfo allocInfo{};
		allocInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
		allocInfo.descriptorPool = m_pView->descriptorPool;
		allocInfo.descriptorSetCount = 1;
		allocInfo.pSetLayouts = m_frameSetLayout.Address();
		if (vkAllocateDescriptorSets(device, &allocInfo, &frame.frameSet) != VK_SUCCESS)
			throw std::runtime_error("failed to allocate a frame descriptor set");
		m_pDeviceContext->SetDebugName(frame.frameSet, "frame-set-" + slot);
		WriteFrameSet(frame);
	}
}


void Renderer::WriteFrameSet(ViewFrame &frame)
{
	const std::uint32_t slot = &frame == &m_pView->frames[0] ? 0 : 1;

	// The window's view has its turns with the frame's slots; another is written whenever it is drawn.
	const std::uint32_t sharedSlot = IsWindowView() ? slot : m_currentFrame;
	const FrameData &shared = m_frames[sharedSlot];
	const VkDescriptorBufferInfo constants{frame.constants.handle, 0, sizeof(FrameUBO)};
	const VkDescriptorBufferInfo joints{shared.joints.handle, 0, shared.joints.size};
	const VkDescriptorBufferInfo deformed{shared.deformed.handle, 0, shared.deformed.size};
	const VkDescriptorBufferInfo lights{frame.lights.handle, 0, frame.lights.size};
	const VkDescriptorBufferInfo materials{shared.materials.handle, 0, shared.materials.size};
	const VkDescriptorBufferInfo instances{frame.instances.handle, 0, frame.instances.size};
	const VkDescriptorBufferInfo bodies{frame.bodies.handle, 0, frame.bodies.size};
	const VkDescriptorBufferInfo particles{m_particles.handle, 0, m_particles.size};
	const VkDescriptorBufferInfo emitters{frame.emitters.handle, 0, frame.emitters.size};
	const VkDescriptorBufferInfo particleOrder{m_particleOrder.handle, 0, m_particleOrder.size};
	const std::array<VkDescriptorBufferInfo, 3> clusters{{
	    {m_pView->clusterBounds.handle, 0, m_pView->clusterBounds.size},
	    {m_pView->clusterGrid.handle, 0, m_pView->clusterGrid.size},
	    {m_pView->lightIndices.handle, 0, m_pView->lightIndices.size},
	}};
	const VkSampler sampler = m_pEnvironment->GetSampler();
	const std::array<VkDescriptorImageInfo, 3> environment{{
	    {sampler, m_pEnvironment->GetSpecularView(), VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL},
	    {sampler, m_pEnvironment->GetIrradianceView(), VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL},
	    {sampler, m_pEnvironment->GetBrdfLutView(), VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL},
	}};
	const VkDescriptorImageInfo skinLut{
	    sampler, m_pEnvironment->GetSkinLutView(), VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
	const VkDescriptorImageInfo shadows{
	    m_shadowSampler, m_shadowArrayView, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
	const VkDescriptorImageInfo shadowDepths{
	    m_shadowDepthSampler, m_shadowArrayView, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
	const VkDescriptorBufferInfo outlines{frame.outlines.handle, 0, frame.outlines.size};
	const VkDescriptorImageInfo access{
	    m_outputSampler, m_pView->targets.accessBlurred.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
	frame.opaqueCopyView = m_pView->targets.opaqueCopyView != VK_NULL_HANDLE
	                           ? m_pView->targets.opaqueCopyView
	                           : m_pEnvironment->GetBrdfLutView();
	const VkDescriptorImageInfo opaqueCopy{
	    m_opaqueCopySampler, frame.opaqueCopyView, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
	const VkDescriptorImageInfo copiedDepth{
	    m_outputSampler, m_pView->targets.depthCopySampleView,
	    VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
	const VkDescriptorImageInfo prepassDepth{
	    m_outputSampler, m_pView->targets.depthSampleView, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
	const VkDescriptorImageInfo prepassNormals{
	    m_outputSampler, m_pView->targets.normals.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
	// Temporal anti-aliasing's own; the other slot's deformed vertices once that slot has them.
	const FrameData &other = m_frames[1 - sharedSlot];
	frame.lastDeformed = other.deformed.handle;
	const VkDescriptorBufferInfo motions{frame.motions.handle, 0, frame.motions.size};
	const VkDescriptorBufferInfo lastDeformed{other.deformed.handle, 0, other.deformed.size};
	const VkDescriptorBufferInfo lastDepths{
	    m_pView->targets.lastDepths.handle, 0, m_pView->targets.lastDepths.size};
	const VkDescriptorImageInfo motion{
	    m_outputSampler, m_pView->targets.motion.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
	const VkDescriptorBufferInfo exposure{m_pView->exposure.handle, 0, m_pView->exposure.size};
	const VkDescriptorImageInfo finished{
	    m_outputSampler, Hdr(slot).view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
	// Without soft shadows no program reads the masks, and any image does.
	const auto softShadow = [&](const Target &target)
	{
		return VkDescriptorImageInfo{
		    m_outputSampler, m_softShadows ? target.view : m_pView->targets.accessBlurred.view,
		    VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
	};
	const std::array<VkDescriptorImageInfo, 3> softShadows{
	    softShadow(m_pView->targets.sunMask), softShadow(m_pView->targets.lampMask),
	    softShadow(m_pView->targets.lamps[slot])};
	std::vector<VkWriteDescriptorSet> writes(24);
	for (auto &write : writes)
	{
		write.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
		write.dstSet = frame.frameSet;
		write.descriptorCount = 1;
	}
	writes[0].dstBinding = 0;
	writes[0].descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
	writes[0].pBufferInfo = &constants;
	writes[1].dstBinding = 1;
	writes[1].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
	writes[1].pBufferInfo = &joints;
	writes[2].dstBinding = 2;
	writes[2].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
	writes[2].pBufferInfo = &lights;
	writes[3].dstBinding = 3;
	writes[3].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
	writes[3].pBufferInfo = &materials;
	for (std::uint32_t binding = 4; binding < 7; ++binding)
	{
		writes[binding].dstBinding = binding;
		writes[binding].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
		writes[binding].pImageInfo = &environment[binding - 4];
	}
	for (std::uint32_t binding = 7; binding < 10; ++binding)
	{
		writes[binding].dstBinding = binding;
		writes[binding].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
		writes[binding].pBufferInfo = &clusters[binding - 7];
	}
	writes[10].dstBinding = 10;
	writes[10].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
	writes[10].pImageInfo = &shadows;
	writes[11].dstBinding = 11;
	writes[11].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
	writes[11].pBufferInfo = &instances;
	writes[12].dstBinding = 12;
	writes[12].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
	writes[12].pBufferInfo = &bodies;
	writes[13].dstBinding = 13;
	writes[13].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
	writes[13].pBufferInfo = &particles;
	writes[14].dstBinding = 14;
	writes[14].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
	writes[14].pBufferInfo = &emitters;
	writes[15].dstBinding = 15;
	writes[15].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
	writes[15].pBufferInfo = &outlines;
	writes[16].dstBinding = 16;
	writes[16].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
	writes[16].pImageInfo = &access;
	writes[17].dstBinding = 17;
	writes[17].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
	writes[17].pBufferInfo = &deformed;
	writes[18].dstBinding = 18;
	writes[18].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
	writes[18].pImageInfo = &opaqueCopy;
	writes[19].dstBinding = 19;
	writes[19].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
	writes[19].pImageInfo = &skinLut;
	writes[20].dstBinding = 20;
	writes[20].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
	writes[20].pImageInfo = &shadowDepths;
	writes[21].dstBinding = 21;
	writes[21].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
	writes[21].pBufferInfo = &particleOrder;
	writes[22].dstBinding = 22;
	writes[22].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
	writes[22].pImageInfo = &copiedDepth;
	writes[23].dstBinding = 23;
	writes[23].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
	writes[23].pImageInfo = &prepassDepth;
	const auto add = [&](std::uint32_t binding, const VkDescriptorBufferInfo &buffer)
	{
		if (buffer.buffer == VK_NULL_HANDLE)
			return;
		VkWriteDescriptorSet write = writes[1];
		write.dstBinding = binding;
		write.pBufferInfo = &buffer;
		writes.push_back(write);
	};
	add(24, motions);
	add(25, lastDeformed);
	add(26, lastDepths);
	add(kExposureBinding, exposure);
	const VkDescriptorBufferInfo stillLifts{frame.stillLifts.handle, 0, frame.stillLifts.size};
	add(kStillLiftsBinding, stillLifts);
	const VkDescriptorBufferInfo decals{frame.decals.handle, 0, frame.decals.size};
	add(kDecalsBinding, decals);
	const VkDescriptorBufferInfo decalClusters{
	    m_pView->decalClusters.handle, 0, m_pView->decalClusters.size};
	add(kDecalClustersBinding, decalClusters);
	const VkDescriptorBufferInfo decalSlabs{frame.decalSlabs.handle, 0, frame.decalSlabs.size};
	add(kDecalSlabsBinding, decalSlabs);
	const VkDescriptorBufferInfo fields{shared.fields.handle, 0, shared.fields.size};
	add(kFieldsBinding, fields);
	const VkDescriptorBufferInfo probeVolumes = m_pProbes->Volumes(sharedSlot);
	add(kProbeVolumesBinding, probeVolumes);
	VkWriteDescriptorSet image = writes[23];
	image.dstBinding = 27;
	image.pImageInfo = &motion;
	writes.push_back(image);
	image.dstBinding = kFinishedFrameBinding;
	image.pImageInfo = &finished;
	writes.push_back(image);
	image.dstBinding = kPrepassNormalsBinding;
	image.pImageInfo = &prepassNormals;
	writes.push_back(image);
	const VkDescriptorImageInfo prepassObjects{
	    m_outputSampler, m_pView->targets.objectIds.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
	image.dstBinding = kPrepassObjectsBinding;
	image.pImageInfo = &prepassObjects;
	writes.push_back(image);
	const VkDescriptorImageInfo canopy{
	    m_canopySampler, m_canopyView, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
	image.dstBinding = kCanopyBinding;
	image.pImageInfo = &canopy;
	writes.push_back(image);
	const VkDescriptorImageInfo farHills{
	    m_canopySampler, m_farHillsView, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
	image.dstBinding = kFarHillsBinding;
	image.pImageInfo = &farHills;
	writes.push_back(image);
	const VkDescriptorImageInfo lightLobes{
	    sampler, m_pEnvironment->GetLightLobesView(), VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
	image.dstBinding = kLightLobesBinding;
	image.pImageInfo = &lightLobes;
	writes.push_back(image);
	const VkDescriptorImageInfo probeLight = m_pProbes->Light();
	image.dstBinding = kProbeLightBinding;
	image.pImageInfo = &probeLight;
	writes.push_back(image);
	const VkDescriptorImageInfo probeDistances = m_pProbes->Distances();
	image.dstBinding = kProbeDistancesBinding;
	image.pImageInfo = &probeDistances;
	writes.push_back(image);

	// Without rays there are no probes, and any image does.
	const auto laid = [&](const Target &target)
	{
		return VkDescriptorImageInfo{
		    m_linearSampler,
		    m_probeLightPass != kNoPass ? target.view : m_pView->targets.accessBlurred.view,
		    VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
	};
	const std::array<VkDescriptorImageInfo, 2> laidProbes{
	    laid(m_pView->targets.bloom[0]), laid(m_pView->targets.depthOfField)};
	for (std::uint32_t index = 0; index < laidProbes.size(); ++index)
	{
		image.dstBinding = kLaidProbesBinding + index;
		image.pImageInfo = &laidProbes[index];
		writes.push_back(image);
	}

	const std::array<VkDescriptorImageInfo, 2> laidRays{{
	    {m_linearSampler, m_pView->targets.bloom[0].view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL},
	    {m_linearSampler, m_pView->targets.depthOfField.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL},
	}};
	for (std::uint32_t index = 0; index < laidRays.size(); ++index)
	{
		image.dstBinding = kLaidRaysBinding + index;
		image.pImageInfo = &laidRays[index];
		writes.push_back(image);
	}

	const VkDescriptorImageInfo waterTiles =
	    m_pWaterTiles ? m_pWaterTiles->Tiles(m_fineWater) : shadowDepths;
	frame.waterTilesSampler = waterTiles.sampler;
	image.dstBinding = kWaterTilesBinding;
	image.pImageInfo = &waterTiles;
	writes.push_back(image);

	const VkDescriptorImageInfo shaftsBefore =
	    m_pView->pShafts ? m_pView->pShafts->Before() : m_pShaftPrograms->Nothing();
	image.dstBinding = kShaftsBeforeBinding;
	image.pImageInfo = &shaftsBefore;
	writes.push_back(image);
	const VkDescriptorImageInfo shaftsLight =
	    m_pView->pShafts ? m_pView->pShafts->Light() : m_pShaftPrograms->Nothing();
	image.dstBinding = kShaftsLightBinding;
	image.pImageInfo = &shaftsLight;
	writes.push_back(image);
	if (m_rayShadows)
	{
		for (std::uint32_t index = 0; index < softShadows.size(); ++index)
		{
			image.dstBinding = kSoftShadowBinding + index;
			image.pImageInfo = &softShadows[index];
			writes.push_back(image);
		}
	}
	vkUpdateDescriptorSets(
	    m_pDeviceContext->GetLogicalDevice(), static_cast<uint32_t>(writes.size()), writes.data(), 0,
	    nullptr);
}


void Renderer::WritePostSets()
{
	m_pView->fromSceneColour = {};
	// What each post pass reads, by binding: its sampler, its view, and the layout the pass list has
	// the image in when the pass runs. A binding a pass's program does not read is left unwritten.
	struct Read
	{
		PostSet set;
		uint32_t binding;
		VkImageView view;
		bool filtered;
		VkImageLayout layout{VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
	};
	for (std::uint32_t slot = 0; slot < kFramesInFlight; ++slot)
	{
		const VkImageView hdr = Hdr(slot).view;
		std::vector<Read> reads{
		    {kPostSsao, 0, m_pView->targets.depthSampleView, false},
		    {kPostSsao, 1, m_pView->targets.normals.view, false},
		    {kPostSsao, 2, m_pView->targets.objectIds.view, false},
		    {kPostSsaoBlur, 0, m_pView->targets.access.view, false},
		    {kPostSsaoBlur, 1, m_pView->targets.depthSampleView, false},
		    {kPostSsaoBlur, 2, m_pView->targets.normals.view, false},
		    {kPostSsaoBlur, 3, m_pView->targets.halfAccessBlurred.view, false},
		    {kPostSsaoHalfBlur, 2, m_pView->targets.normals.view, false},
		    {kPostSsaoHalfBlur, 3, m_pView->targets.halfAccess.view, false},
		    {kPostOutlineSeed, 0, m_pView->targets.objectIds.view, false},
		    {kPostFloodFromFirst, 0, m_pView->targets.flood[0].view, false},
		    {kPostFloodFromSecond, 0, m_pView->targets.flood[1].view, false},
		    {kPostOutlines, 0, m_pView->targets.flood[kFloodStepCount % 2].view, false},
		    {kPostOutlines, 1, m_pView->targets.objectIds.view, false},
		    {kPostOutput, 0, hdr, false},
		    {kPostOutput, 1, m_pView->targets.bloom[0].view, true},
		    {kPostOutput, 2, m_pView->targets.stencilCopyView, false,
		     VK_IMAGE_LAYOUT_STENCIL_READ_ONLY_OPTIMAL},
		    {kPostOutput, kPostGradeFromBinding, m_gradeFrom.view, true},
		    {kPostOutput, kPostGradeFromBinding + 1, m_gradeTo.view, true},
		    {kPostOutput, kPostGradeSequenceBinding, m_gradeSequence.view, true},
		    {kPostDepthOfFieldCircles, 0, hdr, true},
		    {kPostDepthOfFieldCircles, 1, m_pView->targets.depthCopySampleView, false},
		    {kPostDepthOfFieldCircles, 2, m_pView->targets.motion.view, false},
		    {kPostDepthOfFieldTiles, 0, m_pView->targets.lensCircles.view, false},
		    {kPostDepthOfField, 0, m_pView->targets.lensCircles.view, true},
		    {kPostDepthOfField, 1, m_pView->targets.lensTiles.view, false},
		    {kPostDepthOfFieldMix, 0, m_pView->targets.depthOfField.view, true},
		    {kPostDepthOfFieldMix, 1, m_pView->targets.depthCopySampleView, false},
		    {kPostDepthOfFieldMix, 2, m_pView->targets.motion.view, false},
		    {kPostDepthOfFieldMix, 3, m_pView->targets.bloom[0].view, true},
		    {kPostDepthOfFieldMix, 4, m_pView->targets.lensCircles.view, false},
		    {kPostDepthOfFieldMix, 5, m_pView->targets.lensTiles.view, false},
		    {kPostSweeps, 0, m_pView->targets.motion.view, false},
		    {kPostSweeps, 1, m_pView->targets.depthCopySampleView, false},
		    {kPostTileSweeps, 0, m_pView->targets.sweeps.view, false},
		    {kPostSweepTiles, 0, m_pView->targets.tileSweeps.view, false},
		    {kPostMotionBlur, 0, hdr, true},
		    {kPostMotionBlur, 1, m_pView->targets.sweeps.view, false},
		    {kPostMotionBlur, 2, m_pView->targets.sweepTiles.view, false},
		    {kPostMotionBlurMix, 0, m_pView->targets.depthOfField.view, true},
		    {kPostMotionBlurMix, 1, m_pView->targets.depthCopySampleView, false},
		    {kPostMotionBlurMix, 2, m_pView->targets.sweeps.view, false},
		    {kPostMotionBlurMix, 3, m_pView->targets.bloom[0].view, true},
		    {kPostMotionBlurMix, 4, m_pView->targets.sweepTiles.view, false},
		    {kPostFlareBright, 0, hdr, true},
		    {kPostFlareDiscs, 0, m_pView->targets.flareBright.view, true},
		    {kPostLensFlares, 0, m_pView->targets.flareBright.view, true},
		    {kPostLensFlares, 1, m_pView->targets.flareDiscs.view, true},
		    {kPostFlaresUp, 0, m_pView->targets.flares.view, true},
		};
		for (std::uint32_t level = 0; level < kBloomLevelCount; ++level)
		{
			reads.push_back(
			    {static_cast<PostSet>(kPostBloomDown + level), 0,
			     level == 0 ? hdr : VkImageView{m_pView->targets.bloom[level - 1].view}, true});
			if (level + 1 < kBloomLevelCount)
				reads.push_back(
				    {static_cast<PostSet>(kPostBloomUp + level), 0,
				     m_pView->targets.bloom[level + 1].view, true});
		}
		reads.push_back({kPostHaze, 0, m_pView->targets.depthCopySampleView, false});
		reads.push_back({kPostHaze, 1, m_pView->targets.objectIds.view, false});
		reads.push_back({kPostLaidAcross, 0, m_pView->targets.bloom[0].view, true});
		reads.push_back({kPostLaidAcross, 1, m_pView->targets.depthOfField.view, true});
		reads.push_back({kPostLaidDown, 0, m_pView->targets.lensCircles.view, true});
		reads.push_back({kPostLaidDown, 1, m_pView->targets.sweeps.view, true});
		reads.push_back({kPostTemporal, 0, m_pView->targets.sceneColourView, false});
		reads.push_back({kPostTemporal, 1, m_pView->targets.depthSampleView, false});
		reads.push_back({kPostTemporal, 2, m_pView->targets.motion.view, false});
		reads.push_back(
		    {kPostTemporal, 3, Hdr((slot + kFramesInFlight - 1) % kFramesInFlight).view, true});
		if (m_softShadows)
		{
			const VkImageView rays = m_pView->targets.shadowRays.view;
			const VkImageView tiles = m_pView->targets.shadowTiles.view;
			const std::uint32_t last = (slot + kFramesInFlight - 1) % kFramesInFlight;
			reads.push_back({kPostShadowChange, 0, rays, false});
			const auto readShadow = [&](const std::array<Target, kFramesInFlight> &histories,
			                            PostSet raysSet, PostSet historySet, PostSet acrossSet,
			                            PostSet blurSet)
			{
				for (const PostSet set : {raysSet, historySet})
				{
					reads.push_back({set, 0, m_pView->targets.depthSampleView, false});
					reads.push_back({set, 1, m_pView->targets.motion.view, false});
					reads.push_back({set, 2, histories[last].view, false});
				}
				reads.push_back({raysSet, 3, m_pView->targets.normals.view, false});
				reads.push_back({historySet, 3, rays, false});
				reads.push_back({historySet, 4, tiles, true});
				for (const PostSet set : {acrossSet, blurSet})
				{
					reads.push_back({set, 0, histories[slot].view, false});
					reads.push_back({set, 1, m_pView->targets.depthSampleView, false});
					reads.push_back({set, 2, m_pView->targets.normals.view, false});
					reads.push_back({set, 3, tiles, false});
				}
				// Declared by the program both run, and read by the second alone.
				reads.push_back({acrossSet, 4, rays, false});
				reads.push_back({blurSet, 4, m_pView->targets.maskAcross.view, false});
			};
			readShadow(
			    m_pView->targets.shadowHistory, kPostShadowRays, kPostShadowHistory,
			    kPostShadowBlurAcross, kPostShadowBlur);
			readShadow(
			    m_pView->targets.lampHistory, kPostLampRays, kPostLampHistory, kPostLampBlurAcross,
			    kPostLampBlur);
			reads.push_back({kPostLampRays, 4, m_pView->targets.objectIds.view, false});
			for (const PostSet set : {kPostLampRays, kPostLampHistory})
				reads.push_back({set, 6, m_pView->targets.lamps[last].view, false});
			for (const PostSet set : {kPostLampHistory, kPostLampBlurAcross, kPostLampBlur})
				reads.push_back({set, 5, m_pView->targets.lamps[slot].view, false});
		}
		if (m_glossyReflections)
		{
			const std::uint32_t last = (slot + kFramesInFlight - 1) % kFramesInFlight;
			reads.push_back({kPostGlossyRays, 0, m_pView->targets.depthSampleView, false});
			reads.push_back({kPostGlossyRays, 1, m_pView->targets.glossyPixels.view, false});
			for (const PostSet set : {kPostGlossyChange, kPostGlossyHistory})
			{
				reads.push_back({set, 6, m_pView->targets.glossyRays.view, false});
				reads.push_back({set, 0, m_pView->targets.depthSampleView, false});
				reads.push_back({set, 1, m_pView->targets.motion.view, false});
				reads.push_back({set, 2, m_pView->targets.glossyPixels.view, false});
				reads.push_back({set, 3, m_pView->targets.glossyLight[last].view, false});
				reads.push_back({set, 4, m_pView->targets.glossySurfaces[last].view, false});
			}
			reads.push_back({kPostGlossyChange, 5, m_pView->targets.glossyTiles[last].view, false});
			reads.push_back({kPostGlossyHistory, 5, m_pView->targets.glossyTiles[slot].view, true});
			for (const PostSet set : {kPostGlossyBlurAcross, kPostGlossyBlur})
			{
				reads.push_back(
				    {set, 0,
				     set == kPostGlossyBlur ? hdr
				                            : VkImageView{m_pView->targets.glossyLight[slot].view},
				     false});
				reads.push_back({set, 1, m_pView->targets.glossySurfaces[slot].view, false});
				reads.push_back({set, 2, m_pView->targets.depthSampleView, false});
				reads.push_back({set, 3, m_pView->targets.glossyPixels.view, false});
				reads.push_back({set, 4, m_pView->targets.glossyWeights.view, false});
				reads.push_back({set, 5, m_pView->targets.glossyTiles[slot].view, true});
			}
		}
		std::vector<VkDescriptorImageInfo> images(reads.size());
		std::vector<VkWriteDescriptorSet> writes;
		for (std::size_t index = 0; index < reads.size(); ++index)
		{
			const Read &read = reads[index];
			images[index] = {read.filtered ? m_linearSampler : m_outputSampler, read.view, read.layout};
			VkWriteDescriptorSet &write = writes.emplace_back();
			write.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
			write.dstSet = m_pView->postSets[slot][read.set];
			write.dstBinding = read.binding;
			write.descriptorCount = 1;
			write.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
			write.pImageInfo = &images[index];
		}
		vkUpdateDescriptorSets(
		    m_pDeviceContext->GetLogicalDevice(), static_cast<uint32_t>(writes.size()), writes.data(),
		    0, nullptr);
	}
}


void Renderer::PresentFrom(bool sceneColour)
{
	if (std::exchange(m_pView->fromSceneColour[m_pView->turn], sceneColour) == sceneColour)
		return;
	const VkImageView view = sceneColour ? VkImageView{m_pView->targets.sceneColourView}
	                                     : VkImageView{Hdr(m_pView->turn).view};
	const VkDescriptorImageInfo filtered{
	    m_linearSampler, view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
	const VkDescriptorImageInfo whole{m_outputSampler, view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
	constexpr std::array kReaders{
	    kPostBloomDown, kPostDepthOfFieldCircles, kPostMotionBlur, kPostFlareBright, kPostOutput};
	std::array<VkWriteDescriptorSet, kReaders.size()> writes{};
	for (std::size_t index = 0; index < writes.size(); ++index)
	{
		VkWriteDescriptorSet &write = writes[index];
		write.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
		write.dstSet = m_pView->postSets[m_pView->turn][kReaders[index]];
		write.descriptorCount = 1;
		write.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
		write.pImageInfo = kReaders[index] == kPostOutput ? &whole : &filtered;
	}
	vkUpdateDescriptorSets(
	    m_pDeviceContext->GetLogicalDevice(), static_cast<uint32_t>(writes.size()), writes.data(), 0,
	    nullptr);
}


void Renderer::CreatePipelines()
{
	// The mesh and the post layouts with the rays' set after their two, which stay bound across a
	// change between them, and the texture table, which rays read what is cut out by, last where it is
	// not the second.
	const auto withRays =
	    [this](VkDescriptorSetLayout second, const VkPushConstantRange &range, const char *name)
	{
		const std::array<VkDescriptorSetLayout, 4> sets{
		    m_frameSetLayout, second, m_pRays->SetLayout(), m_textureSetLayout};
		VkPipelineLayoutCreateInfo info{};
		info.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
		info.setLayoutCount =
		    static_cast<uint32_t>(second == m_textureSetLayout ? sets.size() - 1 : sets.size());
		info.pSetLayouts = sets.data();
		info.pushConstantRangeCount = 1;
		info.pPushConstantRanges = &range;
		VkPipelineLayout layout = VK_NULL_HANDLE;
		const VkDevice device = m_pDeviceContext->GetLogicalDevice();
		if (vkCreatePipelineLayout(device, &info, nullptr, &layout) != VK_SUCCESS)
			throw std::runtime_error(std::string{"failed to create the "} + name);
		m_pDeviceContext->SetDebugName(layout, name);
		return Owned<VkPipelineLayout>{device, layout};
	};
	if (m_rayShadows)
		m_rayMeshLayout = withRays(
		    m_textureSetLayout, {m_drawStages, 0, DrawPushBytes()}, "ray-traced-mesh-pipeline-layout");
	if (m_rayOcclusion || m_softShadows || m_glossyReflections)
		m_rayPostLayout = withRays(
		    m_postSetLayout, {VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(PostPushConstants)},
		    "ray-traced-post-pipeline-layout");

	// Greater or equal, so what is drawn over the opaque surfaces is drawn at their depth too.
	// Everything drawn in the opaque pass's rendering declares its stencil, the depth target's own
	// aspect; only the opaque surfaces write it.
	RenderState base;
	base.depthCompare = VK_COMPARE_OP_GREATER_OR_EQUAL;
	base.colorFormat = kHdrFormat;
	base.depthFormat = m_depthFormat;
	base.stencilFormat = m_depthFormat;

	// An opaque surface writes its draw's stencil bits wherever it is drawn, whatever was there: the
	// reference is the batch's (render/PostProcess.h's StencilBits).
	RenderState mesh = base;
	mesh.stencilTest = true;
	mesh.stencilCompare = VK_COMPARE_OP_ALWAYS;
	mesh.stencilPass = VK_STENCIL_OP_REPLACE;
	mesh.stencilWriteMask = 0xff;

	// Where the depth prepass laid the surface's depth, tested for equal and writing none, so the test
	// runs before the fragment stage and a surface hidden behind another is not shaded
	// (MaterialCache::Pipelines).
	mesh.depthCompare = VK_COMPARE_OP_EQUAL;
	mesh.depthWrite = false;

	// What a transparent program draws with (ProgramBlend::Transparent), after the sky: tested
	// against the opaque surfaces' depth and writing none, so what is behind it is still drawn and
	// blended; its back faces culled, as an opaque surface's are, unless its material is double-sided
	// (Geometry::DoubleSided), as glass is, so a canopy is seen from inside; and what it adds and what
	// it lets through by colour (BlendMode::Transmissive).
	RenderState transparent = base;
	transparent.depthWrite = false;
	transparent.blend = BlendMode::Transmissive;

	// What a refractive program draws with (ProgramBlend::Refractive): among the transparent draws,
	// but covering what is behind it, which it reads from the opaque copy, and with its back faces
	// culled, so a closed shape is seen through its front alone.
	RenderState refractive = base;
	refractive.depthWrite = false;

	// The sky is drawn after the surfaces, at the far end of the reversed-Z range, where nothing
	// covered the depth buffer's clear; it writes no depth, so the lines drawn after it are tested
	// against the surfaces alone.
	RenderState sky = base;
	sky.vertices = VertexLayout::None;
	sky.cullMode = VK_CULL_MODE_NONE;
	sky.depthWrite = false;
	sky.depthCompare = VK_COMPARE_OP_GREATER_OR_EQUAL;
	m_skyPipeline = m_pPipelines->Ask({"sky", sky, m_meshLayout});

	// The bodies' air and rings, over the sky where it was drawn and nowhere else: a surface in
	// front of the limb is not behind the air, and the planet program hazes its own surface. Its
	// colour is premultiplied by what it lets through of what is behind it, as one minus its alpha.
	RenderState atmosphere = sky;
	atmosphere.blend = BlendMode::Premultiplied;
	m_atmospherePipeline = m_pPipelines->Ask({"atmosphere", atmosphere, m_meshLayout});

	// Lines are blended over the opaque surfaces and write no depth, so a line through a surface
	// does not hide the half behind it from the next line; the overlay variant is not tested.
	RenderState line = base;
	line.vertices = VertexLayout::Line;
	line.topology = VK_PRIMITIVE_TOPOLOGY_LINE_LIST;
	line.cullMode = VK_CULL_MODE_NONE;
	line.depthWrite = false;
	line.depthCompare = VK_COMPARE_OP_GREATER_OR_EQUAL;
	line.blend = BlendMode::Alpha;
	m_linePipeline = m_pPipelines->Ask({"debug_line", line, m_lineLayout});
	line.depthTest = false;
	m_lineOverlayPipeline = m_pPipelines->Ask({"debug_line", line, m_lineLayout});

	// The sun's cascades: depth only, every draw's vertex stage, reversed as the main depth buffer
	// is. Both faces are drawn, so an open mesh casts too, and depth is clamped rather than clipped,
	// so what lies between the sun and a cascade's map is drawn at the map's sun side and shadows it.
	RenderState shadow;
	shadow.cullMode = VK_CULL_MODE_NONE;
	shadow.depthCompare = VK_COMPARE_OP_GREATER;
	shadow.depthClamp = true;
	shadow.depthBiasSlope = kShadowSlopeBias;
	shadow.depthFormat = m_shadowFormat;
	m_shadowPipeline = m_pPipelines->Ask({"shadow_depth", shadow, m_meshLayout});
	if (m_meshlets)
	{
		RenderState meshletShadow = shadow;
		meshletShadow.vertices = VertexLayout::Meshlets;
		m_meshletShadowPipeline = m_pPipelines->Ask({"shadow_depth", meshletShadow, m_meshLayout});
	}

	// The depth prepass: the opaque pass's depth, the same positions (mesh.vert's invariant
	// gl_Position), and each surface's normal, object ID and motion; no stencil, which the opaque pass
	// writes.
	RenderState prepass;
	prepass.depthCompare = VK_COMPARE_OP_GREATER;
	prepass.colorFormat = m_softShadows ? kLiftedNormalFormat : kNormalFormat;
	prepass.secondColorFormat = m_softShadows ? kLeavingIdFormat : kObjectIdFormat;
	prepass.depthFormat = m_depthFormat;
	prepass.thirdColorFormat = kMotionFormat;
	if (!m_softShadows)
		prepass.reads &= ~Glsl::kReadsLeave;
	m_prepassPipeline = m_pPipelines->Ask({kPrepassProgram, prepass, m_meshLayout});
	if (m_meshlets)
	{
		RenderState meshletPrepass = prepass;
		meshletPrepass.vertices = VertexLayout::Meshlets;
		m_meshletPrepassPipeline = m_pPipelines->Ask({kPrepassProgram, meshletPrepass, m_meshLayout});
	}

	// A transparent part of an outlined shape (a canopy), after the opaque surfaces: its object ID
	// alone over what it is in front of, so the outlines take it into the shape, with no depth and no
	// normal, which ambient occlusion reads of the opaque surfaces alone (RecordDepthPrepass). Its
	// back faces are culled as its own pass culls them, unless its material is double-sided.
	RenderState outlinedTransparent = prepass;
	outlinedTransparent.colorFormat = prepass.secondColorFormat;
	outlinedTransparent.secondColorFormat = VK_FORMAT_UNDEFINED;
	outlinedTransparent.thirdColorFormat = VK_FORMAT_UNDEFINED;
	outlinedTransparent.depthWrite = false;
	outlinedTransparent.depthCompare = VK_COMPARE_OP_GREATER_OR_EQUAL;
	m_outlinedTransparentPipeline = m_pPipelines->Ask({"object_id", outlinedTransparent, m_meshLayout});
	outlinedTransparent.cullMode = VK_CULL_MODE_NONE;
	m_outlinedBothFacesPipeline = m_pPipelines->Ask({"object_id", outlinedTransparent, m_meshLayout});

	// Every scene program is built against the mesh layout and one of these states, by the material
	// cache: the default program here, the ones materials name when a material first draws; and an
	// alpha-tested or double-sided material's own prepass and cascades against theirs.
	RenderState glossy = mesh;
	glossy.secondColorFormat = kGlossyPixelFormat;
	glossy.thirdColorFormat = kGlossyWeightFormat;
	m_pMaterials->Init(
	    m_textureSetLayout, m_meshLayout, m_rayMeshLayout, mesh, transparent, refractive, prepass,
	    shadow, m_meshlets, glossy, m_glossyReflections ? kGlossyReach : 0.0f);
	m_pMaterials->SetTextureBudget(m_textureBudget);
	m_pModels->Init(
	    m_meshlets, m_meshletPoolSlots, m_geometryBudget,
	    m_pDeviceContext->Paths().opacityMicromaps.enabled);
	m_plantPrepassState = prepass;
	m_plantState = mesh;
	m_plantState.stencilTest = false;
	CreateViewRenderers();

	// The particles: their quads generated from the vertex index, on the transparent draws' terms but
	// for their faces, which turn whichever way.
	RenderState particle = transparent;
	particle.vertices = VertexLayout::None;
	particle.cullMode = VK_CULL_MODE_NONE;
	m_particlePipeline = m_pPipelines->Ask({"particle", particle, m_meshLayout});
	m_softParticlePipeline = m_pPipelines->Ask({"particle_soft", particle, m_meshLayout});
	if (m_rayShadows)
	{
		m_rayParticlePipeline =
		    m_pPipelines->Ask({std::string{"particle"} + kRayVariantSuffix, particle, m_rayMeshLayout});
		m_raySoftParticlePipeline = m_pPipelines->Ask(
		    {std::string{"particle_soft"} + kRayVariantSuffix, particle, m_rayMeshLayout});
	}
	m_particleLightPipeline = m_pPipelines->Ask({"particle_light", particle, m_meshLayout});
	m_particlePicturePipeline = m_pPipelines->Ask({"particle_picture", particle, m_meshLayout});
	m_particleVolumePipeline = m_pPipelines->Ask({"particle_volume", particle, m_meshLayout});
	m_ribbonPipeline = m_pPipelines->Ask({"particle_ribbon", particle, m_meshLayout});
	if (m_rayShadows)
	{
		m_rayParticlePicturePipeline = m_pPipelines->Ask(
		    {std::string{"particle_picture"} + kRayVariantSuffix, particle, m_rayMeshLayout});
		m_rayRibbonPipeline = m_pPipelines->Ask(
		    {std::string{"particle_ribbon"} + kRayVariantSuffix, particle, m_rayMeshLayout});
	}
	const auto askLens = [&](const char *program)
	{
		RenderState lens = particle;
		lens.colorFormat = kMotionFormat;
		lens.stencilFormat = VK_FORMAT_UNDEFINED;
		lens.blend = BlendMode::Premultiplied;
		return m_pPipelines->Ask({std::string{program} + kLensVariantSuffix, lens, m_meshLayout});
	};
	m_lensParticlePipeline = askLens("particle");
	m_lensParticlePicturePipeline = askLens("particle_picture");
	m_lensParticleVolumePipeline = askLens("particle_volume");
	m_lensRibbonPipeline = askLens("particle_ribbon");
	m_particleStepPipeline = m_pPipelines->AskCompute("particles", m_particleLayout);
	m_landingParticleStepPipeline = m_pPipelines->AskCompute("particles_land", m_particleLayout);
	m_pushedParticleStepPipeline = m_pPipelines->AskCompute("particles_pushed", m_particleLayout);
	m_pushedLandingParticleStepPipeline =
	    m_pPipelines->AskCompute("particles_pushed_land", m_particleLayout);
	m_particleSortPipeline = m_pPipelines->AskCompute("particles_sort", m_particleLayout);
	m_deformPipeline = m_pPipelines->AskCompute("deform", m_deformLayout);

	if (m_meshlets)
		m_pyramidPipeline = m_pPipelines->AskCompute("depth_pyramid", m_pyramidPipelineLayout);
	m_temporalDepthsPipeline = m_pPipelines->AskCompute("temporal_depths", m_clusterLayout);
	m_exposurePipeline = m_pPipelines->AskCompute("exposure", m_clusterLayout);
	m_meterPipeline = m_pPipelines->AskCompute("meter", m_clusterLayout);
	m_exposureCutPipeline = m_pPipelines->AskCompute("exposure_cut", m_clusterLayout);

	m_clusterBoundsPipeline = m_pPipelines->AskCompute("cluster_bounds", m_clusterLayout);
	m_clusterLightsPipeline = m_pPipelines->AskCompute("cluster_lights", m_clusterLayout);
	m_clusterDecalsPipeline = m_pPipelines->AskCompute("cluster_decals", m_clusterLayout);

	// The post passes: a full-screen triangle into one target, untested.
	RenderState post;
	post.vertices = VertexLayout::None;
	post.cullMode = VK_CULL_MODE_NONE;
	post.depthTest = false;
	post.depthWrite = false;
	post.colorFormat = kAccessFormat;
	m_ssaoPipeline = m_pPipelines->Ask({"ssao", post, m_postLayout});
	m_ssaoBlurPipeline = m_pPipelines->Ask({"ssao_blur", post, m_postLayout});
	m_ssaoSpreadPipeline = m_pPipelines->Ask({"ssao_spread", post, m_postLayout});
	RenderState halfSsao = post;
	halfSsao.colorFormat = kHalfAccessFormat;
	m_halfSsaoPipeline = m_pPipelines->Ask({"ssao_half", halfSsao, m_postLayout});
	m_halfSsaoBlurPipeline = m_pPipelines->Ask({"ssao_half_blur", halfSsao, m_postLayout});
	if (m_pRays)
	{
		RenderState probeLight = post;
		probeLight.colorFormat = kHdrFormat;
		probeLight.secondColorFormat = kHdrFormat;
		m_probeLightPipeline = m_pPipelines->Ask({"probe_light", probeLight, m_postLayout});
	}
	if (m_rayOcclusion)
	{
		m_raySsaoPipeline =
		    m_pPipelines->Ask({std::string{"ssao"} + kRayVariantSuffix, post, m_rayPostLayout});
		m_halfRaySsaoPipeline = m_pPipelines->Ask(
		    {std::string{"ssao_half"} + kRayVariantSuffix, halfSsao, m_rayPostLayout});
	}
	if (m_softShadows)
	{
		m_shadowBlurPipeline = m_pPipelines->Ask({"shadow_blur", post, m_postLayout});
		m_lampBlurPipeline = m_pPipelines->Ask({"shadow_blur_lamp", post, m_postLayout});
		post.colorFormat = kShadowRayFormat;
		m_shadowRaysPipeline = m_pPipelines->Ask({"shadow_rays", post, m_rayPostLayout});
		RenderState lampRays = post;
		lampRays.secondColorFormat = kLampFormat;
		m_lampRaysPipeline = m_pPipelines->Ask({"shadow_rays_lamp", lampRays, m_rayPostLayout});
		post.colorFormat = kShadowTileFormat;
		m_shadowChangePipeline = m_pPipelines->Ask({"shadow_change", post, m_postLayout});
		post.colorFormat = kShadowHistoryFormat;
		m_shadowHistoryPipeline = m_pPipelines->Ask({"shadow_history", post, m_postLayout});
		m_lampHistoryPipeline = m_pPipelines->Ask({"shadow_history_lamp", post, m_postLayout});
	}
	if (m_glossyReflections)
	{
		post.colorFormat = kGlossyRayFormat;
		m_glossyRaysPipeline = m_pPipelines->Ask({"glossy_rays", post, m_rayPostLayout});
		post.colorFormat = kGlossyTileFormat;
		m_glossyChangePipeline = m_pPipelines->Ask({"glossy_change", post, m_postLayout});
		RenderState history = post;
		history.colorFormat = kGlossyLightFormat;
		history.secondColorFormat = kGlossySurfaceFormat;
		m_glossyHistoryPipeline = m_pPipelines->Ask({"glossy_history", history, m_postLayout});
		RenderState blur = post;
		blur.colorFormat = kHdrFormat;
		m_glossyBlurAcrossPipeline = m_pPipelines->Ask({"glossy_blur", blur, m_postLayout});
		blur.blend = BlendMode::Reflected;
		m_glossyBlurPipeline = m_pPipelines->Ask({"glossy_blur", blur, m_postLayout});
		m_glossyBlurBetweenPipeline = m_pPipelines->Ask({"glossy_blur_between", blur, m_postLayout});
	}
	post.colorFormat = kHdrFormat;
	RenderState haze = post;
	haze.blend = BlendMode::Transmissive;
	m_hazePipeline = m_pPipelines->Ask({"haze", haze, m_postLayout});
	RenderState laid = post;
	laid.secondColorFormat = kHdrFormat;
	static_assert(kMotionFormat == kHdrFormat);
	m_laidTentPipeline = m_pPipelines->Ask({"laid_tent", laid, m_postLayout});
	m_temporalPipeline = m_pPipelines->Ask({"temporal", post, m_postLayout});
	m_bloomDownPipeline = m_pPipelines->Ask({"bloom_down", post, m_postLayout});

	// The way up adds to what the way down left in the level.
	RenderState bloomUp = post;
	bloomUp.blend = BlendMode::Additive;
	m_bloomUpPipeline = m_pPipelines->Ask({"bloom_up", bloomUp, m_postLayout});
	post.colorFormat = kSeedFormat;
	m_outlineSeedPipeline = m_pPipelines->Ask({"outline_seed", post, m_postLayout});
	m_outlineFloodPipeline = m_pPipelines->Ask({"outline_flood", post, m_postLayout});

	// Over the frame, premultiplied, wherever the stencil's engine bits are all clear: not on an
	// outlined shape, the cockpit, or what post-processing leaves alone.
	RenderState outlines = post;
	outlines.colorFormat = kHdrFormat;
	outlines.stencilFormat = m_depthFormat;
	outlines.stencilTest = true;
	outlines.stencilCompare = VK_COMPARE_OP_EQUAL;
	outlines.stencilCompareMask = kStencilEngineBits;
	outlines.blend = BlendMode::Premultiplied;
	m_outlinesPipeline = m_pPipelines->Ask({"outlines", outlines, m_postLayout});
	outlines.colorFormat = kMotionFormat;
	outlines.blend = BlendMode::Opaque;
	m_outlineMotionPipeline = m_pPipelines->Ask({"outlines_motion", outlines, m_postLayout});
	post.colorFormat = kHdrFormat;
	m_depthOfFieldCirclesPipeline = m_pPipelines->Ask({"depth_of_field_circles", post, m_postLayout});
	m_depthOfFieldTilesPipeline = m_pPipelines->Ask({"depth_of_field_tiles", post, m_postLayout});
	RenderState gather = post;
	gather.secondColorFormat = kHdrFormat;
	m_depthOfFieldPipeline = m_pPipelines->Ask({"depth_of_field", gather, m_postLayout});
	RenderState mix = post;
	mix.stencilFormat = m_depthFormat;
	mix.stencilTest = true;
	mix.stencilCompare = VK_COMPARE_OP_EQUAL;
	mix.stencilCompareMask = kStencilUnprocessed;
	mix.blend = BlendMode::Premultiplied;
	m_depthOfFieldMixPipeline = m_pPipelines->Ask({"depth_of_field_mix", mix, m_postLayout});
	m_motionBlurPipeline = m_pPipelines->Ask({"motion_blur", gather, m_postLayout});
	m_motionBlurMixPipeline = m_pPipelines->Ask({"motion_blur_mix", mix, m_postLayout});
	RenderState sweeps = post;
	sweeps.colorFormat = kMotionFormat;
	m_sweepsPipeline = m_pPipelines->Ask({"motion_blur_sweeps", sweeps, m_postLayout});
	m_sweepTilesPipeline = m_pPipelines->Ask({"motion_blur_tiles", sweeps, m_postLayout});
	m_flareBrightPipeline = m_pPipelines->Ask({"flare_bright", post, m_postLayout});
	m_flareDiscsPipeline = m_pPipelines->Ask({"flare_discs", post, m_postLayout});
	m_lensFlaresPipeline = m_pPipelines->Ask({"lens_flares", post, m_postLayout});

	RenderState output = post;
	output.colorFormat = m_pSwapchain->GetImageFormat();
	output.stencilFormat = m_uiStencilFormat;
	m_outputPipeline = m_pPipelines->Ask({"output", output, m_postLayout});
	m_outputState = output;
	output.colorFormat = ScreenRenderer::kFormat;
	m_viewOutputPipeline = m_pPipelines->Ask({"output", output, m_postLayout});
}


void Renderer::CreateViewRenderers()
{
	m_pView->pPlants = std::make_unique<PlantRenderer>(
	    m_pDeviceContext, *m_pPipelines, *m_pModels, *m_pMaterials, kViewTurns);
	// Made once for all views: one asked for as the game runs would not be made by its first frame.
	if (IsWindowView())
		m_pView->pPlants->Init(
		    {m_frameSetLayout, m_textureSetLayout, m_meshLayout, m_rayMeshLayout, m_drawStages},
		    m_plantPrepassState, m_plantState);
	else
		m_pView->pPlants->Init(*m_view.pPlants);
	m_pView->pStills = std::make_unique<StillRenderer>(
	    m_pDeviceContext, *m_pPipelines, kViewTurns, IsWindowView() ? nullptr : m_view.pStills.get());
}


void Renderer::CreateRenderFinishedSemaphores()
{
	const VkDevice device = m_pDeviceContext->GetLogicalDevice();
	m_renderFinished.clear();
	m_renderFinished.resize(m_pSwapchain->GetImageCount());
	m_imagesInFlight.assign(m_pSwapchain->GetImageCount(), VK_NULL_HANDLE);
	VkSemaphoreCreateInfo semaphoreInfo{};
	semaphoreInfo.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO;
	for (size_t i = 0; i < m_renderFinished.size(); ++i)
	{
		VkSemaphore semaphore = VK_NULL_HANDLE;
		if (vkCreateSemaphore(device, &semaphoreInfo, nullptr, &semaphore) != VK_SUCCESS)
			throw std::runtime_error("failed to create render-finished semaphore");
		m_renderFinished[i] = {device, semaphore};
		m_pDeviceContext->SetDebugName(m_renderFinished[i], "render-finished-" + std::to_string(i));
	}
}


bool Renderer::RecreateSwapchain()
{
	const Profile::ScopedEvent event{"swapchain", "made again"};

	// An image held for the next Render would go, and leave its semaphore signalled.
	JETTISON_ASSERT(!m_acquired);

	// The device is idle once it returns (DeviceContext::WaitOnWindowResized).
	if (!m_pSwapchain->Recreate())
		return false;

	// The surface was asked again what it offers, which may be other than it was.
	if (const VkFormat format = m_pSwapchain->GetImageFormat(); format != m_outputState.colorFormat)
	{
		Core::Log(
		    Core::Severity::Info, kRender, "The swapchain's format is now {}, and was {}", int{format},
		    int{m_outputState.colorFormat});
		m_outputState.colorFormat = format;
		m_outputPipeline = m_pPipelines->Ask({"output", m_outputState, m_postLayout});
		m_pOverlayPrograms->SetColorFormat(*m_pPipelines, format);
		m_pPipelines->Require();
		if (m_outputFormatChanged)
			m_outputFormatChanged(format);
	}
	m_pOverlay->ReleaseTargets(m_pSwapchain->EncodesSrgb());
	RemakeWindowTargets();
	CreateUiStencil();
	CreateRenderFinishedSemaphores();
	m_pWindow->HasBeenResized(false);
	return true;
}


VkExtent2D Renderer::HalfExtent(bool second) const
{
	VkExtent2D extent = m_pSwapchain->GetExtents();
	const std::uint32_t first = std::max(extent.width / 2, 1u);
	extent.width = second ? std::max(extent.width - first, 1u) : first;
	return extent;
}


void Renderer::RemakeWindowTargets()
{
	m_pView->targets = {};
	m_pMean.reset();
	m_pView->targets.extent = m_halves ? HalfExtent(false) : m_pSwapchain->GetExtents();
	CreateTargets();
	WritePostSets();


	// The frame sets name the ambient access, the opaque copy and the copied depth, which are
	// targets: the copy is made again by the next frame with a refractive draw.
	for (ViewFrame &frame : m_pView->frames)
		WriteFrameSet(frame);
}


void Renderer::UpdateGrade(const entt::registry &sceneRegistry, double seconds)
{
	// The scene loader allows one.
	const auto view = sceneRegistry.view<const Scene::ColourGradeComponent>();
	const Scene::ColourGradeComponent *pGrade =
	    view.empty() ? nullptr : &view.get<const Scene::ColourGradeComponent>(view.front());
	const std::string_view path = pGrade != nullptr ? std::string_view{pGrade->lut} : "";
	if (path != m_gradePath)
	{
		m_gradeHandle =
		    path.empty() ? Resource::Held<ColourLut>{} : Resource::Held<ColourLut>{m_resources, path};
		m_gradePath = path;
		m_gradeReported = false;
		m_grade.SceneTableChanged();
	}
	GradeOffer scene{nullptr, m_gradePath};
	if (!path.empty())
		switch (m_resources.StatusOf(m_gradeHandle.Handle()))
		{
			case Resource::Status::Ready:
				scene.pLut = m_resources.TryGet(m_gradeHandle.Handle());
				scene.revision = m_resources.RevisionOf(m_gradeHandle.Handle());
				scene.strength = std::clamp(pGrade->strength, 0.0f, 1.0f);
				m_gradeReported = false;
				break;
			case Resource::Status::Failed:
				if (!m_gradeReported)
					Core::Log(
					    Core::Severity::Warning, kRender, "The scene's colour grade is not applied: {}",
					    m_resources.ErrorOf(m_gradeHandle.Handle()));
				m_gradeReported = true;
				break;
			default: scene.loading = true; break;
		}

	if (m_sequenceGradeWanted != m_sequenceGradePath)
	{
		m_sequenceGradeHandle = m_sequenceGradeWanted.empty()
		                            ? Resource::Held<ColourLut>{}
		                            : Resource::Held<ColourLut>{m_resources, m_sequenceGradeWanted};
		m_sequenceGradePath = m_sequenceGradeWanted;
		m_sequenceGradeReported = false;
		m_grade.SequenceTableChanged();
	}
	GradeOffer sequence{nullptr, m_sequenceGradePath};
	if (!m_sequenceGradePath.empty())
	{
		const Resource::Status status = m_resources.StatusOf(m_sequenceGradeHandle.Handle());
		if (status == Resource::Status::Failed && !m_sequenceGradeReported)
		{
			Core::Log(
			    Core::Severity::Warning, kRender, "The sequence's colour grade is not applied: {}",
			    m_resources.ErrorOf(m_sequenceGradeHandle.Handle()));
			m_sequenceGradeReported = true;
		}
		if (status == Resource::Status::Ready)
		{
			sequence.pLut = m_resources.TryGet(m_sequenceGradeHandle.Handle());
			sequence.revision = m_resources.RevisionOf(m_sequenceGradeHandle.Handle());
			sequence.strength = m_sequenceGradeStrength;
		}
	}

	const std::optional<float> blend =
	    pGrade != nullptr ? std::optional<float>{pGrade->blend} : std::nullopt;
	if (m_grade.Update(
	        *this, scene, blend, sequence, m_sequenceGradeWeight, static_cast<float>(seconds)))
		Core::Log(
		    Core::Severity::Info, kRender, "Colour grade '{}': {}, {} entries a side", m_gradePath,
		    scene.pLut->title.empty() ? "untitled" : scene.pLut->title, scene.pLut->size);
	RefreshGradeSet();
}


void Renderer::Replace(const ColourLut &lut, std::string_view name, bool keepAsFrom)
{
	GradeTable table = StageGradeTable(lut, name);
	if (keepAsFrom)
	{
		RetireGradeTable(std::move(m_gradeFrom));
		m_gradeFrom = std::move(m_gradeTo);
	}
	else
		RetireGradeTable(std::move(m_gradeTo));
	m_gradeTo = std::move(table);
}


void Renderer::ReplaceSequence(const ColourLut &lut, std::string_view name)
{
	GradeTable table = StageGradeTable(lut, name);
	RetireGradeTable(std::move(m_gradeSequence));
	m_gradeSequence = std::move(table);
}


Renderer::GradeTable Renderer::StageGradeTable(const ColourLut &lut, std::string_view name)
{
	GradeTable table;
	Buffer staging = Render::StageGrade(
	    *m_pDeviceContext, lut, "grade:" + std::string{name}, table.image, table.view);
	m_stagedGrades.push_back({table.image.handle, lut.size, std::move(staging)});
	m_view.gradeSetStale.fill(true);
	for (const std::unique_ptr<ViewState> &pView : m_otherViews)
		pView->gradeSetStale.fill(true);
	return table;
}


void Renderer::RetireGradeTable(GradeTable table)
{
	if (table.image.handle != VK_NULL_HANDLE)
		m_retired.push_back({m_frameNumber, std::move(table), {}});
}


void Renderer::RefreshGradeSet()
{
	if (!std::exchange(m_pView->gradeSetStale[m_pView->turn], false))
		return;
	VkDevice device = m_pDeviceContext->GetLogicalDevice();
	const std::array<std::uint32_t, 3> bindings{
	    kPostGradeFromBinding, kPostGradeFromBinding + 1, kPostGradeSequenceBinding};
	const std::array<VkDescriptorImageInfo, 3> infos{
	    {{m_linearSampler, m_gradeFrom.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL},
	     {m_linearSampler, m_gradeTo.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL},
	     {m_linearSampler, m_gradeSequence.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL}}};
	std::vector<VkWriteDescriptorSet> writes;
	for (std::size_t index = 0; index < infos.size(); ++index)
	{
		// The first tables are made before the others are there to name.
		if (infos[index].imageView == VK_NULL_HANDLE)
			continue;
		VkWriteDescriptorSet &write = writes.emplace_back();
		write.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
		write.dstSet = m_pView->postSets[m_pView->turn][kPostOutput];
		write.dstBinding = bindings[index];
		write.descriptorCount = 1;
		write.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
		write.pImageInfo = &infos[index];
	}
	vkUpdateDescriptorSets(device, static_cast<uint32_t>(writes.size()), writes.data(), 0, nullptr);
}


void Renderer::UpdateEnvironment(
    const entt::registry &sceneRegistry, bool sceneReplaced, const CameraView &camera,
    const std::vector<SceneDrawCommand> &draws)
{
	const Scene::SkyComponent *pSky = FindSky(sceneRegistry);
	std::optional<Scene::SkyComponent> sky;
	if (pSky != nullptr)
		sky = *pSky;

	// The sun and the bodies, as they are from the camera now. A body smaller on the sky
	// than a fifth of a texel of the capture is left out: it would light nothing.
	CaptureLight light;
	const SunView sun = FindSun(sceneRegistry, camera.position);
	if (sun.present)
	{
		light.sunDirection = glm::vec4{sun.direction, 1.0f};
		light.sunLight = glm::vec4{sun.color * sun.lux, static_cast<float>(sun.angularRadius)};
	}
	std::vector<std::pair<double, GpuCaptureBody>> bodies;
	for (const SceneDrawCommand &draw : draws)
	{
		if (draw.occluderRadius <= 0.0)
			continue;
		const double distance = glm::length(draw.bounds.centre);
		if (draw.occluderRadius < 0.003 * distance)
			continue;
		const glm::vec3 centre{draw.renderTransform[3]};
		const auto radius = static_cast<float>(draw.occluderRadius);
		GpuCaptureBody body;
		body.body.atmosphere = draw.atmosphere != nullptr
		                           ? PackAtmosphere(*draw.atmosphere, centre, radius)
		                           : PackAirless(centre, radius);
		if (draw.rings != nullptr)
			body.body.rings = PackRings(*draw.rings, draw.spinAxis);
		body.albedo = glm::vec4{draw.color, 1.0f};
		bodies.emplace_back(distance, body);
	}

	// Furthest first, and the draws' order behind that, so the list is the same from frame to frame;
	// the nearest kCaptureBodies, last, are the ones the bake draws, and so the ones compared.
	std::ranges::stable_sort(bodies, std::greater{}, &std::pair<double, GpuCaptureBody>::first);
	const std::size_t first = bodies.size() > kCaptureBodies ? bodies.size() - kCaptureBodies : 0;
	for (std::size_t index = first; index < bodies.size(); ++index)
		light.bodies.push_back(bodies[index].second);

	// A replaced scene is rebaked even when its sky is the same, so a reload proves the whole path:
	// a scene of another place loads another sky anyway. Otherwise the bodies are rebaked as they
	// move, but no more than every sixteen frames: easing the camera to another body turns the whole
	// sky, and a bake waits for the queue. A cut does not wait, or its mirrors would show the last
	// shot's sky.
	// With no sky the bake is black, whatever the sun and the bodies do.
	constexpr std::uint64_t kFramesBetweenBakes = 16;
	const bool due =
	    (m_pView->frameCut && !m_pView->lastCut) || m_frameNumber >= m_bakedFrame + kFramesBetweenBakes;
	const bool moved = sky && due && CaptureMoved(m_bakedLight, light);
	if (!sceneReplaced && sky == m_bakedSky && !moved && !m_environmentStale)
		return;
	m_pEnvironment->Bake(pSky, light);
	m_environmentStale = false;
	m_bakedSky = sky;
	m_bakedLight = std::move(light);
	m_bakedFrame = m_frameNumber;
	m_pProbes->Stir();

	// The bake waited for the queue, so neither slot's set is read by a submission in flight.
	for (ViewFrame &frame : m_pView->frames)
		WriteFrameSet(frame);
}


void Renderer::EnsureCapacity(
    Buffer &buffer, VkDeviceSize bytes, VkBufferUsageFlags usage, const char *name, MemoryUse use,
    VkDeviceSize most)
{
	if (bytes <= buffer.size && buffer.size <= most)
		return;

	// The slot's fence has been waited on, so no submission in flight reads this buffer or the
	// frame set that points at it; the set is rewritten before this frame records against it.
	// The deformed vertices alone the frame before may read still, as the last frame's (WriteMotions).
	const VkDeviceSize size = std::min(GrownCapacity(buffer.size, bytes), std::max(most, bytes));
	if (&buffer == &m_frames[m_currentFrame].deformed)
		m_retired.push_back({m_frameNumber, {}, std::move(buffer)});
	buffer = {};
	buffer = m_pDeviceContext->CreateBuffer(
	    size, usage, use,
	    std::string{name} + "-" + std::to_string(m_currentFrame) + "-" + std::to_string(size));
	WriteFrameSet(m_pView->Frame());
}


void Renderer::WriteFrame(
    ViewFrame &frame, const entt::registry &sceneRegistry, const CameraView &camera,
    const std::vector<SceneDrawCommand> &draws, double seconds)
{
	FrameUBO constants{};
	constants.view = RenderViewMatrix(camera);
	const VkExtent2D extent = m_pView->targets.extent;
	constants.projection = ReversedInfinitePerspective(
	    camera.verticalFov, static_cast<float>(extent.width) / static_cast<float>(extent.height),
	    camera.nearPlane);
	PlanHistory(constants, camera, seconds);
	PlanExposure(constants, sceneRegistry, seconds);
	const float pixelAngle =
	    2.0f * std::tan(camera.verticalFov * 0.5f) / static_cast<float>(std::max(extent.height, 1u));
	constants.environment = glm::vec4(
	    m_pEnvironment->GetMaxSpecularLevel(), pixelAngle, 0.0f, m_cinematicHair ? 1.0f : 0.0f);

	// The lens is checked once the frame's field of view gives its focal length. It is the window's
	// view's alone.
	const bool lensRefused = IsWindowView() && m_depthOfField > 0.0f &&
	                         !Post::LensSupported(m_fNumber, m_focus, constants.projection[1][1]);
	if (lensRefused && !m_lensRefused)
		Core::Log(
		    Core::Severity::Warning, kRender,
		    "Depth of field is not drawn: f/{} focused at {} m with a vertical field of view of {} "
		    "degrees is no real camera's lens (docs/rendering-effects.md, \"Depth of field\")",
		    m_fNumber, m_focus, glm::degrees(camera.verticalFov));
	if (IsWindowView())
	{
		m_lensRefused = lensRefused;

		// The debug views of the rays and of cost are drawn over the frame, and not over its copy.
		m_depthOfFieldShown = lensRefused || PaintsOver(m_debugView) ? 0.0f : m_depthOfField;
	}
	if (const Scene::SkyComponent *pSky = FindSky(sceneRegistry))
		constants.sky = PackSky(*pSky);

	// The grid spans the near plane to the cluster range, which has to be past it for the slices
	// to have any depth.
	const glm::vec2 viewport{static_cast<float>(extent.width), static_cast<float>(extent.height)};
	m_pView->frameClusterView.viewport = viewport;
	m_pView->frameClusterView.projectionScale = {
	    constants.projection[0][0], constants.projection[1][1]};
	m_pView->frameClusterView.nearPlane = camera.nearPlane;
	m_pView->frameClusterView.range = std::max(m_clusterRange, 2.0f * camera.nearPlane);
	constants.clusterDepth =
	    glm::vec4(m_pView->frameClusterView.nearPlane, m_pView->frameClusterView.range, 0.0f, 0.0f);
	constants.clusterTile = glm::vec4(ClusterTileSize(viewport), viewport);
	constants.wind = WindAt(kBreeze, camera.position, m_presentationTime);
	constants.lastWind = WindAt(kBreeze, camera.position, m_presentationTime - seconds);

	m_frameStats = {};
	m_frameStats.exposureValue = m_exposureShown;
	m_pModels->ReportShares(m_frameStats);
	m_frameStats.textureBytes = m_pMaterials->TextureBytes();
	m_frameStats.textureBudget = m_pMaterials->TextureBudget();
	m_pView->frameFrustum =
	    ViewFrustum(camera, double{viewport.x} / double{std::max(viewport.y, 1.0f)});
	const bool window = IsWindowView();
	constants.toShared = glm::vec4{glm::vec3{camera.position - m_view.cameraView.position}, 0.0f};
	if (window)
	{
		ZoneScopedN("render.canopy");
		WriteCanopy(m_frames[m_currentFrame], draws, camera);
	}
	if (!m_canopy.Empty())
	{
		constants.canopy = m_canopy.Squares(camera.position);
		constants.canopyBeside = {m_canopy.Beside(), m_canopy.Over(camera.position), 0.0f, 0.0f};
	}
	if (window)
	{
		if (m_pProbes->Place(sceneRegistry, camera.position, m_sceneGeneration.value_or(0)))
			for (ViewFrame &each : m_pView->frames)
				WriteFrameSet(each);
		PlanProbes(sceneRegistry, draws, camera);
	}
	PlaceShafts(sceneRegistry);
	WriteLights(frame, sceneRegistry, camera);
	if (window)
	{
		m_frameProbes = m_pProbes->Write(
		    m_currentFrame, camera.position, m_frameFillsProbes && m_probesReady,
		    UpkeepOf(m_probeUpdates));
		m_frameStats.probesTraced = m_pProbes->Traced();
	}
	constants.probes = {
	    m_frameProbes, m_pView->mirroredLights.size(), m_plantDetail == PlantDetail::High ? 1u : 0u};
	WriteDecals(frame, sceneRegistry, camera);
	constants.counts.x = static_cast<uint32_t>(m_pView->lightScratch.size());

	// No lit program knows of the views of cost, which are shown with no tonemap.
	constants.counts.y =
	    static_cast<uint32_t>(IsCostView(m_debugView) ? DebugView::Linear : m_debugView);
	if (window && IsCostView(m_debugView))
		constants.costs = m_pDeviceContext->GetBufferAddress(m_frames[m_currentFrame].costs.constants);
	WriteBodies(frame, draws);
	constants.counts.w = static_cast<uint32_t>(m_pView->bodyScratch.size());
	if (m_checkClusters && window)
	{
		frame.checkView = m_pView->frameClusterView;
		frame.checkViewMatrix = glm::mat3(constants.view);
		frame.checkLights = m_pView->lightScratch;
	}

	if (const SunView sun = FindSun(sceneRegistry, camera.position); sun.present)
	{
		constants.sunDirection = glm::vec4(glm::vec3{sun.direction}, 1.0f);
		constants.sunColorLux = glm::vec4(sun.color, sun.lux);
		const double solidAngle = 2.0 * std::numbers::pi * (1.0 - std::cos(sun.angularRadius));
		constants.sunDisc = glm::vec4(
		    static_cast<float>(std::cos(sun.angularRadius)), static_cast<float>(sun.angularRadius),
		    static_cast<float>(sun.lux / solidAngle), 0.0f);
	}
	PlanHaze(constants, sceneRegistry, camera, draws);
	ChooseRays(draws, camera);
	PlaceFarHills(constants, sceneRegistry, camera);
	PlanShafts(constants, sceneRegistry);
	constants.sunDisc.w = m_pView->frameSoftShadows ? 1.0f : 0.0f;
	constants.clusterDepth.z = m_pView->frameSoftLamps ? 1.0f : 0.0f;
	if (m_pView->frameRayShadows || (m_frameTracesProbes && window))
		constants.environment.z =
		    pixelAngle * (m_meshlets ? CutLiftPixels(m_lodThreshold) : kRayLiftPixels);
	if (m_pView->frameShadows)
	{
		for (std::uint32_t cascade = 0; cascade < kShadowMaps; ++cascade)
			constants.shadowMatrices[cascade] = m_pView->frameCascades.cascades[cascade].matrix;
		constants.shadowSplits = m_pView->frameCascades.Splits();
		constants.shadowTexels = m_pView->frameCascades.TexelSizes();
		const ShadowCascade &close = m_pView->frameCascades.cascades[kCloseShadowMap];
		constants.closeShadow = glm::vec4(close.split, close.texelSize, 0.0f, 0.0f);

		// Not in a frame that traces: a program with no ray variant would look up maps that are not
		// drawn.
		constants.counts.z = m_pView->frameRayShadows ? 0u : 1u;
		for (std::uint32_t cascade = 0; cascade < kShadowMaps; ++cascade)
			constants.meshletViews.at(1 + cascade) =
			    MakeCascadeMeshletView(m_pView->frameCascades.cascades[cascade], m_pView->frameLods);
	}
	constants.meshletViews[0] = MakeMeshletView(m_pView->chosenFrustum, m_pView->frameLods);
	constants.meshletAhead = {constants.meshletAhead.x, glm::vec3{m_pView->frameLods.from}};
	if (m_checkMeshlets && window)
		std::ranges::copy(constants.meshletViews, frame.meshletCheckViews.begin());

	constants.closeShadow.z = m_pView->pPlants->Distance();
	if (window)
		WriteDeforms(m_frames[m_currentFrame], draws);
	WriteEmitters(frame, sceneRegistry, camera, seconds);
	{
		ZoneScopedN("render.instances");
		WriteInstances(frame, draws);
	}

	// A glass in the water shows what is behind it with no surface between.
	if (m_pView->opaqueCopyLeveled)
		constants.underwater.deep.a = 0.0f;

	constants.glossy.x = static_cast<float>(m_pView->jitterIndex % Glsl::kGlossyTurns);
	if (m_pView->frameGlossy)
	{
		const GlossyQuality quality = GlossyQualityOf(m_paths.glossyLevel);
		constants.glossy.y = kGlossyReach;
		constants.glossy.z = static_cast<float>(quality.raySide);
		constants.glossy.w = static_cast<float>(quality.blurTaps);
	}
	if (window)
		WriteRays(m_frames[m_currentFrame], draws, pixelAngle);
	WriteOutlines(frame);

	// The camera's meshlets, if any, are drawn in two phases about this frame's pyramid, the first
	// against the one the last frame left, if it left one.
	m_pView->frameOcclusion = m_occlusionCulling && std::ranges::any_of(
	                                                    m_pView->viewBatches, [](const DrawBatch &batch)
	                                                    { return batch.key.meshlets; });
	const std::optional<ViewState::PyramidCamera> last =
	    std::exchange(m_pView->lastPyramid, std::nullopt);
	if (HoldsPyramid())
	{
		// By the one it is held by alone, so that the prepass's late phase has nothing left to draw.
		const ViewState::Held &held = *m_pView->held;
		m_pView->frameOcclusion = m_pView->frameOcclusion && held.pyramid;
		if (m_pView->frameOcclusion)
		{
			constants.pyramidLevels = m_pView->pyramidLevels.levels;
			constants.pyramids[0] = constants.pyramids[1] = MakePyramidView(
			    held.pyramid->camera, held.pyramid->projection, held.pyramid->camera,
			    m_pDeviceContext->GetBufferAddress(m_pView->frames[held.pyramidTurn].pyramid));
		}
	}
	else if (m_pView->frameOcclusion)
	{
		m_pView->lastPyramid = ViewState::PyramidCamera{camera, constants.projection};
		if (m_pView->held)
		{
			m_pView->held->pyramid = m_pView->lastPyramid;
			m_pView->held->pyramidTurn = m_pView->turn;
		}
		constants.pyramidLevels = m_pView->pyramidLevels.levels;
		constants.pyramids[0] = MakePyramidView(
		    camera, constants.projection, camera, m_pDeviceContext->GetBufferAddress(frame.pyramid));
		const ViewFrame &lastFrame = m_pView->frames[(m_pView->turn + 1) % kViewTurns];
		if (last)
			constants.pyramids[1] = MakePyramidView(
			    last->camera, last->projection, camera,
			    m_pDeviceContext->GetBufferAddress(lastFrame.pyramid));
	}

	// What this frame runs, now that the view's outlines are known.
	m_pView->frameAmbientOcclusion = m_ambientOcclusion && m_pView->ambientOcclusion;
	m_pView->frameGlows = std::ranges::any_of(
	    m_pView->outlineScratch, [](const GpuOutline &outline) { return outline.style.x != 0.0f; });
	constants.effects = glm::uvec4{
	    m_pView->frameAmbientOcclusion ? 1u : 0u,
	    static_cast<std::uint32_t>(m_pView->outlineScratch.size()), m_pView->frameGlows ? 1u : 0u,
	    m_pView->frameRayReflections ? 1u + static_cast<std::uint32_t>(m_pView->mirroredLights.size())
	                                 : 0u};
	m_frameStats.outlines = static_cast<std::uint32_t>(m_pView->outlineScratch.size());
	m_pDeviceContext->WriteBuffer(frame.constants, &constants, sizeof(constants));
}


void Renderer::WriteCanopy(
    FrameData &frame, const std::vector<SceneDrawCommand> &draws, const CameraView &camera)
{
	m_canopyTrees.clear();
	for (std::size_t index = 0; index < draws.size(); ++index)
	{
		const SceneDrawCommand &draw = draws[index];
		if (draw.model == nullptr || draw.model->m_canopy.area <= 0.0f)
			continue;
		CanopyTree tree =
		    Placed(draw.model->m_canopy, draw.renderTransform, static_cast<float>(draw.scale));

		// One coming in dims the light as it does.
		tree.area *= m_pView->drawFades[index];
		m_canopyTrees.push_back(tree);
	}
	const auto still = m_pView->pStills->Trees(!m_canopy.Stays(camera.position));
	if (m_canopy.Draw(camera.position, m_canopyTrees, still))
		++m_canopyVersion;
	if (m_canopy.Empty() || frame.canopyVersion == m_canopyVersion)
		return;
	const std::span<const std::byte> texels = m_canopy.Texels();
	if (frame.canopy.size < texels.size())
		frame.canopy = m_pDeviceContext->CreateBuffer(
		    texels.size(), VK_BUFFER_USAGE_TRANSFER_SRC_BIT, MemoryUse::Upload,
		    "canopy-" + std::to_string(m_currentFrame));
	m_pDeviceContext->WriteBuffer(frame.canopy, texels.data(), texels.size());
	frame.canopyVersion = m_canopyVersion;
}


void Renderer::PlanHistory(FrameUBO &constants, const CameraView &camera, double seconds)
{
	m_pView->frameView = {camera, m_pView->camera, constants.projection};
	const bool held = seconds <= 0.0 && !m_sample;
	const bool wasHeld = std::exchange(m_pView->lastHeld, held);
	m_pView->clockRuns = !held && !wasHeld;
	m_pView->lastImages = m_pView->lastView && m_pView->clockRuns;
	m_pView->frameHistory = m_pView->lastView && !m_pView->frameCut && m_pView->clockRuns;
	m_pView->jitterIndex = m_sample                ? m_sample->turn
	                       : m_pView->frameHistory ? m_pView->jitterIndex + 1
	                                               : 0;
	constants.meshletAhead.x = PagesAhead();
	PlanLens(camera);

	// The debug views of the rays and of cost are drawn over the frame, with nothing to smooth them.
	m_pView->jitter = PaintsOver(m_debugView) ? glm::vec2{0.0f}
	                  : MeansSamples()        ? SampleJitter(m_sample->index)
	                                          : TemporalJitter(m_pView->jitterIndex);
	if (MeansSamples() && IsWindowView())
		PlanMean(camera, seconds);
	const VkExtent2D extent = m_pView->targets.extent;
	constants.projection = Jittered(
	    constants.projection, m_pView->jitter,
	    {static_cast<float>(extent.width), static_cast<float>(extent.height)});
}


void Renderer::NoteCut(ViewState &view)
{
	view.lastCut = view.frameCut;
	if (!view.lastView || view.lastView->entity != view.camera)
	{
		view.lastStep.reset();
		view.frameCut = view.lastView.has_value();
		return;
	}
	const CameraView &last = view.lastView->camera;
	view.frameCut = PictureCut(last, view.cameraView, view.seconds);
	if (view.seconds <= 0.0)
		return;
	const CameraStep step = StepBetween(last, view.cameraView, view.seconds);
	view.frameCut = view.frameCut || (view.lastStep && CameraLeapt(*view.lastStep, step));

	// What a cut moved it by is no speed to hold the next frame to.
	view.lastStep = view.frameCut ? std::nullopt : std::optional{step};
}


void Renderer::PlanLens(const CameraView &camera)
{
	// Many frames' mean has the shutter's blur of itself (docs/recording.md).
	const bool blurs = (IsWindowView() || m_pView->half) && m_pView->frameHistory && !MeansSamples() &&
	                   m_debugView == DebugView::Shaded;
	m_pView->shutter = blurs ? std::max(camera.shutter, m_motionBlur ? kPlayShutter : 0.0f) : 0.0f;
	m_pView->flares = m_debugView == DebugView::Shaded && m_bloom > 0.0f ? camera.flares : 0.0f;
}


void Renderer::SetExposure(float value, float share)
{
	if (!(value >= Scene::kLeastExposureValue && value <= Scene::kMostExposureValue))
		throw std::invalid_argument(
		    std::format(
		        "An exposure value is from {} to {}, not {}", Scene::kLeastExposureValue,
		        Scene::kMostExposureValue, value));
	m_heldExposure = value;
	m_exposureShare = std::clamp(share, 0.0f, 1.0f);
}


void Renderer::PlanExposure(FrameUBO &constants, const entt::registry &sceneRegistry, double seconds)
{
	// The scene loader allows one.
	Scene::ExposureComponent scene;
	for (const auto [entity, exposure] : sceneRegistry.view<const Scene::ExposureComponent>().each())
		scene = exposure;
	const bool changed = m_pView->sceneExposure != scene;
	m_pView->sceneExposure = scene;
	const bool adapts = scene.least < scene.most;

	// Nothing adapts over a frame the clock was held in, so a fixed-step run adapts by the same frames
	// however many it held it for while it loaded.
	const bool wasMetered = std::exchange(
	    m_pView->frameMeters,
	    adapts && (m_debugView == DebugView::Shaded || m_debugView == DebugView::Linear));
	const bool follows = adapts && !changed && wasMetered && m_pView->clockRuns;

	// A cut is no movement of an eye: the shot starts at what its own first frame is metered at, which
	// the next frame that can follow takes up, unless the shot has it as an eye would.
	if (m_pView->frameCut)
		m_pView->exposureUnsettled = adapts && !m_pView->cameraView.eyeAdapts;
	const bool settles = m_pView->exposureUnsettled && !m_pView->frameCut && follows;
	if (settles)
		m_pView->exposureUnsettled = false;
	constexpr double kAtOnceSeconds = 1.0e6;

	// One held is the window's: a screen's view sees by what is before it.
	const float share = IsWindowView() || m_pView->half ? m_exposureShare : 0.0f;
	constants.exposing = {
	    adapts ? 0.0f : ExposureOf(std::lerp(scene.value, m_heldExposure, share)), m_heldExposure,
	    share, follows ? static_cast<float>(settles ? kAtOnceSeconds : seconds) : 0.0f};
	constants.exposureRange = {scene.value, scene.least, scene.most, adapts && !changed ? 0.0f : 1.0f};
}


void Renderer::WriteMotions(ViewFrame &frame, const std::vector<SceneDrawCommand> &draws)
{
	// The view's instances are the first of the frame's (WriteInstances).
	const std::size_t count = std::min(m_pView->viewInstances, m_pView->instanceDraws.size());
	m_motionScratch.resize(std::max<std::size_t>(count, 1));
	m_workers.ParallelFor(
	    count, kDrawsAChunk,
	    [&](std::size_t begin, std::size_t end)
	    {
		    for (std::size_t instance = begin; instance < end; ++instance)
		    {
			    const std::uint32_t drawIndex = m_pView->instanceDraws[instance] & ~kOutgoingLevel;
			    const EntityLod &last = m_pView->previousLods[drawIndex];
			    GpuInstanceMotion &motion = m_motionScratch[instance];
			    motion = {.lastModel = draws[drawIndex].renderTransform};
			    if (!m_pView->frameHistory || last.level == kNoLevel)
				    continue;
			    motion.lastModel = m_pView->lastTransforms[last.place];
			    if (last.drawnModel == draws[drawIndex].model->m_serial)
			    {
				    motion.firstVertex = m_pView->lastDeforms[last.place].firstVertex;
				    motion.vertices = m_pView->lastDeforms[last.place].vertices;
			    }
			    const MaterialBinding *pMaterial = m_pView->drawMaterials[drawIndex];
			    motion.frames = kWholeHistory;
			    if (pMaterial != nullptr && pMaterial->screen != kNoTexture &&
			        m_pScreens->Draws(pMaterial->screen))
				    motion.frames = kRedrawnHistory;
			    else if (pMaterial != nullptr && pMaterial->restless)
				    motion.frames = kRestlessHistory;
		    }
	    });

	GpuMotions header;
	if (m_pView->frameHistory)
		header.lastViewProjection =
		    m_pView->lastView->projection * RenderViewMatrix(m_pView->lastView->camera);
	header.jitter = {
	    m_pView->jitter, m_pView->frameHistory ? kWholeHistory : 0.0f,
	    m_pView->frameLightJumped ? 1.0f : 0.0f};
	if (m_pView->frameHistory)
		header.gone = GoneBounds();
	const VkDeviceSize bytes = m_motionScratch.size() * sizeof(GpuInstanceMotion);
	const std::size_t all =
	    m_pView->stillInstances != 0
	        ? std::max<std::size_t>(m_pView->instanceDraws.size(), 1) + m_pView->stillInstances
	        : m_motionScratch.size();
	EnsureCapacity(
	    frame.motions, sizeof(header) + (all * sizeof(GpuInstanceMotion)), kInstanceUsage, "motions");
	m_pDeviceContext->WriteBuffer(frame.motions, &header, sizeof(header));
	m_pDeviceContext->WriteBuffer(frame.motions, m_motionScratch.data(), bytes, sizeof(header));
	if (frame.lastDeformed != m_frames[(m_currentFrame + 1) % kFramesInFlight].deformed.handle)
		WriteFrameSet(frame);

	for (const StillRenderer::View &view : m_pView->stillViews)
	{
		StillRenderer::Target target{
		    .instances = m_pDeviceContext->GetBufferAddress(frame.instances),
		    .firstObject = static_cast<std::uint32_t>(draws.size()),
		    .history = m_pView->frameHistory};
		if (view.which == 0)
		{
			target.motions = m_pDeviceContext->GetBufferAddress(frame.motions) + sizeof(header);
			target.lifts = m_pDeviceContext->GetBufferAddress(frame.stillLifts) + sizeof(GpuStillLifts);
		}
		m_pView->pStills->Write(view, target);
	}

	m_pView->lastView = m_pView->frameView;
	m_pView->lastDeforms = m_pView->deformRanges;
	m_pView->lastTransforms.resize(draws.size());
	std::ranges::transform(draws, m_pView->lastTransforms.begin(), &SceneDrawCommand::renderTransform);
	m_pView->lastBounds.resize(draws.size());
	std::ranges::transform(draws, m_pView->lastBounds.begin(), &SceneDrawCommand::bounds);
}


void Renderer::TakeOutParticleLight(const std::vector<SceneDrawCommand> &draws)
{
	m_pView->lightAlone.assign(m_pView->emitterDraws.size(), 0);
	m_pView->frameParticleLight = false;
	if (m_debugView != DebugView::Shaded)
		return;
	const glm::vec2 viewport{
	    static_cast<float>(m_pView->targets.extent.width),
	    static_cast<float>(m_pView->targets.extent.height)};
	const auto onScreen = [&](const Math::DSphere &bounds)
	{
		return ScreenBounds(
		    m_pView->frameView.camera, m_pView->frameView.projection, bounds.centre, bounds.radius,
		    viewport);
	};
	const auto overlap = [](const glm::vec4 &a, const glm::vec4 &b)
	{ return a.x < b.z && b.x < a.z && a.y < b.w && b.y < a.w; };

	// From the nearest back, so what a thing may be behind is known by then.
	std::vector<glm::vec4> &nearer = m_nearerScratch;
	nearer.clear();
	for (const SortedBatch &sorted : std::views::reverse(m_pView->transparentBatches))
	{
		if (!sorted.particles)
		{
			for (std::uint32_t index = 0; index < sorted.batch.instanceCount; ++index)
				nearer.push_back(onScreen(
				    draws[m_pView->instanceDraws[sorted.batch.firstInstance + index] & ~kOutgoingLevel]
				        .bounds));
			continue;
		}
		const EmitterDraw &emitter = m_pView->emitterDraws[sorted.emitter];
		const glm::vec4 bounds = onScreen(emitter.bounds);
		if (emitter.gpu.layering.z != 0.0f && emitter.gpu.shape.w == 0.0f &&
		    emitter.gpu.albedo.a == 0.0f && emitter.gpu.picture.z == 0u &&
		    std::ranges::none_of(
		        nearer, [&](const glm::vec4 &other) { return overlap(other, bounds); }))
		{
			m_pView->lightAlone[sorted.emitter] = 1;
			m_pView->frameParticleLight = true;
		}
		else
			nearer.push_back(bounds);
	}
}


std::array<glm::vec4, kMostGone> Renderer::GoneBounds()
{
	// A scene whose draws have not changed has every one of them at its place. Of still things the GPU
	// chose, StillRenderer says which are gone.
	std::array<glm::vec4, kMostGone> gone{};
	const std::vector<Math::DSphere> stills = m_pView->pStills->Gone();
	const auto isDrawn = [](const EntityLod &entry) { return entry.level != kNoLevel; };
	const auto drawn = std::ranges::count_if(m_pView->lastEntityLods, isDrawn);
	const bool same = std::ranges::count_if(m_pView->previousLods, isDrawn) == drawn;
	if (same && stills.empty())
		return gone;

	m_goneScratch.assign(m_pView->lastEntityLods.size(), same ? 0 : 1);
	for (const EntityLod &entry : m_pView->previousLods)
		if (isDrawn(entry))
			m_goneScratch[entry.place] = 0;
	const glm::vec2 viewport{
	    static_cast<float>(m_pView->targets.extent.width),
	    static_cast<float>(m_pView->targets.extent.height)};
	const auto area = [](const glm::vec4 &on) { return (on.z - on.x) * (on.w - on.y); };
	const auto leave = [&](const Math::DSphere &bounds)
	{
		const glm::vec4 on = ScreenBounds(
		    m_pView->lastView->camera, m_pView->lastView->projection, bounds.centre, bounds.radius,
		    viewport);

		// The largest are kept: the rest go as what the samples miss does, over a turn of the jitter.
		const auto least = std::ranges::min_element(gone, {}, area);
		if (area(on) > area(*least))
			*least = on;
	};
	for (std::size_t place = 0; place < m_pView->lastEntityLods.size(); ++place)
		if (m_goneScratch[place] != 0 && isDrawn(m_pView->lastEntityLods[place]) &&
		    !m_pView->pStills->Holds(EntityOf(m_pView->lastEntityLods[place].key)))
			leave(m_pView->lastBounds[place]);
	std::ranges::for_each(stills, leave);
	return gone;
}


void Renderer::WriteDeforms(FrameData &frame, const std::vector<SceneDrawCommand> &draws)
{
	// The deformed vertices take what the geometry budget leaves past its fixed share, a buffer for
	// each frame in flight; the models' finer levels give way to them (ModelCache::LoadLevels).
	const std::uint64_t budget = m_frameStats.geometryBudget;
	const std::uint64_t fixed = m_pModels->FixedBytes();
	const std::uint64_t room = budget > fixed ? budget - fixed : 0;
	const std::uint64_t slotBytes = room / kFramesInFlight;
	const auto mostVertices = static_cast<std::uint32_t>(
	    std::min<std::uint64_t>(slotBytes / sizeof(GpuDeformedVertex), kMaxDeformedVertices));
	std::uint32_t maxVertices = mostVertices;
	if ((fixed > budget) != m_overBudget)
	{
		m_overBudget = fixed > budget;
		if (m_overBudget)
			Core::Log(
			    Core::Severity::Error, kRender,
			    "the geometry budget of {:.2f} MiB is exceeded: the scene's coarsest levels, meshlet "
			    "buffers and page pool take {:.2f} MiB, which none give up",
			    static_cast<double>(budget) / static_cast<double>(Core::kMebibyte),
			    static_cast<double>(fixed) / static_cast<double>(Core::kMebibyte));
	}

	std::vector<glm::mat4> palette;
	if (m_pView->frameRays)
		maxVertices = std::min(maxVertices, m_pRays->PlanLevels(m_pView->drawLods, room));
	std::uint32_t vertices =
	    PlanDeforms(draws, m_pView->drawLods, maxVertices, m_pView->deformRanges, palette);

	// Instances leave the rays before a draw stops deforming: where the coarsest levels do not fit
	// beside the structures, the vertices have all the room and the structures what is left of it
	// (WriteRays).
	if (maxVertices != mostVertices &&
	    std::ranges::find(m_pView->deformRanges, DeformGiveWay::Rest, &DeformRange::giveWay) !=
	        m_pView->deformRanges.end())
	{
		const std::vector<DeformRange> coarsest = std::exchange(m_pView->deformRanges, {});
		palette.clear();
		maxVertices = mostVertices;
		vertices = PlanDeforms(draws, m_pView->drawLods, maxVertices, m_pView->deformRanges, palette);
		for (std::size_t index = 0; index < draws.size(); ++index)
			if (coarsest[index].giveWay != DeformGiveWay::None &&
			    m_pView->deformRanges[index].giveWay == DeformGiveWay::None &&
			    draws[index].model->m_lods.size() > 1)
				m_pView->deformRanges[index].giveWay = DeformGiveWay::Coarser;
	}
	for (std::size_t index = 0; index < draws.size() && !m_restDrawReported; ++index)
	{
		const SceneDrawCommand &draw = draws[index];
		const DeformRange &range = m_pView->deformRanges[index];
		if (draw.model == nullptr || !draw.Deformed() || range.vertices != 0 ||
		    range.giveWay != DeformGiveWay::None)
			continue;
		m_restDrawReported = true;
		Core::Log(
		    Core::Severity::Warning, kRender,
		    "deformed model {} is drawn at rest: its pose is not its rig's, or it is past the {} "
		    "vertices a draw or {} joints a frame that the deform pass takes; reported once",
		    draw.model->Name(), kMaxDeformDrawVertices, kMaxPaletteJoints);
	}
	ReportGivenWay(draws);
	for (ViewState *pView : m_drawnViews)
		ShareDeforms(*pView, maxVertices, palette, vertices);

	// At least one of each, so the buffers the frame set names are never empty.
	if (palette.empty())
		palette.emplace_back(1.0f);
	EnsureCapacity(
	    frame.joints, palette.size() * sizeof(glm::mat4), VK_BUFFER_USAGE_STORAGE_BUFFER_BIT,
	    "joint-palette");
	m_pDeviceContext->WriteBuffer(frame.joints, palette.data(), palette.size() * sizeof(glm::mat4));
	EnsureCapacity(
	    frame.deformed, VkDeviceSize{std::max(vertices, std::uint32_t{1})} * sizeof(GpuDeformedVertex),
	    VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | m_pDeviceContext->StructureInputUsage(),
	    "deformed-vertices", MemoryUse::Device,
	    VkDeviceSize{std::max(maxVertices, std::uint32_t{1})} * sizeof(GpuDeformedVertex));

	const auto deformed = [](const std::vector<DeformRange> &ranges)
	{
		return static_cast<std::uint32_t>(std::ranges::count_if(
		    ranges, [](const DeformRange &range) { return range.vertices != 0; }));
	};
	m_frameStats.deformedDraws = deformed(m_pView->deformRanges);
	for (const ViewState *pView : m_drawnViews)
		m_frameStats.deformedDraws += deformed(pView->ownDeforms);
	m_frameStats.deformedVertices = vertices;
	for (const FrameData &slot : m_frames)
		m_frameStats.deformedBytes += slot.deformed.size;
	m_rayRoom = room > m_frameStats.deformedBytes ? room - m_frameStats.deformedBytes : 0;
}


void Renderer::ShareDeforms(
    ViewState &view, std::uint32_t most, std::vector<glm::mat4> &palette, std::uint32_t &vertices) const
{
	const std::vector<SceneDrawCommand> &draws = view.drawCollection.draws;
	const std::vector<SceneDrawCommand> &shared = m_view.drawCollection.draws;
	view.deformRanges.assign(draws.size(), {});
	view.ownDeforms.clear();

	// The window's posed draws by their keys, made for the first that is not at its own place there.
	std::unordered_map<std::uint64_t, std::size_t> places;
	const auto placeOf = [&](std::size_t index)
	{
		const std::uint64_t key = DrawKey(draws[index]);
		if (index < shared.size() && DrawKey(shared[index]) == key)
			return index;
		if (places.empty())
			for (std::size_t place = 0; place < shared.size(); ++place)
				if (shared[place].pose != nullptr)
					places.emplace(DrawKey(shared[place]), place);
		const auto found = places.find(key);
		return found != places.end() ? found->second : shared.size();
	};
	std::vector<std::size_t> own;
	std::vector<SceneDrawCommand> ownDraws;
	std::vector<std::uint32_t> ownLods;
	for (std::size_t index = 0; index < draws.size(); ++index)
	{
		if (draws[index].model == nullptr || draws[index].pose == nullptr)
			continue;
		const std::size_t place = placeOf(index);
		if (place < shared.size() && shared[place].model == draws[index].model &&
		    m_view.drawLods[place] <= view.drawLods[index])
		{
			view.deformRanges[index] = m_view.deformRanges[place];
			if (view.deformRanges[index].vertices != 0)
				view.drawLods[index] = m_view.drawLods[place];
			continue;
		}
		own.push_back(index);
		ownDraws.push_back(draws[index]);
		ownLods.push_back(view.drawLods[index]);
	}
	if (own.empty())
		return;
	const std::uint32_t taken =
	    PlanDeforms(ownDraws, ownLods, most - std::min(most, vertices), view.ownDeforms, palette);
	for (std::size_t index = 0; index < own.size(); ++index)
	{
		view.ownDeforms[index].firstVertex += vertices;
		view.deformRanges[own[index]] = view.ownDeforms[index];
		view.drawLods[own[index]] = ownLods[index];
	}
	vertices += taken;
}


void Renderer::WriteRays(
    const FrameData &frame, const std::vector<SceneDrawCommand> &draws, float pixelAngle)
{
	if (!m_pRays)
		return;
	if (!m_pView->frameRays)
	{
		m_pRays->Rest();
		return;
	}

	// What the view draws by its indexed triangles, every pixel of them: at one level, wholly faded in.
	std::vector<std::uint32_t> whole(draws.size(), RayScene::kNotDrawnWhole);
	for (const DrawBatch &batch : m_pView->viewBatches)
		for (std::uint32_t index = 0; index < batch.instanceCount; ++index)
			if (const std::uint32_t draw = m_pView->instanceDraws[batch.firstInstance + index];
			    !batch.key.meshlets && (draw & kOutgoingLevel) == 0 &&
			    m_pView->drawFromLods[draw] == kNoLevel && m_pView->drawFades[draw] >= 1.0f &&
			    draws[draw].dither == glm::vec2{0.0f, 1.0f})
				whole[draw] = batch.key.lod;

	// How far off each draw ambient occlusion's rays start, whose pixels know their draw and not which
	// of its instances: while it changes its level, or is drawn by its tree's parts, by the further of
	// the two.
	std::vector<glm::vec2> lifts(draws.size());
	if (m_pView->frameRayOcclusion)
		m_workers.ParallelFor(
		    draws.size(), kDrawsAChunk,
		    [&](std::size_t begin, std::size_t end)
		    {
			    for (std::size_t index = begin; index < end; ++index)
			    {
				    const auto draw = static_cast<std::uint32_t>(index);
				    lifts[draw] = {
				        std::max(
				            DrawStray(draws[draw], draw, false),
				            m_pView->drawFromLods[draw] != kNoLevel ||
				                    m_pView->drawLevelFades[draw] < 1.0f
				                ? DrawStray(draws[draw], draw, true)
				                : 0.0f),
				        pixelAngle * (m_pView->drawMeshlets[draw] ? CutLiftPixels(m_lodThreshold)
				                                                  : kRayLiftPixels)};
			    }
		    });

	// The still things' as DrawStray has a draw's.
	glm::vec2 stillLift{0.0f};
	if (m_pView->frameRayOcclusion)
	{
		const Model *pModel = nullptr;
		float stray = 0.0f;
		for (const StillRenderer::Run *pRun : m_pView->pStills->Runs())
		{
			if (std::exchange(pModel, pRun->model) != pRun->model)
				stray = pRun->look.pPictures != nullptr || pRun->look.parts
				            ? std::max(pModel->m_grain, m_pRays->StrayOf(*pModel))
				            : m_pRays->StrayOf(*pModel);
			stillLift = glm::max(
			    stillLift, {stray * static_cast<float>(m_pView->pStills->LargestScale(*pRun)),
			                pixelAngle * CutLiftPixels(m_lodThreshold)});
		}
	}
	m_pRays->SetObjects(m_outputSampler, m_pView->targets.objectIds.view);
	m_pRays->Write(
	    m_currentFrame, draws, m_pView->drawLods, whole, lifts, stillLift, m_pView->deformRanges,
	    frame.deformed, m_materialParameters, m_pView->frameTowardsSun,
	    m_pView->frameLightsCast || m_pView->frameRayReflections || m_frameTracesProbes ||
	        !m_otherViews.empty(),
	    m_rayRoom);
	m_pRays->Report(m_frameStats);
	m_pView->pStills->Trace(m_pRays->Stills());
}


void Renderer::ReportGivenWay(const std::vector<SceneDrawCommand> &draws)
{
	std::vector<GivenWay> givenWay;
	for (std::size_t index = 0; index < draws.size(); ++index)
	{
		const DeformGiveWay way = m_pView->deformRanges[index].giveWay;
		if (way == DeformGiveWay::None)
			continue;
		const Model *const pModel = draws[index].model;
		auto found = std::ranges::find(givenWay, pModel, &GivenWay::model);
		if (found == givenWay.end())
			found = givenWay.insert(givenWay.end(), GivenWay{pModel, std::string{pModel->Name()}});
		++(way == DeformGiveWay::Coarser ? found->coarser : found->rest);
		++(way == DeformGiveWay::Coarser ? m_frameStats.deformedCoarser : m_frameStats.deformedAtRest);
	}
	for (const GivenWay &now : givenWay)
		if (const auto last = std::ranges::find(m_givenWay, now.model, &GivenWay::model);
		    last == m_givenWay.end() || *last != now)
			Core::Log(
			    Core::Severity::Info, kRender,
			    "model {}: {} draws deform a coarser level and {} are drawn at rest, for the geometry "
			    "budget",
			    now.name, now.coarser, now.rest);
	for (const GivenWay &last : m_givenWay)
		if (std::ranges::find(givenWay, last.model, &GivenWay::model) == givenWay.end())
			Core::Log(
			    Core::Severity::Info, kRender, "model {}: its draws deform the levels they are given",
			    last.name);
	m_givenWay = std::move(givenWay);
}


void Renderer::WriteOutlines(ViewFrame &frame)
{
	// At least one entry, so the buffer the frame set names is never empty.
	const std::size_t count = std::max<std::size_t>(m_pView->outlineScratch.size(), 1);
	const VkDeviceSize bytes = count * sizeof(GpuOutline);
	EnsureCapacity(frame.outlines, bytes, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, "outlines");
	if (!m_pView->outlineScratch.empty())
		m_pDeviceContext->WriteBuffer(frame.outlines, m_pView->outlineScratch.data(), bytes);
}


void Renderer::CollectEmitters(const entt::registry &sceneRegistry)
{
	m_fieldInputs.clear();
	for (const auto [entity, field, world] :
	     sceneRegistry
	         .view<const Scene::ForceFieldComponent, const Scene::WorldTransformComponent>(
	             entt::exclude<Scene::HiddenComponent>)
	         .each())
		if (field.active)
			m_fieldInputs.push_back(Scene::FieldAt(field, world.matrix, m_presentationTime));

	m_emitterInputs.clear();
	const auto emitters =
	    sceneRegistry.view<const Scene::ParticleEmitterComponent, const Scene::WorldTransformComponent>(
	        entt::exclude<Scene::HiddenComponent>);
	for (const auto [entity, emitter, world] : emitters.each())
	{
		const entt::entity frameEntity = ParticleFrame(sceneRegistry, entity, emitter);
		m_emitterInputs.push_back(
		    {entt::to_integral(entity), &emitter, world.matrix, entt::to_integral(frameEntity),
		     sceneRegistry.get<Scene::WorldTransformComponent>(frameEntity).matrix, std::nullopt});
	}
	for (EmitterInput &input : m_emitterInputs)
		if (input.emitter->leavesIn != entt::null)
			if (const auto into = std::ranges::find(
			        m_emitterInputs, entt::to_integral(input.emitter->leavesIn), &EmitterInput::key);
			    into != m_emitterInputs.end())
				input.leavesIn = static_cast<std::size_t>(into - m_emitterInputs.begin());
}


void Renderer::WriteEmitters(
    ViewFrame &frame, const entt::registry &sceneRegistry, const CameraView &camera, double seconds)
{
	if (!IsWindowView())
	{
		// The window's, which were stepped by its camera, from this one's.
		m_pView->emitterDraws = m_view.emitterDraws;
		const glm::dvec3 apart = m_view.cameraView.position - camera.position;
		m_emitterScratch.clear();
		for (EmitterDraw &draw : m_pView->emitterDraws)
		{
			draw.gpu.frameToRender[3] += glm::vec4{glm::vec3{apart}, 0.0f};
			draw.bounds.centre += apart;
			m_emitterScratch.push_back(draw.gpu);
		}
		const VkDeviceSize bytes = m_emitterScratch.size() * sizeof(GpuEmitter);
		EnsureCapacity(frame.emitters, bytes, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, "emitters");
		if (bytes != 0)
			m_pDeviceContext->WriteBuffer(frame.emitters, m_emitterScratch.data(), bytes);
		return;
	}
	CollectEmitters(sceneRegistry);
	m_pView->emitterDraws.clear();
	m_particlePool.Update(
	    m_emitterInputs, camera.position, seconds, m_pView->emitterDraws, m_fieldInputs);
	if (m_particlePool.Refused() != 0 && !m_particlesRefused)
	{
		// Once a run: a scene that does not fit does not fit every frame.
		m_particlesRefused = true;
		Core::Log(
		    Core::Severity::Warning, kRender,
		    "{} particle emitters are not drawn: the pool's {} slots are taken ({} in use)",
		    m_particlePool.Refused(), m_particlePool.Slots(), m_particlePool.UsedSlots());
	}
	m_frameStats.emitters = static_cast<std::uint32_t>(m_pView->emitterDraws.size());
	m_frameStats.particleSlots = m_particlePool.UsedSlots();

	m_emitterScratch.clear();
	m_frameLandings = false;
	PlanDebris(m_frames[m_currentFrame]);
	for (EmitterDraw &draw : m_pView->emitterDraws)
	{
		if (const auto picture = m_particlePictures.find(draw.emitter->material);
		    picture != m_particlePictures.end() && picture->second)
		{
			const auto [offset, volume, plain] = *picture->second;
			if (!draw.emitter->ribbon)
				draw.gpu.picture = {
				    draw.gpu.picture.x, offset, volume ? kParticleVolume : kParticlePicture,
				    m_fineSmoke ? 1u : 0u};
			else if (plain)
				draw.gpu.picture = {draw.gpu.picture.x, offset, kParticleRibbon, 1u};
			else if (!std::exchange(m_ribbonRefused, true))
				Core::Log(
				    Core::Severity::Warning, kRender,
				    "material '{}' is laid along no ribbon: that takes one flat picture and no heat",
				    draw.emitter->material);
			// A volume is a box as wide as a picture, whose corners are out of a sphere so wide.
			if (volume)
				draw.bounds.radius *= std::numbers::sqrt3;
		}
		else if (draw.emitter->ribbon && draw.emitter->material.empty())
			draw.gpu.picture.z = kParticleRibbon;
		const glm::vec4 glow =
		    GlowWith(sceneRegistry, draw.emitter->glowsWith, {m_presentationTime, m_reduceFlashing});
		draw.gpu.colorStart *= glow;
		draw.gpu.colorEnd *= glow;
		for (GpuParticlePoint &point : draw.gpu.points)
			point.color *= glow;
		m_emitterScratch.push_back(draw.gpu);
		m_frameLandings = m_frameLandings || Lands(draw);
	}
	const VkDeviceSize bytes = m_emitterScratch.size() * sizeof(GpuEmitter);
	EnsureCapacity(frame.emitters, bytes, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, "emitters");
	if (bytes != 0)
		m_pDeviceContext->WriteBuffer(frame.emitters, m_emitterScratch.data(), bytes);
	const std::span<const Scene::GpuField> fields = m_particlePool.Fields();
	EnsureCapacity(
	    m_frames[m_currentFrame].fields, fields.size_bytes(), VK_BUFFER_USAGE_STORAGE_BUFFER_BIT,
	    "fields");
	if (!fields.empty())
		m_pDeviceContext->WriteBuffer(
		    m_frames[m_currentFrame].fields, fields.data(), fields.size_bytes());
}


void Renderer::SelectLods(const std::vector<SceneDrawCommand> &draws)
{
	// The per-draw vectors are resized, not cleared and filled, so the caller does not write every
	// entry before the workers do: within a vector's capacity it writes only the entries it grows by,
	// which resize value-initialises, and past it the reallocation moves the rest too. The workers then
	// write every draw's entry, and the serial passes after them, on the caller, rewrite the fade and
	// level of each draw that cannot fade or change its level by dithering, and read every draw's for
	// the occluders (Jobs::WorkerPool).
	m_pView->drawLods.resize(draws.size());
	m_pView->drawWants.resize(draws.size());
	m_pView->drawFades.resize(draws.size());
	m_pView->drawFromLods.resize(draws.size());
	m_pView->drawLevelFades.resize(draws.size());
	m_pView->occluders.clear();
	m_pView->lastEntityLods.swap(m_pView->entityLods);
	m_pView->entityLods.resize(draws.size());

	const auto drawn = [&](std::size_t drawIndex)
	{ return draws[drawIndex].model != nullptr && !draws[drawIndex].model->m_lods.empty(); };

	// Last frame's entry of each draw: the level it wanted, which SelectLod keeps only where it is
	// within the band, when it was first drawn, and the level it drew and was cross-fading from. A
	// scene that has not changed draws its meshes in the same order, so these are at the draw's own
	// place; one that has finds the rest by key, in last frame's entries sorted, only then.
	std::vector<EntityLod> &previous = m_pView->previousLods;
	std::vector<std::uint8_t> &moved = m_pView->lodsMoved;
	const EntityLod notDrawn{.level = kNoLevel, .shown = ViewState::kNotShown};
	previous.resize(draws.size());
	moved.resize(draws.size());
	m_workers.ParallelFor(
	    draws.size(), kDrawsAChunk,
	    [&](std::size_t begin, std::size_t end)
	    {
		    for (std::size_t drawIndex = begin; drawIndex < end; ++drawIndex)
		    {
			    previous[drawIndex] = notDrawn;
			    moved[drawIndex] = 0;
			    if (!drawn(drawIndex))
			    {
				    m_pView->entityLods[drawIndex] = {};
				    continue;
			    }
			    const std::uint64_t key = DrawKey(draws[drawIndex]);
			    const std::uint64_t model = (draws[drawIndex].part & kLevelGroupPart) != 0
			                                    ? 0
			                                    : draws[drawIndex].model->m_serial;
			    m_pView->entityLods[drawIndex].key = key;
			    m_pView->entityLods[drawIndex].model = model;
			    m_pView->entityLods[drawIndex].place = static_cast<std::uint32_t>(drawIndex);
			    if (drawIndex < m_pView->lastEntityLods.size() &&
			        m_pView->lastEntityLods[drawIndex].key == key &&
			        m_pView->lastEntityLods[drawIndex].model == model)
				    previous[drawIndex] = m_pView->lastEntityLods[drawIndex];
			    else
				    moved[drawIndex] = 1;
		    }
	    });
	if (std::ranges::any_of(moved, [](std::uint8_t value) { return value != 0; }))
	{
		const auto byKey = [](const EntityLod &entry) { return entry.key; };
		m_pView->sortedLastLods.clear();
		for (const EntityLod &entry : m_pView->lastEntityLods)
			if (entry.level != kNoLevel)
				m_pView->sortedLastLods.push_back(entry);
		std::ranges::sort(m_pView->sortedLastLods, {}, byKey);
		for (std::size_t drawIndex = 0; drawIndex < draws.size(); ++drawIndex)
		{
			if (moved[drawIndex] == 0)
				continue;
			const std::uint64_t key = m_pView->entityLods[drawIndex].key;
			const EntityLod *found = Core::FindSorted(m_pView->sortedLastLods, key, byKey);
			if (found && found->model == m_pView->entityLods[drawIndex].model)
				previous[drawIndex] = *found;
		}
	}

	// A draw not drawn last frame fades in from now, unless nothing it appears over has been seen
	// (ViewState::frameShowsWhole; docs/rendering.md, "Fading in what loads late").
	const double newlyShown = m_pView->frameShowsWhole ? kShownWhole : m_presentationTime;

	// Each draw's level on the workers, which write only the draw's own.
	m_workers.ParallelFor(
	    draws.size(), kDrawsAChunk,
	    [&](std::size_t begin, std::size_t end)
	    {
		    for (std::size_t drawIndex = begin; drawIndex < end; ++drawIndex)
		    {
			    if (!drawn(drawIndex))
			    {
				    m_pView->drawLods[drawIndex] = 0;
				    m_pView->drawWants[drawIndex] = 0;
				    m_pView->drawFades[drawIndex] = 1.0f;
				    m_pView->drawFromLods[drawIndex] = kNoLevel;
				    m_pView->drawLevelFades[drawIndex] = 1.0f;
				    continue;
			    }
			    const SceneDrawCommand &draw = draws[drawIndex];
			    const EntityLod &last = previous[drawIndex];
			    EntityLod &entry = m_pView->entityLods[drawIndex];

			    // The level kept for the hysteresis is the one wanted, so a draw takes the level its
			    // model's levels all loaded would give it once they are.
			    const std::uint32_t wanted = SelectLod(
			        draw.model->m_lods, draw.scale, draw.bounds, m_pView->frameLods,
			        last.level != kNoLevel ? std::optional{last.level} : std::nullopt);
			    entry.level = wanted;
			    const double shown =
			        draw.changesPlaces ? kShownWhole
			        : std::isnan(last.shown)
			            ? m_pView->pStills->Shown(draw.entity, draw.part).value_or(newlyShown)
			            : last.shown;
			    m_pView->drawFades[drawIndex] = FadeIn(shown, m_presentationTime, m_fadeInSeconds);

			    // Once whole, whole for good: a fade turned on or lengthened later does not take back
			    // what is already drawn.
			    entry.shown = m_pView->drawFades[drawIndex] >= 1.0f ? kShownWhole : shown;

			    // A level that changes, by distance or as a finer one loads, cross-fades from the one
			    // drawn last frame, which stays loaded till it is done (ChangeLevel). A deformed draw
			    // does not: the deform pass poses its one level. Nor does a level group's draw whose
			    // level is another model's, whose levels are not this one's.
			    entry.drawnModel = draw.model->m_serial;
			    const auto levels = static_cast<std::uint32_t>(draw.model->m_lods.size());
			    const bool mine = last.drawnModel == draw.model->m_serial &&
			                      last.change.drawn < levels &&
			                      (last.change.from == kNoLevel || last.change.from < levels);
			    entry.change = ChangeLevel(
			        mine ? last.change : LevelChange{}, std::max(wanted, draw.model->FinestLoaded()),
			        draw.model->FinestLoaded(), m_presentationTime, newlyShown, m_fadeInSeconds,
			        draw.Deformed());
			    m_pView->drawLods[drawIndex] = entry.change.drawn;
			    m_pView->drawFromLods[drawIndex] = entry.change.from;
			    m_pView->drawLevelFades[drawIndex] = entry.change.fade;

			    // Both levels drawn stay wanted, so loaded, while the change is under way, the one
			    // drawn included where a third waits on it.
			    const std::uint32_t finest = std::min({wanted, entry.change.drawn, entry.change.from});
			    m_pView->drawWants[drawIndex] =
			        static_cast<std::uint32_t>(draw.model->m_lods.size()) - finest;
		    }
	    });

	// A draw with a material whose program does not leave out the faded pixels is whole at once, or
	// its colour pass would draw where the prepass left a hole (ProgramDefinition::fades), and so is
	// a change of its level, which also needs both levels' primitives opaque, since a transparent one
	// is not dithered. Only draws fading are looked at, so the materials are read for those alone.
	const auto opaque = [&](std::size_t drawIndex, std::uint32_t level)
	{
		if (m_pView->drawMaterials[drawIndex] != nullptr)
			return !m_pView->drawMaterials[drawIndex]->transparent;
		const Model &model = *draws[drawIndex].model;
		const ModelLod &lod = model.m_lods[level];
		for (std::uint32_t index = 0; index < lod.primitiveCount; ++index)
			if (m_pMaterials->Ensure(model, model.MaterialPrimitive(lod.firstPrimitive + index))
			        .transparent)
				return false;
		return true;
	};
	for (std::size_t drawIndex = 0; drawIndex < draws.size(); ++drawIndex)
	{
		const std::uint32_t from = m_pView->drawFromLods[drawIndex];
		if ((m_pView->drawFades[drawIndex] < 1.0f || from != kNoLevel) && !DrawFades(draws, drawIndex))
		{
			m_pView->drawFades[drawIndex] = 1.0f;
			m_pView->entityLods[drawIndex].shown = kShownWhole;
		}
		else if (
		    from == kNoLevel ||
		    (opaque(drawIndex, from) && opaque(drawIndex, m_pView->drawLods[drawIndex])))
			continue;

		// Changed at once, to the level it would draw: a third waiting on the change cut short too.
		const Model &model = *draws[drawIndex].model;
		const std::uint32_t chosen =
		    std::max(m_pView->entityLods[drawIndex].level, model.FinestLoaded());
		m_pView->drawLods[drawIndex] = chosen;
		m_pView->drawWants[drawIndex] =
		    static_cast<std::uint32_t>(model.m_lods.size()) - m_pView->entityLods[drawIndex].level;
		m_pView->drawFromLods[drawIndex] = kNoLevel;
		m_pView->drawLevelFades[drawIndex] = 1.0f;
		m_pView->entityLods[drawIndex].change = {chosen};
	}

	for (std::size_t drawIndex = 0; drawIndex < draws.size(); ++drawIndex)
	{
		const SceneDrawCommand &draw = draws[drawIndex];

		// A body fading in hides nothing yet: what is behind it shows through what it leaves out.
		if (!drawn(drawIndex) || draw.occluderRadius <= 0.0 || m_pView->drawFades[drawIndex] < 1.0f)
			continue;

		// The level's flat triangles dip inside the sphere they stand for by its error, so the sphere
		// that hides nothing the mesh does not is that much smaller; and a millionth smaller again, for
		// the bounds' centre, which is the box around the float vertices' and a planet's radius from
		// its true centre is a metre in float.
		// A level cross-fading from another still draws that one's silhouette, so the larger error.
		const std::uint32_t from = m_pView->drawFromLods[drawIndex];
		const auto error = double{std::max(
		    draw.model->m_lods[m_pView->drawLods[drawIndex]].error,
		    from != kNoLevel ? draw.model->m_lods[from].error : 0.0f)};
		m_pView->occluders.push_back(
		    {{draw.bounds.centre, draw.occluderRadius * (1.0 - error - 1e-6)}});
	}
}


bool Renderer::DrawFades(const std::vector<SceneDrawCommand> &draws, std::size_t drawIndex)
{
	if (m_pView->drawMaterials[drawIndex] != nullptr)
		return m_pView->drawMaterials[drawIndex]->fades;
	const Model &model = *draws[drawIndex].model;
	const ModelLod &finest = model.m_lods.front();
	for (std::uint32_t index = 0; index < finest.primitiveCount; ++index)
		if (!m_pMaterials->Ensure(model, model.MaterialPrimitive(finest.firstPrimitive + index)).fades)
			return false;
	return true;
}


void Renderer::WriteInstances(ViewFrame &frame, const std::vector<SceneDrawCommand> &draws)
{
	m_pView->instanceDraws.clear();
	m_pView->viewBatches.clear();
	for (auto &batches : m_pView->shadowBatches)
		batches.clear();

	const auto nearest = [](const Math::DSphere &bounds)
	{ return std::max(glm::length(bounds.centre) - bounds.radius, 0.0); };
	const auto behindHorizon = [this](const Math::DSphere &bounds)
	{
		const glm::dvec3 &from = m_pView->frameLods.from;
		return std::ranges::any_of(
		    m_pView->occluders,
		    [&](const HorizonOccluder &occluder)
		    {
			    const Math::DSphere &body = occluder.sphere;
			    return Occludes(
			        {{body.centre - from, body.radius}}, {bounds.centre - from, bounds.radius});
		    });
	};
	const auto triangles = [this](const std::vector<DrawBatch> &batches)
	{
		std::uint64_t total = 0;
		for (const DrawBatch &batch : batches)
		{
			// The task stage chooses a meshlet batch's triangles, and counts them (m_meshletCounts).
			if (batch.key.meshlets)
				continue;
			const ModelLod &lod = batch.key.model->m_lods[batch.key.lod];
			std::uint64_t indices = 0;
			for (std::uint32_t primitive = 0; primitive < lod.primitiveCount; ++primitive)
				if (Records(batch.key, lod.firstPrimitive + primitive))
					indices += batch.key.model->m_primitives[lod.firstPrimitive + primitive].indexCount;
			total += indices / 3 * batch.instanceCount;
		}
		return total;
	};

	// The view: what is inside the frustum and not behind a planet. A skinned draw's pose can leave
	// its model's bounds, so it is always drawn.
	m_pView->frameFringes = false;
	m_sortedScratch.clear();
	m_pView->transparentBatches.clear();
	m_pView->outlineScratch.clear();
	m_pView->outlineOwners.clear();
	m_pView->drawOutlines.assign(draws.size(), kMaxOutlines);

	// How many of a draw's primitives each pass draws: all of them one pass's, by its material's
	// blend, or, for a draw of its model's own materials, each by its own's.
	struct Passes
	{
		std::uint32_t opaque{0};
		std::uint32_t transparent{0};

		// Of the transparent pass's, those that are an opaque one's fringe
		// (MaterialBinding::fringePipeline).
		std::uint32_t fringes{0};
	};
	const glm::dvec3 viewForward{m_pView->frameFrustum.planes[0]};
	const auto passesOf = [&](std::size_t drawIndex)
	{
		const Model &model = *draws[drawIndex].model;
		const ModelLod &lod = model.m_lods[m_pView->drawLods[drawIndex]];
		Passes passes;
		if (const MaterialBinding *material = m_pView->drawMaterials[drawIndex]; material != nullptr)
		{
			passes.opaque = material->DrawnIn(false) ? lod.primitiveCount : 0;
			passes.transparent = material->DrawnIn(true) ? lod.primitiveCount : 0;
			passes.fringes = material->transparent ? 0 : passes.transparent;
			return passes;
		}
		for (std::uint32_t index = 0; index < lod.primitiveCount; ++index)
		{
			const std::uint32_t primitive = model.MaterialPrimitive(lod.firstPrimitive + index);
			const MaterialBinding &material = m_pMaterials->Ensure(model, primitive);
			passes.opaque += material.DrawnIn(false) ? 1 : 0;
			passes.transparent += material.DrawnIn(true) ? 1 : 0;
			passes.fringes += material.DrawnIn(true) && !material.transparent ? 1 : 0;
		}
		return passes;
	};

	// A draw of both passes' primitives has a batch in each, of that pass's alone.
	const auto split = [](const Passes &passes, BatchPrimitives part)
	{ return passes.opaque != 0 && passes.transparent != 0 ? part : BatchPrimitives::All; };

	// A draw goes by meshlets where the path is on, its model has them, it is at rest, and each of its
	// finest primitives' materials is opaque with a meshlet variant; it is then of its finest level,
	// whose meshlets' cut stands for the level of detail.
	const auto drawable = [](const MaterialBinding &material)
	{ return !material.transparent && VkPipeline{material.meshletPipeline} != VK_NULL_HANDLE; };
	const auto byMeshlets = [&](std::size_t drawIndex)
	{
		const SceneDrawCommand &draw = draws[drawIndex];
		if (!m_meshlets || draw.debris || draw.Deformed() || !draw.model->HasMeshlets())
			return false;
		if (const MaterialBinding *material = m_pView->drawMaterials[drawIndex]; material != nullptr)
			return drawable(*material);
		const ModelLod &finest = draw.model->m_lods.front();
		for (std::uint32_t index = 0; index < finest.primitiveCount; ++index)
			if (!drawable(m_pMaterials->Ensure(*draw.model, draw.model->MaterialPrimitive(index))))
				return false;
		return true;
	};

	// How far a draw has gone over to its tree's parts (TreePartsShare), which go by meshlets alone and
	// by their own materials.
	const auto partsShare = [&](std::size_t drawIndex)
	{
		const SceneDrawCommand &draw = draws[drawIndex];
		if (draw.model->m_parts.empty() || m_pView->drawMaterials[drawIndex] != nullptr)
			return 0.0f;
		for (const Model *pPart : draw.model->m_parts)
		{
			if (!pPart->HasMeshlets())
				return 0.0f;
			for (std::uint32_t index = 0; index < pPart->m_lods.front().primitiveCount; ++index)
				if (!drawable(m_pMaterials->Ensure(*pPart, pPart->MaterialPrimitive(index))))
					return 0.0f;
		}
		const float share =
		    TreePartsShare(double{draw.model->m_grain} * draw.scale, draw.bounds, m_pView->frameLods);
		return DrawFades(draws, drawIndex) ? share : std::floor(share);
	};

	// Whether a draw by meshlets has a double-sided material, whose back faces its meshlets' cones
	// would cull.
	const auto bothFaces = [&](std::size_t drawIndex)
	{
		const SceneDrawCommand &draw = draws[drawIndex];
		if (const MaterialBinding *material = m_pView->drawMaterials[drawIndex]; material != nullptr)
			return material->doubleSided;
		const ModelLod &finest = draw.model->m_lods.front();
		for (std::uint32_t index = 0; index < finest.primitiveCount; ++index)
			if (m_pMaterials->Ensure(*draw.model, draw.model->MaterialPrimitive(index)).doubleSided)
				return true;
		return false;
	};

	// What each draw is, found on the workers, which only read: its passes (a model's own materials
	// are looked up a primitive at a time), whether it goes by meshlets, what the view makes of it, and
	// the cascades it casts into, a bit each. The lists below are then built from them in draw order.
	enum class Seen : std::uint8_t
	{
		NotDrawn,
		Visible,

		// Just out of the view, to ask for its meshlets' pages (PagesAhead).
		Ahead,
		OutsideView,
		BehindHorizon,
		TooSmall,
	};
	std::vector<Passes> drawPasses(draws.size());
	std::vector<std::uint8_t> meshlets(draws.size(), 0);
	std::vector<std::uint8_t> twoSided(draws.size(), 0);
	std::vector<Seen> seen(draws.size(), Seen::NotDrawn);
	std::vector<std::uint8_t> casts(draws.size(), 0);
	m_workers.ParallelFor(
	    draws.size(), kDrawsAChunk,
	    [&](std::size_t begin, std::size_t end)
	    {
		    // What passesOf said last of a model's own materials at a level, by its slot (PlacedSlot).
		    struct Known
		    {
			    const Model *model{nullptr};
			    std::uint32_t lod{0};
			    Passes passes;
		    };
		    std::array<Known, kPlacedModels> known{};
		    const auto knownPasses = [&](std::size_t drawIndex)
		    {
			    if (m_pView->drawMaterials[drawIndex] != nullptr)
				    return passesOf(drawIndex);
			    const Model *pModel = draws[drawIndex].model;
			    const std::uint32_t lod = m_pView->drawLods[drawIndex];
			    Known &last = known[PlacedSlot(pModel)];
			    if (last.model != pModel || last.lod != lod)
				    last = {pModel, lod, passesOf(drawIndex)};
			    return last.passes;
		    };
		    for (std::size_t drawIndex = begin; drawIndex < end; ++drawIndex)
		    {
			    const SceneDrawCommand &draw = draws[drawIndex];
			    if (draw.model == nullptr || draw.model->m_lods.empty())
				    continue;

			    meshlets[drawIndex] = byMeshlets(drawIndex) ? 1 : 0;
			    twoSided[drawIndex] = meshlets[drawIndex] != 0 && bothFaces(drawIndex) ? 1 : 0;
			    Passes passes = knownPasses(drawIndex);

			    // Past where a fringe fades out, by the depth its shader goes by, a draw with nothing
			    // else to blend has no more to.
			    const double depth = glm::dot(viewForward, draw.bounds.centre) - draw.bounds.radius;
			    if (passes.transparent == passes.fringes &&
			        depth > Glsl::kFringeEnds * m_pView->frameLods.pixelsPerRadian)
				    passes.transparent = 0;
			    drawPasses[drawIndex] = passes;

			    // One by meshlets near the view asks for its pages before it is in it, where a frame
			    // asks ahead: the task stage draws none of it.
			    Math::DSphere ahead = draw.bounds;
			    if (meshlets[drawIndex] != 0)
				    ahead.radius += double{PagesAhead()} * glm::length(ahead.centre);

			    // A skinned draw's pose can leave its model's bounds, so it is always drawn.
			    const bool skinned = draw.Skinned();
			    if (!skinned && !Intersects(m_pView->chosenFrustum, ahead))
				    seen[drawIndex] = Seen::OutsideView;
			    else if (!skinned && behindHorizon(draw.bounds))
				    seen[drawIndex] = Seen::BehindHorizon;
			    else if (
			        !skinned &&
			        TooSmallToSee(draw.breadth, draw.bounds, m_pView->frameLods, kDetailPixels))
				    seen[drawIndex] = Seen::TooSmall;
			    else
				    seen[drawIndex] = skinned || Intersects(m_pView->chosenFrustum, draw.bounds)
				                          ? Seen::Visible
				                          : Seen::Ahead;

			    // What lets light through casts no shadow, nor a stand-in once it gives way: what it
			    // stands for does, which it is not quite the shape of.
			    if (!m_pView->frameShadows || passes.opaque == 0 || draw.dither.x > 0.0f)
				    continue;
			    for (std::uint32_t cascade = m_pView->frameFirstMap; cascade < kShadowMaps; ++cascade)
				    if (skinned || CastsInto(m_pView->frameCascades.cascades[cascade], draw.bounds))
					    casts[drawIndex] |= static_cast<std::uint8_t>(1u << cascade);
		    }
	    });
	m_pView->drawMeshlets.assign(draws.size(), false);
	m_pView->drawBothFaces.assign(draws.size(), false);
	m_pView->drawAhead.assign(draws.size(), false);
	m_pView->drawCutFades.assign(draws.size(), 1.0f);
	std::array<std::pair<const Model *, std::uint32_t>, kPlacedModels> wanted{};
	for (std::size_t drawIndex = 0; drawIndex < draws.size(); ++drawIndex)
	{
		m_pView->drawMeshlets[drawIndex] = meshlets[drawIndex] != 0;
		m_pView->drawBothFaces[drawIndex] = twoSided[drawIndex] != 0;
		m_pView->drawAhead[drawIndex] = seen[drawIndex] == Seen::Ahead;

		// A draw by meshlets cross-fades its model's cut as pages come, where its materials dither.
		// Its indexed levels' cross-fade, which a model drawn both ways may have under way, is not its.
		const float cutFade = meshlets[drawIndex] != 0 ? draws[drawIndex].model->m_meshletFade : 1.0f;
		if (cutFade < 1.0f && DrawFades(draws, drawIndex))
			m_pView->drawCutFades[drawIndex] = cutFade;
		if (meshlets[drawIndex] != 0)
		{
			m_pView->drawFromLods[drawIndex] = kNoLevel;
			m_pView->entityLods[drawIndex].change = {m_pView->drawLods[drawIndex]};

			// Its tree's parts are what a level it is changing from is: they draw the rest of the
			// dither's range.
			m_pView->drawLevelFades[drawIndex] = 1.0f - partsShare(drawIndex);
		}

		// The levels a draw drawn indexed wants, once whether the view or a cascade draws it.
		if (meshlets[drawIndex] == 0 && (seen[drawIndex] == Seen::Visible || casts[drawIndex] != 0))
		{
			// As one before it of its model has.
			const std::pair wants{draws[drawIndex].model, m_pView->drawWants[drawIndex]};
			auto &asked = wanted[PlacedSlot(wants.first)];
			if (asked.first != wants.first || asked.second < wants.second)
			{
				asked = wants;
				m_pModels->WantLevels(*wants.first, wants.second);
			}
		}
	}
	const auto lodOf = [&](std::size_t drawIndex)
	{ return m_pView->drawMeshlets[drawIndex] ? 0u : m_pView->drawLods[drawIndex]; };

	// A kept draw's outline, numbered by the entity that has it in the order the draws first name it,
	// so every mesh under one outline is one shape to it.
	const auto keepOutline = [&](std::size_t drawIndex)
	{
		// A draw fading in has none until it is whole: the outlines read every pixel it leaves out
		// as an edge, and a targeted glow would seed from its holes.
		const SceneDrawCommand &draw = draws[drawIndex];
		if (draw.outline == nullptr || m_pView->drawFades[drawIndex] < 1.0f)
			return;
		const auto found = std::ranges::find(m_pView->outlineOwners, draw.outlineOwner);
		if (found != m_pView->outlineOwners.end())
		{
			m_pView->drawOutlines[drawIndex] =
			    static_cast<std::uint32_t>(std::distance(m_pView->outlineOwners.begin(), found));
			return;
		}
		if (m_pView->outlineOwners.size() >= kMaxOutlines)
			return;
		m_pView->drawOutlines[drawIndex] = static_cast<std::uint32_t>(m_pView->outlineOwners.size());
		m_pView->outlineOwners.push_back(draw.outlineOwner);
		const bool glow = draw.outline->style == Scene::OutlineStyle::Targeted;
		const EntityLod &last = m_pView->previousLods[drawIndex];
		const bool followed = m_pView->frameHistory && last.level != kNoLevel;
		m_pView->outlineScratch.push_back(
		    {draw.outline->color,
		     glm::vec4{
		         glow ? 1.0f : 0.0f, std::clamp(draw.outline->width, 1.0f, Scene::kMaxOutlineWidth),
		         std::max(
		             static_cast<float>(glm::dot(viewForward, draw.bounds.centre)),
		             m_pView->frameClusterView.nearPlane),
		         followed ? kWholeHistory : 0.0f},
		     followed ? m_pView->lastTransforms[last.place] * glm::inverse(draw.renderTransform)
		              : glm::mat4{1.0f}});
	};

	// The view's list and each cascade's are made at once, on the workers, each into its own inputs
	// and instances, which are then joined in that order, the view's first, as one list made them.
	const auto viewList = [&]
	{
		std::vector<BatchInput> &inputs = m_listInputs[0];
		inputs.clear();
		for (std::size_t drawIndex = 0; drawIndex < draws.size(); ++drawIndex)
		{
			const SceneDrawCommand &draw = draws[drawIndex];
			if (seen[drawIndex] == Seen::NotDrawn)
				continue;
			++m_frameStats.meshes;
			const bool deformed = draw.Deformed();
			if (seen[drawIndex] == Seen::OutsideView)
			{
				++m_frameStats.frustumCulled;
				continue;
			}
			if (seen[drawIndex] == Seen::BehindHorizon)
			{
				++m_frameStats.horizonCulled;
				continue;
			}
			if (seen[drawIndex] == Seen::TooSmall)
			{
				++m_frameStats.detailCulled;
				continue;
			}

			// What is transparent goes back to front with the other transparent draws, by the draw's
			// centre. It writes no stencil; an outlined one's key carries the outlined bit, by which
			// the prepass lays down its object ID (RecordDepthPrepass), so it is part of the shape.
			const MaterialBinding *material = m_pView->drawMaterials[drawIndex];
			const std::uint32_t lod = m_pView->drawLods[drawIndex];
			Passes passes = drawPasses[drawIndex];
			if (m_pView->drawAhead[drawIndex])
				passes.transparent = passes.fringes = 0;
			else
				keepOutline(drawIndex);
			const std::uint8_t transparentStencil =
			    m_pView->drawOutlines[drawIndex] < kMaxOutlines ? kStencilOutlined : std::uint8_t{0};
			double distance = 0.0;
			if (passes.transparent != 0)
				distance = passes.transparent == passes.fringes
				               ? FringeDistance(draw.bounds, m_pView->emitterDraws)
				               : glm::length(draw.bounds.centre);
			m_pView->frameFringes = m_pView->frameFringes || passes.fringes != 0;
			if (passes.transparent != 0)
				m_sortedScratch.push_back(
				    {{draw.model, lod, material, transparentStencil,
				      split(passes, BatchPrimitives::Transparent), false, draw.mirrored},
				     static_cast<std::uint32_t>(drawIndex),
				     distance,
				     false,
				     !deformed && passes.transparent == 1});

			// The level it is changing from has its fringe too.
			if (passes.transparent != 0 && m_pView->drawFromLods[drawIndex] != kNoLevel)
				m_sortedScratch.push_back(
				    {{draw.model, m_pView->drawFromLods[drawIndex], material, 0,
				      BatchPrimitives::Transparent, false, draw.mirrored},
				     static_cast<std::uint32_t>(drawIndex) | kOutgoingLevel,
				     distance,
				     false,
				     false});
			if (passes.opaque == 0)
				continue;

			// The outlined bit goes with the outline: a draw with none (one fading in, or past
			// kMaxOutlines) writes the stencil of an unoutlined one, so its pixels neither hide
			// another's glow nor mark an edge.
			const auto stencil = m_pView->drawOutlines[drawIndex] < kMaxOutlines
			                         ? draw.stencil
			                         : static_cast<std::uint8_t>(draw.stencil & ~kStencilOutlined);
			const bool inParts =
			    m_pView->drawMeshlets[drawIndex] && m_pView->drawLevelFades[drawIndex] < 1.0f;
			if (inParts)
				for (const Model *pPart : draw.model->m_parts)
					inputs.push_back(
					    {{pPart, 0, nullptr, stencil, BatchPrimitives::All, true, draw.mirrored},
					     static_cast<std::uint32_t>(drawIndex) | kOutgoingLevel,
					     nearest(draw.bounds)});
			if (inParts && m_pView->drawLevelFades[drawIndex] <= 0.0f)
				continue;
			if (const MaterialBinding *pPictures = PicturesOf(draw, drawIndex))
			{
				inputs.push_back(
				    {{m_pPictureSquare.get(), 0, pPictures, stencil, BatchPrimitives::All, false,
				      draw.mirrored},
				     static_cast<std::uint32_t>(drawIndex),
				     nearest(draw.bounds)});
				continue;
			}
			const bool late = draw.debris && m_frameLandings && IsWindowView();
			inputs.push_back(
			    {{draw.model, lodOf(drawIndex), material, stencil,
			      split(passes, BatchPrimitives::Opaque), m_pView->drawMeshlets[drawIndex],
			      draw.mirrored, late},
			     static_cast<std::uint32_t>(drawIndex),
			     nearest(draw.bounds)});

			// The level a draw drawn indexed is changing from draws the rest of the dither's range,
			// in the view alone: the shadow is the new level's from the change.
			if (m_pView->drawFromLods[drawIndex] != kNoLevel && !m_pView->drawMeshlets[drawIndex])
				inputs.push_back(
				    {{draw.model, m_pView->drawFromLods[drawIndex], material, stencil,
				      BatchPrimitives::All, false, draw.mirrored, late},
				     static_cast<std::uint32_t>(drawIndex) | kOutgoingLevel,
				     nearest(draw.bounds)});
		}
		BuildBatches(inputs, m_pView->viewBatches, m_listInstances[0]);
	};

	// Each cascade's casters: what overlaps its map across the sun, from anywhere sunwards of its far
	// side. They are drawn at the view's level of detail, so a surface shadows itself as it is drawn.
	const auto cascadeList = [&](std::uint32_t cascade)
	{
		std::vector<BatchInput> &inputs = m_listInputs[1 + cascade];
		inputs.clear();
		for (std::size_t drawIndex = 0; drawIndex < draws.size(); ++drawIndex)
		{
			if ((casts[drawIndex] & (1u << cascade)) == 0)
				continue;
			const SceneDrawCommand &draw = draws[drawIndex];
			const Passes passes = drawPasses[drawIndex];
			inputs.push_back(
			    {{draw.model, lodOf(drawIndex), m_pView->drawMaterials[drawIndex], 0,
			      split(passes, BatchPrimitives::Opaque), m_pView->drawMeshlets[drawIndex],
			      draw.mirrored},
			     static_cast<std::uint32_t>(drawIndex),
			     nearest(draw.bounds)});
		}
		BuildBatches(inputs, m_pView->shadowBatches[cascade], m_listInstances[1 + cascade]);
	};
	for (std::vector<std::uint32_t> &instances : m_listInstances)
		instances.clear();
	m_workers.ParallelFor(
	    kBatchLists, 1,
	    [&](std::size_t begin, std::size_t end)
	    {
		    for (std::size_t list = begin; list < end; ++list)
			    if (list == 0)
				    viewList();
			    else if (m_pView->frameShadows)
				    cascadeList(static_cast<std::uint32_t>(list - 1));
	    });
	const auto join = [&](std::vector<DrawBatch> &batches, const std::vector<std::uint32_t> &instances)
	{
		const auto first = static_cast<std::uint32_t>(m_pView->instanceDraws.size());
		for (DrawBatch &batch : batches)
			batch.firstInstance += first;
		m_pView->instanceDraws.insert(m_pView->instanceDraws.end(), instances.begin(), instances.end());
	};
	join(m_pView->viewBatches, m_listInstances[0]);

	// The emitters in view, among the transparent draws, by their reach's centre: the emitter's place.
	for (std::size_t emitter = 0; emitter < m_pView->emitterDraws.size(); ++emitter)
	{
		// One whose picture is still on the way, or failed, is stepped and not drawn.
		const EmitterDraw &draw = m_pView->emitterDraws[emitter];
		if (draw.emitter->debris || (!draw.emitter->material.empty() && draw.gpu.picture.z == 0u))
			continue;
		const Math::DSphere &reach = draw.bounds;
		if (!Intersects(m_pView->chosenFrustum, reach) || behindHorizon(reach))
			continue;
		m_sortedScratch.push_back(
		    {{}, static_cast<std::uint32_t>(emitter), glm::length(reach.centre), true, false});
	}
	BuildBackToFront(m_sortedScratch, m_pView->transparentBatches, m_pView->instanceDraws);
	m_frameStats.transparentBatches = static_cast<std::uint32_t>(m_pView->transparentBatches.size());
	m_pView->viewInstances = m_pView->instanceDraws.size();
	TakeOutParticleLight(draws);
	PresentFrom(m_pView->frameParticleLight || HasLens() || m_pView->shutter > 0.0f);
	for (std::uint32_t cascade = 0; cascade < kShadowMaps; ++cascade)
		join(m_pView->shadowBatches[cascade], m_listInstances[1 + cascade]);

	m_frameStats.viewBatches = static_cast<std::uint32_t>(m_pView->viewBatches.size());
	m_frameStats.viewTriangles = triangles(m_pView->viewBatches) + m_meshletCounts[0];
	m_frameStats.viewMeshlets = m_meshletCounts[1];
	m_frameStats.viewHiddenMeshlets = m_meshletCounts.back();
	for (std::uint32_t view = 1; view < kMeshletViews; ++view)
	{
		m_frameStats.shadowTriangles += m_meshletCounts.at(std::size_t{2} * view);
		m_frameStats.shadowMeshlets += m_meshletCounts.at((std::size_t{2} * view) + 1);
	}
	if (m_pView->frameShadows)
		for (std::uint32_t cascade = 0; cascade < kShadowMaps; ++cascade)
		{
			m_frameStats.shadowCasters[cascade] =
			    static_cast<std::uint32_t>(m_listInputs[1 + cascade].size());
			m_frameStats.shadowBatches[cascade] =
			    static_cast<std::uint32_t>(m_pView->shadowBatches[cascade].size());
			m_frameStats.shadowTriangles += triangles(m_pView->shadowBatches[cascade]);
		}

	// Every instance is read through one storage binding, whose reach is the device's: a frame of more
	// (thousands of skinned parts, each drawn in the view and every cascade, none culled) draws the
	// batches whose instances fit, and says so once.
	const std::size_t most = MostFrameInstances() - m_pView->pStills->MostInstances();
	if (m_pView->instanceDraws.size() > most)
	{
		const auto past = [&](const DrawBatch &batch)
		{ return std::size_t{batch.firstInstance} + batch.instanceCount > most; };
		std::erase_if(m_pView->viewBatches, past);
		for (std::vector<DrawBatch> &cascade : m_pView->shadowBatches)
			std::erase_if(cascade, past);
		std::erase_if(
		    m_pView->transparentBatches,
		    [&](const SortedBatch &sorted) { return !sorted.particles && past(sorted.batch); });

		// A change of level whose other half is past them draws the half left whole: the new level
		// all the dither's values the draw has come in, or the old one all of them from 0.
		constexpr std::uint8_t kIncomingKept = 1;
		constexpr std::uint8_t kOutgoingKept = 2;
		std::vector<std::uint8_t> kept(draws.size());
		for (const DrawBatch &batch : m_pView->viewBatches)
			for (std::uint32_t index = 0; index < batch.instanceCount; ++index)
			{
				const std::uint32_t instance = m_pView->instanceDraws[batch.firstInstance + index];
				kept[instance & ~kOutgoingLevel] |=
				    (instance & kOutgoingLevel) != 0 ? kOutgoingKept : kIncomingKept;
			}
		for (std::size_t drawIndex = 0; drawIndex < draws.size(); ++drawIndex)
			if (m_pView->drawFromLods[drawIndex] != kNoLevel &&
			    kept[drawIndex] != (kIncomingKept | kOutgoingKept))
				m_pView->drawLevelFades[drawIndex] =
				    ((kept[drawIndex] & kIncomingKept) != 0) !=
				            m_pView->entityLods[drawIndex].change.reversed
				        ? 1.0f
				        : 0.0f;
		if (!std::exchange(m_instancesCapped, true))
			Core::Log(
			    Core::Severity::Warning, kRender,
			    "a frame drew {} instances, past the {} one storage binding holds on this device: "
			    "the batches past them are not drawn",
			    m_pView->instanceDraws.size(), most);
		m_pView->instanceDraws.resize(most);
	}
	PlanStills(frame);

	// A refractive draw among them puts the frame on the plan with the opaque copy.
	m_pView->frameRefraction = false;
	m_pView->frameLaidRays = false;
	m_pView->opaqueCopyLeveled = false;
	const glm::vec2 viewport{
	    static_cast<float>(m_pView->targets.extent.width),
	    static_cast<float>(m_pView->targets.extent.height)};
	glm::vec4 area{viewport, 0.0f, 0.0f};
	const auto count = [&](const MaterialBinding &material, const DrawBatch &batch)
	{
		// From beneath they are for what it mirrors alone.
		m_pView->frameLaidRays = m_pView->frameLaidRays ||
		                         (!m_fineWater && VkPipeline{material.laidPipeline} != VK_NULL_HANDLE &&
		                          (!m_pView->frameUnderwater || m_pView->frameRayReflections));
		if (!material.refractive)
			return;
		m_pView->frameRefraction = true;
		if (material.swell && !m_pSwellRings)
			MakeSwellRings();
		if (!material.waves)
		{
			m_pView->opaqueCopyLeveled = true;
			area = {0.0f, 0.0f, viewport};
			return;
		}

		// Water reads what is seen under it, sharp, and that is behind some of it.
		const glm::mat4 toClip =
		    m_pView->frameView.projection *
		    glm::mat4_cast(glm::quat{glm::conjugate(m_pView->frameView.camera.orientation)});
		for (std::uint32_t index = 0; index < batch.instanceCount; ++index)
		{
			const SceneDrawCommand &draw =
			    draws[m_pView->instanceDraws[batch.firstInstance + index] & ~kOutgoingLevel];
			const float rises = material.rises / glm::length(glm::vec3{draw.renderTransform[1]});
			const glm::vec4 on = ScreenBounds(
			    toClip * draw.renderTransform, draw.model->m_bounds.center,
			    draw.model->m_halfSize + glm::vec3{0.0f, rises, 0.0f}, viewport);
			if (on.x >= on.z || on.y >= on.w)
				continue;
			area = {
			    glm::min(glm::vec2{area}, glm::vec2{on}),
			    glm::max(glm::vec2{area.z, area.w}, glm::vec2{on.z, on.w})};
		}
	};
	for (const SortedBatch &sorted : m_pView->transparentBatches)
	{
		if (sorted.particles)
			continue;
		const BatchKey &key = sorted.batch.key;
		if (key.material != nullptr)
		{
			count(*static_cast<const MaterialBinding *>(key.material), sorted.batch);
			continue;
		}
		const ModelLod &lod = key.model->m_lods[key.lod];
		for (std::uint32_t index = 0; index < lod.primitiveCount; ++index)
			count(
			    m_pMaterials->Ensure(
			        *key.model, key.model->MaterialPrimitive(lod.firstPrimitive + index)),
			    sorted.batch);
	}
	m_pView->opaqueCopyArea = {
	    glm::max(glm::ivec2{glm::floor(glm::vec2{area})} - kCopiedBeside, glm::ivec2{0}),
	    glm::min(
	        glm::ivec2{glm::ceil(glm::vec2{area.z, area.w})} + kCopiedBeside, glm::ivec2{viewport})};
	if (m_pView->frameRefraction)
		EnsureOpaqueCopy(frame);

	// The emitters in view drawn in order, which the particles pass sorts; a soft one among them puts
	// the transparent draws in a pass of their own, which can read a copy of the depth the opaque pass
	// left.
	m_pView->sortedEmitters.clear();
	m_pView->frameSoft = false;
	for (const SortedBatch &sorted : m_pView->transparentBatches)
	{
		if (!sorted.particles || m_pView->lightAlone[sorted.emitter] != 0)
			continue;
		const GpuEmitter &emitter = m_pView->emitterDraws[sorted.emitter].gpu;
		if (emitter.layering.x != 0.0f)
			m_pView->sortedEmitters.push_back(sorted.emitter);
		m_pView->frameSoft = m_pView->frameSoft || emitter.layering.y > 0.0f || emitter.picture.z != 0u;
	}

	// Glossy reflections, and haze, are laid over the opaque surfaces before what is drawn over those,
	// which then has a pass of its own too. A view that shows something else of a surface than its
	// light has none.
	m_pView->lastGlossy = m_pView->frameGlossy;
	m_pView->frameGlossy = m_paths.glossyReflections.enabled && m_pView->frameRayReflections &&
	                       m_pView->lastImages &&
	                       (m_debugView == DebugView::Shaded || m_debugView == DebugView::Linear ||
	                        m_debugView == DebugView::Motion) &&
	                       DrawsGlossy();
	m_pView->frameSoft = m_pView->frameSoft || m_pView->frameGlossy || m_pView->frameHaze;
	m_frameStats.glossyReflections = m_pView->frameGlossy;

	m_instanceScratch.resize(std::max<std::size_t>(m_pView->instanceDraws.size(), 1));
	m_workers.ParallelFor(
	    m_pView->instanceDraws.size(), kDrawsAChunk,
	    [&](std::size_t begin, std::size_t end)
	    {
		    for (std::size_t instance = begin; instance < end; ++instance)
		    {
			    // A level a draw is changing from draws the dither's values its new one leaves, and
			    // either no more of them than the draw has faded in (LevelRange).
			    const std::uint32_t drawIndex = m_pView->instanceDraws[instance] & ~kOutgoingLevel;
			    const DitherRange range = LevelRange(
			        m_pView->drawFades[drawIndex], m_pView->drawLevelFades[drawIndex],
			        m_pView->entityLods[drawIndex].change.reversed,
			        (m_pView->instanceDraws[instance] & kOutgoingLevel) != 0);
			    GpuInstance &packed = m_instanceScratch[instance];
			    packed = PackInstance(
			        draws[drawIndex], m_pView->deformRanges[drawIndex], m_pView->drawBodies[drawIndex],
			        ObjectId(drawIndex, m_pView->drawOutlines[drawIndex]),
			        std::lerp(draws[drawIndex].dither.x, draws[drawIndex].dither.y, range.to));
			    const glm::vec2 &dither = draws[drawIndex].dither;
			    packed.fadeFrom = std::lerp(dither.x, dither.y, range.from);
			    packed.cutFade = m_pView->drawCutFades[drawIndex];

			    // Cones of none cull no meshlet by its cone, so a double-sided material's back faces
			    // are drawn.
			    if (m_pView->drawBothFaces[drawIndex])
				    packed.meshlet.y = 0.0f;
			    if (m_pView->drawAhead[drawIndex])
				    packed.meshlet.y = kMeshletsAhead;
			    if (m_pView->frameRayShadows)
				    packed.meshlet.w = DrawStray(
				        draws[drawIndex], drawIndex,
				        (m_pView->instanceDraws[instance] & kOutgoingLevel) != 0);
		    }
	    });
	PlanMeshletCheck(frame);
	ClearMeshletCounts(frame);
	const VkDeviceSize bytes = m_instanceScratch.size() * sizeof(GpuInstance);
	EnsureCapacity(
	    frame.instances,
	    bytes + (std::size_t{m_pView->stillInstances + m_pView->stillCasters} * sizeof(GpuInstance)),
	    kInstanceUsage, "instances");
	m_pDeviceContext->WriteBuffer(frame.instances, m_instanceScratch.data(), bytes);
}


bool Renderer::StillByGpu(const DrawCollection::Drawn &item)
{
	const auto byMeshlets = [this](const Model &model)
	{ return model.HasMeshlets() && m_pMaterials->DrawnByMeshlets(model); };
	const auto [found, added] = m_stillModels.try_emplace(item.set, true);
	if (added)
		for (const Animation::MeshPose &pose : item.skeleton->meshes)
		{
			const Model *pModel = pose.source == item.set->source ? item.set->Mesh(pose.mesh) : nullptr;
			const auto weighs = [](float weight) { return weight != 0.0f; };
			found->second = found->second && pModel != nullptr && !pModel->m_lods.empty() &&
			                pModel->m_groupLods.empty() && pose.jointMatrices.empty() &&
			                std::ranges::none_of(pose.weights, weighs) &&
			                std::ranges::none_of(pose.regions, weighs) &&
			                glm::determinant(glm::mat3{pose.transform}) > 0.0f && byMeshlets(*pModel);
		}
	return found->second && m_pView->pStills->Takes(item);
}


StillRenderer::Look Renderer::StillLook(const Model &model)
{
	// Every one of the finest level's materials as they are placed this frame.
	const auto all = [this](const Model &drawn, const auto &holds)
	{
		const ModelLod &finest = drawn.m_lods.front();
		for (std::uint32_t index = 0; index < finest.primitiveCount; ++index)
			if (!holds(m_pMaterials->Ensure(
			        drawn, drawn.MaterialPrimitive(finest.firstPrimitive + index))))
				return false;
		return true;
	};
	const auto drawable = [](const MaterialBinding &material)
	{ return !material.transparent && VkPipeline{material.meshletPipeline} != VK_NULL_HANDLE; };
	StillRenderer::Look look{.drawable = true, .fades = true};
	all(model,
	    [&](const MaterialBinding &material)
	    {
		    look.drawable = look.drawable && drawable(material);
		    look.fades = look.fades && material.fades;
		    look.bothFaces = look.bothFaces || material.doubleSided;
		    look.closeShadowed = look.closeShadowed || material.closeShadowed;
		    return true;
	    });
	look.parts =
	    !model.m_parts.empty() && std::ranges::all_of(
	                                  model.m_parts, [&](const Model *pPart)
	                                  { return pPart->HasMeshlets() && all(*pPart, drawable); });
	if (const auto found = m_pictures.find(&model); found != m_pictures.end())
	{
		look.pPictures = found->second;
		look.pPictureSquare = m_pPictureSquare.get();
	}
	return look;
}


std::size_t Renderer::MostFrameInstances() const
{
	return static_cast<std::size_t>(
	    m_pDeviceContext->Capabilities().maxStorageBufferRange / sizeof(GpuInstance));
}


void Renderer::PlanStills(ViewFrame &frame)
{
	const auto first =
	    static_cast<std::uint32_t>(std::max<std::size_t>(m_pView->instanceDraws.size(), 1));
	StillRenderer::View view{
	    .frustum = m_pView->chosenFrustum,
	    .occluders = m_pView->occluders,
	    .lods = m_pView->frameLods,
	    .ahead = PagesAhead(),
	    .detailPixels = static_cast<float>(kDetailPixels),
	    .standInStray = static_cast<float>(kStandInStrayPixels / m_pView->frameLods.pixelsPerRadian),
	    .strays = m_pView->frameRayShadows,
	    .strayOf = [this](const Model &model) { return m_pRays ? m_pRays->StrayOf(model) : 0.0f; }};
	m_pView->stillViews.clear();
	m_pView->stillInstances = m_pView->pStills->Plan(view, first, m_pView->viewBatches);
	GpuStillLifts lifts;
	if (m_pView->stillInstances != 0)
	{
		m_pView->stillViews.push_back(view);
		std::ranges::stable_sort(m_pView->viewBatches, {}, &DrawBatch::distance);
		lifts.first = static_cast<std::uint32_t>(m_pView->drawCollection.draws.size());
		lifts.aMetre =
		    m_pView->frameLods.pixelsPerRadian > 0.0
		        ? static_cast<float>(CutLiftPixels(m_lodThreshold) / m_pView->frameLods.pixelsPerRadian)
		        : 0.0f;
		m_frameStats.viewBatches = static_cast<std::uint32_t>(m_pView->viewBatches.size());
		m_frameStats.meshes += m_pView->pStills->Things();
		m_frameStats.frustumCulled += m_pView->pStills->LeftOut()[0];
		m_frameStats.horizonCulled += m_pView->pStills->LeftOut()[1];
		m_frameStats.detailCulled += m_pView->pStills->LeftOut()[2];
	}
	if (const std::size_t objects = m_pView->drawCollection.draws.size() + m_pView->pStills->Drawn(0);
	    objects > kMaxObjectIds && !std::exchange(m_objectsCapped, true))
		Core::Log(
		    Core::Severity::Warning, kRender,
		    "{} things to draw, past the {} that object IDs tell apart: those past them have no "
		    "outline, start their ambient occlusion's rays with no lift, and show through one another "
		    "where they are pictures",
		    objects, kMaxObjectIds);

	// What casts into each map, whole, of any size and whatever hides it from the camera: after the
	// view's, in the room those leave.
	m_pView->stillCasters = 0;
	view.occluders = {};
	view.ahead = 0.0f;
	view.detailPixels = 0.0f;
	for (std::uint32_t cascade = m_pView->frameFirstMap; m_pView->frameShadows && cascade < kShadowMaps;
	     ++cascade)
	{
		view.which = 1 + cascade;
		std::ranges::copy(
		    MakeCascadeMeshletView(m_pView->frameCascades.cascades[cascade], {}).planes,
		    view.frustum.planes.begin());
		const std::uint32_t from = first + m_pView->stillInstances + m_pView->stillCasters;
		const std::size_t room =
		    MostFrameInstances() - std::min<std::size_t>(from, MostFrameInstances());
		const std::uint32_t casters = m_pView->pStills->Plan(
		    view, from, m_pView->shadowBatches[cascade], static_cast<std::uint32_t>(room));
		if (casters > room)
		{
			if (!std::exchange(m_instancesCapped, true))
				Core::Log(
				    Core::Severity::Warning, kRender,
				    "{} still things may cast into shadow map {}, where one storage "
				    "binding has room for {} more instances on this device: they cast nothing there",
				    casters, cascade, room);
			continue;
		}
		if (casters == 0)
			continue;
		m_pView->stillCasters += casters;
		m_pView->stillViews.push_back(view);
		m_frameStats.shadowCasters[cascade] += m_pView->pStills->Drawn(view.which);
		m_frameStats.shadowBatches[cascade] =
		    static_cast<std::uint32_t>(m_pView->shadowBatches[cascade].size());
	}
	EnsureCapacity(
	    frame.stillLifts, sizeof(lifts) + (std::size_t{m_pView->pStills->Things()} * sizeof(float)),
	    kInstanceUsage, "still-lifts");
	m_pDeviceContext->WriteBuffer(frame.stillLifts, &lifts, sizeof(lifts));
}


const MaterialBinding *Renderer::PicturesOf(const SceneDrawCommand &draw, std::size_t drawIndex) const
{
	// Not one with an outline, whose shape is marked in the stencil, which a picture does not write.
	if (m_pictures.empty() || draw.model->m_pictures.empty() || !m_pView->drawMeshlets[drawIndex] ||
	    m_pView->drawMaterials[drawIndex] != nullptr || draw.stencil != 0)
		return nullptr;
	const auto found = m_pictures.find(draw.model);
	return found != m_pictures.end() ? found->second : nullptr;
}


float Renderer::DrawStray(const SceneDrawCommand &draw, std::uint32_t drawIndex, bool outgoing) const
{
	// Neither a tree's parts nor its pictures are traced: rays meet the one mesh made of it, whose
	// leaves are as far from theirs as they are large.
	if (m_pView->drawMeshlets[drawIndex] && (outgoing || PicturesOf(draw, drawIndex) != nullptr))
		return draw.model->m_grain * static_cast<float>(draw.scale);
	std::optional<std::uint32_t> drawnLod;
	if (!m_pView->drawMeshlets[drawIndex])
		drawnLod = outgoing ? m_pView->drawFromLods[drawIndex] : m_pView->drawLods[drawIndex];

	// A stand-in that gives way is not traced: rays meet what it stands for, pixels from it.
	if (draw.dither.x > 0.0f)
		return static_cast<float>(
		    kStandInStrayPixels * glm::length(draw.bounds.centre) / m_pView->frameLods.pixelsPerRadian);

	// What rays meet is by the window's draws, so another view's go by their models.
	if (!IsWindowView())
		return m_pRays->StrayOf(*draw.model, drawnLod) * static_cast<float>(draw.scale);
	return m_pRays->Stray(
	    drawIndex, drawnLod,
	    m_pView->deformRanges[drawIndex].vertices != 0 ? std::optional{m_pView->drawLods[drawIndex]}
	                                                   : std::nullopt,
	    static_cast<float>(draw.scale));
}


void Renderer::WriteLights(
    ViewFrame &frame, const entt::registry &sceneRegistry, const CameraView &camera)
{
	m_pView->lightScratch.clear();
	m_pView->mirroredLights.clear();
	m_pView->frameLightsCast = false;
	m_pView->frameLampsSized = false;
	m_pView->frameLightJumped = false;
	m_pView->lastLightGives.swap(m_pView->lightGives);
	m_pView->lightGives.clear();
	const Scene::LightMoment moment{m_presentationTime, m_reduceFlashing};
	for (const auto [entity, light] :
	     sceneRegistry.view<const Scene::LightComponent>(entt::exclude<Scene::HiddenComponent>).each())
	{
		const auto *pLevel = sceneRegistry.try_get<Scene::LightLevelComponent>(entity);
		const Scene::LightOutput output = Scene::LightOutputAt(light, pLevel, moment);
		const float gives =
		    light.lumens * output.share * std::max({output.color.r, output.color.g, output.color.b});
		const std::size_t place = m_pView->lightGives.size();
		m_pView->lightGives.emplace_back(entity, gives);
		const float gave =
		    place < m_pView->lastLightGives.size() && m_pView->lastLightGives[place].first == entity
		        ? m_pView->lastLightGives[place].second
		        : gives;
		if (!light.active && pLevel == nullptr && gave == 0.0f)
			continue;

		// Collected camera-relative, like every other position the GPU sees. A spot points along its
		// entity's -Z, the world transform's third column without its scale.
		glm::dvec3 position{0.0};
		glm::dvec3 direction{0.0, 0.0, -1.0};
		glm::dvec3 along{1.0, 0.0, 0.0};
		if (const auto *worldTransform = sceneRegistry.try_get<Scene::WorldTransformComponent>(entity))
		{
			position = glm::dvec3(worldTransform->matrix[3]);
			const glm::dvec3 axis{worldTransform->matrix[2]};
			if (glm::length(axis) > 0.0)
				direction = -glm::normalize(axis);
			const glm::dvec3 across{worldTransform->matrix[0]};
			if (glm::length(across) > 0.0)
				along = glm::normalize(across);
		}
		else if (const auto *transform = sceneRegistry.try_get<Scene::TransformComponent>(entity))
			position = transform->translation;

		++m_frameStats.lights;
		const glm::dvec3 relative = position - camera.position;

		// In view or not, so the structures are not given up and built again as the camera turns.
		const bool reachesTraced = glm::length(relative) - double{light.range} < kRayTracingRange;
		m_pView->frameLightsCast |= light.castsShadows && reachesTraced;

		// A light whose reach is past the grid's far plane reaches no cluster, the frustum's near plane
		// giving the view's axis. Nor does one whose reach is outside the view, or wholly behind a
		// planet: every surface it could light is too, but for what is seen in a mirror.
		const Math::DSphere reach{relative, double{light.range}};
		const bool lightsView =
		    !BeyondClusters(
		        relative, double{light.range}, glm::dvec3{m_pView->frameFrustum.planes[0]},
		        double{m_pView->frameClusterView.range}) &&
		    Intersects(m_pView->frameFrustum, reach) &&
		    std::ranges::none_of(
		        m_pView->occluders,
		        [&](const HorizonOccluder &occluder) { return Occludes(occluder, reach); });
		const bool lightsMirrored = ((m_paths.rayReflections.enabled && m_pView->reflections) ||
		                             (m_frameTracesProbes && IsWindowView())) &&
		                            reachesTraced;
		if (!lightsView && !lightsMirrored)
			continue;
		m_pView->frameLightJumped |= std::abs(gives - gave) > kLightJump * std::max(gives, gave);

		// One that is dark now is not listed, so it takes no other's place among those that cast; the
		// structures its shadows are traced in stand ready for it (ViewState::frameLightsCast).
		if (!(output.share > 0.0f))
			continue;

		// Nor is one whose picture is still loading, which would shine whole until then.
		const std::string &picture = light.profile.empty() ? light.pattern : light.profile;
		const std::uint32_t element = picture.empty() ? 0 : m_pMaterials->LightPicture(picture);
		if (element == kNoTexture)
			continue;

		// It shines as it does at this frame's moment.
		Scene::LightComponent shining = light;
		shining.lumens = light.lumens * output.share;
		shining.color = output.color;
		GpuLight packed = PackLight(
		    shining, glm::vec3{relative}, glm::vec3{direction}, glm::vec3{along},
		    m_paths.softShadows.enabled && m_pView->softShadows);
		packed.lamp.w = static_cast<float>(element);
		packed.lamp.y = static_cast<float>(1 + entt::to_entity(entity) % Glsl::kMostLamps);
		if (lightsMirrored)
			m_pView->mirroredLights.push_back(packed);
		if (!lightsView)
			continue;
		if (light.castsShadows)
			++m_frameStats.castingLights;
		m_pView->frameLampsSized |= packed.lamp.x > 0.0f;
		m_pView->lightScratch.push_back(packed);
	}
	m_frameStats.listedLights = static_cast<std::uint32_t>(m_pView->lightScratch.size());
	const VkDeviceSize viewBytes = m_pView->lightScratch.size() * sizeof(GpuLight);
	const VkDeviceSize mirroredBytes = m_pView->mirroredLights.size() * sizeof(GpuLight);
	EnsureCapacity(
	    frame.lights, viewBytes + mirroredBytes, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, "light-list");
	if (viewBytes != 0)
		m_pDeviceContext->WriteBuffer(frame.lights, m_pView->lightScratch.data(), viewBytes);
	if (mirroredBytes != 0)
		m_pDeviceContext->WriteBuffer(
		    frame.lights, m_pView->mirroredLights.data(), mirroredBytes, viewBytes);
}


void Renderer::WriteBodies(ViewFrame &frame, const std::vector<SceneDrawCommand> &draws)
{
	m_pView->bodyScratch.clear();
	m_pView->drawBodies.assign(draws.size(), 0u);
	for (std::size_t drawIndex = 0; drawIndex < draws.size(); ++drawIndex)
	{
		const SceneDrawCommand &draw = draws[drawIndex];
		if (draw.atmosphere == nullptr && draw.rings == nullptr)
			continue;

		// The transform's translation, not the bounds' centre, which is the box's about the float
		// vertices and a metre or so off for a planet.
		const glm::vec3 centre{draw.renderTransform[3]};
		const auto radius = static_cast<float>(draw.occluderRadius);
		GpuBody body;
		body.atmosphere = draw.atmosphere != nullptr ? PackAtmosphere(*draw.atmosphere, centre, radius)
		                                             : PackAirless(centre, radius);
		if (draw.rings != nullptr)
			body.rings = PackRings(*draw.rings, draw.spinAxis);
		m_pView->drawBodies[drawIndex] = static_cast<std::uint32_t>(m_pView->bodyScratch.size() + 1);
		if (LaysOwnAir(drawIndex))
			body.atmosphere.shell.z =
			    static_cast<float>(ObjectId(static_cast<std::uint32_t>(drawIndex), kMaxOutlines));
		m_pView->bodyScratch.push_back(body);
	}
	const VkDeviceSize bytes = m_pView->bodyScratch.size() * sizeof(GpuBody);
	EnsureCapacity(frame.bodies, bytes, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, "bodies");
	if (bytes != 0)
		m_pDeviceContext->WriteBuffer(frame.bodies, m_pView->bodyScratch.data(), bytes);
}


void Renderer::CheckClusters(ViewFrame &frame)
{
	frame.checkPending = false;
	std::vector<glm::uvec2> grid(kClusterCount);
	std::vector<std::uint32_t> list(std::size_t{kLightIndexCapacity} + 1);
	m_pDeviceContext->ReadBuffer(frame.gridReadback, grid.data(), grid.size() * sizeof(glm::uvec2));
	m_pDeviceContext->ReadBuffer(frame.indexReadback, list.data(), list.size() * sizeof(std::uint32_t));
	const ClusterCheck check = CheckClusterAssignment(
	    frame.checkView, frame.checkViewMatrix, frame.checkLights, grid,
	    std::span<const std::uint32_t>{list}.subspan(1), list[0]);

	++m_clusterChecks.frames;
	m_clusterChecks.peakEntries = std::max(m_clusterChecks.peakEntries, check.entries);
	m_clusterChecks.peakClusterLights = std::max(m_clusterChecks.peakClusterLights, check.mostLights);
	if (check.litClusters != 0)
		++m_clusterChecks.litFrames;
	if (check.Agrees())
		return;
	const std::string failure =
	    check.overflowed ? std::format(
	                           "the light index list overflowed: {} entries reserved for {}", list[0],
	                           kLightIndexCapacity)
	                     : "the GPU's light assignment disagrees with the CPU's: " + check.mismatch;

	// Reported once, and counted after: a frame loop that disagrees once disagrees every frame.
	if (m_clusterChecks.failures++ == 0)
	{
		m_clusterChecks.firstFailure = failure;
		Core::Log(
		    Core::Severity::Error, kRender, "cluster check, frame {}: {}", m_frameNumber, failure);
	}
}


void Renderer::PlanMeshletCheck(ViewFrame &frame)
{
	frame.meshletCheckInstances.clear();
	m_pView->meshletKeptAddress = 0;
	m_pView->meshletPrepassKeptAddress = 0;
	if (!m_checkMeshlets || !IsWindowView() || m_pView->held)
		return;

	// Each instance a batch draws by meshlets is in one view's batches alone, and the prepass and the
	// opaque pass draw the camera's alike, setting the same bits.
	std::uint32_t bits = 0;
	const auto plan = [&](const std::vector<DrawBatch> &batches, std::uint32_t view)
	{
		for (const DrawBatch &batch : batches)
		{
			if (!batch.key.meshlets)
				continue;
			const std::shared_ptr<const MeshletCullTables> &tables = batch.key.model->m_meshletTables;
			const auto count = static_cast<std::uint32_t>(tables->meshlets.size());
			for (std::uint32_t index = 0; index < batch.instanceCount; ++index)
			{
				GpuInstance &instance = m_instanceScratch[batch.firstInstance + index];
				instance.meshlet.z = std::bit_cast<float>(kMeshletUnchecked);
				if (count > kMeshletCheckMaxBits - bits || !batch.key.model->m_places.empty() ||
				    (view == 0 && instance.meshlet.y == kMeshletsAhead))
					continue;
				instance.meshlet.z = std::bit_cast<float>(bits);
				frame.meshletCheckInstances.push_back(
				    {tables,
				     {instance.model, instance.meshlet.x, instance.meshlet.y, 0, count,
				      view == 0 && instance.cutFade < 1.0f},
				     view,
				     bits});
				bits += count;
			}
		}
	};
	plan(m_pView->viewBatches, 0);
	for (std::uint32_t cascade = 0; cascade < kShadowMaps; ++cascade)
		plan(m_pView->shadowBatches[cascade], 1 + cascade);
	if (frame.meshletCheckInstances.empty())
		return;

	// Cleared by the host before the frame is submitted, which makes the writes visible to it: the
	// bits twice, the second run the depth prepass's.
	frame.meshletCheckWords = Math::DivideUp<std::uint32_t>(bits, kWordBits);
	const VkDeviceSize run = VkDeviceSize{frame.meshletCheckWords} * sizeof(std::uint32_t);
	EnsureCapacity(
	    frame.meshletKept, 2 * run,
	    VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT, "meshlet-kept",
	    MemoryUse::Readback);
	m_meshletKeptScratch.assign(std::size_t{2} * frame.meshletCheckWords, 0u);
	m_pDeviceContext->WriteBuffer(frame.meshletKept, m_meshletKeptScratch.data(), 2 * run);
	m_pView->meshletKeptAddress = m_pDeviceContext->GetBufferAddress(frame.meshletKept);
	m_pView->meshletPrepassKeptAddress = m_pView->meshletKeptAddress + run;
}


void Renderer::ClearMeshletCounts(ViewFrame &frame)
{
	m_pView->meshletCountsAddress = 0;
	if (!m_meshlets || !IsWindowView())
		return;

	// Cleared by the host before the frame is submitted, as the check's bits are.
	constexpr std::array<std::uint32_t, kMeshletCountWords> kZero{};
	EnsureCapacity(
	    frame.meshletCounts, sizeof(kZero),
	    VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT,
	    "meshlet-counts", MemoryUse::Readback);
	m_pDeviceContext->WriteBuffer(frame.meshletCounts, kZero.data(), sizeof(kZero));
	m_pView->meshletCountsAddress = m_pDeviceContext->GetBufferAddress(frame.meshletCounts);
}


void Renderer::RecordMeshletReadback(ViewFrame &frame, VkCommandBuffer commandBuffer) const
{
	if (frame.meshletCheckInstances.empty() && m_pView->meshletCountsAddress == 0)
		return;

	// The task stages' bits and counts made available to the host, as the cluster check's copies are.
	VkMemoryBarrier2 toHost{};
	toHost.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER_2;
	toHost.srcStageMask = VK_PIPELINE_STAGE_2_TASK_SHADER_BIT_EXT;
	toHost.srcAccessMask = VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT;
	toHost.dstStageMask = VK_PIPELINE_STAGE_2_HOST_BIT;
	toHost.dstAccessMask = VK_ACCESS_2_HOST_READ_BIT;
	VkDependencyInfo dependency{};
	dependency.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO;
	dependency.memoryBarrierCount = 1;
	dependency.pMemoryBarriers = &toHost;
	vkCmdPipelineBarrier2(commandBuffer, &dependency);
	frame.meshletCheckPending = !frame.meshletCheckInstances.empty();
	frame.meshletCountsPending = m_pView->meshletCountsAddress != 0;
}


void Renderer::CheckMeshlets(ViewFrame &frame)
{
	frame.meshletCheckPending = false;
	const std::size_t words = frame.meshletCheckWords;
	m_meshletKeptScratch.resize(2 * words);
	m_pDeviceContext->ReadBuffer(
	    frame.meshletKept, m_meshletKeptScratch.data(),
	    VkDeviceSize{2 * words} * sizeof(std::uint32_t));
	const std::span<const std::uint32_t> passes{m_meshletKeptScratch};
	const std::span<const std::uint32_t> others = passes.first(words);
	const std::span<const std::uint32_t> prepass = passes.subspan(words, words);
	++m_meshletChecks.frames;
	m_meshletChecks.instances += frame.meshletCheckInstances.size();
	for (const std::uint32_t word : others)
		m_meshletChecks.kept += static_cast<std::uint64_t>(std::popcount(word));
	for (const ViewFrame::MeshletCheckInstance &checked : frame.meshletCheckInstances)
	{
		const GpuMeshletView &view = frame.meshletCheckViews.at(checked.view);
		std::string pass = "the opaque pass or a cascade";
		std::string mismatch =
		    CheckKeptMeshlets(view, checked.instance, *checked.tables, others, checked.firstBit);
		if (mismatch.empty() && checked.view == 0)
		{
			pass = "the depth prepass";
			mismatch =
			    CheckKeptMeshlets(view, checked.instance, *checked.tables, prepass, checked.firstBit);
		}
		if (mismatch.empty())
			continue;

		// Reported once, and counted after, as the cluster check's are.
		if (m_meshletChecks.failures++ == 0)
		{
			m_meshletChecks.firstFailure = std::format(
			    "an instance in view {} (0 the camera's, then the cascades'), in {}: {}", checked.view,
			    pass, mismatch);
			Core::Log(
			    Core::Severity::Error, kRender, "meshlet check, frame {}: {}", m_frameNumber,
			    m_meshletChecks.firstFailure);
		}
		return;
	}
}


uint32_t Renderer::WriteLines(FrameData &frame, const DebugDraw &debugDraw, const glm::dvec3 &camera)
{
	const uint32_t tested = debugDraw.Build(camera, m_lineScratch);
	m_lineVertices = static_cast<uint32_t>(m_lineScratch.size());
	if (m_lineScratch.empty())
		return 0;
	EnsureCapacity(
	    frame.lines, m_lineScratch.size() * sizeof(LineVertex), VK_BUFFER_USAGE_VERTEX_BUFFER_BIT,
	    "debug-lines");
	m_pDeviceContext->WriteBuffer(
	    frame.lines, m_lineScratch.data(), m_lineScratch.size() * sizeof(LineVertex));
	return tested;
}


void Renderer::FitShadows(const entt::registry &sceneRegistry, const CameraView &camera)
{
	const SunView sun = FindSun(sceneRegistry, camera.position);
	m_pView->frameShadows = sun.present;
	m_pView->frameTowardsSun = sun.present ? sun.direction : glm::dvec3{0.0};
	if (!sun.present)
		return;
	const VkExtent2D extent = m_pView->targets.extent;
	m_pView->frameCascades = FitSunShadows(
	    camera, static_cast<float>(extent.width) / std::max(static_cast<float>(extent.height), 1.0f),
	    sun.direction, m_shadowSettings);
}


bool Renderer::CloseMapReaches(
    const std::vector<SceneDrawCommand> &draws, const CameraView &camera) const
{
	const glm::dvec3 forward = camera.orientation * glm::dvec3{0.0, 0.0, -1.0};
	const double end = m_pView->frameCascades.cascades[kCloseShadowMap].split;
	const auto closeShadowed = [this](const Model &model)
	{
		const ModelLod &finest = model.m_lods.front();
		for (std::uint32_t index = 0; index < finest.primitiveCount; ++index)
			if (m_pMaterials->Ensure(model, model.MaterialPrimitive(index)).closeShadowed)
				return true;
		return false;
	};

	// Of what the GPU chooses, wherever it stands.
	for (const StillRenderer::Run *pRun : m_pView->pStills->Runs())
		if (pRun->look.closeShadowed)
			return true;
	for (std::size_t drawIndex = 0; drawIndex < draws.size(); ++drawIndex)
	{
		const SceneDrawCommand &draw = draws[drawIndex];
		if (draw.model == nullptr || draw.model->m_lods.empty())
			continue;
		const double radius = draw.bounds.radius * (draw.Skinned() ? kPosedReach : 1.0);
		const double along = glm::dot(draw.bounds.centre, forward);
		if (along - radius >= end || along + radius <= 0.0)
			continue;
		if (const MaterialBinding *material = m_pView->drawMaterials[drawIndex]; material != nullptr)
		{
			if (material->closeShadowed)
				return true;
			continue;
		}
		if (closeShadowed(*draw.model))
			return true;
	}
	return false;
}


void Renderer::ChooseRays(const std::vector<SceneDrawCommand> &draws, const CameraView &camera)
{
	// Another view traces against what was built for the window's, about that one's camera: from much
	// further off it has the shadow maps. It has ambient occlusion by its own depth, whose rays start
	// off each surface by the window's draws; and so have the window's halves, to look alike. shortcut:
	// a view past half of kRayTracingRange from the window's, trace it by a structure of its own if one
	// is wanted.
	const bool window = IsWindowView();
	const bool traces =
	    window || (m_view.frameRays &&
	               glm::distance(camera.position, m_view.cameraView.position) < kRayTracingRange / 2.0);
	const bool forOthers = window && !m_otherViews.empty() && m_paths.rayShadows.enabled;
	const bool viewed =
	    window && m_paths.rayTracing.enabled && (m_checkRays || m_debugView == DebugView::Rays);
	const bool sun = m_pView->frameShadows;
	const bool reflections = m_paths.rayReflections.enabled && m_pView->reflections;
	const bool shadows =
	    traces && m_paths.rayShadows.enabled && (sun || m_pView->frameLightsCast || reflections);
	const bool occlusion = window && !m_halves && m_paths.rayOcclusion.enabled && m_ambientOcclusion;
	if (window && m_pRays && (viewed || shadows || occlusion || m_frameTracesProbes || forOthers))
		m_pRays->Gather(
		    draws, m_pView->drawMaterials, m_pView->pStills->Traced(),
		    m_plantDetail == PlantDetail::High, shadows || m_frameTracesProbes || forOthers);

	m_pView->frameRayShadows = shadows && m_debugView != DebugView::ShadowCascades;
	m_pView->frameRayReflections = m_pView->frameRayShadows && reflections;
	m_pView->frameRayOcclusion = occlusion;
	m_pView->frameRays = m_pRays && (viewed || m_pView->frameRayShadows || m_pView->frameRayOcclusion ||
	                                 (window && m_frameTracesProbes) || forOthers);

	// The view of what the maps cost has them all drawn, for itself alone where rays shade the sun.
	const bool weighed = window && m_debugView == DebugView::ShadowCost;
	m_pView->frameFirstMap = m_pView->frameRayShadows && !weighed ? kCloseShadowMap : 0;
	if (m_pView->frameRayShadows)
		m_pView->frameShadows = sun && (weighed || CloseMapReaches(draws, camera));
	m_frameStats.raySun = m_pView->frameRayShadows && sun;
	m_pView->lastSoftShadows = m_pView->frameSoftShadows;
	m_pView->frameSoftShadows = m_paths.softShadows.enabled && m_pView->softShadows &&
	                            m_frameStats.raySun && m_pView->lastImages;
	m_frameStats.softSun = m_pView->frameSoftShadows;
	m_frameStats.rayLights = m_pView->frameRayShadows && m_pView->frameLightsCast;
	m_pView->lastSoftLamps = m_pView->frameSoftLamps;
	m_pView->frameSoftLamps = m_paths.softShadows.enabled && m_pView->softShadows &&
	                          m_pView->frameRayShadows && m_pView->frameLampsSized &&
	                          m_pView->lastImages;
	m_frameStats.softLights = m_pView->frameSoftLamps;
	m_frameStats.rayOcclusion = m_pView->frameRayOcclusion;
	m_frameStats.rayReflections = m_pView->frameRayReflections;
	if (!window)
		return;
	const auto report = [](std::string &last, const char *what, std::string how)
	{
		if (how == last)
			return;
		Core::Log(Core::Severity::Info, kRender, "the {}: {}", what, how);
		last = std::move(how);
	};
	if (m_rayShadows && sun)
		report(
		    m_sunShadowsBy, "sun's shadows",
		    m_pView->frameRayShadows      ? m_paths.softShadows.enabled ? "by rays, soft" : "by rays"
		    : !m_paths.rayShadows.enabled ? "by the cascades: " + m_paths.rayShadows.why
		                                  : "by the cascades, which their debug view shows");
	if (m_pView->frameLightsCast)
		report(
		    m_lightShadowsBy, "local lights' shadows",
		    m_pView->frameRayShadows
		        ? m_paths.softShadows.enabled && m_pView->frameLampsSized ? "by rays, soft" : "by rays"
		    : !m_paths.rayShadows.enabled
		        ? "none, though lights ask for them: " + m_paths.rayShadows.why
		        : "none, in the cascades' debug view");
	if (m_rayReflections)
		report(
		    m_reflectionsBy, "reflections",
		    m_pView->frameRayReflections
		        ? m_paths.glossyReflections.enabled ? "by rays, glossy" : "by rays"
		    : !reflections ? "of the environment: " + m_paths.rayReflections.why
		                   : "of the environment, in the cascades' debug view");
	if (m_rayOcclusion && m_ambientOcclusion)
		report(
		    m_occlusionBy, "ambient occlusion",
		    m_pView->frameRayOcclusion
		        ? m_fineOcclusion ? "by rays" : "by rays, at half size"
		        : "by the screen's depth: " +
		              (m_halves ? std::string{"the window is in halves"} : m_paths.rayOcclusion.why));
}


void Renderer::ResolveMaterials(double time)
{
	std::vector<SceneDrawCommand> &draws = m_pView->drawCollection.draws;
	// What each draw's streamed textures are wanted by (docs/rendering.md, "Streaming textures").
	const TexelView texelView = MakeTexelView(
	    m_pView->cameraView, static_cast<double>(m_pView->targets.extent.width),
	    static_cast<double>(m_pView->targets.extent.height));

	// Those, or `least` where it is not less: a draw that cannot raise it is tested against nothing.
	const auto pixelsOf = [&](const SceneDrawCommand &draw, TexelPixels least)
	{
		const double scale = MaxScale(glm::dmat4{draw.renderTransform});
		least.view = TexelPixelsOf(texelView, draw.bounds, scale, least.view);

		// The cascades it casts into, as the shadow pass picks them (WriteInstances).
		if (m_pView->frameShadows)
			for (const ShadowCascade &cascade : m_pView->frameCascades.cascades)
				if (const double cast = CascadeTexelPixels(cascade, scale);
				    cast > least.cast && (draw.Skinned() || CastsInto(cascade, draw.bounds)))
					least.cast = cast;
		return least;
	};
	m_pView->drawMaterials.assign(draws.size(), nullptr);

	// Each model's entry, kept by the slot its address picks, as PlaceMaterials does.
	std::array<std::pair<const Model *, TexelPixels *>, kPlacedModels> most{};
	std::vector<std::size_t> coming;
	for (std::size_t drawIndex = 0; drawIndex < draws.size(); ++drawIndex)
	{
		const SceneDrawCommand &draw = draws[drawIndex];
		if (draw.model == nullptr)
			continue;
		const bool named = draw.material != nullptr && !draw.material->empty();
		const auto modelsOwn = [&]() -> TexelPixels &
		{
			auto &[pModel, pMost] = most[PlacedSlot(draw.model)];
			if (pModel != draw.model)
			{
				pModel = draw.model;
				pMost = &m_modelPixels[draw.model];
			}
			return *pMost;
		};
		if (!named && draw.screens == nullptr)
		{
			TexelPixels &pixels = modelsOwn();
			pixels = pixelsOf(draw, pixels);
			continue;
		}
		const TexelPixels pixels = pixelsOf(draw, {});
		if (named)
			m_pView->drawMaterials[drawIndex] = m_pMaterials->Resolve(
			    *draw.material, *draw.model, time, m_materialParameters, pixels.view, pixels.cast);

		// Not in a settled run, whose frames hang on no pipeline and so go on as they were recorded:
		// there it draws with its model's own meanwhile.
		if (!m_pPipelines->Settled() && m_pView->drawMaterials[drawIndex] == nullptr && named &&
		    !m_pMaterials->Prefetch(*draw.material))
		{
			coming.push_back(drawIndex);
			continue;
		}
		if (draw.screens != nullptr)
		{
			m_shownScreens.clear();
			for (const Scene::ScreenPlace &place : draw.screens->places)
				if (const std::uint32_t texture = m_pScreens->Element(place.screen);
				    texture != kNoTexture && place.brightness > 0.0f)
					m_shownScreens.push_back({place.place, texture, place.brightness});
			if (const MaterialBinding *pOwn = m_pMaterials->ResolveScreen(
			        m_pView->drawMaterials[drawIndex] != nullptr ? draw.material : nullptr, *draw.model,
			        m_shownScreens, time, m_materialParameters, pixels.view, pixels.cast);
			    pOwn != nullptr)
				m_pView->drawMaterials[drawIndex] = pOwn;
		}
		if (m_pView->drawMaterials[drawIndex] == nullptr)
		{
			TexelPixels &own = modelsOwn();
			own.view = std::max(own.view, pixels.view);
			own.cast = std::max(own.cast, pixels.cast);
		}
	}

	// One whose own material is still on the way is no draw of this frame's, its shadow included, and
	// fades in once it is in, rather than showing its model's and then another.
	if (!coming.empty())
	{
		std::size_t kept = 0;
		for (std::size_t drawIndex = 0; drawIndex < draws.size(); ++drawIndex)
		{
			if (std::ranges::binary_search(coming, drawIndex))
				continue;
			draws[kept] = draws[drawIndex];
			m_pView->drawMaterials[kept++] = m_pView->drawMaterials[drawIndex];
		}
		draws.resize(kept);
		m_pView->drawMaterials.resize(kept);
	}

	// None of what the GPU chooses is masked, whose shadow alone would sample a texture.
	{
		ZoneScopedN("render.stills");
		const std::span<const StillRenderer::Run *const> runs = m_pView->pStills->Runs();
		m_stillPixels.resize(runs.size());
		m_workers.ParallelFor(
		    runs.size(), kRunsAChunk,
		    [&](std::size_t begin, std::size_t end)
		    {
			    for (std::size_t run = begin; run < end; ++run)
			    {
				    // A model has the most of its runs, so one after another of it starts from there.
				    const bool follows = run != begin && runs[run]->model == runs[run - 1]->model;
				    m_stillPixels[run] = m_pView->pStills->TexelPixels(
				        *runs[run], texelView, follows ? m_stillPixels[run - 1] : 0.0);
			    }
		    });
		TexelPixels *pMost = nullptr;
		for (std::size_t run = 0; run < runs.size(); ++run)
		{
			if (run == 0 || runs[run]->model != runs[run - 1]->model)
				pMost = &m_modelPixels[runs[run]->model];
			pMost->view = std::max(pMost->view, m_stillPixels[run]);
		}
	}
}


void Renderer::PlaceMaterials(double time)
{
	// A draw with no material of its own to draw, or one that failed, draws its model's, which are
	// placed once a frame: a draw whose model a draw before it placed, in the slot its address
	// picks, skips the lookup.
	std::array<const Model *, kPlacedModels> placed{};
	const auto place = [&](const Model *model)
	{
		const Model *&slot = placed[PlacedSlot(model)];
		if (slot == model)
			return;
		const TexelPixels &pixels = m_modelPixels[model];
		m_pMaterials->EnsureModel(*model, time, m_materialParameters, pixels.view, pixels.cast);
		for (const Model *pPart : model->m_parts)
			m_pMaterials->EnsureModel(*pPart, time, m_materialParameters, pixels.view, pixels.cast);
		if (m_pPictureSquare != nullptr && !model->m_pictures.empty())
			if (const MaterialBinding *pPictures = m_pMaterials->Resolve(
			        model->m_pictures, *m_pPictureSquare, time, m_materialParameters, pixels.view))
				m_pictures.emplace(model, pPictures);
		slot = model;
	};

	const std::vector<SceneDrawCommand> &draws = m_pView->drawCollection.draws;
	for (std::size_t drawIndex = 0; drawIndex < draws.size(); ++drawIndex)
		if (draws[drawIndex].model != nullptr && m_pView->drawMaterials[drawIndex] == nullptr)
			place(draws[drawIndex].model);
	for (const StillRenderer::Run *pRun : m_pView->pStills->Runs())
		place(pRun->model);
	m_pView->pStills->Dress([this](const Model &model) { return StillLook(model); });
}


void Renderer::WriteMaterials(FrameData &frame, const entt::registry &registry, double time)
{
	// The particles' pictures, each placed once a frame, whether or not anything is alive to show it,
	// so a burst's is in by its cue.
	m_particlePictures.clear();
	for (const auto [entity, emitter] :
	     registry.view<const Scene::ParticleEmitterComponent>(entt::exclude<Scene::HiddenComponent>)
	         .each())
		if (!emitter.material.empty() && !m_particlePictures.contains(emitter.material))
			m_particlePictures.emplace(
			    emitter.material,
			    m_pMaterials->ResolvePicture(emitter.material, time, m_materialParameters));
	ResolveDecals(registry, time);
	const auto collectPlants = [&](ViewState &view)
	{
		const VkExtent2D extent = view.targets.extent;
		const HeldCulling from{
		    view.cameraView,
		    double{static_cast<float>(extent.width) / static_cast<float>(std::max(extent.height, 1u))}};
		view.pPlants->Collect(
		    view.turn, m_plantDetail, registry, view.cameraView, view.held ? view.held->from : from,
		    time, m_materialParameters, m_workers);
	};
	collectPlants(m_view);
	ForOtherViews(collectPlants);
	m_pMaterials->PlanTextures();
	if (m_materialParameters.size() > std::numeric_limits<uint32_t>::max())
		throw std::runtime_error("The frame's material parameters exceed the Vulkan draw offset range");
	const VkDeviceSize bytes = m_materialParameters.size() * sizeof(glm::vec4);
	EnsureCapacity(frame.materials, bytes, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, "material-parameters");
	if (bytes != 0)
		m_pDeviceContext->WriteBuffer(frame.materials, m_materialParameters.data(), bytes);
}


bool Renderer::Streaming() const
{
	return m_pModels->Streaming() || m_pMaterials->Streaming() || m_pPipelines->Making() ||
	       m_frameFillsProbes;
}


std::vector<Scene::ScreenHandle> Renderer::SeenScreens() const
{
	return m_pScreens ? m_pScreens->Seen() : std::vector<Scene::ScreenHandle>{};
}


std::optional<std::uint32_t> Renderer::DrawnLevel(entt::entity entity) const
{
	// The finest of the views', for a character has one pose for them all.
	std::optional<std::uint32_t> finest;
	const auto look = [&](const ViewState &view)
	{
		if (const EntityLevel *found = Core::FindSorted(
		        view.drawnLevels, entt::to_integral(entity),
		        [](const EntityLevel &entry) { return entt::to_integral(entry.entity); }))
			finest = finest ? std::min(*finest, found->level) : found->level;
	};
	look(m_view);
	for (const std::unique_ptr<ViewState> &pView : m_otherViews)
		look(*pView);
	return finest;
}


std::vector<Math::DSphere> Renderer::DrawnBounds(entt::entity entity) const
{
	std::vector<Math::DSphere> balls;
	for (const SceneDrawCommand &draw : m_view.drawCollection.draws)
		if (draw.entity == entity && ThingOf(draw.part) == 0)
			balls.push_back({draw.bounds.centre + m_view.cameraView.position, draw.bounds.radius});
	return balls;
}


std::size_t Renderer::ReloadChangedPrograms()
{
	const std::vector<std::string> rebuilt = m_pPipelines->ReloadChanged();

	// A bake's program changes the frame only through what it bakes: its lookup table at once, here,
	// and its cubes at the next frame's bake (UpdateEnvironment). The reload left the device idle, so
	// no submission reads the sets rewritten.
	const Environment::Rebuilt baked = m_pEnvironment->ProgramsRebuilt(rebuilt);
	if (baked.tables)
		for (ViewFrame &frame : m_pView->frames)
			WriteFrameSet(frame);
	m_environmentStale = m_environmentStale || baked.cubes;

	// As what the bounds' dispatch wrote and the screens' images show, each kept until its own inputs
	// change.
	const auto named = [&](const char *program)
	{ return std::ranges::find(rebuilt, program) != rebuilt.end(); };
	if (named("cluster_bounds"))
		m_pView->clusterBoundsView.reset();
	if (named("overlay") || named("overlay_gradient") || named("overlay_filter"))
		m_pScreens->DrawAgain();
	return rebuilt.size() + m_pMaterials->ReloadChangedPrograms(rebuilt);
}


void Renderer::SetFadeInSeconds(float seconds)
{
	if (!(seconds >= 0.0f) || !std::isfinite(seconds))
		throw std::invalid_argument{"A fade-in is a number of seconds, 0 or more"};

	RetimeFades(seconds);
	m_fadeInSeconds = seconds;
}


void Renderer::RetimeFades(float seconds)
{
	// Each draw fading in, each change of level and each meshlet cut cross-fading, is placed back in
	// time so it is as far in at the new length; at 0 it is whole. One already whole is latched
	// (SelectLods), and one not yet drawn has no time.
	for (EntityLod &entry : m_pView->entityLods)
	{
		entry.shown = RetimeFade(entry.shown, m_presentationTime, m_fadeInSeconds, seconds);
		entry.change.changed =
		    RetimeFade(entry.change.changed, m_presentationTime, m_fadeInSeconds, seconds);
	}
	m_pView->pStills->RetimeFades(m_presentationTime, m_fadeInSeconds, seconds);
	m_pModels->RetimeFades(m_presentationTime, m_fadeInSeconds, seconds);
	m_pMaterials->RetimeFades(m_presentationTime, m_fadeInSeconds, seconds);
}


bool Renderer::PrefetchScene(const Scene::Scene &scene)
{
	// And its probes filled, which begins once its models are in.
	return ModelsIn(scene.Registry()) && (!m_pRays || !m_paths.rayTracing.enabled ||
	                                      m_pProbes->Settled(scene.Registry(), scene.Generation()));
}


void Renderer::FillProbes()
{
	m_pProbes->Ask();
}


bool Renderer::ModelsIn(const entt::registry &registry)
{
	// Settled once every mesh shown would be drawn: its model in, and a model file's mesh posed by its
	// rig, which CollectDraws waits for, so the frame the shell lifts its fade on draws the scene whole
	// rather than fading in what is posed after it. A rig that failed poses nothing, and is not waited
	// for.
	bool settled = true;
	for (const auto [entity, mesh] : registry.view<const Scene::MeshComponent>().each())
	{
		settled = m_pModels->Prefetch(mesh, StoodInFor(registry, entity)) && settled;
		const auto *pRig = registry.try_get<Scene::RigComponent>(entity);
		const bool posed =
		    mesh.shape || pRig == nullptr ||
		    registry.any_of<Scene::HiddenComponent, Animation::SkeletonComponent>(entity) ||
		    m_resources.StatusOf(pRig->rig) == Resource::Status::Failed;
		settled = posed && settled;
	}
	for (const auto [entity, things] : registry.view<const Scene::StillThingsComponent>().each())
		for (const Scene::StillModel &still : things.models)
		{
			Scene::MeshComponent mesh;
			mesh.model = still.model;
			settled = m_pModels->Prefetch(mesh, StoodInFor(registry, entity)) && settled;
			settled = (still.pose.restRevision != 0 ||
			           m_resources.StatusOf(still.rig) == Resource::Status::Failed) &&
			          settled;
		}
	for (const auto [entity, emitter] : registry.view<const Scene::ParticleEmitterComponent>().each())
	{
		if (!emitter.material.empty())
			settled = m_pMaterials->Prefetch(emitter.material) && settled;
		if (emitter.debris)
		{
			Scene::MeshComponent mesh;
			mesh.model = emitter.debris->model;
			settled = m_pModels->Prefetch(mesh) && settled;
		}
	}
	for (const auto [entity, decal] : registry.view<const Scene::DecalComponent>().each())
		settled = m_pMaterials->Prefetch(decal.material) && settled;
	return settled;
}


void Renderer::CollectView(const entt::registry &registry)
{
	const CameraView &camera = m_pView->cameraView;
	FitShadows(registry, camera);
	StillChoice byGpu;
	if (m_stillsByGpu && m_meshlets)
		byGpu = [this](const DrawCollection::Drawn &item) { return StillByGpu(item); };
	const bool whole = m_pView->frameShowsWhole;
	{
		ZoneScopedN("render.collect");
		CollectDraws(
		    registry, camera.position, {m_presentationTime, m_reduceFlashing},
		    whole || m_fadeInSeconds == 0.0f ? 1.0f
		                                     : static_cast<float>(m_pView->seconds) / m_fadeInSeconds,
		    *m_pModels, m_workers, m_pView->drawCollection, byGpu, DebrisDraws(registry));
	}
	m_pView->pStills->Collect(
	    m_pView->drawCollection.things, camera.position, m_presentationTime,
	    whole ? kShownWhole : m_presentationTime, m_fadeInSeconds);

	// The levels of detail are chosen in the view's pixels; an entity's authored levels first, of
	// which only the one its distance picks is drawn, deformed or shadowed.
	PlanHeld(camera);
	m_pView->lastGroupLevels.swap(m_pView->groupLevels);
	SelectAuthoredLevels(
	    m_pView->drawCollection.draws, m_pView->frameLods, m_pView->lastGroupLevels,
	    m_pView->groupLevels);
	FinestDrawnLevels(m_pView->drawCollection.draws, m_pView->drawnLevels);
}


void Renderer::PlanHeld(const CameraView &camera)
{
	const glm::dvec2 extent{m_pView->targets.extent.width, m_pView->targets.extent.height};
	const double aspect = extent.x / std::max(extent.y, 1.0);
	if (!m_canHold || !IsWindowView())
		m_pView->held.reset();
	else if (m_pView->held)
		m_pView->held->begins = false;
	else
		m_pView->held = ViewState::Held{.from = {camera, aspect}};
	const HeldCulling from = m_pView->held ? m_pView->held->from : HeldCulling{camera, aspect};
	m_pView->frameLods = MakeLodSelection(from.camera, extent.y, double{m_lodThreshold});
	m_pView->frameLods.from = from.camera.position - camera.position;
	m_pView->chosenFrustum = ViewFrustum(from.camera, from.aspect);
	for (glm::dvec4 &plane : m_pView->chosenFrustum.planes)
		plane.w -= glm::dot(glm::dvec3{plane}, m_pView->frameLods.from);
}


std::unique_ptr<ViewState> Renderer::MakeView(entt::entity camera, VkExtent2D extent)
{
	auto pView = std::make_unique<ViewState>();
	pView->camera = camera;
	pView->targets.extent = extent;

	const ViewScope scope{*this, *pView};
	CreateViewSets();
	CreateTargets();
	CreateClusterBuffers();
	CreateViewFrames();
	WritePostSets();
	CreateViewRenderers();
	return pView;
}


void Renderer::PlanViews(
    const entt::registry &registry, std::span<const ScreenSource> screens, bool sceneReplaced)
{
	m_drawnViews.clear();
	const auto asked =
	    registry.view<const Scene::ScreenCameraComponent, const Scene::CameraComponent>();
	const entt::entity half = Scene::HalfCamera(registry);
	const auto gone = std::stable_partition(
	    m_otherViews.begin(), m_otherViews.end(),
	    [&](const std::unique_ptr<ViewState> &pView)
	    {
		    if (pView->half)
		    {
			    const VkExtent2D extent = HalfExtent(true);
			    return !sceneReplaced && pView->camera == half &&
			           pView->targets.extent.width == extent.width &&
			           pView->targets.extent.height == extent.height;
		    }
		    return !sceneReplaced && registry.valid(pView->camera) && asked.contains(pView->camera) &&
		           asked.get<const Scene::ScreenCameraComponent>(pView->camera).screen ==
		               pView->screen &&
		           m_pScreens->Element(pView->screen) != kNoTexture;
	    });
	for (auto view = gone; view != m_otherViews.end(); ++view)
		m_retiredViews.emplace_back(m_frameNumber, std::move(*view));
	m_otherViews.erase(gone, m_otherViews.end());

	if (half != entt::null)
	{
		auto found = std::ranges::find(m_otherViews, true, &ViewState::half);
		if (found == m_otherViews.end())
		{
			found = m_otherViews.insert(m_otherViews.end(), MakeView(half, HalfExtent(true)));
			(*found)->half = true;
		}
		m_drawnViews.push_back(found->get());
	}

	// By the clock, not by a count of frames, so that a fixed-step run draws the same pictures however
	// many frames it held its clock for as it loaded; in those, all of them, as the window's view is.
	const bool held = m_view.seconds <= 0.0;
	std::vector<Scene::ScreenHandle> viewed;
	ViewState *pLongest = nullptr;
	double longest = 0.0;
	for (const auto [entity, onto, camera] : asked.each())
	{
		const auto source = std::ranges::find(screens, onto.screen, &ScreenSource::screen);
		if (source == screens.end() || m_pScreens->Element(onto.screen) == kNoTexture ||
		    std::ranges::find(viewed, onto.screen) != viewed.end())
			continue;
		viewed.push_back(onto.screen);
		if (std::ranges::find(m_pScreens->Seen(), onto.screen) == m_pScreens->Seen().end())
			continue;
		auto found = std::ranges::find(m_otherViews, onto.screen, &ViewState::screen);
		if (found == m_otherViews.end())
		{
			if (m_otherViews.size() == kMostOtherViews + (half != entt::null ? 1 : 0))
			{
				if (!std::exchange(m_viewsRefused, true))
					Core::Log(
					    Core::Severity::Warning, kRender,
					    "more than {} cameras draw onto screens: those past them draw nothing",
					    kMostOtherViews);
				continue;
			}
			found = m_otherViews.insert(
			    m_otherViews.end(), MakeView(entity, {source->width, source->height}));
			(*found)->screen = onto.screen;
		}
		ViewState &view = **found;
		view.camera = entity;
		view.reflections = onto.reflections;
		view.softShadows = onto.softShadows;
		view.ambientOcclusion = onto.ambientOcclusion;
		const double since = view.drawnAt ? m_presentationTime - *view.drawnAt : 0.0;
		if (!view.drawnAt || held || onto.rate <= 0.0f)
			m_drawnViews.push_back(&view);
		else if (const double late = since + kRateSlack - 1.0 / double{onto.rate};
		         late >= 0.0 && (pLongest == nullptr || late > longest))
		{
			pLongest = &view;
			longest = late;
		}
	}
	if (pLongest != nullptr)
		m_drawnViews.push_back(pLongest);
	m_pScreens->SetViews(viewed);

	for (ViewState *pView : m_drawnViews)
	{
		pView->cameraView = CameraViewOf(registry, pView->camera);
		pView->seconds = pView->drawnAt ? std::max(m_presentationTime - *pView->drawnAt, 0.0) : 0.0;
		NoteCut(*pView);
		pView->frameShowsWhole = !pView->drawnAt || pView->frameCut || m_view.frameShowsWhole;

		// The vertices its last frame drew are the other slot's only where that was the last frame.
		if (pView->drawnFrame + 1 != m_frameNumber)
			pView->lastDeforms.assign(pView->lastDeforms.size(), {});
		pView->drawnAt = m_presentationTime;
		pView->drawnFrame = m_frameNumber;
		pView->pStills->BeginFrame(m_frameNumber, pView->turn);
	}
}


void Renderer::WaitForFrame()
{
	if (m_acquired)
		return;
	{
		const Profile::ScopedEvent event{kDeviceWaits, "the frame before"};
		RequireSuccess(
		    vkWaitForFences(
		        m_pDeviceContext->GetLogicalDevice(), 1, m_frames[m_currentFrame].inFlight.Address(),
		        VK_TRUE, UINT64_MAX),
		    std::format("waiting for the last frame of slot {}", m_currentFrame));
	}

	// One that is out of date is for Render to make again, which says so to its caller.
	m_acquired = AcquireImage();
}


VkResult Renderer::AcquireImage()
{
	const VkDevice device = m_pDeviceContext->GetLogicalDevice();

	// Present reads this index, and it is written here alone: a recreate can change the image count
	// behind it, and the next acquire replaces it before the next present looks at it.
	std::uint32_t &imageIndex = m_presentImageIndex;
	VkResult acquired = VK_SUCCESS;
	if (m_pSwapchain->IsOffscreen())
		imageIndex = m_pSwapchain->NextOffscreenImage();
	else
	{
		const Profile::ScopedEvent event{kDeviceWaits, "an image to draw to"};
		acquired = vkAcquireNextImageKHR(
		    device, m_pSwapchain->GetVkSwapchainHandle(), UINT64_MAX,
		    m_frames[m_currentFrame].imageAvailable, VK_NULL_HANDLE, &imageIndex);
	}
	if (acquired != VK_SUCCESS && acquired != VK_SUBOPTIMAL_KHR)
		return acquired;
	if (m_imagesInFlight[imageIndex] != VK_NULL_HANDLE)
	{
		const Profile::ScopedEvent event{kDeviceWaits, "the image's last frame"};
		RequireSuccess(
		    vkWaitForFences(device, 1, &m_imagesInFlight[imageIndex], VK_TRUE, UINT64_MAX),
		    std::format("waiting for the frame that last drew swapchain image {}", imageIndex));
	}
	return acquired;
}


bool Renderer::Render(
    const Scene::Scene &scene, const DebugDraw &debugDraw, const Overlay &overlay,
    std::span<const ScreenSource> screens, double presentationTime)
{
	FrameData &frame = m_frames[m_currentFrame];
	ViewFrame &viewFrame = m_pView->Frame();
	const VkDevice device = m_pDeviceContext->GetLogicalDevice();
	WaitForFrame();
	frame.ahead = {};

	// The slot's last frame is done, and with it everything retired long enough ago to free: frames up
	// to this one less kFramesInFlight.
	std::erase_if(
	    m_retired,
	    [&](const Retired &retired) { return retired.frame + kFramesInFlight <= m_frameNumber; });
	PlanCosts();
	m_pPipelines->Take();
	std::uint32_t fits = scene.Registry().view<const Scene::DecalComponent>().empty() ? 0 : kFitsDecals;
	for (const auto [entity, light] : scene.Registry().view<const Scene::LightComponent>().each())
		if (light.shape || !light.profile.empty() || !light.pattern.empty())
		{
			fits |= kFitsShapes;
			break;
		}
	if (m_pRays && !scene.Registry().view<const Scene::ProbeVolumeComponent>().empty())
		fits |= kFitsProbes;
	for (const auto [entity, haze] : scene.Registry().view<const Scene::HazeComponent>().each())
		fits |= haze.boxed ? kFitsHaze | kFitsHazeBox : kFitsHaze;
	if (!scene.Registry().view<const Scene::FogComponent>().empty())
		fits |= kFitsFogs;
	if (m_seesAir)
		fits |= kFitsAir;
	if (m_pMaterials->HasWater())
		fits |= kFitsWater;
	if (m_pRays && m_pRays->HasPanes())
		fits |= m_pRays->HasPanePictures() ? kFitsPanes | kFitsPanePictures : kFitsPanes;
	if (WantsShafts(scene.Registry()))
	{
		fits |= kFitsShafts;
		m_pShaftPrograms->Ask(
		    *m_pPipelines, m_frameSetLayout, m_textureSetLayout,
		    m_rayShadows ? m_pRays->SetLayout() : VK_NULL_HANDLE);
	}
	if (fits != 0)
		m_pPipelines->FitLights(fits);
	m_canHold = m_pPipelines->HoldCulling(m_holdsCulling) && m_holdsCulling;
	m_pMaterials->MeasureCosts(IsCostView(m_debugView));
	m_pMaterials->BeginFrame(m_frameNumber, m_materialParameters);
	m_pModels->BeginFrame(m_frameNumber, m_currentFrame);
	if (m_pRays)
		m_pRays->BeginFrame(m_frameNumber);
	std::erase_if(
	    m_retiredViews,
	    [&](const auto &retired) { return retired.first + kFramesInFlight <= m_frameNumber; });
	m_pView->pStills->BeginFrame(m_frameNumber, m_pView->turn);
	ReadSlot(m_currentFrame);
	if (const bool halves = Scene::HalfCamera(scene.Registry()) != entt::null; halves != m_halves)
	{
		RequireSuccess(m_pDeviceContext->WaitIdle(), "waiting to divide the window");
		m_halves = halves;
		RemakeWindowTargets();
	}

	// Recreated and acquired again rather than the frame skipped: when the display server's resize
	// arrives is its own timing, and a frame that draws nothing resolves no material, so a fixed-step
	// run's loads, and the frame it shoots, would follow that timing (12,383 pixels of dock-sequence
	// under load, 2026-11-18). A failed acquire signals nothing, so the semaphore is free to reuse.
	// Once, or until it draws where the frame must, giving up after a few: a swapchain out of date
	// through those is not settling. Every frame must where asked (RendererOptions::drawEveryFrame),
	// and one whose overlays save a layer as a texture, which no later frame's do.
	constexpr int kMaxRecreates = 8;
	const bool mustDraw = m_drawEveryFrame || SavesLayer(overlay) ||
	                      std::ranges::any_of(
	                          screens, [](const ScreenSource &source)
	                          { return source.overlay != nullptr && SavesLayer(*source.overlay); });
	VkResult acquired = *std::exchange(m_acquired, std::nullopt);
	bool recreated = false;
	for (int recreates = 0;
	     acquired == VK_ERROR_OUT_OF_DATE_KHR && recreates < (mustDraw ? kMaxRecreates : 1);
	     ++recreates)
	{
		if (!RecreateSwapchain())
			return recreated;
		recreated = true;
		acquired = AcquireImage();
	}
	if (acquired == VK_ERROR_OUT_OF_DATE_KHR)
	{
		if (m_drawEveryFrame)
			throw std::runtime_error(
			    std::format("the swapchain was still out of date after {} recreates", kMaxRecreates));
		return true;
	}
	if (acquired != VK_SUBOPTIMAL_KHR)
		RequireSuccess(acquired, "acquiring a swapchain image");

	const bool offscreen = m_pSwapchain->IsOffscreen();
	const std::uint32_t imageIndex = m_presentImageIndex;
	m_imagesInFlight[imageIndex] = frame.inFlight;

	// Models and named materials are keyed on what the scene names, not on addresses, so a scene
	// whose contents were replaced leaves none of them stale: the ones the new contents still draw
	// are kept, loads in flight and all, and the rest are released once this frame has resolved
	// the new contents' own, into queues that wait out the frames in flight. As the scene runs, a
	// model nothing resolves stays until memory needs its room (ModelCache::EvictIdle).
	const bool sceneReplaced = m_sceneGeneration && *m_sceneGeneration != scene.Generation();
	const bool sceneFirstFrame = !m_sceneGeneration || sceneReplaced;
	m_sceneGeneration = scene.Generation();

	// A draw first drawn this frame is whole where nothing it appears over has been seen: on its
	// scene's first frame, under a whole screen fade, and on the first frame after one, which shows
	// what loaded while it held (the shell's prefetch lifts its fade on the frame its last model is
	// in).
	m_pView->frameShowsWhole = sceneFirstFrame || m_fade >= 1.0f || m_lastFade >= 1.0f;
	m_lastFade = m_fade;

	// A replaced scene's emitters are other emitters, whatever their entities are numbered.
	if (sceneReplaced)
	{
		m_particlePool.Clear();
		m_debris.Clear();
		for (FrameData &each : m_frames)
			each.debrisReads.reset();
		m_pView->entityLods.clear();
		m_pView->groupLevels.clear();
		m_pView->drawCollection.standIns.clear();
		m_pView->pStills->Clear();
		m_pView->lastView.reset();
		m_pView->held.reset();
	}
	const double seconds =
	    m_lastPresentationTime ? std::max(presentationTime - *m_lastPresentationTime, 0.0) : 0.0;
	m_lastPresentationTime = presentationTime;
	m_presentationTime = presentationTime;

	const CameraView camera = ActiveCameraView(scene.Registry());
	m_pView->camera = Scene::ActiveCamera(scene.Registry());
	m_pView->cameraView = camera;
	m_pView->seconds = seconds;
	NoteCut(*m_pView);

	// The frame is recorded from here, so the pages it places are copied in by it, and the levels it
	// loads are what its draws are given; the deformed vertices, and what rays are traced against, are
	// as the last frame had them.
	{
		ZoneScopedN("render.stream");

		// What is loaded is a new shot's from its first frame: a level, a page or a texture that was
		// coming in over the last shot is in. What loads after fades in as ever.
		if (m_pView->frameCut)
			m_pView->frameShowsWhole = true;
		m_pModels->Stream(presentationTime, m_pView->frameCut ? 0.0f : m_fadeInSeconds);
		if (m_pView->frameCut)
			RetimeFades(0.0f);
		m_pModels->LoadLevels(
		    m_frameStats.deformedBytes + m_frameStats.rayModelBytes + m_frameStats.rayDeformedBytes +
		    m_frameStats.rayTopBytes);
	}
	m_stillModels.clear();
	CollectView(scene.Registry());
	const std::vector<SceneDrawCommand> &draws = m_pView->drawCollection.draws;
	UpdateEnvironment(scene.Registry(), sceneReplaced, camera, draws);
	UpdateGrade(scene.Registry(), seconds);

	// The materials first: a draw's batch is keyed on the one it resolved to; and the cascades before
	// them, above, which a masked material's shadow samples its base colour in.
	{
		ZoneScopedN("render.materials");
		m_pMaterials->SetFadeClock(
		    presentationTime, m_pView->frameShowsWhole ? kShownWhole : presentationTime,
		    m_fadeInSeconds);
		m_pMaterials->SetCalm(m_reduceFlashing);
		m_pScreens->Follow(screens, m_frameNumber);
		PlanViews(scene.Registry(), screens, sceneReplaced);
		m_modelPixels.clear();
		m_pictures.clear();
		ResolveMaterials(presentationTime);
		ForOtherViews(
		    [&](ViewState &)
		    {
			    CollectView(scene.Registry());
			    ResolveMaterials(presentationTime);
		    });
		PlaceMaterials(presentationTime);
		ForOtherViews([&](ViewState &) { PlaceMaterials(presentationTime); });
		WriteMaterials(frame, scene.Registry(), presentationTime);
		MakeCosts(frame);
	}
	if (sceneReplaced)
	{
		m_pView->sceneExposure.reset();
		m_pModels->ReleaseUnresolved();
		m_pMaterials->ReleaseUnresolved();
	}
	{
		ZoneScopedN("render.write");

		// The other views' levels before the frame is written, whose deformed vertices are for them
		// all; and the rest of theirs after it, by what it settled of what they share.
		{
			ZoneScopedN("render.lods");
			SelectLods(draws);
		}
		ForOtherViews([&](ViewState &view) { SelectLods(view.drawCollection.draws); });
		WriteFrame(viewFrame, scene.Registry(), camera, draws, seconds);
		const FrameStats windowStats = m_frameStats;
		ForOtherViews(
		    [&](ViewState &view)
		    {
			    WriteFrame(
			        view.Frame(), scene.Registry(), view.cameraView, view.drawCollection.draws,
			        view.seconds);
		    });
		m_frameStats = windowStats;
		m_frameStats.otherViews = static_cast<std::uint32_t>(m_drawnViews.size());
	}
	if (!screens.empty())
		PrepareScreens(overlay);
	WeighShadows(draws);
	WriteMotions(viewFrame, draws);
	ForOtherViews(
	    [&](ViewState &view)
	    {
		    WriteMotions(view.Frame(), view.drawCollection.draws);

		    // Its turn's set names what is the slot's too, which is another's than when it was last
		    // drawn.
		    WriteFrameSet(view.Frame());
		    RefreshGradeSet();
		    if (!view.half)
			    m_pScreens->PrepareView(m_currentFrame, view.screen);
	    });
	WriteCosts(frame, draws);
	m_testedLineVertices = WriteLines(frame, debugDraw, camera.position);
	if (m_checkClusters && viewFrame.gridReadback.handle == VK_NULL_HANDLE)
	{
		const std::string slot = std::to_string(m_currentFrame);
		viewFrame.gridReadback = m_pDeviceContext->CreateBuffer(
		    m_pView->clusterGrid.size, VK_BUFFER_USAGE_TRANSFER_DST_BIT, MemoryUse::Readback,
		    "cluster-grid-readback-" + slot);
		viewFrame.indexReadback = m_pDeviceContext->CreateBuffer(
		    m_pView->lightIndices.size, VK_BUFFER_USAGE_TRANSFER_DST_BIT, MemoryUse::Readback,
		    "light-indices-readback-" + slot);
	}
	if (viewFrame.exposureReadback.handle == VK_NULL_HANDLE)
		viewFrame.exposureReadback = m_pDeviceContext->CreateBuffer(
		    kExposureReadBytes, VK_BUFFER_USAGE_TRANSFER_DST_BIT, MemoryUse::Readback,
		    "exposure-readback-" + std::to_string(m_currentFrame));
	m_pOverlay->Prepare(
	    m_currentFrame, overlay, m_pSwapchain->GetExtents(),
	    [this](Scene::ScreenHandle screen) { return m_pScreens->View(screen); });
	frame.reads = ReadsBack();
	if (frame.reads)
	{
		const VkExtent2D extent = m_pSwapchain->GetExtents();
		const VkDeviceSize bytes = VkDeviceSize{extent.width} * extent.height * 4;
		if (frame.screenshotReadback.size < bytes)
		{
			frame.screenshotReadback = {};
			frame.screenshotReadback = m_pDeviceContext->CreateBuffer(
			    bytes, VK_BUFFER_USAGE_TRANSFER_DST_BIT, MemoryUse::Readback,
			    "screenshot-readback-" + std::to_string(m_currentFrame));
		}
		frame.screenshotRequests = std::exchange(m_screenshotRequests, {});
		frame.screenshotExtent = extent;
		frame.screenshotFormat = m_pSwapchain->GetImageFormat();
	}
	{
		ZoneScopedN("render.record");
		const auto began = std::chrono::steady_clock::now();
		Record(frame, imageIndex);
		m_frameStats.recordSeconds =
		    std::chrono::duration<double>(std::chrono::steady_clock::now() - began).count();
	}

	VkSubmitInfo submitInfo{};
	submitInfo.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;

	// The first use of the swapchain image waits at the colour-output stage (PassBarriers'
	// source scope for Present), so the acquire's semaphore is waited on there.
	const VkPipelineStageFlags waitStage = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;

	// Offscreen nothing was acquired and nothing presents, so the frame's fence orders it alone.
	submitInfo.waitSemaphoreCount = offscreen ? 0 : 1;
	submitInfo.pWaitSemaphores = frame.imageAvailable.Address();
	submitInfo.pWaitDstStageMask = &waitStage;
	frame.ahead = m_pDeviceContext->TakeAhead();
	std::vector<VkCommandBuffer> commandBuffers{
	    frame.ahead.commandBuffers.begin(), frame.ahead.commandBuffers.end()};
	commandBuffers.push_back(frame.commandBuffer);
	submitInfo.commandBufferCount = static_cast<std::uint32_t>(commandBuffers.size());
	submitInfo.pCommandBuffers = commandBuffers.data();
	submitInfo.signalSemaphoreCount = offscreen ? 0 : 1;
	submitInfo.pSignalSemaphores = m_renderFinished[imageIndex].Address();

	RequireSuccess(
	    vkResetFences(device, 1, frame.inFlight.Address()),
	    std::format("resetting the fence of slot {}", m_currentFrame));
	RequireSuccess(
	    vkQueueSubmit(m_pDeviceContext->GetGraphicsQueue(), 1, &submitInfo, frame.inFlight),
	    std::format("submitting the frame of slot {}", m_currentFrame));
	m_frameStats.sent = std::chrono::steady_clock::now();

	return Present() || recreated;
}


void Renderer::PrepareScreens(const Overlay &overlay)
{
	const auto look = [](ViewState &view)
	{
		view.seenScreens.clear();
		const auto see = [&view](const DrawBatch &batch)
		{
			const auto *pMaterial = static_cast<const MaterialBinding *>(batch.key.material);
			if (pMaterial != nullptr && pMaterial->screen != kNoTexture)
				view.seenScreens.push_back(pMaterial->screen);
		};
		std::ranges::for_each(view.viewBatches, see);
		for (const SortedBatch &sorted : view.transparentBatches)
			if (!sorted.particles)
				see(sorted.batch);
	};
	look(m_view);
	std::ranges::for_each(m_drawnViews, [&](ViewState *pView) { look(*pView); });

	// And what another view last showed, on a screen that is itself seen: not two that see only each
	// other's.
	m_seenScreens = m_view.seenScreens;

	// And those the UI shows, which are few or none.
	for (const auto &[id, texture] : overlay.Textures())
		if (!texture.screen.IsNull() &&
		    std::ranges::find(overlay.Draws(), id, &OverlayDraw::texture) != overlay.Draws().end())
			m_seenScreens.push_back(m_pScreens->Element(texture.screen));
	std::vector<const ViewState *> unseen;
	unseen.reserve(m_otherViews.size());
	for (const std::unique_ptr<ViewState> &pView : m_otherViews)
		unseen.push_back(pView.get());
	for (bool found = true; std::exchange(found, false);)
		std::erase_if(
		    unseen,
		    [&](const ViewState *pView)
		    {
			    if (!pView->half &&
			        std::ranges::find(m_seenScreens, m_pScreens->Element(pView->screen)) ==
			            m_seenScreens.end())
				    return false;
			    m_seenScreens.insert(
			        m_seenScreens.end(), pView->seenScreens.begin(), pView->seenScreens.end());
			    found = true;
			    return true;
		    });
	m_frameStats.screensDrawn = m_pScreens->Prepare(m_currentFrame, m_seenScreens);
}


bool Renderer::Present()
{
	const uint32_t imageIndex = m_presentImageIndex;
	VkPresentInfoKHR presentInfo{};
	presentInfo.sType = VK_STRUCTURE_TYPE_PRESENT_INFO_KHR;
	presentInfo.waitSemaphoreCount = 1;
	presentInfo.pWaitSemaphores = m_renderFinished[imageIndex].Address();
	const VkSwapchainKHR swapchain = m_pSwapchain->GetVkSwapchainHandle();
	presentInfo.swapchainCount = 1;
	presentInfo.pSwapchains = &swapchain;
	presentInfo.pImageIndices = &imageIndex;

	const VkResult result = [&]
	{
		if (m_pSwapchain->IsOffscreen())
			return VK_SUCCESS;
		const Profile::ScopedEvent event{kDeviceWaits, "the present"};
		return vkQueuePresentKHR(m_pDeviceContext->GetPresentQueue(), &presentInfo);
	}();

	// Out of date is not one answer either side of a submit. Render's acquire recreates and tries
	// again with the frame slot untouched, because nothing was queued; the frame has been queued here,
	// so the slot is spent whether or not the swapchain survives the present, and it moves.
	const bool outOfDate =
	    result == VK_ERROR_OUT_OF_DATE_KHR || m_pWindow->HasBeenResized() || m_pSwapchain->IsStale();
	if (result != VK_SUBOPTIMAL_KHR && result != VK_ERROR_OUT_OF_DATE_KHR)
		RequireSuccess(result, "presenting a swapchain image");

	m_currentFrame = (m_currentFrame + 1) % kFramesInFlight;
	m_pView->turn = (m_pView->turn + 1) % kViewTurns;
	for (ViewState *pView : m_drawnViews)
		pView->turn = (pView->turn + 1) % kViewTurns;
	++m_frameNumber;
	if (outOfDate)
	{
		(void)RecreateSwapchain();
		return true;
	}
	return false;
}


void Renderer::Record(FrameData &frame, uint32_t imageIndex)
{
	const VkCommandBuffer commandBuffer = frame.commandBuffer;
	if (vkResetCommandBuffer(commandBuffer, 0) != VK_SUCCESS)
		throw std::runtime_error("failed to reset command buffer");
	VkCommandBufferBeginInfo beginInfo{};
	beginInfo.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
	beginInfo.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
	if (vkBeginCommandBuffer(commandBuffer, &beginInfo) != VK_SUCCESS)
		throw std::runtime_error("failed to begin recording command buffer");

	// A message raised while a command executes names the frame region it came from, which is
	// the difference between "a draw in frame N reads a freed buffer" and a usable bug report.
	// Labels are commands, so they go inside the recording.
	m_pDeviceContext->BeginDebugLabel(commandBuffer, "frame-image-" + std::to_string(imageIndex));
	m_pProfiler->BeginFrame(commandBuffer, m_currentFrame);
	m_pModels->RecordUploads(commandBuffer);
	m_pMaterials->RecordUploads(commandBuffer);
	m_pProbes->RecordNew(commandBuffer);
	m_pShaftPrograms->RecordNew(commandBuffer);
	for (StagedGrade &staged : m_stagedGrades)
	{
		RecordGradeCopy(commandBuffer, staged.staging, staged.image, staged.size);
		m_retired.push_back({m_frameNumber, {}, std::move(staged.staging)});
	}
	m_stagedGrades.clear();

	const Plans &plans = (m_pView->frameRays ? m_rayPlans : m_plans).at(m_frameLandings ? 1 : 0);
	const PassPlan &plan = m_pView->frameRefraction ? plans.refraction
	                       : m_pView->frameSoft     ? plans.soft
	                                                : plans.plain;
	RecordPasses(frame, commandBuffer, plan, BoundResources(imageIndex), imageIndex);
	m_pModels->RecordFeedback(commandBuffer);
	RecordMeshletReadback(m_pView->Frame(), commandBuffer);

	m_pDeviceContext->EndDebugLabel(commandBuffer);
	if (vkEndCommandBuffer(commandBuffer) != VK_SUCCESS)
		throw std::runtime_error("failed to record command buffer");
}


std::vector<BoundResource> Renderer::BoundResources(uint32_t imageIndex) const
{
	std::vector<BoundResource> bound(m_passes.ResourceCount());
	bound[m_shadowMapResource.index] = {m_shadowMap.handle, VK_IMAGE_ASPECT_DEPTH_BIT};
	bound[m_canopyResource.index] = {m_canopyImage.handle, VK_IMAGE_ASPECT_COLOR_BIT};
	bound[m_sceneColourResource.index] = {
	    m_pView->targets.sceneColour.handle, VK_IMAGE_ASPECT_COLOR_BIT};
	bound[m_depthResource.index] = {m_pView->targets.depth.handle, VK_IMAGE_ASPECT_DEPTH_BIT};
	bound[m_stencilResource.index] = {m_pView->targets.depth.handle, VK_IMAGE_ASPECT_STENCIL_BIT};
	bound[m_normalsResource.index] = {m_pView->targets.normals.image.handle, VK_IMAGE_ASPECT_COLOR_BIT};
	bound[m_objectIdsResource.index] = {
	    m_pView->targets.objectIds.image.handle, VK_IMAGE_ASPECT_COLOR_BIT};
	bound[m_depthCopyResource.index] = {m_pView->targets.depthCopy.handle, VK_IMAGE_ASPECT_DEPTH_BIT};
	bound[m_stencilCopyResource.index] = {
	    m_pView->targets.depthCopy.handle, VK_IMAGE_ASPECT_STENCIL_BIT};
	bound[m_accessResource.index] = {m_pView->targets.access.image.handle, VK_IMAGE_ASPECT_COLOR_BIT};
	bound[m_halfAccessResource.index] = {
	    m_pView->targets.halfAccess.image.handle, VK_IMAGE_ASPECT_COLOR_BIT};
	bound[m_halfAccessBlurredResource.index] = {
	    m_pView->targets.halfAccessBlurred.image.handle, VK_IMAGE_ASPECT_COLOR_BIT};
	bound[m_accessBlurredResource.index] = {
	    m_pView->targets.accessBlurred.image.handle, VK_IMAGE_ASPECT_COLOR_BIT};
	for (std::uint32_t level = 0; level < kBloomLevelCount; ++level)
		bound[m_bloomResources[level].index] = {
		    m_pView->targets.bloom[level].image.handle, VK_IMAGE_ASPECT_COLOR_BIT};
	for (std::uint32_t index = 0; index < 2; ++index)
		bound[m_floodResources[index].index] = {
		    m_pView->targets.flood[index].image.handle, VK_IMAGE_ASPECT_COLOR_BIT};
	bound[m_depthOfFieldResource.index] = {
	    m_pView->targets.depthOfField.image.handle, VK_IMAGE_ASPECT_COLOR_BIT};
	bound[m_lensCirclesResource.index] = {
	    m_pView->targets.lensCircles.image.handle, VK_IMAGE_ASPECT_COLOR_BIT};
	bound[m_lensTilesResource.index] = {
	    m_pView->targets.lensTiles.image.handle, VK_IMAGE_ASPECT_COLOR_BIT};
	bound[m_sweepsResource.index] = {m_pView->targets.sweeps.image.handle, VK_IMAGE_ASPECT_COLOR_BIT};
	bound[m_tileSweepsResource.index] = {
	    m_pView->targets.tileSweeps.image.handle, VK_IMAGE_ASPECT_COLOR_BIT};
	bound[m_sweepTilesResource.index] = {
	    m_pView->targets.sweepTiles.image.handle, VK_IMAGE_ASPECT_COLOR_BIT};
	bound[m_flareBrightResource.index] = {
	    m_pView->targets.flareBright.image.handle, VK_IMAGE_ASPECT_COLOR_BIT};
	bound[m_flareDiscsResource.index] = {
	    m_pView->targets.flareDiscs.image.handle, VK_IMAGE_ASPECT_COLOR_BIT};
	bound[m_flaresResource.index] = {m_pView->targets.flares.image.handle, VK_IMAGE_ASPECT_COLOR_BIT};
	bound[m_hdrResource.index] = {Hdr(m_pView->turn).image.handle, VK_IMAGE_ASPECT_COLOR_BIT};
	bound[m_motionResource.index] = {m_pView->targets.motion.image.handle, VK_IMAGE_ASPECT_COLOR_BIT};
	bound[m_lastDepthsResource.index] = {VK_NULL_HANDLE, 0, m_pView->targets.lastDepths.handle};
	if (m_softShadows)
	{
		const auto bind = [&](PassResource resource, const Target &target)
		{ bound[resource.index] = {target.image.handle, VK_IMAGE_ASPECT_COLOR_BIT}; };
		bind(m_shadowRaysResource, m_pView->targets.shadowRays);
		bind(m_shadowTilesResource, m_pView->targets.shadowTiles);
		bind(m_shadowHistoryResource, m_pView->targets.shadowHistory[m_pView->turn]);
		bind(m_maskAcrossResource, m_pView->targets.maskAcross);
		bind(m_sunMaskResource, m_pView->targets.sunMask);
		bind(m_lampsResource, m_pView->targets.lamps[m_pView->turn]);
		bind(m_lampHistoryResource, m_pView->targets.lampHistory[m_pView->turn]);
		bind(m_lampMaskResource, m_pView->targets.lampMask);
	}
	if (m_glossyReflections)
	{
		const auto bind = [&](PassResource resource, const Target &target)
		{ bound[resource.index] = {target.image.handle, VK_IMAGE_ASPECT_COLOR_BIT}; };
		bind(m_glossyPixelsResource, m_pView->targets.glossyPixels);
		bind(m_glossyRaysResource, m_pView->targets.glossyRays);
		bind(m_glossyWeightsResource, m_pView->targets.glossyWeights);
		bind(m_glossyTilesResource, m_pView->targets.glossyTiles[m_pView->turn]);
		bind(m_glossyLightResource, m_pView->targets.glossyLight[m_pView->turn]);
		bind(m_glossySurfacesResource, m_pView->targets.glossySurfaces[m_pView->turn]);
	}
	bound[m_opaqueCopyResource.index] = {m_pView->targets.opaqueCopy.handle, VK_IMAGE_ASPECT_COLOR_BIT};
	bound[m_swapchainResource.index] = {m_pSwapchain->GetImage(imageIndex), VK_IMAGE_ASPECT_COLOR_BIT};
	bound[m_uiStencilResource.index] = {m_uiStencil.handle, VK_IMAGE_ASPECT_STENCIL_BIT};
	bound[m_clusterBoundsResource.index] = {VK_NULL_HANDLE, 0, m_pView->clusterBounds.handle};
	bound[m_clusterGridResource.index] = {VK_NULL_HANDLE, 0, m_pView->clusterGrid.handle};
	bound[m_exposureResource.index] = {VK_NULL_HANDLE, 0, m_pView->exposure.handle};
	bound[m_lightIndicesResource.index] = {VK_NULL_HANDLE, 0, m_pView->lightIndices.handle};
	bound[m_decalClustersResource.index] = {VK_NULL_HANDLE, 0, m_pView->decalClusters.handle};
	bound[m_particlesResource.index] = {VK_NULL_HANDLE, 0, m_particles.handle};
	bound[m_particleOrderResource.index] = {VK_NULL_HANDLE, 0, m_particleOrder.handle};
	bound[m_deformedResource.index] = {VK_NULL_HANDLE, 0, m_frames[m_currentFrame].deformed.handle};
	if (m_meshlets)
		bound[m_pyramidResource.index] = {
		    VK_NULL_HANDLE, 0, m_pView->frames[m_pView->turn].pyramid.handle};
	if (m_pRays)
		bound[m_structuresResource.index] = {.allMemory = true};
	return bound;
}


void Renderer::RecordPasses(
    FrameData &frame, VkCommandBuffer commandBuffer, const PassPlan &plan,
    std::span<const BoundResource> bound, uint32_t imageIndex)
{
	const bool window = IsWindowView();
	ViewFrame &viewFrame = m_pView->Frame();
	if (std::exchange(m_pView->opaqueCopyFresh, false) &&
	    m_pView->targets.opaqueCopy.handle != VK_NULL_HANDLE)
		RecordImageBarrier(
		    commandBuffer, m_pView->targets.opaqueCopy.handle,
		    {VK_IMAGE_ASPECT_COLOR_BIT, 0, m_pView->targets.opaqueCopyLevels, 0, 1},
		    VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
		    VK_PIPELINE_STAGE_2_NONE, VK_ACCESS_2_NONE, VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
		    VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);

	if (std::exchange(m_pView->historyFresh, false))
	{
		const auto ready = [&](VkImage image)
		{
			RecordImageBarrier(
			    commandBuffer, image, {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1},
			    VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
			    VK_PIPELINE_STAGE_2_NONE, VK_ACCESS_2_NONE, VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
			    VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);
		};
		const std::uint32_t other = (m_pView->turn + 1) % kViewTurns;
		ready(Hdr(other).image.handle);
		if (m_softShadows)
			for (const auto *images :
			     {&m_pView->targets.shadowHistory, &m_pView->targets.lampHistory,
			      &m_pView->targets.lamps})
				ready((*images)[other].image.handle);
		if (m_glossyReflections)
			for (const auto *images :
			     {&m_pView->targets.glossyTiles, &m_pView->targets.glossyLight,
			      &m_pView->targets.glossySurfaces})
				ready((*images)[other].image.handle);
	}

	for (const PlannedPass &planned : plan.passes)
	{
		// A pass that the window's view has run for them all has no barriers in another's plan.
		if (!window && std::ranges::find(m_sharedPasses, planned.pass) != m_sharedPasses.end())
			continue;
		RecordBarriers(commandBuffer, planned.barriers, bound);
		m_pDeviceContext->BeginDebugLabel(commandBuffer, std::string{m_passes.PassName(planned.pass)});

		// A GPU zone per declared pass, on Tracy's timeline when it is compiled in, and a timestamp
		// either side for the engine's own timings, the other views' together as one pass's. The pass
		// list's names are std::strings, so the view's data is terminated. Not active without a
		// context: a queue with no timestamps has none.
		TracyVkZoneTransient(
		    m_pProfiler->TracyContext(), passZone, commandBuffer,
		    m_passes.PassName(planned.pass).data(), m_pProfiler->TracyContext() != nullptr);
		if (window)
			m_pProfiler->BeginPass(commandBuffer, m_currentFrame, planned.pass);
		if (planned.pass == m_screensPass)
			m_pScreens->Record(commandBuffer, m_currentFrame);
		else if (planned.pass == m_canopyPass)
			RecordCanopy(frame, commandBuffer);
		else if (planned.pass == m_farHillsPass)
			RecordFarHills(frame, commandBuffer);
		else if (planned.pass == m_deformPass)
			RecordDeform(viewFrame, commandBuffer);
		else if (
		    planned.pass == m_waterWavesPass && m_pWaterTiles && !m_pMaterials->WaterLengths().empty())
			m_pWaterTiles->Record(commandBuffer, m_pMaterials->WaterLengths(), m_presentationTime);
		else if (planned.pass == m_structuresPass)
		{
			if (m_pView->frameRays)
				m_pRays->RecordStructures(commandBuffer);
		}
		else if (planned.pass == m_probesPass)
		{
			if (m_frameTracesProbes)
				m_pProbes->Record(
				    commandBuffer, viewFrame.frameSet, m_pMaterials->GetTextureSet(),
				    m_pRays->Set(m_currentFrame));
		}
		else if (planned.pass == m_rayCheckPass)
		{
			if (m_pView->frameRays && m_checkRays)
				m_pRays->RecordCheck(
				    m_currentFrame, commandBuffer, viewFrame.frameSet, m_pView->targets.extent,
				    kPixelCentre - m_pView->jitter);
		}
		else if (planned.pass == m_lightCopyPass)
		{
			if (m_pView->frameParticleLight || HasLens() || m_pView->shutter > 0.0f)
				RecordFrameCopy(commandBuffer);
		}
		else if (planned.pass == m_particleLightPass)
		{
			if (m_pView->frameParticleLight)
				RecordParticleLight(viewFrame, commandBuffer);
		}
		else if (planned.pass == m_raysViewPass)
		{
			if (m_pView->frameRays && m_debugView == DebugView::Rays)
				m_pRays->RecordView(
				    m_currentFrame, commandBuffer, viewFrame.frameSet, Hdr(m_pView->turn).view,
				    m_pView->targets.extent);
		}
		else if (planned.pass == m_costPass)
			RecordCosts(viewFrame, commandBuffer);
		else if (planned.pass == m_shadowPass)
			RecordShadows(viewFrame, commandBuffer);
		else if (planned.pass == m_stillThingsPass)
			m_pView->pStills->Record(commandBuffer);
		else if (planned.pass == m_prepassPass)
			RecordDepthPrepass(
			    viewFrame, commandBuffer,
			    m_pView->frameOcclusion ? MeshletOcclusion::Early : MeshletOcclusion::Off);
		else if (planned.pass == m_pyramidPass)
			RecordDepthPyramid(viewFrame, commandBuffer);
		else if (planned.pass == m_latePrepassPass)
		{
			if (m_pView->frameOcclusion)
				RecordDepthPrepass(viewFrame, commandBuffer, MeshletOcclusion::Late);
		}
		else if (planned.pass == m_plantPlacePass)
			m_pView->pPlants->RecordPlacement(
			    commandBuffer, viewFrame.frameSet, m_pMaterials->GetTextureSet());
		else if (planned.pass == m_plantPrepassPass)
		{
			if (m_pView->pPlants->Patches() != 0)
				RecordDepthPrepass(
				    viewFrame, commandBuffer, MeshletOcclusion::Off, PrepassOver::Plants);
		}
		else if (planned.pass == m_clusterResetPass)
		{
			vkCmdFillBuffer(commandBuffer, m_pView->lightIndices.handle, 0, sizeof(uint32_t), 0);
			if (m_pView->frameDecals != 0)
				vkCmdFillBuffer(commandBuffer, m_pView->decalClusters.handle, 0, sizeof(uint32_t), 0);
		}
		else if (planned.pass == m_clusterBoundsPass)
			RecordClusterBounds(viewFrame, commandBuffer);
		else if (planned.pass == m_clusterLightsPass)
		{
			RecordClusterLights(viewFrame, commandBuffer);
			RecordClusterDecals(viewFrame, commandBuffer);
		}
		else if (planned.pass == (window && m_frameLandings ? m_landingParticlePass : m_particlePass))
			RecordParticles(viewFrame, commandBuffer);
		else if (planned.pass == m_debrisPrepassPass)
		{
			if (std::ranges::any_of(
			        m_pView->viewBatches, [](const DrawBatch &batch) { return batch.key.late; }))
				RecordDepthPrepass(
				    viewFrame, commandBuffer, MeshletOcclusion::Off, PrepassOver::Debris);
		}
		else if (planned.pass == m_debrisReadbackPass)
			RecordDebrisReadback(frame, commandBuffer);
		else if (
		    planned.pass == m_ssaoPass || planned.pass == m_ssaoHalfBlurPass ||
		    planned.pass == m_ssaoBlurPass)
			RecordAmbientOcclusion(viewFrame, commandBuffer, planned.pass);
		else if (planned.pass == m_probeLightPass)
			RecordProbeLight(viewFrame, commandBuffer);
		else if (planned.pass == m_opaquePass)
			RecordOpaque(viewFrame, commandBuffer);
		else if (planned.pass == m_depthCopyPass)
			RecordDepthCopy(commandBuffer);
		else if (planned.pass == m_temporalClearPass)
			vkCmdFillBuffer(commandBuffer, m_pView->targets.lastDepths.handle, 0, VK_WHOLE_SIZE, 0);
		else if (planned.pass == m_temporalDepthsPass)
			RecordTemporalDepths(viewFrame, commandBuffer);
		else if (planned.pass == m_exposurePass)
			RecordExposure(viewFrame, commandBuffer, m_exposurePipeline);
		else if (planned.pass == m_exposureReadbackPass)
			RecordExposureReadback(viewFrame, commandBuffer);
		else if (planned.pass == m_meterPass)
			RecordMeter(viewFrame, commandBuffer);
		else if (planned.pass == m_exposureCutPass)
		{
			if (m_pView->exposureUnsettled && m_pView->frameMeters)
				RecordExposure(viewFrame, commandBuffer, m_exposureCutPipeline);
		}
		else if (m_sunShadowPasses.Has(planned.pass))
			RecordSoftShadows(viewFrame, commandBuffer, planned.pass, false);
		else if (m_lampShadowPasses.Has(planned.pass))
			RecordSoftShadows(viewFrame, commandBuffer, planned.pass, true);
		else if (
		    planned.pass == m_glossyRaysPass || planned.pass == m_glossyChangePass ||
		    planned.pass == m_glossyHistoryPass || planned.pass == m_glossyBlurAcrossPass ||
		    planned.pass == m_glossyBlurPass)
			RecordGlossy(viewFrame, commandBuffer, planned.pass);
		else if (planned.pass == m_hazePass)
			RecordHaze(viewFrame, commandBuffer);
		else if (planned.pass == m_shaftsPass)
			RecordShafts(viewFrame, commandBuffer);
		else if (planned.pass == m_overlaidMotionPass)
			RecordOverlaidMotion(viewFrame, commandBuffer);
		else if (planned.pass == m_outlineMotionPass)
			RecordOutlines(viewFrame, commandBuffer, true);
		else if (planned.pass == m_temporalPass)
			RecordTemporalResolve(viewFrame, commandBuffer);
		else if (planned.pass == m_opaqueCopyPass && m_pView->frameRefraction)
			RecordOpaqueCopy(commandBuffer);
		else if (planned.pass == m_laidRaysPass)
			RecordLaidRays(viewFrame, commandBuffer);
		else if (planned.pass == m_laidAcrossPass || planned.pass == m_laidDownPass)
			RecordLaidTent(viewFrame, commandBuffer, planned.pass == m_laidDownPass);
		else if (
		    (planned.pass == m_transparentPass && m_pView->frameRefraction) ||
		    (planned.pass == m_softTransparentPass && m_pView->frameSoft && !m_pView->frameRefraction))
			RecordTransparentPass(viewFrame, commandBuffer);
		else if (const auto down = std::ranges::find(m_bloomDownPasses, planned.pass);
		         down != m_bloomDownPasses.end())
			RecordBloom(
			    viewFrame, commandBuffer, true,
			    static_cast<std::uint32_t>(std::distance(m_bloomDownPasses.begin(), down)));
		else if (const auto up = std::ranges::find(m_bloomUpPasses, planned.pass);
		         up != m_bloomUpPasses.end())
			RecordBloom(
			    viewFrame, commandBuffer, false,
			    static_cast<std::uint32_t>(std::distance(m_bloomUpPasses.begin(), up)));
		else if (planned.pass == m_outlineSeedPass)
			RecordOutlineSeeds(viewFrame, commandBuffer);
		else if (const auto flood = std::ranges::find(m_floodPasses, planned.pass);
		         flood != m_floodPasses.end())
			RecordFlood(
			    viewFrame, commandBuffer,
			    static_cast<std::uint32_t>(std::distance(m_floodPasses.begin(), flood)));
		else if (planned.pass == m_outlinesPass)
			RecordOutlines(viewFrame, commandBuffer, false);
		else if (planned.pass == m_lensLayersPass)
			RecordLensLayers(viewFrame, commandBuffer);
		else if (
		    planned.pass == m_depthOfFieldCirclesPass || planned.pass == m_depthOfFieldTilesPass ||
		    planned.pass == m_depthOfFieldPass || planned.pass == m_depthOfFieldMixPass)
			RecordDepthOfField(viewFrame, commandBuffer, planned.pass);
		else if (
		    planned.pass == m_sweepsPass || planned.pass == m_tileSweepsPass ||
		    planned.pass == m_sweepTilesPass || planned.pass == m_motionBlurPass ||
		    planned.pass == m_motionBlurMixPass)
			RecordMotionBlur(viewFrame, commandBuffer, planned.pass);
		else if (
		    planned.pass == m_flareBrightPass || planned.pass == m_flareDiscsPass ||
		    planned.pass == m_lensFlaresPass || planned.pass == m_flaresUpPass)
			RecordFlares(viewFrame, commandBuffer, planned.pass);
		else if (planned.pass == m_viewsPass)
			RecordViews(frame, commandBuffer);
		else if (planned.pass == m_viewOutputPass)
		{
			if (!window)
				RecordViewOutput(viewFrame, commandBuffer);
		}
		else if (planned.pass == m_outputPass)
			RecordOutput(viewFrame, commandBuffer, imageIndex);
		else if (planned.pass == m_clusterReadbackPass)
			RecordClusterReadback(viewFrame, commandBuffer);
		else if (planned.pass == m_screenshotPass)
			RecordScreenshot(frame, commandBuffer, imageIndex);
		if (window)
			m_pProfiler->EndPass(commandBuffer, m_currentFrame, planned.pass);
		m_pDeviceContext->EndDebugLabel(commandBuffer);
	}
	RecordBarriers(commandBuffer, plan.final, bound);
}


void Renderer::RecordViews(FrameData &frame, VkCommandBuffer commandBuffer)
{
	if (m_drawnViews.empty())
		return;

	// Everything before the views' passes against everything in them, one view against the next, for
	// they draw into the one set of shadow maps, and the last against everything after, this frame's
	// and the next one's: their plans say nothing of one another.
	const auto wait = [&]
	{
		VkMemoryBarrier2 all{};
		all.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER_2;
		all.srcStageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
		all.srcAccessMask = VK_ACCESS_2_MEMORY_WRITE_BIT;
		all.dstStageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
		all.dstAccessMask = VK_ACCESS_2_MEMORY_READ_BIT | VK_ACCESS_2_MEMORY_WRITE_BIT;
		VkDependencyInfo dependency{};
		dependency.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO;
		dependency.memoryBarrierCount = 1;
		dependency.pMemoryBarriers = &all;
		vkCmdPipelineBarrier2(commandBuffer, &dependency);
	};
	wait();
	ForOtherViews(
	    [&](ViewState &view)
	    {
		    const PassPlan &plan = view.frameRefraction ? m_viewPlans.refraction
		                           : view.frameSoft     ? m_viewPlans.soft
		                                                : m_viewPlans.plain;
		    RecordPasses(
		        frame, commandBuffer, plan, BoundResources(m_presentImageIndex), m_presentImageIndex);
		    wait();
	    });
}


void Renderer::RecordViewOutput(const ViewFrame &frame, VkCommandBuffer commandBuffer) const
{
	// The window's output pass has it (RecordOutput).
	if (m_pView->half)
		return;
	const std::array<VkDescriptorSet, 2> sets{
	    frame.frameSet, m_pView->postSets[m_pView->turn][kPostOutput]};

	// The scene's grade and bloom, and none of what is over the window's view alone: a fade, a
	// cinematic's bars, lens and grade. The image encodes what is written.
	const PostPushConstants output{
	    glm::vec4{0.0f}, glm::vec4{0.0f, m_bloom, 0.0f, m_grade.Strength()},
	    glm::vec4{0.0f, m_grade.FromStrength(), m_grade.Mix(), 0.0f}, glm::vec4{0.0f}};
	m_pScreens->RecordView(
	    commandBuffer, m_currentFrame, m_pView->screen,
	    [&]
	    {
		    vkCmdBindPipeline(commandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS, m_viewOutputPipeline);
		    vkCmdBindDescriptorSets(
		        commandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS, m_postLayout, 0,
		        static_cast<uint32_t>(sets.size()), sets.data(), 0, nullptr);
		    vkCmdPushConstants(
		        commandBuffer, m_postLayout, VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(output), &output);
		    vkCmdDraw(commandBuffer, 3, 1, 0, 0);
	    });
}


void Renderer::RecordDepthBatches(
    VkCommandBuffer commandBuffer, std::span<const DrawBatch> batches, std::uint32_t cascade,
    VkPipeline indexed, VkPipeline meshlets, std::uint32_t view, MeshletOcclusion occlusion,
    bool late) const
{
	VkPipeline boundPipeline = VK_NULL_HANDLE;
	const Model *boundModel = nullptr;
	for (const DrawBatch &batch : batches)
	{
		if ((occlusion == MeshletOcclusion::Late && !batch.key.meshlets) || batch.key.late != late)
			continue;
		const Model &model = *batch.key.model;
		const ModelLod &lod = model.m_lods[batch.key.lod];
		const auto *pNamed = static_cast<const MaterialBinding *>(batch.key.material);
		if (&model != boundModel && !batch.key.meshlets)
		{
			const VkDeviceSize offset = 0;
			vkCmdBindVertexBuffers(commandBuffer, 0, 1, &model.m_vertexBuffer.handle, &offset);
			vkCmdBindIndexBuffer(commandBuffer, model.m_indexBuffer.handle, 0, VK_INDEX_TYPE_UINT32);
			boundModel = &model;
		}
		vkCmdSetFrontFace(commandBuffer, FrontFace(batch.key));
		for (std::uint32_t index = 0; index < lod.primitiveCount; ++index)
		{
			const std::uint32_t primitiveIndex = lod.firstPrimitive + index;
			const MaterialBinding material =
			    pNamed != nullptr
			        ? *pNamed
			        : m_pMaterials->Ensure(model, model.MaterialPrimitive(primitiveIndex));
			if (batch.key.primitives != BatchPrimitives::All &&
			    material.transparent != (batch.key.primitives == BatchPrimitives::Transparent))
				continue;

			// The renderer's own, but for an alpha-tested or double-sided material's (MaterialBinding);
			// a transparent one's own prepass would lay down its depth and normal, which its object ID
			// alone is drawn without (RecordDepthPrepass).
			VkPipeline pipeline = view != 0            ? material.shadowPipeline
			                      : batch.key.meshlets ? material.meshletPrepassPipeline
			                                           : material.prepassPipeline;
			if (material.transparent)
				pipeline = material.doubleSided ? m_outlinedBothFacesPipeline : VK_NULL_HANDLE;
			if (pipeline == VK_NULL_HANDLE)
				pipeline = batch.key.meshlets ? meshlets : indexed;
			if (pipeline != boundPipeline)
			{
				vkCmdBindPipeline(commandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline);
				boundPipeline = pipeline;
			}
			if (batch.key.meshlets)
			{
				RecordMeshlets(
				    commandBuffer, batch, primitiveIndex, material.parameterOffset, cascade, view,
				    view != 0, occlusion);
				continue;
			}

			// A meshlet batch's push constants may have replaced the draw's; an alpha-tested material's
			// programs read its block and the model's sets.
			const DrawPushConstants pushConstants{
			    material.parameterOffset, cascade, model.m_streamAddress};
			vkCmdPushConstants(
			    commandBuffer, m_meshLayout, m_drawStages, 0, sizeof(DrawPushConstants),
			    &pushConstants);
			const ModelPrimitive &primitive = model.m_primitives[primitiveIndex];
			if (batch.indirect != 0)
				m_pView->pStills->DrawIndirect(commandBuffer, batch, index, 0);
			else
				vkCmdDrawIndexed(
				    commandBuffer, primitive.indexCount, batch.instanceCount, primitive.firstIndex, 0,
				    batch.firstInstance);
		}
	}
}


void Renderer::RecordMeshlets(
    VkCommandBuffer commandBuffer, const DrawBatch &batch, std::uint32_t primitive,
    std::uint32_t materialOffset, std::uint32_t cascade, std::uint32_t view, bool counted,
    MeshletOcclusion occlusion) const
{
	const Model &model = *batch.key.model;
	const MeshletRange &range = model.m_meshletRanges.at(primitive);

	// The camera's view drawn uncounted is the depth prepass's, which sets bits of its own.
	const VkDeviceAddress kept =
	    view == 0 && !counted ? m_pView->meshletPrepassKeptAddress : m_pView->meshletKeptAddress;

	// A row an instance, or, of a tree's part, one for each time it stands in each tree.
	const auto places = static_cast<std::uint32_t>(model.m_places.size());

	// The primitive's meshlets in runs of as many workgroups as every device takes along X, each
	// run's instances in as many rows as it takes along Y and in all (MeshletDispatches): of still
	// things the GPU chooses, as many as there may be, each with the rows there are (StillRenderer).
	const std::uint32_t instances =
	    batch.indirect != 0 ? m_pView->pStills->Most(batch) : batch.instanceCount;
	std::uint32_t recorded = 0;
	for (const MeshletDispatch &dispatch :
	     MeshletDispatches(range.meshletCount, instances * std::max(places, 1u), kMeshletTaskGroup))
	{
		const MeshletPushConstants pushConstants{
		    {materialOffset, cascade, model.m_streamAddress},
		    model.m_meshletAddress,
		    range.firstMeshlet + dispatch.firstMeshlet,
		    dispatch.meshletCount,
		    batch.firstInstance,
		    view,
		    kept,
		    counted ? m_pView->meshletCountsAddress : 0,
		    MeshletStreamer::Stamp(m_frameNumber),
		    occlusion,
		    places,
		    dispatch.firstInstance};
		vkCmdPushConstants(
		    commandBuffer, m_meshLayout, m_drawStages, 0, sizeof(MeshletPushConstants), &pushConstants);
		if (batch.indirect != 0)
			m_pView->pStills->DrawIndirect(
			    commandBuffer, batch, primitive - model.m_lods.front().firstPrimitive, recorded++);
		else
			m_pDeviceContext->DrawMeshTasks(commandBuffer, dispatch.groups, dispatch.rows);
	}
}


bool Renderer::Records(const BatchKey &key, std::uint32_t primitiveIndex) const
{
	if (key.primitives == BatchPrimitives::All)
		return true;
	const bool transparent = key.primitives == BatchPrimitives::Transparent;

	// A draw's own material may be in both passes, by its fringe.
	if (key.material != nullptr)
		return static_cast<const MaterialBinding *>(key.material)->DrawnIn(transparent);
	return m_pMaterials->Ensure(*key.model, key.model->MaterialPrimitive(primitiveIndex))
	    .DrawnIn(transparent);
}


void Renderer::RecordShadows(const ViewFrame &frame, VkCommandBuffer commandBuffer) const
{
	// Nothing reads the maps then, so they are not even cleared.
	if (m_pView->frameRayShadows && !m_pView->frameShadows)
		return;
	const VkExtent2D extent{kShadowMapSize, kShadowMapSize};
	const VkViewport viewport{
	    0.0f, 0.0f, static_cast<float>(extent.width), static_cast<float>(extent.height), 0.0f, 1.0f};
	const VkRect2D scissor{{0, 0}, extent};
	for (std::uint32_t cascade = m_pView->frameFirstMap; cascade < kShadowMaps; ++cascade)
	{
		VkRenderingAttachmentInfo depth{};
		depth.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO;
		depth.imageView = m_shadowLayerViews[cascade];
		depth.imageLayout = VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL;
		depth.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
		depth.storeOp = VK_ATTACHMENT_STORE_OP_STORE;

		// Reversed: 0 is the far side of the map from the sun.
		depth.clearValue.depthStencil = {0.0f, 0};

		VkRenderingInfo rendering{};
		rendering.sType = VK_STRUCTURE_TYPE_RENDERING_INFO;
		rendering.renderArea = scissor;
		rendering.layerCount = 1;
		rendering.pDepthAttachment = &depth;

		m_pDeviceContext->BeginDebugLabel(commandBuffer, "cascade-" + std::to_string(cascade));
		vkCmdBeginRendering(commandBuffer, &rendering);
		if (m_pView->frameShadows && !m_pView->shadowBatches[cascade].empty())
		{
			vkCmdSetViewport(commandBuffer, 0, 1, &viewport);
			vkCmdSetScissor(commandBuffer, 0, 1, &scissor);

			// The shadow program reads the frame set: the cascades' matrices, the instances and the
			// skin palette; an alpha-tested material's reads its base colour through the texture table
			// too.
			const std::array<VkDescriptorSet, 2> sceneSets{
			    frame.frameSet, m_pMaterials->GetTextureSet()};
			vkCmdBindDescriptorSets(
			    commandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS, m_meshLayout, 0,
			    static_cast<uint32_t>(sceneSets.size()), sceneSets.data(), 0, nullptr);
			RecordDepthBatches(
			    commandBuffer, m_pView->shadowBatches[cascade], cascade, m_shadowPipeline,
			    m_meshletShadowPipeline, 1 + cascade, MeshletOcclusion::Off);
		}
		vkCmdEndRendering(commandBuffer);
		m_pDeviceContext->EndDebugLabel(commandBuffer);
	}
}


void Renderer::RecordDepthPrepass(
    const ViewFrame &frame, VkCommandBuffer commandBuffer, MeshletOcclusion occlusion,
    PrepassOver over) const
{
	const VkAttachmentLoadOp load = occlusion == MeshletOcclusion::Late || over != PrepassOver::None
	                                    ? VK_ATTACHMENT_LOAD_OP_LOAD
	                                    : VK_ATTACHMENT_LOAD_OP_CLEAR;

	// The normals and IDs are kept for the passes that read them; where no surface is,
	// the ID is 0, which names nothing.
	std::array<VkRenderingAttachmentInfo, 3> colors{};
	for (VkRenderingAttachmentInfo &color : colors)
	{
		color.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO;
		color.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
		color.loadOp = load;
		color.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
		color.clearValue.color = {{0.5f, 0.5f, 1.0f, 0.0f}};
	}
	colors[0].imageView = m_pView->targets.normals.view;
	colors[1].imageView = m_pView->targets.objectIds.view;
	colors[1].clearValue.color = {{0.0f, 0.0f, 0.0f, 0.0f}};
	colors[2].imageView = m_pView->targets.motion.view;
	colors[2].clearValue.color = {{0.0f, 0.0f, 0.0f, 0.0f}};

	VkRenderingAttachmentInfo depth{};
	depth.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO;
	depth.imageView = m_pView->targets.depthView;
	depth.imageLayout = VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL;
	depth.loadOp = load;
	depth.storeOp = VK_ATTACHMENT_STORE_OP_STORE;

	// Reversed-Z: the far end of the infinite frustum is depth 0.
	depth.clearValue.depthStencil = {0.0f, 0};

	VkRenderingInfo rendering{};
	rendering.sType = VK_STRUCTURE_TYPE_RENDERING_INFO;
	rendering.renderArea = {{0, 0}, m_pView->targets.extent};
	rendering.layerCount = 1;
	rendering.colorAttachmentCount = static_cast<std::uint32_t>(colors.size());
	rendering.pColorAttachments = colors.data();
	rendering.pDepthAttachment = &depth;

	vkCmdBeginRendering(commandBuffer, &rendering);
	SetViewport(commandBuffer);
	const std::array<VkDescriptorSet, 2> sceneSets{frame.frameSet, m_pMaterials->GetTextureSet()};
	vkCmdBindDescriptorSets(
	    commandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS, m_meshLayout, 0,
	    static_cast<uint32_t>(sceneSets.size()), sceneSets.data(), 0, nullptr);
	if (over == PrepassOver::Plants)
		m_pView->pPlants->RecordPrepass(commandBuffer);
	else
		RecordDepthBatches(
		    commandBuffer, m_pView->viewBatches, 0, m_prepassPipeline, m_meshletPrepassPipeline, 0,
		    occlusion, over == PrepassOver::Debris);
	vkCmdEndRendering(commandBuffer);
	if (occlusion == MeshletOcclusion::Early || over != PrepassOver::None)
		return;

	// The outlined transparent parts' IDs over the opaque surfaces', furthest first, so where two
	// cross the nearer's stands. A rendering of the IDs alone: on lavapipe (Mesa 26.2) a pipeline that
	// left the normals as they were, by a write mask of none or by its blend, lost its writes to the
	// IDs as well.
	const auto outlined = [](const SortedBatch &sorted)
	{ return !sorted.particles && (sorted.batch.key.stencil & kStencilOutlined) != 0; };
	if (std::ranges::none_of(m_pView->transparentBatches, outlined))
		return;
	colors[1].loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
	depth.loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
	rendering.colorAttachmentCount = 1;
	rendering.pColorAttachments = &colors[1];
	vkCmdBeginRendering(commandBuffer, &rendering);
	for (const SortedBatch &sorted : m_pView->transparentBatches)
		if (outlined(sorted))
			RecordDepthBatches(
			    commandBuffer, {&sorted.batch, 1}, 0, m_outlinedTransparentPipeline, VK_NULL_HANDLE, 0,
			    MeshletOcclusion::Off);
	vkCmdEndRendering(commandBuffer);
}


void Renderer::RecordDepthPyramid(const ViewFrame &frame, VkCommandBuffer commandBuffer) const
{
	if (!m_pView->frameOcclusion || HoldsPyramid())
		return;
	vkCmdBindPipeline(commandBuffer, VK_PIPELINE_BIND_POINT_COMPUTE, m_pyramidPipeline);
	vkCmdBindDescriptorSets(
	    commandBuffer, VK_PIPELINE_BIND_POINT_COMPUTE, m_pyramidPipelineLayout, 0, 1, &frame.frameSet,
	    0, nullptr);

	// Each level reads the one before it.
	VkMemoryBarrier2 levelWritten{};
	levelWritten.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER_2;
	levelWritten.srcStageMask = VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT;
	levelWritten.srcAccessMask = VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT;
	levelWritten.dstStageMask = VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT;
	levelWritten.dstAccessMask = VK_ACCESS_2_SHADER_STORAGE_READ_BIT;
	VkDependencyInfo dependency{};
	dependency.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO;
	dependency.memoryBarrierCount = 1;
	dependency.pMemoryBarriers = &levelWritten;
	for (std::uint32_t level = 0; level < m_pView->pyramidLevels.levelCount; ++level)
	{
		if (level > 0)
			vkCmdPipelineBarrier2(commandBuffer, &dependency);
		vkCmdPushConstants(
		    commandBuffer, m_pyramidPipelineLayout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(level),
		    &level);
		const glm::uvec4 &size = m_pView->pyramidLevels.levels[level];
		vkCmdDispatch(
		    commandBuffer, Math::DivideUp(size.y, kPyramidGroupSize),
		    Math::DivideUp(size.z, kPyramidGroupSize), 1);
	}
}


void Renderer::RecordDepthCopy(VkCommandBuffer commandBuffer) const
{
	VkImageCopy whole{};
	whole.srcSubresource = {VK_IMAGE_ASPECT_DEPTH_BIT | VK_IMAGE_ASPECT_STENCIL_BIT, 0, 0, 1};
	whole.dstSubresource = whole.srcSubresource;
	whole.extent = {m_pView->targets.extent.width, m_pView->targets.extent.height, 1};
	vkCmdCopyImage(
	    commandBuffer, m_pView->targets.depth.handle, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
	    m_pView->targets.depthCopy.handle, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &whole);
}


void Renderer::RecordTemporalDepths(const ViewFrame &frame, VkCommandBuffer commandBuffer) const
{
	if (!m_pView->frameHistory)
		return;
	vkCmdBindPipeline(commandBuffer, VK_PIPELINE_BIND_POINT_COMPUTE, m_temporalDepthsPipeline);
	vkCmdBindDescriptorSets(
	    commandBuffer, VK_PIPELINE_BIND_POINT_COMPUTE, m_clusterLayout, 0, 1, &frame.frameSet, 0,
	    nullptr);
	vkCmdDispatch(
	    commandBuffer, Math::DivideUp(m_pView->targets.extent.width, kTemporalDepthsGroup),
	    Math::DivideUp(m_pView->targets.extent.height, kTemporalDepthsGroup), 1);
}


void Renderer::RecordExposure(
    const ViewFrame &frame, VkCommandBuffer commandBuffer, VkPipeline pipeline) const
{
	vkCmdBindPipeline(commandBuffer, VK_PIPELINE_BIND_POINT_COMPUTE, pipeline);
	vkCmdBindDescriptorSets(
	    commandBuffer, VK_PIPELINE_BIND_POINT_COMPUTE, m_clusterLayout, 0, 1, &frame.frameSet, 0,
	    nullptr);
	vkCmdDispatch(commandBuffer, 1, 1, 1);
}


void Renderer::RecordExposureReadback(ViewFrame &frame, VkCommandBuffer commandBuffer) const
{
	const VkBufferCopy copy{0, 0, kExposureReadBytes};
	vkCmdCopyBuffer(commandBuffer, m_pView->exposure.handle, frame.exposureReadback.handle, 1, &copy);
	RecordHostRead(commandBuffer);
	frame.exposurePending = true;
}


void Renderer::RecordDebrisReadback(const FrameData &frame, VkCommandBuffer commandBuffer) const
{
	if (!frame.debrisReads || frame.debrisReads->empty())
		return;
	std::vector<VkBufferCopy> copies;
	VkDeviceSize into = 0;
	for (const DebrisRead &read : *frame.debrisReads)
	{
		const VkDeviceSize bytes = read.gpu.slots.y * sizeof(GpuParticle);
		copies.push_back({read.gpu.slots.x * sizeof(GpuParticle), into, bytes});
		into += bytes;
	}
	vkCmdCopyBuffer(
	    commandBuffer, m_particles.handle, frame.debrisReadback.handle,
	    static_cast<std::uint32_t>(copies.size()), copies.data());
	RecordHostRead(commandBuffer);
}


void Renderer::RecordMeter(const ViewFrame &frame, VkCommandBuffer commandBuffer) const
{
	if (!m_pView->frameMeters)
		return;
	vkCmdBindPipeline(commandBuffer, VK_PIPELINE_BIND_POINT_COMPUTE, m_meterPipeline);
	vkCmdBindDescriptorSets(
	    commandBuffer, VK_PIPELINE_BIND_POINT_COMPUTE, m_clusterLayout, 0, 1, &frame.frameSet, 0,
	    nullptr);
	vkCmdDispatch(
	    commandBuffer, Math::DivideUp(m_pView->targets.extent.width, kMeterGroupPixels),
	    Math::DivideUp(m_pView->targets.extent.height, kMeterGroupPixels), 1);
}


void Renderer::RecordOverlaidMotion(const ViewFrame &frame, VkCommandBuffer commandBuffer) const
{
	if (!m_pView->frameHistory || (!m_pView->frameFringes && !m_pView->frameRefraction))
		return;
	VkRenderingAttachmentInfo color{};
	color.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO;
	color.imageView = m_pView->targets.motion.view;
	color.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
	color.loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
	color.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
	VkRenderingAttachmentInfo depth = color;
	depth.imageView = m_pView->targets.depthView;
	depth.imageLayout = VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL;

	VkRenderingInfo rendering{};
	rendering.sType = VK_STRUCTURE_TYPE_RENDERING_INFO;
	rendering.renderArea = {{0, 0}, m_pView->targets.extent};
	rendering.layerCount = 1;
	rendering.colorAttachmentCount = 1;
	rendering.pColorAttachments = &color;
	rendering.pDepthAttachment = &depth;

	vkCmdBeginRendering(commandBuffer, &rendering);
	SetViewport(commandBuffer);
	const std::array<VkDescriptorSet, 2> sceneSets{frame.frameSet, m_pMaterials->GetTextureSet()};
	vkCmdBindDescriptorSets(
	    commandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS, m_meshLayout, 0,
	    static_cast<uint32_t>(sceneSets.size()), sceneSets.data(), 0, nullptr);

	// Furthest first, as they are blended, so the nearest's movement stands.
	RecordOverlaid(commandBuffer, &MaterialBinding::overlaidMotionPipeline);
	vkCmdEndRendering(commandBuffer);
}


void Renderer::RecordLaidRays(const ViewFrame &frame, VkCommandBuffer commandBuffer) const
{
	if (!m_pView->frameLaidRays || !m_pView->frameRayShadows)
		return;
	const VkExtent2D extent = m_pView->targets.bloomExtents[0];
	VkRenderingAttachmentInfo color{};
	color.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO;
	color.imageView = m_pView->targets.bloom[0].view;
	color.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
	color.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
	color.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
	std::array<VkRenderingAttachmentInfo, 2> colors{color, color};
	colors[1].imageView = m_pView->targets.depthOfField.view;

	VkRenderingInfo rendering{};
	rendering.sType = VK_STRUCTURE_TYPE_RENDERING_INFO;
	rendering.renderArea = {{0, 0}, extent};
	rendering.layerCount = 1;
	rendering.colorAttachmentCount = static_cast<std::uint32_t>(colors.size());
	rendering.pColorAttachments = colors.data();

	vkCmdBeginRendering(commandBuffer, &rendering);

	// Half the frame's own size, which an odd one's is not a whole number of.
	const VkViewport viewport{
	    0.0f,
	    0.0f,
	    0.5f * static_cast<float>(m_pView->targets.extent.width),
	    0.5f * static_cast<float>(m_pView->targets.extent.height),
	    0.0f,
	    1.0f};
	const VkRect2D scissor{{0, 0}, extent};
	vkCmdSetViewport(commandBuffer, 0, 1, &viewport);
	vkCmdSetScissor(commandBuffer, 0, 1, &scissor);
	const std::array<VkDescriptorSet, 2> sceneSets{frame.frameSet, m_pMaterials->GetTextureSet()};
	vkCmdBindDescriptorSets(
	    commandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS, m_meshLayout, 0,
	    static_cast<uint32_t>(sceneSets.size()), sceneSets.data(), 0, nullptr);
	BindRays(commandBuffer);
	RecordOverlaid(commandBuffer, &MaterialBinding::tracedPipeline);
	vkCmdEndRendering(commandBuffer);
}


void Renderer::RecordLaidTent(const ViewFrame &frame, VkCommandBuffer commandBuffer, bool down) const
{
	// Where the refractive draws may be, and beside it (kCopiedBeside) by more than the tent reaches.
	const VkExtent2D whole = m_pView->targets.bloomExtents[0];
	const glm::ivec2 most{static_cast<int>(whole.width), static_cast<int>(whole.height)};
	const glm::ivec4 &area = m_pView->opaqueCopyArea;
	const glm::ivec2 least = glm::ivec2{area} / 2;
	const glm::ivec2 size = glm::min((glm::ivec2{area.z, area.w} + 1) / 2, most) - least;
	if (!m_pView->frameLaidRays || !m_pView->frameRayShadows || size.x <= 0 || size.y <= 0)
		return;

	// From beneath the rays go by the waves drawn alone, and need no mean.
	if (m_pView->frameUnderwater)
		return;
	const Targets &targets = m_pView->targets;
	FullscreenPass pass;
	pass.target = down ? targets.bloom[0].view : targets.lensCircles.view;
	pass.secondTarget = down ? targets.depthOfField.view : targets.sweeps.view;
	pass.offset = {least.x, least.y};
	pass.extent = {static_cast<std::uint32_t>(size.x), static_cast<std::uint32_t>(size.y)};
	pass.pipeline = m_laidTentPipeline;
	pass.set = down ? kPostLaidDown : kPostLaidAcross;
	(down ? pass.first.y : pass.first.x) = 1.0f / static_cast<float>(down ? most.y : most.x);
	RecordFullscreen(frame, commandBuffer, pass);
}


void Renderer::RecordOverlaid(
    VkCommandBuffer commandBuffer, PipelineRef MaterialBinding::*pipeline) const
{
	for (const SortedBatch &sorted : m_pView->transparentBatches)
	{
		if (sorted.particles)
			continue;
		const DrawBatch &batch = sorted.batch;
		const Model &model = *batch.key.model;
		const ModelLod &lod = model.m_lods[batch.key.lod];
		const VkDeviceSize offset = 0;
		for (std::uint32_t index = 0; index < lod.primitiveCount; ++index)
		{
			const std::uint32_t primitiveIndex = lod.firstPrimitive + index;
			MaterialBinding material =
			    batch.key.material != nullptr
			        ? *static_cast<const MaterialBinding *>(batch.key.material)
			        : m_pMaterials->Ensure(model, model.MaterialPrimitive(primitiveIndex));
			if (material.waves && m_pView->frameUnderwater)
				material.SeenFromBeneath();
			if (VkPipeline{material.*pipeline} == VK_NULL_HANDLE)
				continue;
			vkCmdBindPipeline(commandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS, material.*pipeline);
			vkCmdBindVertexBuffers(commandBuffer, 0, 1, &model.m_vertexBuffer.handle, &offset);
			vkCmdBindIndexBuffer(commandBuffer, model.m_indexBuffer.handle, 0, VK_INDEX_TYPE_UINT32);
			vkCmdSetFrontFace(commandBuffer, FrontFace(batch.key));
			const DrawPushConstants pushConstants{material.parameterOffset, 0u, model.m_streamAddress};
			vkCmdPushConstants(
			    commandBuffer, m_meshLayout, m_drawStages, 0, sizeof(DrawPushConstants),
			    &pushConstants);
			if (material.waves && RecordSwell(commandBuffer, batch, material))
				continue;
			const ModelPrimitive &primitive = model.m_primitives[primitiveIndex];
			vkCmdDrawIndexed(
			    commandBuffer, primitive.indexCount, batch.instanceCount, primitive.firstIndex, 0,
			    batch.firstInstance);
		}
	}
}


bool Renderer::RecordSwell(
    VkCommandBuffer commandBuffer, const DrawBatch &batch, const MaterialBinding &material,
    std::uint32_t draw) const
{
	const Model &model = *batch.key.model;
	const glm::vec3 least = model.m_bounds.center - model.m_halfSize;
	const glm::vec3 most = model.m_bounds.center + model.m_halfSize;
	const WaterPushConstants pushConstants{
	    {material.parameterOffset, draw, model.m_streamAddress},
	    {least.x, least.z, most.x, most.z},
	    most.y};
	vkCmdPushConstants(
	    commandBuffer, m_meshLayout, m_drawStages, 0, sizeof(WaterPushConstants), &pushConstants);

	// A camera in the water sees the back of its top.
	const bool beneath = m_pView->frameUnderwater;
	const VkFrontFace turned = FrontFace(batch.key) == VK_FRONT_FACE_CLOCKWISE
	                               ? VK_FRONT_FACE_COUNTER_CLOCKWISE
	                               : VK_FRONT_FACE_CLOCKWISE;
	if (!material.swell && beneath)
		vkCmdSetFrontFace(commandBuffer, turned);
	if (!material.swell)
		return false;

	// The rings are laid by the world's own axes, whichever way the mesh is turned.
	const VkDeviceSize offset = 0;
	vkCmdBindVertexBuffers(commandBuffer, 0, 1, &m_pSwellRings->m_vertexBuffer.handle, &offset);
	vkCmdBindIndexBuffer(commandBuffer, m_pSwellRings->m_indexBuffer.handle, 0, VK_INDEX_TYPE_UINT32);
	vkCmdSetFrontFace(
	    commandBuffer, beneath ? VK_FRONT_FACE_CLOCKWISE : VK_FRONT_FACE_COUNTER_CLOCKWISE);
	vkCmdDrawIndexed(
	    commandBuffer, m_pSwellRings->m_primitives.front().indexCount, batch.instanceCount, 0, 0,
	    batch.firstInstance);
	vkCmdBindVertexBuffers(commandBuffer, 0, 1, &model.m_vertexBuffer.handle, &offset);
	vkCmdBindIndexBuffer(commandBuffer, model.m_indexBuffer.handle, 0, VK_INDEX_TYPE_UINT32);
	vkCmdSetFrontFace(commandBuffer, FrontFace(batch.key));
	return true;
}


void Renderer::RecordTemporalResolve(const ViewFrame &frame, VkCommandBuffer commandBuffer) const
{
	FullscreenPass pass;
	pass.target = Hdr(m_pView->turn).view;
	pass.extent = m_pView->targets.extent;
	pass.pipeline = m_temporalPipeline;
	pass.set = kPostTemporal;
	pass.first.x = MeansWithoutHistory() ? 1.0f : 0.0f;
	RecordFullscreen(frame, commandBuffer, pass);
}


void Renderer::RecordClusterBounds(const ViewFrame &frame, VkCommandBuffer commandBuffer)
{
	if (m_pView->clusterBoundsView == m_pView->frameClusterView)
		return;
	vkCmdBindPipeline(commandBuffer, VK_PIPELINE_BIND_POINT_COMPUTE, m_clusterBoundsPipeline);
	vkCmdBindDescriptorSets(
	    commandBuffer, VK_PIPELINE_BIND_POINT_COMPUTE, m_clusterLayout, 0, 1, &frame.frameSet, 0,
	    nullptr);
	vkCmdDispatch(commandBuffer, Math::DivideUp<std::uint32_t>(kClusterCount, kClusterGroupSize), 1, 1);

	// Every frame after this one reads what this dispatch writes, in submission order, and the
	// plan's barriers order their reads after it.
	m_pView->clusterBoundsView = m_pView->frameClusterView;
}


void Renderer::RecordClusterLights(const ViewFrame &frame, VkCommandBuffer commandBuffer) const
{
	vkCmdBindPipeline(commandBuffer, VK_PIPELINE_BIND_POINT_COMPUTE, m_clusterLightsPipeline);
	vkCmdBindDescriptorSets(
	    commandBuffer, VK_PIPELINE_BIND_POINT_COMPUTE, m_clusterLayout, 0, 1, &frame.frameSet, 0,
	    nullptr);
	vkCmdDispatch(commandBuffer, Math::DivideUp<std::uint32_t>(kClusterCount, kClusterGroupSize), 1, 1);
}


void Renderer::RecordParticles(const ViewFrame &frame, VkCommandBuffer commandBuffer) const
{
	if (m_pView->emitterDraws.empty())
		return;
	vkCmdBindDescriptorSets(
	    commandBuffer, VK_PIPELINE_BIND_POINT_COMPUTE, m_particleLayout, 0, 1, &frame.frameSet, 0,
	    nullptr);

	VkMemoryBarrier2 written{};
	written.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER_2;
	written.srcStageMask = VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT;
	written.srcAccessMask = VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT;
	written.dstStageMask = VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT;
	written.dstAccessMask = VK_ACCESS_2_SHADER_STORAGE_READ_BIT | VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT;
	VkDependencyInfo dependency{};
	dependency.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO;
	dependency.memoryBarrierCount = 1;
	dependency.pMemoryBarriers = &written;

	// Every emitter, in view or not: what it made goes on moving while the camera looks away. Each
	// dispatch touches its own share of the pool alone, so none waits on another, but for those that
	// others leave particles in, which are the last and wait on all the rest.
	// Once a frame, by the window's view.
	const std::size_t stepped = IsWindowView() ? m_pView->emitterDraws.size() : 0;
	std::size_t left = m_pView->emitterDraws.size();
	for (const EmitterDraw &draw : m_pView->emitterDraws)
		if (draw.gpu.pushed.z != 0u)
			left = std::min(left, std::size_t{draw.gpu.pushed.z} - 1);
	VkPipeline bound = VK_NULL_HANDLE;
	for (std::size_t emitter = 0; emitter < stepped; ++emitter)
	{
		if (emitter == left)
			vkCmdPipelineBarrier2(commandBuffer, &dependency);
		const EmitterDraw &draw = m_pView->emitterDraws[emitter];
		const VkPipeline step = Pushed(draw)  ? Lands(draw) ? m_pushedLandingParticleStepPipeline
		                                                    : m_pushedParticleStepPipeline
		                        : Lands(draw) ? m_landingParticleStepPipeline
		                                      : m_particleStepPipeline;
		if (bound != step)
			vkCmdBindPipeline(commandBuffer, VK_PIPELINE_BIND_POINT_COMPUTE, step);
		bound = step;
		const ParticlePushConstants pushConstants{static_cast<uint32_t>(emitter)};
		vkCmdPushConstants(
		    commandBuffer, m_particleLayout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(pushConstants),
		    &pushConstants);
		const std::uint32_t slots = m_pView->emitterDraws[emitter].gpu.slots.y;
		vkCmdDispatch(commandBuffer, Math::DivideUp(slots, kParticleGroupSize), 1, 1);
	}
	if (m_pView->sortedEmitters.empty())
		return;

	// Each dispatch of a sort reads what the one before wrote, the first what the step wrote. The
	// emitters' sorts side by side, a pass of each at a time: a longer list starts with a shorter one's
	// steps (ParticleSortPasses).
	std::vector<std::vector<ParticleSortPass>> sorts;
	std::size_t longest = 0;
	for (const std::uint32_t emitter : m_pView->sortedEmitters)
	{
		sorts.push_back(ParticleSortPasses(m_pView->emitterDraws[emitter].gpu.slots.y));
		longest = std::max(longest, sorts.back().size());
	}
	vkCmdBindPipeline(commandBuffer, VK_PIPELINE_BIND_POINT_COMPUTE, m_particleSortPipeline);
	for (std::size_t step = 0; step < longest; ++step)
	{
		vkCmdPipelineBarrier2(commandBuffer, &dependency);
		for (std::size_t index = 0; index < sorts.size(); ++index)
		{
			if (step >= sorts[index].size())
				continue;
			const ParticleSortPass &pass = sorts[index][step];
			const ParticlePushConstants pushConstants{
			    m_pView->sortedEmitters[index], pass.kind, pass.width, pass.stride};
			vkCmdPushConstants(
			    commandBuffer, m_particleLayout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(pushConstants),
			    &pushConstants);
			vkCmdDispatch(commandBuffer, pass.groups, 1, 1);
		}
	}
}


void Renderer::RecordDeform(const ViewFrame &frame, VkCommandBuffer commandBuffer) const
{
	if (m_frameStats.deformedDraws == 0)
		return;
	vkCmdBindPipeline(commandBuffer, VK_PIPELINE_BIND_POINT_COMPUTE, m_deformPipeline);
	vkCmdBindDescriptorSets(
	    commandBuffer, VK_PIPELINE_BIND_POINT_COMPUTE, m_deformLayout, 0, 1, &frame.frameSet, 0,
	    nullptr);
	RecordDeformDispatches(commandBuffer, m_deformLayout, m_pView->deformRanges);
	for (const ViewState *pView : m_drawnViews)
		RecordDeformDispatches(commandBuffer, m_deformLayout, pView->ownDeforms);
}


void Renderer::RecordClusterReadback(ViewFrame &frame, VkCommandBuffer commandBuffer) const
{
	if (!m_checkClusters)
		return;
	const VkBufferCopy grid{0, 0, m_pView->clusterGrid.size};
	vkCmdCopyBuffer(commandBuffer, m_pView->clusterGrid.handle, frame.gridReadback.handle, 1, &grid);
	const VkBufferCopy list{0, 0, m_pView->lightIndices.size};
	vkCmdCopyBuffer(commandBuffer, m_pView->lightIndices.handle, frame.indexReadback.handle, 1, &list);
	RecordHostRead(commandBuffer);
	frame.checkPending = true;
}


void Renderer::RequestScreenshot(ScreenshotRequest request)
{
	const VkFormat format = m_pSwapchain->GetImageFormat();
	if (m_screenshotPass == kNoPass || !ScreenshotOrder(format))
	{
		Core::Log(
		    Core::Severity::Error, kRender,
		    "screenshot {}: the swapchain ({}) cannot be read back as 8-bit RGB", request.path.string(),
		    m_screenshotPass == kNoPass ? "no transfer source" : "format " + std::to_string(format));
		++m_screenshotsFailed;
		return;
	}
	if (std::ranges::find(m_screenshotRequests, request) == m_screenshotRequests.end())
		m_screenshotRequests.push_back(std::move(request));
}


void Renderer::RecordScreenshot(
    FrameData &frame, VkCommandBuffer commandBuffer, uint32_t imageIndex) const
{
	if (!frame.reads || frame.screenshotPending)
		return;
	VkBufferImageCopy region{};
	region.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
	region.imageExtent = {frame.screenshotExtent.width, frame.screenshotExtent.height, 1};
	vkCmdCopyImageToBuffer(
	    commandBuffer, m_pSwapchain->GetImage(imageIndex), VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
	    frame.screenshotReadback.handle, 1, &region);
	RecordHostRead(commandBuffer);
	frame.screenshotPending = true;
}


void Renderer::SaveScreenshot(FrameData &frame)
{
	Screenshot shot;
	ReadScreenshot(frame, shot);
	for (const ScreenshotRequest &request : frame.screenshotRequests)
		if (!WriteScreenshot(request, shot))
			++m_screenshotsFailed;
	frame.screenshotRequests.clear();
}


void Renderer::ReadScreenshot(const FrameData &frame, Screenshot &shot) const
{
	shot.width = frame.screenshotExtent.width;
	shot.height = frame.screenshotExtent.height;
	shot.order = ScreenshotOrder(frame.screenshotFormat).value_or(PixelOrder::Rgba);
	shot.pixels.resize(std::size_t{shot.width} * shot.height * 4);
	m_pDeviceContext->ReadBuffer(frame.screenshotReadback, shot.pixels.data(), shot.pixels.size());
}


void Renderer::SetViewport(VkCommandBuffer commandBuffer) const
{
	const VkViewport viewport{
	    0.0f,
	    0.0f,
	    static_cast<float>(m_pView->targets.extent.width),
	    static_cast<float>(m_pView->targets.extent.height),
	    0.0f,
	    1.0f};
	const VkRect2D scissor{{0, 0}, m_pView->targets.extent};
	vkCmdSetViewport(commandBuffer, 0, 1, &viewport);
	vkCmdSetScissor(commandBuffer, 0, 1, &scissor);
}


bool Renderer::DrawsGlossy()
{
	return std::ranges::any_of(
	    m_pView->viewBatches,
	    [&](const DrawBatch &batch)
	    {
		    const BatchKey &key = batch.key;
		    if (key.material != nullptr)
			    return static_cast<const MaterialBinding *>(key.material)->Glossy();
		    const ModelLod &lod = key.model->m_lods[key.lod];
		    for (std::uint32_t index = 0; index < lod.primitiveCount; ++index)
			    if (m_pMaterials
			            ->Ensure(*key.model, key.model->MaterialPrimitive(lod.firstPrimitive + index))
			            .Glossy())
				    return true;
		    return false;
	    });
}


void Renderer::RecordOpaque(const ViewFrame &frame, VkCommandBuffer commandBuffer)
{
	VkRenderingAttachmentInfo color{};
	color.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO;
	color.imageView = m_pView->targets.sceneColourView;
	color.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
	color.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
	color.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
	color.clearValue.color = {{0.0f, 0.0f, 0.0f, 1.0f}};

	// The prepass's depth; the stencil cleared, every opaque surface writing its bits.
	VkRenderingAttachmentInfo depth{};
	depth.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO;
	depth.imageView = m_pView->targets.depthView;
	depth.imageLayout = VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL;
	depth.loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
	depth.storeOp = VK_ATTACHMENT_STORE_OP_STORE;

	// Reversed-Z: the far end of the infinite frustum is depth 0.
	depth.clearValue.depthStencil = {0.0f, 0};
	VkRenderingAttachmentInfo stencil = depth;
	stencil.imageLayout = VK_IMAGE_LAYOUT_STENCIL_ATTACHMENT_OPTIMAL;
	stencil.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;

	VkRenderingInfo rendering{};
	rendering.sType = VK_STRUCTURE_TYPE_RENDERING_INFO;
	rendering.renderArea = {{0, 0}, m_pView->targets.extent};
	rendering.layerCount = 1;
	rendering.colorAttachmentCount = 1;
	rendering.pColorAttachments = &color;
	rendering.pDepthAttachment = &depth;
	rendering.pStencilAttachment = &stencil;

	SetViewport(commandBuffer);

	// Every scene program shares the mesh layout, so the frame set and the texture table stay bound
	// across pipeline changes, the transparent draws' included.
	const std::array<VkDescriptorSet, 2> sceneSets{frame.frameSet, m_pMaterials->GetTextureSet()};
	vkCmdBindDescriptorSets(
	    commandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS, m_meshLayout, 0,
	    static_cast<uint32_t>(sceneSets.size()), sceneSets.data(), 0, nullptr);
	BindRays(commandBuffer);
	VkPipeline boundPipeline = VK_NULL_HANDLE;
	const Model *boundModel = nullptr;

	// What leaves a glossy reflection first, in a rendering of its own with the two images it leaves it
	// in, so no other pipeline need name them; the depth is laid already, so the order draws the same.
	if (m_pView->frameGlossy)
	{
		std::array<VkRenderingAttachmentInfo, 3> colors{color, color, color};
		colors[1].imageView = m_pView->targets.glossyPixels.view;
		colors[1].clearValue.color = {.uint32 = {0u, 0u, 0u, 0u}};
		colors[2].imageView = m_pView->targets.glossyWeights.view;
		colors[2].loadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
		rendering.colorAttachmentCount = static_cast<std::uint32_t>(colors.size());
		rendering.pColorAttachments = colors.data();
		vkCmdBeginRendering(commandBuffer, &rendering);
		for (const DrawBatch &batch : m_pView->viewBatches)
			RecordMeshBatch(commandBuffer, batch, boundPipeline, boundModel, true, true);
		vkCmdEndRendering(commandBuffer);

		// The next goes on with the same colour, depth and stencil.
		VkMemoryBarrier2 written{};
		written.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER_2;
		written.srcStageMask = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT |
		                       VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT |
		                       VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT;
		written.srcAccessMask =
		    VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT | VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
		written.dstStageMask = written.srcStageMask;
		written.dstAccessMask = written.srcAccessMask | VK_ACCESS_2_COLOR_ATTACHMENT_READ_BIT |
		                        VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_READ_BIT;
		VkDependencyInfo dependency{};
		dependency.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO;
		dependency.memoryBarrierCount = 1;
		dependency.pMemoryBarriers = &written;
		vkCmdPipelineBarrier2(commandBuffer, &dependency);
		color.loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
		stencil.loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
		rendering.colorAttachmentCount = 1;
		rendering.pColorAttachments = &color;
	}
	vkCmdBeginRendering(commandBuffer, &rendering);

	// Front to back, batch by batch (render/DrawBatches.h).
	for (const DrawBatch &batch : m_pView->viewBatches)
		RecordMeshBatch(commandBuffer, batch, boundPipeline, boundModel, true);
	m_pView->pPlants->RecordOpaque(commandBuffer, m_pView->frameRayShadows);

	m_pDeviceContext->BeginDebugLabel(commandBuffer, "sky");

	// The sky program shares the mesh layout, so the frame set is still bound.
	vkCmdBindPipeline(commandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS, m_skyPipeline);
	vkCmdDraw(commandBuffer, 3, 1, 0, 0);
	m_pDeviceContext->EndDebugLabel(commandBuffer);
	if (!m_pView->bodyScratch.empty())
	{
		m_pDeviceContext->BeginDebugLabel(commandBuffer, "atmosphere");
		vkCmdBindPipeline(commandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS, m_atmospherePipeline);
		vkCmdDraw(commandBuffer, 3, 1, 0, 0);
		m_pDeviceContext->EndDebugLabel(commandBuffer);
	}

	// In this rendering, as the sky is, rather than one of their own, but in a frame that reads the
	// opaque surfaces' copy or their copied depth.
	if (!m_pView->frameRefraction && !m_pView->frameSoft)
		RecordOverOpaque(
		    frame, commandBuffer,
		    m_pView->frameRayShadows ? m_rayParticlePipeline : m_particlePipeline);
	vkCmdEndRendering(commandBuffer);
}


void Renderer::BindRays(VkCommandBuffer commandBuffer) const
{
	if (!m_pView->frameRayShadows)
		return;
	const VkDescriptorSet rays = m_pRays->Set(m_currentFrame);
	vkCmdBindDescriptorSets(
	    commandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS, m_rayMeshLayout, 2, 1, &rays, 0, nullptr);
}


void Renderer::RecordOverOpaque(
    const ViewFrame &frame, VkCommandBuffer commandBuffer, VkPipeline particlePipeline)
{
	if (!m_pView->transparentBatches.empty())
	{
		m_pDeviceContext->BeginDebugLabel(commandBuffer, "transparent");
		RecordTransparent(commandBuffer, particlePipeline, Transparents::Frame);
		m_pDeviceContext->EndDebugLabel(commandBuffer);
	}

	// From the window's camera.
	if (IsWindowView())
		RecordLines(frame, commandBuffer);
}


void Renderer::RecordLines(const ViewFrame &frame, VkCommandBuffer commandBuffer) const
{
	if (m_lineVertices == 0)
		return;
	const VkDeviceSize offset = 0;
	vkCmdBindVertexBuffers(commandBuffer, 0, 1, &m_frames[m_currentFrame].lines.handle, &offset);
	vkCmdBindDescriptorSets(
	    commandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS, m_lineLayout, 0, 1, &frame.frameSet, 0,
	    nullptr);
	if (m_testedLineVertices != 0)
	{
		vkCmdBindPipeline(commandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS, m_linePipeline);
		vkCmdDraw(commandBuffer, m_testedLineVertices, 1, 0, 0);
	}
	if (m_lineVertices > m_testedLineVertices)
	{
		vkCmdBindPipeline(commandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS, m_lineOverlayPipeline);
		vkCmdDraw(commandBuffer, m_lineVertices - m_testedLineVertices, 1, m_testedLineVertices, 0);
	}
}


void Renderer::RecordOpaqueCopy(VkCommandBuffer commandBuffer) const
{
	const VkImage copy = m_pView->targets.opaqueCopy.handle;
	const glm::ivec4 &area = m_pView->opaqueCopyArea;
	if (area.x >= area.z || area.y >= area.w)
		return;
	VkImageCopy read{};
	read.srcSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
	read.srcOffset = {area.x, area.y, 0};
	read.dstSubresource = read.srcSubresource;
	read.dstOffset = read.srcOffset;
	read.extent = {
	    static_cast<std::uint32_t>(area.z - area.x), static_cast<std::uint32_t>(area.w - area.y), 1};
	vkCmdCopyImage(
	    commandBuffer, m_pView->targets.sceneColour.handle, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, copy,
	    VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &read);
	if (!m_pView->opaqueCopyLeveled)
		return;

	// Each level is filtered from the one above, which is read once it is written; then the levels
	// read go back to the layout the pass list has the image in after a transfer write.
	const auto levels = [&](std::uint32_t first, std::uint32_t count, VkImageLayout from,
	                        VkImageLayout to, VkAccessFlags2 written)
	{
		RecordImageBarrier(
		    commandBuffer, copy, {VK_IMAGE_ASPECT_COLOR_BIT, first, count, 0, 1}, from, to,
		    VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT, written, VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT,
		    VK_ACCESS_2_TRANSFER_READ_BIT | VK_ACCESS_2_TRANSFER_WRITE_BIT);
	};
	auto width = static_cast<std::int32_t>(m_pView->targets.extent.width);
	auto height = static_cast<std::int32_t>(m_pView->targets.extent.height);
	for (std::uint32_t level = 1; level < m_pView->targets.opaqueCopyLevels; ++level)
	{
		levels(
		    level - 1, 1, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
		    VK_ACCESS_2_TRANSFER_WRITE_BIT);
		VkImageBlit half{};
		half.srcSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, level - 1, 0, 1};
		half.srcOffsets[1] = {width, height, 1};
		width = std::max(width / 2, 1);
		height = std::max(height / 2, 1);
		half.dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, level, 0, 1};
		half.dstOffsets[1] = {width, height, 1};
		vkCmdBlitImage(
		    commandBuffer, copy, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, copy,
		    VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &half, VK_FILTER_LINEAR);
	}
	if (m_pView->targets.opaqueCopyLevels > 1)
		levels(
		    0, m_pView->targets.opaqueCopyLevels - 1, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
		    VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_ACCESS_2_NONE);
}


void Renderer::RecordTransparentPass(const ViewFrame &frame, VkCommandBuffer commandBuffer)
{
	// Over the colour, depth and stencil the opaque pass stored.
	VkRenderingAttachmentInfo color{};
	color.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO;
	color.imageView = m_pView->targets.sceneColourView;
	color.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
	color.loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
	color.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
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
	const std::array<VkDescriptorSet, 2> sceneSets{frame.frameSet, m_pMaterials->GetTextureSet()};
	vkCmdBindDescriptorSets(
	    commandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS, m_meshLayout, 0,
	    static_cast<uint32_t>(sceneSets.size()), sceneSets.data(), 0, nullptr);
	BindRays(commandBuffer);
	RecordOverOpaque(
	    frame, commandBuffer,
	    m_pView->frameRayShadows ? m_raySoftParticlePipeline : m_softParticlePipeline);
	vkCmdEndRendering(commandBuffer);
}


void Renderer::RecordFrameCopy(VkCommandBuffer commandBuffer) const
{
	VkImageCopy whole{};
	whole.srcSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
	whole.dstSubresource = whole.srcSubresource;
	whole.extent = {m_pView->targets.extent.width, m_pView->targets.extent.height, 1};
	vkCmdCopyImage(
	    commandBuffer, Hdr(m_pView->turn).image.handle, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
	    m_pView->targets.sceneColour.handle, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &whole);
}


void Renderer::RecordParticleLight(const ViewFrame &frame, VkCommandBuffer commandBuffer)
{
	VkRenderingAttachmentInfo color{};
	color.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO;
	color.imageView = m_pView->targets.sceneColourView;
	color.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
	color.loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
	color.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
	VkRenderingAttachmentInfo depth = color;
	depth.imageView = m_pView->targets.depthView;
	depth.imageLayout = VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL;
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
	const std::array<VkDescriptorSet, 2> sceneSets{frame.frameSet, m_pMaterials->GetTextureSet()};
	vkCmdBindDescriptorSets(
	    commandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS, m_meshLayout, 0,
	    static_cast<uint32_t>(sceneSets.size()), sceneSets.data(), 0, nullptr);
	RecordTransparent(commandBuffer, m_particleLightPipeline, Transparents::LightAlone);
	vkCmdEndRendering(commandBuffer);
}


void Renderer::RecordMeshBatch(
    VkCommandBuffer commandBuffer, const DrawBatch &batch, VkPipeline &boundPipeline,
    const Model *&boundModel, bool opaque, bool glossy, bool lens)
{
	const Model &model = *batch.key.model;
	if (&model != boundModel && !batch.key.meshlets)
	{
		const VkDeviceSize offset = 0;
		vkCmdBindVertexBuffers(commandBuffer, 0, 1, &model.m_vertexBuffer.handle, &offset);
		vkCmdBindIndexBuffer(commandBuffer, model.m_indexBuffer.handle, 0, VK_INDEX_TYPE_UINT32);
		boundModel = &model;
	}
	const auto *pNamed = static_cast<const MaterialBinding *>(batch.key.material);

	// The opaque surfaces' pipelines write it, as dynamic state; the transparent ones' have no stencil
	// test, and setting state a pipeline does not take is an error to the validation layer.
	if (opaque)
		vkCmdSetStencilReference(commandBuffer, VK_STENCIL_FACE_FRONT_AND_BACK, batch.key.stencil);
	vkCmdSetFrontFace(commandBuffer, FrontFace(batch.key));
	const ModelLod &lod = model.m_lods[batch.key.lod];
	for (std::uint32_t index = 0; index < lod.primitiveCount; ++index)
	{
		const std::uint32_t primitiveIndex = lod.firstPrimitive + index;
		MaterialBinding material =
		    pNamed != nullptr ? *pNamed
		                      : m_pMaterials->Ensure(model, model.MaterialPrimitive(primitiveIndex));
		if (material.waves && m_pView->frameUnderwater)
			material.SeenFromBeneath();
		if (batch.key.primitives != BatchPrimitives::All &&
		    !material.DrawnIn(batch.key.primitives == BatchPrimitives::Transparent))
			continue;
		if (opaque && m_pView->frameGlossy && material.Glossy() != glossy)
			continue;
		const bool fringe = !opaque && !material.transparent;
		const bool laid = m_pView->frameLaidRays && m_pView->frameRayShadows &&
		                  VkPipeline{material.laidPipeline} != VK_NULL_HANDLE;
		const VkPipeline pipeline =
		    lens     ? material.lensPipeline
		    : laid   ? material.laidPipeline
		    : glossy ? (batch.key.meshlets ? material.glossyMeshletPipeline : material.glossyPipeline)
		    : fringe ? (m_pView->frameRayShadows ? material.rayFringePipeline : material.fringePipeline)
		    : m_pView->frameRayShadows
		        ? (batch.key.meshlets ? material.rayMeshletPipeline : material.rayPipeline)
		        : (batch.key.meshlets ? material.meshletPipeline : material.pipeline);
		if (pipeline == VK_NULL_HANDLE)
			continue;
		if (pipeline != boundPipeline)
		{
			vkCmdBindPipeline(commandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline);
			boundPipeline = pipeline;
		}

		// A model's own materials are a block each primitive, its base-colour texture differing.
		if (batch.key.meshlets)
		{
			RecordMeshlets(
			    commandBuffer, batch, primitiveIndex, material.parameterOffset, 0, 0, true,
			    m_pView->frameOcclusion ? MeshletOcclusion::Shown : MeshletOcclusion::Off);
			continue;
		}
		const DrawPushConstants pushConstants{material.parameterOffset, 0u, model.m_streamAddress};
		vkCmdPushConstants(
		    commandBuffer, m_meshLayout, m_drawStages, 0, sizeof(DrawPushConstants), &pushConstants);
		if (material.waves && RecordSwell(commandBuffer, batch, material))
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


void Renderer::RecordTransparent(
    VkCommandBuffer commandBuffer, VkPipeline particlePipeline, Transparents which)
{
	const bool lens = which == Transparents::LensLayers;
	const bool rays = m_pView->frameRayShadows;
	VkPipeline boundPipeline = VK_NULL_HANDLE;
	const Model *boundModel = nullptr;
	for (const SortedBatch &sorted : m_pView->transparentBatches)
	{
		const bool lightAlone = sorted.particles && m_pView->lightAlone[sorted.emitter] != 0;
		if (!lens && lightAlone != (which == Transparents::LightAlone))
			continue;
		if (!sorted.particles)
		{
			RecordMeshBatch(commandBuffer, sorted.batch, boundPipeline, boundModel, false, false, lens);
			continue;
		}
		VkPipeline pipeline = particlePipeline;
		if (const std::uint32_t picture = m_pView->emitterDraws[sorted.emitter].gpu.picture.z;
		    picture == kParticleVolume)
			pipeline = lens ? m_lensParticleVolumePipeline : m_particleVolumePipeline;
		else if (picture == kParticlePicture)
			pipeline = lens   ? m_lensParticlePicturePipeline
			           : rays ? m_rayParticlePicturePipeline
			                  : m_particlePicturePipeline;
		else if (picture == kParticleRibbon)
			pipeline = lens ? m_lensRibbonPipeline : rays ? m_rayRibbonPipeline : m_ribbonPipeline;
		if (boundPipeline != pipeline)
		{
			vkCmdBindPipeline(commandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline);
			boundPipeline = pipeline;
		}

		// The emitter's index where a mesh draw has its material's offset; its slots are instances,
		// from its first.
		const DrawPushConstants pushConstants{sorted.emitter, 0u};
		vkCmdPushConstants(
		    commandBuffer, m_meshLayout, m_drawStages, 0, sizeof(DrawPushConstants), &pushConstants);
		const glm::uvec4 &slots = m_pView->emitterDraws[sorted.emitter].gpu.slots;
		vkCmdDraw(commandBuffer, 6, slots.y, 0, slots.x);
	}
}


void Renderer::PlanMean(const CameraView &camera, double seconds)
{
	if (!m_pMean)
		m_pMean = std::make_unique<FrameMean>(
		    m_pDeviceContext, *m_pPipelines, m_pView->targets.extent,
		    FrameMean::Output{
		        .sets = {m_frameSetLayout, m_postSetLayout},
		        .pushBytes = sizeof(PostPushConstants),
		        .state = m_outputState,
		        .sampler = m_outputSampler});
	if (m_sample->index == 0 ||
	    (m_pView->lastView && CameraCut(m_pView->lastView->camera, camera, seconds)))
		m_pMean->Restart();
}


void Renderer::RecordOutput(const ViewFrame &frame, VkCommandBuffer commandBuffer, uint32_t imageIndex)
{
	VkRenderingAttachmentInfo color{};
	color.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO;
	color.imageView = m_pSwapchain->GetImageView(imageIndex);
	color.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;

	// The triangle covers every pixel, so what was there before does not matter.
	color.loadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
	color.storeOp = VK_ATTACHMENT_STORE_OP_STORE;

	// The UI's clip mask, which the overlay's mask draws write and its clipped draws test.
	VkRenderingAttachmentInfo stencil{};
	stencil.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO;
	stencil.imageView = m_uiStencilView;
	stencil.imageLayout = VK_IMAGE_LAYOUT_STENCIL_ATTACHMENT_OPTIMAL;
	stencil.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
	stencil.storeOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
	stencil.clearValue.depthStencil = {0.0f, 0};

	VkRenderingInfo rendering{};
	rendering.sType = VK_STRUCTURE_TYPE_RENDERING_INFO;
	const VkExtent2D window = m_pSwapchain->GetExtents();
	rendering.renderArea = {{0, 0}, window};
	rendering.layerCount = 1;
	rendering.colorAttachmentCount = 1;
	rendering.pColorAttachments = &color;
	rendering.pStencilAttachment = &stencil;

	const std::array<VkDescriptorSet, 2> sets{
	    frame.frameSet, m_pView->postSets[m_pView->turn][kPostOutput]};
	const bool mean = MeansSamples();
	PostPushConstants output{
	    glm::vec4{m_fadeColor, m_fade},
	    glm::vec4{0.0f, m_bloom, m_pSwapchain->EncodesSrgb() ? 0.0f : 1.0f, m_grade.Strength()},
	    glm::vec4{
	        m_letterbox, m_grade.FromStrength(), m_grade.Mix(),
	        mean && m_pMean->Restarts() ? 1.0f : 0.0f},
	    glm::vec4{m_grade.SequenceStrength(), m_grade.SequenceWeight(), 0.0f, 0.0f}};

	// The colours of a view of cost are those its key has, with no light about them and no grade.
	if (IsCostView(m_debugView))
	{
		output.second.y = output.second.w = 0.0f;
		output.third.y = 0.0f;
		output.fourth = glm::vec4{0.0f};
	}
	if (mean)
	{
		SetViewport(commandBuffer);
		m_pMean->Record(commandBuffer, sets, &output);
	}

	// A frame whose UI has layers draws the scene into the overlay's base layer, which the overlay
	// copies into the swapchain image once its layers are composited (OverlayRenderer::Record).
	if (m_pOverlay->Layered(m_currentFrame))
		m_pOverlay->BeginBase(commandBuffer, m_uiStencilView, window);
	else
		vkCmdBeginRendering(commandBuffer, &rendering);
	SetViewport(commandBuffer);
	vkCmdBindPipeline(commandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS, m_outputPipeline);
	vkCmdBindDescriptorSets(
	    commandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS, m_postLayout, 0,
	    static_cast<uint32_t>(sets.size()), sets.data(), 0, nullptr);
	if (mean)
		m_pMean->BindOutput(commandBuffer);
	vkCmdPushConstants(
	    commandBuffer, m_postLayout, VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(output), &output);
	vkCmdDraw(commandBuffer, 3, 1, 0, 0);

	// The window's other half, beside this one, with what is over the whole window over it too, and no
	// lens, whose blur is the first's. shortcut: a recorded frame's samples are averaged in the first
	// alone, average them in both if a film of two halves is wanted.
	ForOtherViews(
	    [&](const ViewState &view)
	    {
		    if (!view.half)
			    return;
		    const VkRect2D half{
		        {static_cast<std::int32_t>(window.width - view.targets.extent.width), 0},
		        view.targets.extent};
		    const VkViewport viewport{
		        static_cast<float>(half.offset.x),      0.0f, static_cast<float>(half.extent.width),
		        static_cast<float>(half.extent.height), 0.0f, 1.0f};
		    vkCmdSetViewport(commandBuffer, 0, 1, &viewport);
		    vkCmdSetScissor(commandBuffer, 0, 1, &half);
		    output.fourth = glm::vec4{0.0f, 0.0f, viewport.x, 0.0f};
		    const std::array<VkDescriptorSet, 2> own{
		        view.frames[view.turn].frameSet, view.postSets[view.turn][kPostOutput]};
		    vkCmdBindPipeline(commandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS, m_outputPipeline);
		    vkCmdBindDescriptorSets(
		        commandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS, m_postLayout, 0,
		        static_cast<uint32_t>(own.size()), own.data(), 0, nullptr);
		    vkCmdPushConstants(
		        commandBuffer, m_postLayout, VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(output), &output);
		    vkCmdDraw(commandBuffer, 3, 1, 0, 0);
	    });

	// The UI goes over the scene after exposure, in the swapchain's format: the game's
	// overlay, then the dev tools over it. One rendering holds both: a second one loading what the
	// first stored would need a barrier between them, which the pass list does not place inside a
	// pass. ImGui's pipelines declare the stencil and leave it untested.
	m_pOverlay->Record(commandBuffer, m_currentFrame, window, color.imageView, m_uiStencilView);
	ImGui_ImplVulkan_RenderDrawData(ImGui::GetDrawData(), commandBuffer);
	vkCmdEndRendering(commandBuffer);
}


void Renderer::RecordFullscreen(
    const ViewFrame &frame, VkCommandBuffer commandBuffer, const FullscreenPass &pass) const
{
	std::array<VkRenderingAttachmentInfo, 2> colors{};
	for (VkRenderingAttachmentInfo &color : colors)
	{
		color.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO;
		color.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
		color.loadOp = pass.load ? VK_ATTACHMENT_LOAD_OP_LOAD : VK_ATTACHMENT_LOAD_OP_DONT_CARE;
		color.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
	}
	colors[0].imageView = pass.target;
	colors[1].imageView = pass.secondTarget;

	// Tested and not written, so not stored either: a store would be a write the pass list does not
	// know of.
	VkRenderingAttachmentInfo stencil{};
	stencil.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO;
	stencil.imageView = m_pView->targets.depthCopyView;
	stencil.imageLayout = VK_IMAGE_LAYOUT_STENCIL_READ_ONLY_OPTIMAL;
	stencil.loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
	stencil.storeOp = VK_ATTACHMENT_STORE_OP_NONE;

	VkRenderingInfo rendering{};
	rendering.sType = VK_STRUCTURE_TYPE_RENDERING_INFO;
	rendering.renderArea = {pass.offset, pass.extent};
	rendering.layerCount = 1;
	rendering.colorAttachmentCount = pass.secondTarget != VK_NULL_HANDLE ? 2u : 1u;
	rendering.pColorAttachments = colors.data();
	if (pass.stencil)
		rendering.pStencilAttachment = &stencil;

	vkCmdBeginRendering(commandBuffer, &rendering);
	const VkViewport viewport{
	    static_cast<float>(pass.offset.x),
	    static_cast<float>(pass.offset.y),
	    static_cast<float>(pass.extent.width),
	    static_cast<float>(pass.extent.height),
	    0.0f,
	    1.0f};
	const VkRect2D scissor{pass.offset, pass.extent};
	vkCmdSetViewport(commandBuffer, 0, 1, &viewport);
	vkCmdSetScissor(commandBuffer, 0, 1, &scissor);
	vkCmdBindPipeline(commandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS, pass.pipeline);
	const VkPipelineLayout layout = pass.rays ? m_rayPostLayout : m_postLayout;
	const std::array<VkDescriptorSet, 4> sets{
	    frame.frameSet, m_pView->postSets[m_pView->turn][pass.set],
	    pass.rays ? m_pRays->Set(m_currentFrame) : VK_NULL_HANDLE, m_pMaterials->GetTextureSet()};
	vkCmdBindDescriptorSets(
	    commandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS, layout, 0, pass.rays ? 4 : 2, sets.data(), 0,
	    nullptr);
	const PostPushConstants push{pass.first, pass.second};
	vkCmdPushConstants(commandBuffer, layout, VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(push), &push);
	if (pass.stencil)
		vkCmdSetStencilReference(commandBuffer, VK_STENCIL_FACE_FRONT_AND_BACK, 0);
	vkCmdDraw(commandBuffer, 3, 1, 0, 0);
	vkCmdEndRendering(commandBuffer);
}


void Renderer::RecordCanopy(const FrameData &frame, VkCommandBuffer commandBuffer) const
{
	if (m_canopy.Empty())
		return;
	VkBufferImageCopy copy{};
	copy.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, kCanopyLevels};
	copy.imageExtent = {kCanopySide, kCanopySide, 1};
	vkCmdCopyBufferToImage(
	    commandBuffer, frame.canopy.handle, m_canopyImage.handle, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
	    1, &copy);
}


void Renderer::RecordAmbientOcclusion(
    const ViewFrame &frame, VkCommandBuffer commandBuffer, uint32_t passIndex) const
{
	if (!m_pView->frameAmbientOcclusion || (passIndex == m_ssaoHalfBlurPass && m_fineOcclusion))
		return;
	FullscreenPass pass;
	pass.extent = m_pView->targets.extent;
	if (passIndex == m_ssaoBlurPass)
	{
		pass.target = m_pView->targets.accessBlurred.view;
		pass.pipeline = m_fineOcclusion ? m_ssaoBlurPipeline : m_ssaoSpreadPipeline;
		pass.set = kPostSsaoBlur;
	}
	else if (passIndex == m_ssaoHalfBlurPass)
	{
		pass.target = m_pView->targets.halfAccessBlurred.view;
		pass.extent = m_pView->targets.bloomExtents[0];
		pass.pipeline = m_halfSsaoBlurPipeline;
		pass.set = kPostSsaoHalfBlur;
	}
	else
	{
		pass.rays = m_pView->frameRayOcclusion;
		pass.set = kPostSsao;
		if (m_fineOcclusion)
		{
			pass.target = m_pView->targets.access.view;
			pass.pipeline = pass.rays ? m_raySsaoPipeline : m_ssaoPipeline;
		}
		else
		{
			pass.target = m_pView->targets.halfAccess.view;
			pass.extent = m_pView->targets.bloomExtents[0];
			pass.pipeline = pass.rays ? m_halfRaySsaoPipeline : m_halfSsaoPipeline;
		}
	}
	pass.first = {kAoRadius, kAoIntensity, kAoDistance, 0.0f};
	pass.second = {kPixelCentre - m_pView->jitter, 0.0f, 0.0f};
	RecordFullscreen(frame, commandBuffer, pass);
}


void Renderer::RecordProbeLight(const ViewFrame &frame, VkCommandBuffer commandBuffer) const
{
	if ((m_pPipelines->FittedLights() & kFitsProbes) == 0)
		return;
	FullscreenPass pass;
	pass.target = m_pView->targets.bloom[0].view;
	pass.secondTarget = m_pView->targets.depthOfField.view;
	pass.extent = m_pView->targets.depthOfFieldExtent;
	pass.pipeline = m_probeLightPipeline;

	// Its images are the ambient occlusion's.
	pass.set = kPostSsao;
	pass.second = {kPixelCentre - m_pView->jitter, 0.0f, 0.0f};
	RecordFullscreen(frame, commandBuffer, pass);
}


void Renderer::RecordSoftShadows(
    const ViewFrame &frame, VkCommandBuffer commandBuffer, uint32_t passIndex, bool lamp) const
{
	if (!(lamp ? m_pView->frameSoftLamps : m_pView->frameSoftShadows))
		return;
	const SoftShadowPasses &passes = lamp ? m_lampShadowPasses : m_sunShadowPasses;

	// Where in a pixel its sample is, and whether there is a history.
	const glm::vec2 sample = kPixelCentre - m_pView->jitter;
	const float history =
	    (lamp ? m_pView->lastSoftLamps : m_pView->lastSoftShadows) && !MeansWithoutHistory() ? 1.0f
	                                                                                         : 0.0f;
	FullscreenPass pass;
	pass.extent = m_pView->targets.extent;
	if (passIndex == passes.rays)
	{
		pass.target = m_pView->targets.shadowRays.view;
		pass.secondTarget =
		    lamp ? VkImageView{m_pView->targets.lamps[m_pView->turn].view} : VK_NULL_HANDLE;
		pass.pipeline = lamp ? m_lampRaysPipeline : m_shadowRaysPipeline;
		pass.set = lamp ? kPostLampRays : kPostShadowRays;
		pass.first = {sample, static_cast<float>(m_pView->jitterIndex % Glsl::kDiscPlaces), history};
		pass.rays = true;
	}
	else if (passIndex == passes.change)
	{
		pass.target = m_pView->targets.shadowTiles.view;
		pass.extent = m_pView->targets.shadowTilesExtent;
		pass.pipeline = m_shadowChangePipeline;
		pass.set = kPostShadowChange;
	}
	else if (passIndex == passes.history)
	{
		pass.target =
		    (lamp ? m_pView->targets.lampHistory : m_pView->targets.shadowHistory)[m_pView->turn].view;
		pass.pipeline = lamp ? m_lampHistoryPipeline : m_shadowHistoryPipeline;
		pass.set = lamp ? kPostLampHistory : kPostShadowHistory;
		pass.first = {history, 0.0f, 0.0f, 0.0f};
	}
	else
	{
		const bool down = passIndex == passes.blur;
		pass.target = !down  ? m_pView->targets.maskAcross.view
		              : lamp ? m_pView->targets.lampMask.view
		                     : m_pView->targets.sunMask.view;
		pass.pipeline = lamp ? m_lampBlurPipeline : m_shadowBlurPipeline;
		if (lamp)
			pass.set = down ? kPostLampBlur : kPostLampBlurAcross;
		else
			pass.set = down ? kPostShadowBlur : kPostShadowBlurAcross;
		pass.first = {sample, down ? 1.0f : 0.0f, MeansWithoutHistory() ? kMeanShadowBlur : 0.0f};
	}
	RecordFullscreen(frame, commandBuffer, pass);
}


void Renderer::RecordGlossy(
    const ViewFrame &frame, VkCommandBuffer commandBuffer, uint32_t passIndex) const
{
	if (!m_pView->frameGlossy)
		return;
	const glm::vec2 sample = kPixelCentre - m_pView->jitter;
	const float history = m_pView->lastGlossy ? 1.0f : 0.0f;
	FullscreenPass pass;
	pass.extent = m_pView->targets.extent;

	// All but the last have a texel for each ray.
	const auto side = static_cast<std::uint32_t>(GlossyQualityOf(m_paths.glossyLevel).raySide);
	if (passIndex != m_glossyBlurPass)
	{
		pass.extent = {
		    Math::DivideUp(m_pView->targets.extent.width, side),
		    Math::DivideUp(m_pView->targets.extent.height, side)};
	}
	if (passIndex == m_glossyRaysPass)
	{
		pass.target = m_pView->targets.glossyRays.view;
		pass.pipeline = m_glossyRaysPipeline;
		pass.set = kPostGlossyRays;
		pass.first = {sample, 0.0f, 0.0f};
		pass.rays = true;
	}
	else if (passIndex == m_glossyChangePass)
	{
		pass.target = m_pView->targets.glossyTiles[m_pView->turn].view;
		pass.extent = m_pView->targets.glossyTilesExtent;
		pass.pipeline = m_glossyChangePipeline;
		pass.set = kPostGlossyChange;
		pass.first = {0.0f, history, 0.0f, 0.0f};
	}
	else if (passIndex == m_glossyHistoryPass)
	{
		pass.target = m_pView->targets.glossyLight[m_pView->turn].view;
		pass.secondTarget = m_pView->targets.glossySurfaces[m_pView->turn].view;
		pass.pipeline = m_glossyHistoryPipeline;
		pass.set = kPostGlossyHistory;
		pass.first = {0.0f, history, 0.0f, 0.0f};
	}
	else
	{
		const bool down = passIndex == m_glossyBlurPass;
		pass.target =
		    down ? VkImageView{m_pView->targets.sceneColourView} : VkImageView{Hdr(m_pView->turn).view};
		pass.pipeline = !down      ? m_glossyBlurAcrossPipeline
		                : side > 1 ? m_glossyBlurBetweenPipeline
		                           : m_glossyBlurPipeline;
		pass.set = down ? kPostGlossyBlur : kPostGlossyBlurAcross;
		pass.first = {sample, down ? 1.0f : 0.0f, 0.0f};
		pass.load = down;
	}
	RecordFullscreen(frame, commandBuffer, pass);
}


void Renderer::RecordBloom(
    const ViewFrame &frame, VkCommandBuffer commandBuffer, bool down, std::uint32_t level) const
{
	if (m_bloom <= 0.0f)
		return;

	// The way down reads the level above, the frame for the first; the way up the level below.
	const VkExtent2D source =
	    down ? (level == 0 ? m_pView->targets.extent : m_pView->targets.bloomExtents[level - 1])
	         : m_pView->targets.bloomExtents[level + 1];
	FullscreenPass pass;
	pass.target = m_pView->targets.bloom[level].view;
	pass.extent = m_pView->targets.bloomExtents[level];
	pass.pipeline = down ? m_bloomDownPipeline : m_bloomUpPipeline;
	pass.set = static_cast<PostSet>((down ? kPostBloomDown : kPostBloomUp) + level);
	pass.first = {
	    1.0f / static_cast<float>(source.width), 1.0f / static_cast<float>(source.height),
	    down && level == 0 ? 1.0f : 0.0f, 0.0f};
	pass.load = !down;
	RecordFullscreen(frame, commandBuffer, pass);
}


void Renderer::RecordOutlineSeeds(const ViewFrame &frame, VkCommandBuffer commandBuffer) const
{
	if (!m_pView->frameGlows)
		return;
	FullscreenPass pass;
	pass.target = m_pView->targets.flood[0].view;
	pass.extent = m_pView->targets.extent;
	pass.pipeline = m_outlineSeedPipeline;
	pass.set = kPostOutlineSeed;
	RecordFullscreen(frame, commandBuffer, pass);
}


void Renderer::RecordFlood(
    const ViewFrame &frame, VkCommandBuffer commandBuffer, std::uint32_t step) const
{
	if (!m_pView->frameGlows)
		return;
	FullscreenPass pass;
	pass.target = m_pView->targets.flood[(step + 1) % 2].view;
	pass.extent = m_pView->targets.extent;
	pass.pipeline = m_outlineFloodPipeline;
	pass.set = step % 2 == 0 ? kPostFloodFromFirst : kPostFloodFromSecond;
	pass.first = {static_cast<float>(Post::FloodStride(static_cast<int>(step))), 0.0f, 0.0f, 0.0f};
	RecordFullscreen(frame, commandBuffer, pass);
}


void Renderer::RecordLensLayers(const ViewFrame &frame, VkCommandBuffer commandBuffer)
{
	if (!HasLens())
		return;
	VkRenderingAttachmentInfo color{};
	color.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO;
	color.imageView = m_pView->targets.motion.view;
	color.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
	color.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
	color.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
	VkRenderingAttachmentInfo depth = color;
	depth.imageView = m_pView->targets.depthView;
	depth.imageLayout = VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL;
	depth.loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;

	VkRenderingInfo rendering{};
	rendering.sType = VK_STRUCTURE_TYPE_RENDERING_INFO;
	rendering.renderArea = {{0, 0}, m_pView->targets.extent};
	rendering.layerCount = 1;
	rendering.colorAttachmentCount = 1;
	rendering.pColorAttachments = &color;
	rendering.pDepthAttachment = &depth;

	vkCmdBeginRendering(commandBuffer, &rendering);
	SetViewport(commandBuffer);
	const std::array<VkDescriptorSet, 2> sceneSets{frame.frameSet, m_pMaterials->GetTextureSet()};
	vkCmdBindDescriptorSets(
	    commandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS, m_meshLayout, 0,
	    static_cast<uint32_t>(sceneSets.size()), sceneSets.data(), 0, nullptr);
	RecordTransparent(commandBuffer, m_lensParticlePipeline, Transparents::LensLayers);
	vkCmdEndRendering(commandBuffer);
}


void Renderer::RecordDepthOfField(
    const ViewFrame &frame, VkCommandBuffer commandBuffer, uint32_t passIndex) const
{
	if (!HasLens())
		return;
	FullscreenPass pass;
	pass.extent = m_pView->targets.depthOfFieldExtent;
	pass.first = {m_focus, m_fNumber, m_depthOfFieldShown, 0.0f};
	if (passIndex == m_depthOfFieldCirclesPass)
	{
		pass.target = m_pView->targets.lensCircles.view;
		pass.pipeline = m_depthOfFieldCirclesPipeline;
		pass.set = kPostDepthOfFieldCircles;
	}
	else if (passIndex == m_depthOfFieldTilesPass)
	{
		pass.target = m_pView->targets.lensTiles.view;
		pass.extent = m_pView->targets.lensTilesExtent;
		pass.pipeline = m_depthOfFieldTilesPipeline;
		pass.set = kPostDepthOfFieldTiles;
	}
	else if (passIndex == m_depthOfFieldPass)
	{
		pass.target = m_pView->targets.depthOfField.view;
		pass.secondTarget = m_pView->targets.bloom[0].view;
		pass.pipeline = m_depthOfFieldPipeline;
		pass.set = kPostDepthOfField;
	}
	else
	{
		pass.target = m_pView->targets.sceneColourView;
		pass.extent = m_pView->targets.extent;
		pass.pipeline = m_depthOfFieldMixPipeline;
		pass.set = kPostDepthOfFieldMix;
		pass.load = true;
		pass.stencil = true;
	}
	RecordFullscreen(frame, commandBuffer, pass);
}


void Renderer::RecordMotionBlur(
    const ViewFrame &frame, VkCommandBuffer commandBuffer, uint32_t passIndex) const
{
	if (m_pView->shutter <= 0.0f)
		return;
	const auto tile = static_cast<float>(SweepTile(m_pView->targets.extent.height));
	FullscreenPass pass;
	pass.extent = m_pView->targets.depthOfFieldExtent;
	pass.first = {tile, 0.0f, 0.0f, 0.0f};
	if (passIndex == m_sweepsPass)
	{
		pass.target = m_pView->targets.sweeps.view;
		pass.pipeline = m_sweepsPipeline;
		pass.set = kPostSweeps;
		pass.first = {m_pView->shutter, 2.0f * tile, 0.0f, 0.0f};
	}
	else if (passIndex == m_tileSweepsPass)
	{
		pass.target = m_pView->targets.tileSweeps.view;
		pass.extent = m_pView->targets.sweepTilesExtent;
		pass.pipeline = m_sweepTilesPipeline;
		pass.set = kPostTileSweeps;
		pass.first = {tile, tile, 0.0f, 0.0f};
	}
	else if (passIndex == m_sweepTilesPass)
	{
		pass.target = m_pView->targets.sweepTiles.view;
		pass.extent = m_pView->targets.sweepTilesExtent;
		pass.pipeline = m_sweepTilesPipeline;
		pass.set = kPostSweepTiles;
		pass.first = {1.0f, 3.0f, 1.0f, 0.0f};
	}
	else if (passIndex == m_motionBlurPass)
	{
		pass.target = m_pView->targets.depthOfField.view;
		pass.secondTarget = m_pView->targets.bloom[0].view;
		pass.pipeline = m_motionBlurPipeline;
		pass.set = kPostMotionBlur;
	}
	else
	{
		pass.target = m_pView->targets.sceneColourView;
		pass.extent = m_pView->targets.extent;
		pass.pipeline = m_motionBlurMixPipeline;
		pass.set = kPostMotionBlurMix;
		pass.load = true;
		pass.stencil = true;
	}
	RecordFullscreen(frame, commandBuffer, pass);
}


void Renderer::RecordFlares(
    const ViewFrame &frame, VkCommandBuffer commandBuffer, uint32_t passIndex) const
{
	if (m_pView->flares <= 0.0f)
		return;
	FullscreenPass pass;
	pass.extent = m_pView->targets.bloomExtents[kFlareLevel];
	if (passIndex == m_flareBrightPass)
	{
		pass.target = m_pView->targets.flareBright.view;
		pass.pipeline = m_flareBrightPipeline;
		pass.set = kPostFlareBright;
	}
	else if (passIndex == m_flareDiscsPass)
	{
		pass.target = m_pView->targets.flareDiscs.view;
		pass.pipeline = m_flareDiscsPipeline;
		pass.set = kPostFlareDiscs;
	}
	else if (passIndex == m_lensFlaresPass)
	{
		// Over the share of itself that the output pass lays over the frame (post.glsl's ApplyBloom).
		pass.target = m_pView->targets.flares.view;
		pass.pipeline = m_lensFlaresPipeline;
		pass.set = kPostLensFlares;
		pass.first.x = m_pView->flares * static_cast<float>(kBloomLevels) / m_bloom;
	}
	else
	{
		pass.first = {
		    1.0f / static_cast<float>(pass.extent.width), 1.0f / static_cast<float>(pass.extent.height),
		    0.0f, 0.0f};
		pass.target = m_pView->targets.bloom[0].view;
		pass.extent = m_pView->targets.bloomExtents[0];
		pass.pipeline = m_bloomUpPipeline;
		pass.set = kPostFlaresUp;
		pass.load = true;
	}
	RecordFullscreen(frame, commandBuffer, pass);
}


void Renderer::RecordOutlines(const ViewFrame &frame, VkCommandBuffer commandBuffer, bool motion) const
{
	if (m_pView->outlineScratch.empty() || (motion && !m_pView->frameHistory))
		return;
	FullscreenPass pass;
	pass.target = motion ? VkImageView{m_pView->targets.motion.view}
	                     : VkImageView{m_pView->targets.sceneColourView};
	pass.extent = m_pView->targets.extent;
	pass.pipeline = motion ? m_outlineMotionPipeline : m_outlinesPipeline;
	pass.set = kPostOutlines;
	pass.load = true;
	pass.stencil = true;
	RecordFullscreen(frame, commandBuffer, pass);
}


const std::vector<PassTiming> &Renderer::GetPassTimings() const
{
	return m_pProfiler->Timings();
}


std::uint64_t Renderer::GetMeasuredFrames() const
{
	return m_pProfiler->MeasuredFrames();
}


void Renderer::ResetPassTimings()
{
	m_pProfiler->ResetMeans();
}
} // namespace Jettison::Render
