#pragma once

#include <entt/entity/fwd.hpp>
#include <glm/vec3.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <jettison/render/Clusters.h>
#include <jettison/render/DisplayState.h>
#include <jettison/render/FrameStats.h>
#include <jettison/render/LightShafts.h>
#include <jettison/render/MeshletCull.h>
#include <jettison/render/PathSettings.h>
#include <jettison/render/Plants.h>
#include <jettison/render/Probes.h>
#include <jettison/render/RayTracing.h>
#include <jettison/render/Screen.h>
#include <jettison/render/Screenshot.h>
#include <jettison/render/WaterWaves.h>

struct GLFWwindow;
struct ImFont;

namespace Jettison::Jobs
{
class WorkerPool;
}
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
class DebugDraw;
class Overlay;
struct ScreenSource;

// The light index list's size, as entries per cluster on average: a budget for the frame, not a cap
// on any one cluster. 3.4 MiB at 32 x 18 x 48. Measured in 5e with 265 lights on a platform, the
// list's busiest frame used 16 a cluster, from 20 m off, the closest the orbit camera comes; from
// 160 m, under one.
inline constexpr std::uint32_t kRendererLightIndicesPerCluster = 32;
inline constexpr std::uint32_t kRendererLightIndexCapacity =
    kClusterCount * kRendererLightIndicesPerCluster;

// What the lit programs show: the shaded scene, the lights-per-cluster heat map, the sun's shadow
// cascades, each in its own colour, the share of the ambient light ambient occlusion leaves each
// opaque surface, as grey, the normal each surface is shaded with, its normal map applied, as
// colour, the weight of each wrinkle map where mesh's WRINKLES variant draws, as red, green and blue,
// the shaded scene exposed and clamped with no tonemap, for comparing with another renderer's, the
// surfaces rays hit, by their materials' base colour lit from the camera, which is the shaded scene
// where the ray-tracing path is off, how many rays each surface traces for the local lights' shadows,
// or how far each pixel moved over the last frame
// (debug_view.glsl's kDebugView*, which Renderer.cpp holds to these values).
enum class DebugView : std::uint32_t
{
	Shaded = 0,
	ClusterHeat = 1,
	ShadowCascades = 2,
	AmbientAccess = 3,
	Normals = 4,
	Wrinkles = 5,
	Linear = 6,
	Rays = 7,
	ShadowRays = 8,
	Motion = 9,
	SunShadow = 10
};

// The views in the order the shell's debug key steps through them, with the name the console's
// "view" command takes: the one list both read.
inline constexpr std::array<std::pair<std::string_view, DebugView>, 11> kDebugViews{
    {{"shaded", DebugView::Shaded},
     {"clusters", DebugView::ClusterHeat},
     {"cascades", DebugView::ShadowCascades},
     {"occlusion", DebugView::AmbientAccess},
     {"normals", DebugView::Normals},
     {"wrinkles", DebugView::Wrinkles},
     {"linear", DebugView::Linear},
     {"rays", DebugView::Rays},
     {"shadow-rays", DebugView::ShadowRays},
     {"motion", DebugView::Motion},
     {"sun-shadow", DebugView::SunShadow}}};

// The view after the one given in kDebugViews, and the shaded scene after the last.
constexpr DebugView NextDebugView(DebugView view)
{
	for (std::size_t index = 0; index < kDebugViews.size(); ++index)
		if (kDebugViews[index].second == view)
			return kDebugViews[(index + 1) % kDebugViews.size()].second;
	return DebugView::Shaded;
}

// How long a model drawn for the first time after its scene is shown takes to fade in, in seconds
// (docs/rendering.md, "Fading in what loads late"): long enough to read as the world settling, short
// enough not to be seen as an effect.
inline constexpr float kDefaultFadeInSeconds = 0.3f;

// The window's size, in screen coordinates, where nothing asks for another.
inline constexpr std::uint32_t kDefaultWindowWidth = 1920;
inline constexpr std::uint32_t kDefaultWindowHeight = 1080;

// A frame of a recording (docs/recording.md).
struct FrameSample
{
	// Read back; one that is not is drawn so that what builds up over frames has settled, or is one of
	// several whose mean the last of them shows.
	bool written{false};

	// Which it is of how many the frame shown is the mean of, each of its own time.
	std::uint32_t index{0};
	std::uint32_t count{1};

	// Its number among the run's frames, by its time and not by what was drawn before it, so that where
	// it is in a pixel, and its rays in a light, are the same wherever a recording begins.
	std::uint32_t turn{0};
};

