#pragma once

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

#include <jettison/render/GeometryBudget.h>
#include <jettison/render/IRenderer.h>
#include <jettison/render/Texture.h>
#include <jettison/scene/Scene.h>

namespace Jettison::App
{
// A renderer that draws nothing, keeps the fade it was last given, and stands for a device and a
// display of the test's: Start makes of the options what Init would.
class QuietRenderer final : public Render::IRenderer
{
  public:
	void Init() override
	{
	}


	void Finish() override
	{
		if (failsToFinish)
			throw std::runtime_error{"the device was lost"};
	}


	GLFWwindow *GetGLFWWindow() const override
	{
		return window;
	}


	void BeginUi() override
	{
	}


	void EndUi() override
	{
	}


	void WaitForFrame() override
	{
		if (calls)
			calls->push_back("wait");
		waited = std::chrono::steady_clock::now();
	}


	bool Render(
	    const Scene::Scene & /*scene*/, const Render::DebugDraw & /*debug*/,
	    const Render::Overlay & /*overlay*/, std::span<const Render::ScreenSource> /*screens*/,
	    double /*seconds*/) override
	{
		if (calls)
			calls->push_back("draw");
		return false;
	}


	void SetExposure(float value, float share) override
	{
		exposure = value;
		exposureShare = share;
	}


	void SetFade(const glm::vec3 & /*color*/, float amount) override
	{
		fade = amount;
	}


	void FillProbes() override
	{
	}

	bool PrefetchScene(const Scene::Scene & /*scene*/) override
	{
		return settled;
	}


	bool Streaming() const override
	{
		return false;
	}


	std::optional<std::uint32_t> DrawnLevel(entt::entity /*entity*/) const override
	{
		return drawnLevel;
	}


	std::size_t ReloadChangedPrograms() override
	{
		return 0;
	}


	void SetLetterbox(float /*share*/) override
	{
	}


	void SetSequenceGrade(std::string_view /*lut*/, float /*strength*/, float /*weight*/) override
	{
	}


	void SetDepthOfField(float /*focus*/, float /*fNumber*/, float /*amount*/) override
	{
	}


	void SetDebugView(Render::DebugView /*view*/) override
	{
	}


	Render::DebugView GetDebugView() const override
	{
		return Render::DebugView::Shaded;
	}


	void SetCosts(const Render::CostMarks & /*marks*/, std::optional<glm::vec2> /*pointer*/) override
	{
	}


	std::optional<Render::CostAtPointer> CostUnderPointer() const override
	{
		return std::nullopt;
	}


	std::vector<Render::TextureUse> TextureUses() const override
	{
		return {};
	}


	Render::SceneCosts MeasureScene(const Scene::Scene &) const override
	{
		return {};
	}


	void SetAmbientOcclusion(bool /*enabled*/) override
	{
	}


	bool GetAmbientOcclusion() const override
	{
		return false;
	}


	void SetCinematicHair(bool enabled) override
	{
		cinematicHair = enabled;
	}


	bool GetCinematicHair() const override
	{
		return cinematicHair;
	}


	void SetFineOcclusion(bool enabled) override
	{
		fineOcclusion = enabled;
	}


	bool GetFineOcclusion() const override
	{
		return fineOcclusion;
	}


	void SetFineWater(bool enabled) override
	{
		fineWater = enabled;
	}


	bool GetFineWater() const override
	{
		return fineWater;
	}


	void SetFineSmoke(bool enabled) override
	{
		fineSmoke = enabled;
	}


	bool GetFineSmoke() const override
	{
		return fineSmoke;
	}


	void SetMotionBlur(bool enabled) override
	{
		motionBlur = enabled;
	}


	bool GetMotionBlur() const override
	{
		return motionBlur;
	}


	void SetPlants(Render::PlantDetail detail) override
	{
		plants = detail;
	}


	Render::PlantDetail GetPlants() const override
	{
		return plants;
	}


	void SetProbeUpdates(Render::ProbeUpdates level) override
	{
		probeUpdates = level;
	}


	Render::ProbeUpdates GetProbeUpdates() const override
	{
		return probeUpdates;
	}


	void SetLightShafts(Render::LightShafts level) override
	{
		lightShafts = level;
	}


	Render::LightShafts GetLightShafts() const override
	{
		return lightShafts;
	}


	void SetReduceFlashing(bool enabled) override
	{
		reduceFlashing = enabled;
	}


	bool GetReduceFlashing() const override
	{
		return reduceFlashing;
	}