// A recording's frame that was kept, drawn by now (IRenderer::TakeSample).
struct TakenSample
{
	FrameSample sample{};

	// Whether it was drawn without pages of meshes that its view wanted, and not known to be as it was
	// kept.
	bool wanting{false};

	// What was drawn, of one that is written: good until the next is taken.
	Screenshot *pPicture{nullptr};
};

// What a renderer is made with, before its device exists.
struct RendererOptions
{
	// The size the window is opened at. Not opened at another and resized: the resize arrives when the
	// display server sends it, so the first frames would be of either size, and the levels of detail
	// they pick are kept inside the hysteresis band by the frames after.
	std::uint32_t windowWidth{kDefaultWindowWidth};
	std::uint32_t windowHeight{kDefaultWindowHeight};

	// Fails Init on a device without the debug messenger, so a gated run cannot pass with the
	// validation layer's messages going nowhere. Only a debug build has the messenger.
	bool requireDebugMessenger{false};

	// Each frame's light assignment copied out and compared with the CPU's (CheckClusterAssignment),
	// once the frame's fence says it is done. It costs a copy of the grid and the index list a frame.
	bool clusterCheck{false};

	// What the task stage kept of each meshlet draw's meshlets, read back each frame and compared with
	// the CPU's (CheckKeptMeshlets), once the frame's fence says it is done. It costs a bit for each
	// meshlet of each instance drawn by them, and the CPU's cull of them all twice over.
	bool meshletCheck{false};

	// Rays traced against the acceleration structures through some of each frame's pixels and compared
	// with the draw and the depth the prepass has there (RayCheckTotals), where the ray-tracing path is
	// on. It has the structures built each frame, which nothing else asks for but the debug view.
	bool rayCheck{false};

	// Ambient occlusion, and bloom's strength (0 for none), until the dev tools change them. Without a
	// word either way, ambient occlusion is on, except on a CPU device: with the depth prepass it then
	// ran, which now runs every frame, it cost lavapipe 11 ms of a 50 ms budget in the dressed orbit
	// scene (phase 10c). Whether it is by rays is PathSettings::rayOcclusion's.
	std::optional<bool> ambientOcclusion;
	float bloom{0.04f};

	// Part of the name of the GPU to draw with (--gpu), in place of the one the renderer would choose
	// (render/src/vulkan/DeviceChoice.h); Init fails, listing the GPUs, when no usable one has it.
	std::string gpu;

	// The optional paths the player allows, and the UI stencil's format forced.
	PathSettings paths;

	// A frame whose acquire finds the swapchain out of date is recreated until it draws, rather than
	// retried once and skipped: for a fixed-step run, whose frames must not follow the display
	// server's timing. Not for a window a user may be resizing, where it could keep recreating. A
	// material's pipelines are waited for too, rather than its draws left out until they are made
	// (docs/rendering.md, "Pipelines made off the frame").
	bool drawEveryFrame{false};

	// Where the pipelines the driver makes are kept from run to run; empty for nowhere.
	std::filesystem::path pipelineDirectory;

	// The meshlet page pool's slots (--meshlet-pool), each a page of kMeshletPageBytes and its table;
	// 0 for the default. A pool smaller than what the view wants draws coarser where it runs out.
	std::uint32_t meshletPoolSlots{0};

	// The bytes geometry holds on the device at most (--geometry-budget, the setting
	// render.geometryBudget), 0 for kDefaultGeometryBudget (docs/rendering.md, "The geometry budget"):
	// the page pool, the models' meshlet buffers and indexed levels, and the deformed vertices.
	std::uint64_t geometryBudget{0};

	// The bytes the material textures hold on the device at most (--texture-budget, the setting
	// render.textureBudget), 0 for kDefaultTextureBudget (docs/rendering.md, "The texture budget"): a
	// streamed texture's finer levels give way to it, the rest held whatever it says.
	std::uint64_t textureBudget{0};

	// Drawn into images of the renderer's own, with no surface, no swapchain and no display (GLFW's
	// null platform): a run on a GPU that cannot present where it runs, as no NVIDIA card can under
	// Xvfb. The screenshot reads the image as it would the swapchain's.
	bool offscreen{false};

	// How frames are presented; without a word, mailbox where the surface has it, and vsync where not,
	// as for a mode asked for that it lacks (docs/rendering.md, "Presenting").
	std::optional<Vsync> vsync;

	// IRenderer::SetFineOcclusion, as the renderer starts.
	bool fineOcclusion{false};

	// IRenderer::SetCinematicHair, as the renderer starts.
	bool cinematicHair{false};

	// IRenderer::SetFineSmoke, as the renderer starts.
	bool fineSmoke{false};

	// IRenderer::SetFineWater, as the renderer starts.
	bool fineWater{false};

	// IRenderer::SetMotionBlur, as the renderer starts.
	bool motionBlur{false};

	// IRenderer::SetPlants, as the renderer starts.
	PlantDetail plants{PlantDetail::On};

	// IRenderer::SetProbeUpdates, as the renderer starts.
	ProbeUpdates probeUpdates{ProbeUpdates::On};

	// The probes filled by the one program that loses the device on some drivers, and not by two, to
	// try a new driver with (docs/faults-of-others.md).
	bool oneStepProbes{false};

	// IRenderer::SetLightShafts, as the renderer starts.
	LightShafts lightShafts{LightShafts::Off};

	// IRenderer::SetReduceFlashing, as the renderer starts.
	bool reduceFlashing{false};

	// Opened over the whole of the primary monitor, at its size, from the first frame.
	bool fullscreen{false};
};

// The renderer as the rest of the engine sees it (docs/rendering.md): the window it draws into, the
// frame of a scene, the UI drawn over it, and what the frame cost. No Vulkan type crosses it; the
// backend's objects are made and destroyed behind it (render/src/vulkan).
//
// Its destructor waits for the last frame's fence and releases everything Init made, the handles the
// renderer took from the resource manager among them; safe after an Init that threw part-way.
class IRenderer
{
  public:
	virtual ~IRenderer() = default;

	// Opens the window, makes the device, the swapchain, the frame and the UI, and registers the
	// model, texture and material loaders with the resource manager. A program missing from the
	// asset tree throws here, naming it.
	virtual void Init() = 0;

	// Waits for the device, then takes what the last frames left: their passes' times, their cluster
	// and meshlet checks, and their screenshots, written. So the totals, the timings and
	// ScreenshotsFailed are final before the renderer goes; a second call finds nothing more. Frees
	// nothing.
	virtual void Finish() = 0;

	// The window the frames are drawn into; the shell reads its input and sizes it.
	virtual GLFWwindow *GetGLFWWindow() const = 0;

	// The mono face the console's lines are set in, from Init until the renderer goes; null where none
	// is loaded, and by default, so a renderer that draws no dev tools need not answer.
	virtual ImFont *ConsoleFace() const
	{
		return nullptr;
	}

	// The UI's frame, between which ImGui's calls are made; Render draws what they made.
	virtual void BeginUi() = 0;

	virtual void EndUi() = 0;

	// Waits until the next frame may be drawn: for the GPU to be done with the last frame of its slot,
	// and for an image of the swapchain's, which the next Render draws to. The shell calls it before it
	// reads the player's input, so that a card that holds the frame back does not age it
	// (docs/rendering.md, "The wait before the input"). Once a frame: a second call before the next
	// Render waits for nothing, and a Render with none before it waits itself.
	virtual void WaitForFrame() = 0;

	// Records and submits the scene as it stands: the presentation phase has already animated it
	// and computed its world transforms (Scene::SceneUpdateSystem), so this frame only reads it.
	// The overlay, the game UI's drawing (render/Overlay.h), goes over the tonemapped scene and under
	// the dev tools; its textures are uploaded as its draws first name them. The screens are those
	// there are in the world (render/Screen.h), each shown where an entity's Scene::ScreensComponent
	// names it; what they point to is read before this returns. The presentation time, in seconds,
	// drives the materials' time-driven parameters. True when this frame recreated the swapchain.
	virtual bool Render(
	    const Scene::Scene &scene, const DebugDraw &debugDraw, const Overlay &overlay,
	    std::span<const ScreenSource> screens, double presentationTime) = 0;

	// Asks for every model file the scene's meshes name, and the library materials those bind with
	// their textures, so each loads before the scene draws it; true once each has loaded or failed, and
	// the scene's probes are filled. The
	// shell calls it each frame after a scene loads, and holds the scene behind a full fade until it is
	// true (App::Shell::SceneReady).
	virtual bool PrefetchScene(const Scene::Scene &scene) = 0;

	// Has the scene's probes filled again over the next frames, by its lamps and doors as they are then
	// (docs/rendering.md, "Rooms lit by probes"): nothing without any, or without rays.
	virtual void FillProbes() = 0;