	void SetBloom(float /*strength*/) override
	{
	}


	float GetBloom() const override
	{
		return 0.0f;
	}


	void SetRipples(const Render::Ripples &asked) override
	{
		ripples = asked;
	}


	Render::Ripples GetRipples() const override
	{
		return ripples;
	}


	void SetSwell(const Render::SwellScale &asked) override
	{
		swell = asked;
	}


	Render::SwellScale GetSwell() const override
	{
		return swell;
	}


	void SetLodThreshold(float /*pixels*/) override
	{
	}


	float GetLodThreshold() const override
	{
		return 1.0f;
	}


	void SetOcclusionCulling(bool /*enabled*/) override
	{
	}


	bool GetOcclusionCulling() const override
	{
		return true;
	}


	void HoldCulling(bool held) override
	{
		cullingHeld = held;
	}


	std::optional<Render::HeldCulling> CullingHeldFrom() const override
	{
		return cullingHeld ? std::optional{Render::HeldCulling{}} : std::nullopt;
	}


	bool cullingHeld{false};


	void SetStillsByGpu(bool /*enabled*/) override
	{
	}


	bool GetStillsByGpu() const override
	{
		return true;
	}


	void SetFadeInSeconds(float /*seconds*/) override
	{
	}


	float GetFadeInSeconds() const override
	{
		return 0.0f;
	}


	const Render::FrameStats &GetFrameStats() const override
	{
		return stats;
	}


	const std::vector<Render::PassTiming> &GetPassTimings() const override
	{
		return timings;
	}


	std::uint64_t GetMeasuredFrames() const override
	{
		return 0;
	}


	void ResetPassTimings() override
	{
	}


	const Render::ClusterCheckTotals &GetClusterChecks() const override
	{
		return checks;
	}


	const Render::MeshletCheckTotals &GetMeshletChecks() const override
	{
		return meshletChecks;
	}


	const Render::RayCheckTotals &GetRayChecks() const override
	{
		return rayChecks;
	}


	void RequestScreenshot(const std::filesystem::path & /*path*/, std::uint32_t /*width*/) override
	{
	}


	bool ScreenshotRequested() const override
	{
		return false;
	}


	std::size_t ScreenshotsFailed() const override
	{
		return screenshotsFailed;
	}


	const std::string &DeviceName() const override
	{
		return device;
	}


	std::uint32_t FrameWidth() const override
	{
		return 640;
	}


	std::uint32_t FrameHeight() const override
	{
		return 480;
	}


	void SetSample(const Render::FrameSample & /*sample*/) override
	{
	}


	std::vector<std::string_view> SampleWants(bool /*wait*/) override
	{
		return {};
	}


	void KeepSample() override
	{
	}


	std::optional<Render::TakenSample> TakeSample(bool /*all*/) override
	{
		return std::nullopt;
	}


	void SkipFrame(const Scene::Scene & /*scene*/, double /*seconds*/) override
	{
	}


	std::vector<Scene::ScreenHandle> SeenScreens() const override
	{
		return {};
	}


	void Start(const Render::RendererOptions &options)
	{
		made = PathsFor(options.paths);
		drawn = made;
		state.vsyncOffered = offered;
		SetVsync(options.vsync.value_or(Render::Vsync::Mailbox));
		state.fullscreen = options.fullscreen;
		cinematicHair = options.cinematicHair;
		fineOcclusion = options.fineOcclusion;
		fineSmoke = options.fineSmoke;
		fineWater = options.fineWater;
		motionBlur = options.motionBlur;
		plants = options.plants;
		probeUpdates = options.probeUpdates;
		lightShafts = options.lightShafts;
		reduceFlashing = options.reduceFlashing;
		if (options.geometryBudget != 0)
			state.geometryBudget = options.geometryBudget;
		if (options.textureBudget != 0)
			state.textureBudget = options.textureBudget;
	}