	// Whether meshlet pages or a texture's finer levels the view wants are being read, or wait to be
	// asked for (docs/rendering.md, "Streaming meshlets", "Streaming textures"), or, where
	// drawEveryFrame is off, a material's pipelines are being made; or the scene's probes are being
	// filled: the shell counts them as loading, so a fixed-step run's clocks hold and a screenshot or a
	// benchmark waits for them.
	virtual bool Streaming() const = 0;

	// The finest of the entity's authored levels of detail (docs/rendering.md, "Models and textures")
	// the last frame drew, none for an entity it drew none of: the level the shell has its control
	// rigs evaluate at next (docs/characters.md, "RigLogic in the engine").
	virtual std::optional<std::uint32_t> DrawnLevel(entt::entity entity) const = 0;

	// The screens in the world the last frame's view had (render/Screen.h), drawn again or not: a film
	// on one it had not decodes no picture (docs/video.md, "A screen no one sees").
	virtual std::vector<Scene::ScreenHandle> SeenScreens() const = 0;

	// Builds again the pipelines of each program whose SPIR-V changed on the disk, and reads again
	// each whose descriptor did, and returns how many of either were; one that does not build, or is
	// refused, stays as it was, logged once, naming the file (docs/rendering.md, "Programs
	// reloaded"). Between frames: the shell calls it where the
	// resources hot-reload, before the frame is drawn.
	virtual std::size_t ReloadChangedPrograms() = 0;

	// An exposure value held over the scene's exposure (Scene::ExposureComponent) by a share of it from
	// 0 (the scene's alone) to 1: a cinematic's shot, or the dev tools' (docs/rendering.md,
	// "Exposure"). Throws std::invalid_argument for a value outside Scene::kLeastExposureValue to
	// kMostExposureValue. The one that is shown is FrameStats::exposureValue.
	virtual void SetExposure(float value, float share) = 0;

	// A colour over the scene, by an amount from 0 (none) to 1 (the whole frame): a game's fade between
	// two scenes. Mixed in after tonemapping, in display light, and under the UI, so
	// the dev tools stay readable through it.
	virtual void SetFade(const glm::vec3 &color, float amount) = 0;

	// Black bars over the top and the bottom of the frame, each this share of its height, from 0 to a
	// half: a cinematic's (scene/Sequence.h). Drawn with the fade, under the UI.
	virtual void SetLetterbox(float share) = 0;

	// A cinematic's own colour grade (scene/Sequence.h): the table at a virtual path (empty for none),
	// by a strength from 0 to 1, shown over the scene's grade by a weight from 0 (the scene's alone)
	// to 1, which the sequence blends in and out as it does its camera. Set each frame it plays;
	// the table loads once named, and the scene's grade shows until it is in
	// (docs/rendering-effects.md, "Colour grading").
	virtual void SetSequenceGrade(std::string_view lut, float strength, float weight) = 0;

	// A cinematic's depth of field (scene/Sequence.h): a lens focused at a distance in metres and
	// stopped down to an f-number, its blur shown by an amount from 0 (none, when nothing is drawn
	// for it) to 1. Set each frame it plays (docs/rendering-effects.md, "Depth of field"). A lens no
	// real camera has, with the frame's field of view (Post::LensSupported), draws none, and is logged.
	virtual void SetDepthOfField(float focus, float fNumber, float amount) = 0;

	virtual void SetDebugView(DebugView view) = 0;

	virtual DebugView GetDebugView() const = 0;

	// Ambient occlusion over the opaque surfaces' image-based light, from the depth prepass's depth and
	// normals (docs/rendering-effects.md, "Ambient occlusion").
	virtual void SetAmbientOcclusion(bool enabled) = 0;

	virtual bool GetAmbientOcclusion() const = 0;

	// Ambient occlusion found for every pixel, and not for one in each two by two and spread over them,
	// which is much the cheaper. From the next frame.
	virtual void SetFineOcclusion(bool enabled) = 0;

	virtual bool GetFineOcclusion() const = 0;

	// Hair as a close-up in a cinematic has it, and not as everyday, which is much the cheaper: every
	// strand takes its own rays, and the faintest are drawn (docs/rendering.md, "Two qualities of
	// hair"). From the next frame, with nothing to load or to make.
	virtual void SetCinematicHair(bool enabled) = 0;

	virtual bool GetCinematicHair() const = 0;

	// The light on particles with pictures worked out at each of their pixels, and not once for each of
	// them, which is much the cheaper (docs/rendering-effects.md, "Particles with pictures"), and a
	// volume gone through at each of its pixels, and not by four together. From the next frame.
	virtual void SetFineSmoke(bool enabled) = 0;

	virtual bool GetFineSmoke() const = 0;

	// Water's rays traced at each of its pixels, and not for one in each two by two, which is much the
	// cheaper (docs/rendering.md, "Water"). From the next frame.
	virtual void SetFineWater(bool enabled) = 0;

	virtual bool GetFineWater() const = 0;

	// Whether what moves is blurred in play too, as through a shutter open for half of each frame, and
	// not only in a sequence's shot that has one (docs/rendering-effects.md, "Motion blur"). From the
	// next frame.
	virtual void SetMotionBlur(bool enabled) = 0;

	virtual bool GetMotionBlur() const = 0;

	// How much of a terrain's plants is drawn (docs/rendering.md, "Plants"), from the next frame: none,
	// which costs nothing, each kind's own, or more of them and further off.
	virtual void SetPlants(PlantDetail detail) = 0;

	virtual PlantDetail GetPlants() const = 0;

	// Whether the light that bounces in a room follows its lamps and its doors (docs/rendering.md,
	// "Rooms lit by probes"), and how well, from the next frame; off, it stays as it was filled
	// (FillProbes).
	virtual void SetProbeUpdates(ProbeUpdates level) = 0;

	virtual ProbeUpdates GetProbeUpdates() const = 0;

	// How well the light that a scene's haze scatters is drawn (docs/rendering.md, "Light shafts"),
	// from the next frame, which waits for the device.
	virtual void SetLightShafts(LightShafts level) = 0;

	virtual LightShafts GetLightShafts() const = 0;

	// Flashing held down, for a player it would harm: the lights' animations and what glows by a wave
	// are eased so that none turns from bright to dark and back more than three times a second
	// (docs/rendering.md, "Flashing held down"). From the next frame.
	virtual void SetReduceFlashing(bool enabled) = 0;

	virtual bool GetReduceFlashing() const = 0;

	// The share of the frame's light bloom spreads, 0 for none (docs/rendering-effects.md, "Bloom").
	virtual void SetBloom(float strength) = 0;

	virtual float GetBloom() const = 0;

	// What every water's ripples are multiplied by, for whoever tunes them by eye (docs/rendering.md,
	// "Water").
	virtual void SetRipples(const Ripples &ripples) = 0;

	virtual Ripples GetRipples() const = 0;

	// The same of the swell of every water whose material has one.
	virtual void SetSwell(const SwellScale &swell) = 0;

	virtual SwellScale GetSwell() const = 0;

	// The pixels a level of detail's error may cover where it is drawn, Render::kDefaultLodThreshold
	// unless set (render/Culling.h, SelectLod): smaller draws finer levels further off. Throws
	// std::invalid_argument for a value that is not positive and finite.
	virtual void SetLodThreshold(float pixels) = 0;

	virtual float GetLodThreshold() const = 0;

	// Whether the meshlets in the camera's view hidden behind what it draws are left out, on unless
	// set, where the meshlet path is on (docs/rendering.md, "Occlusion culling"). The frame is the same
	// either way; FrameStats::viewHiddenMeshlets counts them.
	virtual void SetOcclusionCulling(bool enabled) = 0;

	virtual bool GetOcclusionCulling() const = 0;

	// Whether the GPU chooses the still things the view draws, on unless set, where it can
	// (docs/rendering.md, "Still things chosen by the GPU"), or the CPU makes a draw of each. The frame
	// is the same either way, but where two depths tie.
	virtual void SetStillsByGpu(bool enabled) = 0;

	virtual bool GetStillsByGpu() const = 0;

	// How long a draw first drawn after its scene is shown takes to fade in, Render::
	// kDefaultFadeInSeconds unless set, 0 for none, as a reference frame has it (docs/rendering.md,
	// "Fading in what loads late"). Throws std::invalid_argument for a value that is negative or not
	// finite.
	virtual void SetFadeInSeconds(float seconds) = 0;

	virtual float GetFadeInSeconds() const = 0;

	// The paths Init would choose on this device for these settings, and why not the others.
	virtual RenderPaths PathsFor(const PathSettings &settings) const = 0;