	// The device's rule (ChoosePaths), as far as the settings read it.
	Render::RenderPaths PathsFor(const Render::PathSettings &settings) const override
	{
		const auto path =
		    [this](std::optional<bool> asked, const Render::PathState *over, Render::PathOff with)
		{
			if (asked == false)
				return Render::PathState{false, "turned off", Render::PathOff::Switched};
			if (!tracesRays)
				return Render::PathState{false, "the device lacks rayQuery", Render::PathOff::Device};
			if (cpu && !asked)
				return Render::PathState{false, "the device is a CPU", Render::PathOff::Cpu};
			if (over != nullptr && !over->enabled)
				return Render::PathState{false, "the device lacks the path", with};
			return Render::PathState{true, {}, Render::PathOff::None};
		};
		Render::RenderPaths paths;
		paths.meshlets.enabled = settings.meshlets;
		paths.meshlets.off = settings.meshlets ? Render::PathOff::None : Render::PathOff::Switched;
		paths.smoothUi.enabled = settings.smoothUi.value_or(true);
		paths.smoothUi.off = paths.smoothUi.enabled ? Render::PathOff::None : Render::PathOff::Switched;
		paths.rayTracing = path(settings.rayTracing, nullptr, Render::PathOff::None);
		paths.rayShadows = path(settings.rayShadows, &paths.rayTracing, Render::PathOff::RayTracing);
		paths.rayOcclusion =
		    path(settings.rayOcclusion, &paths.rayTracing, Render::PathOff::RayTracing);
		paths.rayReflections =
		    path(settings.rayReflections, &paths.rayShadows, Render::PathOff::RayShadows);
		paths.softShadows = path(settings.softShadows, &paths.rayShadows, Render::PathOff::RayShadows);
		paths.glossyLevel = settings.glossyReflections;
		paths.glossyReflections = path(
		    paths.glossyLevel != Render::GlossyReflections::Off, &paths.rayReflections,
		    Render::PathOff::RayReflections);
		return paths;
	}


	Render::RenderPaths Paths() const override
	{
		return drawn;
	}


	void SetPaths(const Render::PathSettings &settings) override
	{
		const Render::RenderPaths wanted = PathsFor(settings);
		for (Render::PathState Render::RenderPaths::*const path :
		     {&Render::RenderPaths::rayTracing, &Render::RenderPaths::rayShadows,
		      &Render::RenderPaths::rayOcclusion, &Render::RenderPaths::rayReflections,
		      &Render::RenderPaths::softShadows, &Render::RenderPaths::glossyReflections})
			if ((made.*path).enabled)
				drawn.*path = wanted.*path;
		drawn.glossyLevel = wanted.glossyLevel;
	}


	void SetTextureBudget(std::uint64_t bytes) override
	{
		state.textureBudget = bytes;
	}


	void SetVsync(Render::Vsync vsync) override
	{
		state.vsync = std::ranges::find(offered, vsync) != offered.end() ? vsync : Render::Vsync::On;
	}


	void SetFullscreen(bool fullscreen) override
	{
		state.fullscreen = fullscreen;
	}


	Render::DisplayState GetDisplayState() const override
	{
		return state;
	}

	Render::Ripples ripples;
	Render::SwellScale swell;
	bool tracesRays{true};
	bool cpu{false};
	std::vector<Render::Vsync> offered{Render::Vsync::On, Render::Vsync::Mailbox, Render::Vsync::Off};
	Render::DisplayState state{
	    .vsync = Render::Vsync::Mailbox,
	    .vsyncOffered = {},
	    .canFullscreen = true,
	    .deviceMemory = std::uint64_t{6} << 30,
	    .geometryBudget = Render::kDefaultGeometryBudget,
	    .textureBudget = Render::kDefaultTextureBudget};
	Render::RenderPaths made;
	Render::RenderPaths drawn;
	bool cinematicHair{false};
	bool fineOcclusion{false};
	bool fineSmoke{false};
	bool fineWater{false};
	bool motionBlur{false};
	Render::PlantDetail plants{Render::PlantDetail::Off};
	Render::ProbeUpdates probeUpdates{Render::ProbeUpdates::Off};
	Render::LightShafts lightShafts{Render::LightShafts::High};
	bool reduceFlashing{false};
	float exposure{0.0f};
	float exposureShare{0.0f};

	float fade{-1.0f};
	// What PrefetchScene answers: whether the scene's models are in.
	bool settled{true};

	// What DrawnLevel gives every entity.
	std::optional<std::uint32_t> drawnLevel;
	Render::FrameStats stats;
	std::vector<Render::PassTiming> timings;
	Render::ClusterCheckTotals checks;
	Render::MeshletCheckTotals meshletChecks;
	Render::RayCheckTotals rayChecks;
	std::string device;
	std::size_t screenshotsFailed{0};
	bool failsToFinish{false};

	// The null platform's, for a case that runs whole frames.
	GLFWwindow *window{nullptr};

	// Where the calls of a frame are noted, in order, and when the last wait ended.
	std::vector<std::string> *calls{nullptr};
	std::chrono::steady_clock::time_point waited;
};
} // namespace Jettison::App