	// The paths that draw now: Init's, less what SetPaths has turned off since.
	virtual RenderPaths Paths() const = 0;

	// Turns the ray-traced paths Init chose off and on again, from the next frame. A path it did not
	// choose has no programs, and stays off; the others are Init's until the next start.
	virtual void SetPaths(const PathSettings &settings) = 0;

	// RendererOptions::textureBudget, from the next frame.
	virtual void SetTextureBudget(std::uint64_t bytes) = 0;

	// How frames are presented from the next on: the swapchain is made again once this frame is
	// presented. A mode the surface lacks is presented with vsync, which GetDisplayState says.
	virtual void SetVsync(Vsync vsync) = 0;

	// The window over the whole of the monitor it is on, at the size the monitor is at, or back where
	// and as large as it was. Does nothing with no monitor.
	virtual void SetFullscreen(bool fullscreen) = 0;

	virtual DisplayState GetDisplayState() const = 0;

	// The last frame's counts, and the GPU's time in each declared pass.
	virtual const FrameStats &GetFrameStats() const = 0;

	virtual const std::vector<PassTiming> &GetPassTimings() const = 0;

	virtual std::uint64_t GetMeasuredFrames() const = 0;

	virtual void ResetPassTimings() = 0;

	// What the cluster check has found over the run (RendererOptions::clusterCheck).
	virtual const ClusterCheckTotals &GetClusterChecks() const = 0;

	// What the meshlet check has found over the run (RendererOptions::meshletCheck).
	virtual const MeshletCheckTotals &GetMeshletChecks() const = 0;

	// What the ray check has found over the run (RendererOptions::rayCheck).
	virtual const RayCheckTotals &GetRayChecks() const = 0;

	// The next frame, as the output pass leaves it with the UI over it, written to a PNG once the GPU
	// has drawn it (render/Screenshot.h); a run that ends on the frame after asking still writes it.
	// Every file asked for before that frame is written of it, brought down to its width where that is
	// less than the frame's and not 0. Logged and dropped where the swapchain cannot be read back.
	virtual void RequestScreenshot(const std::filesystem::path &path, std::uint32_t width = 0) = 0;

	// Whether a request is still waiting for a frame to draw it: a frame whose acquire found the
	// swapchain out of date twice draws nothing, and the request stays for the next.
	virtual bool ScreenshotRequested() const = 0;

	// The screenshots asked for that were not written: refused as they were asked for, failing as they
	// were written, or with no frame drawn before Finish. Read after Finish too, which writes the last
	// frames', so a run's verdict covers every one.
	virtual std::size_t ScreenshotsFailed() const = 0;

	// The next frames are a recording's (docs/recording.md), read back or not. Their history is kept
	// through frames held at one time, so a frame drawn again is as whole as the one before it.
	virtual void SetSample(const FrameSample &sample) = 0;

	// What the frame just drawn lacked of all its view asks for, in words for a log: nothing for one
	// that is whole. One drawn coarser than that, or without a history, is to be drawn again at the
	// same time. The pages of meshes only the graphics card knows of: waited for here, with every frame
	// before it taken, or told of by TakeSample.
	virtual std::vector<std::string_view> SampleWants(bool wait) = 0;

	// The frame just drawn is one of the recording's, for TakeSample to give. Throws std::runtime_error
	// where it is to be read back and the swapchain cannot be.
	virtual void KeepSample() = 0;

	// The next frame kept that the graphics card has drawn, in their order, waiting for it: the one
	// whose place the next frame drawn takes, or any where all are to be taken; nothing once there is
	// none. To be asked until then before each Render.
	virtual std::optional<TakenSample> TakeSample(bool all) = 0;

	// In place of Render, for a frame of a recording's run that is before its pictures: moves on what
	// goes by the frames, so the first picture's particles are those the whole run would have shown.
	virtual void SkipFrame(const Scene::Scene &scene, double presentationTime) = 0;

	// What the frames are drawn on, and their size in pixels.
	virtual const std::string &DeviceName() const = 0;

	virtual std::uint32_t FrameWidth() const = 0;

	virtual std::uint32_t FrameHeight() const = 0;
};

// The Vulkan renderer. The asset tree, the resource manager and the workers outlive it; the frame's
// work done a draw at a time is shared out to the workers.
std::unique_ptr<IRenderer> CreateRenderer(
    const Vfs::FileSystem &assets, Resource::ResourceManager &resources, Jobs::WorkerPool &workers,
    RendererOptions options);
} // namespace Jettison::Render
